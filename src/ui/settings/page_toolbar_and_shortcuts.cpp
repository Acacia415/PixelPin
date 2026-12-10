#include "ui/settings/settings_dialog_shell.hpp"

#include <QColor>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/toolbar/toolbar_customizer_dialog.hpp"

namespace pixelpin::ui {

void SettingsDialogShell::buildPageToolbarAndShortcuts() {
    auto* page = addNavigationPage(QStringLiteral("工具栏与热键"));

    auto* tbCard = addSectionCard(page, QStringLiteral("截图主工具栏与标注按钮定制"));
    auto* funcEdit = bindString(tbCard, "capture_function_buttons", QStringLiteral("截图功能按钮序列"), data_.capture_function_buttons);
    auto* openCustomizerBtn = new QPushButton(QStringLiteral("可视化拖拽自定义截图工具栏..."));
    connect(openCustomizerBtn, &QPushButton::clicked, this, [this, funcEdit]() {
        ToolbarCustomizerDialog dlg(
            QString::fromStdString(data_.capture_function_buttons),
            this,
            QString::fromStdString(data_.glass_effect),
            QColor(QString::fromStdString(data_.theme_color)));
        connect(&dlg, &ToolbarCustomizerDialog::buttonsConfigChanged, this, [funcEdit](const QString& serialized) {
            funcEdit->setText(serialized);
        });
        dlg.exec();
    });
    tbCard->addRow(QStringLiteral("快速定制面板"), openCustomizerBtn);
    bindBool(tbCard, "capture_display_secondary_buttons", QStringLiteral("显示“更多功能”二级扩展按钮"), data_.capture_display_secondary_buttons);
    bindString(tbCard, "mark_toolbar_buttons", QStringLiteral("显示的矢量标注工具槽"), data_.mark_toolbar_buttons);

    auto* hkCard = addSectionCard(page, QStringLiteral("全局快捷键策略"));
    bindString(hkCard, "capture_hotkey", QStringLiteral("区域截图全局热键"), data_.capture_hotkey);
    bindString(hkCard, "pin_hotkey", QStringLiteral("剪贴板快速贴图热键"), data_.pin_hotkey);
    bindString(hkCard, "translate_hotkey", QStringLiteral("截图原地翻译热键"), data_.translate_hotkey);
    bindBool(hkCard, "shortcuts_disabled", QStringLiteral("临时停用全部全局快捷键 (托盘显示斜杠徽章)"), data_.shortcuts_disabled);
    bindBool(hkCard, "shortcuts_disable_fullscreen_game", QStringLiteral("全屏独占游戏运行时自动抑制全局快捷键"), data_.shortcuts_disable_fullscreen_game);
    bindBool(hkCard, "shortcuts_mix_keypad", QStringLiteral("数字小键盘与主键盘数字快捷键等同匹配"), data_.shortcuts_mix_keypad);
    bindBool(hkCard, "ignore_copy_macros", QStringLiteral("过滤第三方自动化工具注入的连续复制宏"), data_.ignore_copy_macros);

    auto* gmCard = addSectionCard(page, QStringLiteral("全局鼠标手势直达截图 (如 Win+左键拖拽)"));
    bindInt64(gmCard, "global_mouse_shot_and_pin", QStringLiteral("框选并立即贴图手势码"), data_.global_mouse_shot_and_pin);
    bindInt64(gmCard, "global_mouse_shot_and_copy", QStringLiteral("框选并立即复制手势码"), data_.global_mouse_shot_and_copy);
    bindInt64(gmCard, "global_mouse_shot_and_ocr", QStringLiteral("框选并文字识别手势码"), data_.global_mouse_shot_and_ocr);
    bindInt64(gmCard, "global_mouse_shot_and_quick_save", QStringLiteral("框选并快速保存手势码"), data_.global_mouse_shot_and_quick_save);
    bindInt64(gmCard, "global_mouse_shot_and_translate", QStringLiteral("框选并原地翻译手势码"), data_.global_mouse_shot_and_translate);
    bindInt64(gmCard, "global_mouse_shot_and_edit", QStringLiteral("框选并打开图像编辑手势码"), data_.global_mouse_shot_and_edit);
    bindInt64(gmCard, "global_mouse_shot_and_save", QStringLiteral("框选并另存为手势码"), data_.global_mouse_shot_and_save);
    bindBool(gmCard, "global_mouse_display_mask", QStringLiteral("全局鼠标拖拽框选时叠加暗部遮罩"), data_.global_mouse_display_mask);
    bindString(gmCard, "global_mouse_ignore_processes", QStringLiteral("禁用全局鼠标手势的进程名单"), data_.global_mouse_ignore_processes);

    page->addStretch(1);
}

}  // namespace pixelpin::ui
