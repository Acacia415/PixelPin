#include "toolbox_internal.hpp"
#include "../translate/translation_internal.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include "pixelpin/contracts/core_factories.hpp"

namespace pixelpin::core::toolbox {
namespace {

using namespace std::chrono_literals;

SettingsData settingsSnapshot() {
    const auto settings = createSettingsStore();
    return settings->load().ok ? settings->current() : settings->defaults();
}

ProxyConfig recognitionProxy(const std::string& raw) {
    const auto object = QJsonDocument::fromJson(QByteArray::fromStdString(raw)).object();
    switch (object.value("type").toInt()) {
    case 1: return {ProxyMode::Socks5, raw};
    case 2: return {ProxyMode::Direct, {}};
    case 3: return {ProxyMode::Http, raw};
    default: return {};
    }
}

QString vision(const ImageBuffer& image, const SettingsData& settings, const QString& prompt, std::stop_token stop) {
    const auto local = settings.translate_provider == "local";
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
        const QJsonArray content{QJsonObject{{"type", "text"}, {"text", prompt}},
            QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", url}, {"detail", "low"}}}}};
        const QJsonArray messages{QJsonObject{{"role", "user"}, {"content", content}}};
        translation::HttpClient client(recognitionProxy(settings.network_proxy));
        int status = 0;
        auto text = translation::completeChat(client, config, messages, false, 25s, stop, status).trimmed();
        static const QRegularExpression thinking(QStringLiteral(R"(<think\b[^>]*>[\s\S]*?</think>)"),
                                                  QRegularExpression::CaseInsensitiveOption);
        text.remove(thinking);
        text = text.trimmed();
        if (text.startsWith("```") && text.endsWith("```")) {
            const auto line = text.indexOf(u'\n');
            if (line >= 0) text = text.sliced(line + 1, text.size() - line - 4).trimmed();
        }
        return text;
    } catch (const translation::ServiceError&) {
        return {};
    }
}

bool usable(const ImageBuffer& image, std::stop_token stop) {
    return !stop.stop_requested() && !image.empty() && image.width() >= 2 && image.height() >= 2 &&
           image.stride() >= int64_t(image.width()) * 4;
}

std::string missing(std::stop_token stop, std::string error) {
    return stop.stop_requested() ? "Recognition cancelled" : std::move(error);
}

class AiToolbox final : public IAiToolboxService {
public:
    explicit AiToolbox(std::unique_ptr<IOcrEngine> ocr) : ocr_(std::move(ocr)) {}

    TableRecognitionResult recognizeTable(const ImageBuffer& image, std::stop_token stop) override {
        if (!usable(image, stop)) return {false, missing(stop, "Invalid table image"), 0, 0, {}, {}};
        const auto settings = settingsSnapshot();
        const auto response = vision(image, settings, QStringLiteral("Extract the table as a JSON array of rows, "
            "each an array of strings. Include blank cells. Output only the JSON."), stop);
        if (!response.isEmpty() && !stop.stop_requested()) {
            auto table = parseVisionTable(response);
            if (table.ok) return table;
        }
        const auto text = read(image, settings.ocr_language, stop);
        if (!text.ok) return {false, missing(stop, text.errorMessage), 0, 0, {}, {}};
        return recognizeGrid(image, text, stop);
    }

    DocumentRecognitionResult recognizeDocument(const ImageBuffer& image, std::stop_token stop) override {
        if (!usable(image, stop)) return {false, missing(stop, "Invalid document image"), {}, {}};
        const auto settings = settingsSnapshot();
        auto markdown = vision(image, settings, QStringLiteral("Transcribe this document as clean Markdown. Preserve "
            "headings, paragraphs, lists and tables. Output only the Markdown."), stop);
        if (markdown.isEmpty() && !stop.stop_requested()) {
            const auto text = read(image, settings.ocr_language, stop);
            if (!text.ok) return {false, missing(stop, text.errorMessage), {}, {}};
            markdown = documentMarkdown(text, stop);
        }
        if (markdown.isEmpty() || stop.stop_requested()) return {false, missing(stop, "No document text found"), {}, {}};
        const auto latex = documentLatex(markdown);
        if (stop.stop_requested()) return {false, "Recognition cancelled", {}, {}};
        return {true, {}, markdown.toStdString(), latex.toStdString()};
    }

    FormulaRecognitionResult recognizeFormula(const ImageBuffer& image, std::stop_token stop) override {
        if (!usable(image, stop)) return {false, missing(stop, "Invalid formula image"), {}, {}, {}};
        const auto settings = settingsSnapshot();
        auto tex = vision(image, settings, QStringLiteral("Transcribe the mathematical formula in this image. "
            "Return only the LaTeX expression, without dollar delimiters or explanation."), stop);
        if (tex.isEmpty() && !stop.stop_requested()) {
            const auto text = read(image, "auto", stop);
            if (!text.ok) return {false, missing(stop, text.errorMessage), {}, {}, {}};
            tex = inferLatex(image, text, stop);
        }
        if (stop.stop_requested()) return {false, "Recognition cancelled", {}, {}, {}};
        auto result = formatFormula(tex);
        if (stop.stop_requested()) return {false, "Recognition cancelled", {}, {}, {}};
        return result;
    }

    bool exportTableXlsx(const TableRecognitionResult& table, const std::filesystem::path& path) const override {
        const auto target = outputPath(path);
        return !target.isEmpty() && writeXlsx(table, target);
    }

    bool exportDocument(const DocumentRecognitionResult& doc, DocumentExportFormat format,
                        const std::filesystem::path& path) const override {
        const auto target = outputPath(path);
        return !target.isEmpty() && writeDocument(doc, format, target);
    }

private:
    OcrResult read(const ImageBuffer& image, const std::string& language, std::stop_token stop) {
        if (stop.stop_requested()) {
            OcrResult result;
            result.ok = false;
            result.errorMessage = "Recognition cancelled";
            return result;
        }
        OcrOptions options;
        options.language = language;
        options.detectQrCodes = false;
        options.mergeParagraphs = false;
        return ocr_->recognize(image, options, stop);
    }

    std::unique_ptr<IOcrEngine> ocr_;
};

}  // namespace

QString fromUtf8(const std::string& text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

QString outputPath(const std::filesystem::path& path) {
    if (path.empty() || !path.has_filename() || !createSettingsStore()->isStoragePathAllowed(path)) return {};
    const QFileInfo file(QString::fromStdWString(path.wstring()));
    if (file.isDir() || !QDir().mkpath(file.absolutePath())) return {};
    return file.absoluteFilePath();
}

QString xmlSafe(QString text) {
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text.at(i);
        const auto scalar = c.unicode();
        if (c.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            ++i;
            continue;
        }
        if ((scalar < 0x20 && c != u'\t' && c != u'\n' && c != u'\r') || scalar == 0xfffe ||
            scalar == 0xffff || c.isSurrogate()) text[i] = QChar::ReplacementCharacter;
    }
    return text;
}

std::vector<TextToken> readTokens(const OcrResult& ocr) {
    std::vector<TextToken> result;
    for (const auto& line : ocr.lines) {
        const auto before = result.size();
        for (const auto& word : line.words) {
            auto text = fromUtf8(word.text).trimmed();
            if (!text.isEmpty() && word.bounds.isValid()) result.push_back({std::move(text), word.bounds});
        }
        if (result.size() == before) {
            auto text = fromUtf8(line.text).trimmed();
            if (!text.isEmpty() && line.bounds.isValid()) result.push_back({std::move(text), line.bounds});
        }
    }
    return result;
}

QString joinText(QStringView left, QStringView right) {
    if (left.isEmpty()) return right.toString();
    if (right.isEmpty()) return left.toString();
    const auto wide = [](QChar ch) {
        const auto code = ch.unicode();
        return (code >= 0x2e80 && code <= 0x9fff) || (code >= 0xac00 && code <= 0xd7af) ||
               (code >= 0xff00 && code <= 0xffef);
    };
    const auto space = !(wide(left.back()) || wide(right.front()) || right.front().isPunct());
    return left.toString() + (space ? QStringLiteral(" ") : QString{}) + right.toString();
}

std::unique_ptr<IAiToolboxService> makeToolbox(std::unique_ptr<IOcrEngine> ocr) {
    return std::make_unique<AiToolbox>(std::move(ocr));
}

}  // namespace pixelpin::core::toolbox

namespace pixelpin::core {
std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService() {
    return toolbox::makeToolbox(createOcrEngine());
}
}  // namespace pixelpin::core
