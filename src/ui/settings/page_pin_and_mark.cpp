#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace swooframe::ui {

void SettingsDialogShell::buildAnnotations() {
    auto* page = addNavigationPage(QStringLiteral("标注"));
    auto* rows = addSectionCard(page, QStringLiteral("标注"));
    bindBool(rows, "mark_same_color_for_all", QStringLiteral("所有标注工具使用相同颜色"), data_.mark_same_color_for_all);
    bindIntCombo(rows, "mark_secondary_editing", QStringLiteral("标注二次编辑"), data_.mark_secondary_editing,
        {{QStringLiteral("禁用"), 0}, {QStringLiteral("启用"), 1}, {QStringLiteral("完全禁用"), 2}, {QStringLiteral("仅文字标注可用"), 4}});
    bindIntCombo(rows, "quick_set_mark_rect", QStringLiteral("快速设置标注框"), data_.quick_set_mark_rect,
        {{QStringLiteral("禁用"), 0}, {QStringLiteral("启用"), 1}});
    bindIntCombo(rows, "pencil_cursor_type", QStringLiteral("画笔光标样式"), data_.pencil_cursor_type,
        {{QStringLiteral("十字和圆圈"), 3}, {QStringLiteral("十字"), 1}, {QStringLiteral("圆圈"), 2}});
    bindInt(rows, "max_pencil_width", QStringLiteral("画笔最大宽度"), data_.max_pencil_width, 0, 999);
    bindBool(rows, "mark_remember_last_tool_pin", QStringLiteral("记住贴图中上次使用的标注工具"), data_.mark_remember_last_tool_pin);
    bindBool(rows, "mark_remember_last_tool_screenshot", QStringLiteral("记住截图中上次使用的标注工具"), data_.mark_remember_last_tool_screenshot);
    bindBool(rows, "mark_limit_to_selection", QStringLiteral("限制标注内容在选区内"), data_.mark_limit_to_selection);
    bindBool(rows, "mark_remember_toolbar_selection", QStringLiteral("记住工具栏工具选择"), data_.mark_remember_toolbar_selection);
    addMarkButtonsRow(rows);
    bindBool(rows, "mark_disable_wheel_adjust", QStringLiteral("禁止使用鼠标滚轮调整标注工具"), data_.mark_disable_wheel_adjust);
    bindInt(rows, "quick_mark_padding", QStringLiteral("快速标注边距"), data_.quick_mark_padding, 0, 999);

    rows = addSectionCard(page, QStringLiteral("几何"));
    bindIntCombo(rows, "geometry_control_point_display", QStringLiteral("圆角控制点显示"), data_.geometry_control_point_display,
        {{QStringLiteral("不显示"), 0}, {QStringLiteral("保持显示"), 1}, {QStringLiteral("鼠标悬停时显示"), 2}});

    rows = addSectionCard(page, QStringLiteral("序号"));
    bindBool(rows, "serial_auto_update_on_delete", QStringLiteral("删除序号项时自动更新其他序号"), data_.serial_auto_update_on_delete);
    bindBool(rows, "serial_start_from_zero", QStringLiteral("序号默认从 0 开始"), data_.serial_start_from_zero);
    bindBool(rows, "serial_global_counting", QStringLiteral("全局序号递增编号"), data_.serial_global_counting);
    bindColorMode(rows, "serial_outline_color_mode", QStringLiteral("序号前景色"), data_.serial_outline_color_mode, "serial_outline_color", data_.serial_outline_color);
    bindIntCombo(rows, "serial_text_size_level", QStringLiteral("序号文字大小"), data_.serial_text_size_level,
        {{QStringLiteral("大"), 0}, {QStringLiteral("中"), 1}, {QStringLiteral("小"), 2}});
    bindIntCombo(rows, "serial_arrow_size_level", QStringLiteral("序号箭头大小"), data_.serial_arrow_size_level,
        {{QStringLiteral("大"), 0}, {QStringLiteral("中"), 1}, {QStringLiteral("小"), 2}});

    rows = addSectionCard(page, QStringLiteral("画笔"));
    bindIntCombo(rows, "pencil_shift_mode", QStringLiteral("按住 Shift 时的画笔绘制模式"), data_.pencil_shift_mode,
        {{QStringLiteral("自由角度直线"), 0}, {QStringLiteral("对齐 45° 直线"), 1}, {QStringLiteral("对齐 30° 直线"), 2}, {QStringLiteral("对齐 15° 直线"), 3}, {QStringLiteral("对齐 10° 直线"), 4}, {QStringLiteral("对齐 5° 直线"), 5}});
    bindBool(rows, "pencil_smooth_handwriting", QStringLiteral("平滑手写"), data_.pencil_smooth_handwriting);

    rows = addSectionCard(page, QStringLiteral("折线"));
    bindIntCombo(rows, "broken_line_join_style", QStringLiteral("折线连接样式"), data_.broken_line_join_style,
        {{QStringLiteral("圆角"), 1}, {QStringLiteral("尖角 (Miter)"), 0}});
    bindIntCombo(rows, "broken_line_cap_style", QStringLiteral("折线端点样式"), data_.broken_line_cap_style,
        {{QStringLiteral("圆端"), 1}, {QStringLiteral("方端"), 0}});

    rows = addSectionCard(page, QStringLiteral("箭头"));
    bindBool(rows, "arrow_disable_double_click_comment", QStringLiteral("双击箭头禁止添加备注"), data_.arrow_disable_double_click_comment);
    bindBool(rows, "arrow_disable_curve_control_point", QStringLiteral("隐藏曲线控制点"), data_.arrow_disable_curve_control_point);

    rows = addSectionCard(page, QStringLiteral("荧光笔"));
    bindIntCombo(rows, "highlighter_default_mode", QStringLiteral("默认模式"), data_.highlighter_default_mode,
        {{QStringLiteral("任意角度模式"), 0}, {QStringLiteral("八方向模式"), 1}});

    rows = addSectionCard(page, QStringLiteral("文字"));
    bindIntCombo(rows, "text_auto_line_wrap", QStringLiteral("自动换行模式"), data_.text_auto_line_wrap,
        {{QStringLiteral("不自动换行"), 0}, {QStringLiteral("任意位置自动换行"), 3}, {QStringLiteral("词边界或任意位置自动换行"), 4}});

    rows = addSectionCard(page, QStringLiteral("橡皮擦"));
    bindBool(rows, "eraser_re_editing", QStringLiteral("橡皮擦启用二次编辑"), data_.eraser_re_editing);

    rows = addSectionCard(page, QStringLiteral("水印"));
    bindBool(rows, "watermark_auto_add_screenshot", QStringLiteral("截图时自动添加水印"), data_.watermark_auto_add_screenshot);
    addWatermarkTemplate(rows);

    rows = addSectionCard(page, QStringLiteral("自动马赛克"));
    bindBool(rows, "auto_process_privacy_mosaic", QStringLiteral("自动处理隐私马赛克"), data_.auto_process_privacy_mosaic);
}

void SettingsDialogShell::buildPin() {
    auto* page = addNavigationPage(QStringLiteral("贴图"));
    auto* rows = addSectionCard(page, QStringLiteral("贴图"));
    bindFlags(rows, "pin_supported_types", QStringLiteral("支持贴图类型"), data_.pin_supported_types,
        {{QStringLiteral("图像"), 1}, {QStringLiteral("文本"), 2}, {QStringLiteral("文件"), 4}, {QStringLiteral("颜色"), 8}, {QStringLiteral("LaTeX 公式"), 16}});
    bindBool(rows, "pin_default_topmost", QStringLiteral("新贴图默认置顶"), data_.pin_default_topmost);
    bindBool(rows, "pin_show_taskbar_when_unpinned", QStringLiteral("取消置顶时显示任务栏图标"), data_.pin_show_taskbar_when_unpinned);
    bindInt(rows, "pin_default_opacity", QStringLiteral("贴图窗口默认透明度 (%)"), data_.pin_default_opacity, 10, 100);
    bindBoolCombo(rows, "pin_export_original", QStringLiteral("保存或复制时的图像"), data_.pin_export_original,
        {{QStringLiteral("显示的图像"), 0}, {QStringLiteral("原始图像"), 1}});
    bindBool(rows, "pin_show_shadow", QStringLiteral("显示窗口阴影"), data_.pin_show_shadow);
    bindBool(rows, "pin_border_resize", QStringLiteral("使用边框控制窗口大小"), data_.pin_border_resize);
    bindFlags(rows, "pin_lock_type", QStringLiteral("锁定时禁止的操作"), data_.pin_lock_type,
        {{QStringLiteral("禁止移动"), 1}, {QStringLiteral("禁止点击关闭"), 2}, {QStringLiteral("禁止按键关闭"), 4}, {QStringLiteral("禁止接收拖放"), 8}});
    bindBool(rows, "pin_show_lock_tips", QStringLiteral("显示锁定提示"), data_.pin_show_lock_tips);
    bindBool(rows, "pin_show_menu_shortcut", QStringLiteral("显示菜单快捷键"), data_.pin_show_menu_shortcut);
    bindFlags(rows, "pin_confirmation_flags", QStringLiteral("需要二次确认的操作"), data_.pin_confirmation_flags,
        {{QStringLiteral("按键关闭贴图"), 1}, {QStringLiteral("按键销毁贴图"), 2}, {QStringLiteral("鼠标关闭贴图"), 4}, {QStringLiteral("鼠标销毁贴图"), 8}});
    bindBool(rows, "pin_auto_shrink", QStringLiteral("贴图过大时自动缩小"), data_.pin_auto_shrink);
    bindIntCombo(rows, "pin_position", QStringLiteral("贴图显示位置"), data_.pin_position,
        {{QStringLiteral("截图原位置"), 0}, {QStringLiteral("鼠标位置"), 1}, {QStringLiteral("主屏幕居中"), 2}, {QStringLiteral("鼠标屏幕居中"), 3}});
    bindIntCombo(rows, "pin_repeat_action", QStringLiteral("重复贴图时"), data_.pin_repeat_action,
        {{QStringLiteral("无动作"), 0}, {QStringLiteral("抖动贴图窗口"), 1}, {QStringLiteral("恢复上一个关闭的贴图"), 2}, {QStringLiteral("重复贴图"), 3}});
    bindIntCombo(rows, "pin_replace_action", QStringLiteral("当贴图被替换时"), data_.pin_replace_action,
        {{QStringLiteral("无动作"), 0}, {QStringLiteral("关闭源贴图"), 1}, {QStringLiteral("销毁源贴图"), 2}});
    bindIntCombo(rows, "pin_title_position", QStringLiteral("标题位置"), data_.pin_title_position,
        {{QStringLiteral("底部居中"), 0}, {QStringLiteral("顶部居中"), 1}});
    bindBool(rows, "pin_ensure_displayed", QStringLiteral("自动调整贴图至可见"), data_.pin_ensure_displayed);
    bindBool(rows, "pin_hide_on_shake", QStringLiteral("摇晃时隐藏其他贴图"), data_.pin_hide_on_shake);
    bindBool(rows, "pin_keep_hidden_on_new", QStringLiteral("新建贴图时保持其他贴图隐藏"), data_.pin_keep_hidden_on_new);
    bindBool(rows, "pin_default_text_selectable", QStringLiteral("默认可选择贴图上的文字"), data_.pin_default_text_selectable);
    bindBool(rows, "pin_wheel_zoom_in_thumbnail", QStringLiteral("缩略图模式下启用滚轮缩放"), data_.pin_wheel_zoom_in_thumbnail);
    bindBool(rows, "pin_text_selectable_in_thumbnail", QStringLiteral("缩略图模式下允许选择文字"), data_.pin_text_selectable_in_thumbnail);
    bindIntCombo(rows, "pin_thumbnail_zoom_mode", QStringLiteral("缩略图缩放模式"), data_.pin_thumbnail_zoom_mode,
        {{QStringLiteral("同时缩放缩略图和内容"), 0}, {QStringLiteral("仅缩放内容"), 1}});
    bindInt(rows, "pin_wheel_step", QStringLiteral("滚轮缩放步长 (%)"), data_.pin_wheel_step, 1, 100);
    bindInt(rows, "pin_wheel_fine_step", QStringLiteral("滚轮微调缩放步长 (%)"), data_.pin_wheel_fine_step, 1, 100);
    bindInt(rows, "pin_wheel_opacity_step", QStringLiteral("滚轮调整透明度步长 (%)"), data_.pin_wheel_opacity_step, 1, 100);
    bindIntCombo(rows, "pin_wheel_scale_mode", QStringLiteral("鼠标滚轮缩放模式"), data_.pin_wheel_scale_mode,
        {{QStringLiteral("禁用"), 0}, {QStringLiteral("以鼠标位置为中心"), 1}, {QStringLiteral("以窗口中心为中心"), 2}, {QStringLiteral("以左上角为中心"), 3}, {QStringLiteral("以右上角为中心"), 4}, {QStringLiteral("以左下角为中心"), 5}, {QStringLiteral("以右下角为中心"), 6}});
    bindIntCombo(rows, "pin_mid_button_scale_mode", QStringLiteral("鼠标中键缩放模式"), data_.pin_mid_button_scale_mode,
        {{QStringLiteral("禁用"), 0}, {QStringLiteral("以鼠标位置为中心"), 1}, {QStringLiteral("以窗口中心为中心"), 2}, {QStringLiteral("以左上角为中心"), 3}, {QStringLiteral("以右上角为中心"), 4}, {QStringLiteral("以左下角为中心"), 5}, {QStringLiteral("以右下角为中心"), 6}});
    bindInt(rows, "pin_through_opacity", QStringLiteral("鼠标穿透时的最高透明度 (%)"), data_.pin_through_opacity, 10, 100);
    bindBool(rows, "pin_through_toolbar", QStringLiteral("鼠标穿透时显示工具栏"), data_.pin_through_toolbar);
    addHint(rows, QStringLiteral("滚轮缩放，Ctrl+滚轮调整透明度；Shift+双击切换缩略图。\n锁定、穿透和关闭历史也可从贴图菜单管理。"));

    rows = addSectionCard(page, QStringLiteral("贴图历史"));
    bindBool(rows, "pin_restore_on_startup", QStringLiteral("启动时恢复未关闭贴图"), data_.pin_restore_on_startup);
    bindIntCombo(rows, "pin_restore_order", QStringLiteral("恢复顺序"), data_.pin_restore_order,
        {{QStringLiteral("最近关闭"), 0}, {QStringLiteral("最近创建"), 1}});
    auto* limit = bindInt(rows, "pin_history_limit", QStringLiteral("关闭历史保留数量"), data_.pin_history_limit, 0, 99999);
    limit->setKeyboardTracking(false);
    limit->setSpecialValueText(QStringLiteral("不保留"));

    rows = addSectionCard(page, QStringLiteral("窗口贴图"));
    bindBool(rows, "pin_hide_original_window", QStringLiteral("隐藏原窗口"), data_.pin_hide_original_window);
}

}  // namespace swooframe::ui
