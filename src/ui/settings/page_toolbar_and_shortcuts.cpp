#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace pixelpin::ui {

void SettingsDialogShell::buildShortcuts() {
    auto* page = addNavigationPage(QStringLiteral("快捷键/动作"));
    auto* rows = addSectionCard(page, QStringLiteral("全局快捷键"));
    bindHotkey(rows, "capture_hotkey", QStringLiteral("截图"), data_.capture_hotkey, defaults_.capture_hotkey);
    bindHotkey(rows, "pin_hotkey", QStringLiteral("贴图"), data_.pin_hotkey, defaults_.pin_hotkey);
    bindHotkey(rows, "translate_hotkey", QStringLiteral("截图翻译"), data_.translate_hotkey, defaults_.translate_hotkey);
    bindBool(rows, "shortcuts_disabled", QStringLiteral("暂时禁用全局快捷键"), data_.shortcuts_disabled);
    addGlobalActionsEditor(rows);
    bindBool(rows, "shortcuts_disable_fullscreen_game", QStringLiteral("全屏游戏时禁用快捷键"), data_.shortcuts_disable_fullscreen_game);
    addHint(rows, QStringLiteral("翻译快捷键留空时不注册。Esc 仅在本软件截图窗口内取消，不占用其他应用的 Esc。"));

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
    bindString(rows, "global_mouse_ignore_processes", QStringLiteral("忽略进程列表"), data_.global_mouse_ignore_processes);
}

}  // namespace pixelpin::ui
