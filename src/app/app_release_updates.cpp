#include "app_controller.hpp"
#include "release_updates.hpp"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

#include "ui/overlay/capture_session.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

namespace swooframe::app {

void AppController::setupReleaseUpdates(bool allowAutomatic) {
    if (!services_.updater || !services_.settings) return;
    automaticReleaseChecks_ = allowAutomatic && !qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION")
        && qEnvironmentVariable("SWOOFRAME_ENFORCE_DRIVE").isEmpty()
        && QGuiApplication::platformName() != QStringLiteral("offscreen");
    if (!releaseUpdates_) {
        const auto installation = QCoreApplication::applicationDirPath();
        const bool installed = QFileInfo::exists(QDir(installation).filePath(QStringLiteral("Uninstall.exe")));
        const auto version = QCoreApplication::applicationVersion();
        releaseUpdates_ = std::make_unique<ReleaseUpdates>(*services_.updater, *services_.settings,
            version.isEmpty() ? QStringLiteral(SWOOFRAME_VERSION) : version, installed,
            [this] {
                return (!activeCapture_ || !activeCapture_->isActive())
                    && activeRecorder_.isNull() && activeLongShot_.isNull() && !exitPending_;
            },
            [this, installation](const QString& installer, const contracts::ReleaseInfo& release) {
#ifdef _WIN32
                QProcess setup;
                setup.setProgram(installer);
                const auto args = QStringLiteral("/S /UPDATE=%1 /EXPECTED_SHA256=%2 /PACKAGE_PATH=\"%3\" /D=%4")
                    .arg(QCoreApplication::applicationPid())
                    .arg(QString::fromStdString(release.expectedSha256),
                         QDir::toNativeSeparators(installer), QDir::toNativeSeparators(installation));
                setup.setNativeArguments(args);
                if (!setup.startDetached()) return false;
                requestQuit();
                return true;
#else
                Q_UNUSED(installer);
                Q_UNUSED(release);
                return false;
#endif
            });
        connect(releaseUpdates_.get(), &ReleaseUpdates::statusChanged, this, [this](const QString& text, bool success) {
            if (settingsDialog_) settingsDialog_->showUpdateStatus(text, success);
            if (!success && (!settingsDialog_ || !settingsDialog_->isVisible()))
                ui::showReleaseNotice(text, false);
        });
        connect(releaseUpdates_.get(), &ReleaseUpdates::localUpdateAvailabilityChanged, this, [this](bool available) {
            if (settingsDialog_) settingsDialog_->setLocalUpdateAvailable(available);
        });
        if (settingsDialog_) {
            connect(settingsDialog_.get(), &ui::SettingsDialogShell::releaseCheckRequested,
                    releaseUpdates_.get(), &ReleaseUpdates::checkManually);
        }
    }
    syncReleasePreferences(currentSettings());
    if (!allowAutomatic && QCoreApplication::arguments().contains(QStringLiteral("--update-health")))
        releaseUpdates_->awaitInstallerCommit(QCoreApplication::applicationDirPath());
}

void ReleaseUpdates::awaitInstallerCommit(const QString& installation) {
    const QDir folder(installation);
    const auto backup = folder.filePath(QStringLiteral(".swooframe-update"));
    if (!QFileInfo(backup).isDir()) return;

    // A healthy process can still be rolled back. Only NSIS publishes the receipt on commit.
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this, timer, folder, backup, retries = 300]() mutable {
        if (--retries == 0) {
            timer->deleteLater();
            return;
        }
        if (QFileInfo::exists(backup) || folder.exists(QStringLiteral(".swooframe-update-failed"))) return;
        const auto path = folder.filePath(QStringLiteral(".swooframe-update-complete"));
        QFile receipt(path);
        if (!receipt.open(QIODevice::ReadOnly)) return;
        const auto version = QString::fromLatin1(receipt.read(64)).trimmed();
        receipt.close();
        if (version != version_ || (canPrompt_ && !canPrompt_())) return;
        if (!receipt.remove()) return;
        timer->stop();
        timer->deleteLater();
        const auto text = QStringLiteral("当前版本 v%1，已自动重启。").arg(version_);
        emit statusChanged(text, true);
        ui::showReleaseNotice(text);
    });
    timer->start(300);
}

void AppController::syncReleasePreferences(const contracts::SettingsData& settings) {
    if (releaseUpdates_) releaseUpdates_->configure(settings.upgrade_mode, settings.upgrade_type, automaticReleaseChecks_);
}

}  // namespace swooframe::app
