#include <gtest/gtest.h>

#include <QImage>
#include <QJsonArray>
#include <QUrlQuery>

#include "../../../src/core/translate/sse_response.hpp"

namespace {

using namespace pixelpin::core::translation;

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
        EXPECT_EQ(std::string_view(error.what()).find("private secret"), std::string_view::npos);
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
