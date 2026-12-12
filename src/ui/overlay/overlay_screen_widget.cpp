#include "ui/overlay/overlay_screen_widget.hpp"

#include <algorithm>
#include <cmath>

#include <QPaintEvent>
#include <QPainter>
#include <QPlainTextEdit>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/capture_shortcut_tips.hpp"
#include "ui/overlay/overlay_frame_painter.hpp"
#include "ui/overlay/selection_rect_controller.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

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

    const auto& cfg = session_->settings();
    toolbar_ = new CaptureMainToolbar(this, cfg.toolbar_icon_size);
    toolbar_->setGlassEffect(QString::fromStdString(cfg.glass_effect));
    toolbar_->setVisibleToolSlots(QString::fromStdString(cfg.mark_toolbar_buttons));
    toolbar_->setFunctionButtonsConfig(QString::fromStdString(cfg.capture_function_buttons), cfg.capture_display_secondary_buttons);
    toolbar_->setBackdropImage(backdropImage_);
    toolbar_->hide();

    connect(toolbar_, &CaptureMainToolbar::actionRequested, this, [this](const QString& act) {
        if (session_) session_->dispatchToolbarAction(act, this);
    });
    connect(toolbar_, &CaptureMainToolbar::customizeRequested, this, [this](const QString& focused) {
        if (session_) session_->openToolbarCustomizer(this, focused);
    });
    connect(toolbar_, &CaptureMainToolbar::toolSelected, this, [this](const QString& slot) {
        if (session_) session_->canvasBridge().setActiveToolSlot(slot);
    });
    connect(toolbar_, &CaptureMainToolbar::styleChanged, this, [this](const ToolbarUiStyle& style) {
        if (session_) session_->canvasBridge().setUiStyle(style);
    });
    connect(toolbar_, &CaptureMainToolbar::undoRequested, this, [this]() {
        if (session_) session_->canvasBridge().undo();
    });
    connect(toolbar_, &CaptureMainToolbar::clearAnnotationsRequested, this, [this]() {
        if (session_) session_->canvasBridge().clearAll();
    });
    connect(toolbar_->gripWidget(), &ToolbarGripWidget::positionRequested, this, [this](const QPoint& pos) {
        if (session_) session_->setManualToolbarPosition(this, pos);
    });
    connect(toolbar_->gripWidget(), &ToolbarGripWidget::automaticPositionRequested, this, [this]() {
        if (session_) session_->resetToolbarPosition();
    });

    shortcutTips_ = new CaptureShortcutTips(this);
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
        backdropImage_ = brightPixmap_.toImage();
        if (toolbar_) toolbar_->setBackdropImage(backdropImage_);
        return;
    }
    const QImage view(
        frame_.image.data(), frame_.image.width(), frame_.image.height(),
        frame_.image.stride(), QImage::Format_RGBA8888);
    const QImage rawCopy = view.copy();
    brightPixmap_ = QPixmap::fromImage(rawCopy);
    backdropImage_ = (rawCopy.size() == size()) ? rawCopy : rawCopy.scaled(size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (toolbar_) toolbar_->setBackdropImage(backdropImage_);

    if (session_ && session_->showCaptureMask()) {
        QImage dimmed = rawCopy;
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
    if (!session_) return QColor{QLatin1StringView(kSelectionBlueHex)};
    if (session_->settings().capture_border_color_mode != "auto") {
        QColor custom(QString::fromStdString(session_->settings().capture_border_color));
        if (custom.isValid()) return custom;
    }
    return QColor{QLatin1StringView(kSelectionBlueHex)};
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
    if (toolbar_ && toolbar_->isVisible() && toolbar_->containsLocalPoint(localPoint - QPointF(toolbar_->pos()))) {
        return true;
    }
    if (session_) {
        if (auto* ed = session_->canvasBridge().inlineTextEditor();
            ed && ed->parentWidget() == this && ed->isVisible() && QRectF(ed->geometry()).contains(localPoint)) {
            return true;
        }
    }
    if (session_ && session_->qrLayer().hitAt(*this, localPoint)) return true;
    if (session_ && session_->selection().has_value() && !session_->isDragging()
        && currentInfoPillRect().contains(localPoint)) {
        return true;
    }
    return false;
}

void OverlayScreenWidget::syncToolbarPlacement() {
    if (!toolbar_) return;
    const bool showTb = session_ && session_->isActive() && !session_->toolbarHidden() && session_->selection().has_value()
        && !session_->isDragging() && !session_->canvasBridge().isAnnotationDragging()
        && session_->toolbarOwner(*session_->selection()) == this;
    if (!showTb) {
        if (toolbar_->isVisible()) toolbar_->hide();
        return;
    }
    toolbar_->syncQrCodeState(session_->qrLayer().buttonVisible(*session_), session_->qrLayer().enabled());
    toolbar_->adjustSize();
    QPoint targetPos;
    if (const auto manualPos = session_->manualToolbarPosition(this); manualPos.has_value()) {
        targetPos = *manualPos;
    } else {
        const auto localSel = frame_.display.localRect(*session_->selection());
        const contracts::PixelRect primary{
            static_cast<int32_t>(std::lround(localSel.x)),
            static_cast<int32_t>(std::lround(localSel.y)),
            std::max<int32_t>(1, static_cast<int32_t>(std::lround(localSel.width))),
            std::max<int32_t>(1, static_cast<int32_t>(std::lround(localSel.height)))};
        std::optional<contracts::PixelRect> secondary;
        const QRectF infoR = currentInfoPillRect();
        if (!infoR.isEmpty()) {
            secondary = contracts::PixelRect{
                static_cast<int32_t>(std::lround(infoR.left())),
                static_cast<int32_t>(std::lround(infoR.top())),
                static_cast<int32_t>(std::lround(infoR.width())),
                static_cast<int32_t>(std::lround(infoR.height()))};
        }
        targetPos = computeFloatingToolbarPosition(
            primary, toolbar_->size(), contracts::PixelRect{0, 0, width(), height()}, secondary, 8);
    }
    if (toolbar_->pos() != targetPos) toolbar_->move(targetPos);
    if (!toolbar_->isVisible()) toolbar_->show();
    toolbar_->raise();
    ensureMagnifierHighestZOrder();
    toolbar_->update();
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
    syncShortcutTipsPlacement();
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
    if (magnifier_->geometry() != target) magnifier_->setGeometry(target);
    if (!magnifier_->isVisible()) magnifier_->show();
    ensureMagnifierHighestZOrder();
    magnifier_->update();
}

void OverlayScreenWidget::ensureMagnifierHighestZOrder() {
    if (magnifier_) magnifier_->raise();
}

void OverlayScreenWidget::registerOverlayHudChild(QWidget* childHud) {
    if (childHud && childHud->parentWidget() != this) childHud->setParent(this);
    ensureMagnifierHighestZOrder();
}

void OverlayScreenWidget::placeInfoOptionsPanel() {
    if (!session_ || !session_->selection().has_value()) { infoOptions_->hide(); return; }
    const QRectF anchor = currentInfoPillRect();
    if (anchor.isEmpty()) { infoOptions_->hide(); return; }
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
        || session_->isDragging() || session_->canvasBridge().isAnnotationDragging() || session_->isModalOpen()) {
        infoOptions_->hide();
        if (wasVisible) { syncMagnifierPlacement(); update(); }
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
    const auto polygon = session_->polygonPath();
    if (session_->selection() && (flags & (MagnifierContent::Annotations | MagnifierContent::AnnotationGuides))) {
        painter.save();
        if (session_->settings().mark_limit_to_selection && !polygon.isEmpty())
            painter.setClipPath(polygon, Qt::IntersectClip);
        if (flags & MagnifierContent::Annotations) {
            session_->translateLayer().paintInPlaceBlocks(painter, *sel);
            const auto bounds = session_->settings().mark_limit_to_selection ? *sel : session_->virtualBounds();
            session_->canvasBridge().paintAnnotations(painter, *sel, session_->cleanSelectionImage(), bounds,
                [&](QPainter& backdrop) { repaintAnnotationBackdrop(backdrop, *sel, polygon, false); });
        }
        if (flags & MagnifierContent::AnnotationGuides) session_->canvasBridge().paintAnnotationGuides(painter, *sel, frame_.display.dpr);
        painter.restore();
    }
    const bool drawOutline = (flags & MagnifierContent::SelectionBorder) != 0;
    if (!polygon.isEmpty()) {
        if (drawOutline) {
            painter.save();
            painter.setPen(QPen(selectionBorderColor(), session_->settings().capture_border_width));
            painter.drawPath(polygon);
            painter.restore();
        }
        return;
    }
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
    painter.save();
    painter.setClipRect(QRectF(event->rect()));
    painter.drawPixmap(targetRect, dimmedPixmap_, QRectF(dimmedPixmap_.rect()));
    painter.restore();

    if (!session_) return;
    const auto dispSel = session_->displaySelection();
    const qreal scaleX = static_cast<qreal>(std::max(1, width())) / std::max(1, frame_.display.physical.width);
    const qreal scaleY = static_cast<qreal>(std::max(1, height())) / std::max(1, frame_.display.physical.height);

    const auto polygon = session_->polygonPath();
    if (dispSel.has_value()) {
        const auto localR = frame_.display.localRect(*dispSel);
        painter.save();
        if (polygon.isEmpty()) painter.setClipRect(QRectF(localR.x, localR.y, localR.width, localR.height));
        else painter.setClipPath(QTransform::fromScale(scaleX, scaleY).map(
            polygon.translated(-frame_.display.physical.x, -frame_.display.physical.y)));
        painter.drawPixmap(targetRect, brightPixmap_, QRectF(brightPixmap_.rect()));
        painter.scale(scaleX, scaleY);
        painter.translate(-frame_.display.physical.x, -frame_.display.physical.y);
        session_->translateLayer().paintInPlaceBlocks(painter, *dispSel);
        if (!session_->settings().mark_limit_to_selection) {
            painter.restore();
            painter.save();
            painter.setClipRect(QRectF(event->rect()));
            painter.scale(scaleX, scaleY);
            painter.translate(-frame_.display.physical.x, -frame_.display.physical.y);
        }
        const auto bounds = session_->settings().mark_limit_to_selection ? *dispSel : session_->virtualBounds();
        session_->canvasBridge().paintAnnotations(painter, *dispSel, session_->cleanSelectionImage(), bounds,
            [&](QPainter& backdrop) { repaintAnnotationBackdrop(backdrop, *dispSel, polygon, true); });
        session_->canvasBridge().paintAnnotationGuides(painter, *dispSel, frame_.display.dpr);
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
        if (!polygon.isEmpty()) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(selectionBorderColor(), session_->settings().capture_border_width));
            painter.drawPath(polygon);
        } else paintSelectionFrame(
            painter, QRectF(dispSel->x, dispSel->y, dispSel->width, dispSel->height),
            session_->settings().capture_border_width, crossDpr_,
            session_->settings().capture_anchor_display, selectionBorderColor(),
            session_->selection().has_value() && !session_->isDragging());
        painter.restore();

        session_->qrLayer().paint(painter, *this);
        infoPillRect_ = currentInfoPillRect();
        if (!infoPillRect_.isEmpty()) {
            if (const auto infoSel = session_->displayInformationSelection(); infoSel.has_value()) {
                paintSelectionInfoPill(painter, infoPillRect_, session_->informationText(*infoSel), infoFont_);
            }
        }
    } else {
        infoPillRect_ = QRectF();
        painter.save();
        painter.scale(scaleX, scaleY);
        painter.translate(-frame_.display.physical.x, -frame_.display.physical.y);
        session_->paintPolygonDraft(painter, selectionBorderColor());
        painter.restore();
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

}  // namespace pixelpin::ui
