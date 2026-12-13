#include "ui/overlay/overlay_screen_widget.hpp"

#include <cmath>

#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_frame_painter.hpp"
#include "ui/overlay/selection_rect_controller.hpp"

namespace pixelpin::ui {

contracts::PixelPoint OverlayScreenWidget::mapEventToPhysical(const QPointF& localPos) const noexcept {
    if (!frame_.display.physical.isValid() || !frame_.display.logical.isValid()) {
        return {static_cast<int32_t>(std::lround(localPos.x())), static_cast<int32_t>(std::lround(localPos.y()))};
    }
    return frame_.display.localToPhysical({localPos.x(), localPos.y()});
}

void OverlayScreenWidget::refreshSurfaceCursor(contracts::PixelPoint physicalPoint, const QPointF& localPos) {
    if (!session_) return;
    if (session_->qrLayer().hitAt(*this, localPos) ||
        (session_->selection().has_value() && !session_->isDragging() && currentInfoPillRect().contains(localPos))) {
        setCursor(Qt::PointingHandCursor);
        return;
    }
    if (const auto selection = session_->selection(); selection &&
        session_->canvasBridge().isCornerHandleAt(physicalPoint, *selection, session_->isAltDown())) {
        setCursor(Qt::PointingHandCursor);
        return;
    }
    if (session_->selection().has_value() && !session_->canvasBridge().activeToolSlot().isEmpty()
        && (session_->selection()->contains(physicalPoint) || !session_->settings().mark_limit_to_selection)) {
        const auto& canvas = session_->canvasBridge();
        const bool move = (canvas.isAnnotationDragging() || (!session_->isShiftDown() && !session_->isAltDown()))
            && canvas.movableMosaicAt(physicalPoint, *session_->selection());
        setCursor(move ? QCursor(Qt::SizeAllCursor) : canvas.markToolCursor(1.0 / crossDpr_));
        return;
    }
    const SelectionHandle handle = session_->selectionHandleAt(physicalPoint);
    if (handle != SelectionHandle::None) {
        setCursor(cursorShapeForHandle(handle));
        return;
    }
    if (session_->selection().has_value() && session_->selection()->contains(physicalPoint)) {
        setCursor(Qt::SizeAllCursor);
        return;
    }
    setCursor(buildCaptureCrossCursor(crossDpr_));
}

void OverlayScreenWidget::mousePressEvent(QMouseEvent* event) {
    if (!session_ || session_->isModalOpen() || session_->waitsForExternalDragRelease()) return;
    const QPointF localPos = event->position();
    const contracts::PixelPoint pt = mapEventToPhysical(localPos);
    session_->syncKeyboardModifiers(event->modifiers());

    if (session_->isDrawingPolygon()) {
        if (event->button() == Qt::LeftButton) session_->addPolygonVertex(pt);
        else if (event->button() == Qt::RightButton && !session_->finishPolygon()) {
            QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            session_->handleKeyPress(&escape);
        }
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        if (const auto payload = session_->qrLayer().copyAt(*this, localPos); !payload.isEmpty()) {
            emit session_->qrCodeCopied(payload);
            event->accept();
            return;
        }
        if (session_->selection().has_value() && !session_->isDragging() && currentInfoPillRect().contains(localPos)) {
            session_->openCoordinateEditor(this);
            event->accept();
            return;
        }
        if (const auto sel = session_->selection(); sel.has_value()) {
            const SelectionHandle selHandle = session_->selectionHandleAt(pt);
            const bool preferAnnotation = !session_->canvasBridge().activeToolSlot().isEmpty()
                || session_->canvasBridge().hasInlineTextEditor()
                || selHandle == SelectionHandle::None;
            if (preferAnnotation && session_->canvasBridge().beginPointerInteraction(
                    pt, *sel, session_->isAltDown(), session_->isShiftDown(), this)) {
                event->accept();
                return;
            }
        }
        const bool manual = !session_->selection().has_value() && event->modifiers().testFlag(Qt::ShiftModifier);
        session_->beginDrag(pt, manual);
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        session_->handleRightClick(pt);
        event->accept();
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        session_->triggerConfiguredClickAction(pt, session_->settings().capture_middle_action);
        event->accept();
    }
}

void OverlayScreenWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (!session_ || session_->isModalOpen() || session_->waitsForExternalDragRelease() ||
        session_->canvasBridge().hasInlineTextEditor()) return;
    if (event->button() == Qt::LeftButton && session_->isDrawingPolygon()) {
        session_->addPolygonVertex(mapEventToPhysical(event->position()));
        session_->finishPolygon();
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && session_->qrLayer().hitAt(*this, event->position())) {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const auto point = mapEventToPhysical(event->position());
        if (currentInfoPillRect().contains(event->position()) && session_->selection()) {
            session_->openCoordinateEditor(this);
        } else {
            const auto action = session_->settings().capture_double_action;
            auto& canvas = session_->canvasBridge();
            if (const auto selection = session_->selection(); selection && canvas.finishPolylineAt(point, *selection, session_->isShiftDown())) {
                event->accept();
                return;
            }
            if (action != 16) canvas.prepareForDoubleClickCommit();
            if (const auto selection = session_->selection();
                !selection || !canvas.editAnnotationTextAt(point, *selection, this)) {
                session_->triggerConfiguredClickAction(point, action);
            }
        }
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void OverlayScreenWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!session_) return;
    session_->syncKeyboardModifiers(event->modifiers());
    const QPointF localPos = event->position();
    const contracts::PixelPoint pt = mapEventToPhysical(localPos);
    if (session_->canvasBridge().isAnnotationDragging() && session_->selection().has_value()) {
        session_->canvasBridge().updatePointerInteraction(pt, *session_->selection(), session_->isShiftDown(), session_->isAltDown());
    }
    session_->moveCursor(pt);
    if (session_->qrLayer().hover(*this, localPos)) update();
    updateInfoOptionsHover(localPos);
    refreshSurfaceCursor(pt, localPos);
    event->accept();
}

void OverlayScreenWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (!session_) return;
    if (event->button() == Qt::LeftButton) {
        session_->syncKeyboardModifiers(event->modifiers());
        const contracts::PixelPoint pt = mapEventToPhysical(event->position());
        if (session_->canvasBridge().isAnnotationDragging() && session_->selection().has_value()) {
            session_->canvasBridge().endPointerInteraction(pt, *session_->selection(), session_->isShiftDown(), session_->isAltDown());
            refreshSurfaceCursor(pt, event->position());
            event->accept();
            return;
        }
        if (session_->isDragging() && !session_->waitsForExternalDragRelease()) {
            session_->endDrag(pt);
            refreshSurfaceCursor(pt, event->position());
            event->accept();
        }
    }
}

void OverlayScreenWidget::leaveEvent(QEvent* event) {
    if (session_ && session_->qrLayer().clearHover()) update();
    QWidget::leaveEvent(event);
}

void OverlayScreenWidget::wheelEvent(QWheelEvent* event) {
    if (!session_ || !session_->isActive() || session_->isModalOpen() || session_->isDragging()) return;
    if (event->phase() == Qt::ScrollMomentum) { event->accept(); return; }
    if (isCursorOverOverlayUi(event->position())) return;
    const QPoint angle = event->angleDelta();
    const int delta = (std::abs(angle.y()) >= std::abs(angle.x())) ? angle.y() : angle.x();
    if (delta != 0 && session_->handleWheel(mapEventToPhysical(event->position()), delta)) {
        event->accept();
    }
}

void OverlayScreenWidget::keyPressEvent(QKeyEvent* event) {
    if (session_ && session_->handleKeyPress(event)) {
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void OverlayScreenWidget::keyReleaseEvent(QKeyEvent* event) {
    if (session_ && session_->handleKeyRelease(event)) {
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

}  // namespace pixelpin::ui
