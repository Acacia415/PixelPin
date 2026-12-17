#include "ui/workflows/workflow_hud_controls.hpp"

#include <algorithm>

#include <QApplication>
#include <QDynamicPropertyChangeEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QStyleOptionComboBox>
#include <QWheelEvent>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/toolbar/toolbar_fluent_style.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace swooframe::ui {
namespace {

void initButton(QAbstractButton& button) {
    button.setFixedSize(35, 34);
    button.setAttribute(Qt::WA_Hover);
    button.setCursor(Qt::ArrowCursor);
}

void paintAction(QAbstractButton& button, const QString& glyph) {
    const auto tokens = resolveWidgetSurfaceTokens(&button);
    QPainter painter(&button);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto ink = paintToolbarButtonState(painter, button, button.isChecked(), tokens);
    const qreal scale = button.iconSize().width() / 18.0;
    painter.translate((button.width() - 18 * scale) * 0.5, (button.height() - 18 * scale) * 0.5);
    painter.scale(scale, scale);
    if (glyph == QStringLiteral("record_start")) {
        // Keep the recording indicator legible against both panel colors.
        painter.setPen(Qt::NoPen);
        painter.setBrush(!button.isEnabled() || tokens.highContrast ? ink
            : tokens.dark ? QColor(0xff, 0x78, 0x78) : tokens.dangerBg);
        painter.drawEllipse(QRectF(3, 3, 12, 12));
        return;
    }
    paintCaptureActionVectorIcon(painter, glyph, ink, true);
}

}  // namespace

WorkflowPanel::WorkflowPanel(QWidget* parent, Qt::WindowFlags type)
    : QWidget(parent, type | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_TranslucentBackground);
}

void WorkflowPanel::initializeToolbar(const contracts::SettingsData& settings) {
    setProperty("effectiveDarkMode", resolveEffectiveDarkMode(settings.theme_mode));
    setProperty("themeAccent", QColor(QString::fromStdString(settings.theme_color)));
    setProperty("glassEffect", QString::fromStdString(settings.glass_effect));
    const int span = qRound(18 * toolbarIconScale(settings.toolbar_icon_size));
    for (auto* button : findChildren<QAbstractButton*>(QString(), Qt::FindDirectChildrenOnly))
        button->setIconSize(QSize(span, span));
    refreshTheme();
    qApp->installEventFilter(this);
}

bool WorkflowPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == qApp && !themePending_ && event->type() == QEvent::DynamicPropertyChange) {
        const auto key = static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();
        if (key == "effectiveDarkMode" || key == "themeAccentColor" || key == "glassEffect") {
            // applyTheme writes these properties in sequence, including material-only changes.
            themePending_ = true;
            QMetaObject::invokeMethod(this, [this] {
                themePending_ = false;
                refreshTheme();
            }, Qt::QueuedConnection);
        }
    }
    return false;
}

void WorkflowPanel::refreshTheme() {
    if (qApp->property("effectiveDarkMode").isValid()) {
        setProperty("effectiveDarkMode", qApp->property("effectiveDarkMode"));
        setProperty("themeAccent", qApp->property("themeAccentColor"));
        setProperty("glassEffect", qApp->property("glassEffect"));
    }
    const auto t = resolveWidgetSurfaceTokens(this);
    const auto labels = QStringLiteral("QLabel { color:%1; background:transparent; padding:0 4px; }")
        .arg(colorToCssRgba(t.textPrimary));
    setStyleSheet(labels + subbarComboStylesheet(t) + QStringLiteral(
        "QLabel#longShotMismatchBanner { color:%1; background:%2; padding:4px 8px; border-radius:5px; }"
        "QProgressBar { color:%3; background:%4; border:1px solid %5; border-radius:5px; text-align:center; }"
        "QProgressBar::chunk { background:%6; border-radius:4px; }")
        .arg(colorToCssRgba(t.dangerFg), colorToCssRgba(t.dangerBg),
             colorToCssRgba(t.textPrimary), colorToCssRgba(t.controlBottom),
             colorToCssRgba(t.controlBorder), colorToCssRgba(t.selectedBg)));
    for (auto* panel : findChildren<WorkflowPanel*>(QString(), Qt::FindDirectChildrenOnly)) {
        panel->setProperty("glassEffect", property("glassEffect"));
        panel->setStyleSheet(labels + subbarSliderStylesheet(t));
        if (panel->isVisible()) panel->refreshBackdrop();
    }
    if (isVisible()) refreshBackdrop();
}

void WorkflowPanel::refreshBackdrop() {
    applyNativeBackdrop(this, property("glassEffect").toString(), resolveWidgetSurfaceTokens(this).dark);
    update();
}

void WorkflowPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refreshBackdrop();
}

void WorkflowPanel::paintEvent(QPaintEvent*) {
    const auto t = resolveWidgetSurfaceTokens(this);
    QPainter painter(this);
    paintGlassSurface(painter, QRectF(rect()), GlassSurfaceRole::OverlayPanel,
                      property("glassEffect").toString(), 9, t.dark, t.accent);
}

HudCombo::HudCombo(QWidget* parent) : QComboBox(parent) {
    // Let the list use the toolbar stylesheet for selected rows as well as normal rows.
    setItemDelegate(new QStyledItemDelegate(this));
}

QSize HudCombo::sizeHint() const {
    QStyleOptionComboBox option;
    initStyleOption(&option);
    option.rect = QRect(QPoint(), QComboBox::sizeHint());
    const auto field = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, this);
    int textWidth = 0;
    for (int i = 0; i < count(); ++i)
        textWidth = std::max(textWidth, fontMetrics().horizontalAdvance(itemText(i)));
    return {option.rect.width() - field.width() + textWidth + 4, std::max(28, fontMetrics().height() + 6)};
}

void HudCombo::wheelEvent(QWheelEvent* event) { event->ignore(); }

HudButton::HudButton(const QString& glyph, const QString& label, QWidget* parent) : QPushButton(parent) {
    initButton(*this);
    setAction(glyph, label);
}

void HudButton::setAction(const QString& glyph, const QString& label) {
    glyph_ = glyph;
    setToolTip(label);
    setAccessibleName(label);
    update();
}

void HudButton::paintEvent(QPaintEvent*) { paintAction(*this, glyph_); }

HudOptionsButton::HudOptionsButton(QWidget* parent) : QToolButton(parent) {
    initButton(*this);
    setToolTip(QStringLiteral("录制选项"));
    setAccessibleName(toolTip());
    setPopupMode(QToolButton::InstantPopup);
}

void HudOptionsButton::paintEvent(QPaintEvent*) { paintAction(*this, QStringLiteral("more")); }

}  // namespace swooframe::ui
