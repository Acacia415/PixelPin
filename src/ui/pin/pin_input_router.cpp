#include "ui/pin/pin_window.hpp"
#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_multi_selection.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMetaMethod>
#include <QMimeData>
#include <QMouseEvent>

namespace swooframe::ui {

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
    mouse_.lockDragPending = false;
    mouse_.contentDragPending = false;
    mouse_.roiSelection.reset();
    mouse_.resizeEdges = {};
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
    mouse_.contentDragPending = drag && drag == settings_.pin_mouse_drag_content;
    if (mouse_.contentDragPending) {
        event->accept();
        return;
    }
    const bool locked = viewport_.locked && (settings_.pin_lock_type & 1);
    if (locked) mouse_.lockDragPending = event->button() == Qt::LeftButton;
    if (!locked && thumbnail_.collapsed && drag && drag == settings_.pin_move_roi_region) {
        mouse_.panningThumbnailRoi = true;
        mouse_.roiPanLastLocal = local;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (!locked && drag && drag == settings_.pin_select_roi_region) {
        mouse_.roiSelection.emplace(local, local);
        event->accept();
        return;
    }
    const bool ignoreOcr = drag && drag == settings_.pin_mouse_adjust_ignore_ocr;
    const bool adjust = ignoreOcr || (drag && drag == settings_.pin_mouse_adjust);
    if (!locked && adjust) {
        if (settings_.pin_border_resize) mouse_.resizeEdges = pinResizeEdges(local, QRectF(contentRect()), kShadowMargin);
        if (mouse_.resizeEdges) {
            mouse_.resizeStart = QRectF(globalContentRect());
            mouse_.resizeCrop = thumbnail_.sourceCropRect;
            setCursor(pinResizeCursor(mouse_.resizeEdges));
            event->accept();
            return;
        }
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
        mouse_.draggingWindow = true;
        mouse_.dragOffset = event->globalPosition().toPoint() - frameGeometry().topLeft();
        PinMultiSelection::instance().beginDrag(*this);
        if (settings_.pin_hide_on_shake) mouse_.dragShake.start(event->globalPosition().x(), PinDragShake::now());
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
    if (mouse_.contentDragPending) {
        const QPointF delta = event->globalPosition() - mouse_.pressGlobal;
        if (std::hypot(delta.x(), delta.y()) >= std::max(4, QApplication::startDragDistance())) {
            mouse_.contentDragPending = false;
            mouse_.moved = true;
            mouse_.click = 0;
            mouse_.suppressContextMenu = mouse_.button == Qt::RightButton;
            event->accept();
            startContentDrag();
            return;
        }
        event->accept();
        return;
    }
    if (viewport_.locked && (settings_.pin_lock_type & 1)) {
        if (mouse_.lockDragPending && event->buttons().testFlag(Qt::LeftButton)) {
            const auto delta = event->globalPosition() - mouse_.pressGlobal;
            if (std::hypot(delta.x(), delta.y()) > 48.0) {
                mouse_.lockDragPending = false;
                showLockTip();
            }
        }
        event->accept();
        return;
    }
    if (mouse_.roiSelection) {
        const QPointF delta = local - mouse_.roiSelection->topLeft();
        mouse_.moved |= std::abs(delta.x()) >= 4.0 || std::abs(delta.y()) >= 4.0;
        mouse_.roiSelection->setBottomRight(local);
        if (mouse_.moved) update();
        event->accept();
        return;
    }
    if (mouse_.resizeEdges) {
        mouse_.moved = true;
        resizeFromMouse(event->globalPosition());
        event->accept();
        return;
    }
    if (mouse_.panningThumbnailRoi) {
        const QPointF deltaLocal = mouse_.roiPanLastLocal - local;
        mouse_.roiPanLastLocal = local;
        const QRectF cr(contentRect());
        if (!cr.isEmpty()) {
            const QPointF srcDelta(
                deltaLocal.x() * thumbnail_.sourceCropRect.width() / cr.width(),
                deltaLocal.y() * thumbnail_.sourceCropRect.height() / cr.height());
            const QRectF crop = panThumbnailSourceCrop(thumbnail_.sourceCropRect, srcDelta, transformedImage_.size());
            if (crop != thumbnail_.sourceCropRect) {
                thumbnail_.sourceCropRect = crop;
                thumbnail_.movedWhileCollapsed = true;
                update();
                emit stateChanged();
            }
        }
        event->accept();
        return;
    }
    if (mouse_.draggingWindow) {
        const QPoint target = event->globalPosition().toPoint() - mouse_.dragOffset;
        if (target != pos()) {
            mouse_.moved = true;
            move(target);
            PinMultiSelection::instance().movePeers(*this, (event->globalPosition() - mouse_.pressGlobal).toPoint());
            if (thumbnail_.collapsed) thumbnail_.movedWhileCollapsed = true;
            if (settings_.pin_hide_on_shake && mouse_.dragShake.update(event->globalPosition().x(), PinDragShake::now(), dpr_))
                emit dragShakeRequested();
        }
        event->accept();
        return;
    }
    if (markup_->canvas().isAutoMosaicActive()) {
        const auto hit = mapLocalToSource(local, false);
        const contracts::PixelPoint point = hit ? contracts::PixelPoint{qRound(hit->x()), qRound(hit->y())}
                                                : contracts::PixelPoint{-1, -1};
        if (markup_->canvas().hoverAutoMosaic(point, {0, 0, transformedImage_.width(), transformedImage_.height()})) update();
    }
    const bool alt = event->modifiers().testFlag(Qt::AltModifier);
    if (!markup_->annotationsHidden() && (markup_->isToolbarVisible() || alt)) {
        const auto source = mapLocalToSource(local, false);
        if (source && markup_->canvas().isCornerHandleAt({qRound(source->x()), qRound(source->y())},
                {0, 0, transformedImage_.width(), transformedImage_.height()}, alt)) {
            setCursor(Qt::PointingHandCursor);
            return;
        }
        if (source && !alt && !event->modifiers().testFlag(Qt::ShiftModifier) &&
            markup_->canvas().movableMosaicAt({qRound(source->x()), qRound(source->y())},
                {0, 0, transformedImage_.width(), transformedImage_.height()})) {
            setCursor(Qt::SizeAllCursor);
            return;
        }
    }
    if (markup_->hasActiveTool() && QRectF(contentRect()).contains(local)) {
        setCursor(markup_->canvas().markToolCursor(viewport_.zoom / std::max(0.1, dpr_)));
    } else if (const auto edges = settings_.pin_border_resize && !(viewport_.locked && (settings_.pin_lock_type & 1))
                   ? pinResizeEdges(local, QRectF(contentRect()), kShadowMargin) : Qt::Edges{}; edges) {
        setCursor(pinResizeCursor(edges));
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
        mouse_.lockDragPending = false;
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
        const bool wasDragging = mouse_.draggingWindow || mouse_.panningThumbnailRoi || bool(mouse_.resizeEdges);
        const bool right = mouse_.button == Qt::RightButton;
        mouse_.contentDragPending = false;
        const auto roi = std::exchange(mouse_.roiSelection, std::nullopt);
        const bool moved = mouse_.moved;
        const auto click = std::exchange(mouse_.click, 0);
        const auto multi = settings_.pin_mouse_multi_select;
        const auto mods = multi & 0xFFFF0000;
        const bool holding = mods && (event->modifiers().toInt() & mods) == mods;
        PinMultiSelection::instance().release(*this, event->button() == Qt::LeftButton,
                                             moved, holding, click && click == multi);
        mouse_.button = Qt::NoButton;
        mouse_.draggingWindow = mouse_.panningThumbnailRoi = false;
        mouse_.resizeEdges = {};
        if (wasDragging) setCursor(Qt::OpenHandCursor);
        if (right) mouse_.suppressContextMenu |= moved || click != 0;
        if (roi && moved) {
            setThumbnailRegionFromLocalRect(QRectF(roi->topLeft(), event->position()));
            update();
            event->accept();
            return;
        }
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
    mouse_.roiSelection.reset();
    mouse_.contentDragPending = false;
    mouse_.lockDragPending = false;
    mouse_.draggingWindow = mouse_.panningThumbnailRoi = false;
    mouse_.resizeEdges = {};
    if (event->button() == Qt::RightButton) mouse_.suppressContextMenu = true;
    if (event->button() == Qt::LeftButton && !viewport_.clickThrough) {
        const auto point = mapLocalToSource(event->position(), false);
        if (point && markup_->editTextAtSource(*point, transformedImage_.size())) {
            event->accept();
            return;
        }
    }
    PinMultiSelection::instance().restoreAfterDoubleClick(*this);
    if (dispatchMouseClick(pinClickBinding(event->button(), event->modifiers(), true), *event)) {
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void PinWindow::dragEnterEvent(QDragEnterEvent* event) {
    const int mask = settingsStore_ ? settingsStore_->current().pin_supported_types : settings_.pin_supported_types;
    if (event->mimeData() && canAcceptPinMime(*event->mimeData(), mask)) event->acceptProposedAction();
}

void PinWindow::dropEvent(QDropEvent* event) {
    if (const auto* source = qobject_cast<QWidget*>(event->source()); source && source->window() == this) return;
    if (replaceFromMime(event->mimeData())) event->acceptProposedAction();
}

bool PinWindow::replaceFromMime(const QMimeData* mime) {
    const auto cfg = settingsStore_ ? settingsStore_->current() : settings_;
    if (closed_ || viewport_.clickThrough) return false;
    if (viewport_.locked && (cfg.pin_lock_type & 8)) {
        if (cfg.pin_show_lock_tips) showLockTip();
        return false;
    }
    PinShortcutSource source;
    const QImage image = resolvePinMime(mime, cfg.pin_supported_types, {}, &source);
    if (image.isNull()) return false;
    if (isSignalConnected(QMetaMethod::fromSignal(&PinWindow::replacementRequested))) {
        emit replacementRequested(image, source);
        return true;
    }

    if (thumbnail_.collapsed) setThumbnailCollapsed(false);
    markup_->canvas().resetForSelection(std::nullopt);
    markup_->setAnnotationsHidden(false);
    baseImage_ = image;
    displayImage_ = {};
    translationStatus_.clear();
    setProperty("translationPreview", false);
    rebuildTransformedImage();
    ocr_.cancel();
    ocrLayer_.clear();
    ocr_.completed = false;
    setZoom(viewport_.zoom);
    setShortcutSource(std::move(source));
    if (ocr_.engine && ocr_.selectable && !ocr_.completed) runSilentOcr();
    return true;
}

}  // namespace swooframe::ui
