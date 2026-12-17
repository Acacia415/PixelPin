#include <gtest/gtest.h>

#include <QFile>
#include <QImage>
#include <QMap>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTimer>
#include <QXmlStreamReader>

#include "common/formula_latex.hpp"
#include "toolbox_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"
#include "swooframe/contracts/i_ai_toolbox_progress.hpp"
#include "../a7/local_http_server.hpp"

namespace swooframe::core::toolbox {
namespace {

class FixtureOcr final : public IOcrEngine {
public:
    explicit FixtureOcr(OcrResult result) : result_(std::move(result)) {}
    OcrResult recognize(const ImageBuffer&, const OcrOptions& options, std::stop_token) override {
        EXPECT_FALSE(options.detectQrCodes);
        ++calls;
        return result_;
    }
    std::vector<QrCodeHit> scanQrCodes(const ImageBuffer&, std::stop_token) override { return {}; }
    std::vector<OcrLanguageComponent> languageCatalog() const override { return {}; }
    void releaseIdleResources() override {}
    int calls = 0;

private:
    OcrResult result_;
};

class ToolboxTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(root.isValid());
        prev = qgetenv("SWOOFRAME_DATA_DIR");
        qputenv("SWOOFRAME_DATA_DIR", root.path().toUtf8());
    }

    void TearDown() override {
        if (prev.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", prev);
    }

    std::filesystem::path path(const QString& leaf) const { return root.filePath(leaf).toStdWString(); }
    QTemporaryDir root;
    QByteArray prev;
};

ImageBuffer blank(int width = 320, int height = 160) {
    ImageBuffer image(width, height);
    image.fillRgba(255, 255, 255);
    return image;
}

void horizontal(ImageBuffer& image, int y, int left, int right) {
    for (int x = left; x <= right; ++x) std::fill_n(image.rowPtr(y) + x * 4, 3, 0);
}

void vertical(ImageBuffer& image, int x, int top, int bottom) {
    for (int y = top; y <= bottom; ++y) std::fill_n(image.rowPtr(y) + x * 4, 3, 0);
}

void line(OcrResult& text, std::string words, PixelRect box) {
    OcrLine item;
    item.text = std::move(words);
    item.bounds = box;
    text.lines.push_back(std::move(item));
}

QByteArray load(const std::filesystem::path& path) {
    QFile file(QString::fromStdWString(path.wstring()));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

uint32_t little(QByteArrayView bytes, qsizetype at, int length) {
    uint32_t value = 0;
    for (int i = 0; i < length; ++i) value |= uint32_t(uint8_t(bytes[at + i])) << (8 * i);
    return value;
}

QMap<QByteArray, QByteArray> storedEntries(const QByteArray& zip) {
    QMap<QByteArray, QByteArray> entries;
    qsizetype at = 0;
    while (at + 30 <= zip.size() && little(zip, at, 4) == 0x04034b50) {
        EXPECT_EQ(little(zip, at + 8, 2), 0u);
        const auto size = little(zip, at + 18, 4), name = little(zip, at + 26, 2), extra = little(zip, at + 28, 2);
        if (at + 30 + name + extra + size > zip.size()) return {};
        entries.insert(zip.mid(at + 30, name), zip.mid(at + 30 + name + extra, size));
        at += 30 + name + extra + size;
    }
    if (zip.size() < 22 || little(zip, zip.size() - 22, 4) != 0x06054b50) return {};
    EXPECT_EQ(little(zip, zip.size() - 6, 4), at);
    EXPECT_EQ(little(zip, zip.size() - 12, 2), entries.size());
    for (const auto& doc : entries) {
        QXmlStreamReader xml(doc);
        while (!xml.atEnd()) xml.readNext();
        EXPECT_FALSE(xml.hasError()) << xml.errorString().toStdString();
    }
    return entries;
}

TEST_F(ToolboxTest, ReconstructsRuledTableWithMergedHeaderAndBorderlessColumns) {
    auto image = blank();
    for (int y : {12, 60, 107, 149}) horizontal(image, y, 12, 307);
    for (int x : {12, 197, 307}) vertical(image, x, 12, 149);
    vertical(image, 108, 60, 149);
    OcrResult words;
    line(words, "Group | Name", {18, 24, 100, 14});
    line(words, "Count", {213, 24, 51, 14});
    line(words, "苹果", {17, 75, 41, 14});
    line(words, "4", {121, 75, 10, 14});
    line(words, "9", {218, 75, 10, 14});
    line(words, "6", {119, 121, 10, 14});
    auto service = makeToolbox(std::make_unique<FixtureOcr>(words));
    const auto table = service->recognizeTable(image);
    ASSERT_TRUE(table.ok) << table.error;
    ASSERT_EQ(table.rows, 3);
    ASSERT_EQ(table.cols, 3);
    ASSERT_EQ(table.cells.size(), 8u);
    EXPECT_EQ(table.cells.front().colSpan, 2);
    EXPECT_NE(table.markdownPreview.find("Group \\| Name"), std::string::npos);
    const auto loose = service->recognizeTable(blank());
    ASSERT_TRUE(loose.ok);
    EXPECT_EQ(loose.cols, 3);
    EXPECT_EQ(loose.rows, 3);
    EXPECT_EQ(loose.cells.back().col, 1);
}

TEST_F(ToolboxTest, ExcelKeepsMergedRangesUnicodeAndLiteralFormulaText) {
    const auto service = createAiToolboxService();
    TableRecognitionResult table{true, {}, 2, 3, {{0, 0, 1, 2, "中文 & <表>"},
        {0, 2, 1, 1, "Value"}, {1, 2, 1, 1, " =SUM(A1) "}}, {}};
    const auto output = path(QStringLiteral("表格.xlsx"));
    ASSERT_TRUE(service->exportTableXlsx(table, output));
    const auto original = load(output);
    const auto entries = storedEntries(original);
    ASSERT_EQ(entries.size(), 6);
    const auto sheet = entries.value("xl/worksheets/sheet1.xml");
    EXPECT_TRUE(sheet.contains("ref=\"A1:B1\""));
    EXPECT_TRUE(sheet.contains("t=\"inlineStr\""));
    EXPECT_TRUE(sheet.contains(" =SUM(A1) "));
    EXPECT_TRUE(sheet.contains("&amp; &lt;"));
    EXPECT_FALSE(sheet.contains("<f>"));

    table.cells.push_back({0, 1, 1, 1, "overlaps"});
    EXPECT_FALSE(service->exportTableXlsx(table, output));
    EXPECT_EQ(load(output), original);
}

TEST_F(ToolboxTest, RestoresDocumentHeadingParagraphAndListsFromGeometry) {
    OcrResult words;
    line(words, "报告", {10, 5, 80, 27});
    line(words, "第一句", {10, 45, 158, 14});
    line(words, "继续一行。", {10, 61, 122, 14});
    line(words, "• 项目", {12, 96, 96, 14});
    line(words, "1. 结果", {12, 116, 105, 14});
    const auto service = makeToolbox(std::make_unique<FixtureOcr>(words));
    const auto result = service->recognizeDocument(blank());
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_NE(result.markdown.find("# 报告\n\n第一句继续一行。"), std::string::npos);
    EXPECT_NE(result.markdown.find("- 项目\n1. 结果"), std::string::npos);
    EXPECT_NE(result.latex.find("\\section{"), std::string::npos);
}

TEST_F(ToolboxTest, DocumentExportsKeepHeadingsListsTablesAndEditableText) {
    const auto service = createAiToolboxService();
    const DocumentRecognitionResult doc{true, {}, "# 标题\n\nA **bold** item & 20%\n\n"
        "1. first\n2. second\n\n| 名称 | 值 |\n| --- | --- |\n| 文本 | 42 |\n", "stale"};
    const auto word = path(QStringLiteral("文档.docx"));
    ASSERT_TRUE(service->exportDocument(doc, DocumentExportFormat::Docx, word));
    const auto files = storedEntries(load(word));
    const auto xml = files.value("word/document.xml");
    EXPECT_TRUE(xml.contains("w:val=\"Heading1\""));
    EXPECT_TRUE(xml.contains("<w:numPr>"));
    EXPECT_TRUE(xml.contains("<w:tbl>"));
    EXPECT_TRUE(xml.contains("<w:b/>"));
    EXPECT_TRUE(xml.contains("&amp;"));
    EXPECT_TRUE(files.value("word/numbering.xml").contains("decimal"));

    const auto markdown = path(QStringLiteral("source.md")), latex = path(QStringLiteral("typeset.tex")),
               pdf = path(QStringLiteral("read.pdf"));
    ASSERT_TRUE(service->exportDocument(doc, DocumentExportFormat::Markdown, markdown));
    EXPECT_EQ(load(markdown), QByteArray::fromStdString(doc.markdown));
    ASSERT_TRUE(service->exportDocument(doc, DocumentExportFormat::LaTeX, latex));
    const auto tex = load(latex);
    EXPECT_TRUE(tex.contains("\\begin{tabular}"));
    EXPECT_TRUE(tex.contains("\\begin{enumerate}"));
    EXPECT_TRUE(tex.contains("\\& 20\\%"));
    EXPECT_FALSE(tex.contains("stale"));
    ASSERT_TRUE(service->exportDocument(doc, DocumentExportFormat::Pdf, pdf));
    EXPECT_TRUE(load(pdf).startsWith("%PDF-"));
}

TEST_F(ToolboxTest, FractionGeometryAndNestedFormulaProduceMathmlAndSvg) {
    auto image = blank(180, 100);
    horizontal(image, 50, 42, 120);
    OcrResult words;
    line(words, "x", {57, 28, 20, 18});
    line(words, "2", {78, 22, 9, 10});
    line(words, "β", {57, 61, 20, 18});
    const auto service = makeToolbox(std::make_unique<FixtureOcr>(words));
    const auto result = service->recognizeFormula(image);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_NE(result.latex.find("\\frac{x^{2}}{\\beta}"), std::string::npos);
    EXPECT_NE(result.mathml.find("<msup>"), std::string::npos);
    const auto nested = formula::formatLatex(QStringLiteral("$$\\sqrt[3]{\\frac{x_2^3}{\\alpha}}$$"));
    ASSERT_TRUE(nested.ok);
    EXPECT_NE(nested.mathml.find("<mroot><mrow><mfrac>"), std::string::npos);
    EXPECT_NE(nested.mathml.find("<msubsup>"), std::string::npos);
    EXPECT_TRUE(QSvgRenderer(QByteArray::fromStdString(nested.svg)).isValid());

    std::stop_source stop;
    stop.request_stop();
    EXPECT_FALSE(service->recognizeFormula(image, stop.get_token()).ok);
}

TEST_F(ToolboxTest, NativeFactoryRecognizesAnImageThroughPinnedOfflineOcr) {
    if (!QFile::exists(qEnvironmentVariable("SWOOFRAME_OCR_MODEL_DIR") + "/PP-OCRv6_det_small.onnx"))
        GTEST_SKIP() << "Pinned offline model files are unavailable";
    const auto image = QImage(QStringLiteral("../m3/fixtures/english.png")).convertToFormat(QImage::Format_RGBA8888);
    ASSERT_FALSE(image.isNull());
    const auto buffer = ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    const auto result = createAiToolboxService()->recognizeDocument(buffer);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_NE(result.markdown.find("Swooframe"), std::string::npos) << result.markdown;
    EXPECT_NE(result.markdown.find("012345"), std::string::npos) << result.markdown;
}

TEST_F(ToolboxTest, VisionUsesTheCurrentProfileWhileStandaloneServiceReadsTheSavedProfile) {
    QStringList models;
    LocalHttpServer server([&](QTcpSocket& socket, const TestRequest& request) {
        models.append(request.json().value("model").toString());
        LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("local fixture")));
    });
    auto store = std::shared_ptr(createSettingsStore());
    auto config = store->defaults();
    config.translate_provider = "ai";
    config.ai_api_base_url = server.url();
    config.ai_api_key = "fixture";
    config.ai_model = "saved";
    config.ai_use_vision = true;
    ASSERT_TRUE(store->save(config).ok);
    const auto live = createAiToolboxService(store);
    const auto standalone = createAiToolboxService();
    config.ai_model = "edited";
    ASSERT_TRUE(store->stage(config).ok);
    ASSERT_TRUE(live->recognizeDocument(blank()).ok);
    ASSERT_TRUE(standalone->recognizeDocument(blank()).ok);
    ASSERT_TRUE(store->commit().ok);
    ASSERT_TRUE(standalone->recognizeDocument(blank()).ok);
    EXPECT_EQ(models, (QStringList{"edited", "saved", "edited"}));
}

TEST_F(ToolboxTest, EnabledVisionReusesChatTransportAndFallsBackToOcr) {
    int requests = 0;
    LocalHttpServer server([&](QTcpSocket& socket, const TestRequest& req) {
        const auto request = req.json();
        const auto messages = request.value("messages").toArray();
        const auto inputs = messages.at(0).toObject().value("content").toArray();
        EXPECT_TRUE(inputs.at(0).toObject().value("text").toString().contains("table"));
        EXPECT_EQ(inputs.at(1).toObject().value("image_url").toObject().value("detail").toString(), QStringLiteral("low"));
        if (++requests == 1)
            LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("```json\n[[\"远程\",\"结果\"]]\n```")));
        else LocalHttpServer::send(socket, QByteArrayLiteral("{}"), 500);
    });
    const auto settings = createSettingsStore();
    auto config = settings->defaults();
    config.translate_provider = "ai";
    config.ai_api_base_url = server.url();
    config.ai_api_key = "fixture";
    config.ai_model = "fixture-vision";
    config.ai_use_vision = true;
    ASSERT_TRUE(settings->save(config).ok);
    OcrResult words;
    line(words, "Local", {14, 12, 38, 12});
    auto provider = std::make_unique<FixtureOcr>(words);
    const auto* ocr = provider.get();
    const auto service = makeToolbox(std::move(provider));
    const auto cloud = service->recognizeTable(blank());
    ASSERT_TRUE(cloud.ok) << cloud.error;
    EXPECT_EQ(cloud.cols, 2);
    EXPECT_EQ(ocr->calls, 0);
    const auto fallback = service->recognizeTable(blank());
    ASSERT_TRUE(fallback.ok) << fallback.error;
    EXPECT_EQ(fallback.cells.front().text, "Local");
    EXPECT_EQ(ocr->calls, 1);
}

TEST_F(ToolboxTest, VisionPublishesCompleteRowsBeforeFinishingAndHidesThinking) {
    bool finalSent = false;
    LocalHttpServer server([&](QTcpSocket& socket, const TestRequest&) {
        const auto initial = LocalHttpServer::sse(QStringLiteral("<think>hidden deliberation")) +
            LocalHttpServer::sse(QStringLiteral("</think>[[\"Name\",\"Value\"],"));
        const auto final = LocalHttpServer::sse(QStringLiteral("[\"Swooframe\",\"2026\"]]")) + "data: [DONE]\r\n\r\n";
        LocalHttpServer::headers(socket, 200, "text/event-stream", initial.size() + final.size());
        socket.write(initial);
        socket.flush();
        QTimer::singleShot(220, &socket, [&, final] {
            finalSent = true;
            socket.write(final);
            socket.flush();
        });
    });
    const auto settings = createSettingsStore();
    auto config = settings->defaults();
    config.translate_provider = "ai";
    config.ai_api_base_url = server.url();
    config.ai_api_key = "fixture";
    config.ai_model = "fixture-vision";
    config.ai_use_vision = true;
    ASSERT_TRUE(settings->save(config).ok);

    auto provider = std::make_unique<FixtureOcr>(OcrResult{});
    const auto* ocr = provider.get();
    const auto service = makeToolbox(std::move(provider));
    auto* streaming = dynamic_cast<IAiToolboxProgress*>(service.get());
    ASSERT_NE(streaming, nullptr);
    bool previewBeforeFinish = false;
    const auto result = streaming->recognizeWithProgress(AiRecognitionTask::Table, blank(), [&](AiRecognitionPreview update) {
        EXPECT_EQ(update.text.find("hidden deliberation"), std::string::npos);
        if (finalSent || update.text.empty()) return;
        EXPECT_EQ(update.lines, 1);
        EXPECT_NE(update.text.find("| Name | Value |"), std::string::npos);
        EXPECT_EQ(update.text.find("Swooframe"), std::string::npos);
        previewBeforeFinish = true;
    }, {});
    const auto& table = std::get<TableRecognitionResult>(result.result);
    ASSERT_TRUE(table.ok) << table.error;
    EXPECT_TRUE(previewBeforeFinish);
    EXPECT_EQ(table.rows, 2);
    EXPECT_EQ(table.cells.at(2).text, "Swooframe");
    EXPECT_EQ(ocr->calls, 0);
    EXPECT_FALSE(result.engineLabel.empty());
}

}  // namespace
}  // namespace swooframe::core::toolbox
