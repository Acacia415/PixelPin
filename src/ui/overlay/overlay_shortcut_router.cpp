#include "ui/overlay/capture_session.hpp"

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>

namespace pixelpin::ui {

namespace {

QString slotForShiftedDigit(int key) {
    switch (key) {
        case Qt::Key_1: case Qt::Key_Exclam: return QStringLiteral("geometry");
        case Qt::Key_3: case Qt::Key_NumberSign: return QStringLiteral("arrow");
        case Qt::Key_4: case Qt::Key_Dollar: return QStringLiteral("serial");
        case Qt::Key_5: case Qt::Key_Percent: return QStringLiteral("pencil");
        case Qt::Key_7: case Qt::Key_Ampersand: return QStringLiteral("mosaic");
        case Qt::Key_8: case Qt::Key_Asterisk: return QStringLiteral("text");
        case Qt::Key_9: case Qt::Key_ParenLeft: return QStringLiteral("eraser");
        case Qt::Key_0: case Qt::Key_ParenRight: return QStringLiteral("spotlight");
        default: return {};
    }
}

}  // namespace

bool CaptureSession::nudgeSelection(int32_t dx, int32_t dy, SelectionNudgeMode mode) {
    if (!active_ || !selection_.has_value() || dragging_ ||
        (!polygonClip_.isEmpty() && mode != SelectionNudgeMode::Move)) return false;
    const contracts::PixelRect updated = computeNudgeRect(*selection_, dx, dy, mode, snapshot_.virtualBounds);
    if (updated == *selection_) return false;
    setSelection(updated);
    return true;
}

bool CaptureSession::handleWheel(contracts::PixelPoint point, int delta) {
    if (!active_ || polygonMode_ || dragging_ || canvasBridge_.isAnnotationDragging() || isModalOpen() || delta == 0) return false;
    if (!selection_.has_value()) {
        if (settings_.element_detection < 2 || !(settings_.capture_wheel_functions & 1) || hoverStack_.empty()) {
            return false;
        }
        cursor_ = point;
        if (delta > 0 && hoverStack_.activeIndex + 1 < hoverStack_.hierarchy.size()) {
            ++hoverStack_.activeIndex;
        } else if (delta < 0 && hoverStack_.activeIndex > 0) {
            --hoverStack_.activeIndex;
        } else {
            return false;
        }
        if (const auto* hit = hoverStack_.active()) {
            hoverRawRect_ = hit->bounds.intersection(snapshot_.virtualBounds);
            if (hoverRawRect_.has_value()) {
                hoverTransition_.setTarget(*hoverRawRect_, false);
            }
        }
        refreshAllOverlays(true);
        return true;
    }
    if (canvasBridge_.adjustStyleByWheel(delta)) {
        return true;
    }
    if (!(settings_.capture_wheel_functions & 2)) return false;
    const contracts::PixelRect updated = computeWheelResizeRect(*selection_, delta, snapshot_.virtualBounds);
    if (updated == *selection_) return false;
    setSelection(updated);
    return true;
}

void CaptureSession::handleRightClick(contracts::PixelPoint /*point*/) {
    if (!active_ || isModalOpen()) return;
    if (selection_.has_value()) {
        if (canvasBridge_.handleRightClick(*selection_)) {
            return;
        }
        if (!canvasBridge_.activeToolSlot().isEmpty()) {
            canvasBridge_.setActiveToolSlot(QString{});
            return;
        }
        selection_.reset();
        polygonClip_ = {};
        lockedAspectRatio_.reset();
        cachedCleanRect_.reset();
        canvasBridge_.resetForSelection(std::nullopt);
        manualToolbarOwner_ = nullptr;
        manualToolbarPos_.reset();
        probeHoverElement(cursor_);
        refreshAllOverlays(true);
        emit selectionChanged(std::nullopt);
    } else {
        cancel();
    }
}

void CaptureSession::triggerConfiguredClickAction(contracts::PixelPoint point, int actionCode) {
    if (!active_) return;
    cursor_ = point;
    if (!selection_.has_value() && hoverRawRect_.has_value()) {
        setSelection(*hoverRawRect_);
    }
    if (!selection_.has_value()) return;
    if (actionCode == 1) commit(QStringLiteral("copy"));
    else if (actionCode == 2) commit(QStringLiteral("pin"));
    else if (actionCode == 3) openSaveDialog();
}

const contracts::ScreenFrame* CaptureSession::cursorScreenFrame() const noexcept {
    for (const auto& frame : snapshot_.frames) {
        if (frame.display.physical.contains(cursor_)) return &frame;
    }
    return snapshot_.frames.empty() ? nullptr : &snapshot_.frames.front();
}

MagnifierCoordinateInfo CaptureSession::magnifierCoordinates() const noexcept {
    const auto* frame = cursorScreenFrame();
    const std::optional<contracts::PixelRect> phys = frame ? std::optional(frame->display.physical) : std::nullopt;
    return computeMagnifierCoordinates(cursor_, selection_, phys, magnifierOptions_.relativeCoordinates);
}

QColor CaptureSession::samplePhysicalColor(contracts::PixelPoint point) const {
    for (const auto& frame : snapshot_.frames) {
        if (frame.display.physical.contains(point) && !frame.image.empty()) {
            const int32_t lx = point.x - frame.display.physical.x;
            const int32_t ly = point.y - frame.display.physical.y;
            const uint8_t* px = frame.image.rowPtr(ly) + static_cast<std::size_t>(lx) * 4;
            return QColor(px[0], px[1], px[2], px[3]);
        }
    }
    return QColor(0, 0, 0);
}

QString CaptureSession::magnifierColorText(std::optional<QColor> colorOverride) const {
    if (magnifierOptions_.colorFormat.isEmpty()) return {};
    const QColor c = colorOverride.value_or(samplePhysicalColor(cursor_));
    return formatMagnifierColorValue(c, magnifierOptions_.colorFormat, cursor_, selection_, magnifierOptions_.formats);
}

bool CaptureSession::switchMagnifierColorFormat() {
    if (!active_ || isModalOpen() || magnifierOptions_.colorFormat.isEmpty()) return false;
    const auto next = nextEnabledColorFormat(magnifierOptions_.colorFormat, magnifierOptions_.formats);
    if (next.name == magnifierOptions_.colorFormat) return false;
    magnifierOptions_.colorFormat = next.name;
    refreshAllOverlays(true);
    emit magnifierOptionsChanged(magnifierOptions_);
    return true;
}

bool CaptureSession::switchMagnifierCoordinateMode() {
    if (!active_ || isModalOpen() || !magnifierCoordinates().relativeAvailable) return false;
    magnifierOptions_.relativeCoordinates = !magnifierOptions_.relativeCoordinates;
    refreshAllOverlays(true);
    emit magnifierOptionsChanged(magnifierOptions_);
    return true;
}

bool CaptureSession::copyMagnifierColorToClipboard() {
    if (!active_ || isModalOpen() || magnifierOptions_.colorFormat.isEmpty()) return false;
    const QString text = magnifierColorText();
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(text);
    }
    emit colorCopied(text);
    cancel();
    return true;
}

bool CaptureSession::handleKeyPress(QKeyEvent* event) {
    if (!active_ || !event) return false;
    syncKeyboardModifiers(event->modifiers());

    if (event->modifiers() == Qt::NoModifier && handlePolygonKey(event->key())) return true;
    if (canvasBridge_.handleKeyPress(event, selection_)) {
        return true;
    }

    if (selection_.has_value() && event->modifiers() == Qt::ShiftModifier) {
        if (const QString slot = slotForShiftedDigit(event->key()); !slot.isEmpty()) {
            shiftTapArmed_ = false;
            canvasBridge_.setActiveToolSlot(canvasBridge_.activeToolSlot() == slot ? QString{} : slot);
            return true;
        }
    }

    switch (event->key()) {
        case Qt::Key_Escape:
            cancel();
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            return commit(QStringLiteral("copy"));
        case Qt::Key_Space:
            if (!event->isAutoRepeat()) setSpaceDown(true);
            return true;
        case Qt::Key_Shift:
            if (!event->isAutoRepeat()) shiftTapArmed_ = !dragging_ && !canvasBridge_.isAnnotationDragging();
            return true;
        case Qt::Key_Alt:
            if (!event->isAutoRepeat() && !dragging_ && !canvasBridge_.isAnnotationDragging()) toggleAuxiliary();
            return true;
        case Qt::Key_S:
            if (event->modifiers().testFlag(Qt::ControlModifier)) return openSaveDialog() != nullptr;
            break;
        case Qt::Key_C:
            if (event->modifiers() == Qt::NoModifier) return copyMagnifierColorToClipboard();
            if (event->modifiers().testFlag(Qt::ControlModifier)) return commit(QStringLiteral("copy"));
            break;
        case Qt::Key_P:
            if (event->modifiers() == Qt::NoModifier) return switchMagnifierCoordinateMode();
            break;
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Up:
        case Qt::Key_Down: {
            const int32_t dx = (event->key() == Qt::Key_Left) ? -1 : ((event->key() == Qt::Key_Right) ? 1 : 0);
            const int32_t dy = (event->key() == Qt::Key_Up) ? -1 : ((event->key() == Qt::Key_Down) ? 1 : 0);
            const auto mode = event->modifiers().testFlag(Qt::ShiftModifier) ? SelectionNudgeMode::Expand
                : (event->modifiers().testFlag(Qt::ControlModifier) ? SelectionNudgeMode::Shrink : SelectionNudgeMode::Move);
            return nudgeSelection(dx, dy, mode);
        }
        default:
            break;
    }
    return false;
}

bool CaptureSession::handleKeyRelease(QKeyEvent* event) {
    if (!active_ || !event) return false;
    syncKeyboardModifiers(event->modifiers());
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        setSpaceDown(false);
        return true;
    }
    if (event->key() == Qt::Key_Shift && !event->isAutoRepeat()) {
        const bool shouldSwitch = shiftTapArmed_ && !dragging_ && !canvasBridge_.isAnnotationDragging();
        shiftTapArmed_ = false;
        if (shouldSwitch) return switchMagnifierColorFormat();
    }
    return false;
}

}  // namespace pixelpin::ui
