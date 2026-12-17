#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

QLabel* createVersionLabel(QWidget* parent) {
    const auto version = currentReleaseVersion();
    auto* label = new QLabel(QStringLiteral("Swooframe  v%1").arg(version), parent);
    label->setObjectName(QStringLiteral("settingsVersion"));
    label->setTextFormat(Qt::PlainText);
    label->setAccessibleName(QStringLiteral("Swooframe 当前版本 %1").arg(version));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setAlignment(Qt::AlignCenter);
    label->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; padding: 3px 0;"));
    return label;
}

void SettingsDialogShell::buildSystem() {
    auto* page = addNavigationPage(QStringLiteral("系统"));
    auto* rows = addSectionCard(page, QStringLiteral("系统"));
    bindStrCombo(rows, "app_language", QStringLiteral("语言"), data_.app_language,
        {{QStringLiteral("跟随系统"), "auto"}, {QStringLiteral("简体中文"), "zh-cn"}, {QStringLiteral("繁體中文"), "zh-cht"}, {QStringLiteral("English"), "en-us"}, {QStringLiteral("日本語"), "ja-jp"}, {QStringLiteral("한국어"), "ko-kr"}, {QStringLiteral("Français"), "fr-fr"}, {QStringLiteral("Deutsch"), "de-de"}, {QStringLiteral("Español"), "es-es"}, {QStringLiteral("Português"), "pt-pt"}});
    auto* autorun = bindBool(rows, "run_after_boot", QStringLiteral("开机自动启动"), data_.run_after_boot);
    auto* context = bindIntCombo(rows, "explorer_context_menu_mode", QStringLiteral("右键菜单模式"), data_.explorer_context_menu_mode,
        {{QStringLiteral("仅图像文件"), 1}, {QStringLiteral("所有文件"), 2}, {QStringLiteral("禁用"), 0}});
    bindIntCombo(rows, "desktop_toolbar_mode", QStringLiteral("桌面工具栏显示"), data_.desktop_toolbar_mode,
        {{QStringLiteral("悬浮球模式"), 0}, {QStringLiteral("工具栏模式"), 1}, {QStringLiteral("已禁用"), 2}});
    auto* admin = new QWidget();
    auto* adminLayout = new QVBoxLayout(admin);
    adminLayout->setContentsMargins(0, 0, 0, 0);
    adminLayout->setSpacing(8);
    const bool elevated = sysIntegration_ && sysIntegration_->isRunningAsAdmin();
    auto* runAsAdmin = new SettingsCheckBox(elevated ? QStringLiteral("以管理员身份运行") :
        QStringLiteral("以管理员身份运行 (需要以管理员身份运行才能使用此设置)"), admin);
    runAsAdmin->setChecked(data_.run_as_admin);
    runAsAdmin->setEnabled(elevated);
    connect(runAsAdmin, &QCheckBox::toggled, this, [this](bool enabled) {
        data_.run_as_admin = enabled;
        notifyFieldMutated();
    });
    registerBoundWidget("run_as_admin", runAsAdmin, [this, runAsAdmin]() { runAsAdmin->setChecked(data_.run_as_admin); });
    restartAdminBtn_ = new QPushButton(QStringLiteral("以管理员身份重启"), admin);
    restartAdminBtn_->setObjectName(QStringLiteral("restartAsAdminButton"));
    restartAdminBtn_->setVisible(!elevated);
    connect(restartAdminBtn_, &QPushButton::clicked, this, [this]() {
        if (receivers(SIGNAL(restartAsAdminRequested())) == 0 && sysIntegration_) sysIntegration_->requestRestartAsAdmin();
        emit restartAsAdminRequested();
    });
    adminLayout->addWidget(runAsAdmin);
    adminLayout->addWidget(restartAdminBtn_, 0, Qt::AlignLeft);
    rows->addRow(admin);
    bindBool(rows, "ignore_copy_macros", QStringLiteral("忽略复制按键宏"), data_.ignore_copy_macros);

    rows = addSectionCard(page, QStringLiteral("剪贴板"));
    bindIntCombo(rows, "clipboard_image_file_format", QStringLiteral("复制图像为文件"), data_.clipboard_image_file_format,
        {{QStringLiteral("已禁用"), -1}, {QStringLiteral("复制为 PNG"), 0}, {QStringLiteral("复制为 JPG"), 1}, {QStringLiteral("复制为 WEBP"), 2}, {QStringLiteral("复制为 BMP"), 3}, {QStringLiteral("复制为 AVIF"), 7}, {QStringLiteral("自动"), 4}});

    rows = addSectionCard(page, QStringLiteral("文字识别"));
    bindIntCombo(rows, "ocr_layout", QStringLiteral("文本布局"), data_.ocr_layout,
        {{QStringLiteral("自动"), 0}, {QStringLiteral("移除换行"), 1}, {QStringLiteral("多行"), 2}});
    bindFlags(rows, "ocr_confirmation", QStringLiteral("显示对话框时机"), data_.ocr_confirmation,
        {{QStringLiteral("截图"), 1}, {QStringLiteral("复制选定文本"), 2}, {QStringLiteral("复制所有文本"), 4}});
    bindIntCombo(rows, "ocr_punctuation", QStringLiteral("标点处理"), data_.ocr_punctuation,
        {{QStringLiteral("无动作"), 0}, {QStringLiteral("转为半角"), 1}, {QStringLiteral("转为全角"), 2}});
    bindOcrLanguage(rows);
    bindBool(rows, "ocr_remove_spaces", QStringLiteral("移除空格"), data_.ocr_remove_spaces);

    buildTranslation(page);
    rows = addSectionCard(page, QStringLiteral("任务栏托盘"));
    bindIntCombo(rows, "tray_single_action", QStringLiteral("单击动作"), data_.tray_single_action,
        {{QStringLiteral("无动作"), 0}, {QStringLiteral("截图"), 1}, {QStringLiteral("贴图"), 2}, {QStringLiteral("打开配置"), 4}, {QStringLiteral("禁用快捷键"), 8}, {QStringLiteral("隐藏/显示所有贴图"), 16}});
    bindIntCombo(rows, "tray_double_action", QStringLiteral("双击动作"), data_.tray_double_action,
        {{QStringLiteral("无动作"), 0}, {QStringLiteral("截图"), 1}, {QStringLiteral("贴图"), 2}, {QStringLiteral("打开配置"), 4}, {QStringLiteral("禁用快捷键"), 8}, {QStringLiteral("隐藏/显示所有贴图"), 16}});
    bindIntCombo(rows, "tray_middle_action", QStringLiteral("中键动作"), data_.tray_middle_action,
        {{QStringLiteral("无动作"), 0}, {QStringLiteral("截图"), 1}, {QStringLiteral("贴图"), 2}, {QStringLiteral("打开配置"), 4}, {QStringLiteral("禁用快捷键"), 8}, {QStringLiteral("隐藏/显示所有贴图"), 16}});

    rows = addSectionCard(page, QStringLiteral("网络代理"));
    bindProxy(rows);

    rows = addSectionCard(page, QStringLiteral("更新"));
    auto* version = new QLabel(QStringLiteral("Swooframe  v%1").arg(currentReleaseVersion()), rows);
    version->setObjectName(QStringLiteral("updateCurrentVersion"));
    version->setTextFormat(Qt::PlainText);
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rows->addRow(QStringLiteral("当前版本"), version);
    auto* updateRow = new QWidget();
    updateRow->setMaximumWidth(420);
    auto* updateLayout = new QHBoxLayout(updateRow);
    updateLayout->setContentsMargins(0, 0, 0, 0);
    updateLayout->setSpacing(8);
    auto* choices = new SettingsRows(updateRow);
    auto* mode = bindIntCombo(choices, "upgrade_mode", {}, data_.upgrade_mode,
        {{QStringLiteral("自动升级"), 1}, {QStringLiteral("更新弹窗"), 2}, {QStringLiteral("不检查"), 0}});
    auto* channel = bindIntCombo(choices, "upgrade_type", {}, data_.upgrade_type,
        {{QStringLiteral("正式版"), 0}, {QStringLiteral("测试版"), 1}});
    updateLayout->addWidget(mode);
    updateLayout->addWidget(channel);
    choices->hide();
    checkUpdateBtn_ = new QPushButton(QStringLiteral("检查更新"), updateRow);
    checkUpdateBtn_->setObjectName(QStringLiteral("checkUpdatesButton"));
    connect(checkUpdateBtn_, &QPushButton::clicked, this, [this]() {
        if (receivers(SIGNAL(releaseCheckRequested())) > 0) emit releaseCheckRequested();
        else triggerUpdateCheck();
    });
    updateLayout->addWidget(checkUpdateBtn_);
    updateLayout->addStretch();
    rows->addRow(QStringLiteral("升级配置"), updateRow);
    updateStatusLbl_ = new QLabel(rows);
    updateStatusLbl_->setObjectName(QStringLiteral("updateStatusLabel"));
    updateStatusLbl_->setTextFormat(Qt::PlainText);
    updateStatusLbl_->setWordWrap(true);
    rows->addRow(updateStatusLbl_);
    SettingsRows::setRowVisible(updateStatusLbl_, false);

    rows = addSectionCard(page, QStringLiteral("共享分析"));
    bindBool(rows, "upload_crash_information", QStringLiteral("在本地记录脱敏崩溃诊断信息（绝不联网上传，不含隐私数据）"), data_.upload_crash_information);
    connect(autorun, &QCheckBox::toggled, this, [this](bool enabled) {
        if (!loadingUi_ && handlesSystemPreferences_ && sysIntegration_) sysIntegration_->setAutorunEnabled(enabled);
    });
    connect(context, &QComboBox::currentIndexChanged, this, [this, context](int index) {
        if (!loadingUi_ && handlesSystemPreferences_ && sysIntegration_ && index >= 0)
            sysIntegration_->setExplorerContextMenuMode(context->currentData().toInt());
    });
}

contracts::ReleaseInfo SettingsDialogShell::triggerUpdateCheck(const QString& currentVersion) {
    if (!updater_) return {};
    const bool includePre = data_.upgrade_type != 0;
    const contracts::ReleaseInfo info = updater_->checkForUpdates(currentVersion.toStdString(), includePre);
    if (updateStatusLbl_) {
        const auto tokens = resolveWidgetSurfaceTokens(this);
        SettingsRows::setRowVisible(updateStatusLbl_, true);
        if (info.updateAvailable) {
            updateStatusLbl_->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(colorToCssRgba(tokens.selectedFg)));
            updateStatusLbl_->setText(QStringLiteral("发现新版本 v%1").arg(QString::fromStdString(info.latestVersion)));
        } else {
            updateStatusLbl_->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;")
                                                .arg(tokens.dark ? QStringLiteral("#4ade80") : QStringLiteral("#15803d")));
            updateStatusLbl_->setText(QStringLiteral("已是最新版本 (%1)").arg(currentVersion));
        }
    }
    emit checkUpdatesCompleted(info);
    return info;
}

void SettingsDialogShell::showUpdateStatus(const QString& message, bool success) {
    if (!updateStatusLbl_) return;
    const bool dark = resolveWidgetSurfaceTokens(this).dark;
    SettingsRows::setRowVisible(updateStatusLbl_, true);
    updateStatusLbl_->setStyleSheet(QStringLiteral("color:%1;font-weight:600;")
                                        .arg(success ? (dark ? QStringLiteral("#4ade80") : QStringLiteral("#15803d"))
                                                     : (dark ? QStringLiteral("#f87171") : QStringLiteral("#c5221f"))));
    updateStatusLbl_->setText(message);
}

void SettingsDialogShell::setLocalUpdateAvailable(bool available) {
    if (checkUpdateBtn_) checkUpdateBtn_->setText(available ? QStringLiteral("发现新版本") : QStringLiteral("检查更新"));
}

ReleaseUpdateProgressDialog* SettingsDialogShell::openUpdateProgressDialog(const contracts::ReleaseInfo& info) {
    if (!activeUpdateDlg_.isNull()) {
        activeUpdateDlg_->close();
        activeUpdateDlg_->deleteLater();
        activeUpdateDlg_.clear();
    }
    auto* dlg = new ReleaseUpdateProgressDialog(info, updater_, settingsStore_, this);
    dlg->setGlassAppearance(glassEffect(), glassAccentColor(), explicitDark());
    activeUpdateDlg_ = dlg;
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    dlg->open();
    return dlg;
}

}  // namespace swooframe::ui
