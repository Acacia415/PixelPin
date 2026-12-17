#include "sse_response.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace swooframe::core::translation {
namespace {

QString requestLanguage(const std::string& language, QLatin1StringView fallback) {
    const auto text = QString::fromStdString(language).trimmed();
    return text.isEmpty() ? fallback.toString() : text;
}

QString languageName(const QString& code) {
    constexpr std::pair<QLatin1StringView, QLatin1StringView> names[]{
        {QLatin1StringView("auto"), QLatin1StringView("automatically detected language")},
        {QLatin1StringView("zh-CHS"), QLatin1StringView("Simplified Chinese")},
        {QLatin1StringView("zh-CHT"), QLatin1StringView("Traditional Chinese")},
        {QLatin1StringView("en"), QLatin1StringView("English")},
        {QLatin1StringView("ja"), QLatin1StringView("Japanese")},
        {QLatin1StringView("ko"), QLatin1StringView("Korean")},
        {QLatin1StringView("fr"), QLatin1StringView("French")},
        {QLatin1StringView("de"), QLatin1StringView("German")},
        {QLatin1StringView("es"), QLatin1StringView("Spanish")},
        {QLatin1StringView("ru"), QLatin1StringView("Russian")},
    };
    for (const auto& [id, language] : names)
        if (code.compare(id, Qt::CaseInsensitive) == 0) return language.toString();
    return code;
}

QString inferLanguage(std::span<const OcrParagraph> paragraphs) {
    int total = 0, han = 0, kana = 0, hangul = 0, latin = 0;
    for (const auto& paragraph : paragraphs) {
        for (const auto ch : QString::fromStdString(paragraph.text).toUcs4()) {
            if (QChar::isSpace(ch)) continue;
            ++total;
            if ((ch >= 0x3400 && ch <= 0x9fff) || (ch >= 0x20000 && ch <= 0x3134f)) ++han;
            else if (ch >= 0x3040 && ch <= 0x30ff) ++kana;
            else if (ch >= 0xac00 && ch <= 0xd7af) ++hangul;
            else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) ++latin;
            if (total >= 4096) break;
        }
        if (total >= 4096) break;
    }
    if (!total) return QStringLiteral("auto");
    if (kana >= total * 0.12) return QStringLiteral("ja");
    if (hangul >= total * 0.15) return QStringLiteral("ko");
    if (han >= total * 0.25) return QStringLiteral("zh");
    if (latin >= total * 0.45) return QStringLiteral("en");
    return QStringLiteral("auto");
}

QString languageFamily(QString language) {
    return language.toLower().replace(u'_', u'-').section(u'-', 0, 0);
}

QJsonObject initialOptions(const QString& model, const QUrl& endpoint) {
    const auto name = model.toLower().section(u'/', -1);
    QJsonObject options{{"stream", true}};
    if (name.startsWith("gpt-6-luna")) options.insert("reasoning_effort", "none");
    else if (name.startsWith("gpt-6") || name.startsWith("gpt-5") ||
        name.startsWith("o1") || name.startsWith("o3") || name.startsWith("o4"))
        options.insert("reasoning_effort", "low");
    else if (name.startsWith("deepseek")) options.insert("thinking", QJsonObject{{"type", "disabled"}});
    else if (name.startsWith("qwen") && !loopback(endpoint)) options.insert("enable_thinking", false);
    return options;
}

bool rejectedParameter(const QString& name, const QString& param, const QString& detail) {
    if (param == name) return true;
    if (!detail.contains(name)) return false;
    for (auto word : {"unsupported", "not support", "unknown", "unrecognized", "not allowed", "invalid",
                      "supported values", "not permitted", "must be", "only", "not available"}) {
        if (detail.contains(word)) return true;
    }
    return false;
}

bool adjustOptions(QJsonObject& options, const Response& response) {
    if (response.status != 400 && response.status != 422 && response.status != 501) return false;
    const auto doc = QJsonDocument::fromJson(response.body.left(8192)).object();
    const auto error = doc.value("error");
    const auto nested = error.toObject();
    const auto param = nested.value("param").toString().toLower();
    auto detail = nested.value("message").toString();
    if (detail.isEmpty()) detail = error.toString();
    if (detail.isEmpty()) detail = doc.value("message").toString();
    if (detail.isEmpty()) detail = QString::fromUtf8(response.body.left(8192));
    detail = detail.toLower();
    for (auto key : {"stream", "reasoning_effort", "thinking", "enable_thinking"}) {
        const auto name = QString::fromLatin1(key);
        if (!options.contains(name) || !rejectedParameter(name, param, detail)) continue;
        if (name == "reasoning_effort" && options.value(name) == QStringLiteral("none") && detail.contains("low"))
            options.insert(name, "low");
        else
            options.remove(name);
        return true;
    }
    return false;
}

QString nonStreamingContent(const QByteArray& bytes) {
    const auto doc = QJsonDocument::fromJson(bytes);
    const auto choices = doc.object().value("choices").toArray();
    if (choices.isEmpty()) throw ServiceError("Translation response contains no choices");
    const auto choice = choices.at(0).toObject();
    const auto reason = choice.value("finish_reason").toString();
    if (reason == "length" || reason == "content_filter") throw ServiceError("Translation ended before output was complete");
    return assistantContent(choice.value("message").toObject().value("content"));
}

}  // namespace

QString effectiveTarget(const TranslateRequest& request, std::span<const OcrParagraph> paragraphs) {
    const auto target = requestLanguage(request.targetLang, QLatin1StringView("zh-CHS"));
    if (!request.enableFallback) return target;
    auto source = requestLanguage(request.sourceLang, QLatin1StringView("auto"));
    if (source.compare("auto", Qt::CaseInsensitive) == 0) source = inferLanguage(paragraphs);
    if (languageFamily(source) != languageFamily(target)) return target;
    const auto fallback = requestLanguage(request.fallbackLang, QLatin1StringView("en"));
    if (languageFamily(fallback) != languageFamily(target)) return fallback;
    return languageFamily(target) == "zh" ? QStringLiteral("en") : QStringLiteral("zh-CHS");
}

ChatConfig chatConfig(const TranslateRequest& request) {
    const bool local = request.provider == TranslateProviderKind::LocalOllama;
    auto base = QString::fromStdString(request.apiBaseUrl).trimmed();
    if (local && base.isEmpty()) base = QStringLiteral("http://127.0.0.1:11434/v1");
    QUrl url(base, QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() || url.authority().contains(u'@'))
        throw ServiceError("Enter a valid HTTP or HTTPS translation API base URL");
    auto path = url.path();
    while (path.endsWith(u'/')) path.chop(1);
    if (!path.endsWith("/chat/completions")) {
        const QRegularExpression version(QStringLiteral(R"(/v[0-9]+(?:beta[0-9]*)?(?:/|$))"));
        if (!version.match(path).hasMatch()) path += QStringLiteral("/v1");
        path += QStringLiteral("/chat/completions");
    }
    url.setPath(path);
    auto model = QString::fromStdString(request.modelName).trimmed();
    if (model.isEmpty() && local) model = QStringLiteral("qwen2.5:7b");
    if (model.isEmpty()) throw ServiceError("Configure the translation model name");
    const auto key = QByteArray::fromStdString(request.apiKey).trimmed();
    if (std::any_of(key.begin(), key.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }))
        throw ServiceError("Invalid translation API key");
    if (key.isEmpty() && !loopback(url)) throw ServiceError("Configure the translation API key");
    return {url, model, key, initialOptions(model, url)};
}

QJsonArray chatMessages(const TranslateRequest& request, const QString& sourceLang, const QString& targetLang,
                        std::span<const OcrParagraph> sources, bool vision, std::stop_token stop) {
    const auto direction = QStringLiteral("from %1 to %2").arg(languageName(sourceLang), languageName(targetLang));
    const auto aligned = QStringLiteral("Translate the independent text blocks %1. Return only a JSON string array "
        "with exactly one translation per block, in the same order.").arg(direction);
    QJsonArray sourceText;
    for (const auto& paragraph : sources) sourceText.append(QString::fromStdString(paragraph.text));
    const auto encoded = QString::fromUtf8(QJsonDocument(sourceText).toJson(QJsonDocument::Compact));
    if (!vision) {
        return {QJsonObject{{"role", "system"}, {"content", aligned}},
                QJsonObject{{"role", "user"}, {"content", encoded}}};
    }

    checkStop(stop);
    const auto jpg = preparePicture(request.image, request.provider, true, stop).jpeg;
    const auto data = QString::fromLatin1("data:image/jpeg;base64," + jpg.toBase64());
    const QJsonObject picture{{"type", "image_url"}, {"image_url", QJsonObject{{"url", data}, {"detail", "low"}}}};
    const auto prompt = sources.empty() ?
        QStringLiteral(R"(Read the screenshot and translate each paragraph %1. Return only JSON: {"blocks":[{"source":"original text","translation":"translated text"}]}.)").arg(direction) :
        aligned + QStringLiteral("\n") + encoded;
    return {QJsonObject{{"role", "user"}, {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt}}, picture}}}};
}

QString completeChat(HttpClient& client, ChatConfig& config, const QJsonArray& messages, bool freeVision,
                     std::chrono::milliseconds timeout, std::stop_token stop, int& httpStatus,
                     const RowUpdate& onRow, const ContentUpdate& onContent) {
    for (;;) {
        checkStop(stop);
        auto payload = config.options;
        payload.insert("model", config.model);
        payload.insert("messages", messages);
        Post request{config.endpoint, QJsonDocument(payload).toJson(QJsonDocument::Compact),
                     "application/json; charset=utf-8", {}, payload.value("stream").toBool()};
        if (!config.key.isEmpty()) request.authorization = "Bearer " + config.key;
        SseResponse streamed(freeVision, onRow, onContent);
        Response received;
        try {
            received = client.post(request, timeout, 8 * 1024 * 1024, stop,
                                   [&](QByteArrayView bytes) { streamed.feed(bytes); });
        } catch (const ServiceError& error) {
            httpStatus = error.httpStatus;
            throw;
        }
        httpStatus = received.status;
        if (httpStatus >= 400) {
            if (adjustOptions(config.options, received)) continue;
            throw ServiceError("Translation provider rejected the request (HTTP " + std::to_string(httpStatus) + ")", httpStatus);
        }
        const auto prefix = QByteArrayView(received.body).trimmed();
        if (prefix.startsWith("data:") || prefix.startsWith(':')) streamed.feed(prefix);
        const auto result = streamed.hasEvents() || received.contentType.contains("text/event-stream") ||
                            prefix.startsWith("data:") || prefix.startsWith(':') ?
                            streamed.finish() : nonStreamingContent(received.body);
        checkStop(stop);
        return result;
    }
}

Rows translateChat(HttpClient& client, ChatConfig& config, const QJsonArray& messages, bool freeVision,
                   std::span<const OcrParagraph> sources, std::chrono::milliseconds timeout, std::stop_token stop,
                   int& httpStatus, const RowUpdate& onRow) {
    return parseChatRows(completeChat(client, config, messages, freeVision, timeout, stop, httpStatus, onRow),
                         freeVision, sources.size());
}

}  // namespace swooframe::core::translation
