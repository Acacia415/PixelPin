#include "ui/overlay/overlay_screen_widget.hpp"

#include <algorithm>
#include <cmath>

#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_frame_painter.hpp"
#include "ui/overlay/selection_rect_controller.hpp"

namespace pixelpin::ui {

OverlayScreenWidget::OverlayScreenWidget(CaptureSession* session, const contracts::ScreenFrame& frame)
    : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool),
      session_(session),
      frame_(frame),
      infoFont_(labelFont(10.0)),
      infoMetrics_(infoFont_) {
    setObjectName(QStringLiteral("overlayScreenWidget"));
    setWindowTitle(QStringLiteral("PixelPin 截图 · %1").arg(QString::fromStdString(frame_.display.name)));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);

    crossDpr_ = std::max(1.0, frame_.display.dpr);
    setCursor(buildCaptureCrossCursor(crossDpr_));

    const auto& log = frame_.display.logical.isValid() ? frame_.display.logical : frame_.display.physical;
    setGeometry(log.x, log.y, std::max(1, log.width), std::max(1, log.height));
    rebuildFramePixmaps();

    infoOptions_ = new InformationOptionsPanel(session_->measurementOptions(), this);
    connect(infoOptions_, &InformationOptionsPanel::optionsChanged, session_, &CaptureSession::setMeasurementOptions);
    connect(infoOptions_, &InformationOptionsPanel::cancelCaptureRequested, session_, &CaptureSession::cancel);

    magnifier_ = new MagnifierHud(this);
    ensureMagnifierHighestZOrder();
}

void OverlayScreenWidget::updateFrame(const contracts::ScreenFrame& frame) {
    frame_ = frame;
    rebuildFramePixmaps();
    magnifier_->update();
    update();
}

void OverlayScreenWidget::rebuildFramePixmaps() {
    if (frame_.image.empty()) {
        brightPixmap_ = QPixmap(std::max(1, width()), std::max(1, height()));
        brightPixmap_.fill(Qt::black);
        dimmedPixmap_ = brightPixmap_;
        return;
    }
    const QImage view(
        frame_.image.data(), frame_.image.width(), frame_.image.height(),
        frame_.image.stride(), QImage::Format_RGBA8888);
    brightPixmap_ = QPixmap::fromImage(view.copy());
    if (session_ && session_->showCaptureMask()) {
        QImage dimmed = view.copy();
        QPainter dimPainter(&dimmed);
        QColor maskColor(QString::fromStdString(session_->settings().capture_mask_color));
        if (!maskColor.isValid()) maskColor = QColor(0, 0, 0, 120);
        dimPainter.fillRect(dimmed.rect(), maskColor);
        dimPainter.end();
        dimmedPixmap_ = QPixmap::fromImage(dimmed);
    } else {
        dimmedPixmap_ = brightPixmap_;
    }
}

QColor OverlayScreenWidget::selectionBorderColor() const {
    if (!session_) return QColor(QLatin1StringView(kSelectionBlueHex));
    if (session_->settings().capture_border_color_mode != "auto") {
        QColor custom(QString::fromStdString(session_->settings().capture_border_color));
        if (custom.isValid()) return custom;
    }
    return QColor(QLatin1StringView(kSelectionBlueHex));
}

QRectF OverlayScreenWidget::currentInfoPillRect() const {
    if (!session_ || !session_->settings().capture_show_info) return {};
    const auto sel = session_->displayInformationSelection();
    if (!sel.has_value() || session_->informationOwner(*sel) != this) return {};
    const QString text = session_->informationText(*sel);
    return computeSelectionInfoPillGeometry(*sel, frame_.display, size(), text, infoMetrics_);
}

bool OverlayScreenWidget::isCursorOverOverlayUi(const QPointF& localPoint) const {
    if (infoOptions_ && infoOptions_->isVisible() && QRectF(infoOptions_->geometry()).contains(localPoint)) {
        return true;
    }
    if (session_ && session_->selection().has_value() && !session_->isDragging()
        && currentInfoPillRect().contains(localPoint)) {
        return true;
    }
    return false;
}

bool OverlayScreenWidget::shouldShowMagnifier() const {
    if (!session_ || !session_->isActive() || session_->isModalOpen()) return false;
    const auto& cfg = session_->settings();
    const bool enabled = session_->showAuxiliary()
        ? ((cfg.capture_auxiliary_lines & 8) != 0)
        : cfg.capture_show_magnifier;
    if (!enabled || !frame_.display.physical.contains(session_->cursorPosition())) return false;
    const auto local = frame_.display.physicalToLocal(session_->cursorPosition());
    return !isCursorOverOverlayUi(QPointF(local.x, local.y));
}

void OverlayScreenWidget::syncMagnifierPlacement() {
    if (!shouldShowMagnifier()) {
        magnifierRect_ = QRectF();
        if (magnifier_->isVisible()) magnifier_->hide();
        return;
    }
    const auto coord = session_->magnifierCoordinates();
    const QSize panelSize = magnifierPanelDimensions(coord.relativeAvailable, session_->magnifierOptions());
    const auto local = frame_.display.physicalToLocal(session_->cursorPosition());
    const QPoint pos = computeMagnifierLocalPosition(QPointF(local.x, local.y), panelSize, size());
    magnifierRect_ = QRectF(pos, panelSize);
    const QRect target(pos, panelSize);
    if (magnifier_->geometry() != target) {
        magnifier_->setGeometry(target);
    }
    if (!magnifier_->isVisible()) {
        magnifier_->show();
    }
    ensureMagnifierHighestZOrder();
    magnifier_->update();
}

void OverlayScreenWidget::ensureMagnifierHighestZOrder() {
    if (magnifier_) {
        magnifier_->raise();
    }
}

void OverlayScreenWidget::registerOverlayHudChild(QWidget* childHud) {
    if (childHud && childHud->parentWidget() != this) {
        childHud->setParent(this);
    }
    ensureMagnifierHighestZOrder();
}

void OverlayScreenWidget::placeInfoOptionsPanel() {
    if (!session_ || !session_->selection().has_value()) {
        infoOptions_->hide();
        return;
    }
    const QRectF anchor = currentInfoPillRect();
    if (anchor.isEmpty()) {
        infoOptions_->hide();
        return;
    }
    infoOptions_->adjustSize();
    const int x = std::clamp(static_cast<int>(std::lround(anchor.left())), 0, std::max(0, width() - infoOptions_->width()));
    int y = static_cast<int>(std::lround(anchor.top())) - infoOptions_->height() - 4;
    if (y < 0) y = static_cast<int>(std::lround(anchor.bottom())) + 4;
    y = std::clamp(y, 0, std::max(0, height() - infoOptions_->height()));
    infoOptions_->move(x, y);
    infoOptions_->raise();
    ensureMagnifierHighestZOrder();
}

void OverlayScreenWidget::updateInfoOptionsHover(const QPointF& localPoint) {
    const bool wasVisible = infoOptions_->isVisible();
    if (!session_ || !session_->isActive() || !session_->selection().has_value()
        || session_->isDragging() || session_->isModalOpen()) {
        infoOptions_->hide();
        if (wasVisible) {
            syncMagnifierPlacement();
            update();
        }
        return;
    }
    const QRectF anchor = currentInfoPillRect();
    const bool keepOpen = infoOptions_->isVisible() && anchor.united(QRectF(infoOptions_->geometry())).contains(localPoint);
    if (!anchor.isEmpty() && (anchor.contains(localPoint) || keepOpen)) {
        placeInfoOptionsPanel();
        infoOptions_->show();
        ensureMagnifierHighestZOrder();
    } else {
        infoOptions_->hide();
    }
    syncMagnifierPlacement();
    if (infoOptions_->isVisible() != wasVisible) update();
}

void OverlayScreenWidget::paintMagnifierSceneLayers(QPainter& painter) const {
    if (!session_) return;
    const auto sel = session_->displaySelection();
    if (!sel.has_value()) return;
    const int flags = session_->magnifierOptions().content;
    const bool drawOutline = (flags & MagnifierContent::SelectionBorder) != 0;
    const int anchorMode = ((flags & MagnifierContent::SelectionHandles) && session_->selection().has_value())
        ? session_->settings().capture_anchor_display : 0;
    paintSelectionFrame(
        painter, QRectF(sel->x, sel->y, sel->width, sel->height),
        session_->settings().capture_border_width, crossDpr_, anchorMode,
        selectionBorderColor(), session_->selection().has_value(), drawOutline);
}

void OverlayScreenWidget::paintEvent(QPaintEvent* event) {
    QPainter painter(this);
    const QRectF targetRect(rect());
    const QRectF sourceRect(dimmedPixmap_.rect());
    painter.save();
    painter.setClipRect(QRectF(event->rect()));
    painter.drawPixmap(targetRect, dimmedPixmap_, sourceRect);
    painter.restore();

    if (!session_) return;
    const auto dispSel = session_->displaySelection();
    const qreal scaleX = static_cast<qreal>(std::max(1, width())) / std::max(1, frame_.display.physical.width);
    const qreal scaleY = static_cast<qreal>(std::max(1, height())) / std::max(1, frame_.display.physical.height);

    if (dispSel.has_value()) {
        const auto localR = frame_.display.localRect(*dispSel);
        painter.save();
        painter.setClipRect(QRectF(localR.x, localR.y, localR.width, localR.height));
        painter.drawPixmap(targetRect, brightPixmap_, QRectF(brightPixmap_.rect()));
        painter.restore();

        if (session_->showAuxiliary()) {
            painter.save();
            painter.scale(scaleX, scaleY);
            painter.translate(-frame_.display.physical.x, -frame_.display.physical.y);
            paintCaptureAuxiliaryGuides(
                painter, session_->virtualBounds(), session_->cursorPosition(), dispSel,
                session_->settings().capture_auxiliary_lines, session_->settings().capture_border_width,
                selectionBorderColor());
            painter.restore();
        }

        painter.save();
        painter.scale(scaleX, scaleY);
        painter.translate(-frame_.display.physical.x, -frame_.display.physical.y);
        paintSelectionFrame(
            painter, QRectF(dispSel->x, dispSel->y, dispSel->width, dispSel->height),
            session_->settings().capture_border_width, crossDpr_,
            session_->settings().capture_anchor_display, selectionBorderColor(),
            session_->selection().has_value() && !session_->isDragging());
        painter.restore();

        infoPillRect_ = currentInfoPillRect();
        if (!infoPillRect_.isEmpty()) {
            if (const auto infoSel = session_->displayInformationSelection(); infoSel.has_value()) {
                paintSelectionInfoPill(painter, infoPillRect_, session_->informationText(*infoSel), infoFont_);
            }
        }
    } else {
        infoPillRect_ = QRectF();
        if (session_->showAuxiliary()) {
            painter.save();
            painter.scale(scaleX, scaleY);
            painter.translate(-frame_.display.physical.x, -frame_.display.physical.y);
            paintCaptureAuxiliaryGuides(
                painter, session_->virtualBounds(), session_->cursorPosition(), std::nullopt,
                session_->settings().capture_auxiliary_lines, session_->settings().capture_border_width,
                selectionBorderColor());
            painter.restore();
        }
    }
}

contracts::PixelPoint OverlayScreenWidget::mapEventToPhysical(const QPointF& localPos) const noexcept {
    if (!frame_.display.physical.isValid() || !frame_.display.logical.isValid()) {
        return {static_cast<int32_t>(std::lround(localPos.x())), static_cast<int32_t>(std::lround(localPos.y()))};
    }
    return frame_.display.localToPhysical({localPos.x(), localPos.y()});
}

void OverlayScreenWidget::refreshSurfaceCursor(contracts::PixelPoint physicalPoint, const QPointF& localPos) {
    if (!session_) return;
    if (session_->selection().has_value() && !session_->isDragging() && currentInfoPillRect().contains(localPos)) {
        setCursor(Qt::PointingHandCursor);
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
    if (!session_ || session_->isModalOpen()) return;
    const QPointF localPos = event->position();
    const contracts::PixelPoint pt = mapEventToPhysical(localPos);
    session_->syncKeyboardModifiers(event->modifiers());
    if (event->button() == Qt::LeftButton) {
        if (session_->selection().has_value() && !session_->isDragging() && currentInfoPillRect().contains(localPos)) {
            session_->openCoordinateEditor(this);
            event->accept();
            return;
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
    if (!session_ || session_->isModalOpen()) return;
    if (event->button() == Qt::LeftButton && !currentInfoPillRect().contains(event->position())) {
        session_->triggerConfiguredClickAction(mapEventToPhysical(event->position()), session_->settings().capture_double_action);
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
    session_->moveCursor(pt);
    updateInfoOptionsHover(localPos);
    refreshSurfaceCursor(pt, localPos);
    event->accept();
}

void OverlayScreenWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (!session_) return;
    if (event->button() == Qt::LeftButton && session_->isDragging()) {
        session_->syncKeyboardModifiers(event->modifiers());
        session_->endDrag(mapEventToPhysical(event->position()));
        refreshSurfaceCursor(mapEventToPhysical(event->position()), event->position());
        event->accept();
    }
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
