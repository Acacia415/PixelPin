#include "ui/desktop/floating_ball_widget.hpp"

#include <algorithm>
#include <array>

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEasingCurve>
#include <QFileInfo>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QRegion>
#include <QScreen>
#include <QUrl>

#include "ui/foundation/dwm_glass_helper.hpp"

namespace swooframe::ui {

namespace {
constexpr Qt::WindowFlags kBallFlags =
    Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus;
}  // namespace

FloatingBallWidget::FloatingBallWidget(QWidget* parent, bool compactGripMode)
    : QWidget(parent, parent ? Qt::Widget : kBallFlags),
      compact_(compactGripMode),
      paintOpacity_(compactGripMode ? 1.0 : 0.60) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setAcceptDrops(!compact_);
    setAccessibleName(compact_ ? QStringLiteral("桌面工具栏拖动柄") : QStringLiteral("桌面截图悬浮球"));
    setToolTip(compact_ ? QStringLiteral("拖动移动工具栏；右键设置") : QStringLiteral("截图；拖动移动；拖入图片贴图；右键设置"));
    setFixedSize(compact_ ? QSize(48, 48) : QSize(104, 104));

    dockAllowed_ = []() { return true; };
    posAnim_ = new QPropertyAnimation(this, "pos", this);
    posAnim_->setDuration(300);
    posAnim_->setEasingCurve(QEasingCurve::OutCubic);

    opacityAnim_ = new QPropertyAnimation(this, "paintOpacity", this);
    opacityAnim_->setDuration(200);
    opacityAnim_->setEasingCurve(QEasingCurve::OutCubic);

    scaleAnim_ = new QPropertyAnimation(this, "paintScale", this);
    scaleAnim_->setDuration(150);
    scaleAnim_->setEasingCurve(QEasingCurve::OutCubic);

    idleTimer_ = new QTimer(this);
    idleTimer_->setSingleShot(true);
    idleTimer_->setInterval(3000);
    connect(idleTimer_, &QTimer::timeout, this, [this]() {
        if (!compact_ && !hovered_ && !toolActive_ && !dragging_ && (!dockAllowed_ || dockAllowed_())) {
            animateTo(opacityAnim_, idleOpacity_);
            emit idleTimeoutTriggered();
        }
    });

    if (!compact_) {
        drawer_ = new FloatingBallDrawer();
        collapseTimer_ = new QTimer(this);
        collapseTimer_->setSingleShot(true);
        collapseTimer_->setInterval(50);
        connect(collapseTimer_, &QTimer::timeout, this, &FloatingBallWidget::collapseDrawerIfIdle);
        connect(drawer_, &FloatingBallDrawer::drawerEntered, this, [this]() { cancelDrawerCollapse(); setToolActive(true); });
        connect(drawer_, &FloatingBallDrawer::drawerLeft, this, &FloatingBallWidget::collapseDrawerIfIdle);
        connect(drawer_, &FloatingBallDrawer::drawerHidden, this, [this]() {
            if (isVisible()) setToolActive(false);
        });
        connect(drawer_, &FloatingBallDrawer::actionRequested, this, [this](const QString& key) { retractDrawer(); emit actionRequested(key); });
        connect(drawer_, &FloatingBallDrawer::moreHovered, this, &FloatingBallWidget::moreRequested);
        connect(drawer_, &FloatingBallDrawer::moreClicked, this, &FloatingBallWidget::retractDrawer);
        connect(drawer_, &FloatingBallDrawer::contextMenuRequested, this, &FloatingBallWidget::contextMenuRequested);
    }
}

FloatingBallWidget::~FloatingBallWidget() {
    delete drawer_;
    drawer_ = nullptr;
}

void FloatingBallWidget::setGlassEffect(const QString& effect) {
    effect_ = effect;
    if (drawer_) drawer_->setGlassEffect(effect);
    update();
}

void FloatingBallWidget::setIdleOpacityPercent(int percent) {
    idleOpacity_ = std::clamp(percent, 10, 100) / 100.0;
    if (!compact_ && !hovered_ && !toolActive_) {
        setPaintOpacity(idleOpacity_);
    }
}

void FloatingBallWidget::setPaintOpacity(qreal value) { paintOpacity_ = std::clamp(value, 0.05, 1.0); update(); }
void FloatingBallWidget::setPaintScale(qreal value) { paintScale_ = std::clamp(value, 0.5, 1.5); update(); }

void FloatingBallWidget::setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton) {
    if (drawer_) drawer_->setActionKeys(alwaysShowKeys, includeMoreButton);
}

void FloatingBallWidget::setToolActive(bool active) {
    if (compact_ || toolActive_ == active) return;
    toolActive_ = active;
    if (active) {
        idleTimer_->stop();
        animateTo(opacityAnim_, 1.0);
        if (!hovered_) animateTo(scaleAnim_, 1.1);
    } else if (!hovered_ && !dragging_) {
        animateTo(scaleAnim_, 1.0);
        idleTimer_->start();
    }
}

QRect FloatingBallWidget::currentWorkArea() const {
    if (docked_ && dockArea_.isValid()) return dockArea_;
    if (QScreen* sc = QApplication::screenAt(geometry().center())) return sc->availableGeometry();
    if (QScreen* primary = QApplication::primaryScreen()) return primary->availableGeometry();
    return QRect(0, 0, 1920, 1080);
}

QRectF FloatingBallWidget::bodyRect() const noexcept {
    const qreal side = 44.0 * paintScale_;
    return QRectF((width() - side) * 0.5, (height() - side) * 0.5, side, side);
}

QRect FloatingBallWidget::closeRect() const {
    const QRect area = currentWorkArea();
    return QRect(geometry().center().x() < area.center().x() ? 19 : 71, 19, 14, 14);
}

void FloatingBallWidget::dockToWorkArea(const QRect& workArea) {
    if (compact_ || docked_) return;
    const auto targetOpt = computeEdgeDockTarget(pos(), workArea);
    if (!targetOpt.has_value()) return;
    restorePos_ = pos();
    dockArea_ = workArea;
    docked_ = true;
    posAnim_->stop();
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        move(targetOpt->first);
        updateEdgeMask();
        return;
    }
    posAnim_->setStartValue(pos());
    posAnim_->setEndValue(targetOpt->first);
    updateEdgeMask();
    posAnim_->start();
}

void FloatingBallWidget::resetDocking(bool restorePos) {
    posAnim_->stop();
    if (docked_ && restorePos) move(restorePos_);
    docked_ = false;
    dockArea_ = QRect();
    clearMask();
}

void FloatingBallWidget::updateEdgeMask() {
    if (docked_ && dockArea_.isValid()) {
        setMask(QRegion(dockArea_.intersected(geometry()).translated(-pos())));
    }
}

void FloatingBallWidget::animateTo(QPropertyAnimation* anim, qreal target) {
    anim->stop();
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        setProperty(anim->propertyName().constData(), target);
        return;
    }
    anim->setStartValue(property(anim->propertyName().constData()));
    anim->setEndValue(target);
    anim->start();
}

void FloatingBallWidget::expandDrawer() {
    if (compact_ || !drawer_ || dragging_) return;
    if (docked_) resetDocking(true);
    const QRect anchor = bodyRect().toRect().translated(pos());
    collapseTimer_->stop();
    drawer_->adjustSize();
    drawer_->presentAt(popupDrawerPosition(anchor, drawer_->size(), currentWorkArea()));
    idleTimer_->stop();
}

void FloatingBallWidget::retractDrawer() {
    cancelDrawerCollapse();
    if (drawer_) drawer_->retract();
    setToolActive(false);
}

void FloatingBallWidget::scheduleDrawerCollapse() {
    if (collapseTimer_ && isVisible()) collapseTimer_->start();
}

void FloatingBallWidget::collapseDrawerIfIdle() {
    if (!drawer_ || !drawer_->isExpanded() || hovered_ || dragging_ || drawer_->isPointerInside()) return;
    if (retainDrawer_ && retainDrawer_()) return;
    retractDrawer();
}

QStringList FloatingBallWidget::extractSupportedImageFiles(const QMimeData* mimeData) {
    QStringList out;
    if (!mimeData || !mimeData->hasUrls()) return out;
    static const QStringList kExts{
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("bmp"), QStringLiteral("webp"), QStringLiteral("gif"),
        QStringLiteral("svg"), QStringLiteral("ico"), QStringLiteral("tif"), QStringLiteral("tiff")};
    for (const QUrl& url : mimeData->urls()) {
        if (!url.isLocalFile()) continue;
        const QFileInfo fi(url.toLocalFile());
        if (fi.isFile() && kExts.contains(fi.suffix().toLower())) {
            out.push_back(fi.absoluteFilePath());
        }
    }
    return out;
}

void FloatingBallWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (compact_) {
        painter.translate(QRectF(rect()).center());
        painter.scale(34.0 / 32.0, 34.0 / 32.0);
        drawDesktopSymbol(painter, QRectF(-16.0, -16.0, 32.0, 32.0), QStringLiteral("logo"));
        return;
    }

    painter.setOpacity(paintOpacity_);
    const QRectF body = bodyRect();
    if (hovered_ || toolActive_) {
        for (const auto& [spread, alpha] : std::array<std::pair<int, int>, 4>{{{7, 3}, {5, 5}, {3, 8}, {1, 10}}}) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, alpha));
            painter.drawRoundedRect(body.adjusted(-spread, -spread, spread, spread), 12.0 + spread, 12.0 + spread);
        }
        paintGlass(painter, body, effect_, 12.0 * paintScale_);
    }

    painter.save();
    painter.translate(QRectF(rect()).center());
    painter.scale(paintScale_, paintScale_);
    const qreal iconSide = (hovered_ || toolActive_) ? 32.0 : 38.0;
    drawDesktopSymbol(painter, QRectF(-iconSide * 0.5, -iconSide * 0.5, iconSide, iconSide), QStringLiteral("logo"));
    painter.restore();

    if (hovered_) {
        const QRect cr = closeRect().adjusted(3, 3, -3, -3);
        painter.setPen(QPen(QColor(closeHot_ ? QStringLiteral("#ee5555") : QStringLiteral("#777777")), 1.4));
        painter.drawLine(cr.topLeft(), cr.bottomRight());
        painter.drawLine(cr.topRight(), cr.bottomLeft());
    }
}

void FloatingBallWidget::enterEvent(QEnterEvent* event) {
    hovered_ = true;
    idleTimer_->stop();
    if (!compact_) {
        animateTo(opacityAnim_, 1.0);
        animateTo(scaleAnim_, 1.1);
        expandDrawer();
    }
    QWidget::enterEvent(event);
}

void FloatingBallWidget::leaveEvent(QEvent* event) {
    hovered_ = false;
    closeHot_ = false;
    if (!compact_ && !toolActive_) {
        animateTo(scaleAnim_, 1.0);
        idleTimer_->start();
    }
    if (!compact_) scheduleDrawerCollapse();
    update();
    QWidget::leaveEvent(event);
}

void FloatingBallWidget::moveEvent(QMoveEvent* event) { updateEdgeMask(); QWidget::moveEvent(event); }

void FloatingBallWidget::hideEvent(QHideEvent* event) {
    hasPress_ = dragging_ = hovered_ = toolActive_ = pressClose_ = closeHot_ = false;
    idleTimer_->stop();
    cancelDrawerCollapse();
    opacityAnim_->stop();
    scaleAnim_->stop();
    if (drawer_) drawer_->hide();
    QWidget::hideEvent(event);
}

void FloatingBallWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        emit contextMenuRequested(event->globalPosition().toPoint());
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        pressClose_ = !compact_ && hovered_ && closeRect().contains(event->position().toPoint());
        if (pressClose_) {
            event->accept();
            return;
        }
        hasPress_ = true;
        pressGlobal_ = event->globalPosition().toPoint();
        windowStart_ = window()->pos();
        dragging_ = compact_;
        if (compact_) setCursor(Qt::ClosedHandCursor);
        idleTimer_->stop();
    }
    event->accept();
}

void FloatingBallWidget::mouseMoveEvent(QMouseEvent* event) {
    if (compact_ && !hasPress_) setCursor(Qt::OpenHandCursor);
    const bool hot = !compact_ && hovered_ && closeRect().contains(event->position().toPoint());
    if (hot != closeHot_) {
        closeHot_ = hot;
        update();
    }
    if (pressClose_) {
        event->accept();
        return;
    }
    if (hasPress_ && event->buttons().testFlag(Qt::LeftButton)) {
        const QPoint delta = event->globalPosition().toPoint() - pressGlobal_;
        if (!dragging_ && delta.manhattanLength() > 5) {
            dragging_ = true;
            if (docked_) {
                resetDocking(true);
                windowStart_ = window()->pos();
            }
            if (drawer_) drawer_->hide();
            emit dragStarted();
        }
        if (dragging_) window()->move(windowStart_ + delta);
    }
    event->accept();
}

void FloatingBallWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    if (pressClose_) {
        pressClose_ = false;
        if (hovered_ && closeRect().contains(event->position().toPoint())) {
            emit closeRequested(mapToGlobal(closeRect().bottomRight()));
        }
        event->accept();
        return;
    }
    if (hasPress_) {
        if (dragging_) {
            const QRect area = currentWorkArea();
            window()->move(compact_ ? constrainToWorkArea(window()->pos(), window()->size(), area) : constrainBallToWorkArea(pos(), area));
            emit positionChanged(window()->pos());
        } else if (!compact_) {
            retractDrawer();
            emit ballClicked();
            emit actionRequested(QStringLiteral("screenshot"));
        }
    }
    hasPress_ = dragging_ = false;
    if (compact_) setCursor(Qt::ArrowCursor);
    else if (!toolActive_) idleTimer_->start();
    event->accept();
}

void FloatingBallWidget::dragEnterEvent(QDragEnterEvent* event) {
    const QMimeData* mime = event->mimeData();
    if (!extractSupportedImageFiles(mime).isEmpty() || (mime && mime->hasImage())) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void FloatingBallWidget::dropEvent(QDropEvent* event) {
    const QMimeData* mime = event->mimeData();
    if (const QStringList files = extractSupportedImageFiles(mime); !files.isEmpty()) {
        emit filesDroppedForPin(files);
        event->acceptProposedAction();
        return;
    }
    if (mime && mime->hasImage()) {
        if (const QImage img = qvariant_cast<QImage>(mime->imageData()); !img.isNull()) {
            emit imageDroppedForPin(img);
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

}  // namespace swooframe::ui
