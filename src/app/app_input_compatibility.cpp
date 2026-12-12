#include "app_controller.hpp"

#include <QEvent>
#include <QKeyEvent>

#include "ui/overlay/capture_session.hpp"

namespace pixelpin::app {

namespace {

std::optional<QString> globalMouseAction(contracts::GlobalActionId action) {
    using contracts::GlobalActionId;
    switch (action) {
    case GlobalActionId::Capture: return QStringLiteral("copy");
    case GlobalActionId::PinClipboard: return QStringLiteral("pin");
    case GlobalActionId::OcrCapture: return QStringLiteral("ocr");
    case GlobalActionId::QuickSaveCapture: return QStringLiteral("quick_save");
    case GlobalActionId::TranslateCapture: return QStringLiteral("translate");
    case GlobalActionId::EditCapture: return QString{};
    case GlobalActionId::SaveCapture: return QStringLiteral("save");
    default: return std::nullopt;
    }
}

}  // namespace

void AppController::handleGlobalMouseGesture(const contracts::MouseGestureEvent& event) {
    if (exitPending_) return;
    using contracts::MouseGesturePhase;
    if (event.phase == MouseGesturePhase::Started) {
        if (currentSettings().shortcuts_disabled || !activeRecorder_.isNull() || !activeLongShot_.isNull() ||
            (activeCapture_ && activeCapture_->isActive())) return;
        const auto preset = globalMouseAction(event.action);
        if (!preset) return;
        delayedCaptureTimer_.stop();
        globalMouseCapture_ = createCaptureSession(*preset, interactiveUi_, false, &event);
        return;
    }

    auto* capture = globalMouseCapture_.data();
    if (!capture || !capture->isActive() || !capture->waitsForExternalDragRelease()) return;
    switch (event.phase) {
    case MouseGesturePhase::Dragging:
        capture->moveCursor(event.currentPoint);
        break;
    case MouseGesturePhase::Completed:
        globalMouseCapture_.clear();
        capture->endDrag(event.currentPoint);
        break;
    case MouseGesturePhase::Cancelled:
        globalMouseCapture_.clear();
        capture->cancel();
        break;
    default:
        break;
    }
}

bool AppController::eventFilter(QObject* watched, QEvent* event) {
    if (!ignoreCopyMacros_) return QObject::eventFilter(watched, event);
    if (event->type() == QEvent::MouseButtonRelease) {
        lastMouseRelease_ = inputClock_.elapsed();
    } else if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<const QKeyEvent*>(event);
        const qint64 now = inputClock_.elapsed();
        if (key->key() == Qt::Key_Control) {
            lastControlPress_ = now;
        } else if (key->key() == Qt::Key_C && key->modifiers().testFlag(Qt::ControlModifier)) {
            constexpr qint64 releaseWindow = 300;
            constexpr qint64 controlToCopyWindow = 100;
            if (lastMouseRelease_ >= 0 && lastControlPress_ >= lastMouseRelease_ &&
                now - lastMouseRelease_ <= releaseWindow && now - lastControlPress_ <= controlToCopyWindow) {
                return true;
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace pixelpin::app
