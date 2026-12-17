#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "custom_shortcut_actions.hpp"
#include "swooframe/contracts/global_shortcuts.hpp"
#include <QMessageBox>

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace swooframe::ui {

void SettingsDialogShell::buildShortcuts() {
    auto* page = addNavigationPage(QStringLiteral("快捷键/动作"));
    auto* rows = addSectionCard(page, QStringLiteral("全局快捷键"));
    for (const auto& spec : contracts::globalShortcuts)
        bindHotkey(rows, spec.field, QString::fromUtf8(spec.label), data_.*spec.key, defaults_.*spec.key);
    auto* clear = new QPushButton(QStringLiteral("清除所有快捷键"));
    clear->setObjectName(QStringLiteral("clearAllGlobalShortcuts"));
    connect(clear, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("清除所有快捷键"),
                QStringLiteral("清除全部全局快捷键？已添加的动作和托盘菜单会保留。"),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
        auto candidate = data_;
        for (const auto& spec : contracts::globalShortcuts) (candidate.*spec.key).clear();
        auto actions = readCustomActions(settingsStore_->shortcutPreferences().globalActions);
        for (int i = 0; i < actions.size(); ++i) {
            auto action = actions.at(i).toObject();
            action.insert("shortcut", QString{});
            actions.replace(i, action);
        }
        applyGlobalShortcuts(candidate, actions);
    });
    rows->addRow(clear);
    auto* restore = new QPushButton(QStringLiteral("还原全局快捷键"));
    restore->setObjectName(QStringLiteral("restoreAllGlobalShortcuts"));
    connect(restore, &QPushButton::clicked, this, [this] {
        auto candidate = data_;
        QStringList occupied;
        const auto actions = readCustomActions(settingsStore_->shortcutPreferences().globalActions);
        for (const auto& spec : contracts::globalShortcuts) {
            auto& key = candidate.*spec.key;
            key = defaults_.*spec.key;
            if (key.empty()) continue;
            for (const auto& entry : actions) {
                const auto action = entry.toObject();
                const auto chord = action.value("shortcut").toString();
                if (action.value("enabled").toBool(true) &&
                    QKeySequence::fromString(chord) == QKeySequence::fromString(QString::fromStdString(key))) {
                    occupied.append(chord);
                    key.clear();
                    break;
                }
            }
        }
        auto message = QStringLiteral("将全局快捷键还原为默认值，保留自定义动作及其绑定。");
        if (!occupied.isEmpty()) message += QStringLiteral("\n自定义动作已占用 %1，对应默认键将留空。").arg(occupied.join("、"));
        if (QMessageBox::question(this, QStringLiteral("还原全局快捷键"), message,
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            applyGlobalShortcuts(candidate, actions);
    });
    rows->addRow(restore);
    bindBool(rows, "shortcuts_disabled", QStringLiteral("暂时禁用全局快捷键"), data_.shortcuts_disabled);
    addGlobalActionsEditor(rows);
    bindBool(rows, "shortcuts_disable_fullscreen_game", QStringLiteral("全屏游戏时禁用快捷键"), data_.shortcuts_disable_fullscreen_game);
    bindShortcutExclusions(rows);
    addHint(rows, QStringLiteral("点击输入框后按下组合键，点击右侧清除图标可解除绑定。Esc 取消全局快捷键录入。"));

    rows = addSectionCard(page, QStringLiteral("内置快捷键"));
    addBuiltinShortcutsEditor(rows);
    bindBool(rows, "shortcuts_mix_keypad", QStringLiteral("混用小键盘与主键盘"), data_.shortcuts_mix_keypad);
}

void SettingsDialogShell::buildMouse() {
    auto* page = addNavigationPage(QStringLiteral("鼠标"));
    const IntChoiceList clicks = {{QStringLiteral("无"), 0}, {QStringLiteral("左键单击"), 1}, {QStringLiteral("左键双击"), 2}, {QStringLiteral("右键单击"), 4}, {QStringLiteral("右键双击"), 8}, {QStringLiteral("中键单击"), 16}, {QStringLiteral("中键双击"), 32}, {QStringLiteral("侧键后退单击"), 1024}, {QStringLiteral("侧键后退双击"), 2048}, {QStringLiteral("侧键前进单击"), 8192}, {QStringLiteral("侧键前进双击"), 16384}};
    const IntChoiceList drags = {{QStringLiteral("无"), 0}, {QStringLiteral("左键拖拽"), 128}, {QStringLiteral("右键拖拽"), 256}, {QStringLiteral("中键拖拽"), 512}, {QStringLiteral("侧键后退拖拽"), 4096}, {QStringLiteral("侧键前进拖拽"), 32768}};
    const IntChoiceList wheel = {{QStringLiteral("无"), 0}, {QStringLiteral("滚轮"), 64}};
    auto* rows = addSectionCard(page, QStringLiteral("贴图"));
    bindMouse(rows, "pin_mouse_scale", QStringLiteral("缩放"), data_.pin_mouse_scale, wheel, false);
    bindMouse(rows, "pin_mouse_scale_fine", QStringLiteral("微调缩放"), data_.pin_mouse_scale_fine, wheel, false);
    bindMouse(rows, "pin_mouse_opacity", QStringLiteral("调整透明度"), data_.pin_mouse_opacity, wheel, false);
    bindMouse(rows, "pin_mouse_close", QStringLiteral("关闭"), data_.pin_mouse_close, clicks, false);
    bindMouse(rows, "pin_mouse_copy_and_close", QStringLiteral("复制内容并关闭"), data_.pin_mouse_copy_and_close, clicks, false);
    bindMouse(rows, "pin_mouse_destroy", QStringLiteral("销毁"), data_.pin_mouse_destroy, clicks, false);
    bindMouse(rows, "pin_mouse_reset", QStringLiteral("复位"), data_.pin_mouse_reset, clicks, false);
    bindMouse(rows, "pin_select_roi_region", QStringLiteral("选择缩略图区域"), data_.pin_select_roi_region, drags, false);
    bindMouse(rows, "pin_mouse_roi", QStringLiteral("缩略图"), data_.pin_mouse_roi, clicks, false);
    bindMouse(rows, "pin_move_roi_region", QStringLiteral("移动缩略图区域"), data_.pin_move_roi_region, drags, false);
    bindMouse(rows, "pin_mouse_copy", QStringLiteral("复制内容"), data_.pin_mouse_copy, clicks, false);
    bindMouse(rows, "pin_mouse_copy_text", QStringLiteral("复制文字"), data_.pin_mouse_copy_text, clicks, false);
    bindMouse(rows, "pin_mouse_menu", QStringLiteral("菜单"), data_.pin_mouse_menu, clicks, false);
    bindMouse(rows, "pin_mouse_mark_bar", QStringLiteral("标注工具栏"), data_.pin_mouse_mark_bar, clicks, false);
    bindMouse(rows, "pin_mouse_adjust", QStringLiteral("调整"), data_.pin_mouse_adjust, drags, false);
    bindMouse(rows, "pin_mouse_adjust_ignore_ocr", QStringLiteral("忽略文字识别调整"), data_.pin_mouse_adjust_ignore_ocr, drags, false);
    bindMouse(rows, "pin_mouse_drag_content", QStringLiteral("拖出内容"), data_.pin_mouse_drag_content, drags, false);
    bindMouse(rows, "pin_mouse_multi_select", QStringLiteral("多选贴图"), data_.pin_mouse_multi_select, clicks, false);

    rows = addSectionCard(page, QStringLiteral("全局鼠标"));
    bindMouse(rows, "global_mouse_shot_and_pin", QStringLiteral("截图并贴图"), data_.global_mouse_shot_and_pin, drags, true);
    bindMouse(rows, "global_mouse_shot_and_copy", QStringLiteral("截图并复制"), data_.global_mouse_shot_and_copy, drags, true);
    bindMouse(rows, "global_mouse_shot_and_ocr", QStringLiteral("截图并复制文字"), data_.global_mouse_shot_and_ocr, drags, true);
    bindMouse(rows, "global_mouse_shot_and_quick_save", QStringLiteral("截图并快速保存"), data_.global_mouse_shot_and_quick_save, drags, true);
    bindMouse(rows, "global_mouse_shot_and_translate", QStringLiteral("截图并翻译"), data_.global_mouse_shot_and_translate, drags, true);
    bindMouse(rows, "global_mouse_shot_and_edit", QStringLiteral("截图并编辑"), data_.global_mouse_shot_and_edit, drags, true);
    bindMouse(rows, "global_mouse_shot_and_save", QStringLiteral("截图并保存"), data_.global_mouse_shot_and_save, drags, true);
    bindBool(rows, "global_mouse_display_mask", QStringLiteral("使用全局鼠标截图时显示遮罩"), data_.global_mouse_display_mask);
    bindIgnoredProcesses(rows);
}

}  // namespace swooframe::ui
