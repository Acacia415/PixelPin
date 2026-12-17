#include "ui/toolbar/toolbar_item_widgets.hpp"

#include <algorithm>
#include <cmath>

#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/toolbar_fluent_style.hpp"

namespace swooframe::ui {

ToolbarDividerWidget::ToolbarDividerWidget(QWidget* parent, int baseHeight) : QWidget(parent), baseHeight_(baseHeight) {
    setFixedSize(9, baseHeight_);
    setFocusPolicy(Qt::NoFocus);
}

void ToolbarDividerWidget::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    setFixedSize(std::max(5, static_cast<int>(std::lround(9.0 * scale_))), static_cast<int>(std::lround(baseHeight_ * scale_)));
    update();
}

void ToolbarDividerWidget::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QPainter p(this);
    p.setPen(QPen(tokens.toolbarSeparator, 1.0));
    const int x = width() / 2;
    const int pad = static_cast<int>(std::lround((baseHeight_ >= 30 ? 8.0 : 5.0) * scale_));
    p.drawLine(x, pad, x, std::max(pad, height() - pad));
}

ToolbarGripWidget::ToolbarGripWidget(QWidget* toolbarOwner) : QWidget(toolbarOwner) {
    setFixedWidth(20);
    setMinimumHeight(28);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::SizeAllCursor);
    setAccessibleName(QStringLiteral("移动截图工具栏"));
    setToolTip(QStringLiteral("拖动移动工具栏；双击恢复自动位置"));
}

void ToolbarGripWidget::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    setFixedWidth(static_cast<int>(std::lround(20.0 * scale_)));
    setMinimumHeight(static_cast<int>(std::lround(28.0 * scale_)));
    update();
}

void ToolbarGripWidget::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QColor dot = tokens.iconMuted;
    dot.setAlpha(tokens.highContrast ? 255 : 165);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(dot);
    const qreal cx = width() * 0.5, cy = height() * 0.5;
    for (qreal dx : {-3.0 * scale_, 3.0 * scale_}) {
        for (qreal dy : {-6.0 * scale_, 0.0, 6.0 * scale_}) {
            p.drawEllipse(QPointF(cx + dx, cy + dy), 1.5 * scale_, 1.5 * scale_);
        }
    }
}

void ToolbarGripWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !parentWidget()) { event->ignore(); return; }
    dragging_ = true;
    pointerStart_ = event->globalPosition();
    toolbarStart_ = QPointF(parentWidget()->pos());
    event->accept();
}

void ToolbarGripWidget::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_ && event->buttons() == Qt::LeftButton) {
        const QPointF target = toolbarStart_ + (event->globalPosition() - pointerStart_);
        emit positionRequested(target.toPoint());
    }
    event->accept();
}

void ToolbarGripWidget::mouseReleaseEvent(QMouseEvent* event) { dragging_ = false; event->accept(); }

void ToolbarGripWidget::hideEvent(QHideEvent* event) {
    dragging_ = false;
    QWidget::hideEvent(event);
}

void ToolbarGripWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        emit automaticPositionRequested();
        event->accept();
        return;
    }
    event->ignore();
}

CaptureActionButton::CaptureActionButton(
    const QString& action, const QString& label, const QString& hint, QWidget* parent, bool inMainBar)
    : QAbstractButton(parent), action_(action), inMainBar_(inMainBar) {
    setObjectName(QStringLiteral("capture_%1").arg(action_));
    setAccessibleName(label);
    setToolTip(hint.isEmpty() ? label : QStringLiteral("%1  %2").arg(label, hint));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::ArrowCursor);
    setFixedSize(35, 34);
}

void CaptureActionButton::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    setFixedSize(static_cast<int>(std::lround(35.0 * scale_)), static_cast<int>(std::lround(34.0 * scale_)));
    update();
}

void CaptureActionButton::setInMainBar(bool inMainBar) { if (inMainBar_ != inMainBar) { inMainBar_ = inMainBar; update(); } }
void CaptureActionButton::setActiveState(bool active) { if (active_ != active) { active_ = active; update(); } }

void CaptureActionButton::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor fg = paintToolbarButtonState(painter, *this, active_, tokens);
    const qreal span = 18.0 * scale_;
    painter.translate((width() - span) * 0.5, (height() - span) * 0.5);
    painter.scale(scale_, scale_);
    paintCaptureActionVectorIcon(painter, action_, fg, true);
}

AnnotationToolButton::AnnotationToolButton(
    const QString& slot, const QString& label, const QString& hint, bool hasCaret, QWidget* parent, bool mainBarStyle)
    : QAbstractButton(parent), slot_(slot), baseCaret_(hasCaret), hasCaret_(hasCaret), mainBarStyle_(mainBarStyle) {
    setObjectName(QStringLiteral("tool_%1").arg(slot_));
    setAccessibleName(label);
    setToolTip(QStringLiteral("%1  %2").arg(label, hint));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::ArrowCursor);
    setFixedSize(35, 34);
}

QRectF AnnotationToolButton::caretHitRect() const noexcept {
    const qreal w = std::round((mainBarStyle_ ? 12.0 : 10.0) * scale_);
    const qreal h = mainBarStyle_ ? height() : w;
    return QRectF(width() - w, height() - h, w, h);
}

void AnnotationToolButton::setGrouped(bool grouped) {
    hasCaret_ = baseCaret_ || grouped;
    update();
}

void AnnotationToolButton::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    setFixedSize(static_cast<int>(std::lround(35.0 * scale_)), static_cast<int>(std::lround(34.0 * scale_)));
    update();
}

void AnnotationToolButton::setActiveState(bool active) { if (active_ != active) { active_ = active; update(); } }
void AnnotationToolButton::setUiStyle(const ToolbarUiStyle& style) { if (style_ != style) { style_ = style; update(); } }

void AnnotationToolButton::mousePressEvent(QMouseEvent* event) {
    if (hasCaret_ && (event->button() == Qt::RightButton
                      || (event->button() == Qt::LeftButton && caretHitRect().contains(event->position())))) {
        emit submodeCycleRequested(slot_);
        event->accept();
        return;
    }
    QAbstractButton::mousePressEvent(event);
}

void AnnotationToolButton::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor fg = paintToolbarButtonState(painter, *this, active_, tokens);
    const QColor caretColor = !isEnabled() ? tokens.iconDisabled : (active_ ? tokens.selectedFg : tokens.iconMuted);

    if (hasCaret_ && mainBarStyle_) {
        const QPointF c = caretHitRect().center();
        painter.setPen(QPen(caretColor, 1.35 * scale_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        QPainterPath vPath(QPointF(c.x() - 2.7 * scale_, c.y() - 1.5 * scale_));
        vPath.lineTo(c.x(), c.y() + 1.5 * scale_);
        vPath.lineTo(c.x() + 2.7 * scale_, c.y() - 1.5 * scale_);
        painter.drawPath(vPath);
    } else if (hasCaret_) {
        const qreal x = width() - 6.0 * scale_, y = height() - 5.5 * scale_;
        painter.setPen(Qt::NoPen);
        painter.setBrush(caretColor);
        painter.drawPolygon(QPolygonF{{x - 2.4 * scale_, y - 1.5 * scale_},
                                      {x + 2.4 * scale_, y - 1.5 * scale_},
                                      {x, y + 1.8 * scale_}});
    }

    const qreal span = 18.0 * scale_;
    const qreal iconX = (width() - span) * 0.5 - (hasCaret_ && mainBarStyle_ ? 3.5 * scale_ : 0.0);
    painter.translate(iconX, (height() - span) * 0.5);
    painter.scale(scale_, scale_);
    paintAnnotationToolVectorIcon(painter, slot_, style_, fg);
}

CaptureSecondaryBar::CaptureSecondaryBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("captureSecondaryBar"));
    setFocusPolicy(Qt::NoFocus);
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(6, 3, 6, 3);
    layout_->setSpacing(0);
    layout_->setSizeConstraint(QLayout::SetFixedSize);
}

void CaptureSecondaryBar::setGlassEffect(const QString& effect) {
    const QString normalized = effect.trimmed().isEmpty() ? QStringLiteral("liquid") : effect;
    if (effect_ == normalized) return;
    effect_ = normalized;
    update();
}
void CaptureSecondaryBar::setBackdropImage(const QImage& backdrop) { backdrop_ = backdrop; update(); }

void CaptureSecondaryBar::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    layout_->setContentsMargins(static_cast<int>(std::lround(6.0 * scale_)), static_cast<int>(std::lround(3.0 * scale_)),
                                static_cast<int>(std::lround(6.0 * scale_)), static_cast<int>(std::lround(3.0 * scale_)));
    adjustSize();
    update();
}

void CaptureSecondaryBar::setButtons(const std::vector<CaptureActionButton*>& buttons) {
    while (auto* item = layout_->takeAt(0)) delete item;
    for (auto* btn : buttons) {
        btn->setParent(this);
        btn->setInMainBar(false);
        btn->show();
        layout_->addWidget(btn);
    }
    adjustSize();
    update();
}

void CaptureSecondaryBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRect srcRect = parentWidget() ? geometry().translated(parentWidget()->pos()) : rect();
    paintFrostedOverlayPanel(painter, backdrop_, srcRect, QRectF(rect()), effect_, 8.0);
}

}  // namespace swooframe::ui
