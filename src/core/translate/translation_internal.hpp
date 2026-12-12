#pragma once

#include <chrono>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>

#include <QByteArray>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QSize>
#include <QUrl>

#include "pixelpin/contracts/i_translator_service.hpp"

class QNetworkAccessManager;

namespace pixelpin::core::translation {

using namespace contracts;

class ServiceError : public std::runtime_error {
public:
    explicit ServiceError(std::string message, int status = 0)
        : std::runtime_error(std::move(message)), httpStatus(status) {}
    int httpStatus;
};

struct Post {
    QUrl url;
    QByteArray body;
    QByteArray contentType;
    QByteArray authorization;
    bool stream = false;
};

struct Response {
    QByteArray body;
    QByteArray contentType;
    int status = 0;
};

bool loopback(const QUrl& url);
QNetworkProxy configuredProxy(const ProxyConfig& config);
void checkStop(std::stop_token stop);

class HttpClient {
public:
    using OnData = std::function<void(QByteArrayView)>;
    explicit HttpClient(const ProxyConfig& proxy);
    ~HttpClient();

    Response post(const Post& request, std::chrono::milliseconds timeout, qsizetype maxBytes,
                  std::stop_token stop, const OnData& onSse = {});

private:
    std::unique_ptr<QNetworkAccessManager> manager_;
};

struct ChatConfig {
    QUrl endpoint;
    QString model;
    QByteArray key;
    QJsonObject options;
};

struct TextRow {
    QString source;
    QString translation;
};
using Rows = std::vector<TextRow>;
using RowUpdate = std::function<void(std::size_t, const TextRow&)>;
using ContentUpdate = std::function<void(QStringView)>;

ChatConfig chatConfig(const TranslateRequest& request);
QString completeChat(HttpClient& client, ChatConfig& config, const QJsonArray& messages, bool freeVision,
                     std::chrono::milliseconds timeout, std::stop_token stop, int& httpStatus,
                     const RowUpdate& onRow = {}, const ContentUpdate& onContent = {});
Rows translateChat(HttpClient& client, ChatConfig& config, const QJsonArray& messages, bool freeVision,
                   std::span<const OcrParagraph> sources, std::chrono::milliseconds timeout, std::stop_token stop,
                   int& httpStatus, const RowUpdate& onRow);
QJsonArray chatMessages(const TranslateRequest& request, const QString& sourceLang, const QString& targetLang,
                        std::span<const OcrParagraph> sources, bool vision, std::stop_token stop);
QString effectiveTarget(const TranslateRequest& request, std::span<const OcrParagraph> paragraphs);

struct PictureUpload {
    QByteArray jpeg;
    QSize original;
    QSize content;
};

PictureUpload preparePicture(const ImageBuffer& image, TranslateProviderKind provider, bool vision,
                             std::stop_token stop, int visionLongEdge = 960, int visionQuality = 75);
Post pictureRequest(const TranslateRequest& request, const PictureUpload& upload, const QString& target,
                    QByteArray salt, QByteArray timestamp);
TranslationOutcome parsePicture(const Response& response, TranslateProviderKind provider, const PictureUpload& upload,
                                bool verifying = false);
ImageBuffer probePicture();

}  // namespace pixelpin::core::translation
