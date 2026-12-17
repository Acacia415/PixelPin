#include "settings_dialog_shell.hpp"

#include <QEvent>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QSpinBox>
#include <QRadioButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "settings_widgets.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/mark_toolbar_options.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"

namespace swooframe::ui {
namespace {

QVariant displayedValue(QWidget* widget) {
    if (const auto* flags = dynamic_cast<SettingsFlagsCombo*>(widget)) return flags->value();
    if (const auto* combo = qobject_cast<QComboBox*>(widget)) return combo->currentData();
    if (const auto* check = qobject_cast<QCheckBox*>(widget)) return check->isChecked();
    if (const auto* spin = qobject_cast<QSpinBox*>(widget)) return spin->value();
    if (const auto* edit = qobject_cast<QLineEdit*>(widget)) return edit->text();
    return widget->property("settingsValue");
}
}  // namespace

void SettingsDialogShell::snapshotFieldDefaults() {
    const auto initial = data_;
    data_ = defaults_;
    for (const auto& sync : syncUiCallbacks_) sync();
    for (const auto& [key, widget] : fieldWidgets_) defaultFieldValues_[key] = displayedValue(widget);
    data_ = initial;
    for (const auto& sync : syncUiCallbacks_) sync();
}

void SettingsDialogShell::updateChangedLabels() {
    std::unordered_map<QWidget*, bool> modified;
    for (const auto& [key, field] : fieldWidgets_) {
        QWidget* label = nullptr;
        for (auto* widget = field; widget && widget != this && !label; widget = widget->parentWidget()) {
            label = widget->property("settingsLabel").value<QWidget*>();
        }
        if (!label) label = qobject_cast<QCheckBox*>(field);
        if (label) modified[label] |= !data_.settings_nondefault_plain && displayedValue(field) != defaultFieldValues_.at(key);
    }
    for (const auto& [label, bold] : modified) {
        auto font = label->font();
        if (font.bold() == bold) continue;
        font.setBold(bold);
        label->setFont(font);
    }
}

QVBoxLayout* SettingsDialogShell::addNavigationPage(const QString& title) {
    navigation_->addItem(title);
    auto* scroll = new QScrollArea(pages_);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* content = new QWidget(scroll);
    content->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    auto* body = new QVBoxLayout(content);
    body->setContentsMargins(16, 12, clientCaption_ ? 10 : 16, 16);
    body->setSpacing(16);
    body->setAlignment(Qt::AlignTop);
    scroll->setWidget(content);
    pages_->addWidget(scroll);
    return body;
}

SettingsRows* SettingsDialogShell::addSectionCard(QVBoxLayout* page, const QString& title) {
    auto* heading = new QLabel(title);
    heading->setObjectName(QStringLiteral("settingsSectionHeading"));
    heading->setStyleSheet(QStringLiteral("font-size:18px; font-weight:600; padding:0;"));
    page->addWidget(heading);
    auto* card = new GlassCard(nullptr, QString::fromStdString(data_.glass_effect), resolveEffectiveDarkMode(data_.theme_mode));
    auto* body = new QVBoxLayout(card);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    auto* rows = new SettingsRows(card, true);
    body->addWidget(rows);
    page->addWidget(card);
    return rows;
}

void SettingsDialogShell::syncPageAppearance(int pageIndex) {
    if (!pages_ || pageIndex < 0 || pageIndex >= pages_->count() || cachedGlassStylesheet_.isEmpty()) return;
    QWidget* page = pages_->widget(pageIndex);
    if (!page || page->property("appliedPageThemeKey").toString() == currentAppearanceKey_) return;
    page->setProperty("appliedPageThemeKey", currentAppearanceKey_);
    if (page->styleSheet() != cachedGlassStylesheet_) {
        page->setStyleSheet(cachedGlassStylesheet_);
    }
}

void SettingsDialogShell::refreshAppearance() {
    const auto color = QColor(QString::fromStdString(data_.theme_color));
    const auto accent = color.isValid() ? color : QColor(QLatin1StringView(kDefaultThemeColorHex));
    const bool dark = resolveEffectiveDarkMode(data_.theme_mode);
    const auto effect = QString::fromStdString(data_.glass_effect);
    const bool frosted = isFrostedGlassEffect(effect);
    const bool highContrast = isSystemHighContrastEnabled();
    const auto family = QString::fromStdString(data_.theme_font);

    const QString fullKey = QStringLiteral("%1|%2|%3|%4|%5")
        .arg(dark ? 1 : 0)
        .arg(frosted ? 1 : 0)
        .arg(highContrast ? 1 : 0)
        .arg(accent.rgba(), 8, 16, QLatin1Char('0'))
        .arg(family);
    const bool firstRun = !property("effectiveDarkMode").isValid();
    const bool visualChanged = firstRun || currentAppearanceKey_ != fullKey;

    if (!visualChanged && glassEffect() == effect) {
        updateChangedLabels();
        return;
    }

    const bool iconAppearanceChanged = firstRun
        || property("effectiveDarkMode").toBool() != dark
        || property("themeAccent").value<QColor>() != accent
        || property("effectiveHighContrast").toBool() != highContrast;

    setProperty("effectiveDarkMode", dark);
    setProperty("themeAccent", accent);
    setProperty("effectiveHighContrast", highContrast);
    setProperty("glassEffect", effect);
    currentAppearanceKey_ = fullKey;

    // Liquid and acrylic share a stylesheet, but dialogs must retain the selected material.
    setGlassAppearance(effect, accent, dark);
    for (auto* card : findChildren<GlassCard*>()) card->setGlassAppearance(effect, dark);
    if (activeCaptureToolbarDlg_) activeCaptureToolbarDlg_->setGlassAppearance(effect, accent, dark);
    if (activeUpdateDlg_) activeUpdateDlg_->setGlassAppearance(effect, accent, dark);
    if (activeMarkToolbarDlg_) activeMarkToolbarDlg_->setGlassAppearance(effect, accent, dark);
    updateChangedLabels();
    if (!visualChanged) return;

    if (!family.isEmpty()) {
        auto currentFont = font();
        if (currentFont.family() != family || currentFont.pixelSize() != 14) {
            currentFont.setFamily(family);
            currentFont.setPixelSize(14);
            setFont(currentFont);
        }
    }

    cachedGlassStylesheet_ = buildGlassStylesheet(accent, dark, effect);
    if (sidebar_ && sidebar_->styleSheet() != cachedGlassStylesheet_) {
        sidebar_->setStyleSheet(cachedGlassStylesheet_);
    }
    syncPageAppearance(pages_ ? pages_->currentIndex() : -1);
    if (status_) {
        const auto tokens = deriveSurfaceTokens(accent, dark, frosted);
        status_->setStyleSheet(QStringLiteral("color:%1; background:transparent;").arg(colorToCssRgba(tokens.textPrimary)));
    }
    if (clientCaption_) clientCaption_->syncTheme();

    if (!iconAppearanceChanged) return;
    for (int i = 0; i < navigation_->count(); ++i) {
        auto* item = navigation_->item(i);
        item->setIcon(settingsNavigationIcon(item->text(), accent, dark));
    }
    if (auto* preview = findChild<QRadioButton*>(QStringLiteral("trayColorPreview"))) {
        preview->setIcon(appIcon(accent));
    }
}

void SettingsDialogShell::changeEvent(QEvent* event) {
    GlassDialog::changeEvent(event);
    if (clientCaption_ && event->type() == QEvent::WindowStateChange) clientCaption_->syncMaximizeButton();
    if (navigation_ && !loadingUi_ && event->type() == QEvent::ApplicationPaletteChange) {
        const bool dark = resolveEffectiveDarkMode(data_.theme_mode);
        const bool hc = isSystemHighContrastEnabled();
        if (property("effectiveDarkMode").toBool() != dark
            || property("effectiveHighContrast").toBool() != hc) {
            refreshAppearance();
        }
    }
}

bool SettingsDialogShell::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    return GlassDialog::nativeEvent(type, message, result);
}

}  // namespace swooframe::ui
