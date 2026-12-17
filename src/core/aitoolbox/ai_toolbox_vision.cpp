#include "ai_toolbox_vision.hpp"
#include "toolbox_internal.hpp"
#include "../translate/translation_internal.hpp"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace swooframe::core::toolbox {
namespace {

using namespace std::chrono_literals;

ProxyConfig recognitionProxy(const std::string& raw) {
    const auto object = QJsonDocument::fromJson(QByteArray::fromStdString(raw)).object();
    switch (object.value("type").toInt()) {
    case 1: return {ProxyMode::Socks5, raw};
    case 2: return {ProxyMode::Direct, {}};
    case 3: return {ProxyMode::Http, raw};
    default: return {};
    }
}

QString prompt(AiRecognitionTask task) {
    switch (task) {
    case AiRecognitionTask::Table:
        return QStringLiteral("Extract the table as a JSON array of rows, each an array of strings. "
                              "Include blank cells. Output only the JSON.");
    case AiRecognitionTask::Document:
        return QStringLiteral("Transcribe this document as clean Markdown. Preserve headings, paragraphs, "
                              "lists and tables. Output only the Markdown.");
    case AiRecognitionTask::Formula:
        return QStringLiteral("Transcribe the mathematical formula in this image. "
                              "Return only the LaTeX expression, without dollar delimiters or explanation.");
    }
    return {};
}

QString visibleContent(QString text, bool partial = false) {
    static const QRegularExpression thinking(QStringLiteral(R"(<think\b[^>]*>[\s\S]*?</think\s*>)"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression openThinking(QStringLiteral(R"(<think\b)"),
                                                  QRegularExpression::CaseInsensitiveOption);
    text.remove(thinking);
    const auto unclosed = text.indexOf(openThinking);
    if (unclosed >= 0) text.truncate(unclosed);
    text = text.trimmed();
    const auto fence = QStringLiteral("```");
    if (text.startsWith(fence) && (partial || text.endsWith(fence))) {
        const auto line = text.indexOf(u'\n');
        if (line < 0) return {};
        text = text.sliced(line + 1).trimmed();
        if (text.endsWith(fence)) text.chop(3);
    }
    if (QStringLiteral("<think>").startsWith(text, Qt::CaseInsensitive)) return {};
    return text.trimmed();
}

TableRecognitionResult completedTableRows(QStringView text) {
    constexpr qsizetype maxRows = 30;
    const auto start = text.indexOf(u'[');
    QJsonArray rows;
    int depth = 0;
    qsizetype rowStart = 0;
    bool quoted = false;
    bool escaped = false;
    for (auto offset = start; offset >= 0 && offset < text.size() && rows.size() < maxRows; ++offset) {
        const auto ch = text.at(offset);
        if (quoted) {
            if (escaped) escaped = false;
            else if (ch == u'\\') escaped = true;
            else if (ch == u'"') quoted = false;
        } else if (ch == u'"') {
            quoted = true;
        } else if (ch == u'[') {
            if (++depth == 2) rowStart = offset;
        } else if (ch == u']') {
            if (--depth == 0) break;
            if (depth == 1) {
                const auto row = QJsonDocument::fromJson(text.sliced(rowStart, offset - rowStart + 1).toUtf8());
                if (row.isArray()) rows.append(row.array());
            }
        }
    }
    if (rows.isEmpty()) return {false, {}, 0, 0, {}, {}};
    return parseVisionTable(QString::fromUtf8(QJsonDocument(rows).toJson(QJsonDocument::Compact)));
}

class RecognitionPreview {
public:
    RecognitionPreview(AiRecognitionTask task, const IAiToolboxProgress::PreviewCallback& sink)
        : task_(task), sink_(sink) {}

    void update(QStringView content) {
        if (!sink_ || (timer_.isValid() && timer_.elapsed() < 100)) return;
        auto preview = visibleContent(content.left(16'384).toString(), true);
        if (preview.isEmpty()) return;
        int lines = int(preview.count(u'\n')) + 1;
        if (task_ == AiRecognitionTask::Table) {
            const auto table = completedTableRows(preview);
            if (!table.ok || table.rows == tableRows_) return;
            tableRows_ = table.rows;
            lines = table.rows;
            preview = QString::fromStdString(table.markdownPreview);
        }
        timer_.start();
        sink_({preview.toStdString(), content.size(), lines});
    }

private:
    AiRecognitionTask task_;
    const IAiToolboxProgress::PreviewCallback& sink_;
    QElapsedTimer timer_;
    int tableRows_ = 0;
};

}  // namespace

QString recognizeVision(const ImageBuffer& image, const SettingsData& settings, AiRecognitionTask task,
                        const IAiToolboxProgress::PreviewCallback& onPreview, std::stop_token stop) {
    const bool local = settings.translate_provider == "local";
    if (!settings.ai_use_vision || (!local && settings.translate_provider != "ai") || stop.stop_requested()) return {};
    try {
        TranslateRequest request;
        request.provider = local ? TranslateProviderKind::LocalOllama : TranslateProviderKind::OpenAiCompatible;
        request.apiBaseUrl = local ? "http://127.0.0.1:11434/v1" : settings.ai_api_base_url;
        request.modelName = local ? settings.local_model : settings.ai_model;
        if (!local) request.apiKey = settings.ai_api_key;
        auto config = translation::chatConfig(request);
        const auto jpg = translation::preparePicture(image, request.provider, true, stop, 1280, 80).jpeg;
        const auto url = QString::fromLatin1("data:image/jpeg;base64," + jpg.toBase64());
        const QJsonArray content{QJsonObject{{"type", "text"}, {"text", prompt(task)}},
            QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", url}, {"detail", "low"}}}}};
        const QJsonArray messages{QJsonObject{{"role", "user"}, {"content", content}}};
        translation::HttpClient client(recognitionProxy(settings.network_proxy));
        int status = 0;
        RecognitionPreview preview(task, onPreview);
        const translation::ContentUpdate update = onPreview
            ? translation::ContentUpdate([&](QStringView text) { if (!stop.stop_requested()) preview.update(text); })
            : translation::ContentUpdate{};
        return visibleContent(translation::completeChat(client, config, messages, false, 25s, stop, status, {}, update));
    } catch (const translation::ServiceError&) {
        return {};
    }
}

}  // namespace swooframe::core::toolbox
