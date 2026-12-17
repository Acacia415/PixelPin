#pragma once

#include <functional>
#include <optional>
#include <stop_token>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui { class ReleaseUpdateProgressDialog; }

namespace swooframe::app {

class ReleaseUpdates final : public QObject {
    Q_OBJECT

public:
    using CanPrompt = std::function<bool()>;
    using Install = std::function<bool(const QString&, const contracts::ReleaseInfo&)>;

    ReleaseUpdates(contracts::IUpdateCoordinator& coordinator, const contracts::ISettingsStore& settingsStore,
                   QString version, bool installed, CanPrompt canPrompt, Install install);
    ~ReleaseUpdates() override;

    void configure(int mode, int channel, bool allowAutomatic);
    void checkManually();
    void checkAutomatically();
    void shutdown();
    void awaitInstallerCommit(const QString& installation);
    [[nodiscard]] bool localUpdateAvailable() const noexcept { return localUpdateAvailable_; }

signals:
    void statusChanged(const QString& message, bool success);
    void localUpdateAvailabilityChanged(bool available);

private:
    void check(bool automatic);
    bool checkLocalManifest(bool automatic);
    void setLocalUpdateAvailable(bool available);
    void download(bool installWhenReady);
    void prompt();
    void launchInstaller();
    void showProgress();
    void closeProgress();
    void receiveProgress(const contracts::UpdateProgress& progress);
    void cancelOperation();
    QString skippedVersion() const;
    void setSkippedVersion(const QString& version);
    QString failedVersion() const;

    contracts::IUpdateCoordinator& coordinator_;
    const contracts::ISettingsStore& settingsStore_;
    QString version_;
    bool installed_;
    CanPrompt canPrompt_;
    Install install_;
    QThreadPool pool_;
    QTimer periodic_;
    QTimer promptRetry_;
    QPointer<ui::ReleaseUpdateProgressDialog> offerDialog_;
    QPointer<ui::ReleaseUpdateProgressDialog> progressDialog_;
    std::stop_source stop_;
    std::optional<contracts::ReleaseInfo> offer_;
    QString verifiedPath_;
    contracts::UpdateProgress progress_;
    int mode_ = 0, channel_ = 0;
    bool automaticAllowed_ = false;
    bool configured_ = false;
    bool automatic_ = false;
    bool checking_ = false;
    bool downloading_ = false;
    bool installingWhenReady_ = false;
    bool localUpdateAvailable_ = false;
};

}  // namespace swooframe::app
