#pragma once

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QWidget>

#include "swooframe/contracts/i_capture_backend.hpp"
#include "ui/overlay/magnifier_hud.hpp"
#include "ui/overlay/selection_info_bar.hpp"

namespace swooframe::ui {

class CaptureMainToolbar;
class CaptureSession;
class CaptureShortcutTips;

class OverlayScreenWidget final : public QWidget {
    Q_OBJECT

public:
    OverlayScreenWidget(CaptureSession* session, const contracts::ScreenFrame& frame);

    void updateFrame(const contracts::ScreenFrame& frame);
    [[nodiscard]] CaptureSession* session() const noexcept { return session_; }
    [[nodiscard]] const contracts::ScreenFrame& screenFrame() const noexcept { return frame_; }
    [[nodiscard]] const contracts::DisplayGeometry& displayGeometry() const noexcept { return frame_.display; }

    [[nodiscard]] MagnifierHud* magnifierHud() const noexcept { return magnifier_; }
    [[nodiscard]] InformationOptionsPanel* infoOptionsPanel() const noexcept { return infoOptions_; }
    [[nodiscard]] CaptureMainToolbar* toolbar() const noexcept { return toolbar_; }
    [[nodiscard]] QRectF currentInfoPillRect() const;
    [[nodiscard]] QRectF currentMagnifierRect() const noexcept { return magnifierRect_; }

    [[nodiscard]] bool shouldShowMagnifier() const;
    [[nodiscard]] bool isCursorOverOverlayUi(const QPointF& localPoint) const;
    void syncToolbarPlacement();
    void syncMagnifierPlacement();
    void syncShortcutTipsPlacement();
    void ensureMagnifierHighestZOrder();
    void updateInfoOptionsHover(const QPointF& localPoint);
    void registerOverlayHudChild(QWidget* childHud);

    void paintMagnifierSceneLayers(QPainter& painter) const;
    [[nodiscard]] contracts::PixelPoint mapEventToPhysical(const QPointF& localPos) const noexcept;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool focusNextPrevChild(bool) override { return false; }
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;

private:
    void repaintAnnotationBackdrop(QPainter& painter, const contracts::PixelRect& selection,
                                   const QPainterPath& polygon, bool dimOutside) const;
    void rebuildFramePixmaps();
    [[nodiscard]] QColor selectionBorderColor() const;
    void placeInfoOptionsPanel();
    void refreshSurfaceCursor(contracts::PixelPoint physicalPoint, const QPointF& localPos);

    CaptureSession* session_ = nullptr;
    contracts::ScreenFrame frame_;
    QImage backdropImage_;
    QPixmap brightPixmap_;
    QPixmap dimmedPixmap_;
    qreal crossDpr_ = 1.0;

    QFont infoFont_;
    QFontMetricsF infoMetrics_;
    QRectF infoPillRect_;
    QRectF magnifierRect_;

    InformationOptionsPanel* infoOptions_ = nullptr;
    CaptureMainToolbar* toolbar_ = nullptr;
    MagnifierHud* magnifier_ = nullptr;
    CaptureShortcutTips* shortcutTips_ = nullptr;
};

}  // namespace swooframe::ui
