#pragma once

#include <memory>

#include <QString>

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"
#include "pixelpin/contracts/i_ocr_engine.hpp"

namespace pixelpin::core::toolbox {

using namespace contracts;

struct TextToken {
    QString text;
    PixelRect box;
};

QString fromUtf8(const std::string& text);
QString outputPath(const std::filesystem::path& path);
QString xmlSafe(QString text);
std::vector<TextToken> readTokens(const OcrResult& ocr);
QString joinText(QStringView left, QStringView right);
TableRecognitionResult recognizeGrid(const ImageBuffer& image, const OcrResult& ocr, std::stop_token stop = {});
TableRecognitionResult parseVisionTable(const QString& json);
void makeMarkdownPreview(TableRecognitionResult& table);
QString documentMarkdown(const OcrResult& ocr, std::stop_token stop = {});
QString documentLatex(const QString& markdown);
QString inferLatex(const ImageBuffer& image, const OcrResult& ocr, std::stop_token stop = {});
FormulaRecognitionResult formatFormula(QString latex);
bool writeXlsx(const TableRecognitionResult& table, const QString& path);
bool writeDocument(const DocumentRecognitionResult& doc, DocumentExportFormat format, const QString& path);
std::unique_ptr<IAiToolboxService> makeToolbox(std::unique_ptr<IOcrEngine> ocr);

}  // namespace pixelpin::core::toolbox
