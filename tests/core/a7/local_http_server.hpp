#pragma once

#include <functional>
#include <stdexcept>
#include <vector>

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>

struct TestRequest {
    QByteArray header;
    QByteArray body;

    QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
};

class LocalHttpServer {
public:
    using Handler = std::function<void(QTcpSocket&, const TestRequest&)>;

    explicit LocalHttpServer(Handler handler) : handler_(std::move(handler)) {
        if (!server_.listen(QHostAddress::LocalHost, 0)) throw std::runtime_error("Cannot start local test server");
        QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this] {
            while (auto* socket = server_.nextPendingConnection()) {
                ++connections;
                QObject::connect(socket, &QTcpSocket::readyRead, socket,
                                 [this, socket, buffer = QByteArray{}]() mutable {
                    buffer += socket->readAll();
                    for (;;) {
                        const auto end = buffer.indexOf("\r\n\r\n");
                        if (end < 0) return;
                        const auto headers = buffer.first(end);
                        qsizetype length = 0;
                        for (auto line : headers.split('\n')) {
                            if (line.toLower().startsWith("content-length:"))
                                length = line.mid(15).trimmed().toLongLong();
                        }
                        if (length < 0 || buffer.size() < end + 4 + length) return;
                        TestRequest request{headers, buffer.mid(end + 4, length)};
                        buffer.remove(0, end + 4 + length);
                        requests.push_back(request);
                        handler_(*socket, request);
                    }
                });
            }
        });
    }

    std::string url() const { return "http://127.0.0.1:" + std::to_string(server_.serverPort()); }

    static void headers(QTcpSocket& socket, int status, QByteArrayView type, qsizetype length,
                        QByteArrayView additional = {}) {
        auto raw = "HTTP/1.1 " + QByteArray::number(status) + " Result\r\nContent-Type: ";
        raw.append(type.data(), type.size());
        raw += "\r\nContent-Length: " + QByteArray::number(length) + "\r\n";
        if (!additional.isEmpty()) raw.append(additional.data(), additional.size());
        socket.write(raw + "\r\n");
    }

    static void send(QTcpSocket& socket, const QByteArray& body, int status = 200) {
        headers(socket, status, "application/json", body.size());
        socket.write(body);
        socket.flush();
    }

    static QByteArray reply(const QString& content) {
        return QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{
            {"message", QJsonObject{{"content", content}}}, {"finish_reason", "stop"}}}}}).toJson(QJsonDocument::Compact);
    }

    static QByteArray sse(const QString& fragment) {
        const auto delta = QJsonObject{{"content", fragment}, {"reasoning_content", "ignore internal reasoning"}};
        return "data: " + QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{{"delta", delta}}}}})
                             .toJson(QJsonDocument::Compact) + "\r\n\r\n";
    }

    std::vector<TestRequest> requests;
    int connections = 0;

private:
    Handler handler_;
    QTcpServer server_;
};
