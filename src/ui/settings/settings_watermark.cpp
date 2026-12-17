#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "ui/foundation/watermark.hpp"

#include <QPushButton>

namespace swooframe::ui {

void SettingsDialogShell::addWatermarkTemplate(SettingsRows* rows) {
    auto* button = new QPushButton();
    const auto sync = [this, button]() {
        auto text = watermarkTemplate(*settingsStore_).trimmed().replace(u'\n', QStringLiteral(" ↵ "));
        if (text.size() > 18) text = text.left(18) + QStringLiteral("…");
        button->setText(text.isEmpty() ? QStringLiteral("设置水印文字…") : QStringLiteral("编辑：%1").arg(text));
    };
    sync();
    rows->addRow(QStringLiteral("默认水印内容"), button);
    connect(button, &QPushButton::clicked, this, [this, sync]() {
        const auto text = editWatermarkText(this, glassEffect(), watermarkTemplate(*settingsStore_));
        if (!text) return;
        if (!saveWatermarkTemplate(*settingsStore_, *text)) {
            showStatus(QStringLiteral("默认水印内容保存失败。"));
            return;
        }
        sync();
        showStatus(QStringLiteral("默认水印内容已保存。"));
    });
}

}  // namespace swooframe::ui
