#include "ui/workflows/longshot_preview_hud.hpp"
#include "ui/foundation/builtin_key_router.hpp"

#include <algorithm>
#include <cmath>

#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

namespace {

QImage imageFromStitchBuffer(const contracts::ImageBuffer& buf) {
    if (buf.empty()) return {};
    const QImage view(buf.data(), buf.width(), buf.height(), buf.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

}  // namespace

LongShotGuideOverlay::LongShotGuideOverlay(
    const QRect& targetLogicalRect,
    const QColor& accentColor,
    QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput),
      accent_(accentColor.isValid() ? accentColor : QColor(QStringLiteral("#1677ff"))) {
    setObjectName(QStringLiteral("longShotGuideOverlay"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setTargetLogicalRect(targetLogicalRect);
}

void LongShotGuideOverlay::setTargetLogicalRect(const QRect& targetLogicalRect) {
    targetRect_ = targetLogicalRect;
    constexpr int kPad = 4;
    setGeometry(targetRect_.adjusted(-kPad, -kPad, kPad, kPad));
    update();
}

void LongShotGuideOverlay::setActiveScrolling(bool scrolling) {
    if (scrolling_ != scrolling) {
        scrolling_ = scrolling;
        update();
    }
}

void LongShotGuideOverlay::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor col = scrolling_ ? QColor(QStringLiteral("#22c55e")) : accent_;
    p.setPen(QPen(col, 2.0, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(2.0, 2.0, std::max(4, width() - 4), std::max(4, height() - 4)));
}

LongShotThumbnailWidget::LongShotThumbnailWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("longShotThumbnailWidget"));
    setFixedSize(192, 300);
}

void LongShotThumbnailWidget::setPreviewData(
    const QImage& stitchedImage,
    std::pair<double, double> viewportRange,
    bool mismatchWarning) {
    preview_ = stitchedImage;
    viewportRange_ = {std::clamp(viewportRange.first, 0.0, 1.0),
                      std::clamp(viewportRange.second, 0.0, 1.0)};
    if (viewportRange_.second < viewportRange_.first) {
        std::swap(viewportRange_.first, viewportRange_.second);
    }
    mismatch_ = mismatchWarning;
    ++updateCount_;
    update();
}

void LongShotThumbnailWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    p.setPen(QPen(QColor(255, 255, 255, 32), 1.0));
    p.setBrush(QColor(24, 28, 35, 240));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8.0, 8.0);

    const QRect inner = rect().adjusted(10, 10, -10, -10);
    if (preview_.isNull()) {
        p.setFont(labelFont(9.0));
        p.setPen(QColor(QStringLiteral("#94a3b8")));
        p.drawText(inner, Qt::AlignCenter, QStringLiteral("滚动目标区域\n实时预览长图"));
        return;
    }

    const QSize fitted = preview_.size().scaled(inner.size(), Qt::KeepAspectRatio);
    const QRectF dst(inner.center().x() - fitted.width() * 0.5,
                     inner.center().y() - fitted.height() * 0.5,
                     fitted.width(),
                     fitted.height());
    p.drawImage(dst, preview_);

    // Green viewport reference frame showing active captured slice on full long image
    const double y0 = dst.top() + viewportRange_.first * dst.height();
    const double y1 = dst.top() + viewportRange_.second * dst.height();
    const QRectF refBox(dst.left() - 1.5, y0, dst.width() + 3.0, std::max(6.0, y1 - y0));
    p.setPen(QPen(mismatch_ ? QColor(QStringLiteral("#f59e0b")) : QColor(QStringLiteral("#22c55e")), 2.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(refBox);
}

LongShotPreviewHud::LongShotPreviewHud(
    const contracts::PixelRect& captureRegion,
    const contracts::SettingsData& settings,
    contracts::ILongShotStitcher* stitcher,
    contracts::ICaptureBackend* captureBackend,
    QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint),
      settings_(settings),
      captureBackend_(captureBackend) {
    setObjectName(QStringLiteral("longShotPreviewHud"));
    setWindowTitle(QStringLiteral("PixelPin 滚动长截图"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::StrongFocus);

    config_.captureRegion = captureRegion.isValid() ? captureRegion : contracts::PixelRect{0, 0, 480, 320};
    config_.autoScroll = (settings.long_shot_init_action == 1);
    config_.stripFixedHeadersFooters = true;
    config_.stripFixedSidebars = true;
    setStitcher(stitcher);

    guideOverlay_ = std::make_unique<LongShotGuideOverlay>(
        QRect(config_.captureRegion.x, config_.captureRegion.y,
              config_.captureRegion.width, config_.captureRegion.height),
        QColor(QString::fromStdString(settings.theme_color)));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    mismatchBanner_ = new QWidget(this);
    mismatchBanner_->setObjectName(QStringLiteral("longShotMismatchBanner"));
    mismatchBanner_->setStyleSheet(QStringLiteral(
        "QWidget#longShotMismatchBanner { background: #fef3c7; border: 1px solid #f59e0b; border-radius: 6px; }"));
    auto* bannerLayout = new QHBoxLayout(mismatchBanner_);
    bannerLayout->setContentsMargins(8, 5, 8, 5);
    mismatchLabel_ = new QLabel(QStringLiteral("拼接重叠失配，请放慢滚动速度或使用“手动拍帧”"), mismatchBanner_);
    mismatchLabel_->setWordWrap(true);
    mismatchLabel_->setStyleSheet(QStringLiteral("color: #92400e; font-size: 11px; font-weight: 600;"));
    bannerLayout->addWidget(mismatchLabel_);
    mismatchBanner_->hide();
    root->addWidget(mismatchBanner_);

    thumbnailWidget_ = new LongShotThumbnailWidget(this);
    root->addWidget(thumbnailWidget_, 0, Qt::AlignHCenter);

    statsLabel_ = new QLabel(QStringLiteral("0 帧 · 高度 0 px"), this);
    statsLabel_->setAlignment(Qt::AlignCenter);
    statsLabel_->setFont(labelFont(9.0, true));
    statsLabel_->setStyleSheet(QStringLiteral("color: #1e293b;"));
    root->addWidget(statsLabel_);

    auto* optsRow = new QHBoxLayout();
    stripHeadersCheck_ = new QCheckBox(QStringLiteral("去顶底栏"), this);
    stripSidebarsCheck_ = new QCheckBox(QStringLiteral("去侧边栏"), this);
    stripHeadersCheck_->setChecked(true);
    stripSidebarsCheck_->setChecked(true);
    optsRow->addWidget(stripHeadersCheck_);
    optsRow->addWidget(stripSidebarsCheck_);
    root->addLayout(optsRow);

    auto* stepRow = new QHBoxLayout();
    autoButton_ = new QPushButton(QStringLiteral("自动滚动"), this);
    autoButton_->setCheckable(true);
    manualButton_ = new QPushButton(QStringLiteral("手动拍帧"), this);
    undoButton_ = new QPushButton(QStringLiteral("撤回上一帧"), this);
    undoButton_->setEnabled(false);
    stepRow->addWidget(autoButton_);
    stepRow->addWidget(manualButton_);
    stepRow->addWidget(undoButton_);
    root->addLayout(stepRow);

    auto* actRow = new QHBoxLayout();
    editButton_ = new QPushButton(QStringLiteral("编辑"), this);
    pinButton_ = new QPushButton(QStringLiteral("贴图"), this);
    saveButton_ = new QPushButton(QStringLiteral("保存"), this);
    cancelButton_ = new QPushButton(QStringLiteral("取消"), this);
    finishCopyButton_ = new QPushButton(QStringLiteral("完成复制"), this);
    finishCopyButton_->setObjectName(QStringLiteral("primary"));
    actRow->addWidget(editButton_);
    actRow->addWidget(pinButton_);
    actRow->addWidget(saveButton_);
    actRow->addWidget(cancelButton_);
    actRow->addWidget(finishCopyButton_);
    root->addLayout(actRow);

    autoTimer_.setInterval(180);
    connect(&autoTimer_, &QTimer::timeout, this, [this]() {
        const auto frame = grabNextSourceFrame();
        if (!frame.empty()) pushFrame(frame, false);
    });

    connect(autoButton_, &QPushButton::toggled, this, &LongShotPreviewHud::setAutoScrollActive);
    connect(manualButton_, &QPushButton::clicked, this, &LongShotPreviewHud::captureManualStep);
    connect(undoButton_, &QPushButton::clicked, this, &LongShotPreviewHud::undoLastFrame);
    connect(editButton_, &QPushButton::clicked, this, [this]() { finishAndCommit(QStringLiteral("image_edit")); });
    connect(pinButton_, &QPushButton::clicked, this, [this]() { finishAndCommit(QStringLiteral("pin")); });
    connect(saveButton_, &QPushButton::clicked, this, [this]() { finishAndCommit(QStringLiteral("save")); });
    connect(finishCopyButton_, &QPushButton::clicked, this, [this]() { finishAndCommit(QStringLiteral("copy")); });
    connect(cancelButton_, &QPushButton::clicked, this, &LongShotPreviewHud::cancelSession);
}

LongShotPreviewHud::~LongShotPreviewHud() {
    autoTimer_.stop();
    if (guideOverlay_) guideOverlay_->hide();
}

void LongShotPreviewHud::setStitcher(contracts::ILongShotStitcher* stitcher) {
    if (stitcher) {
        stitcher_ = stitcher;
        fallbackStitcher_.reset();
    } else {
        if (!fallbackStitcher_) fallbackStitcher_ = std::make_unique<fakes::FakeLongShotStitcher>();
        stitcher_ = fallbackStitcher_.get();
    }
}

contracts::ImageBuffer LongShotPreviewHud::grabNextSourceFrame() const {
    if (frameSupplier_) return frameSupplier_();
    if (captureBackend_ && config_.captureRegion.isValid()) {
        const auto snap = captureBackend_->captureAllDisplays();
        if (!snap.empty()) return captureBackend_->composeSelection(snap, config_.captureRegion);
    }
    return {};
}

bool LongShotPreviewHud::startSession() {
    if (!stitcher_) return false;
    config_.stripFixedHeadersFooters = stripHeadersCheck_->isChecked();
    config_.stripFixedSidebars = stripSidebarsCheck_->isChecked();
    stitcher_->startSession(config_);
    mismatchBanner_->hide();
    if (guideOverlay_) guideOverlay_->show();
    show();

    const auto seed = grabNextSourceFrame();
    if (!seed.empty()) pushFrame(seed, true);
    return true;
}

void LongShotPreviewHud::setAutoScrollActive(bool active) {
    if (active) autoTimer_.start();
    else autoTimer_.stop();
    autoButton_->blockSignals(true);
    autoButton_->setChecked(active);
    autoButton_->setText(active ? QStringLiteral("暂停滚动") : QStringLiteral("自动滚动"));
    autoButton_->blockSignals(false);
    if (guideOverlay_) guideOverlay_->setActiveScrolling(active);
}

contracts::StitchUpdate LongShotPreviewHud::pushFrame(const contracts::ImageBuffer& frame, bool manual) {
    if (!stitcher_ || frame.empty()) return lastUpdate_;
    const auto upd = manual ? stitcher_->captureManualFrame(frame) : stitcher_->pushAutoFrame(frame);
    applyStitchUpdate(upd);
    return upd;
}

contracts::StitchUpdate LongShotPreviewHud::captureManualStep() {
    return pushFrame(grabNextSourceFrame(), true);
}

contracts::StitchUpdate LongShotPreviewHud::undoLastFrame() {
    if (!stitcher_) return lastUpdate_;
    const auto upd = stitcher_->undoLastFrame();
    applyStitchUpdate(upd);
    return upd;
}

void LongShotPreviewHud::applyStitchUpdate(const contracts::StitchUpdate& update) {
    lastUpdate_ = update;
    const QImage preview = imageFromStitchBuffer(update.previewImage);
    const bool isMismatch = (update.status == contracts::StitchStatus::OverlapMismatchWarning)
        || (update.status == contracts::StitchStatus::ReachedLimit)
        || !update.warningMessage.empty();

    double r0 = 0.0;
    if (update.totalHeightPx > 0 && config_.captureRegion.height > 0) {
        const double span = std::min(1.0, static_cast<double>(config_.captureRegion.height) / update.totalHeightPx);
        r0 = std::max(0.0, 1.0 - span);
    }
    thumbnailWidget_->setPreviewData(preview, {r0, 1.0}, isMismatch);
    undoButton_->setEnabled(update.frameCount > 1);

    if (isMismatch) {
        const QString msg = !update.warningMessage.empty()
            ? QString::fromStdString(update.warningMessage)
            : ((update.status == contracts::StitchStatus::ReachedLimit)
                   ? QStringLiteral("已达到长截图最大高度上限")
                   : QStringLiteral("拼接重叠失配，请放慢滚动或点击“手动拍帧”"));
        mismatchLabel_->setText(msg);
        mismatchBanner_->show();
    } else if (update.status == contracts::StitchStatus::Appended
               || update.status == contracts::StitchStatus::RolledBackOverlap) {
        mismatchBanner_->hide();
    }

    statsLabel_->setText(QStringLiteral("%1 帧 · %2 × %3 px")
                             .arg(update.frameCount)
                             .arg(preview.isNull() ? config_.captureRegion.width : preview.width())
                             .arg(update.totalHeightPx));
    adjustSize();
    emit stitchUpdated(update);
}

bool LongShotPreviewHud::finishAndCommit(const QString& action) {
    setAutoScrollActive(false);
    if (!stitcher_) return false;
    contracts::ImageBuffer finalImg = stitcher_->finishSession();
    if (finalImg.empty()) finalImg = lastUpdate_.previewImage;
    if (finalImg.empty()) return false;
    if (guideOverlay_) guideOverlay_->hide();
    hide();
    emit finishedWithImage(finalImg, action);
    return true;
}

void LongShotPreviewHud::cancelSession() {
    setAutoScrollActive(false);
    if (stitcher_) stitcher_->reset();
    if (guideOverlay_) guideOverlay_->hide();
    hide();
    emit cancelled();
}

void LongShotPreviewHud::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(203, 213, 225, 220), 1.0));
    p.setBrush(QColor(248, 250, 252, 244));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 11.0, 11.0);
}

void LongShotPreviewHud::keyPressEvent(QKeyEvent* event) {
    if (!settings_.long_shot_respond_shortcuts) { QWidget::keyPressEvent(event); return; }
    const auto id = matchBuiltinKey(*event, contracts::ShortcutLongShot, settingsStore_, settings_.shortcuts_mix_keypad);
    if (id == "long.close") cancelSession();
    else if (id == "long.copy" || id == "long.confirm") finishAndCommit(QStringLiteral("copy"));
    else if (id == "long.pin") finishAndCommit(QStringLiteral("pin"));
    else if (id == "long.save") finishAndCommit(QStringLiteral("save"));
    else if (id == "long.quick_save") finishAndCommit(QStringLiteral("quick_save"));
    else if (id == "long.ocr_copy") finishAndCommit(QStringLiteral("ocr_copy"));
    else if (id == "long.auto_scroll") setAutoScrollActive(!isAutoScrollActive());
    else if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_Z) undoLastFrame();
    else { QWidget::keyPressEvent(event); return; }
    event->accept();
}

}  // namespace pixelpin::ui
