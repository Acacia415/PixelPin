#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include <QColorDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui/foundation/modern_color_picker.hpp"
#include "ui/foundation/builtin_key_router.hpp"

namespace pixelpin::ui {
namespace {

QHBoxLayout* horizontal(QWidget* owner, int spacing = 6) {
    auto* row = new QHBoxLayout(owner);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(spacing);
    return row;
}

class ColorButton final : public QPushButton {
public:
    ColorButton() : QPushButton(QStringLiteral("更改颜色")) {}
    QSize sizeHint() const override {
        auto hint = QPushButton::sizeHint();
        hint.rwidth() += iconSize().width();
        return hint;
    }
};

QIcon colorSwatch(const QColor& color) {
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    const QRect area(0, 0, 14, 14);
    p.setClipRect(area);
    for (int y = 0; y < area.height(); y += 4) {
        for (int x = 0; x < area.width(); x += 4) {
            p.fillRect(x, y, 4, 4, (x + y) % 8 == 0 ? Qt::white : QColor("#cccccc"));
        }
    }
    p.fillRect(area, color);
    p.end();
    return QIcon(pixmap);
}

}  // namespace

SettingsHotkeyEdit::SettingsHotkeyEdit(const QString& value, bool global) : QLineEdit(value), global_(global) {
    setReadOnly(true);
    setPlaceholderText(QStringLiteral("点击后按键"));
}

void SettingsHotkeyEdit::keyPressEvent(QKeyEvent* event) {
    const int key = event->key();
    if (!event->isAutoRepeat() && key != Qt::Key_Escape && key != Qt::Key_unknown) {
        if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta) {
            if (!global_) pendingModifier_ = key;
        } else {
            pendingModifier_ = 0;
            setText(builtinKeyText(*event, false));
        }
    }
    event->accept();
}

void SettingsHotkeyEdit::keyReleaseEvent(QKeyEvent* event) {
    if (!global_ && !event->isAutoRepeat() && pendingModifier_ == event->key()) {
        setText(builtinKeyText(*event, false));
        pendingModifier_ = 0;
    }
    event->accept();
}

void SettingsDialogShell::addHint(SettingsRows* rows, const QString& text) {
    auto* note = new QLabel(text);
    note->setWordWrap(true);
    rows->addRow(note);
}

void SettingsDialogShell::bindThemeFont(SettingsRows* rows) {
    StrChoiceList fonts;
    auto families = QFontDatabase::families();
    families.append(QString::fromStdString(data_.theme_font));
    families.removeDuplicates();
    families.sort();
    for (const auto& name : families) fonts.emplace_back(name, name.toStdString());
    bindStrCombo(rows, "theme_font", QStringLiteral("主题字体"), data_.theme_font, fonts);
}

void SettingsDialogShell::bindBoolCombo(
    SettingsRows* rows, const char* key, const QString& label, bool& field, const IntChoiceList& choices) {
    auto* combo = new QComboBox();
    for (const auto& [text, value] : choices) combo->addItem(text, value);
    auto sync = [combo, &field]() { combo->setCurrentIndex(combo->findData(int(field))); };
    sync();
    registerBoundWidget(key, combo, sync);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, &field](int index) {
        if (index < 0) return;
        field = combo->currentData().toBool();
        notifyFieldMutated();
    });
    rows->addRow(label, combo);
}

void SettingsDialogShell::bindWideSpin(
    SettingsRows* rows, const char* key, const QString& label, int64_t& field, int min, int max) {
    auto* spin = new QSpinBox();
    spin->setRange(min, max);
    spin->setValue(int(std::clamp<int64_t>(field, min, max)));
    registerBoundWidget(key, spin, [spin, &field]() { spin->setValue(int(field)); });
    connect(spin, &QSpinBox::valueChanged, this, [this, &field](int value) {
        field = value;
        notifyFieldMutated();
    });
    rows->addRow(label, spin);
}

void SettingsDialogShell::bindFlags(
    SettingsRows* rows, const char* key, const QString& label, int& field, const IntChoiceList& choices, bool compact) {
    if (compact) {
        auto* combo = new SettingsFlagsCombo(choices, field);
        combo->valueChanged = [this, &field](int mask) { field = mask; notifyFieldMutated(); };
        registerBoundWidget(key, combo, [combo, &field]() { combo->setValue(field); });
        rows->addRow(label, combo);
        return;
    }

    auto* group = new QWidget();
    auto* layout = new QVBoxLayout(group);
    layout->setContentsMargins(0, 0, 0, 0);
    std::vector<std::pair<SettingsCheckBox*, int>> controls;
    for (const auto& [text, flag] : choices) {
        auto* check = new SettingsCheckBox(text, group);
        check->setChecked((field & flag) != 0);
        layout->addWidget(check);
        controls.emplace_back(check, flag);
        connect(check, &QCheckBox::toggled, this, [this, &field, flag](bool enabled) {
            field = enabled ? field | flag : field & ~flag;
            notifyFieldMutated();
        });
    }
    registerBoundWidget(key, group, [controls, &field]() {
        for (const auto& [check, flag] : controls) {
            const QSignalBlocker blocker(check);
            check->setChecked((field & flag) != 0);
        }
    });
    rows->addRow(label, group);
}

void SettingsDialogShell::bindMouse(SettingsRows* rows, const char* key, const QString& label, int64_t& field,
                                    const IntChoiceList& choices, bool requireModifier) {
    constexpr int modifiers = 0x1e000000;
    auto* group = new QWidget();
    group->setMaximumWidth(308);
    auto* row = horizontal(group);
    auto* mods = new SettingsFlagsCombo(
        {{QStringLiteral("Shift"), 0x02000000}, {QStringLiteral("Ctrl"), 0x04000000},
         {QStringLiteral("Alt"), 0x08000000}, {QStringLiteral("Win"), 0x10000000}}, int(field) & modifiers, group);
    mods->setFixedWidth(116);
    row->addWidget(mods);
    row->addWidget(new QLabel(QStringLiteral("+"), group));
    auto* trigger = new QComboBox(group);
    trigger->setFixedWidth(134);
    for (const auto& [name, code] : choices) trigger->addItem(name, code);
    row->addWidget(trigger);
    auto* status = new QLabel(group);
    status->setFixedWidth(22);
    row->addWidget(status);
    row->addStretch();

    auto sync = [group, mods, trigger, status, &field]() {
        const QSignalBlocker blocker(trigger);
        mods->setValue(int(field) & modifiers);
        trigger->setCurrentIndex(qMax(0, trigger->findData(int(field) & 0xffff)));
        status->clear();
        group->setProperty("settingsValue", qlonglong(field));
    };
    sync();
    auto apply = [this, group, mods, trigger, status, requireModifier, &field]() {
        const int button = trigger->currentData().toInt();
        const int mask = mods->value();
        if ((button != 0 && mask == 0 && requireModifier) || (button == 1 && mask == 0)) {
            status->setText(QStringLiteral("!"));
            status->setToolTip(QStringLiteral("必须同时设置辅助修饰键"));
            return;
        }
        status->clear();
        field = button == 0 ? 0 : (mask | button);
        group->setProperty("settingsValue", qlonglong(field));
        notifyFieldMutated();
    };
    mods->valueChanged = [apply](int) { apply(); };
    connect(trigger, &QComboBox::currentIndexChanged, this, apply);
    registerBoundWidget(key, group, sync);
    rows->addRow(label, group);
}

void SettingsDialogShell::bindHotkey(SettingsRows* rows, const char* key, const QString& label,
                                      std::string& field, const std::string& defaults) {
    auto* group = new QWidget();
    auto* layout = horizontal(group);
    auto* shortcut = new SettingsHotkeyEdit(QString::fromStdString(field));
    auto* restore = new QPushButton(defaults.empty() ? QStringLiteral("清除") : QStringLiteral("还原"), group);
    layout->addWidget(shortcut, 1);
    layout->addWidget(restore);
    connect(restore, &QPushButton::clicked, shortcut, [shortcut, defaults]() { shortcut->setText(QString::fromStdString(defaults)); });
    connect(shortcut, &QLineEdit::textChanged, this, [this, shortcut, &field](const QString& text) {
        field = text.toStdString();
        notifyFieldMutated();
        if (text != QString::fromStdString(field)) {
            const QSignalBlocker block(shortcut);
            shortcut->setText(QString::fromStdString(field));
        }
    });
    registerBoundWidget(key, shortcut, [shortcut, &field]() { shortcut->setText(QString::fromStdString(field)); });
    rows->addRow(label, group);
}

QPushButton* SettingsDialogShell::colorButton(const char* key, std::string& field) {
    auto* button = new ColorButton();
    const auto sync = [button, &field]() {
        const auto color = QColor(QString::fromStdString(field));
        button->setIcon(colorSwatch(color));
        button->setProperty("settingsValue", color);
    };
    sync();
    registerBoundWidget(key, button, sync);
    connect(button, &QPushButton::clicked, this, [this, sync, &field]() {
        const auto initial = QColor(QString::fromStdString(field));
        auto update = [this, sync, &field](const QColor& color) {
            if (!color.isValid() || color == QColor(QString::fromStdString(field))) return;
            field = color.name(QColor::HexArgb).toStdString();
            sync();
            notifyFieldMutated();
        };
        if (data_.color_dialog_style == 0) {
            configureClassicColorPickerStorage(settingsStore_);
            QColorDialog dialog(initial, this);
            dialog.setWindowTitle(QStringLiteral("选择颜色"));
            dialog.setOptions(QColorDialog::ShowAlphaChannel | QColorDialog::DontUseNativeDialog);
            dialog.setWindowFlag(Qt::WindowStaysOnTopHint);
            dialog.setWindowModality(Qt::WindowModal);
            connect(&dialog, &QColorDialog::currentColorChanged, this, update);
            update(dialog.exec() == QDialog::Accepted ? dialog.selectedColor() : initial);
        } else {
            ModernColorPickerDialog dialog(initial, this, QString::fromStdString(data_.glass_effect), {}, settingsStore_);
            connect(&dialog, &ModernColorPickerDialog::currentColorChanged, this, update);
            update(dialog.exec() == QDialog::Accepted ? dialog.selectedColor() : initial);
        }
    });
    return button;
}

QPushButton* SettingsDialogShell::bindColor(SettingsRows* rows, const char* key, const QString& label, std::string& field) {
    auto* group = new QWidget();
    auto* layout = horizontal(group);
    auto* button = colorButton(key, field);
    auto* restore = new QPushButton(QStringLiteral("恢复默认"), group);
    const auto defaults = [this, key]() -> std::string {
        const std::string_view name(key);
        if (name == "capture_mask_color") return defaults_.capture_mask_color;
        if (name == "pin_lock_color") return defaults_.pin_lock_color;
        if (name == "pin_through_shadow_color") return defaults_.pin_through_shadow_color;
        if (name == "magnifier_grid_color") return defaults_.magnifier_grid_color;
        return defaults_.theme_color;
    }();
    const auto refresh = [restore, defaults, &field]() { restore->setEnabled(field != defaults); };
    refresh();
    connect(this, &SettingsDialogShell::settingsChanged, restore, refresh);
    syncUiCallbacks_.push_back(refresh);
    connect(restore, &QPushButton::clicked, this, [this, button, defaults, &field]() {
        field = defaults;
        button->setIcon(colorSwatch(QColor(QString::fromStdString(field))));
        button->setProperty("settingsValue", QColor(QString::fromStdString(field)));
        notifyFieldMutated();
    });
    layout->addWidget(button);
    layout->addWidget(restore);
    layout->addStretch();
    rows->addRow(label, group);
    return button;
}

void SettingsDialogShell::bindColorMode(SettingsRows* rows, const char* key, const QString& label, std::string& mode,
                                         const char* colorKey, std::string& color) {
    auto* widget = new QWidget();
    auto* row = horizontal(widget, 8);
    auto* theme = new QRadioButton(QStringLiteral("跟随主题"), widget);
    auto* custom = new QRadioButton(widget);
    custom->setAccessibleName(QStringLiteral("自定义颜色"));
    auto* button = colorButton(colorKey, color);
    row->addWidget(theme);
    row->addWidget(custom);
    row->addWidget(button);
    row->addStretch();
    const auto sync = [widget, theme, custom, button, &mode]() {
        widget->setProperty("settingsValue", QString::fromStdString(mode));
        theme->setChecked(mode == "auto");
        custom->setChecked(mode == "color");
        button->setEnabled(mode == "color");
    };
    sync();
    registerBoundWidget(key, widget, sync);
    connect(theme, &QRadioButton::clicked, this, [this, sync, &mode]() { mode = "auto"; sync(); notifyFieldMutated(); });
    connect(custom, &QRadioButton::clicked, this, [this, sync, &mode]() { mode = "color"; sync(); notifyFieldMutated(); });
    rows->addRow(label, widget);
}

void SettingsDialogShell::bindTrayIcon(SettingsRows* rows) {
    auto* widget = new QWidget();
    widget->setMaximumWidth(420);
    auto* row = horizontal(widget);
    auto* autoMode = new QRadioButton(QStringLiteral("自动"), widget);
    auto* source = new QRadioButton(QStringLiteral("彩色"), widget);
    source->setObjectName(QStringLiteral("trayColorPreview"));
    source->setIconSize(QSize(20, 20));
    auto* colorMode = new QRadioButton(QStringLiteral("纯色"), widget);
    auto* button = colorButton("tray_icon_color", data_.tray_icon_color);
    auto* hidden = new QRadioButton(QStringLiteral("隐藏"), widget);
    for (auto* item : std::array<QWidget*, 5>{autoMode, source, colorMode, button, hidden}) row->addWidget(item);
    row->addStretch();
    const auto sync = [this, widget, autoMode, source, colorMode, button, hidden]() {
        const auto& mode = data_.tray_icon_mode;
        widget->setProperty("settingsValue", QString::fromStdString(mode));
        autoMode->setChecked(mode == "auto");
        source->setChecked(mode == "src");
        colorMode->setChecked(mode == "color");
        hidden->setChecked(mode == "hide");
        button->setEnabled(mode == "color");
    };
    sync();
    registerBoundWidget("tray_icon_mode", widget, sync);
    const auto choose = [this, sync](const char* mode) {
        data_.tray_icon_mode = mode;
        sync();
        notifyFieldMutated();
    };
    connect(autoMode, &QRadioButton::clicked, this, [choose]() { choose("auto"); });
    connect(source, &QRadioButton::clicked, this, [choose]() { choose("src"); });
    connect(colorMode, &QRadioButton::clicked, this, [choose]() { choose("color"); });
    connect(hidden, &QRadioButton::clicked, this, [this, choose, sync]() {
        if (data_.tray_icon_mode == "hide") return;
        if (QMessageBox::warning(this, QStringLiteral("警告"),
                QStringLiteral("托盘图标是程序的主要入口，隐藏后将不便于打开配置、退出程序等操作。确定要隐藏托盘图标吗？\n\n"
                               "*隐藏后仍可通过贴图或桌面悬浮球右键菜单打开配置页面。"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) choose("hide");
        else sync();
    });
    rows->addRow(QStringLiteral("托盘图标"), widget);
}

}  // namespace pixelpin::ui
