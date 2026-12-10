#include "ui/settings/settings_dialog_shell.hpp"

#include <algorithm>
#include <filesystem>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

ReleaseUpdateProgressDialog::ReleaseUpdateProgressDialog(
    const contracts::ReleaseInfo& releaseInfo,
    contracts::IUpdateCoordinator* coordinator,
    contracts::ISettingsStore* settingsStore,
    QWidget* parent)
    : GlassDialog(parent, QStringLiteral("liquid")),
      release_(releaseInfo),
      coordinator_(coordinator),
      settingsStore_(settingsStore) {
    setObjectName(QStringLiteral("releaseUpdateProgressDialog"));
    setWindowTitle(QStringLiteral("PixelPin 版本更新"));
    resize(440, 230);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* heading = new QLabel(
        QStringLiteral("发现新版本 v%1（当前 v%2）")
            .arg(QString::fromStdString(release_.latestVersion),
                 QString::fromStdString(release_.currentVersion)),
        this);
    heading->setFont(labelFont(11.0, true));
    root->addWidget(heading);

    auto* notes = new QLabel(
        release_.releaseNotes.empty()
            ? QStringLiteral("包含性能优化与稳定性修复，安装失败支持原子事务回滚。")
            : QString::fromStdString(release_.releaseNotes),
        this);
    notes->setWordWrap(true);
    notes->setStyleSheet(QStringLiteral("color: #475569; font-size: 12px;"));
    root->addWidget(notes);

    progressBar_ = new QProgressBar(this);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    root->addWidget(progressBar_);

    auto* badgeRow = new QHBoxLayout();
    statusLabel_ = new QLabel(QStringLiteral("等待下载安装包..."), this);
    sha256Badge_ = new QLabel(QStringLiteral("SHA-256 待校验"), this);
    sha256Badge_->setStyleSheet(QStringLiteral("color: #64748b; font-size: 11px; font-weight: 600;"));
    badgeRow->addWidget(statusLabel_, 1);
    badgeRow->addWidget(sha256Badge_);
    root->addLayout(badgeRow);

    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    footer->addWidget(closeBtn);
    root->addLayout(footer);
}

bool ReleaseUpdateProgressDialog::runDownloadAndStage(const QString& destinationFilePath) {
    if (!coordinator_ || destinationFilePath.trimmed().isEmpty()) return false;
    const std::filesystem::path destFs(destinationFilePath.toStdWString());
    if (settingsStore_ && !settingsStore_->isStoragePathAllowed(destFs, true)) {
        statusLabel_->setText(QStringLiteral("更新包落盘路径违反磁盘沙盒策略"));
        emit updateFailed(statusLabel_->text());
        return false;
    }

    QDir().mkpath(QFileInfo(destinationFilePath).absolutePath());
    shaVerified_ = false;
    staged_ = false;

    const bool dlOk = coordinator_->downloadAndVerify(
        release_,
        destFs,
        [this](const contracts::UpdateProgress& prog) {
            const int pct = (prog.totalBytes > 0)
                ? static_cast<int>(std::clamp<uint64_t>((prog.downloadedBytes * 100) / prog.totalBytes, 0, 100))
                : 100;
            progressBar_->setValue(pct);
            shaVerified_ = prog.sha256Verified;
            statusLabel_->setText(prog.statusText.empty()
                                      ? QStringLiteral("已下载 %1%").arg(pct)
                                      : QString::fromStdString(prog.statusText));
            if (shaVerified_) {
                sha256Badge_->setText(QStringLiteral("SHA-256 校验通过"));
                sha256Badge_->setStyleSheet(QStringLiteral("color: #15803d; font-size: 11px; font-weight: 700;"));
            }
        });

    if (!dlOk) {
        statusLabel_->setText(QStringLiteral("下载或 SHA-256 校验失败"));
        emit updateFailed(statusLabel_->text());
        return false;
    }

    staged_ = coordinator_->stageTransactionalUpdate(destFs);
    if (!staged_) {
        statusLabel_->setText(QStringLiteral("预备原子更新事务失败"));
        emit updateFailed(statusLabel_->text());
        return false;
    }

    progressBar_->setValue(100);
    statusLabel_->setText(QStringLiteral("安装包就绪，已登记启动失败自动回滚保护"));
    emit updateStaged(QFileInfo(destinationFilePath).absoluteFilePath());
    return true;
}

void SettingsDialogShell::buildPageSystemProxyUpdate() {
    auto* page = addNavigationPage(QStringLiteral("系统与更新"));

    auto* sysCard = addSectionCard(page, QStringLiteral("Windows 系统集成与权限"));
    auto* autorunCb = bindBool(sysCard, "run_after_boot", QStringLiteral("登录 Windows 时开机自动启动 (双向同步安装器注册表)"), data_.run_after_boot);
    connect(autorunCb, &QCheckBox::toggled, this, [this](bool enabled) {
        if (loadingUi_ || !sysIntegration_) return;
        const std::filesystem::path exeFs(QCoreApplication::applicationFilePath().toStdWString());
        sysIntegration_->setAutorunEnabled(enabled, exeFs);
    });

    auto* ctxCombo = bindIntCombo(
        sysCard, "explorer_context_menu_mode", QStringLiteral("资源管理器图片右键“使用 PixelPin 贴图”"), data_.explorer_context_menu_mode,
        {{QStringLiteral("不注册右键菜单"), 0},
         {QStringLiteral("注册 10 种常见图片格式右键贴图"), 1},
         {QStringLiteral("所有文件右键菜单"), 2}});
    connect(ctxCombo, &QComboBox::currentIndexChanged, this, [this, ctxCombo](int idx) {
        if (loadingUi_ || !sysIntegration_ || idx < 0) return;
        const std::filesystem::path exeFs(QCoreApplication::applicationFilePath().toStdWString());
        sysIntegration_->setExplorerContextMenuMode(ctxCombo->itemData(idx).toInt(), exeFs);
    });

    bindBool(sysCard, "run_as_admin", QStringLiteral("默认请求管理员权限运行 (以便捕获高权限窗口热键)"), data_.run_as_admin);
    auto* adminRow = new QWidget();
    auto* adminLayout = new QHBoxLayout(adminRow);
    adminLayout->setContentsMargins(0, 2, 0, 0);
    restartAdminBtn_ = new QPushButton(
        (sysIntegration_ && sysIntegration_->isRunningAsAdmin())
            ? QStringLiteral("当前已是管理员权限")
            : QStringLiteral("立即以管理员身份重启"),
        adminRow);
    restartAdminBtn_->setObjectName(QStringLiteral("restartAsAdminButton"));
    restartAdminBtn_->setEnabled(!(sysIntegration_ && sysIntegration_->isRunningAsAdmin()));
    connect(restartAdminBtn_, &QPushButton::clicked, this, [this]() {
        if (sysIntegration_) sysIntegration_->requestRestartAsAdmin();
        emit restartAsAdminRequested();
    });
    adminLayout->addWidget(restartAdminBtn_);
    adminLayout->addStretch(1);
    sysCard->addRow(QStringLiteral("权限提升"), adminRow);

    bindBool(sysCard, "upload_crash_information", QStringLiteral("发生异常崩溃时在本地生成诊断摘要"), data_.upload_crash_information);

    auto* proxyCard = addSectionCard(page, QStringLiteral("网络代理 (翻译与版本更新共用)"));
    bindString(proxyCard, "network_proxy", QStringLiteral("代理地址 (留空跟随系统 / direct / http:// / socks5://)"), data_.network_proxy);

    auto* updCard = addSectionCard(page, QStringLiteral("版本更新与原子回滚保护"));
    bindIntCombo(updCard, "upgrade_mode", QStringLiteral("自动检查更新策略"), data_.upgrade_mode,
                 {{QStringLiteral("仅手动检查"), 0}, {QStringLiteral("后台静默检查并提醒"), 1}});
    bindIntCombo(updCard, "upgrade_type", QStringLiteral("更新通道"), data_.upgrade_type,
                 {{QStringLiteral("稳定正式版 (Stable)"), 0}, {QStringLiteral("预览测试版 (Preview)"), 1}});

    auto* updRow = new QWidget();
    auto* updLayout = new QHBoxLayout(updRow);
    updLayout->setContentsMargins(0, 2, 0, 0);
    updLayout->setSpacing(10);
    checkUpdateBtn_ = new QPushButton(QStringLiteral("立即检查更新"), updRow);
    checkUpdateBtn_->setObjectName(QStringLiteral("checkUpdatesButton"));
    updateStatusLbl_ = new QLabel(QStringLiteral("当前版本 v2.0.0"), updRow);
    updateStatusLbl_->setObjectName(QStringLiteral("updateStatusLabel"));
    updLayout->addWidget(checkUpdateBtn_);
    updLayout->addWidget(updateStatusLbl_, 1);
    connect(checkUpdateBtn_, &QPushButton::clicked, this, [this]() { triggerUpdateCheck(); });
    updCard->addRow(QStringLiteral("版本状态"), updRow);

    page->addStretch(1);
}

contracts::ReleaseInfo SettingsDialogShell::triggerUpdateCheck(const QString& currentVersion) {
    if (!updater_) return {};
    const bool includePre = (data_.upgrade_type == 1);
    const contracts::ReleaseInfo info = updater_->checkForUpdates(currentVersion.toStdString(), includePre);
    if (updateStatusLbl_) {
        if (info.updateAvailable) {
            updateStatusLbl_->setStyleSheet(QStringLiteral("color: #1677ff; font-weight: 600;"));
            updateStatusLbl_->setText(QStringLiteral("发现新版本 v%1").arg(QString::fromStdString(info.latestVersion)));
        } else {
            updateStatusLbl_->setStyleSheet(QStringLiteral("color: #15803d; font-weight: 600;"));
            updateStatusLbl_->setText(QStringLiteral("已是最新版本 (%1)").arg(currentVersion));
        }
    }
    emit checkUpdatesCompleted(info);
    return info;
}

ReleaseUpdateProgressDialog* SettingsDialogShell::openUpdateProgressDialog(const contracts::ReleaseInfo& info) {
    if (!activeUpdateDlg_.isNull()) {
        activeUpdateDlg_->close();
        activeUpdateDlg_->deleteLater();
        activeUpdateDlg_.clear();
    }
    auto* dlg = new ReleaseUpdateProgressDialog(info, updater_, settingsStore_, this);
    activeUpdateDlg_ = dlg;
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    dlg->open();
    return dlg;
}

}  // namespace pixelpin::ui
