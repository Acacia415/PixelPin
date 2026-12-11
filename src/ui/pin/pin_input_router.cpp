#include "ui/pin/pin_window.hpp"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QUrl>

namespace pixelpin::ui {

void PinWindow::mousePressEvent(QMouseEvent* event) {
    if (closed_ || viewport_.clickThrough) return;
    const auto local = event->position();
    const auto source = mapLocalToSource(local, false);
    const auto modifiers = event->modifiers();
    const auto drag = pinDragBinding(event->button(), modifiers);
    mouse_.click = pinClickBinding(event->button(), modifiers);
    mouse_.button = event->button();
    mouse_.pressGlobal = event->globalPosition();
    mouse_.moved = false;
    mouse_.suppressContextMenu = false;
    if (event->button() == Qt::LeftButton && source && markup_->beginPointerAtSource(
            *source, transformedImage_.size(), modifiers.testFlag(Qt::AltModifier), modifiers.testFlag(Qt::ShiftModifier))) {
        mouse_.click = 0;
        update();
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton && markup_->handleRightClick(transformedImage_.size())) {
        mouse_.click = 0;
        mouse_.suppressContextMenu = true;
        update();
        event->accept();
        return;
    }
    const bool locked = viewport_.locked && (settings_.pin_lock_type & 1);
    if (!locked && thumbnail_.collapsed && drag && drag == settings_.pin_move_roi_region) {
        panningThumbnailRoi_ = true;
        roiPanLastLocal_ = local;
        event->accept();
        return;
    }
    const bool ignoreOcr = drag && drag == settings_.pin_mouse_adjust_ignore_ocr;
    const bool adjust = ignoreOcr || (drag && drag == settings_.pin_mouse_adjust);
    if (!locked && adjust) {
        if (!ignoreOcr && isOcrLayerActive()) {
            if (const auto badge = ocrLayer_.hitTestBadge(local, QRectF(contentRect()), visibleSourceRect())) {
                mouse_.click = 0;
                emit qrReferenceClicked(badge->payload, badge->isQrCode);
                event->accept();
                return;
            }
            if (source && ocrLayer_.beginSelection(*source)) {
                mouse_.click = 0;
                update();
                event->accept();
                return;
            }
            ocrLayer_.clearSelection();
            update();
        }
        draggingWindow_ = true;
        dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void PinWindow::mouseMoveEvent(QMouseEvent* event) {
    const QPointF local = event->position();
    if (mouse_.button != Qt::NoButton && (event->globalPosition() - mouse_.pressGlobal).manhattanLength() >=
        QApplication::startDragDistance()) mouse_.moved = true;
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
            if (const auto source = mapLocalToSource(event->position(), true))
                markup_->endPointerAtSource(*source, transformedImage_.size(), event->modifiers().testFlag(Qt::ShiftModifier));
            mouse_.button = Qt::NoButton;
            update();
            event->accept();
            return;
        }
    }
    if (event->button() == mouse_.button) {
        if (ocrLayer_.isSelecting()) {
            ocrLayer_.endSelection();
            mouse_.button = Qt::NoButton;
            update();
            event->accept();
            return;
        }
        const bool wasDragging = draggingWindow_ || panningThumbnailRoi_;
        const bool right = mouse_.button == Qt::RightButton;
        const bool moved = mouse_.moved;
        const auto click = std::exchange(mouse_.click, 0);
        mouse_.button = Qt::NoButton;
        draggingWindow_ = panningThumbnailRoi_ = false;
        if (wasDragging) setCursor(Qt::OpenHandCursor);
        if (right) mouse_.suppressContextMenu |= moved || click != 0;
        if ((!moved && dispatchMouseClick(click, *event)) || wasDragging) {
            event->accept();
            return;
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void PinWindow::mouseDoubleClickEvent(QMouseEvent* event) {
    mouse_.click = 0;
    mouse_.button = Qt::NoButton;
    draggingWindow_ = panningThumbnailRoi_ = false;
    if (event->button() == Qt::RightButton) mouse_.suppressContextMenu = true;
    if (dispatchMouseClick(pinClickBinding(event->button(), event->modifiers(), true), *event)) {
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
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
