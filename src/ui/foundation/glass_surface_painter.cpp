#include "ui/foundation/dwm_glass_helper.hpp"

#include <algorithm>

#include <QApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QRadialGradient>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

QString buildGlassStylesheet(const QColor& accentColor, std::optional<bool> dark, const QString& effect) {
    ensureFoundationIconsInitialized();
    QColor effectiveAccent = accentColor;
    if (!effectiveAccent.isValid()) {
        if (const auto* app = qobject_cast<QApplication*>(QApplication::instance())) {
            effectiveAccent = app->palette().color(QPalette::Highlight);
        }
        if (!effectiveAccent.isValid()) {
            effectiveAccent = QColor(QLatin1StringView(kDefaultThemeColorHex));
        }
    }
    const bool isDark = isEffectiveAppDark(dark);
    const bool frosted = isFrostedGlassEffect(effect);
    const UiSurfaceTokens t = deriveSurfaceTokens(effectiveAccent, isDark, frosted);
    const QString ctrlBg = frosted && !t.highContrast
        ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 %1,stop:1 %2)")
              .arg(colorToCssRgba(t.controlTop), colorToCssRgba(t.controlBottom))
        : colorToCssRgba(t.controlTop);

    const QString chevron = t.dark
        ? QStringLiteral(":/swooframe/ui/icons/chevron-down-light.svg")
        : QStringLiteral(":/swooframe/ui/icons/chevron-down.svg");
    const QString spinUp = t.dark
        ? QStringLiteral(":/swooframe/ui/icons/spin-up-light.svg")
        : QStringLiteral(":/swooframe/ui/icons/spin-up.svg");
    const QString spinDown = t.dark
        ? QStringLiteral(":/swooframe/ui/icons/spin-down-light.svg")
        : QStringLiteral(":/swooframe/ui/icons/spin-down.svg");
    const QColor scrollHover(t.textSecondary.red(), t.textSecondary.green(), t.textSecondary.blue(), t.dark ? 196 : 184);
    const QColor dangerText = t.highContrast ? t.textPrimary : (t.dark ? QColor(QStringLiteral("#ff7b72")) : QColor(QStringLiteral("#d93025")));

    QString tmpl = QStringLiteral(R"(
QDialog[swooframeGlassDialog="true"] {background:transparent; color:__FG__;}
QLabel {background:transparent; color:__FG__;}
QLabel[settingsMuted="true"] {color:__MUTED__; font-size:12px; background:transparent;}
QLineEdit, QComboBox, QSpinBox, QTextBrowser {background:__CTRL_BG__; color:__FG__; border:1px solid __CTRL_BORDER__; border-radius:6px; padding:5px 8px; selection-background-color:__SELECTED_BG__; selection-color:__SEL_FG__;}
QLineEdit:hover, QComboBox:hover, QSpinBox:hover {background:__CTRL_HOVER_BG__; border-color:__CTRL_HOVER_BORDER__;}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QComboBox:on {border-color:__FOCUS__;}
QComboBox:on {background:__CTRL_PRESSED_BG__;}
QComboBox QLineEdit, QSpinBox QLineEdit {background:transparent; border:none;}
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled {color:__DIS_FG__; background:__DIS_BG__; border-color:__DIS_BORDER__;}
QComboBox {padding-right:24px;}
QComboBox::drop-down {border:0; width:24px; background:transparent;}
QComboBox::down-arrow {image:url("__CHEVRON__"); width:12px; height:12px;}
/* Align the Qt 6.8 spin editor's text with the original two-pixel inset. */
QDialog[swooframeGlassDialog="true"] QSpinBox {padding-left:-1px; padding-right:24px;}
QDialog[swooframeGlassDialog="true"] QSpinBox::up-button {subcontrol-origin:border; subcontrol-position:top right; width:18px; margin:1px 1px 0 0; border:0; background:transparent;}
QDialog[swooframeGlassDialog="true"] QSpinBox::down-button {subcontrol-origin:border; subcontrol-position:bottom right; width:18px; margin:0 1px 1px 0; border:0; background:transparent;}
QDialog[swooframeGlassDialog="true"] QSpinBox::up-arrow {image:url("__SPIN_UP__"); width:8px; height:5px;}
QDialog[swooframeGlassDialog="true"] QSpinBox::down-arrow {image:url("__SPIN_DOWN__"); width:8px; height:5px;}
QPushButton, QToolButton {background:__CTRL_BG__; color:__FG__; border:1px solid __CTRL_BORDER__; border-radius:6px; padding:6px 12px;}
QPushButton:hover, QToolButton:hover {background:__CTRL_HOVER_BG__; border-color:__CTRL_HOVER_BORDER__;}
QPushButton:pressed, QToolButton:pressed {background:__CTRL_PRESSED_BG__; border-color:__FOCUS__;}
QPushButton:focus, QToolButton:focus {border-color:__FOCUS__;}
QPushButton:disabled, QToolButton:disabled {color:__DIS_FG__; background:__DIS_BG__; border-color:__DIS_BORDER__;}
QPushButton[DangerButton="true"] {color:__DANGER_TEXT__;}
QComboBox QAbstractItemView {background:__POPUP_BG__; color:__FG__; border:1px solid __POPUP_BORDER__; border-radius:8px; padding:3px; selection-background-color:__SELECTED_BG__; selection-color:__SEL_FG__; outline:0;}
QComboBox QAbstractItemView::item {padding:5px 8px; border-radius:4px;}
QComboBox QAbstractItemView::item:hover {background:__BTN_HOVER_BG__; color:__FG__;}
QComboBox QAbstractItemView::item:selected {background:__SELECTED_BG__; color:__SEL_FG__;}
QComboBox QAbstractItemView::item:disabled {color:__DIS_FG__;}
QListWidget, QTableWidget {background:__POPUP_BG__; color:__FG__; border:1px solid __CTRL_BORDER__; border-radius:6px; outline:0; selection-background-color:__SELECTED_BG__; selection-color:__SEL_FG__;}
QHeaderView::section {background:__CARD_BG__; color:__FG__; border:0; border-bottom:1px solid __SEP_BG__; padding:5px 8px;}
QTabWidget::pane {background:transparent; border:1px solid __SEP_BG__; border-radius:6px; padding:4px;}
QTabBar::tab {background:transparent; color:__MUTED__; border:1px solid transparent; border-radius:6px; padding:5px 12px; margin-right:4px;}
QTabBar::tab:hover {background:__BTN_HOVER_BG__; color:__FG__;}
QTabBar::tab:selected {background:__SELECTED_BG__; color:__SEL_FG__; border-color:__FOCUS__; font-weight:600;}
QTabBar QToolButton {background:transparent; border:1px solid transparent; border-radius:6px; padding:0px; margin:2px 0px;}
QTabBar QToolButton:hover {background:__BTN_HOVER_BG__; border-color:__CTRL_BORDER__;}
QTabBar QToolButton:pressed {background:__CTRL_PRESSED_BG__; border-color:__FOCUS__;}
QTabBar QToolButton:disabled {background:transparent; border-color:transparent;}
QMenu {background:__POPUP_BG__; color:__FG__; border:1px solid __POPUP_BORDER__; border-radius:8px; padding:4px;}
QMenu::item {padding:6px 18px; border-radius:5px;}
QMenu::item:selected {background:__SELECTED_BG__; color:__SEL_FG__;}
QMenu::item:disabled {color:__DIS_FG__;}
QCheckBox, QRadioButton {background:transparent; color:__FG__; spacing:7px;}
QCheckBox:disabled, QRadioButton:disabled {color:__DIS_FG__;}
QRadioButton::indicator {width:14px; height:14px; border-radius:8px; border:1.5px solid __CHK_BORDER__; background:__CHK_BG__;}
QRadioButton::indicator:hover {border-color:__FOCUS__;}
QRadioButton::indicator:checked {width:8px; height:8px; border-radius:8px; border:4.5px solid __FOCUS__; background:__RADIO_DOT__;}
QRadioButton::indicator:disabled {border-color:__DIS_BORDER__; background:__DIS_BG__;}
QScrollArea, QStackedWidget {background:transparent; border:0;}
QScrollArea > QWidget > QWidget {background:transparent;}
QScrollBar:vertical {background:transparent; width:10px; margin:2px;}
QScrollBar::handle:vertical {background:__SCROLL_BG__; border-radius:3px; min-height:28px;}
QScrollBar::handle:vertical:hover {background:__SCROLL_HOVER__;}
QScrollBar::handle:vertical:pressed {background:__FOCUS__;}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {height:0;}
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {background:transparent;}
QListWidget#settingsNavigation {background:__NAV_BG__; border:0; outline:0; padding:0;}
QListWidget#settingsNavigation::item {padding:8px 7px; border-radius:6px; margin:3px 0 3px 6px; color:__FG__;}
QListWidget#settingsNavigation::item:hover {background:__BTN_HOVER_BG__;}
QListWidget#settingsNavigation::item:selected {background:__NAV_SEL_BG__; color:__NAV_SEL_FG__;}
QWidget#settingsSidebar {background:__SIDEBAR_BG__; border-right:1px solid __SIDEBAR_BORDER__;}
QFrame#settingsSeparator {background:__SEP_BG__; border:0; margin-left:8px; margin-right:8px;}
QPushButton#restoreSettings {background:__RESTORE_BG__; color:__RESTORE_FG__; border:0; padding:6px 3px;}
QPushButton#restoreSettings:hover {background:__RESTORE_HOVER__;}
QPushButton#restoreSettings:pressed {background:__RESTORE_PRESSED__;}
QPushButton#restoreSettings:focus {border:1px solid __FOCUS__;}
)");

    tmpl.replace(QStringLiteral("__FG__"), colorToCssRgba(t.textPrimary))
        .replace(QStringLiteral("__MUTED__"), colorToCssRgba(t.textSecondary))
        .replace(QStringLiteral("__CTRL_BG__"), ctrlBg)
        .replace(QStringLiteral("__CTRL_BORDER__"), colorToCssRgba(t.controlBorder))
        .replace(QStringLiteral("__CTRL_HOVER_BG__"), colorToCssRgba(t.controlHoverBg))
        .replace(QStringLiteral("__CTRL_HOVER_BORDER__"), colorToCssRgba(t.controlHoverBorder))
        .replace(QStringLiteral("__CTRL_PRESSED_BG__"), colorToCssRgba(t.controlPressedBg))
        .replace(QStringLiteral("__FOCUS__"), colorToCssRgba(t.focusRing))
        .replace(QStringLiteral("__BTN_HOVER_BG__"), colorToCssRgba(t.buttonHoverBg))
        .replace(QStringLiteral("__SELECTED_BG__"), colorToCssRgba(t.selectedBg))
        .replace(QStringLiteral("__SEL_FG__"), colorToCssRgba(t.selectedFg))
        .replace(QStringLiteral("__NAV_SEL_BG__"), colorToCssRgba(t.navSelectedBg))
        .replace(QStringLiteral("__NAV_SEL_FG__"), colorToCssRgba(t.navSelectedFg))
        .replace(QStringLiteral("__DIS_FG__"), colorToCssRgba(t.textDisabled))
        .replace(QStringLiteral("__DIS_BG__"), colorToCssRgba(t.controlDisabledBg))
        .replace(QStringLiteral("__DIS_BORDER__"), colorToCssRgba(t.controlDisabledBorder))
        .replace(QStringLiteral("__POPUP_BG__"), colorToCssRgba(t.popupBg))
        .replace(QStringLiteral("__POPUP_BORDER__"), colorToCssRgba(t.popupBorder))
        .replace(QStringLiteral("__CARD_BG__"), colorToCssRgba(t.cardTop))
        .replace(QStringLiteral("__SCROLL_BG__"), colorToCssRgba(t.scrollHandle))
        .replace(QStringLiteral("__SCROLL_HOVER__"), colorToCssRgba(scrollHover))
        .replace(QStringLiteral("__DANGER_TEXT__"), colorToCssRgba(dangerText))
        .replace(QStringLiteral("__CHEVRON__"), chevron)
        .replace(QStringLiteral("__SPIN_UP__"), spinUp)
        .replace(QStringLiteral("__SPIN_DOWN__"), spinDown)
        .replace(QStringLiteral("__CHK_BG__"), colorToCssRgba(t.checkUncheckedBg))
        .replace(QStringLiteral("__CHK_BORDER__"), colorToCssRgba(t.checkUncheckedBorder))
        .replace(QStringLiteral("__RADIO_DOT__"), t.dark ? QStringLiteral("#101a27") : QStringLiteral("#ffffff"))
        .replace(QStringLiteral("__RESTORE_BG__"), colorToCssRgba(t.dangerBg))
        .replace(QStringLiteral("__RESTORE_HOVER__"), colorToCssRgba(t.dangerHoverBg))
        .replace(QStringLiteral("__RESTORE_PRESSED__"), colorToCssRgba(t.dangerPressedBg))
        .replace(QStringLiteral("__RESTORE_FG__"), colorToCssRgba(t.dangerFg))
        .replace(QStringLiteral("__NAV_BG__"), frosted && !t.highContrast ? QStringLiteral("transparent") : colorToCssRgba(t.sidebarBg))
        .replace(QStringLiteral("__SIDEBAR_BG__"), colorToCssRgba(t.sidebarBg))
        .replace(QStringLiteral("__SIDEBAR_BORDER__"), colorToCssRgba(t.sidebarBorder))
        .replace(QStringLiteral("__SEP_BG__"), colorToCssRgba(t.rowSeparator));
    return tmpl;
}

void paintGlassSurface(
    QPainter& painter, const QRectF& rect, GlassSurfaceRole role, const QString& effect,
    qreal radius, std::optional<bool> dark, const QColor& accentColor) {
    if (rect.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const bool isDark = isEffectiveAppDark(dark);
    const bool frosted = isFrostedGlassEffect(effect);
    const UiSurfaceTokens t = deriveSurfaceTokens(accentColor, isDark, frosted);
    const qreal r = std::max(0.0, radius);
    const QRectF area = (r <= 0.0) ? rect : rect.adjusted(0.5, 0.5, -0.5, -0.5);

    QLinearGradient base(area.topLeft(), area.bottomRight());
    QColor borderCol;
    QColor sheenCol;
    QColor outerEdge;
    if (role == GlassSurfaceRole::OverlayPanel) {
        base.setColorAt(0.0, t.panelTop);
        base.setColorAt(1.0, t.panelBottom);
        borderCol = t.panelBorder;
        sheenCol = t.panelInnerSheen;
        outerEdge = t.panelOuterEdge;
    } else if (role == GlassSurfaceRole::Card) {
        base.setColorAt(0.0, t.cardTop);
        base.setColorAt(1.0, t.cardBottom);
        borderCol = t.cardBorder;
        sheenCol = t.cardInnerSheen;
    } else {
        base.setColorAt(0.0, t.windowTop);
        base.setColorAt(1.0, t.windowBottom);
        borderCol = t.sidebarBorder;
    }

    painter.setPen(r <= 0.0 ? QPen(Qt::NoPen) : QPen(borderCol, 1.0));
    painter.setBrush(base);
    (r <= 0.0) ? painter.fillRect(area, base) : painter.drawRoundedRect(area, r, r);

    if (t.frosted && !t.highContrast) {
        QPainterPath clip;
        (r <= 0.0) ? clip.addRect(area) : clip.addRoundedRect(area, r, r);
        painter.setClipPath(clip);
        if (role == GlassSurfaceRole::Window && t.windowGlow.alpha() > 0) {
            const QPointF center(area.left() + area.width() * (isDark ? 0.86 : 0.78),
                                 area.top() + area.height() * (isDark ? 1.08 : 1.22));
            QRadialGradient wash(center, std::max(area.width(), area.height()) * 0.72);
            wash.setColorAt(0.0, t.windowGlow);
            wash.setColorAt(1.0, QColor(t.windowGlow.red(), t.windowGlow.green(), t.windowGlow.blue(), 0));
            painter.fillRect(area, wash);
        } else if (role == GlassSurfaceRole::Card) {
            QRadialGradient glow(area.topLeft(), std::max(area.width(), area.height()) * 0.82);
            glow.setColorAt(0.0, QColor(255, 255, 255, isDark ? 12 : 44));
            glow.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(area, glow);
        }
        if (r > 0.0 && sheenCol.alpha() > 0 && area.width() > 4.0 && area.height() > 4.0) {
            QLinearGradient sheen(area.topLeft(), area.bottomLeft());
            sheen.setColorAt(0.0, sheenCol);
            sheen.setColorAt(0.35, QColor(255, 255, 255, sheenCol.alpha() / 3));
            sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(sheen, 1.0));
            const QRectF inner = area.adjusted(1.0, 1.0, -1.0, -1.0);
            painter.drawRoundedRect(inner, std::max(1.0, r - 1.0), std::max(1.0, r - 1.0));
        }
    }
    if (role == GlassSurfaceRole::OverlayPanel && r > 0.0 && outerEdge.alpha() > 0 && !t.highContrast) {
        painter.setClipping(false);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(outerEdge, 1.0));
        painter.drawRoundedRect(area, r, r);
    }
    painter.restore();
}

void paintGlass(
    QPainter& painter, const QRectF& rect, const QString& effect,
    qreal radius, bool card, std::optional<bool> dark) {
    paintGlassSurface(painter, rect, card ? GlassSurfaceRole::Card : GlassSurfaceRole::Window, effect, radius, dark);
}

void paintFrostedOverlayPanel(
    QPainter& painter, const QImage& backdropImage, const QRect& sourceRect,
    const QRectF& localRect, const QString& effect, qreal radius, std::optional<bool> dark) {
    if (localRect.isEmpty()) {
        return;
    }
    if (isFrostedGlassEffect(effect) && !isSystemHighContrastEnabled() && !backdropImage.isNull()) {
        const QRect clipped = sourceRect.intersected(backdropImage.rect());
        if (clipped.width() >= 2 && clipped.height() >= 2) {
            const QRect padded = clipped.adjusted(-24, -24, 24, 24).intersected(backdropImage.rect());
            const QImage blurredFull = blurImagePatch(backdropImage.copy(padded));
            const QRect sub(clipped.x() - padded.x(), clipped.y() - padded.y(), clipped.width(), clipped.height());
            const QImage patch = blurredFull.copy(sub.intersected(blurredFull.rect()));
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            QPainterPath clip;
            const QRectF area = localRect.adjusted(0.5, 0.5, -0.5, -0.5);
            clip.addRoundedRect(area, radius, radius);
            painter.setClipPath(clip);
            painter.drawImage(area, patch);
            painter.restore();
        }
    }
    paintGlassSurface(painter, localRect, GlassSurfaceRole::OverlayPanel, effect, radius, dark);
}

}  // namespace swooframe::ui
