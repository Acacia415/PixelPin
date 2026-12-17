#include "single_instance_ipc.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::app {

namespace {

QString computeServerName(const QString& key) {
    const QByteArray digest = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    return QStringLiteral("swooframe_ipc_") + QString::fromLatin1(digest);
}

}  // namespace

QString singleInstanceKey(const contracts::StoragePolicyInfo& storage) {
    if (!storage.isPortableMode || storage.dataDirectory.empty()) {
        return QStringLiteral("SwooframeNative_DefaultInstance");
    }
    const QDir dataDir(QString::fromStdU16String(storage.dataDirectory.u16string()));
    QString path = dataDir.canonicalPath();
    if (path.isEmpty()) path = QDir::cleanPath(dataDir.absolutePath());
#ifdef _WIN32
    path = path.toCaseFolded();
#endif
    return QStringLiteral("SwooframeNative_PortableInstance:") + path;
}

SingleInstanceIpc::SingleInstanceIpc(const QString& instanceKey, QObject* parent)
    : QObject(parent),
      instanceKey_(instanceKey),
      serverName_(computeServerName(instanceKey)) {
    const QString lockPath = QDir::temp().filePath(serverName_ + QStringLiteral(".lock"));
    lockFile_ = std::make_unique<QLockFile>(lockPath);
    lockFile_->setStaleLockTime(0);
}

SingleInstanceIpc::~SingleInstanceIpc() {
    if (server_) {
        server_->close();
    }
    if (lockFile_ && lockFile_->isLocked()) {
        lockFile_->unlock();
    }
}

bool SingleInstanceIpc::acquirePrimary(int timeoutMs) {
    if (!lockFile_->tryLock(timeoutMs)) {
        return false;
    }
    QLocalServer::removeServer(serverName_);
    server_ = std::make_unique<QLocalServer>();
    connect(server_.get(), &QLocalServer::newConnection, this, &SingleInstanceIpc::handleIncomingConnection);
    return server_->listen(serverName_);
}

bool SingleInstanceIpc::sendArgumentsToPrimary(const QStringList& arguments, int timeoutMs) const {
    QLocalSocket socket;
    socket.connectToServer(serverName_);
    QElapsedTimer timer;
    timer.start();
    while (socket.state() != QLocalSocket::ConnectedState && timer.elapsed() < timeoutMs) {
        if (socket.waitForConnected(15)) {
            break;
        }
        if (QCoreApplication::instance()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        if (socket.state() == QLocalSocket::UnconnectedState) {
            break;
        }
    }
    if (socket.state() != QLocalSocket::ConnectedState) {
        return false;
    }
    QJsonArray arr;
    for (const QString& arg : arguments) {
        arr.append(arg);
    }
    const QByteArray payload = QJsonDocument(arr).toJson(QJsonDocument::Compact) + '\n';
    if (socket.write(payload) < 0) {
        return false;
    }
    socket.flush();
    while (socket.bytesToWrite() > 0 && timer.elapsed() < timeoutMs) {
        if (socket.waitForBytesWritten(15)) {
            break;
        }
        if (QCoreApplication::instance()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
    }
    if (QCoreApplication::instance()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    socket.disconnectFromServer();
    return true;
}

QString SingleInstanceIpc::lockFilePath() const {
    return lockFile_ ? lockFile_->fileName() : QString();
}

void SingleInstanceIpc::handleIncomingConnection() {
    while (server_ && server_->hasPendingConnections()) {
        QLocalSocket* client = server_->nextPendingConnection();
        if (!client) {
            continue;
        }
        auto readPayload = [this, client]() {
            if (client->bytesAvailable() <= 0) {
                return;
            }
            const QByteArray raw = client->readAll().trimmed();
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            if (doc.isArray()) {
                QStringList args;
                for (const QJsonValue& v : doc.array()) {
                    args.push_back(v.toString());
                }
                emit secondaryArgumentsReceived(args);
            }
            client->disconnectFromServer();
        };
        connect(client, &QLocalSocket::readyRead, this, readPayload);
        connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        if (client->bytesAvailable() > 0) {
            readPayload();
        }
    }
}

}  // namespace swooframe::app
