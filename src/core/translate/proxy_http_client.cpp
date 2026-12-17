#include "translation_internal.hpp"

#include <exception>

#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace swooframe::core::translation {
namespace {

class RequestProxyFactory final : public QNetworkProxyFactory {
public:
    explicit RequestProxyFactory(QNetworkProxy fixed) : fixed_(std::move(fixed)) {}

    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override {
        if (loopback(query.url())) return {QNetworkProxy::NoProxy};
        if (fixed_.type() != QNetworkProxy::DefaultProxy) return {fixed_};
        auto choices = systemProxyForQuery(query);
        if (choices.isEmpty()) choices.append(QNetworkProxy::NoProxy);
        return choices;
    }

private:
    QNetworkProxy fixed_;
};

}  // namespace

bool loopback(const QUrl& url) {
    return url.host().compare("localhost", Qt::CaseInsensitive) == 0 || QHostAddress(url.host()).isLoopback();
}

QNetworkProxy configuredProxy(const ProxyConfig& proxy) {
    if (proxy.mode == ProxyMode::Direct) return QNetworkProxy::NoProxy;
    if (proxy.mode == ProxyMode::System) return QNetworkProxy::DefaultProxy;
    if (proxy.mode != ProxyMode::Http && proxy.mode != ProxyMode::Socks5) throw ServiceError("Invalid translation proxy mode");
    const bool socks = proxy.mode == ProxyMode::Socks5;
    const auto address = QString::fromStdString(proxy.address).trimmed();
    QString host, username, password;
    int port = -1;
    if (address.startsWith(u'{')) {
        const auto json = QJsonDocument::fromJson(address.toUtf8()).object();
        host = json.value("host").toString().trimmed();
        port = json.value("port").toInt(-1);
        username = json.value("username").toString();
        password = json.value("password").toString();
    } else {
        const QUrl url(address.contains("://") ? address : (socks ? "socks5://" : "http://") + address, QUrl::StrictMode);
        if (!url.isValid() || url.hasQuery() || url.hasFragment() || (!url.path().isEmpty() && url.path() != "/") ||
            (socks ? (url.scheme() != "socks5" && url.scheme() != "socks5h") : url.scheme() != "http"))
            throw ServiceError("Invalid translation proxy address");
        host = url.host();
        port = url.port();
        username = url.userName();
        password = url.password();
    }
    const auto invalidHost = std::any_of(host.begin(), host.end(), [](QChar c) {
        return c.isSpace() || c.unicode() <= 32 || c == u'/' || c == u'\\' || c == u'@';
    });
    if (host.isEmpty() || invalidHost || port < 1 || port > 65535)
        throw ServiceError("Translation proxy requires a host and port");
    return QNetworkProxy(socks ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy,
                         host, static_cast<quint16>(port), username, password);
}

void checkStop(std::stop_token stop) {
    if (stop.stop_requested()) throw ServiceError("Translation cancelled");
}

HttpClient::HttpClient(const ProxyConfig& proxy) {
    if (!QCoreApplication::instance()) throw ServiceError("Translation requires a Qt event dispatcher");
    manager_ = std::make_unique<QNetworkAccessManager>();
    manager_->setProxyFactory(new RequestProxyFactory(configuredProxy(proxy)));
}

HttpClient::~HttpClient() = default;

Response HttpClient::post(const Post& input, std::chrono::milliseconds timeout, qsizetype maxBytes,
                          std::stop_token stop, const OnData& onSse) {
    checkStop(stop);
    QNetworkRequest request(input.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setHeader(QNetworkRequest::ContentTypeHeader, input.contentType);
    request.setRawHeader("Accept", input.stream ? "text/event-stream, application/json" : "application/json");
    request.setRawHeader("User-Agent", "Swooframe");
    if (!input.authorization.isEmpty()) request.setRawHeader("Authorization", input.authorization);
    std::unique_ptr<QNetworkReply> reply(manager_->post(request, input.body));

    QEventLoop loop;
    QTimer interrupt;
    interrupt.setInterval(15);
    QTimer deadline;
    deadline.setSingleShot(true);
    Response result;
    qsizetype received = 0;
    bool tooLarge = false, timedOut = false;
    std::exception_ptr exception;
    const auto headers = [&] {
        result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        result.contentType = reply->rawHeader("Content-Type").toLower();
    };
    const auto consume = [&] {
        if (!reply->bytesAvailable() || tooLarge || exception || stop.stop_requested()) return;
        headers();
        const auto bytes = reply->read(maxBytes - received + 1);
        received += bytes.size();
        if (received > maxBytes) {
            tooLarge = true;
            reply->abort();
            return;
        }
        try {
            if (onSse && result.status >= 200 && result.status < 300 &&
                result.contentType.contains("text/event-stream")) onSse(bytes);
            else result.body += bytes;
        } catch (...) {
            exception = std::current_exception();
            reply->abort();
        }
    };

    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, consume);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&interrupt, &QTimer::timeout, &loop, [&] { if (stop.stop_requested()) reply->abort(); });
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] { timedOut = true; reply->abort(); });
    interrupt.start();
    deadline.start(timeout);
    if (!reply->isFinished()) loop.exec(QEventLoop::ExcludeUserInputEvents);
    if (!reply->isFinished()) {
        reply->abort();
        throw ServiceError("Translation event loop was interrupted", result.status);
    }
    consume();
    headers();

    checkStop(stop);
    if (exception) std::rethrow_exception(exception);
    if (tooLarge) throw ServiceError("Translation response exceeded the size limit", result.status);
    if (timedOut) throw ServiceError("Translation request timed out", result.status);
    if (!result.status || (result.status < 400 && reply->error() != QNetworkReply::NoError))
        throw ServiceError("Translation connection failed", result.status);
    if (result.status >= 300 && result.status < 400)
        throw ServiceError("Translation endpoint returned a redirect", result.status);
    return result;
}

}  // namespace swooframe::core::translation
