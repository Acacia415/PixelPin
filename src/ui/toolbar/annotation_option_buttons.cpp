#include "ui/toolbar/annotation_subbar.hpp"

#include <algorithm>
#include <cmath>

#include <QComboBox>
#include <QFontMetrics>
#include <QPainter>
#include <QPen>
#include <QSlider>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/toolbar_fluent_style.hpp"

namespace swooframe::ui {

SubPillButton::SubPillButton(const QString& label, QWidget* parent, bool checkablePill)
    : QAbstractButton(parent), label_(label), checkablePill_(checkablePill) {
    setText(label_);
    setAccessibleName(label_);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::ArrowCursor);
    setIconScale(1.0);
}

void SubPillButton::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (sizedOnce_ && std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    sizedOnce_ = true;
    const QFont baseFont = labelFont(std::max(8.0, std::round(9.0 * scale_)));
    setFont(baseFont);
    QFont selectedFont = baseFont;
    selectedFont.setWeight(QFont::DemiBold);
    const int textW = std::max(QFontMetrics(baseFont).horizontalAdvance(label_),
                               QFontMetrics(selectedFont).horizontalAdvance(label_));
    const int w = std::max(static_cast<int>(std::lround(38.0 * scale_)),
                           textW + static_cast<int>(std::lround(14.0 * scale_)));
    setFixedSize(w, static_cast<int>(std::lround(24.0 * scale_)));
    update();
}

void SubPillButton::setLabel(const QString& label) {
    if (label_ == label) return;
    label_ = label;
    setText(label_);
    setAccessibleName(label_);
    sizedOnce_ = false;
    setIconScale(scale_);
}

void SubPillButton::setSelectedState(bool selected) {
    if (selected_ != selected) {
        selected_ = selected;
        update();
    }
}

void SubPillButton::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const bool active = checkablePill_ && selected_;
    const QColor fg = paintToolbarButtonState(painter, *this, active, tokens, 0.5, 6.0);
    const QColor textFg = !isEnabled() ? tokens.textDisabled : (active ? fg : tokens.textPrimary);

    QFont drawFont = font();
    if (active && isEnabled()) drawFont.setWeight(QFont::DemiBold);
    painter.setFont(drawFont);
    painter.setPen(textFg);
    painter.drawText(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Qt::AlignCenter, label_);
}

SizeDotButton::SizeDotButton(int index, double dotRadius, const QString& tip, QWidget* parent)
    : QAbstractButton(parent), index_(index), dotRadius_(dotRadius) {
    setToolTip(tip);
    setAccessibleName(tip);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::ArrowCursor);
    setFixedSize(24, 24);
}

void SizeDotButton::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    const int side = static_cast<int>(std::lround(24.0 * scale_));
    setFixedSize(side, side);
    update();
}

void SizeDotButton::setSelectedState(bool selected) {
    if (selected_ != selected) { selected_ = selected; update(); }
}

void SizeDotButton::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor fg = paintToolbarButtonState(painter, *this, selected_, tokens, 1.0, 6.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fg);
    const qreal r = dotRadius_ * scale_;
    painter.drawEllipse(QPointF(width() * 0.5, height() * 0.5), r, r);
}

ColorSwatchButton::ColorSwatchButton(const QColor& color, QWidget* parent)
    : QAbstractButton(parent), color_(color) {
    setToolTip(QStringLiteral("颜色 %1").arg(color_.name()));
    setAccessibleName(toolTip());
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::ArrowCursor);
    setFixedSize(22, 24);
}

void ColorSwatchButton::setIconScale(double scale) {
    const double clamped = std::clamp(scale, 0.7, 1.5);
    if (std::abs(scale_ - clamped) < 1e-6) return;
    scale_ = clamped;
    setFixedSize(static_cast<int>(std::lround(22.0 * scale_)), static_cast<int>(std::lround(24.0 * scale_)));
    update();
}

void ColorSwatchButton::setSelectedState(bool selected) {
    if (selected_ != selected) { selected_ = selected; update(); }
}

void ColorSwatchButton::paintEvent(QPaintEvent* /*event*/) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c(width() * 0.5, height() * 0.5);

    if (isEnabled() && !selected_ && (underMouse() || isDown())) {
        painter.setPen(QPen(tokens.buttonHoverBorder, 1.0));
        painter.setBrush(isDown() ? tokens.buttonPressedBg : tokens.buttonHoverBg);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 6.0, 6.0);
    }

    if (selected_) {
        painter.setPen(QPen(tokens.focusRing, 1.7));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(c, 9.2 * scale_, 9.2 * scale_);
    } else if (isEnabled() && hasFocus()) {
        painter.setPen(QPen(tokens.focusRing, 1.4));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 6.0, 6.0);
    }

    const double lum = relativeLuminance(color_);
    QColor border = color_.darker(118);
    if (!tokens.dark && lum > 0.72) {
        border = QColor(115, 130, 150, 170);
    } else if (tokens.dark && lum < 0.14) {
        border = QColor(220, 234, 252, 150);
    } else if (tokens.dark && lum > 0.72) {
        border = QColor(255, 255, 255, 190);
    }
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(color_);
    painter.drawEllipse(c, 6.6 * scale_, 6.6 * scale_);
}

void AnnotationSubBar::setGlassEffect(const QString& effect) {
    const QString trimmed = effect.trimmed();
    const QString normalized = trimmed.isEmpty() ? QStringLiteral("liquid") : trimmed;
    if (effect_ == normalized) return;
    effect_ = normalized;
    themeStyleKey_.clear();
    if (hasStyledControls_ || isVisible() || !activeSlot_.isEmpty()) {
        ensureControlStyles(false);
    }
    update();
}

void AnnotationSubBar::ensureControlStyles(bool activeOnly) {
    const bool isText = activeSlot_ == QStringLiteral("text");
    const bool isMosaic = activeSlot_ == QStringLiteral("mosaic");
    const bool isSpot = activeSlot_ == QStringLiteral("spotlight");
    const bool erase = (style_.automaticMosaic ? style_.autoMosaic.kind : style_.mosaicKind)
        == contracts::AnnotationKind::SmartErase;
    const auto need = [&](QWidget* ctrl, bool activeTarget) {
        if (!ctrl) return false;
        if (activeTarget) return true;
        if (activeOnly) return false;
        return !ctrl->property("swooframeSubbarStyleKey").toString().isEmpty()
            || (isVisible() && ctrl->isVisibleTo(this));
    };

    const std::array<std::pair<QWidget*, bool>, 5> combos{{
        {comboTextFont_, isText && !style_.watermarkMode},
        {comboTextSize_, isText && !style_.watermarkMode},
        {watermarkPosition_, isText && style_.watermarkMode},
        {autoMosaicMode_, isMosaic && style_.automaticMosaic},
        {spotlightMagnification_, isSpot},
    }};
    const std::array<std::pair<QWidget*, bool>, 2> sliders{{
        {manualMosaicStrength_, isMosaic && !style_.automaticMosaic && !erase},
        {mosaicStrength_, isMosaic && style_.automaticMosaic && !erase},
    }};

    bool anyNeeded = false;
    for (const auto& [c, active] : combos) anyNeeded = anyNeeded || need(c, active);
    for (const auto& [s, active] : sliders) anyNeeded = anyNeeded || need(s, active);
    if (!anyNeeded) return;

    const auto tokens = resolveWidgetSurfaceTokens(this, std::nullopt, effect_);
    const QString key = QStringLiteral("%1|%2|%3|%4")
        .arg(tokens.dark ? 1 : 0)
        .arg(tokens.frosted ? 1 : 0)
        .arg(tokens.highContrast ? 1 : 0)
        .arg(tokens.accent.rgba(), 8, 16, QLatin1Char('0'));
    themeStyleKey_ = key;

    const auto applyGroup = [&](const auto& group, auto buildQss) {
        QString qss;
        for (const auto& [w, active] : group) {
            if (!need(w, active)) continue;
            if (w->property("swooframeSubbarStyleKey").toString() == key && !w->styleSheet().isEmpty()) continue;
            if (qss.isEmpty()) qss = buildQss(tokens);
            w->setProperty("swooframeSubbarStyleKey", key);
            hasStyledControls_ = true;
            if (w->styleSheet() != qss) w->setStyleSheet(qss);
        }
    };
    applyGroup(combos, subbarComboStylesheet);
    applyGroup(sliders, subbarSliderStylesheet);
}

void AnnotationSubBar::refreshThemeStyles() {
    ensureControlStyles(false);
    update();
}

}  // namespace swooframe::ui
