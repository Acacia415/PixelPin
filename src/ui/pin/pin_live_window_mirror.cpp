#include "ui/pin/pin_live_window_mirror.hpp"

#include <algorithm>

#include <QEvent>
#include <QImage>

#include "ui/pin/pin_window.hpp"

namespace swooframe::ui {

PinLiveWindowMirror::PinLiveWindowMirror(
    PinWindow* targetPin, std::unique_ptr<PinNativeWindowSource> source, QObject* parent)
    : QObject(parent ? parent : targetPin), pin_(targetPin), source_(std::move(source)) {
    connect(&timer_, &QTimer::timeout, this, &PinLiveWindowMirror::captureTick);
    if (pin_) {
        pin_->attachLiveMirror(this);
        pin_->installEventFilter(this);
        connect(pin_, &PinWindow::stateChanged, this, [this]() { if (active_) syncNative(); });
    }
}

PinLiveWindowMirror::PinLiveWindowMirror(PinWindow* targetPin, FrameSupplier supplier, QObject* parent)
    : QObject(parent ? parent : targetPin), pin_(targetPin), supplier_(std::move(supplier)) {
    connect(&timer_, &QTimer::timeout, this, &PinLiveWindowMirror::captureTick);
    if (pin_) pin_->attachLiveMirror(this);
}

PinLiveWindowMirror::~PinLiveWindowMirror() { stop(); }

void PinLiveWindowMirror::setOriginalWindowHook(OriginalWindowVisibilityHook hook, bool hideOriginalWhileActive) {
    windowHook_ = std::move(hook);
    if (hideOriginalWhileActive && active_ && windowHook_ && !originalHidden_) {
        windowHook_(false);
        originalHidden_ = true;
    }
}

bool PinLiveWindowMirror::start(int fps) {
    if (frozenStatic_ || pin_.isNull() || (!source_ && !supplier_)) return false;
    active_ = true;
    paused_ = false;
    if (source_) {
        if ((pin_->settings().pin_hide_original_window && !source_->hideOriginal()) || !syncNative()) {
            stop();
            return false;
        }
        timer_.start(250);
        return true;
    }
    if (windowHook_ && !originalHidden_ && pin_->settings().pin_hide_original_window) {
        windowHook_(false);
        originalHidden_ = true;
    }
    captureTick();
    timer_.start(std::max(16, 1000 / std::clamp(fps, 1, 60)));
    return true;
}

void PinLiveWindowMirror::stop() {
    timer_.stop();
    active_ = false;
    paused_ = false;
    if (source_) source_->stop();
    nativeReady_ = false;
    if (originalHidden_ && windowHook_) {
        windowHook_(true);
        originalHidden_ = false;
    }
}

void PinLiveWindowMirror::setPaused(bool paused) {
    if (!active_ || paused_ == paused) return;
    paused_ = paused;
    if (source_) syncNative();
}

bool PinLiveWindowMirror::syncNative() {
    if (!source_ || !pin_) return false;
    const auto previous = sourceState_;
    const bool wasReady = nativeReady_;
    sourceState_ = source_->state();
    if (sourceState_ == PinSourceState::Closed) {
        nativeReady_ = false;
        timer_.stop();
        source_->stop();
    } else {
        const QRect content = pin_->contentRect();
        const double dpr = pin_->devicePixelRatioF();
        const QRect physical(qRound(content.x() * dpr), qRound(content.y() * dpr),
                             std::max(1, qRound(content.width() * dpr)),
                             std::max(1, qRound(content.height() * dpr)));
        nativeReady_ = source_->synchronize(static_cast<quintptr>(pin_->winId()), physical,
                                            pin_->isVisible() && !paused_);
    }
    if (sourceState_ != previous || nativeReady_ != wasReady) pin_->update();
    return nativeReady_;
}

bool PinLiveWindowMirror::eventFilter(QObject* receiver, QEvent* event) {
    if (receiver == pin_ && active_ && source_) {
        switch (event->type()) {
        case QEvent::WinIdChange:
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Resize:
            QTimer::singleShot(0, this, [this]() { if (active_) syncNative(); });
            break;
        default: break;
        }
    }
    return QObject::eventFilter(receiver, event);
}

QString PinLiveWindowMirror::sourceTitle() const {
    const QString title = source_ ? source_->title() : QString{};
    return title.isEmpty() ? QStringLiteral("未命名窗口") : title;
}

QImage PinLiveWindowMirror::captureSource() const {
    return source_ ? source_->capture() : QImage{};
}

bool PinLiveWindowMirror::captureTick() {
    if (!active_ || frozenStatic_ || pin_.isNull()) return false;
    if (source_) return syncNative();
    if (paused_ || !supplier_) return false;
    const contracts::ImageBuffer next = supplier_();
    if (next.empty()) return false;
    const QImage view(next.data(), next.width(), next.height(), next.stride(), QImage::Format_RGBA8888);
    pin_->updateLiveFrame(view.copy());
    emit frameRefreshed(++frameCount_);
    return true;
}

bool PinLiveWindowMirror::freezeToStaticImage() {
    if (frozenStatic_) return false;
    const QImage captured = captureSource();
    if (pin_ && !captured.isNull()) pin_->updateLiveFrame(captured);
    stop();
    frozenStatic_ = true;
    if (pin_) {
        pin_->removeEventFilter(this);
        pin_->detachLiveMirror(this);
        pin_->saveOpenArchive();
    }
    emit frozenToStaticImage();
    return true;
}

}  // namespace swooframe::ui
