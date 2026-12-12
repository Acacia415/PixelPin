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

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

#include "settings_widgets.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {
namespace {

QString glassControlStyle(bool dark, const QColor& accent) {
    // The card already supplies the blurred backdrop. Keep the controls
    // translucent, including the editable part of compound selectors.
    return QStringLiteral(R"(
        QComboBox, QSpinBox, QLineEdit, QPushButton, QToolButton {
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 %1,stop:1 %2);
            border-color: %3;
        }
        QComboBox { padding-right: 5px; }
        QComboBox:hover, QSpinBox:hover, QPushButton:hover, QToolButton:hover {
            background: %4; border-color: %5;
        }
        QComboBox:focus, QSpinBox:focus, QLineEdit:focus, QPushButton:focus, QToolButton:focus {
            border-color: %5;
        }
        QPushButton:pressed, QToolButton:pressed, QComboBox:on { background: %6; }
        QComboBox:disabled, QSpinBox:disabled, QLineEdit:disabled, QPushButton:disabled, QToolButton:disabled {
            background: %7; border-color: %3;
        }
        QComboBox QLineEdit, QSpinBox QLineEdit { background: transparent; border: none; }
    )").arg(dark ? QStringLiteral("rgba(255,255,255,26)") : QStringLiteral("rgba(255,255,255,90)"),
             dark ? QStringLiteral("rgba(255,255,255,11)") : QStringLiteral("rgba(95,125,160,16)"),
             dark ? QStringLiteral("rgba(255,255,255,44)") : QStringLiteral("rgba(44,60,78,45)"),
             dark ? QStringLiteral("rgba(255,255,255,36)") : QStringLiteral("rgba(255,255,255,125)"),
             accent.name(), QStringLiteral("rgba(%1,%2,%3,42)").arg(accent.red()).arg(accent.green()).arg(accent.blue()),
             dark ? QStringLiteral("rgba(0,0,0,22)") : QStringLiteral("rgba(120,130,145,13)"));
}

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
    body->setContentsMargins(16, 12, 16, 16);
    body->setSpacing(16);
    body->setAlignment(Qt::AlignTop);
    scroll->setWidget(content);
    pages_->addWidget(scroll);
    return body;
}

SettingsRows* SettingsDialogShell::addSectionCard(QVBoxLayout* page, const QString& title) {
    auto* heading = new QLabel(title);
    heading->setStyleSheet(QStringLiteral("font-size:20px; font-weight:400; padding:0;"));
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

void SettingsDialogShell::refreshAppearance() {
    const auto color = QColor(QString::fromStdString(data_.theme_color));
    const auto accent = color.isValid() ? color : QColor(QLatin1StringView(kDefaultThemeColorHex));
    const bool dark = resolveEffectiveDarkMode(data_.theme_mode);
    const auto effect = QString::fromStdString(data_.glass_effect);
    auto currentFont = font();
    const auto family = QString::fromStdString(data_.theme_font);
    if (!family.isEmpty() && currentFont.family() != family) {
        currentFont.setFamily(family);
        setFont(currentFont);
    }
    setGlassAppearance(effect, accent, dark);
    const auto controlStyle = isFrostedGlassEffect(effect) ? glassControlStyle(dark, accent) : QString{};
    if (pages_->styleSheet() != controlStyle) pages_->setStyleSheet(controlStyle);
    for (auto* card : findChildren<GlassCard*>()) card->setGlassAppearance(effect, dark);
    updateChangedLabels();

    if (property("effectiveDarkMode").isValid() && property("effectiveDarkMode").toBool() == dark
        && property("themeAccent").value<QColor>() == accent) return;
    setProperty("effectiveDarkMode", dark);
    setProperty("themeAccent", accent);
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
    if (navigation_ && !loadingUi_ && event->type() == QEvent::ApplicationPaletteChange) refreshAppearance();
}

bool SettingsDialogShell::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
#ifdef _WIN32
    if (clientCaption_ && type == "windows_generic_MSG" && !isMaximized()) {
        const auto& msg = *static_cast<const MSG*>(message);
        if (msg.message == WM_NCHITTEST) {
            POINT point{GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam)};
            RECT client{};
            if (ScreenToClient(msg.hwnd, &point) && GetClientRect(msg.hwnd, &client)
                && PtInRect(&client, point)) {
                const int border = SettingsCaption::resizeBorder(devicePixelRatioF());
                const bool left = point.x < border;
                const bool right = point.x >= client.right - border;
                if (point.y < border) *result = left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                else if (point.y >= client.bottom - border) *result = left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                else *result = left ? HTLEFT : right ? HTRIGHT : HTCLIENT;
                if (*result != HTCLIENT) return true;
            }
        }
    }
#endif
    return GlassDialog::nativeEvent(type, message, result);
}

}  // namespace pixelpin::ui
