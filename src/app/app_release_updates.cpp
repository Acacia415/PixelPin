#include "app_controller.hpp"
#include "release_updates.hpp"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#include "ui/overlay/capture_session.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

namespace pixelpin::app {

void AppController::setupReleaseUpdates(bool allowAutomatic) {
    if (!services_.updater || !services_.settings) return;
    automaticReleaseChecks_ = allowAutomatic && !qEnvironmentVariableIsSet("PIXELPIN_DISABLE_HOST_SYSTEM_INTEGRATION")
        && qEnvironmentVariable("PIXELPIN_ENFORCE_DRIVE").isEmpty()
        && QGuiApplication::platformName() != QStringLiteral("offscreen");
    if (!releaseUpdates_) {
        const auto installation = QCoreApplication::applicationDirPath();
        const bool installed = QFileInfo::exists(QDir(installation).filePath(QStringLiteral("Uninstall.exe")));
        const auto version = QCoreApplication::applicationVersion();
        releaseUpdates_ = std::make_unique<ReleaseUpdates>(*services_.updater, *services_.settings,
            version.isEmpty() ? QStringLiteral("2.0.5") : version, installed,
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
            else if (!success) showTrayMessage(text, QSystemTrayIcon::Warning);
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
}

void AppController::syncReleasePreferences(const contracts::SettingsData& settings) {
    if (releaseUpdates_) releaseUpdates_->configure(settings.upgrade_mode, settings.upgrade_type, automaticReleaseChecks_);
}

}  // namespace pixelpin::app
