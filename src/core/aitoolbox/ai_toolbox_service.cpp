#include "toolbox_internal.hpp"
#include "ai_toolbox_vision.hpp"

#include <algorithm>
#include <chrono>

#include <QDir>
#include <QFileInfo>

#include "common/formula_latex.hpp"
#include "../config/runtime_settings.hpp"

namespace swooframe::core::toolbox {
namespace {

bool usable(const ImageBuffer& image, std::stop_token stop) {
    return !stop.stop_requested() && !image.empty() && image.width() >= 2 && image.height() >= 2 &&
           image.stride() >= int64_t(image.width()) * 4;
}

std::string missing(std::stop_token stop, std::string error) {
    return stop.stop_requested() ? "Recognition cancelled" : std::move(error);
}

class AiToolbox final : public IAiToolboxService, public IAiToolboxProgress {
public:
    AiToolbox(std::unique_ptr<IOcrEngine> ocr, std::shared_ptr<const ISettingsStore> settings)
        : ocr_(std::move(ocr)), settings_(std::move(settings)) {}

    TableRecognitionResult recognizeTable(const ImageBuffer& image, std::stop_token stop) override {
        return std::get<TableRecognitionResult>(recognizeWithProgress(AiRecognitionTask::Table, image, {}, stop).result);
    }

    DocumentRecognitionResult recognizeDocument(const ImageBuffer& image, std::stop_token stop) override {
        return std::get<DocumentRecognitionResult>(recognizeWithProgress(AiRecognitionTask::Document, image, {}, stop).result);
    }

    FormulaRecognitionResult recognizeFormula(const ImageBuffer& image, std::stop_token stop) override {
        return std::get<FormulaRecognitionResult>(recognizeWithProgress(AiRecognitionTask::Formula, image, {}, stop).result);
    }

    AiRecognitionOutcome recognizeWithProgress(AiRecognitionTask task, const ImageBuffer& image,
                                                 const PreviewCallback& onPreview, std::stop_token stop) override {
        const auto started = std::chrono::steady_clock::now();
        AiRecognitionOutcome outcome;
        const auto settings = usable(image, stop) ? config::runtimeSettings(settings_) : SettingsData{};
        bool usedVision = false;
        switch (task) {
        case AiRecognitionTask::Table:
            outcome.result = recognizeTable(image, settings, onPreview, stop, usedVision);
            break;
        case AiRecognitionTask::Document:
            outcome.result = recognizeDocument(image, settings, onPreview, stop, usedVision);
            break;
        case AiRecognitionTask::Formula:
            outcome.result = recognizeFormula(image, settings, onPreview, stop, usedVision);
            break;
        }
        outcome.engineLabel = usedVision ? (settings.translate_provider == "local" ? "本地 Ollama AI" : "自有 AI 接口") : "本地 OCR";
        outcome.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        return outcome;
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
    TableRecognitionResult recognizeTable(const ImageBuffer& image, const SettingsData& settings,
                                           const PreviewCallback& onPreview, std::stop_token stop, bool& usedVision) {
        if (!usable(image, stop)) return {false, missing(stop, "Invalid table image"), 0, 0, {}, {}};
        const auto response = recognizeVision(image, settings, AiRecognitionTask::Table, onPreview, stop);
        if (!response.isEmpty() && !stop.stop_requested()) {
            auto table = parseVisionTable(response);
            if (table.ok) {
                usedVision = true;
                return table;
            }
        }
        if (onPreview && !stop.stop_requested()) onPreview({});
        const auto text = read(image, settings.ocr_language, stop);
        if (!text.ok) return {false, missing(stop, text.errorMessage), 0, 0, {}, {}};
        return recognizeGrid(image, text, stop);
    }

    DocumentRecognitionResult recognizeDocument(const ImageBuffer& image, const SettingsData& settings,
                                                 const PreviewCallback& onPreview, std::stop_token stop, bool& usedVision) {
        if (!usable(image, stop)) return {false, missing(stop, "Invalid document image"), {}, {}};
        auto markdown = recognizeVision(image, settings, AiRecognitionTask::Document, onPreview, stop);
        usedVision = !markdown.isEmpty();
        if (!usedVision && !stop.stop_requested()) {
            if (onPreview) onPreview({});
            const auto text = read(image, settings.ocr_language, stop);
            if (!text.ok) return {false, missing(stop, text.errorMessage), {}, {}};
            markdown = documentMarkdown(text, stop);
        }
        if (markdown.isEmpty() || stop.stop_requested()) return {false, missing(stop, "No document text found"), {}, {}};
        const auto latex = documentLatex(markdown);
        if (stop.stop_requested()) return {false, "Recognition cancelled", {}, {}};
        return {true, {}, markdown.toStdString(), latex.toStdString()};
    }

    FormulaRecognitionResult recognizeFormula(const ImageBuffer& image, const SettingsData& settings,
                                               const PreviewCallback& onPreview, std::stop_token stop, bool& usedVision) {
        if (!usable(image, stop)) return {false, missing(stop, "Invalid formula image"), {}, {}, {}};
        auto tex = recognizeVision(image, settings, AiRecognitionTask::Formula, onPreview, stop);
        if (!tex.isEmpty() && !stop.stop_requested()) {
            auto formula = formula::formatLatex(tex);
            if (formula.ok && !stop.stop_requested()) {
                usedVision = true;
                return formula;
            }
        }
        if (onPreview && !stop.stop_requested()) onPreview({});
        const auto text = read(image, "auto", stop);
        if (!text.ok) return {false, missing(stop, text.errorMessage), {}, {}, {}};
        tex = inferLatex(image, text, stop);
        if (stop.stop_requested()) return {false, "Recognition cancelled", {}, {}, {}};
        auto result = formula::formatLatex(tex);
        if (stop.stop_requested()) return {false, "Recognition cancelled", {}, {}, {}};
        return result;
    }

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
    std::shared_ptr<const ISettingsStore> settings_;
};

}  // namespace

QString fromUtf8(const std::string& text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

QString outputPath(const std::filesystem::path& path) {
    if (path.empty() || !path.has_filename() || !createSettingsStore()->isStoragePathAllowed(path)) return {};
    const QFileInfo file(QString::fromStdWString(path.wstring()));
    if (file.isDir() || !QDir().mkpath(file.absolutePath())) return {};
    return file.absoluteFilePath();
}

std::vector<TextToken> readTokens(const OcrResult& ocr) {
    const auto wordPart = [](QStringView text) {
        return std::ranges::all_of(text, [](QChar ch) {
            return (ch.unicode() < 128 && ch.isLetterOrNumber()) || ch == u'\'';
        });
    };
    std::vector<TextToken> result;
    for (const auto& line : ocr.lines) {
        const auto before = result.size();
        const auto source = fromUtf8(line.text);
        qsizetype previousEnd = -1;
        for (const auto& word : line.words) {
            auto text = fromUtf8(word.text).trimmed();
            if (text.isEmpty() || !word.bounds.isValid()) continue;
            const auto position = source.indexOf(text, std::max<qsizetype>(0, previousEnd));
            const auto end = position >= 0 ? position + text.size() : -1;
            if (result.size() > before && previousEnd >= 0 && position == previousEnd &&
                wordPart(result.back().text) && wordPart(text)) {
                auto& previous = result.back();
                const auto gap = word.bounds.x - previous.box.right();
                if (gap < std::max(10.0, word.bounds.height * 0.9)) {
                    const std::array bounds{previous.box, word.bounds};
                    if (const auto combined = PixelRect::unionOf(bounds)) {
                        previous.text += text;
                        previous.box = *combined;
                        previousEnd = end;
                        continue;
                    }
                }
            }
            result.push_back({std::move(text), word.bounds});
            previousEnd = end;
        }
        if (result.size() == before) {
            auto text = source.trimmed();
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

std::unique_ptr<IAiToolboxService> makeToolbox(std::unique_ptr<IOcrEngine> ocr,
                                             std::shared_ptr<const ISettingsStore> settings) {
    return std::make_unique<AiToolbox>(std::move(ocr), std::move(settings));
}

}  // namespace swooframe::core::toolbox

namespace swooframe::core {
std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService() {
    return createAiToolboxService({});
}

std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService(
    std::shared_ptr<const contracts::ISettingsStore> settings) {
    return toolbox::makeToolbox(createOcrEngine(), std::move(settings));
}
}  // namespace swooframe::core
