#include <gtest/gtest.h>

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QUrlQuery>

#include "../../../src/core/translate/sse_response.hpp"
#include "../../../src/core/translate/translation_cache.hpp"

namespace {

using namespace swooframe::core::translation;

TEST(TranslationProtocolTest, ImageSignaturesAndUploadFramingMatchVendorParameters) {
    TranslateRequest request;
    request.provider = TranslateProviderKind::YoudaoImage;
    request.appIdOrKey = "key";
    request.appSecret = "secret";
    request.sourceLang = "ja";
    const PictureUpload upload{"abcdefghijklmnopqrstuvwxyz", {30, 12}, {30, 12}};
    const auto youdao = pictureRequest(request, upload, "zh-CHS", "321", "1700000000");
    const QUrlQuery form(QString::fromLatin1(youdao.body));
    EXPECT_EQ(youdao.url.host(), QStringLiteral("openapi.youdao.com"));
    EXPECT_EQ(youdao.url.path(), QStringLiteral("/ocrtransapi/v2"));
    EXPECT_EQ(form.queryItemValue("sign"), QStringLiteral("50b59a4435e1329e17b0d3a1bff65333fbd077401b4415fd94729a00aaf7e200"));
    EXPECT_EQ(form.queryItemValue("from"), QStringLiteral("ja"));
    EXPECT_EQ(form.queryItemValue("signType"), QStringLiteral("v3"));
    EXPECT_FALSE(youdao.body.contains("secret"));

    request.provider = TranslateProviderKind::BaiduImage;
    const auto baidu = pictureRequest(request, upload, "zh-CHS", "321", "1700000000");
    const QUrlQuery query(baidu.url);
    EXPECT_EQ(baidu.url.path(), QStringLiteral("/api/trans/sdk/picture"));
    EXPECT_EQ(query.queryItemValue("sign"), QStringLiteral("dd7f03220efc611fe90941b519785700"));
    EXPECT_EQ(query.queryItemValue("from"), QStringLiteral("jp"));
    EXPECT_EQ(query.queryItemValue("to"), QStringLiteral("zh"));
    EXPECT_TRUE(baidu.contentType.startsWith("multipart/form-data; boundary="));
    EXPECT_TRUE(baidu.body.contains("\r\n\r\nabcdefghijklmnopqrstuvwxyz\r\n"));
    EXPECT_FALSE(baidu.body.contains("secret"));
}

TEST(TranslationProtocolTest, PictureRegionsMapToOriginalPixelsAndClipBaiduPadding) {
    const PictureUpload upload{{}, {1600, 600}, {800, 300}};
    const Response youdao{R"({"errorCode":"0","resRegions":[
        {"boundingBox":"10,12,50,22","context":"first","tranContent":"translated first"}]})", "application/json", 200};
    const auto native = parsePicture(youdao, TranslateProviderKind::YoudaoImage, upload);
    ASSERT_EQ(native.blocks.size(), 1u);
    EXPECT_EQ(native.blocks[0].bounds, (PixelRect{20, 24, 100, 44}));
    EXPECT_EQ(native.blocks[0].sourceText, "first");
    EXPECT_EQ(native.blocks[0].translatedText, "translated first");
    EXPECT_TRUE(native.blocks[0].isComplete);

    const Response baidu{R"({"error_code":52000,"data":{"content":[
        {"rect":[760,290,70,90],"src":"last","dst":"translated last"}]}})", "application/json", 200};
    const auto padded = parsePicture(baidu, TranslateProviderKind::BaiduImage, upload);
    ASSERT_EQ(padded.blocks.size(), 1u);
    EXPECT_EQ(padded.blocks[0].bounds, (PixelRect{1520, 580, 80, 20}));

    const Response bad{R"({"errorCode":"202","message":"private secret"})", "application/json", 200};
    try {
        (void)parsePicture(bad, TranslateProviderKind::YoudaoImage, upload);
        FAIL() << "Invalid signature was accepted";
    } catch (const ServiceError& error) {
        EXPECT_EQ(error.httpStatus, 200);
        EXPECT_STREQ(error.what(), "有道图片翻译接口返回错误：有道签名校验失败，请检查应用密钥 (Secret Key) 是否填写正确");
        EXPECT_EQ(std::string_view(error.what()).find("private secret"), std::string_view::npos);
    }
}

QByteArray picturePayload(const QImage& image, const char* format = "PNG") {
    QBuffer buffer;
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, format)) return {};
    return buffer.data().toBase64();
}

TEST(TranslationProtocolTest, RestoresRenderedBaiduCanvasAndRoundsRegionsBeforeClipping) {
    const PictureUpload upload{{}, {360, 24}, {180, 12}};
    QImage canvas(180, 60, QImage::Format_RGB32);
    canvas.fill(Qt::red);
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 180; ++x) canvas.setPixelColor(x, y, QColor("#abcdef"));
    const Response response{R"({"error_code":52000,"data":{"pasteImg":"data:image/png;base64,)"
        + picturePayload(canvas) + R"(","content":[
        {"rect":"2.5,3.5,4.5,7.5","src":"one","dst":"translated"},
        {"rect":[-1.5,0,3.5,2.5],"src":"two"}]}})", "application/json", 200};
    const auto outcome = parsePicture(response, TranslateProviderKind::BaiduImage, upload);
    ASSERT_EQ(outcome.blocks.size(), 2u);
    EXPECT_EQ(outcome.blocks[0].bounds, (PixelRect{4, 8, 8, 16}));
    EXPECT_EQ(outcome.blocks[1].bounds, (PixelRect{0, 0, 4, 4}));
    EXPECT_TRUE(outcome.blocks[1].translatedText.empty());
    EXPECT_EQ(outcome.fullTranslatedText, "translated");
    ASSERT_TRUE(outcome.renderedImage);
    const auto& image = *outcome.renderedImage;
    ASSERT_EQ(image.width(), 360);
    ASSERT_EQ(image.height(), 24);
    const QImage view(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    EXPECT_EQ(view.pixelColor(359, 23), QColor("#abcdef"));
    EXPECT_EQ(view.pixelColor(0, 0), QColor("#abcdef"));
}

TEST(TranslationProtocolTest, AllowsImageOnlyAndAccountsForRenderedPixelsInCache) {
    QImage image(90, 60, QImage::Format_RGB32);
    image.fill(Qt::green);
    const PictureUpload upload{{}, image.size(), image.size()};
    const Response response{R"({"errorCode":"0","pasteImg":"data:image/jpeg;base64,)"
        + picturePayload(image, "JPEG") + R"("})", "application/json", 200};
    auto result = parsePicture(response, TranslateProviderKind::YoudaoImage, upload);
    ASSERT_TRUE(result.renderedImage);
    EXPECT_TRUE(result.blocks.empty());
    EXPECT_TRUE(result.fullTranslatedText.empty());

    TranslationCache cache;
    const auto epoch = cache.generation();
    cache.put("render", result, epoch);
    auto cached = cache.get<TranslationOutcome>("render", epoch);
    ASSERT_TRUE(cached);
    EXPECT_EQ(cached->renderedImage, result.renderedImage);
    result.renderedImage.reset();
    EXPECT_EQ(cacheCost(*cached) - cacheCost(result), 90 * 60 * 4);
    result.renderedImage = std::make_shared<ImageBuffer>(2048, 1024);
    cache.put("oversized", result, epoch);
    EXPECT_FALSE(cache.get<TranslationOutcome>("oversized", epoch));
    cache.clear();
    EXPECT_FALSE(cache.get<TranslationOutcome>("render", cache.generation()));
    ASSERT_TRUE(cached->renderedImage);
    EXPECT_GT(cached->renderedImage->rowPtr(0)[1], 245);
}

TEST(TranslationProtocolTest, InvalidRenderedCanvasFallsBackOnlyToUsableText) {
    const PictureUpload upload{{}, {100, 100}, {100, 100}};
    QImage wrong(50, 50, QImage::Format_RGB32);
    wrong.fill(Qt::blue);
    for (const auto& invalid : {picturePayload(wrong), QByteArray("invalid!"), QByteArray("data:image/png;base64,!")}) {
        Response response{R"({"pasteImg":")" + invalid + R"("})", "application/json", 200};
        EXPECT_THROW(parsePicture(response, TranslateProviderKind::YoudaoImage, upload), ServiceError);
        response.body = R"({"pasteImg":")" + invalid + R"(","resRegions":[{"tranContent":"text"}]})";
        const auto result = parsePicture(response, TranslateProviderKind::YoudaoImage, upload);
        EXPECT_FALSE(result.renderedImage);
        EXPECT_EQ(result.fullTranslatedText, "text");
    }
}

TEST(TranslationProtocolTest, BaiduUploadPadsNarrowImagesAlongTheShortSide) {
    ImageBuffer image(600, 24);
    image.fillRgba(10, 20, 30);
    const auto upload = preparePicture(image, TranslateProviderKind::BaiduImage, false, {});
    EXPECT_EQ(upload.content, QSize(600, 24));
    const auto bitmap = QImage::fromData(upload.jpeg, "jpeg");
    ASSERT_FALSE(bitmap.isNull());
    EXPECT_EQ(bitmap.size(), QSize(600, 200));
    EXPECT_GT(bitmap.pixelColor(50, 150).lightness(), 240);
}

TEST(TranslationProtocolTest, ParsesProxyEndpointsWithoutChangingGlobalProxySettings) {
    auto proxy = configuredProxy({ProxyMode::Http, "http://name:a%40b@127.0.0.1:3128"});
    EXPECT_EQ(proxy.type(), QNetworkProxy::HttpProxy);
    EXPECT_EQ(proxy.port(), 3128);
    EXPECT_EQ(proxy.password(), QStringLiteral("a@b"));
    proxy = configuredProxy({ProxyMode::Socks5, R"({"host":"::1","port":1080,"username":"u","password":"p"})"});
    EXPECT_EQ(proxy.type(), QNetworkProxy::Socks5Proxy);
    EXPECT_EQ(proxy.hostName(), QStringLiteral("::1"));
    EXPECT_EQ(proxy.user(), QStringLiteral("u"));
    EXPECT_EQ(configuredProxy({ProxyMode::Direct, {}}).type(), QNetworkProxy::NoProxy);
    EXPECT_EQ(configuredProxy({ProxyMode::System, {}}).type(), QNetworkProxy::DefaultProxy);
    EXPECT_THROW(configuredProxy({ProxyMode::Socks5, "https://localhost:5000"}), ServiceError);
}

TEST(TranslationProtocolTest, TargetFallbackRecognizesLanguageFamilies) {
    TranslateRequest request;
    request.targetLang = "zh-CHS";
    request.fallbackLang = "en-US";
    const std::vector<OcrParagraph> han{{"\u4e2d\u6587\u6d4b\u8bd5", {}, {}}};
    EXPECT_EQ(effectiveTarget(request, han), QStringLiteral("en-US"));
    request.enableFallback = false;
    EXPECT_EQ(effectiveTarget(request, han), QStringLiteral("zh-CHS"));
    request.enableFallback = true;
    request.sourceLang = "en-GB";
    request.targetLang = "en-US";
    EXPECT_EQ(effectiveTarget(request, {}), QStringLiteral("zh-CHS"));
}

TEST(TranslationProtocolTest, RejectsTruncatedSseAndMisalignedTranslations) {
    SseResponse truncated(false, {});
    truncated.feed("data: {\"choices\":[{\"delta\":{\"content\":\"[\\\"partial\\\"\"}}]}\n\n");
    EXPECT_THROW(truncated.finish(), ServiceError);
    EXPECT_THROW(parseChatRows(QStringLiteral("[\"only one\"]"), false, 2), ServiceError);
    EXPECT_THROW(parseChatRows(QStringLiteral("[\"unfinished"), false, 1), ServiceError);
    const auto rows = parseChatRows(QStringLiteral("<think>private</think>\n\u0060\u0060\u0060json\n[\"first\",\"second\"]\n\u0060\u0060\u0060"),
                                   false, 2);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[1].translation, QStringLiteral("second"));
}

}  // namespace
