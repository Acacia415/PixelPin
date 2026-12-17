#include "release_update_progress_dialog.hpp"

#include <algorithm>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {
namespace {

QString versionText(QString value) {
    value = value.trimmed();
    if (value.startsWith(u'v', Qt::CaseInsensitive)) value.remove(0, 1);
    return value;
}

QString fileSize(uint64_t bytes) {
    return QLocale::c().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

}  // namespace

QString currentReleaseVersion() {
    const QString version = versionText(QCoreApplication::applicationVersion());
    return version.isEmpty() ? QStringLiteral(SWOOFRAME_BUILD_VERSION) : version;
}

ReleaseUpdateProgressDialog::ReleaseUpdateProgressDialog(
    const contracts::ReleaseInfo& releaseInfo,
    contracts::IUpdateCoordinator* coordinator,
    contracts::ISettingsStore* settingsStore,
    QWidget* parent)
    : GlassDialog(parent, qApp->property("glassEffect").toString(), qApp->property("themeAccentColor").value<QColor>()),
      release_(releaseInfo), coordinator_(coordinator), settingsStore_(settingsStore) {
    setObjectName(QStringLiteral("releaseUpdateProgressDialog"));
    setWindowTitle(QStringLiteral("Swooframe 更新"));
    setThemedCaption(true);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setMinimumWidth(448);
    auto* frame = new QVBoxLayout(this);
    frame->setContentsMargins(0, 0, 0, 0);
    frame->setSpacing(0);
    if (needsGlassCaption()) {
        auto* caption = new GlassCaptionBar(this, false);
        enableGlassWindowFrame(caption, false);
        frame->addWidget(caption);
    }

    auto* root = new QVBoxLayout();
    root->setContentsMargins(22, 18, 22, 20);
    root->setSpacing(14);
    frame->addLayout(root);
    auto* title = new QHBoxLayout();
    title->setSpacing(13);
    auto* logo = new QLabel(this);
    logo->setPixmap(appIcon().pixmap(QSize(46, 46), devicePixelRatioF()));
    title->addWidget(logo);
    auto* text = new QVBoxLayout();
    text->setSpacing(4);
    heading_ = new QLabel(this);
    heading_->setTextFormat(Qt::PlainText);
    heading_->setStyleSheet(QStringLiteral("font-size:20px; font-weight:600;"));
    text->addWidget(heading_);
    const auto current = release_.currentVersion.empty() ? currentReleaseVersion()
        : versionText(QString::fromStdString(release_.currentVersion));
    QString metadata = QStringLiteral("当前版本 v%1").arg(current);
    if (release_.assetSizeBytes) metadata += QStringLiteral("    ·    %1").arg(fileSize(release_.assetSizeBytes));
    auto* meta = new QLabel(metadata, this);
    meta->setObjectName(QStringLiteral("releaseCurrentVersion"));
    meta->setTextFormat(Qt::PlainText);
    meta->setProperty("settingsMuted", true);
    text->addWidget(meta);
    title->addLayout(text, 1);
    root->addLayout(title);

    auto* card = new GlassCard(this, glassEffect());
    auto* info = new QVBoxLayout(card);
    info->setContentsMargins(15, 13, 15, 13);
    info->setSpacing(9);
    const auto notes = QString::fromStdString(release_.releaseNotes).trimmed();
    if (!notes.isEmpty()) {
        auto* body = new QPlainTextEdit(card);
        body->setObjectName(QStringLiteral("releaseNotes"));
        body->setReadOnly(true);
        body->setPlainText(notes);
        body->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        body->setFixedHeight(std::clamp(body->blockCount(), 2, 6) * body->fontMetrics().lineSpacing() + 8);
        body->document()->setDocumentMargin(0);
        body->viewport()->setAutoFillBackground(false);
        info->addWidget(body);
    }
    details_ = new QLabel(card);
    details_->setWordWrap(true);
    info->addWidget(details_);
    progressBar_ = new QProgressBar(card);
    progressBar_->setAccessibleName(QStringLiteral("更新下载进度"));
    progressBar_->setTextVisible(false);
    progressBar_->setFixedHeight(8);
    info->addWidget(progressBar_);
    auto* status = new QHBoxLayout();
    statusLabel_ = new QLabel(card);
    sha256Badge_ = new QLabel(card);
    sha256Badge_->setProperty("settingsMuted", true);
    status->addWidget(statusLabel_, 1);
    status->addWidget(sha256Badge_);
    info->addLayout(status);
    root->addWidget(card);

    auto* footer = new QHBoxLayout();
    footer->addStretch();
    secondary_ = new QPushButton(QStringLiteral("关闭"), this);
    secondary_->setObjectName(QStringLiteral("releaseLater"));
    secondary_->setDefault(true);
    secondary_->setMinimumWidth(84);
    primary_ = new QPushButton(this);
    primary_->setObjectName(QStringLiteral("releaseAccept"));
    primary_->setMinimumWidth(108);
    footer->addWidget(secondary_);
    footer->addWidget(primary_);
    root->addLayout(footer);
    connect(primary_, &QPushButton::clicked, this, &QDialog::accept);
    connect(secondary_, &QPushButton::clicked, this, [this] {
        if (!primary_->isHidden()) emit deferred();
        reject();
    });
    setProgress({});
    secondary_->setText(QStringLiteral("关闭"));
    onGlassAppearanceChanged();
}

void ReleaseUpdateProgressDialog::syncAppearance() {
    setGlassAppearance(qApp->property("glassEffect").toString(), qApp->property("themeAccentColor").value<QColor>(),
                       isEffectiveAppDark());
}

void ReleaseUpdateProgressDialog::onGlassAppearanceChanged() {
    const auto t = deriveSurfaceTokens(glassAccentColor(), isEffectiveAppDark(explicitDark()),
                                       isFrostedGlassEffect(glassEffect()));
    for (auto* card : findChildren<GlassCard*>()) card->setGlassAppearance(glassEffect(), t.dark);
    if (auto* caption = qobject_cast<GlassCaptionBar*>(glassCaptionBar())) caption->syncTheme();
    if (auto* notes = findChild<QPlainTextEdit*>()) {
        notes->setStyleSheet(QStringLiteral("QPlainTextEdit {border:0; background:transparent; color:%1; padding:0;}")
                                 .arg(colorToCssRgba(t.textPrimary)));
    }
    auto fill = t.accent;
    if (!t.highContrast && contrastRatio(fill, Qt::white) < 4.5 && fill.lightness() < 180) {
        while (contrastRatio(fill, Qt::white) < 4.5) fill = fill.darker(105);
    }
    const auto ink = contrastRatio(fill, Qt::white) >= 4.5 ? QColor(Qt::white) : QColor(Qt::black);
    const auto hover = ink == Qt::white ? fill.darker(108) : fill.lighter(108);
    primary_->setStyleSheet(QStringLiteral(
        "QPushButton {background:%1; color:%2; font-weight:600; border:1px solid %1;}"
        "QPushButton:hover {background:%3;} QPushButton:pressed {background:%1;}"
        "QPushButton:focus {border-color:%2;}")
        .arg(fill.name(), ink.name(), hover.name()));
    progressBar_->setStyleSheet(QStringLiteral(
        "QProgressBar {border:none; border-radius:4px; background:%1;}"
        "QProgressBar::chunk {border-radius:4px; background:%2;}")
        .arg(colorToCssRgba(t.sliderTrack), colorToCssRgba(t.sliderFill)));
}

void ReleaseUpdateProgressDialog::presentOffer(bool installed, bool verified) {
    setObjectName(QStringLiteral("releaseOffer"));
    const auto version = versionText(QString::fromStdString(release_.latestVersion));
    heading_->setText(QStringLiteral("发现新版本 v%1").arg(version));
    details_->show();
    if (installed) {
        details_->setText(verified ? QStringLiteral("安装包已通过 SHA-256 校验。安装后将自动重启 Swooframe。")
                                   : QStringLiteral("下载并校验安装包后，Swooframe 将自动重启。请先保存正在编辑的内容。"));
    } else {
        details_->setText(QStringLiteral("安装包将保存在本地，下载完成后可手动安装。"));
    }
    progressBar_->hide();
    statusLabel_->hide();
    sha256Badge_->hide();
    primary_->setText(installed ? (verified ? QStringLiteral("安装并重启") : QStringLiteral("下载并安装"))
                                : (verified ? QStringLiteral("查看保存位置") : QStringLiteral("下载安装包")));
    primary_->show();
    secondary_->setText(QStringLiteral("稍后"));
    secondary_->setToolTip(QStringLiteral("跳过此版本的自动提醒，仍可手动检查更新"));
    secondary_->setFocus();
}

void ReleaseUpdateProgressDialog::setProgress(const contracts::UpdateProgress& progress) {
    const auto version = versionText(QString::fromStdString(release_.latestVersion));
    const bool known = progress.totalBytes > 0;
    const int pct = known ? std::clamp(int(100.0 * double(progress.downloadedBytes) /
                                            double(progress.totalBytes)), 0, 100) : 0;
    shaVerified_ = progress.sha256Verified;
    heading_->setText(QStringLiteral("正在更新到 v%1").arg(version));
    primary_->hide();
    details_->hide();
    secondary_->setText(QStringLiteral("取消下载"));
    progressBar_->setRange(0, known || shaVerified_ ? 100 : 0);
    progressBar_->setValue(shaVerified_ ? 100 : pct);
    progressBar_->show();
    statusLabel_->show();
    sha256Badge_->show();
    statusLabel_->setText(shaVerified_ ? QStringLiteral("下载完成") :
        known ? QStringLiteral("已下载 %1%   ·   %2").arg(pct).arg(fileSize(progress.downloadedBytes))
              : QStringLiteral("正在连接下载服务器…"));
    sha256Badge_->setText(shaVerified_ ? QStringLiteral("SHA-256 校验通过")
        : pct == 100 ? QStringLiteral("正在校验 SHA-256…") : QStringLiteral("SHA-256 待校验"));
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
        [this](const contracts::UpdateProgress& progress) { setProgress(progress); });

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

}  // namespace swooframe::ui
