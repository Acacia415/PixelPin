#include "release_updates.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

#include <QAbstractButton>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>

namespace pixelpin::app {
namespace {

QString plainVersion(QString version) {
    version = version.trimmed();
    if (version.startsWith(u'v', Qt::CaseInsensitive)) version.remove(0, 1);
    return version;
}

auto localVersionKey(const QString& version) {
    const auto text = plainVersion(version);
    const auto separator = text.indexOf(u'-');
    const auto suffix = separator < 0 ? QString{} : text.mid(separator + 1);
    const auto fields = (separator < 0 ? text : text.left(separator)).split(u'.');
    return std::tuple{fields.value(0).toInt(), fields.value(1).toInt(), fields.value(2).toInt(),
                      suffix.isEmpty(), suffix};
}

}  // namespace

ReleaseUpdates::ReleaseUpdates(contracts::IUpdateCoordinator& coordinator, const contracts::ISettingsStore& settingsStore,
                               QString version, bool installed, CanPrompt canPrompt, Install install)
    : coordinator_(coordinator), settingsStore_(settingsStore), version_(std::move(version)), installed_(installed),
      canPrompt_(std::move(canPrompt)), install_(std::move(install)) {
    pool_.setMaxThreadCount(1);
    periodic_.setInterval(6 * 60 * 60 * 1000);
    connect(&periodic_, &QTimer::timeout, this, &ReleaseUpdates::checkAutomatically);
    promptRetry_.setInterval(1500);
    connect(&promptRetry_, &QTimer::timeout, this, &ReleaseUpdates::prompt);
}

ReleaseUpdates::~ReleaseUpdates() {
    shutdown();
    pool_.clear();
    pool_.waitForDone();
}

void ReleaseUpdates::shutdown() {
    periodic_.stop();
    automaticAllowed_ = false;
    cancelOperation();
}

void ReleaseUpdates::configure(int mode, int channel, bool allowAutomatic) {
    const bool channelChanged = configured_ && channel_ != channel;
    if (channelChanged || (automatic_ && mode == 0)) cancelOperation();
    if (channelChanged) {
        setSkippedVersion({});
        setLocalUpdateAvailable(false);
    }
    configured_ = true;
    mode_ = mode;
    channel_ = channel;
    automaticAllowed_ = installed_ && allowAutomatic;
    if (!automaticAllowed_ || mode_ == 0) {
        periodic_.stop();
    } else if (!periodic_.isActive()) {
        periodic_.start();
        QTimer::singleShot(900, this, &ReleaseUpdates::checkAutomatically);
    }
}

void ReleaseUpdates::checkManually() { check(false); }

void ReleaseUpdates::checkAutomatically() {
    if (automaticAllowed_ && mode_ != 0 && !offer_) check(true);
}

void ReleaseUpdates::check(bool automatic) {
    if (checkLocalManifest(automatic)) return;
    setLocalUpdateAvailable(false);
    if (checking_ || downloading_) {
        if (!automatic) {
            if (downloading_) showProgress();
            else emit statusChanged(QStringLiteral("正在检查更新…"), true);
        }
        return;
    }
    if (offer_) {
        prompt();
        return;
    }
    auto stop = (stop_ = std::stop_source{}).get_token();
    checking_ = true;
    automatic_ = automatic;
    const bool prerelease = channel_ != 0;
    if (!automatic) emit statusChanged(QStringLiteral("正在检查更新…"), true);
    pool_.start([this, stop, prerelease, automatic] {
        contracts::ReleaseInfo result;
        try {
            result = coordinator_.checkForUpdates(version_.toStdString(), prerelease, stop);
        } catch (...) {
            QMetaObject::invokeMethod(this, [this, stop, automatic] {
                if (stop.stop_requested()) return;
                checking_ = false;
                if (!automatic) emit statusChanged(QStringLiteral("未能检查更新，请重试。"), false);
            }, Qt::QueuedConnection);
            return;
        }
        QMetaObject::invokeMethod(this, [this, stop, automatic, result = std::move(result)]() mutable {
            if (stop.stop_requested()) return;
            checking_ = false;
            const auto candidate = plainVersion(QString::fromStdString(result.latestVersion));
            if (!result.updateAvailable || candidate.isEmpty()) {
                if (!automatic) emit statusChanged(QStringLiteral("当前渠道没有可安装的更新（v%1）。").arg(version_), true);
                return;
            }
            if (automatic && (candidate == plainVersion(skippedVersion()) || candidate == plainVersion(failedVersion())))
                return;
            offer_ = std::move(result);
            emit statusChanged(QStringLiteral("发现新版本 v%1").arg(candidate), true);
            if (automatic && mode_ == 1) download(false);
            else prompt();
        }, Qt::QueuedConnection);
    });
}

bool ReleaseUpdates::checkLocalManifest(bool automatic) {
    const auto path = settingsStore_.storagePolicy().dataDirectory / "release_manifest.json";
    if (!settingsStore_.isStoragePathAllowed(path, true)) return false;
    const QString filePath = QString::fromStdU16String(path.u16string());
    if (!QFileInfo(filePath).isFile()) return false;

    QFile file(filePath);
    QString latest;
    if (file.open(QIODevice::ReadOnly)) {
        const auto channels = QJsonDocument::fromJson(file.readAll()).object()
                                  .value(QStringLiteral("channels")).toObject();
        latest = channels.value(QString::number(channel_)).toString().trimmed();
    }
    const bool available = localVersionKey(latest) > localVersionKey(version_) && latest != skippedVersion();
    cancelOperation();
    setLocalUpdateAvailable(available);
    if (!automatic) {
        const QString channelLabel = channel_ == 1 ? QStringLiteral("测试版")
            : channel_ == 2 ? QStringLiteral("开发版") : QStringLiteral("正式版");
        emit statusChanged(available ? QStringLiteral("发现新版本 v%1（%2，纯本地清单检测）").arg(latest, channelLabel)
                                    : QStringLiteral("当前已是最新版本 v%1（%2）").arg(version_, channelLabel), true);
    }
    return true;
}

void ReleaseUpdates::setLocalUpdateAvailable(bool available) {
    if (localUpdateAvailable_ == available) return;
    localUpdateAvailable_ = available;
    emit localUpdateAvailabilityChanged(available);
}

void ReleaseUpdates::download(bool installWhenReady) {
    if (!offer_ || downloading_) return;
    const auto digest = QString::fromStdString(offer_->expectedSha256).toLower();
    static const QRegularExpression sha256(QStringLiteral("^[0-9a-f]{64}$"));
    if (!sha256.match(digest).hasMatch()) {
        emit statusChanged(QStringLiteral("更新包缺少有效的 SHA-256 校验值。"), false);
        return;
    }
    const auto output = settingsStore_.storagePolicy().dataDirectory /
        (QStringLiteral("updates/package-%1.exe").arg(digest).toStdWString());
    if (!settingsStore_.isStoragePathAllowed(output, true)) {
        emit statusChanged(QStringLiteral("无法在当前数据目录保存安装包。"), false);
        return;
    }

    downloading_ = true;
    installingWhenReady_ = installWhenReady;
    percent_ = 0;
    const auto stop = (stop_ = std::stop_source{}).get_token();
    if (installWhenReady) showProgress();
    pool_.start([this, stop, output, release = *offer_] {
        const auto progress = [this, stop](const contracts::UpdateProgress& report) {
            if (stop.stop_requested()) return;
            QMetaObject::invokeMethod(this, [this, stop, report] {
                if (!stop.stop_requested()) receiveProgress(report);
            }, Qt::QueuedConnection);
        };
        bool ok = false;
        try { ok = coordinator_.downloadAndVerify(release, output, progress, stop); } catch (...) {}
        QMetaObject::invokeMethod(this, [this, stop, output, ok] {
            if (stop.stop_requested()) return;
            downloading_ = false;
            closeProgress();
            if (!ok) {
                if (!automatic_ || installingWhenReady_)
                    emit statusChanged(QStringLiteral("下载或 SHA-256 校验失败。"), false);
                return;
            }
            verifiedPath_ = QString::fromStdU16String(output.u16string());
            if (installingWhenReady_) launchInstaller();
            else prompt();
        }, Qt::QueuedConnection);
    });
}

void ReleaseUpdates::prompt() {
    if (!offer_ || offerDialog_ || checking_ || downloading_) {
        promptRetry_.stop();
        return;
    }
    if (canPrompt_ && !canPrompt_()) {
        if (!promptRetry_.isActive()) promptRetry_.start();
        return;
    }
    promptRetry_.stop();
    const bool ready = !verifiedPath_.isEmpty();
    if (ready && installingWhenReady_) {
        launchInstaller();
        return;
    }
    auto* dialog = new QMessageBox(QMessageBox::Information, QStringLiteral("PixelPin 更新"),
        QStringLiteral("发现新版本 v%1").arg(plainVersion(QString::fromStdString(offer_->latestVersion))));
    offerDialog_ = dialog;
    dialog->setObjectName(QStringLiteral("releaseOffer"));
    dialog->setTextFormat(Qt::PlainText);
    dialog->setInformativeText(ready ? QStringLiteral("安装包已下载并完成校验。")
                                    : QStringLiteral("可从这里下载 Windows 安装包。"));
    const auto acceptLabel = installed_ ? (ready ? QStringLiteral("安装并重启") : QStringLiteral("下载并安装"))
                                        : (ready ? QStringLiteral("查看保存位置") : QStringLiteral("下载安装包"));
    auto* install = dialog->addButton(acceptLabel, QMessageBox::AcceptRole);
    auto* later = dialog->addButton(QStringLiteral("稍后"), QMessageBox::RejectRole);
    dialog->setDefaultButton(later);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QMessageBox::finished, this, [this, dialog, install, later] {
        offerDialog_.clear();
        if (!offer_) return;
        if (dialog->clickedButton() == install) {
            automatic_ = false;
            if (verifiedPath_.isEmpty()) download(true);
            else launchInstaller();
        } else if (dialog->clickedButton() == later) {
            setSkippedVersion(QString::fromStdString(offer_->latestVersion));
            offer_.reset();
            verifiedPath_.clear();
        }
    });
    dialog->open();
}

void ReleaseUpdates::launchInstaller() {
    if (!offer_ || verifiedPath_.isEmpty()) return;
    if (canPrompt_ && !canPrompt_()) {
        installingWhenReady_ = true;
        if (!promptRetry_.isActive()) promptRetry_.start();
        return;
    }
    installingWhenReady_ = false;
    if (!installed_) {
        emit statusChanged(QStringLiteral("安装包已下载到 %1").arg(QDir::toNativeSeparators(verifiedPath_)), true);
        return;
    }
    const std::filesystem::path file(verifiedPath_.toStdU16String());
    if (!coordinator_.stageTransactionalUpdate(file) || !install_ || !install_(verifiedPath_, *offer_))
        emit statusChanged(QStringLiteral("无法启动安装程序，请重新尝试。"), false);
}

void ReleaseUpdates::showProgress() {
    if (progressDialog_) return;
    auto* dialog = new QProgressDialog(QStringLiteral("正在下载更新…"), QStringLiteral("取消下载"), 0, 100);
    progressDialog_ = dialog;
    dialog->setWindowTitle(QStringLiteral("PixelPin 更新"));
    dialog->setAutoClose(false);
    dialog->setAutoReset(false);
    dialog->setMinimumDuration(0);
    dialog->setValue(percent_);
    connect(dialog, &QProgressDialog::canceled, this, [this] {
        stop_.request_stop();
        downloading_ = false;
        installingWhenReady_ = false;
        closeProgress();
        emit statusChanged(QStringLiteral("已取消更新下载。"), true);
    });
    dialog->show();
}

void ReleaseUpdates::closeProgress() {
    const auto dialog = std::exchange(progressDialog_, {});
    if (!dialog) return;
    dialog->hide();
    dialog->deleteLater();
}

void ReleaseUpdates::receiveProgress(const contracts::UpdateProgress& progress) {
    if (!progress.totalBytes) return;
    percent_ = std::clamp(int(100.0 * double(progress.downloadedBytes) / double(progress.totalBytes)), 0, 100);
    if (progressDialog_) {
        progressDialog_->setLabelText(progress.sha256Verified ? QStringLiteral("安装包已校验")
            : QStringLiteral("正在下载更新 %1%").arg(percent_));
        progressDialog_->setValue(percent_);
    }
}

void ReleaseUpdates::cancelOperation() {
    stop_.request_stop();
    checking_ = downloading_ = installingWhenReady_ = false;
    offer_.reset();
    verifiedPath_.clear();
    promptRetry_.stop();
    closeProgress();
    if (offerDialog_) offerDialog_->reject();
}

}  // namespace pixelpin::app
