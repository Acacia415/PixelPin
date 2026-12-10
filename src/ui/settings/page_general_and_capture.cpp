#include "ui/settings/settings_dialog_shell.hpp"

#include <QVBoxLayout>

namespace pixelpin::ui {

void SettingsDialogShell::buildPageGeneralAndCapture() {
    // Navigation Page 0: 外观与桌面悬浮入口
    auto* page0 = addNavigationPage(QStringLiteral("外观与桌面"));

    auto* appearance = addSectionCard(page0, QStringLiteral("主题与面板外观"));
    bindIntCombo(appearance, "theme_mode", QStringLiteral("主题模式"), data_.theme_mode,
                 {{QStringLiteral("浅色模式 (原版默认)"), 0}, {QStringLiteral("深色模式"), 1}, {QStringLiteral("跟随系统"), 2}});
    bindStrCombo(appearance, "theme_font", QStringLiteral("界面字体"), data_.theme_font,
                 {{QStringLiteral("Microsoft YaHei UI"), "Microsoft YaHei UI"}, {QStringLiteral("Segoe UI"), "Segoe UI"}});
    bindStrCombo(appearance, "glass_effect", QStringLiteral("面板材质"), data_.glass_effect,
                 {{QStringLiteral("防闪毛玻璃 (Liquid)"), "liquid"}, {QStringLiteral("亚克力 (Acrylic)"), "acrylic"}, {QStringLiteral("纯色卡片"), "solid"}});
    bindColor(appearance, "theme_color", QStringLiteral("主题强调色"), data_.theme_color);
    bindColor(appearance, "capture_mask_color", QStringLiteral("截图暗部遮罩色"), data_.capture_mask_color);
    bindStrCombo(appearance, "tray_icon_mode", QStringLiteral("托盘图标样式"), data_.tray_icon_mode,
                 {{QStringLiteral("原版透明异形图标"), "src"}, {QStringLiteral("自动反色"), "auto"}, {QStringLiteral("单色染色"), "color"}});
    bindColor(appearance, "tray_icon_color", QStringLiteral("托盘染色颜色"), data_.tray_icon_color);
    bindIntCombo(appearance, "toolbar_icon_size", QStringLiteral("工具栏图标尺寸"), data_.toolbar_icon_size,
                 {{QStringLiteral("小"), 0}, {QStringLiteral("中"), 1}, {QStringLiteral("大"), 2}});
    bindIntCombo(appearance, "color_dialog_style", QStringLiteral("调色盘样式"), data_.color_dialog_style,
                 {{QStringLiteral("系统经典"), 0}, {QStringLiteral("现代毛玻璃"), 1}});
    bindIntCombo(appearance, "save_dialog_style", QStringLiteral("保存弹窗样式"), data_.save_dialog_style,
                 {{QStringLiteral("系统经典"), 0}, {QStringLiteral("现代预览卡片"), 1}});
    bindStrCombo(appearance, "app_language", QStringLiteral("界面语言"), data_.app_language,
                 {{QStringLiteral("自动跟随系统"), "auto"}, {QStringLiteral("简体中文"), "zh-cn"}, {QStringLiteral("English"), "en-us"}});
    bindBool(appearance, "settings_nondefault_plain", QStringLiteral("常规显示已修改配置项"), data_.settings_nondefault_plain);

    auto* desktop = addSectionCard(page0, QStringLiteral("桌面悬浮球、固定工具条与托盘动作"));
    bindIntCombo(desktop, "desktop_toolbar_mode", QStringLiteral("桌面入口形态"), data_.desktop_toolbar_mode,
                 {{QStringLiteral("关闭桌面悬浮窗"), 0}, {QStringLiteral("固定横排工具条"), 1}, {QStringLiteral("半透明异形悬浮球 (默认)"), 2}});
    bindInt(desktop, "desktop_idle_opacity", QStringLiteral("悬浮球闲置不透明度 (%)"), data_.desktop_idle_opacity, 10, 100);
    bindString(desktop, "desktop_always_show", QStringLiteral("悬浮抽屉主动作列表"), data_.desktop_always_show);
    bindString(desktop, "desktop_more", QStringLiteral("悬浮抽屉更多动作"), data_.desktop_more);
    bindString(desktop, "desktop_always_hide", QStringLiteral("隐藏的桌面动作"), data_.desktop_always_hide);
    bindString(desktop, "desktop_hide_processes", QStringLiteral("自动避让进程列表"), data_.desktop_hide_processes);
    bindBool(desktop, "desktop_hide_fullscreen", QStringLiteral("全屏应用/游戏时自动隐藏桌面悬浮窗"), data_.desktop_hide_fullscreen);
    bindBool(desktop, "desktop_hide_screenshot", QStringLiteral("截图进行中自动隐藏桌面悬浮窗"), data_.desktop_hide_screenshot);
    const IntChoiceList trayChoices{{QStringLiteral("无动作"), 0}, {QStringLiteral("截图"), 1},
                                    {QStringLiteral("贴图"), 2}, {QStringLiteral("打开配置"), 4},
                                    {QStringLiteral("禁用快捷键"), 8}, {QStringLiteral("隐藏/显示所有贴图"), 16}};
    bindIntCombo(desktop, "tray_single_action", QStringLiteral("托盘左键单击"), data_.tray_single_action, trayChoices);
    bindIntCombo(desktop, "tray_double_action", QStringLiteral("托盘左键双击"), data_.tray_double_action, trayChoices);
    bindIntCombo(desktop, "tray_middle_action", QStringLiteral("托盘中键点击"), data_.tray_middle_action, trayChoices);
    page0->addStretch(1);

    // Navigation Page 1: 截图、放大镜与保存策略
    auto* page1 = addNavigationPage(QStringLiteral("截图与保存"));

    auto* cap = addSectionCard(page1, QStringLiteral("多屏抓屏、HDR 与元素探测"));
    bindIntCombo(cap, "capture_screenshot_mode", QStringLiteral("截图采样模式"), data_.capture_screenshot_mode,
                 {{QStringLiteral("快速冻结"), 0}, {QStringLiteral("实时刷新"), 1}, {QStringLiteral("智能混合"), 2}});
    bindStrCombo(cap, "capture_backend", QStringLiteral("抓屏后端"), data_.capture_backend,
                 {{QStringLiteral("自动 (DXGI 优先)"), "auto"}, {QStringLiteral("DXGI 桌面复制"), "dxcam"}, {QStringLiteral("GDI 兼容回退"), "qt"}});
    bindIntCombo(cap, "capture_hdr_filter", QStringLiteral("HDR 色调映射滤镜"), data_.capture_hdr_filter,
                 {{QStringLiteral("原版 SDR 校准 (滤镜2)"), 2}, {QStringLiteral("高对比鲜艳 (滤镜3)"), 3}});
    bindIntCombo(cap, "capture_sound_timing", QStringLiteral("快门音效时机"), data_.capture_sound_timing,
                 {{QStringLiteral("静音"), 0}, {QStringLiteral("按下截图时"), 1}, {QStringLiteral("完成截图时"), 2}});
    bindString(cap, "capture_directory", QStringLiteral("默认截图目录"), data_.capture_directory);
    bindInt64(cap, "max_capture_pixels", QStringLiteral("单次最大采样像素上限"), data_.max_capture_pixels);
    bindIntCombo(cap, "element_detection", QStringLiteral("智能窗口/子控件探测"), data_.element_detection,
                 {{QStringLiteral("关闭"), 0}, {QStringLiteral("仅顶层窗口"), 1}, {QStringLiteral("UIAutomation 深度子控件"), 2}});
    bindInt(cap, "capture_detection_padding", QStringLiteral("元素探测外扩边距 (px)"), data_.capture_detection_padding, 0, 64);
    bindIntCombo(cap, "capture_qrcode_detect", QStringLiteral("二维码自动检测"), data_.capture_qrcode_detect,
                 {{QStringLiteral("关闭"), 0}, {QStringLiteral("手动扫描"), 1}, {QStringLiteral("自动识别浮标"), 2}});
    bindBool(cap, "capture_auto_expand", QStringLiteral("框外点击自动向外扩展选区"), data_.capture_auto_expand);
    bindBool(cap, "capture_confirm_close_by_key", QStringLiteral("按键退出已有标注选区前二次确认"), data_.capture_confirm_close_by_key);
    bindBool(cap, "capture_shortcut_tips", QStringLiteral("显示操作快捷键提示"), data_.capture_shortcut_tips);
    bindInt(cap, "capture_history_screenshots_limit", QStringLiteral("历史截图保留上限"), data_.capture_history_screenshots_limit, 0, 1000);
    bindInt(cap, "capture_history_areas_limit", QStringLiteral("历史选区坐标保留上限"), data_.capture_history_areas_limit, 0, 1000);
    bindIntCombo(cap, "capture_auxiliary_timing", QStringLiteral("全屏十字辅助线时机"), data_.capture_auxiliary_timing,
                 {{QStringLiteral("关闭"), 0}, {QStringLiteral("按 Alt 切换"), 1}, {QStringLiteral("始终显示"), 2}});
    bindInt(cap, "capture_auxiliary_lines", QStringLiteral("辅助线内容掩码"), data_.capture_auxiliary_lines, 0, 31);
    bindInt(cap, "capture_border_width", QStringLiteral("选区边框线宽 (px)"), data_.capture_border_width, 1, 16);
    bindStrCombo(cap, "capture_border_color_mode", QStringLiteral("选区边框颜色模式"), data_.capture_border_color_mode,
                 {{QStringLiteral("自动高对比蓝"), "auto"}, {QStringLiteral("自定义颜色"), "color"}});
    bindColor(cap, "capture_border_color", QStringLiteral("自定义选区边框色"), data_.capture_border_color);
    bindIntCombo(cap, "capture_anchor_display", QStringLiteral("8 控制柄锚点显示"), data_.capture_anchor_display,
                 {{QStringLiteral("隐藏"), 0}, {QStringLiteral("四角"), 1}, {QStringLiteral("全部 8 锚点"), 2}});
    bindInt(cap, "capture_zoom_out_on_copy", QStringLiteral("复制时降采样档位"), data_.capture_zoom_out_on_copy, 0, 4);
    bindInt(cap, "capture_wheel_functions", QStringLiteral("截图滚轮功能位掩码"), data_.capture_wheel_functions, 0, 7);
    bindBool(cap, "capture_show_info", QStringLiteral("显示选区尺寸位置信息浮条"), data_.capture_show_info);
    bindBool(cap, "capture_show_magnifier", QStringLiteral("显示像素放大镜 HUD"), data_.capture_show_magnifier);
    bindBool(cap, "capture_switch_animation", QStringLiteral("元素切换平滑过渡动画"), data_.capture_switch_animation);
    bindBool(cap, "capture_pin_copy", QStringLiteral("贴图时同时复制到剪贴板"), data_.capture_pin_copy);
    bindBool(cap, "capture_paste_after_copy", QStringLiteral("复制后自动粘贴到底层窗口"), data_.capture_paste_after_copy);
    const IntChoiceList clickActs{{QStringLiteral("无"), 0}, {QStringLiteral("复制图像"), 1}, {QStringLiteral("置顶贴图"), 2}, {QStringLiteral("另存为"), 3}};
    bindIntCombo(cap, "capture_middle_action", QStringLiteral("选区内中键动作"), data_.capture_middle_action, clickActs);
    bindIntCombo(cap, "capture_double_action", QStringLiteral("选区内左键双击动作"), data_.capture_double_action, clickActs);
    bindInt(cap, "capture_polygon_corner_radius", QStringLiteral("多边形圆角半径"), data_.capture_polygon_corner_radius, 0, 32);
    bindBool(cap, "watermark_auto_add_screenshot", QStringLiteral("截图自动叠加暗水印"), data_.watermark_auto_add_screenshot);
    bindBool(cap, "auto_process_privacy_mosaic", QStringLiteral("自动检测敏感隐私文本候选区"), data_.auto_process_privacy_mosaic);

    auto* mag = addSectionCard(page1, QStringLiteral("选区测量浮条与放大镜"));
    bindStrCombo(mag, "information_unit", QStringLiteral("尺寸计量单位"), data_.information_unit,
                 {{QStringLiteral("物理像素 (px)"), "px"}, {QStringLiteral("逻辑像素 (dp)"), "dp"}});
    bindBool(mag, "information_show_position", QStringLiteral("显示左上角坐标"), data_.information_show_position);
    bindBool(mag, "information_show_unit", QStringLiteral("显示单位后缀"), data_.information_show_unit);
    bindStrCombo(mag, "magnifier_color_format", QStringLiteral("当前取色格式"), data_.magnifier_color_format,
                 {{QStringLiteral("RGB"), "RGB"}, {QStringLiteral("HEX"), "HEX"}, {QStringLiteral("HSV"), "HSV"}});
    bindString(mag, "magnifier_color_formats", QStringLiteral("自定义色值模板序列"), data_.magnifier_color_formats);
    bindBool(mag, "magnifier_relative_coords", QStringLiteral("默认使用选区相对坐标"), data_.magnifier_relative_coords);
    bindBool(mag, "magnifier_shortcut_tips", QStringLiteral("放大镜底部显示 Shift/C 提示"), data_.magnifier_shortcut_tips);
    bindBool(mag, "magnifier_smooth_zoom", QStringLiteral("放大镜平滑插值采样"), data_.magnifier_smooth_zoom);
    bindInt(mag, "magnifier_content", QStringLiteral("放大镜图层掩码"), data_.magnifier_content, 0, 255);
    bindInt(mag, "magnifier_power", QStringLiteral("放大镜取样网格阶数"), data_.magnifier_power, 5, 25);
    bindColor(mag, "magnifier_grid_color", QStringLiteral("放大镜像素网格线颜色"), data_.magnifier_grid_color);

    auto* save = addSectionCard(page1, QStringLiteral("保存、命名模板与剪贴板格式"));
    bindStrCombo(save, "save_format", QStringLiteral("默认保存格式"), data_.save_format,
                 {{QStringLiteral("PNG"), "png"}, {QStringLiteral("JPEG"), "jpg"}, {QStringLiteral("WebP"), "webp"}, {QStringLiteral("BMP"), "bmp"}});
    bindInt(save, "save_quality", QStringLiteral("有损压缩图像质量 (1-100)"), data_.save_quality, 1, 100);
    bindString(save, "save_manual_template", QStringLiteral("手动保存文件名模板"), data_.save_manual_template);
    bindString(save, "save_quick_template", QStringLiteral("快速保存路径模板"), data_.save_quick_template);
    bindString(save, "save_auto_template", QStringLiteral("自动归档路径模板"), data_.save_auto_template);
    bindBool(save, "save_auto_enabled", QStringLiteral("启用后台自动保存截图"), data_.save_auto_enabled);
    bindInt(save, "save_auto_types", QStringLiteral("自动保存触发类型掩码"), data_.save_auto_types, 0, 255);
    bindBool(save, "save_auto_cleanup", QStringLiteral("定期清理过期自动保存截图"), data_.save_auto_cleanup);
    bindInt(save, "save_auto_days", QStringLiteral("自动清理保留天数"), data_.save_auto_days, 1, 365);
    bindInt(save, "save_after_actions", QStringLiteral("保存后附加动作"), data_.save_after_actions, 0, 7);
    bindBool(save, "save_write_exif", QStringLiteral("写入截图时间 EXIF 元数据"), data_.save_write_exif);
    bindBool(save, "save_remember_extension", QStringLiteral("记住上次手动选择的扩展名"), data_.save_remember_extension);
    bindBool(save, "save_quick_notification", QStringLiteral("快速保存成功后弹出轻提示"), data_.save_quick_notification);
    bindInt(save, "save_quick_notification_action", QStringLiteral("点击快速保存通知动作"), data_.save_quick_notification_action, 0, 3);
    bindInt(save, "save_quick_conflict", QStringLiteral("快速保存重名冲突策略"), data_.save_quick_conflict, 0, 2);
    bindInt(save, "save_auto_conflict", QStringLiteral("自动保存重名冲突策略"), data_.save_auto_conflict, 0, 2);
    bindInt(save, "clipboard_image_file_format", QStringLiteral("剪贴板附带文件格式掩码"), data_.clipboard_image_file_format, 0, 15);
    page1->addStretch(1);
}

}  // namespace pixelpin::ui
