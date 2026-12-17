#include "release_internal.hpp"

#include <chrono>

#include <QCoreApplication>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QTimer>

namespace swooframe::core::updates {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

class SystemProxy final : public QNetworkProxyFactory {
public:
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override {
        auto proxies = systemProxyForQuery(query);
        if (proxies.isEmpty()) proxies.append(QNetworkProxy::NoProxy);
        return proxies;
    }
};

struct Reply {
    QUrl redirect;
    bool success = false;
};

Reply get(QNetworkAccessManager& manager, const FetchRequest& input, const QUrl& url, Clock::time_point end,
          std::stop_token stop, const Receive& receive) {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(15s);
    request.setRawHeader("User-Agent", "Swooframe-Native");
    request.setRawHeader("Accept", input.metadata ? "application/vnd.github+json" : "application/octet-stream");
    request.setRawHeader("Accept-Encoding", "identity");
    if (url.host() == "api.github.com") request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");

    QEventLoop loop;
    std::unique_ptr<QNetworkReply> reply(manager.get(request));
    reply->setReadBufferSize(256 * 1024);
    QTimer timer;
    timer.setInterval(25ms);
    uint64_t received = 0;
    bool rejected = false;
    const auto drain = [&] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200) {
            reply->readAll();
            return;
        }
        const auto length = reply->header(QNetworkRequest::ContentLengthHeader);
        if (length.isValid() && length.toULongLong() > input.cap) rejected = true;
        while (!rejected && reply->bytesAvailable() > 0) {
            const auto chunk = reply->read(128 * 1024);
            if (chunk.isEmpty()) break;
            const auto bytes = static_cast<uint64_t>(chunk.size());
            if (stop.stop_requested() || bytes > input.cap - received || Clock::now() >= end) {
                rejected = true;
                break;
            }
            try { rejected = !receive(chunk); }
            catch (...) { rejected = true; }
            received += bytes;
        }
        if (rejected && !reply->isFinished()) reply->abort();
    };
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (stop.stop_requested() || Clock::now() >= end) {
            rejected = true;
            reply->abort();
        }
    });
    timer.start();
    if (!reply->isFinished()) loop.exec(QEventLoop::ExcludeUserInputEvents);
    if (rejected || stop.stop_requested() || Clock::now() >= end) return {};
    drain();
    if (rejected || reply->error() != QNetworkReply::NoError) return {};
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 200) return {{}, true};
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        const auto location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!location.isEmpty()) return {url.resolved(location), false};
    }
    return {};
}

}  // namespace

bool trustedUrl(const QUrl& url, const QString& repo, bool metadata) {
    if (!url.isValid() || url.scheme() != "https" || url.port(-1) != -1 ||
        url.authority().contains(u'@') || url.hasFragment()) return false;
    const auto host = url.host();
    if (metadata) {
        const auto root = QStringLiteral("/repos/") + repo + QStringLiteral("/releases");
        return host == "api.github.com" && (url.path() == root || url.path() == root + QStringLiteral("/latest"));
    }
    if (host == "release-assets.githubusercontent.com" || host == "objects.githubusercontent.com") return true;
    return host == "github.com" && !url.hasQuery() &&
           url.path().startsWith(u'/' + repo + QStringLiteral("/releases/download/"));
}

bool fetchRelease(const FetchRequest& request, const QString& repo, std::stop_token stop, const Receive& receive) {
    if (!QCoreApplication::instance()) return false;
    QNetworkAccessManager manager;
    manager.setProxyFactory(new SystemProxy);
    const auto end = Clock::now() + (request.metadata ? 10s : 900s);
    auto url = request.url;
    for (int hop = 0; hop < 6 && !stop.stop_requested() && Clock::now() < end; ++hop) {
        if (!trustedUrl(url, repo, request.metadata)) return false;
        const auto reply = get(manager, request, url, end, stop, receive);
        if (reply.success) return true;
        if (reply.redirect.isEmpty()) return false;
        url = reply.redirect;
    }
    return false;
}

}  // namespace swooframe::core::updates
