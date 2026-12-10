#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

void SettingsDialogShell::openDesktopOptions() {
    GlassDialog dialog(isVisible() ? this : nullptr, QString::fromStdString(data_.glass_effect),
                       QColor(QString::fromStdString(data_.theme_color)), resolveEffectiveDarkMode(data_.theme_mode));
    dialog.setWindowTitle(QStringLiteral("桌面工具栏选项"));
    dialog.resize(520, 460);
    auto* layout = new QVBoxLayout(&dialog);
    auto* card = new GlassCard(&dialog, glassEffect(), resolveEffectiveDarkMode(data_.theme_mode));
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(0, 0, 0, 0);
    auto* rows = new SettingsRows(card, true);
    cardLayout->addWidget(rows);
    layout->addWidget(card);

    auto* opacity = new QSpinBox(rows);
    opacity->setRange(1, 100);
    opacity->setSuffix(QStringLiteral(" %"));
    opacity->setValue(data_.desktop_idle_opacity);
    rows->addRow(QStringLiteral("悬浮球待机透明度"), opacity);
    const auto line = [rows](const QString& label, const std::string& value) {
        auto* field = new QLineEdit(QString::fromStdString(value), rows);
        rows->addRow(label, field);
        return field;
    };
    auto* primary = line(QStringLiteral("始终显示"), data_.desktop_always_show);
    auto* more = line(QStringLiteral("更多"), data_.desktop_more);
    auto* hidden = line(QStringLiteral("隐藏"), data_.desktop_always_hide);
    const auto checkbox = [rows](const QString& label, bool initial) {
        auto* field = new SettingsCheckBox(label, rows);
        field->setChecked(initial);
        rows->addRow(field);
        return field;
    };
    auto* fullscreen = checkbox(QStringLiteral("全屏时自动隐藏"), data_.desktop_hide_fullscreen);
    auto* capture = checkbox(QStringLiteral("截图时自动隐藏"), data_.desktop_hide_screenshot);
    auto* ignored = line(QStringLiteral("自动隐藏进程"), data_.desktop_hide_processes);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog, [&]() {
        opacity->setValue(defaults_.desktop_idle_opacity);
        primary->setText(QString::fromStdString(defaults_.desktop_always_show));
        more->setText(QString::fromStdString(defaults_.desktop_more));
        hidden->setText(QString::fromStdString(defaults_.desktop_always_hide));
        fullscreen->setChecked(defaults_.desktop_hide_fullscreen);
        capture->setChecked(defaults_.desktop_hide_screenshot);
        ignored->setText(QString::fromStdString(defaults_.desktop_hide_processes));
    });
    if (dialog.exec() != QDialog::Accepted) return;
    data_.desktop_idle_opacity = opacity->value();
    data_.desktop_always_show = primary->text().trimmed().toStdString();
    data_.desktop_more = more->text().trimmed().toStdString();
    data_.desktop_always_hide = hidden->text().trimmed().toStdString();
    data_.desktop_hide_fullscreen = fullscreen->isChecked();
    data_.desktop_hide_screenshot = capture->isChecked();
    data_.desktop_hide_processes = ignored->text().trimmed().toStdString();
    notifyFieldMutated();
}

}  // namespace pixelpin::ui
