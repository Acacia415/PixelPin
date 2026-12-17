#include <gtest/gtest.h>

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTransform>

#include "../../../src/core/ocr/ocr_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createOcrEngine;
using swooframe::core::ocr::assembleText;

TEST(OcrTest, QrCodeIsDecodedWithoutLoadingModels) {
    static constexpr std::string_view modules[]{
        "0000000000000000000000000",
        "0000000000000000000000000",
        "0011111110001010111111100",
        "0010000010111010100000100",
        "0010111010001000101110100",
        "0010111010110010101110100",
        "0010111010010110101110100",
        "0010000010100110100000100",
        "0011111110101010111111100",
        "0000000000010110000000000",
        "0011111011100011010101000",
        "0000101000110111111111100",
        "0010010110110111000101000",
        "0010100001001011000111100",
        "0011011011101010110000000",
        "0000000000110001011101000",
        "0011111110101011000101000",
        "0010000010010100011111100",
        "0010111010111010110001100",
        "0010111010101100001100000",
        "0010111010101010000100000",
        "0010000010111111011110000",
        "0011111110110100000001000",
        "0000000000000000000000000",
        "0000000000000000000000000",
    };
    ImageBuffer image(250, 250, 1024);
    image.fillRgba(255, 255, 255);
    for (std::size_t y = 0; y < std::size(modules); ++y)
        for (std::size_t x = 0; x < modules[y].size(); ++x) {
            if (modules[y][x] == '0') continue;
            for (int dy = 0; dy < 8; ++dy)
                for (int dx = 0; dx < 8; ++dx) {
                    auto* pixel = image.rowPtr(25 + int(y) * 8 + dy) + (25 + int(x) * 8 + dx) * 4;
                    pixel[0] = pixel[1] = pixel[2] = 0;
                }
        }
    auto engine = createOcrEngine();
    const auto qr = engine->scanQrCodes(image);
    ASSERT_EQ(qr.size(), 1u);
    EXPECT_EQ(qr[0].payload, "Swooframe M3 QR");
    EXPECT_EQ(qr[0].symbology, "QR");
    EXPECT_NEAR(qr[0].bounds.x, 41, 3);
    EXPECT_NEAR(qr[0].bounds.width, 168, 3);
    std::stop_source cancel;
    cancel.request_stop();
    EXPECT_TRUE(engine->scanQrCodes(image, cancel.get_token()).empty());
}

TEST(OcrTest, LayoutKeepsColumnsAndJoinsWrappedWords) {
    OcrResult result;
    result.lines = {
        {"right column.", {200, 5, 115, 18}, {}, 1, {}},
        {"phrase.", {5, 27, 100, 18}, {}, 1, {}},
        {"left col-", {5, 5, 110, 18}, {}, 1, {}},
        {"right below.", {200, 30, 100, 18}, {}, 1, {}},
    };
    assembleText(result, OcrOptions{});
    ASSERT_EQ(result.lines.size(), 4u);
    EXPECT_EQ(result.lines[0].text, "right column.");
    EXPECT_EQ(result.lines[2].text, "left col-");
    ASSERT_EQ(result.paragraphs.size(), 3u);
    EXPECT_EQ(result.paragraphs[0].text, "left colphrase.");
    EXPECT_EQ(result.paragraphs[0].bounds, (PixelRect{5, 5, 110, 40}));
    EXPECT_EQ(result.paragraphs[0].lines.size(), 2u);
    EXPECT_EQ(result.paragraphs[1].text, "right column.");
}

TEST(OcrTest, RecognizesTextAndMappedWordGeometryWithPinnedModels) {
    const auto model = qEnvironmentVariable("SWOOFRAME_OCR_MODEL_DIR") + "/PP-OCRv6_det_small.onnx";
    if (!QFile::exists(model)) GTEST_SKIP() << "Pinned offline model files are unavailable";
    const auto image = QImage("fixtures/english.png").convertToFormat(QImage::Format_RGBA8888);
    ASSERT_FALSE(image.isNull());
    const auto buffer = ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    const auto engine = createOcrEngine();
    const auto result = engine->recognize(buffer, {.language = "en-US", .detectQrCodes = false});
    ASSERT_TRUE(result.ok) << result.errorMessage;
    EXPECT_NE(result.fullText.find("Swooframe"), std::string::npos) << result.fullText;
    EXPECT_NE(result.fullText.find("012345"), std::string::npos) << result.fullText;
    ASSERT_FALSE(result.lines.empty());
    EXPECT_TRUE(result.lines[0].bounds.contains({65, 75}));
    auto boxText = std::string{};
    for (const auto& character : result.lines[0].words) {
        EXPECT_EQ(character.text.size(), 1u);
        EXPECT_TRUE(character.bounds.isValid());
        boxText += character.text;
    }
    auto expectedBoxes = result.lines[0].text;
    std::erase(expectedBoxes, ' ');
    EXPECT_EQ(boxText, expectedBoxes);
    EXPECT_GT(result.lines[0].confidence, 0.5f);
    ImageBuffer padded(image.width(), image.height(), image.width() * 4 + 16);
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(padded.rowPtr(y), buffer.rowPtr(y), image.width() * 4);
    const auto compact = engine->recognize(padded, {.language = "en-US", .detectQrCodes = false, .removeSpaces = true});
    ASSERT_TRUE(compact.ok) << compact.errorMessage;
    auto expectedCompact = result.fullText;
    std::erase(expectedCompact, ' ');
    EXPECT_EQ(compact.fullText, expectedCompact);
    const auto unchanged = engine->recognize(buffer, {.language = "en-US", .detectQrCodes = false});
    EXPECT_EQ(unchanged.fullText, result.fullText);
    padded.fillRgba(255, 255, 255, 255);
    const auto blank = engine->recognize(padded, {.language = "en-US", .detectQrCodes = false});
    ASSERT_TRUE(blank.ok) << blank.errorMessage;
    EXPECT_TRUE(blank.lines.empty());
    engine->releaseIdleResources();
    const auto restarted = engine->recognize(buffer, {.language = "en-US", .detectQrCodes = false});
    EXPECT_EQ(restarted.fullText, result.fullText) << restarted.errorMessage;
    const auto chinese = QImage("fixtures/chinese.png").convertToFormat(QImage::Format_RGBA8888);
    ASSERT_FALSE(chinese.isNull());
    const auto han = engine->recognize(ImageBuffer::fromRaw(chinese.constBits(), chinese.width(), chinese.height(),
        chinese.bytesPerLine()), {.language = "zh-Hans-CN", .detectQrCodes = false});
    EXPECT_TRUE(han.ok) << han.errorMessage;
    EXPECT_EQ(han.fullText, "\u50cf\u7d20\u622a\u56fe");
    const auto vertical = chinese.transformed(QTransform().rotate(90)).convertToFormat(QImage::Format_RGBA8888);
    const auto verticalResult = engine->recognize(ImageBuffer::fromRaw(vertical.constBits(), vertical.width(),
        vertical.height(), vertical.bytesPerLine()), {.language = "zh-Hans-CN", .detectQrCodes = false});
    ASSERT_TRUE(verticalResult.ok) << verticalResult.errorMessage;
    EXPECT_EQ(verticalResult.fullText, han.fullText);
    ASSERT_EQ(verticalResult.lines.size(), 1u);
    const auto& verticalLine = verticalResult.lines.front();
    ASSERT_EQ(verticalLine.words.size(), 4u);
    EXPECT_LT(verticalLine.words.front().bounds.y, verticalLine.words.back().bounds.y);
    for (const auto& word : verticalLine.words) {
        EXPECT_TRUE(word.bounds.isValid());
        EXPECT_TRUE(verticalLine.bounds.intersection(word.bounds).has_value());
    }
    const auto rotated = image.transformed(QTransform().rotate(180)).convertToFormat(QImage::Format_RGBA8888);
    const auto turned = engine->recognize(ImageBuffer::fromRaw(rotated.constBits(), rotated.width(), rotated.height(),
        rotated.bytesPerLine()), {.language = "en-US", .detectQrCodes = false});
    EXPECT_TRUE(turned.ok) << turned.errorMessage;
    EXPECT_EQ(turned.fullText, result.fullText);
}

TEST(OcrTest, WideScreenshotStripMapsDetectedTextAndCharactersToTheSource) {
    const auto model = qEnvironmentVariable("SWOOFRAME_OCR_MODEL_DIR") + "/PP-OCRv6_det_small.onnx";
    if (!QFile::exists(model)) GTEST_SKIP() << "Pinned offline model files are unavailable";
    const QImage fixture("fixtures/english.png");
    ASSERT_FALSE(fixture.isNull());
    QImage strip(1500, fixture.height(), QImage::Format_RGBA8888);
    strip.fill(Qt::white);
    {
        QPainter painter(&strip);
        painter.drawImage(123, 0, fixture);
    }
    const auto engine = createOcrEngine();
    const auto input = ImageBuffer::fromRaw(strip.constBits(), strip.width(), strip.height(), strip.bytesPerLine());
    const auto result = engine->recognize(input, {.language = "en-US", .detectQrCodes = false});
    ASSERT_TRUE(result.ok) << result.errorMessage;
    ASSERT_FALSE(result.lines.empty());
    const auto& line = result.lines.front();
    EXPECT_NE(line.text.find("Swooframe"), std::string::npos) << line.text;
    EXPECT_TRUE(line.bounds.contains({188, 75}));
    ASSERT_FALSE(line.words.empty());
    EXPECT_EQ(line.words.front().text, "S");
    EXPECT_TRUE(line.bounds.contains({line.words.front().bounds.x, line.words.front().bounds.y}));
}

TEST(OcrTest, DiscoversLocalPacksAndLoadsTheExplicitRecognizer) {
    const auto model = qEnvironmentVariable("SWOOFRAME_OCR_MODEL_DIR") + "/PP-OCRv6_rec_small.onnx";
    if (!QFile::exists(model)) GTEST_SKIP() << "Pinned offline model files are unavailable";
    const QTemporaryDir data(QDir::temp().filePath("swooframe-ocr-packs-XXXXXX"));
    ASSERT_TRUE(data.isValid());
    const auto previousDataDirectory = qgetenv("SWOOFRAME_DATA_DIR");
    ASSERT_TRUE(qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8()));
    const auto restoreEnvironment = qScopeGuard([&] {
        if (previousDataDirectory.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", previousDataDirectory);
    });
    const QDir models(data.filePath("ocr_models"));
    ASSERT_TRUE(models.mkpath("qa-recognizer"));
    ASSERT_TRUE(QFile::copy(model, models.filePath("qa-recognizer/model.onnx")));
    QFile manifest(models.filePath("qa-recognizer/manifest.json"));
    ASSERT_TRUE(manifest.open(QIODevice::WriteOnly));
    ASSERT_GT(manifest.write(R"({"tag":"ja-JP","name":"QA recognizer"})"), 0);
    manifest.close();
    QFile invalid(models.filePath("de-DE.onnx"));
    ASSERT_TRUE(invalid.open(QIODevice::WriteOnly));
    ASSERT_GT(invalid.write("not an onnx model"), 0);
    invalid.close();

    const auto engine = createOcrEngine();
    const auto languages = engine->languageCatalog();
    const auto english = std::ranges::find(languages, "en-US", &OcrLanguageComponent::tag);
    ASSERT_NE(english, languages.end());
    EXPECT_EQ(english->source, OcrLanguageSource::Bundled);
    const auto japanese = std::ranges::find(languages, "ja-JP", &OcrLanguageComponent::tag);
    ASSERT_NE(japanese, languages.end());
    EXPECT_EQ(japanese->source, OcrLanguageSource::LocalModel);
    EXPECT_EQ(japanese->displayName, "QA recognizer");

    const auto image = QImage("fixtures/english.png").convertToFormat(QImage::Format_RGBA8888);
    ASSERT_FALSE(image.isNull());
    const auto buffer = ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    const auto result = engine->recognize(buffer, {.language = "ja", .detectQrCodes = false});
    ASSERT_TRUE(result.ok) << result.errorMessage;
    EXPECT_NE(result.fullText.find("Swooframe"), std::string::npos) << result.fullText;
    const auto rejected = engine->recognize(buffer, {.language = "de-DE", .detectQrCodes = false});
    EXPECT_FALSE(rejected.ok);
    EXPECT_FALSE(rejected.errorMessage.empty());
    EXPECT_EQ(engine->recognize(buffer, {.language = "ja-JP", .detectQrCodes = false}).fullText, result.fullText);
}

TEST(OcrTest, UsesInstalledWindowsOcrWhenBundledModelsAreUnavailable) {
    const QTemporaryDir emptyModels(QDir::temp().filePath("swooframe-ocr-winrt-XXXXXX"));
    ASSERT_TRUE(emptyModels.isValid());
    const auto previousModelDirectory = qgetenv("SWOOFRAME_OCR_MODEL_DIR");
    ASSERT_TRUE(qputenv("SWOOFRAME_OCR_MODEL_DIR", emptyModels.path().toUtf8()));
    const auto restoreEnvironment = qScopeGuard([&] {
        if (previousModelDirectory.isNull()) qunsetenv("SWOOFRAME_OCR_MODEL_DIR");
        else qputenv("SWOOFRAME_OCR_MODEL_DIR", previousModelDirectory);
    });

    const auto engine = createOcrEngine();
    const auto catalog = engine->languageCatalog();
    const auto language = std::ranges::find_if(catalog, [](const auto& entry) {
        return entry.source == OcrLanguageSource::WindowsComponent &&
               (entry.tag.starts_with("zh-Hans") || entry.tag == "zh-CN" || entry.tag.starts_with("en-"));
    });
    if (language == catalog.end()) GTEST_SKIP() << "Windows has no suitable Chinese or English OCR component";
    const bool english = language->tag.starts_with("en-");
    const auto image = QImage(english ? "fixtures/english.png" : "fixtures/chinese.png").convertToFormat(QImage::Format_RGBA8888);
    ASSERT_FALSE(image.isNull());
    const auto buffer = ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    const auto result = engine->recognize(buffer, {.language = language->tag, .detectQrCodes = false, .removeSpaces = true});
    ASSERT_TRUE(result.ok) << result.errorMessage;
    EXPECT_NE(result.fullText.find(english ? "Swooframe" : "\u50cf\u7d20\u622a\u56fe"), std::string::npos) << result.fullText;
    ASSERT_FALSE(result.lines.empty());
    ASSERT_FALSE(result.lines.front().words.empty());
    EXPECT_TRUE((PixelRect{0, 0, image.width(), image.height()}).intersection(result.lines.front().words.front().bounds).has_value());
    const auto automatic = engine->recognize(buffer, {.detectQrCodes = false, .removeSpaces = true, .applicationLanguage = language->tag});
    EXPECT_EQ(automatic.fullText, result.fullText) << automatic.errorMessage;
}

TEST(OcrTest, CancellationAndUnsupportedLanguageReturnExplicitStatus) {
    const auto engine = createOcrEngine();
    ImageBuffer image(16, 16);
    image.fillRgba(255, 255, 255);
    std::stop_source cancel;
    cancel.request_stop();
    auto result = engine->recognize(image, {}, cancel.get_token());
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.errorMessage, "OCR cancelled");
    result = engine->recognize(image, {.language = "qaa-Qaaa-XZ", .detectQrCodes = false});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.errorMessage.find("offline models"), std::string::npos);
}

}  // namespace
