#include <gtest/gtest.h>

#include <QFile>
#include <QImage>
#include <QTimer>

#include "local_http_server.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createTranslatorService;

TranslateRequest aiRequest(const LocalHttpServer& server) {
    TranslateRequest request;
    request.provider = TranslateProviderKind::OpenAiCompatible;
    request.apiBaseUrl = server.url() + "/v1/";
    request.apiKey = "test-token";
    request.modelName = "gpt-6-luna";
    request.proxy = {ProxyMode::Direct, {}};
    request.precomputedOcr = {{"First", {-12, 16, 30, 15}, {}}, {"Second", {10, 80, 38, 18}, {}}};
    return request;
}

QJsonArray sources(const TestRequest& request) {
    const auto messages = request.json().value("messages").toArray();
    return QJsonDocument::fromJson(messages.last().toObject().value("content").toString().toUtf8()).array();
}

TEST(TranslationServiceTest, FirstStreamedBlockArrivesBeforeEndAndCacheUsesCurrentBounds) {
    bool serverFinished = false;
    LocalHttpServer server([&](QTcpSocket& socket, const TestRequest&) {
        const auto first = LocalHttpServer::sse(QStringLiteral("[\"\u7b2c\u4e00\","));
        const auto rest = LocalHttpServer::sse(QStringLiteral("\"\u7b2c\u4e8c\"]")) + "data: [DONE]\r\n\r\n";
        LocalHttpServer::headers(socket, 200, "text/event-stream", first.size() + rest.size());
        socket.write(first.left(first.size() / 2));
        socket.flush();
        // Split the JSON event itself, then keep the response open for the UI update.
        QTimer::singleShot(10, &socket, [&socket, first] {
            socket.write(first.mid(first.size() / 2));
            socket.flush();
        });
        QTimer::singleShot(90, &socket, [&socket, rest, &serverFinished] {
            serverFinished = true;
            socket.write(rest);
            socket.flush();
        });
    });
    auto request = aiRequest(server);
    const auto service = createTranslatorService();
    bool seenEarly = false;
    std::vector<TranslatedBlock> updates;
    const auto result = service->translate(request, [&](const auto& block) {
        if (!block.isComplete && !serverFinished && block.blockIndex == 0) seenEarly = true;
        updates.push_back(block);
    });
    ASSERT_TRUE(result.ok) << result.errorMessage;
    EXPECT_TRUE(seenEarly);
    ASSERT_EQ(updates.size(), 4u);
    ASSERT_EQ(result.blocks.size(), 2u);
    EXPECT_EQ(result.blocks[0].bounds, request.precomputedOcr[0].bounds);
    EXPECT_EQ(result.fullTranslatedText, "\u7b2c\u4e00\n\u7b2c\u4e8c");
    ASSERT_EQ(server.requests.size(), 1u);
    EXPECT_TRUE(server.requests.front().header.startsWith("POST /v1/chat/completions HTTP/"));
    EXPECT_EQ(server.requests.front().json().value("reasoning_effort").toString(), QStringLiteral("none"));
    EXPECT_EQ(sources(server.requests.front()), (QJsonArray{"First", "Second"}));

    request.precomputedOcr[0].bounds.x = 99;
    auto cached = service->translate(request);
    ASSERT_TRUE(cached.ok) << cached.errorMessage;
    EXPECT_TRUE(cached.fromCache);
    EXPECT_EQ(cached.blocks[0].bounds.x, 99);
    EXPECT_EQ(server.requests.size(), 1u);
    service->clearCache();
    EXPECT_FALSE(service->translate(request).fromCache);
    EXPECT_EQ(server.requests.size(), 2u);
}

TEST(TranslationServiceTest, CompatibilityFallbackRetriesOnlyRejectedOptions) {
    int attempts = 0;
    LocalHttpServer server([&](QTcpSocket& socket, const TestRequest&) {
        ++attempts;
        if (attempts == 1) {
            LocalHttpServer::send(socket,
                R"({"error":{"param":"reasoning_effort","message":"Only low is supported"}})", 400);
        } else if (attempts == 2) {
            LocalHttpServer::send(socket, R"({"error":{"param":"stream","message":"unsupported"}})", 422);
        } else {
            LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("[\"a\",\"b\"]")));
        }
    });
    const auto service = createTranslatorService();
    const auto result = service->translate(aiRequest(server));
    ASSERT_TRUE(result.ok) << result.errorMessage;
    ASSERT_EQ(attempts, 3);
    EXPECT_EQ(server.requests[0].json().value("reasoning_effort"), QJsonValue("none"));
    EXPECT_EQ(server.requests[1].json().value("reasoning_effort"), QJsonValue("low"));
    EXPECT_FALSE(server.requests[2].json().contains("stream"));
    EXPECT_EQ(server.requests[2].json().value("reasoning_effort"), QJsonValue("low"));
}

TEST(TranslationServiceTest, LongCaptureBatchesAndSeparatesCredentials) {
    LocalHttpServer server([](QTcpSocket& socket, const TestRequest& request) {
        QJsonArray rows;
        for (const auto& row : sources(request)) rows.append(row.toString() + QStringLiteral(" translated"));
        LocalHttpServer::send(socket, LocalHttpServer::reply(QString::fromUtf8(QJsonDocument(rows).toJson(QJsonDocument::Compact))));
    });
    auto request = aiRequest(server);
    request.precomputedOcr.clear();
    for (int i = 0; i < 17; ++i)
        request.precomputedOcr.push_back({"paragraph " + std::to_string(i), {0, 20 * i, 128, 20}, {}});
    const auto service = createTranslatorService();
    auto result = service->translate(request);
    ASSERT_TRUE(result.ok) << result.errorMessage;
    ASSERT_EQ(server.requests.size(), 2u);
    EXPECT_EQ(sources(server.requests[0]).size(), 4);
    EXPECT_EQ(sources(server.requests[1]).size(), 13);
    EXPECT_EQ(server.connections, 1);
    ASSERT_EQ(result.blocks.size(), 17u);
    EXPECT_EQ(result.blocks[16].blockIndex, 16u);
    EXPECT_EQ(result.blocks[16].bounds.y, 320);
    request.apiKey = "rotated-key";
    result = service->translate(request);
    EXPECT_FALSE(result.fromCache);
    EXPECT_EQ(server.requests.size(), 4u);
}

TEST(TranslationServiceTest, CancellationAbortsOpenStreamWithoutCachingIt) {
    int calls = 0;
    LocalHttpServer server([&](QTcpSocket& socket, const TestRequest&) {
        if (++calls == 1) {
            const auto first = LocalHttpServer::sse(QStringLiteral("[\"a\","));
            LocalHttpServer::headers(socket, 200, "text/event-stream", first.size() + 100);
            socket.write(first);
            socket.flush();
        } else {
            LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("[\"a\",\"b\"]")));
        }
    });
    std::stop_source stop;
    auto request = aiRequest(server);
    const auto service = createTranslatorService();
    const auto failed = service->translate(request, [&](const auto&) { stop.request_stop(); }, stop.get_token());
    EXPECT_FALSE(failed.ok);
    EXPECT_EQ(failed.errorMessage, "Translation cancelled");
    EXPECT_TRUE(failed.blocks.empty());
    const auto retry = service->translate(request);
    ASSERT_TRUE(retry.ok) << retry.errorMessage;
    EXPECT_FALSE(retry.fromCache);
    EXPECT_EQ(calls, 2);
}

TEST(TranslationServiceTest, VisionUsesBoundedJpegAndPrecomputedGeometry) {
    LocalHttpServer server([](QTcpSocket& socket, const TestRequest&) {
        LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("[\"first\",\"second\"]")));
    });
    auto request = aiRequest(server);
    request.image = ImageBuffer(1440, 2160);
    request.image.fillRgba(42, 71, 160);
    request.useVisionDirect = true;
    const auto service = createTranslatorService();
    const auto result = service->translate(request);
    ASSERT_TRUE(result.ok) << result.errorMessage;
    ASSERT_EQ(result.blocks.size(), 2u);
    EXPECT_EQ(result.blocks[1].bounds, request.precomputedOcr[1].bounds);
    ASSERT_EQ(server.requests.size(), 1u);
    const auto parts = server.requests[0].json().value("messages").toArray().first().toObject().value("content").toArray();
    const auto data = parts.last().toObject().value("image_url").toObject().value("url").toString().toLatin1();
    ASSERT_TRUE(data.startsWith("data:image/jpeg;base64,"));
    const auto thumbnail = QImage::fromData(QByteArray::fromBase64(data.mid(data.indexOf(',') + 1)), "JPEG");
    EXPECT_EQ(thumbnail.size(), QSize(640, 960));
}

TEST(TranslationServiceTest, ConnectivityReportsTheTranslatedSampleWithoutReflectedCredentials) {
    LocalHttpServer server([](QTcpSocket& socket, const TestRequest&) {
        LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("[\"你好，Swooframe！test-token\"]")));
    });
    auto request = aiRequest(server);
    request.apiKey = "test-token";
    const auto report = createTranslatorService()->verifyConnectivity(request);
    ASSERT_TRUE(report.ok) << report.message;
    EXPECT_EQ(report.httpStatus, 200);
    EXPECT_EQ(report.message, "你好，Swooframe！[已隐藏]");
    ASSERT_EQ(server.requests.size(), 1u);
    EXPECT_EQ(sources(server.requests.front()), (QJsonArray{"Hello, Swooframe!"}));
}

TEST(TranslationServiceTest, ConnectivityUsesSampleAndReportsStatusWithoutReflectedSecrets) {
    LocalHttpServer server([](QTcpSocket& socket, const TestRequest&) {
        LocalHttpServer::send(socket, R"({"error":{"message":"test-token and screenshot were echoed"}})", 429);
    });
    auto request = aiRequest(server);
    const auto service = createTranslatorService();
    const auto report = service->verifyConnectivity(request);
    EXPECT_FALSE(report.ok);
    EXPECT_EQ(report.httpStatus, 429);
    EXPECT_EQ(report.message.find("test-token"), std::string::npos);
    ASSERT_EQ(server.requests.size(), 1u);
    EXPECT_EQ(sources(server.requests.front()), (QJsonArray{"Hello, Swooframe!"}));
}

TEST(TranslationServiceTest, HttpProxyRoutesNonLocalRequestsAndRedirectRemainsLocal) {
    LocalHttpServer proxy([](QTcpSocket& socket, const TestRequest&) {
        LocalHttpServer::headers(socket, 307, "text/plain", 0, "Location: http://example.invalid/redirect\r\n");
        socket.flush();
    });
    auto request = aiRequest(proxy);
    request.apiBaseUrl = "http://example.invalid";
    request.proxy = {ProxyMode::Http, proxy.url()};
    const auto report = createTranslatorService()->verifyConnectivity(request);
    EXPECT_FALSE(report.ok);
    EXPECT_EQ(report.httpStatus, 307);
    ASSERT_EQ(proxy.requests.size(), 1u);
    EXPECT_TRUE(proxy.requests.front().header.startsWith("POST http://example.invalid/v1/chat/completions HTTP/"));
}


TEST(TranslationServiceTest, LocalOllamaUsesOfflineOcrWhenTheRequestContainsOnlyAnImage) {
    const auto weights = qEnvironmentVariable("SWOOFRAME_OCR_MODEL_DIR") + "/PP-OCRv6_det_small.onnx";
    if (!QFile::exists(weights)) GTEST_SKIP() << "Pinned offline model files are unavailable";
    const auto image = QImage("../m3/fixtures/english.png").convertToFormat(QImage::Format_RGBA8888);
    ASSERT_FALSE(image.isNull());
    LocalHttpServer server([](QTcpSocket& socket, const TestRequest& request) {
        QJsonArray translations;
        const auto lines = sources(request);
        for (qsizetype i = 0; i < lines.size(); ++i) translations.append(QStringLiteral("\u7ffb\u8bd1"));
        LocalHttpServer::send(socket,
            LocalHttpServer::reply(QString::fromUtf8(QJsonDocument(translations).toJson(QJsonDocument::Compact))));
    });
    auto request = aiRequest(server);
    request.provider = TranslateProviderKind::LocalOllama;
    request.apiKey.clear();
    request.modelName.clear();
    request.precomputedOcr.clear();
    request.image = ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    request.sourceLang = "en-US";
    const auto engine = createTranslatorService();
    const auto translated = engine->translate(request);
    ASSERT_TRUE(translated.ok) << translated.errorMessage;
    ASSERT_FALSE(translated.blocks.empty());
    EXPECT_NE(translated.blocks[0].sourceText.find("Swooframe"), std::string::npos);
    EXPECT_TRUE(translated.blocks[0].bounds.contains({65, 75}));
    ASSERT_EQ(server.requests.size(), 1u);
    EXPECT_EQ(server.requests[0].json().value("model").toString(), QStringLiteral("qwen2.5:7b"));
    EXPECT_FALSE(server.requests[0].header.contains("Authorization:"));
    EXPECT_TRUE(engine->translate(request).fromCache);
    EXPECT_EQ(server.requests.size(), 1u);
}

TEST(TranslationServiceTest, Socks5ForwardsThroughLoopbackWithRemoteHostResolution) {
    QTcpServer server;
    ASSERT_TRUE(server.listen(QHostAddress::LocalHost, 0));
    QByteArray destination;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [&, socket, pending = QByteArray{}, stage = 0]() mutable {
            pending += socket->readAll();
            if (stage == 0 && pending.size() >= 2 && pending.size() >= 2 + static_cast<unsigned char>(pending[1])) {
                pending.remove(0, 2 + static_cast<unsigned char>(pending[1]));
                socket->write(QByteArray::fromHex("0500"));
                stage = 1;
            }
            if (stage == 1 && pending.size() >= 5) {
                ASSERT_EQ(pending[3], '\x03'); // Domain address, DNS resolution belongs to the proxy.
                const auto count = static_cast<unsigned char>(pending[4]);
                if (pending.size() < 7 + count) return;
                destination = pending.mid(5, count);
                pending.remove(0, 7 + count);
                socket->write(QByteArray::fromHex("050000017f0000010000"));
                stage = 2;
            }
            if (stage == 2 && pending.contains("\r\n\r\n")) {
                LocalHttpServer::send(*socket, LocalHttpServer::reply(QStringLiteral("[\"a\",\"b\"]")));
                stage = 3;
            }
            socket->flush();
        });
    });
    TranslateRequest request;
    request.provider = TranslateProviderKind::OpenAiCompatible;
    request.apiBaseUrl = "http://translation.invalid/v1";
    request.apiKey = "test-token";
    request.modelName = "other-model";
    request.precomputedOcr = {{"one", {}, {}}, {"two", {}, {}}};
    request.proxy = {ProxyMode::Socks5, "127.0.0.1:" + std::to_string(server.serverPort())};
    const auto result = createTranslatorService()->translate(request);
    ASSERT_TRUE(result.ok) << result.errorMessage;
    EXPECT_EQ(destination, "translation.invalid");
    EXPECT_EQ(result.fullTranslatedText, "a\nb");
}

}  // namespace
