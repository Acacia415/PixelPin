#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QComboBox>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "common/windows_display_config.hpp"

namespace swooframe::ui {
namespace {

bool hasHdrDisplay() {
#ifdef _WIN32
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) return false;
    for (const auto& path : activeDisplayPaths()) {
        if (advancedColorFlags(path.targetInfo) & 1) return true;
    }
#endif
    return false;
}

}  // namespace

void SettingsDialogShell::buildAppearance() {
    auto* page = addNavigationPage(QStringLiteral("外观"));
    auto* rows = addSectionCard(page, QStringLiteral("外观"));
    bindIntCombo(rows, "theme_mode", QStringLiteral("主题模式"), data_.theme_mode,
        {{QStringLiteral("浅色模式"), 0}, {QStringLiteral("深色模式"), 1}, {QStringLiteral("跟随系统"), 2}});
    bindThemeFont(rows);
    bindStrCombo(rows, "glass_effect", QStringLiteral("面板材质"), data_.glass_effect,
        {{QStringLiteral("毛玻璃"), "liquid"}, {QStringLiteral("纯色"), "solid"}});
    addHint(rows, QStringLiteral("默认采用浅色配色；可按需切换深色模式或跟随系统。"));
    bindColor(rows, "theme_color", QStringLiteral("主题颜色"), data_.theme_color);
    bindColor(rows, "capture_mask_color", QStringLiteral("截图未选中区域颜色"), data_.capture_mask_color);
    bindColor(rows, "pin_lock_color", QStringLiteral("锁定贴图颜色"), data_.pin_lock_color);
    bindColor(rows, "pin_through_shadow_color", QStringLiteral("鼠标穿透时的阴影颜色"), data_.pin_through_shadow_color);
    bindTrayIcon(rows);
    bindIntCombo(rows, "toolbar_icon_size", QStringLiteral("工具栏图标大小"), data_.toolbar_icon_size,
        {{QStringLiteral("小"), 0}, {QStringLiteral("中"), 1}, {QStringLiteral("大"), 2}});
    bindIntCombo(rows, "color_dialog_style", QStringLiteral("颜色对话框样式"), data_.color_dialog_style,
        {{QStringLiteral("经典"), 0}, {QStringLiteral("现代"), 1}});
    bindIntCombo(rows, "save_dialog_style", QStringLiteral("保存对话框样式"), data_.save_dialog_style,
        {{QStringLiteral("经典"), 0}, {QStringLiteral("现代"), 1}});

    rows = addSectionCard(page, QStringLiteral("截图"));
    bindInt(rows, "capture_border_width", QStringLiteral("选区边框宽度"), data_.capture_border_width, 0, 20);
    bindColorMode(rows, "capture_border_color_mode", QStringLiteral("选区边框颜色"), data_.capture_border_color_mode, "capture_border_color", data_.capture_border_color);
    bindIntCombo(rows, "capture_anchor_display", QStringLiteral("锚点显示"), data_.capture_anchor_display,
        {{QStringLiteral("禁用"), 0}, {QStringLiteral("显示四个方向"), 1}, {QStringLiteral("显示八个方向"), 2}});
    bindBool(rows, "capture_switch_animation", QStringLiteral("显示选区框切换动画"), data_.capture_switch_animation);
}

void SettingsDialogShell::buildCapture() {
    auto* page = addNavigationPage(QStringLiteral("截图"));
    auto* rows = addSectionCard(page, QStringLiteral("选区与信息栏"));
    bindIntCombo(rows, "element_detection", QStringLiteral("智能选区"), data_.element_detection,
        {{QStringLiteral("不探测"), 0}, {QStringLiteral("仅窗口"), 1}, {QStringLiteral("探测界面元素"), 2}});
    bindInt(rows, "capture_detection_padding", QStringLiteral("元素探测边距"), data_.capture_detection_padding, -50, 999);
    bindBool(rows, "capture_auto_expand", QStringLiteral("在选区外点击时自动扩展选区"), data_.capture_auto_expand);
    bindBool(rows, "capture_confirm_close_by_key", QStringLiteral("按键关闭截图时需确认"), data_.capture_confirm_close_by_key);
    bindStrCombo(rows, "information_unit", QStringLiteral("尺寸单位"), data_.information_unit,
        {{QStringLiteral("物理像素 px"), "px"}, {QStringLiteral("屏幕缩放后 dp"), "dp"}});
    bindBool(rows, "information_show_position", QStringLiteral("显示位置"), data_.information_show_position, QStringLiteral("信息栏"));
    bindBool(rows, "information_show_unit", QStringLiteral("显示单位"), data_.information_show_unit, QStringLiteral(""));
    bindIntCombo(rows, "capture_auxiliary_timing", QStringLiteral("显示辅助线"), data_.capture_auxiliary_timing,
        {{QStringLiteral("不显示"), 0}, {QStringLiteral("按 Alt 显示"), 1}, {QStringLiteral("始终显示"), 2}});
    bindFlags(rows, "capture_auxiliary_lines", QStringLiteral("辅助线"), data_.capture_auxiliary_lines,
        {{QStringLiteral("鼠标指示线"), 1}, {QStringLiteral("选区中心线"), 2}, {QStringLiteral("选区边界线"), 4}, {QStringLiteral("放大镜"), 8}, {QStringLiteral("三分法网格"), 16}});
    bindBool(rows, "capture_show_info", QStringLiteral("显示信息栏"), data_.capture_show_info);
    bindBool(rows, "capture_show_magnifier", QStringLiteral("显示放大镜"), data_.capture_show_magnifier);
    bindBool(rows, "capture_shortcut_tips", QStringLiteral("显示快捷键提示"), data_.capture_shortcut_tips);
    bindIntCombo(rows, "capture_qrcode_detect", QStringLiteral("二维码识别模式"), data_.capture_qrcode_detect,
        {{QStringLiteral("完全禁用"), 0}, {QStringLiteral("手动启用"), 1}, {QStringLiteral("自动启用"), 2}, {QStringLiteral("直接显示内容"), 3}});
    bindInt(rows, "capture_history_screenshots_limit", QStringLiteral("历史截图数量"), data_.capture_history_screenshots_limit, 0, 99999);
    bindInt(rows, "capture_history_areas_limit", QStringLiteral("历史截图区域数量"), data_.capture_history_areas_limit, 0, 99999);
    bindBool(rows, "capture_pin_copy", QStringLiteral("贴图时同时复制到剪贴板"), data_.capture_pin_copy);
    bindBool(rows, "capture_paste_after_copy", QStringLiteral("复制截图后粘贴到输入焦点"), data_.capture_paste_after_copy);
    bindIntCombo(rows, "capture_zoom_out_on_copy", QStringLiteral("高分屏下复制图像缩放到"), data_.capture_zoom_out_on_copy,
        {{QStringLiteral("不缩小"), 0}, {QStringLiteral("缩小到 100%"), 100}, {QStringLiteral("缩小到 150%"), 150}, {QStringLiteral("缩小到 200%"), 200}, {QStringLiteral("缩小到 250%"), 250}, {QStringLiteral("缩小到 300%"), 300}});
    bindIntCombo(rows, "capture_screenshot_mode", QStringLiteral("截图模式"), data_.capture_screenshot_mode,
        {{QStringLiteral("高兼容性"), 0}, {QStringLiteral("高性能 (Beta)"), 1}, {QStringLiteral("自动"), 2}});
    auto* hdrFilter = bindIntCombo(rows, "capture_hdr_filter", QStringLiteral("HDR 截图滤镜"), data_.capture_hdr_filter,
        {{QStringLiteral("标准"), 2}, {QStringLiteral("视频"), 3}});
    SettingsRows::setRowVisible(hdrFilter, hasHdrDisplay());
    bindFlags(rows, "capture_sound_timing", QStringLiteral("音效播放时机"), data_.capture_sound_timing,
        {{QStringLiteral("开始截图时"), 1}, {QStringLiteral("贴图时"), 2}, {QStringLiteral("复制截图时"), 16}, {QStringLiteral("保存成功时"), 4}, {QStringLiteral("快速保存时"), 8}});
    bindFlags(rows, "capture_wheel_functions", QStringLiteral("滚轮功能"), data_.capture_wheel_functions,
        {{QStringLiteral("切换智能选区层级"), 1}, {QStringLiteral("调整选区大小"), 2}}, false);
    bindIntCombo(rows, "capture_double_action", QStringLiteral("左键双击动作"), data_.capture_double_action,
        {{QStringLiteral("无动作"), 16}, {QStringLiteral("复制"), 1}, {QStringLiteral("快速保存"), 7}, {QStringLiteral("保存"), 6}, {QStringLiteral("贴图"), 2}, {QStringLiteral("识别并复制"), 5}, {QStringLiteral("关闭"), 9}});
    bindIntCombo(rows, "capture_middle_action", QStringLiteral("中键点击动作"), data_.capture_middle_action,
        {{QStringLiteral("无动作"), 16}, {QStringLiteral("复制"), 1}, {QStringLiteral("快速保存"), 7}, {QStringLiteral("保存"), 6}, {QStringLiteral("贴图"), 2}, {QStringLiteral("识别并复制"), 5}, {QStringLiteral("关闭"), 9}});
    addCaptureButtonsRow(rows);
    bindBool(rows, "capture_display_secondary_buttons", QStringLiteral("显示二级按钮区域"), data_.capture_display_secondary_buttons);

    rows = addSectionCard(page, QStringLiteral("放大镜"));
    bindFlags(rows, "magnifier_content", QStringLiteral("放大内容"), data_.magnifier_content,
        {{QStringLiteral("网格线"), 1}, {QStringLiteral("十字线"), 2}, {QStringLiteral("中心线"), 4}, {QStringLiteral("选区边框"), 8}, {QStringLiteral("选区锚点"), 16}, {QStringLiteral("标注内容"), 32}, {QStringLiteral("标注控制线"), 64}, {QStringLiteral("鼠标坐标"), 128}});
    bindInt(rows, "magnifier_power", QStringLiteral("放大倍率"), data_.magnifier_power, 1, 100);
    bindBool(rows, "magnifier_shortcut_tips", QStringLiteral("显示放大镜快捷提示"), data_.magnifier_shortcut_tips);
    bindColor(rows, "magnifier_grid_color", QStringLiteral("网格线颜色"), data_.magnifier_grid_color);
    bindBool(rows, "magnifier_smooth_zoom", QStringLiteral("平滑放大画面"), data_.magnifier_smooth_zoom);
    addMagnifierFormatsRow(rows);
    bindStrCombo(rows, "magnifier_color_format", QStringLiteral("当前取色格式"), data_.magnifier_color_format,
        {{QStringLiteral("RGB"), "RGB"}, {QStringLiteral("BGR"), "BGR"}, {QStringLiteral("HEX"), "HEX"}, {QStringLiteral("#HEX"), "#HEX"}, {QStringLiteral("HSV"), "HSV"}, {QStringLiteral("HSL"), "HSL"}});
    bindBool(rows, "magnifier_relative_coords", QStringLiteral("使用相对坐标"), data_.magnifier_relative_coords, QStringLiteral("坐标"));

    rows = addSectionCard(page, QStringLiteral("多边形截图"));
    bindInt(rows, "capture_polygon_corner_radius", QStringLiteral("多边形圆角半径"), data_.capture_polygon_corner_radius, 0, 10);

    rows = addSectionCard(page, QStringLiteral("长截图"));
    bindIntCombo(rows, "long_shot_init_action", QStringLiteral("进入长截图后"), data_.long_shot_init_action,
        {{QStringLiteral("不自动开始截图"), 0}, {QStringLiteral("显示开始/停止按钮"), 3}, {QStringLiteral("纵向长截图"), 1}, {QStringLiteral("横向长截图"), 2}});
    bindBool(rows, "long_shot_auto_crop", QStringLiteral("滚动方向改变时自动裁剪"), data_.long_shot_auto_crop);
    bindBool(rows, "long_shot_respond_shortcuts", QStringLiteral("响应快捷键"), data_.long_shot_respond_shortcuts);

    rows = addSectionCard(page, QStringLiteral("动态截图"));
    bindBool(rows, "record_exit_after_encode", QStringLiteral("编码完成后退出录屏"), data_.record_exit_after_encode);
    bindIntCombo(rows, "record_toolbar_display_mode", QStringLiteral("录制时工具栏显示模式"), data_.record_toolbar_display_mode,
        {{QStringLiteral("每次询问"), 0}, {QStringLiteral("始终显示"), 1}, {QStringLiteral("在录制画面中隐藏"), 2}});
    bindIntCombo(rows, "record_fps", QStringLiteral("默认录制帧率"), data_.record_fps,
        {{QStringLiteral("15 FPS"), 15}, {QStringLiteral("24 FPS"), 24}, {QStringLiteral("30 FPS"), 30}, {QStringLiteral("60 FPS"), 60}});
    bindStrCombo(rows, "record_format", QStringLiteral("默认导出格式"), data_.record_format,
        {{QStringLiteral("MP4 视频"), "mp4"}, {QStringLiteral("GIF 动图"), "gif"}, {QStringLiteral("WebP 动图"), "webp"}});
    bindBool(rows, "record_show_key_mouse", QStringLiteral("默认显示按键与鼠标点击"), data_.record_show_key_mouse);
    bindBool(rows, "record_smooth_mouse_track", QStringLiteral("平滑鼠标轨迹"), data_.record_smooth_mouse_track);
    bindBool(rows, "record_simplify_mouse_animation", QStringLiteral("简化鼠标点击动画"), data_.record_simplify_mouse_animation);
    bindInt(rows, "record_keyboard_max_history", QStringLiteral("按键历史记录条数"), data_.record_keyboard_max_history, 1, 10);
    bindInt(rows, "record_keyboard_keep_time", QStringLiteral("按键显示停留时间（秒）"), data_.record_keyboard_keep_time, 1, 10);
    bindInt(rows, "record_keyboard_max_continue_char", QStringLiteral("连续字符键最大合并数"), data_.record_keyboard_max_continue_char, 1, 50);
}

}  // namespace swooframe::ui
