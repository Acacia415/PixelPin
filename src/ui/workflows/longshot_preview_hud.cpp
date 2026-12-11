#include "ui/workflows/longshot_preview_hud.hpp"
#include "ui/workflows/longshot_frame_worker.hpp"

#include <algorithm>

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCursor>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#ifdef _WIN32
#include <windows.h>
#endif

#include "pixelpin/contracts/i_settings_store.hpp"
#include "ui/foundation/builtin_key_router.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace pixelpin::ui {
namespace {

using namespace contracts;

QRect logicalRegion(const PixelRect& region, ICaptureBackend* backend) {
    QRect mapped;
    if (backend) {
        for (const auto& display : backend->enumerateDisplays()) {
            const auto overlap = region.intersection(display.physical);
            if (!overlap || !display.logical.isValid()) continue;
            const auto r = display.localRect(*overlap);
            mapped |= QRectF(display.logical.x + r.x, display.logical.y + r.y, r.width, r.height).toAlignedRect();
        }
    }
    return mapped.isValid() ? mapped : QRect(region.x, region.y, region.width, region.height);
}

bool shiftHeld() {
#ifdef _WIN32
    if (QApplication::platformName() == QStringLiteral("windows")) return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
#endif
    return QApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier);
}

void injectWheel(bool horizontal, int delta) {
#ifdef _WIN32
    if (QApplication::platformName() != QStringLiteral("windows") ||
        qEnvironmentVariableIsSet("PIXELPIN_DISABLE_HOST_SYSTEM_INTEGRATION")) return;
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(delta);
    SendInput(1, &input, sizeof(INPUT));
#else
    Q_UNUSED(horizontal);
    Q_UNUSED(delta);
#endif
}

int autoScrollStep(int range) {
    return 25 + 10 * ((range >= 300) + (range >= 500) + (range >= 700) + (range >= 900));
}

LongShotFrameWorker::FrameSupplier makeSupplier(
    ICaptureBackend* backend, const PixelRect& region, const SettingsData& settings) {
    if (!backend || !region.isValid() ||
        (settings.max_capture_pixels > 0 && int64_t(region.width) * region.height > settings.max_capture_pixels)) return {};
    return [backend, region] { return backend->captureRegion(region); };
}

constexpr int superLongThreshold = 29000;

}  // namespace

LongShotPreviewHud::LongShotPreviewHud(
    const PixelRect& captureRegion, const SettingsData& settings,
    ILongShotStitcher* stitcher, ICaptureBackend* captureBackend, QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint),
      settings_(settings), worker_(std::make_unique<LongShotFrameWorker>(stitcher)), scrollInjector_(injectWheel),
      logicalRegion_(logicalRegion(captureRegion, captureBackend)) {
    setObjectName(QStringLiteral("longShotPreviewHud"));
    setWindowTitle(QStringLiteral("PixelPin 滚动长截图"));
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);
    config_.captureRegion = captureRegion;
    config_.autoScroll = false;
    config_.direction = settings.long_shot_init_action == 2 ? LongShotDirection::Horizontal : LongShotDirection::Vertical;
    config_.autoCropOnReverse = settings.long_shot_auto_crop;
    config_.maxOutputHeightPx = 30000;
    guideOverlay_ = std::make_unique<LongShotGuideOverlay>(logicalRegion_, QColor(QString::fromStdString(settings.theme_color)));
    worker_->setSupplier(makeSupplier(captureBackend, captureRegion, settings));

    buildLayout();
    applyStitchUpdate({});
    sampleTimer_.setInterval(90);
    connect(&sampleTimer_, &QTimer::timeout, this, &LongShotPreviewHud::sampleTick);
}

LongShotPreviewHud::~LongShotPreviewHud() {
    if (active_) worker_->cancel();
}

QWidget* LongShotPreviewHud::mismatchBanner() const noexcept { return mismatchLabel_; }

void LongShotPreviewHud::setFrameSupplier(FrameSupplier supplier) {
    if (!active_) worker_->setSupplier(std::move(supplier));
}

bool LongShotPreviewHud::startSession(const ImageBuffer& initialFrame, bool showWindows) {
    if (active_ || !config_.captureRegion.isValid()) return false;
    worker_->setAsynchronous(showWindows && QApplication::platformName() == QStringLiteral("windows"));
    worker_->start(config_);
    active_ = true;
    finishing_ = false;
    directionCombo_->setEnabled(true);
    cropStart_ = cropEnd_ = 0;
    applyStitchUpdate({});
    if (!initialFrame.empty()) pushFrame(initialFrame, true);
    if (settings_.long_shot_init_action == 1 || settings_.long_shot_init_action == 2) {
        setCapturing(true);
        if (initialFrame.empty()) sampleTick();
    }
    if (showWindows) showSessionWindows();
    return true;
}

bool LongShotPreviewHud::horizontal() const noexcept { return config_.direction == LongShotDirection::Horizontal; }

int LongShotPreviewHud::totalLength() const noexcept {
    return horizontal() ? lastUpdate_.totalWidthPx : lastUpdate_.totalHeightPx;
}

void LongShotPreviewHud::switchDirection(int index) {
    config_.direction = index == 1 ? LongShotDirection::Horizontal : LongShotDirection::Vertical;
    if (!active_ || finishing_) return;
    worker_->start(config_);
    cropStart_ = cropEnd_ = 0;
    applyStitchUpdate({});
    if (isCapturing()) sampleTick();
}

void LongShotPreviewHud::setCapturing(bool active) {
    if (active && active_ && !finishing_) sampleTimer_.start();
    else sampleTimer_.stop();
    const auto glyph = isCapturing() ? QStringLiteral("stop") : QStringLiteral("play");
    const auto name = isCapturing() ? QStringLiteral("停止") : QStringLiteral("开始");
    startStopButton_->setIcon(QIcon(renderCaptureActionPixmap(glyph, 18)));
    startStopButton_->setToolTip(name);
    startStopButton_->setAccessibleName(name);
    guideOverlay_->setActiveScrolling(isCapturing() && autoScrolling_);
}

void LongShotPreviewHud::setAutoScrollActive(bool active) {
    autoScrolling_ = active && active_ && !finishing_;
    const QSignalBlocker blocker(autoButton_);
    autoButton_->setChecked(autoScrolling_);
    if (autoScrolling_ && !isCapturing()) setCapturing(true);
    guideOverlay_->setActiveScrolling(autoScrolling_ && isCapturing());
}

void LongShotPreviewHud::setAutoCrop(bool enabled) {
    config_.autoCropOnReverse = enabled;
    worker_->setAutoCrop(enabled);
    if (!settingsStore_) return;
    auto current = settingsStore_->current();
    if (current.long_shot_auto_crop == enabled) return;
    current.long_shot_auto_crop = enabled;
    emit autoCropSaved(settingsStore_->save(current).ok);
}

void LongShotPreviewHud::sampleTick() {
    if (!active_ || !isCapturing() || worker_->busy()) return;
    if (autoScrolling_ && frameCount() > 0 && !thumbnailWidget_->hasMismatchWarning() && scrollInjector_ &&
        !shiftHeld() && logicalRegion_.contains(QCursor::pos())) {
        const int delta = horizontal() ? autoScrollStep(logicalRegion_.width()) : -autoScrollStep(logicalRegion_.height());
        scrollInjector_(horizontal(), delta);
    }
    worker_->sample(false, [this](const StitchUpdate& update) {
        if (update.status != StitchStatus::Idle) applyStitchUpdate(update);
    });
}

StitchUpdate LongShotPreviewHud::pushFrame(const ImageBuffer& frame, bool manual) {
    if (!active_ || finishing_ || worker_->busy() || frame.empty()) return lastUpdate_;
    auto update = worker_->push(frame, manual);
    applyStitchUpdate(update);
    return update;
}

StitchUpdate LongShotPreviewHud::captureManualStep() {
    if (!active_ || finishing_) return lastUpdate_;
    setAutoScrollActive(false);
    setCapturing(false);
    startStopButton_->show();
    return worker_->sample(true, [this](const StitchUpdate& update) {
        if (update.status != StitchStatus::Idle) applyStitchUpdate(update);
    });
}

StitchUpdate LongShotPreviewHud::undoLastFrame() {
    if (!active_ || finishing_) return lastUpdate_;
    setAutoScrollActive(false);
    setCapturing(false);
    startStopButton_->show();
    return worker_->undo([this](const StitchUpdate& update) { applyStitchUpdate(update); });
}

void LongShotPreviewHud::applyStitchUpdate(const StitchUpdate& update) {
    if (update.frameCount <= 0) {
        previewImage_ = {};
    } else if (!update.previewImage.empty() &&
               (!update.previewRevision || update.previewRevision != lastUpdate_.previewRevision || previewImage_.isNull())) {
        const auto& image = update.previewImage;
        previewImage_ = QImage(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888).copy();
    }
    lastUpdate_ = update;
    const bool mismatch = update.status == StitchStatus::OverlapMismatchWarning;
    const bool limit = update.status == StitchStatus::ReachedLimit;
    if (mismatch)
        mismatchLabel_->setText(QStringLiteral("拼接失配，可能滚动太快或画面已变化。请缓慢滚回上一次匹配的位置，再继续截图。"));
    else if (limit)
        mismatchLabel_->setText(QStringLiteral("已达到长截图最大尺寸"));
    mismatchLabel_->setVisible(mismatch || limit);
    const int width = update.totalWidthPx > 0 ? update.totalWidthPx : config_.captureRegion.width;
    const int height = update.totalHeightPx > 0 ? update.totalHeightPx : config_.captureRegion.height;
    statsLabel_->setText(QStringLiteral("%1 x %2").arg(width).arg(height));
    syncCropSliders();
    refreshThumbnail();
    updateTerminalButtons();
    if (isVisible() && size() != sizeHint()) positionWindows();
    emit stitchUpdated(update);
}

void LongShotPreviewHud::refreshThumbnail() {
    const double length = std::max(1, totalLength());
    thumbnailWidget_->setPreviewData(previewImage_, {lastUpdate_.viewportStart, lastUpdate_.viewportEnd},
        !mismatchLabel_->isHidden(), horizontal(), {cropStart_ / length, cropEnd_ / length});
}

void LongShotPreviewHud::updateTerminalButtons() {
    const bool ready = active_ && !finishing_ && frameCount() > 0;
    for (auto* button : {editButton_, ocrButton_, pinButton_, saveButton_, quickSaveButton_, finishCopyButton_})
        button->setEnabled(ready);
    pinButton_->setEnabled(ready && totalLength() <= superLongThreshold);
    editButton_->setEnabled(pinButton_->isEnabled());
    undoButton_->setEnabled(ready && frameCount() > 1);
}

bool LongShotPreviewHud::finishAndCommit(const QString& action) {
    if (!active_ || finishing_ || frameCount() == 0) return false;
    if ((action == QStringLiteral("pin") || action == QStringLiteral("longshot_edit")) &&
        totalLength() > superLongThreshold) return false;
    finishing_ = true;
    directionCombo_->setEnabled(false);
    setAutoScrollActive(false);
    setCapturing(false);
    updateTerminalButtons();
    worker_->finish(horizontal(), cropStart_, cropEnd_, [this, action](ImageBuffer output) {
        complete(std::move(output), action);
    });
    return true;
}

bool LongShotPreviewHud::complete(ImageBuffer output, const QString& action) {
    if (!active_) return false;
    if (output.empty()) {
        finishing_ = false;
        directionCombo_->setEnabled(true);
        updateTerminalButtons();
        return false;
    }
    endSession();
    worker_->cancel();
    close();
    emit finishedWithImage(output, action);
    return true;
}

void LongShotPreviewHud::endSession() {
    active_ = false;
    setAutoScrollActive(false);
    setCapturing(false);
    cropPanel_->hide();
    thumbnailWidget_->hide();
    guideOverlay_->hide();
}

void LongShotPreviewHud::cancelSession() {
    close();
}

void LongShotPreviewHud::closeEvent(QCloseEvent* event) {
    if (active_) {
        endSession();
        worker_->cancel();
        emit cancelled();
    }
    QWidget::closeEvent(event);
}

void LongShotPreviewHud::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) cancelSession();
    else if (!settings_.long_shot_respond_shortcuts) { QWidget::keyPressEvent(event); return; }
    else {
        auto id = matchBuiltinKey(*event, ShortcutLongShot, settingsStore_, settings_.shortcuts_mix_keypad);
        if (id.empty() && event->key() == Qt::Key_Enter && event->modifiers() == Qt::KeypadModifier) {
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            if (matchBuiltinKey(enter, ShortcutLongShot, settingsStore_, false) == "long.confirm") id = "long.confirm";
        }
        if (id == "long.close") cancelSession();
        else if (id == "long.copy" || id == "long.confirm") finishAndCommit(QStringLiteral("copy"));
        else if (id == "long.pin") finishAndCommit(QStringLiteral("pin"));
        else if (id == "long.save") finishAndCommit(QStringLiteral("save"));
        else if (id == "long.quick_save") finishAndCommit(QStringLiteral("quick_save"));
        else if (id == "long.ocr_copy") finishAndCommit(QStringLiteral("ocr_copy"));
        else if (id == "long.auto_scroll") setAutoScrollActive(!isAutoScrollActive());
        else if (id == "long.start_stop") setCapturing(!isCapturing());
        else if (id == "long.crop_start") showCropPanel(cropStartSlider_);
        else if (id == "long.crop_end") showCropPanel(cropEndSlider_);
        else if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_Z) undoLastFrame();
        else { QWidget::keyPressEvent(event); return; }
    }
    event->accept();
}

}  // namespace pixelpin::ui
