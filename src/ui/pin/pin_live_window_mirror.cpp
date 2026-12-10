#include "ui/pin/pin_live_window_mirror.hpp"

#include <algorithm>

#include <QImage>

#include "ui/pin/pin_window.hpp"

namespace pixelpin::ui {

PinLiveWindowMirror::PinLiveWindowMirror(
    PinWindow* targetPin,
    contracts::ICaptureBackend* captureBackend,
    const contracts::PixelRect& sourceRegion,
    QObject* parent)
    : QObject(parent ? parent : targetPin),
      pin_(targetPin),
      captureBackend_(captureBackend),
      sourceRegion_(sourceRegion) {
    connect(&timer_, &QTimer::timeout, this, &PinLiveWindowMirror::captureTick);
    if (pin_) pin_->attachLiveMirror(this);
}

PinLiveWindowMirror::PinLiveWindowMirror(
    PinWindow* targetPin,
    FrameSupplier customSupplier,
    QObject* parent)
    : QObject(parent ? parent : targetPin),
      pin_(targetPin),
      customSupplier_(std::move(customSupplier)) {
    connect(&timer_, &QTimer::timeout, this, &PinLiveWindowMirror::captureTick);
    if (pin_) pin_->attachLiveMirror(this);
}

PinLiveWindowMirror::~PinLiveWindowMirror() {
    stop();
}

void PinLiveWindowMirror::setOriginalWindowHook(OriginalWindowVisibilityHook hook, bool hideOriginalWhileActive) {
    windowHook_ = std::move(hook);
    if (hideOriginalWhileActive && active_ && windowHook_ && !originalHidden_) {
        windowHook_(false);
        originalHidden_ = true;
    }
}

bool PinLiveWindowMirror::start(int fps) {
    if (frozenStatic_ || pin_.isNull()) return false;
    fps_ = std::clamp(fps, 1, 60);
    active_ = true;
    paused_ = false;
    if (windowHook_ && !originalHidden_ && pin_->settings().pin_hide_original_window) {
        windowHook_(false);
        originalHidden_ = true;
    }
    captureTick();
    timer_.start(std::max(16, 1000 / fps_));
    return true;
}

void PinLiveWindowMirror::stop() {
    timer_.stop();
    active_ = false;
    paused_ = false;
    restoreOriginalWindowIfHidden();
}

void PinLiveWindowMirror::setPaused(bool paused) {
    if (!active_ || paused_ == paused) return;
    paused_ = paused;
    if (paused_) timer_.stop();
    else timer_.start(std::max(16, 1000 / fps_));
}

bool PinLiveWindowMirror::captureTick() {
    if (!active_ || paused_ || frozenStatic_ || pin_.isNull()) return false;
    contracts::ImageBuffer nextBuf;
    if (customSupplier_) {
        nextBuf = customSupplier_();
    } else if (captureBackend_ && sourceRegion_.isValid()) {
        const auto snap = captureBackend_->captureAllDisplays();
        if (!snap.empty()) {
            nextBuf = captureBackend_->composeSelection(snap, sourceRegion_);
        }
    }
    if (nextBuf.empty()) return false;
    const QImage view(nextBuf.data(), nextBuf.width(), nextBuf.height(), nextBuf.stride(), QImage::Format_RGBA8888);
    pin_->updateLiveFrame(view.copy());
    ++frameCount_;
    emit frameRefreshed(frameCount_);
    return true;
}

bool PinLiveWindowMirror::freezeToStaticImage() {
    if (frozenStatic_) return false;
    stop();
    frozenStatic_ = true;
    if (!pin_.isNull()) {
        pin_->detachLiveMirror(this);
    }
    emit frozenToStaticImage();
    return true;
}

void PinLiveWindowMirror::restoreOriginalWindowIfHidden() {
    if (originalHidden_ && windowHook_) {
        windowHook_(true);
        originalHidden_ = false;
    }
}

}  // namespace pixelpin::ui
