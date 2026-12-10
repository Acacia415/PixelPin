#include "ui/settings/settings_dialog_shell.hpp"

#include <QVBoxLayout>

namespace pixelpin::ui {

void SettingsDialogShell::buildPagePinAndMark() {
    auto* page = addNavigationPage(QStringLiteral("贴图与标注"));

    auto* pinCard = addSectionCard(page, QStringLiteral("置顶贴图行为与视觉外观"));
    bindBool(pinCard, "pin_default_topmost", QStringLiteral("新贴图默认保持窗口置顶"), data_.pin_default_topmost);
    bindBool(pinCard, "pin_show_taskbar_when_unpinned", QStringLiteral("取消置顶后在系统任务栏显示"), data_.pin_show_taskbar_when_unpinned);
    bindBool(pinCard, "pin_restore_on_startup", QStringLiteral("软件启动时自动恢复上次未关闭贴图"), data_.pin_restore_on_startup);
    bindBool(pinCard, "pin_default_text_selectable", QStringLiteral("贴图默认开启静默 OCR 直接拖拽划词"), data_.pin_default_text_selectable);
    bindBool(pinCard, "pin_text_selectable_in_thumbnail", QStringLiteral("缩略小签模式下允许划词"), data_.pin_text_selectable_in_thumbnail);
    bindBool(pinCard, "pin_ensure_displayed", QStringLiteral("确保贴图至少保留可见边缘在屏幕内"), data_.pin_ensure_displayed);
    bindBool(pinCard, "pin_hide_on_shake", QStringLiteral("晃动贴图手势快速收纳"), data_.pin_hide_on_shake);
    bindBool(pinCard, "pin_keep_hidden_on_new", QStringLiteral("新建贴图时保持已隐藏贴图组状态"), data_.pin_keep_hidden_on_new);
    bindBool(pinCard, "pin_wheel_zoom_in_thumbnail", QStringLiteral("缩略小签内滚轮缩放局部 ROI"), data_.pin_wheel_zoom_in_thumbnail);
    bindBool(pinCard, "pin_border_resize", QStringLiteral("允许拖拽贴图边缘缩放尺寸"), data_.pin_border_resize);
    bindBool(pinCard, "pin_show_shadow", QStringLiteral("显示圆角阴影边框"), data_.pin_show_shadow);
    bindBool(pinCard, "pin_show_lock_tips", QStringLiteral("锁定时点击弹出解锁提示"), data_.pin_show_lock_tips);
    bindBool(pinCard, "pin_show_menu_shortcut", QStringLiteral("贴图右键菜单显示快捷键提示"), data_.pin_show_menu_shortcut);
    bindBool(pinCard, "pin_through_toolbar", QStringLiteral("鼠标穿透时显示顶部穿透悬浮控制条"), data_.pin_through_toolbar);
    bindBool(pinCard, "pin_export_original", QStringLiteral("复制/保存贴图时仅导出无标注原图"), data_.pin_export_original);
    bindBool(pinCard, "pin_auto_shrink", QStringLiteral("超大图像贴出时自动按屏幕 80% 适配缩放"), data_.pin_auto_shrink);
    bindBool(pinCard, "pin_hide_original_window", QStringLiteral("动态窗口贴图激活时隐藏源窗口"), data_.pin_hide_original_window);

    bindInt(pinCard, "pin_default_opacity", QStringLiteral("贴图初始不透明度 (%)"), data_.pin_default_opacity, 10, 100);
    bindInt(pinCard, "pin_through_opacity", QStringLiteral("鼠标穿透最大不透明度 (%)"), data_.pin_through_opacity, 10, 100);
    bindColor(pinCard, "pin_lock_color", QStringLiteral("锁定态边框高亮色"), data_.pin_lock_color);
    bindColor(pinCard, "pin_through_shadow_color", QStringLiteral("鼠标穿透态阴影色调"), data_.pin_through_shadow_color);
    bindInt(pinCard, "pin_supported_types", QStringLiteral("剪贴板贴图支持的数据类型掩码"), data_.pin_supported_types, 1, 63);
    bindInt(pinCard, "pin_restore_order", QStringLiteral("历史贴图恢复顺序"), data_.pin_restore_order, 0, 2);
    bindInt(pinCard, "pin_history_limit", QStringLiteral("已关闭贴图归档上限"), data_.pin_history_limit, 0, 1000);
    bindIntCombo(pinCard, "pin_position", QStringLiteral("新贴图弹出位置"), data_.pin_position,
                 {{QStringLiteral("原选区位置"), 0}, {QStringLiteral("跟随鼠标中心"), 1}, {QStringLiteral("主屏幕居中"), 2}});
    bindInt(pinCard, "pin_repeat_action", QStringLiteral("重复贴图提醒动作"), data_.pin_repeat_action, 0, 2);
    bindInt(pinCard, "pin_replace_action", QStringLiteral("粘贴替换贴图动作"), data_.pin_replace_action, 0, 2);
    bindInt(pinCard, "pin_title_position", QStringLiteral("贴图标题栏方位"), data_.pin_title_position, 0, 2);
    bindInt(pinCard, "pin_thumbnail_zoom_mode", QStringLiteral("缩略小签缩放基准"), data_.pin_thumbnail_zoom_mode, 0, 2);
    bindInt(pinCard, "pin_wheel_step", QStringLiteral("滚轮常规缩放步进 (%)"), data_.pin_wheel_step, 1, 50);
    bindInt(pinCard, "pin_wheel_fine_step", QStringLiteral("Alt+滚轮微调步进 (%)"), data_.pin_wheel_fine_step, 1, 20);
    bindInt(pinCard, "pin_wheel_opacity_step", QStringLiteral("Ctrl+滚轮透明度步进 (%)"), data_.pin_wheel_opacity_step, 1, 25);
    bindInt(pinCard, "pin_wheel_scale_mode", QStringLiteral("滚轮缩放锚点模式"), data_.pin_wheel_scale_mode, 0, 3);
    bindInt(pinCard, "pin_mid_button_scale_mode", QStringLiteral("中键重置缩放模式"), data_.pin_mid_button_scale_mode, 0, 2);
    bindInt(pinCard, "pin_lock_type", QStringLiteral("锁定防护项掩码"), data_.pin_lock_type, 0, 31);
    bindInt(pinCard, "pin_confirmation_flags", QStringLiteral("关闭/销毁确认掩码"), data_.pin_confirmation_flags, 0, 31);

    auto* pinMouse = addSectionCard(page, QStringLiteral("贴图鼠标手势编码绑定"));
    bindInt64(pinMouse, "pin_mouse_scale", QStringLiteral("常规缩放手势码"), data_.pin_mouse_scale);
    bindInt64(pinMouse, "pin_mouse_scale_fine", QStringLiteral("精细缩放手势码"), data_.pin_mouse_scale_fine);
    bindInt64(pinMouse, "pin_mouse_opacity", QStringLiteral("调节透明度手势码"), data_.pin_mouse_opacity);
    bindInt64(pinMouse, "pin_mouse_close", QStringLiteral("关闭贴图手势码"), data_.pin_mouse_close);
    bindInt64(pinMouse, "pin_mouse_copy_and_close", QStringLiteral("复制并关闭手势码"), data_.pin_mouse_copy_and_close);
    bindInt64(pinMouse, "pin_mouse_destroy", QStringLiteral("彻底销毁手势码"), data_.pin_mouse_destroy);
    bindInt64(pinMouse, "pin_mouse_reset", QStringLiteral("重置 100% 手势码"), data_.pin_mouse_reset);
    bindInt64(pinMouse, "pin_select_roi_region", QStringLiteral("框选缩略 ROI 手势码"), data_.pin_select_roi_region);
    bindInt64(pinMouse, "pin_mouse_roi", QStringLiteral("切换缩略小签手势码"), data_.pin_mouse_roi);
    bindInt64(pinMouse, "pin_move_roi_region", QStringLiteral("平移缩略 ROI 手势码"), data_.pin_move_roi_region);
    bindInt64(pinMouse, "pin_mouse_copy", QStringLiteral("复制贴图图像手势码"), data_.pin_mouse_copy);
    bindInt64(pinMouse, "pin_mouse_copy_text", QStringLiteral("复制识别文字手势码"), data_.pin_mouse_copy_text);
    bindInt64(pinMouse, "pin_mouse_menu", QStringLiteral("弹出右键菜单手势码"), data_.pin_mouse_menu);
    bindInt64(pinMouse, "pin_mouse_adjust", QStringLiteral("拖拽移动贴图手势码"), data_.pin_mouse_adjust);
    bindInt64(pinMouse, "pin_mouse_adjust_ignore_ocr", QStringLiteral("忽略文字强行拖移手势码"), data_.pin_mouse_adjust_ignore_ocr);
    bindInt64(pinMouse, "pin_mouse_mark_bar", QStringLiteral("开关贴图标注栏手势码"), data_.pin_mouse_mark_bar);
    bindInt64(pinMouse, "pin_mouse_drag_content", QStringLiteral("拖出图像内容到外部应用手势码"), data_.pin_mouse_drag_content);
    bindInt64(pinMouse, "pin_mouse_multi_select", QStringLiteral("多选贴图手势码"), data_.pin_mouse_multi_select);

    auto* mark = addSectionCard(page, QStringLiteral("矢量标注与递增序号"));
    bindIntCombo(mark, "mark_secondary_editing", QStringLiteral("已绘标注二次编辑"), data_.mark_secondary_editing,
                 {{QStringLiteral("关闭"), 0}, {QStringLiteral("无工具或按住 Alt 命中编辑"), 1}, {QStringLiteral("始终优先命中编辑"), 2}});
    bindBool(mark, "mark_same_color_for_all", QStringLiteral("所有标注工具共享当前选中颜色"), data_.mark_same_color_for_all);
    bindBool(mark, "mark_remember_last_tool_screenshot", QStringLiteral("新截图自动激活上次标注工具"), data_.mark_remember_last_tool_screenshot);
    bindBool(mark, "mark_remember_last_tool_pin", QStringLiteral("新贴图自动激活上次标注工具"), data_.mark_remember_last_tool_pin);
    bindBool(mark, "mark_limit_to_selection", QStringLiteral("标注笔迹严格裁剪在选区边界内"), data_.mark_limit_to_selection);
    bindBool(mark, "mark_disable_wheel_adjust", QStringLiteral("禁用滚轮快速调节线宽与字号"), data_.mark_disable_wheel_adjust);
    bindBool(mark, "mark_remember_toolbar_selection", QStringLiteral("记住各工具子模式与线宽状态"), data_.mark_remember_toolbar_selection);

    bindBool(mark, "serial_auto_update_on_delete", QStringLiteral("删除序号图元后自动重排后续编号"), data_.serial_auto_update_on_delete);
    bindBool(mark, "serial_start_from_zero", QStringLiteral("递增序号从 0 开始计数"), data_.serial_start_from_zero);
    bindBool(mark, "serial_global_counting", QStringLiteral("跨会话保持全局序号递增"), data_.serial_global_counting);
    bindStrCombo(mark, "serial_outline_color_mode", QStringLiteral("序号描边颜色模式"), data_.serial_outline_color_mode,
                 {{QStringLiteral("自动反差白/黑"), "auto"}, {QStringLiteral("自定义颜色"), "custom"}});
    bindColor(mark, "serial_outline_color", QStringLiteral("自定义序号描边色"), data_.serial_outline_color);
    bindInt(mark, "serial_text_size_level", QStringLiteral("序号字号档位"), data_.serial_text_size_level, 0, 2);
    bindInt(mark, "serial_arrow_size_level", QStringLiteral("序号引出箭头尺寸档位"), data_.serial_arrow_size_level, 0, 2);

    bindInt(mark, "pencil_cursor_type", QStringLiteral("画笔光标样式"), data_.pencil_cursor_type, 0, 3);
    bindInt(mark, "max_pencil_width", QStringLiteral("画笔最大允许线宽 (px)"), data_.max_pencil_width, 8, 120);
    bindInt(mark, "pencil_shift_mode", QStringLiteral("画笔按住 Shift 约束模式"), data_.pencil_shift_mode, 0, 2);
    bindInt(mark, "highlighter_default_mode", QStringLiteral("荧光笔默认形态"), data_.highlighter_default_mode, 0, 2);
    bindBool(mark, "pencil_smooth_handwriting", QStringLiteral("画笔贝塞尔平滑抗抖动"), data_.pencil_smooth_handwriting);
    bindBool(mark, "arrow_disable_double_click_comment", QStringLiteral("禁用双击箭头快速添加批注"), data_.arrow_disable_double_click_comment);
    bindBool(mark, "arrow_disable_curve_control_point", QStringLiteral("禁用箭头曲线控制点"), data_.arrow_disable_curve_control_point);
    bindBool(mark, "eraser_re_editing", QStringLiteral("橡皮擦支持擦除后二次编辑"), data_.eraser_re_editing);
    bindInt(mark, "quick_set_mark_rect", QStringLiteral("快捷框选标注模式"), data_.quick_set_mark_rect, 0, 2);
    bindInt(mark, "quick_mark_padding", QStringLiteral("快捷标注外扩边距 (px)"), data_.quick_mark_padding, 0, 32);
    bindInt(mark, "text_auto_line_wrap", QStringLiteral("文本标注自动换行策略"), data_.text_auto_line_wrap, 0, 8);
    bindInt(mark, "geometry_control_point_display", QStringLiteral("几何图元控制点显示模式"), data_.geometry_control_point_display, 0, 2);
    bindInt(mark, "broken_line_join_style", QStringLiteral("折线拐角连接样式"), data_.broken_line_join_style, 0, 2);
    bindInt(mark, "broken_line_cap_style", QStringLiteral("折线端点帽样式"), data_.broken_line_cap_style, 0, 2);
    page->addStretch(1);
}

}  // namespace pixelpin::ui
