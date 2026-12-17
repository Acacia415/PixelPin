#pragma once

#include <memory>

#include <QLocalServer>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QStringList>

namespace swooframe::contracts { struct StoragePolicyInfo; }

namespace swooframe::app {

[[nodiscard]] QString singleInstanceKey(const contracts::StoragePolicyInfo& storage);

class SingleInstanceIpc final : public QObject {
    Q_OBJECT

public:
    explicit SingleInstanceIpc(const QString& instanceKey, QObject* parent = nullptr);
    ~SingleInstanceIpc() override;

    [[nodiscard]] bool acquirePrimary(int timeoutMs = 50);
    [[nodiscard]] bool sendArgumentsToPrimary(const QStringList& arguments, int timeoutMs = 1500) const;
    [[nodiscard]] QString lockFilePath() const;

signals:
    void secondaryArgumentsReceived(const QStringList& arguments);

private slots:
    void handleIncomingConnection();

private:
    QString instanceKey_;
    QString serverName_;
    std::unique_ptr<QLockFile> lockFile_;
    std::unique_ptr<QLocalServer> server_;
};

}  // namespace swooframe::app
