#pragma once

#include <functional>

#include <QImage>
#include <QPoint>
#include <QPropertyAnimation>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include "ui/desktop/desktop_popups.hpp"

class QMimeData;

namespace swooframe::ui {

class FloatingBallWidget final : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal paintOpacity READ paintOpacity WRITE setPaintOpacity)
    Q_PROPERTY(qreal paintScale READ paintScale WRITE setPaintScale)

public:
    explicit FloatingBallWidget(QWidget* parent = nullptr, bool compactGripMode = false);
    ~FloatingBallWidget() override;

    void setGlassEffect(const QString& effect);
    void setIdleOpacityPercent(int percent);
    [[nodiscard]] qreal idleOpacity() const noexcept { return idleOpacity_; }

    [[nodiscard]] qreal paintOpacity() const noexcept { return paintOpacity_; }
    void setPaintOpacity(qreal value);

    [[nodiscard]] qreal paintScale() const noexcept { return paintScale_; }
    void setPaintScale(qreal value);

    void setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton = true);
    void setToolActive(bool active);
    void setDockAllowedCallback(std::function<bool()> callback) { dockAllowed_ = std::move(callback); }
    void setDrawerRetentionCallback(std::function<bool()> callback) { retainDrawer_ = std::move(callback); }

    [[nodiscard]] bool isCompactGrip() const noexcept { return compact_; }
    [[nodiscard]] bool isHovered() const noexcept { return hovered_; }
    [[nodiscard]] bool isDragging() const noexcept { return dragging_; }
    [[nodiscard]] bool isDocked() const noexcept { return docked_; }
    [[nodiscard]] QRectF bodyRect() const noexcept;
    [[nodiscard]] QRect closeRect() const;
    [[nodiscard]] FloatingBallDrawer* drawer() const noexcept { return drawer_; }

    void dockToWorkArea(const QRect& workArea);
    void resetDocking(bool restorePos = true);
    void expandDrawer();
    void retractDrawer();
    void scheduleDrawerCollapse();
    void cancelDrawerCollapse() { if (collapseTimer_) collapseTimer_->stop(); }

    [[nodiscard]] static QStringList extractSupportedImageFiles(const QMimeData* mimeData);

signals:
    void ballClicked();
    void actionRequested(const QString& key);
    void moreRequested(const QPoint& anchorGlobalPos);
    void positionChanged(const QPoint& newPos);
    void dragStarted();
    void contextMenuRequested(const QPoint& globalPos);
    void closeRequested(const QPoint& globalPos);
    void idleTimeoutTriggered();
    void filesDroppedForPin(const QStringList& filePaths);
    void imageDroppedForPin(const QImage& image);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void updateEdgeMask();
    void collapseDrawerIfIdle();
    void animateTo(QPropertyAnimation* anim, qreal target);
    QRect currentWorkArea() const;

    bool compact_ = false;
    QString effect_ = QStringLiteral("liquid");
    qreal idleOpacity_ = 0.60;
    qreal paintOpacity_ = 0.60;
    qreal paintScale_ = 1.0;

    bool hovered_ = false;
    bool dragging_ = false;
    bool toolActive_ = false;
    bool pressClose_ = false;
    bool closeHot_ = false;
    bool docked_ = false;
    bool hasPress_ = false;

    QPoint pressGlobal_;
    QPoint windowStart_;
    QRect dockArea_;
    QPoint restorePos_;
    std::function<bool()> dockAllowed_;
    std::function<bool()> retainDrawer_;

    QPropertyAnimation* posAnim_ = nullptr;
    QPropertyAnimation* opacityAnim_ = nullptr;
    QPropertyAnimation* scaleAnim_ = nullptr;
    QTimer* idleTimer_ = nullptr;
    QTimer* collapseTimer_ = nullptr;
    FloatingBallDrawer* drawer_ = nullptr;
};

}  // namespace swooframe::ui
