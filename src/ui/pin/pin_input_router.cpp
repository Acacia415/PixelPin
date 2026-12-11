#include "ui/pin/pin_window.hpp"

#include <algorithm>
#include <cmath>

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QUrl>
#include <QWheelEvent>

namespace pixelpin::ui {

void PinWindow::mousePressEvent(QMouseEvent* event) {
    const QPointF local = event->position();
    const auto srcOpt = mapLocalToSource(local, false);

    if (event->button() == Qt::LeftButton) {
        if (srcOpt.has_value() && markup_->beginPointerAtSource(
                *srcOpt, transformedImage_.size(),
                event->modifiers().testFlag(Qt::AltModifier),
                event->modifiers().testFlag(Qt::ShiftModifier))) {
            update();
            event->accept();
            return;
        }
        if (isOcrLayerActive()) {
            if (const auto badge = ocrLayer_.hitTestBadge(local, QRectF(contentRect()), visibleSourceRect()); badge.has_value()) {
                emit qrReferenceClicked(badge->payload, badge->isQrCode);
                event->accept();
                return;
            }
            if (srcOpt.has_value() && ocrLayer_.beginSelection(*srcOpt)) {
                update();
                event->accept();
                return;
            }
            ocrLayer_.clearSelection();
            update();
        }
        if (thumbnail_.collapsed && event->modifiers().testFlag(Qt::AltModifier)) {
            panningThumbnailRoi_ = true;
            roiPanLastLocal_ = local;
            event->accept();
            return;
        }
        if (viewport_.locked && (settings_.pin_lock_type & 1)) {
            toast_->showToast(QStringLiteral("贴图已锁定位置"));
            event->accept();
            return;
        }
        draggingWindow_ = true;
        dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton && markup_->handleRightClick(transformedImage_.size())) {
        update();
        event->accept();
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        resetViewportTransform();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void PinWindow::mouseMoveEvent(QMouseEvent* event) {
    const QPointF local = event->position();
    if (markup_->isDrawing()) {
        if (const auto src = mapLocalToSource(local, true); src.has_value()) {
            markup_->updatePointerAtSource(*src, transformedImage_.size(), event->modifiers().testFlag(Qt::ShiftModifier));
            update();
        }
        event->accept();
        return;
    }
    if (ocrLayer_.isSelecting()) {
        if (const auto src = mapLocalToSource(local, true); src.has_value()) {
            ocrLayer_.updateSelection(*src);
            update();
        }
        event->accept();
        return;
    }
    if (panningThumbnailRoi_) {
        const QPointF deltaLocal = roiPanLastLocal_ - local;
        roiPanLastLocal_ = local;
        const QRectF cr(contentRect());
        if (!cr.isEmpty()) {
            const QPointF srcDelta(
                deltaLocal.x() * thumbnail_.sourceCropRect.width() / cr.width(),
                deltaLocal.y() * thumbnail_.sourceCropRect.height() / cr.height());
            thumbnail_.sourceCropRect = panThumbnailSourceCrop(thumbnail_.sourceCropRect, srcDelta, transformedImage_.size());
            update();
        }
        event->accept();
        return;
    }
    if (draggingWindow_) {
        move(event->globalPosition().toPoint() - dragOffset_);
        if (thumbnail_.collapsed) thumbnail_.movedWhileCollapsed = true;
        event->accept();
        return;
    }
    if (markup_->canvas().isAutoMosaicActive()) {
        const auto hit = mapLocalToSource(local, false);
        const contracts::PixelPoint point = hit ? contracts::PixelPoint{qRound(hit->x()), qRound(hit->y())}
                                                : contracts::PixelPoint{-1, -1};
        if (markup_->canvas().hoverAutoMosaic(point, {0, 0, transformedImage_.width(), transformedImage_.height()})) update();
    }
    if (markup_->hasActiveTool() && QRectF(contentRect()).contains(local)) {
        setCursor(markup_->canvas().activeToolSlot() == QStringLiteral("text") ? Qt::IBeamCursor : Qt::CrossCursor);
    } else if (isOcrLayerActive()) {
        if (ocrLayer_.hitTestBadge(local, QRectF(contentRect()), visibleSourceRect()).has_value()) {
            setCursor(Qt::PointingHandCursor);
        } else if (const auto src = mapLocalToSource(local, false); src.has_value() && ocrLayer_.characterAt(*src) >= 0) {
            setCursor(Qt::IBeamCursor);
        } else {
            setCursor(Qt::OpenHandCursor);
        }
    } else {
        setCursor(Qt::OpenHandCursor);
    }
}

void PinWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (markup_->isDrawing()) {
            if (const auto src = mapLocalToSource(event->position(), true); src.has_value()) {
                markup_->endPointerAtSource(*src, transformedImage_.size(), event->modifiers().testFlag(Qt::ShiftModifier));
            }
            update();
            event->accept();
            return;
        }
        if (ocrLayer_.isSelecting()) {
            ocrLayer_.endSelection();
            update();
            event->accept();
            return;
        }
        panningThumbnailRoi_ = false;
        if (draggingWindow_) {
            draggingWindow_ = false;
            setCursor(Qt::OpenHandCursor);
            event->accept();
            return;
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void PinWindow::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (thumbnail_.collapsed) setThumbnailCollapsed(false);
        else if (settings_.pin_mouse_close == 2) requestClose(false);
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void PinWindow::wheelEvent(QWheelEvent* event) {
    const int delta = (std::abs(event->angleDelta().y()) >= std::abs(event->angleDelta().x()))
        ? event->angleDelta().y() : event->angleDelta().x();
    if (delta == 0) return;

    if (markup_->handleWheel(delta)) {
        event->accept();
        return;
    }
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        const int step = std::max(1, settings_.pin_wheel_opacity_step);
        setPinOpacityPercent(viewport_.opacityPercent + (delta > 0 ? step : -step), true);
        event->accept();
        return;
    }
    if (viewport_.locked && (settings_.pin_lock_type & 2)) {
        toast_->showToast(QStringLiteral("贴图已锁定缩放"));
        event->accept();
        return;
    }
    if (thumbnail_.collapsed) {
        if (settings_.pin_wheel_zoom_in_thumbnail) {
            thumbnail_.sourceCropRect = zoomThumbnailSourceCrop(thumbnail_.sourceCropRect, delta, transformedImage_.size());
            update();
        }
        event->accept();
        return;
    }
    const bool fine = event->modifiers().testFlag(Qt::AltModifier);
    const double nextZoom = computeNextWheelZoom(
        viewport_.zoom, delta, settings_.pin_wheel_step, settings_.pin_wheel_fine_step, fine);
    setZoom(nextZoom, event->position());
    event->accept();
}

void PinWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData() && (event->mimeData()->hasImage() || event->mimeData()->hasUrls())) {
        event->acceptProposedAction();
    }
}

void PinWindow::dropEvent(QDropEvent* event) {
    if (!event->mimeData()) return;
    QImage dropped;
    if (event->mimeData()->hasImage()) {
        dropped = qvariant_cast<QImage>(event->mimeData()->imageData());
    } else if (event->mimeData()->hasUrls()) {
        for (const QUrl& u : event->mimeData()->urls()) {
            if (u.isLocalFile() && dropped.load(u.toLocalFile())) break;
        }
    }
    if (replacePinImage(dropped)) event->acceptProposedAction();
}

bool PinWindow::replacePinImage(const QImage& image) {
    if (image.isNull()) return false;
    baseImage_ = image;
    rebuildTransformedImage();
    ocrLayer_.clear();
    ocrCompleted_ = false;
    setZoom(1.0);
    if (ocrEngine_ && textSelectable_) runSilentOcr();
    return true;
}

}  // namespace pixelpin::ui
