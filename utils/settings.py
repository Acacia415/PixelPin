from __future__ import annotations

from dataclasses import asdict, dataclass
import json
import os
from pathlib import Path

from utils.storage_policy import bundle_root, default_data_directory, require_storage_path

VALID_GLASS_EFFECTS = ("liquid", "acrylic", "solid")
VALID_TRANSLATE_PROVIDERS = ("local", "youdao", "baidu", "ai")
VALID_TRANSLATE_DISPLAY_MODES = ("overlay", "bilingual")
VALID_TRANSLATE_MODES = (1, 2)


def data_directory():
    path = require_storage_path(default_data_directory(), "项目数据")
    path.mkdir(parents=True, exist_ok=True)
    return path


@dataclass
class Settings:
    capture_hotkey: str = "F1"
    pin_hotkey: str = "F3"
    translate_hotkey: str = ""
    shortcuts_disabled: bool = False
    shortcuts_disable_fullscreen_game: bool = False
    shortcuts_mix_keypad: bool = True
    ignore_copy_macros: bool = True
    tray_single_action: int = 0
    tray_double_action: int = 4
    tray_middle_action: int = 0
    theme_font: str = "Microsoft YaHei UI"
    theme_color: str = "#ff3388ff"
    tray_icon_mode: str = "src"
    tray_icon_color: str = "#ffffffff"
    toolbar_icon_size: int = 1
    desktop_toolbar_mode: int = 2
    desktop_always_show: str = "screenshot,pin,delayScreenshot"
    desktop_more: str = "ocr,longScreenshot,gif,translate,documentRecognition,tableRecognition,formulaRecognition"
    desktop_always_hide: str = ""
    desktop_hide_fullscreen: bool = True
    desktop_hide_screenshot: bool = True
    desktop_hide_processes: str = ""
    desktop_idle_opacity: int = 60
    capture_screenshot_mode: int = 2
    capture_hdr_filter: int = 2
    capture_sound_timing: int = 0
    capture_backend: str = "auto"
    capture_directory: str = ""
    max_capture_pixels: int = 100_000_000
    element_detection: int = 2
    capture_detection_padding: int = 0
    information_unit: str = "px"
    information_show_position: bool = True
    information_show_unit: bool = True
    magnifier_color_format: str = "RGB"
    magnifier_color_formats: str = ""
    magnifier_relative_coords: bool = False
    magnifier_content: int = 239
    magnifier_power: int = 11
    magnifier_shortcut_tips: bool = True
    magnifier_grid_color: str = '#80808080'
    magnifier_smooth_zoom: bool = False
    glass_effect: str = "liquid"
    pin_default_topmost: bool = True
    capture_auto_expand: bool = True
    capture_confirm_close_by_key: bool = False
    capture_shortcut_tips: bool = True
    capture_qrcode_detect: int = 2
    capture_history_screenshots_limit: int = 100
    capture_history_areas_limit: int = 100
    capture_auxiliary_timing: int = 1
    capture_auxiliary_lines: int = 15
    capture_show_info: bool = True
    capture_show_magnifier: bool = True
    capture_pin_copy: bool = True
    capture_paste_after_copy: bool = False
    capture_zoom_out_on_copy: int = 0
    capture_wheel_functions: int = 3
    capture_border_width: int = 4
    capture_border_color_mode: str = 'auto'
    capture_border_color: str = '#ff3388ff'
    color_dialog_style: int = 1
    capture_anchor_display: int = 2
    capture_switch_animation: bool = True
    capture_mask_color: str = '#78000000'
    pin_default_opacity: int = 100
    pin_supported_types: int = 31
    pin_show_taskbar_when_unpinned: bool = True
    pin_restore_on_startup: bool = True
    pin_default_text_selectable: bool = True
    pin_restore_order: int = 0
    pin_history_limit: int = 100
    pin_position: int = 0
    pin_repeat_action: int = 1
    pin_replace_action: int = 1
    pin_title_position: int = 0
    pin_ensure_displayed: bool = True
    pin_hide_on_shake: bool = True
    pin_keep_hidden_on_new: bool = False
    pin_wheel_zoom_in_thumbnail: bool = True
    pin_text_selectable_in_thumbnail: bool = False
    pin_thumbnail_zoom_mode: int = 0
    pin_wheel_step: int = 10
    pin_wheel_fine_step: int = 1
    pin_wheel_opacity_step: int = 5
    pin_wheel_scale_mode: int = 3
    pin_mid_button_scale_mode: int = 1
    pin_through_opacity: int = 50
    pin_border_resize: bool = True
    pin_show_shadow: bool = True
    pin_lock_type: int = 15
    pin_show_lock_tips: bool = True
    pin_show_menu_shortcut: bool = True
    pin_confirmation_flags: int = 15
    pin_lock_color: str = '#ffff9800'
    pin_through_shadow_color: str = '#784caf50'
    pin_through_toolbar: bool = True
    pin_export_original: bool = False
    pin_auto_shrink: bool = True
    save_dialog_style: int = 1
    save_format: str = 'png'
    save_quality: int = 100
    save_manual_template: str = 'PixelPin_$yyyy-MM-dd_HH-mm-ss$.png'
    save_remember_extension: bool = True
    save_quick_template: str = ''
    save_quick_conflict: int = 1
    save_quick_notification: bool = True
    save_quick_notification_action: int = 0
    save_after_actions: int = 0
    save_write_exif: bool = False
    save_auto_enabled: bool = False
    save_auto_template: str = ''
    save_auto_conflict: int = 1
    save_auto_types: int = 127
    save_auto_cleanup: bool = False
    save_auto_days: int = 7
    capture_double_action: int = 1
    capture_middle_action: int = 2
    clipboard_image_file_format: int = 4
    ocr_layout: int = 0
    ocr_confirmation: int = 7
    ocr_punctuation: int = 0
    ocr_remove_spaces: bool = False
    ocr_language: str = 'follow_software'
    settings_nondefault_plain: bool = True
    translate_provider: str = "local"
    local_model: str = "qwen2.5:7b"
    translate_source_lang: str = "auto"
    translate_target_lang: str = "zh-CHS"
    translate_mode: int = 2
    translate_enable_fallback: bool = True
    translate_fallback_lang: str = "en"
    translate_display_mode: str = "overlay"
    translate_topmost: bool = True
    youdao_use_custom_key: bool = False
    youdao_app_key: str = ""
    youdao_app_secret: str = ""
    baidu_app_id: str = ""
    baidu_app_secret: str = ""
    ai_api_preset: str = "openai"
    ai_api_base_url: str = "https://api.openai.com/v1"
    ai_api_key: str = ""
    ai_model: str = "gpt-4o-mini"
    ai_use_vision: bool = False
    network_proxy: str = ""
    serial_auto_update_on_delete: bool = True
    serial_start_from_zero: bool = False
    serial_global_counting: bool = False
    serial_outline_color_mode: str = "auto"
    serial_outline_color: str = "#ffffffff"
    serial_text_size_level: int = 1
    mark_same_color_for_all: bool = True
    mark_secondary_editing: int = 1
    mark_toolbar_buttons: str = "geometry,pencil,arrow,text,serial,mosaic,eraser,spotlight"
    mark_remember_last_tool_screenshot: bool = False
    mark_limit_to_selection: bool = True
    mark_disable_wheel_adjust: bool = False
    pencil_cursor_type: int = 3
    max_pencil_width: int = 50
    pencil_shift_mode: int = 0
    pencil_smooth_handwriting: bool = True
    highlighter_default_mode: int = 0
    quick_set_mark_rect: int = 1
    mark_remember_toolbar_selection: bool = False
    quick_mark_padding: int = 0
    text_auto_line_wrap: int = 4
    geometry_control_point_display: int = 2
    serial_arrow_size_level: int = 1
    broken_line_join_style: int = 1
    broken_line_cap_style: int = 1
    arrow_disable_double_click_comment: bool = False
    arrow_disable_curve_control_point: bool = False
    eraser_re_editing: bool = False
    pin_mouse_scale: int = 0x40
    pin_mouse_scale_fine: int = 0x08000040
    pin_mouse_opacity: int = 0x04000040
    pin_mouse_close: int = 0x2
    pin_mouse_copy_and_close: int = 0x0
    pin_mouse_destroy: int = 0x0
    pin_mouse_reset: int = 0x10
    pin_select_roi_region: int = 0x100
    pin_mouse_roi: int = 0x02000002
    pin_move_roi_region: int = 0x02000080
    pin_mouse_copy: int = 0x0
    pin_mouse_copy_text: int = 0x02000004
    pin_mouse_menu: int = 0x4
    pin_mouse_adjust: int = 0x80
    pin_mouse_adjust_ignore_ocr: int = 0x08000080
    capture_function_buttons: str = "translate:0,long_shot:0,record:0,pin:0,save:0,cancel:0,copy:0,ocr:1,ocr_doc:1,ocr_table:1,quick_save:1,latex_ocr:1,win_pin:1,print:2,image_edit:2"
    capture_display_secondary_buttons: bool = True
    theme_mode: int = 0
    mark_remember_last_tool_pin: bool = False
    pin_mouse_mark_bar: int = 0
    pin_mouse_drag_content: int = 0x04000080
    pin_mouse_multi_select: int = 0x04000001
    capture_polygon_corner_radius: int = 5
    watermark_auto_add_screenshot: bool = False
    auto_process_privacy_mosaic: bool = True
    global_mouse_shot_and_pin: int = 0x10000080
    global_mouse_shot_and_copy: int = 0x10000200
    global_mouse_shot_and_ocr: int = 0x10000100
    global_mouse_shot_and_quick_save: int = 0x0
    global_mouse_shot_and_translate: int = 0x0
    global_mouse_shot_and_edit: int = 0x0
    global_mouse_shot_and_save: int = 0x0
    global_mouse_display_mask: bool = False
    global_mouse_ignore_processes: str = ""
    run_after_boot: bool = False
    run_as_admin: bool = False
    explorer_context_menu_mode: int = 1
    app_language: str = "auto"
    upgrade_mode: int = 1
    upgrade_type: int = 0
    upload_crash_information: bool = False
    long_shot_init_action: int = 1
    long_shot_auto_crop: bool = False
    long_shot_respond_shortcuts: bool = True
    save_quick_recording_enabled: bool = False
    save_quick_recording_template: str = ""
    save_quick_recording_conflict: int = 1
    record_fps: int = 24
    record_format: str = "mp4"
    record_show_key_mouse: bool = True
    record_smooth_mouse_track: bool = True
    record_simplify_mouse_animation: bool = False
    record_keyboard_max_history: int = 3
    record_keyboard_keep_time: int = 2
    record_keyboard_max_continue_char: int = 15
    record_exit_after_encode: bool = True
    record_toolbar_display_mode: int = 1
    pin_hide_original_window: bool = False
    global_shortcut_actions: str = ""
    builtin_shortcut_overrides: str = ""

    def __post_init__(self):
        if type(self.element_detection) is bool:
            self.element_detection = 2 if self.element_detection else 0

    @classmethod
    def load(cls):
        defaults = bundle_root() / "config" / "defaults.json"
        values = json.loads(defaults.read_text(encoding="utf-8"))
        path = data_directory() / "settings.json"
        if path.exists():
            values.update(json.loads(path.read_text(encoding="utf-8")))
        settings = cls(**{key: value for key, value in values.items() if key in cls.__dataclass_fields__})
        settings.validate()
        return settings

    def validate(self):
        from core.builtin_shortcuts import parse_builtin_shortcuts
        from core.custom_actions import global_action_bindings

        for name,definition in self.__dataclass_fields__.items():
            value=getattr(self,name)
            if type(value) is not type(definition.default):
                raise ValueError(f'配置项类型无效：{name}')
            if isinstance(value,str) and len(value)>8192:
                raise ValueError(f'配置文本过长：{name}')
        global_action_bindings(
            self.capture_hotkey, self.pin_hotkey, self.translate_hotkey, self.global_shortcut_actions,
        )
        parse_builtin_shortcuts(self.builtin_shortcut_overrides)
        if not isinstance(self.shortcuts_disabled, bool):
            raise ValueError("禁用快捷键开关必须为布尔值")
        from core.tray_actions import TrayAction
        for action in (self.tray_single_action, self.tray_double_action, self.tray_middle_action):
            if type(action) is not int or action not in tuple(TrayAction):
                raise ValueError("未知托盘点击动作")
        if not isinstance(self.theme_font, str) or not self.theme_font.strip() or len(self.theme_font) > 128:
            raise ValueError("主题字体必须为有效的字体名称")
        if type(self.desktop_toolbar_mode) is not int or self.desktop_toolbar_mode not in (0, 1, 2):
            raise ValueError("未知桌面工具栏显示模式")
        if type(self.desktop_idle_opacity) is not int or not 10 <= self.desktop_idle_opacity <= 100:
            raise ValueError("空闲透明度必须在 10～100 之间")
        for field in ('desktop_always_show', 'desktop_more', 'desktop_always_hide', 'desktop_hide_processes'):
            value = getattr(self, field)
            if not isinstance(value, str) or len(value) > 8192 or any(ord(c) < 32 for c in value):
                raise ValueError("桌面工具配置无效")
        if not isinstance(self.desktop_hide_fullscreen, bool) or not isinstance(self.desktop_hide_screenshot, bool):
            raise ValueError("桌面工具隐藏开关必须为布尔值")
        if any(ord(char) < 32 or char in "'\"{};\\" for char in self.theme_font):
            raise ValueError("主题字体包含无效字符")
        if type(self.capture_screenshot_mode) is not int or self.capture_screenshot_mode not in (0, 1, 2):
            raise ValueError("未知截图模式")
        if type(self.capture_hdr_filter) is not int or self.capture_hdr_filter not in (2, 3):
            raise ValueError("未知 HDR 截图滤镜")
        from core.copy_zoom import VALID_ZOOM_OUT_ON_COPY

        if (
            type(self.capture_zoom_out_on_copy) is not int
            or self.capture_zoom_out_on_copy not in VALID_ZOOM_OUT_ON_COPY
        ):
            raise ValueError("未知高分屏复制缩放比例")
        if self.capture_backend not in ("auto", "dxcam", "qt"):
            raise ValueError("未知抓屏后端")
        if self.capture_directory:
            require_storage_path(self.capture_directory, "截图保存目录")
        if type(self.element_detection) is not int or self.element_detection not in (0, 1, 2):
            raise ValueError("智能选区探测模式无效")
        if type(self.capture_qrcode_detect) is not int or self.capture_qrcode_detect not in (0, 1, 2, 3):
            raise ValueError("二维码检测模式无效")
        from core.measurements import MeasurementOptions

        MeasurementOptions(self.information_unit, self.information_show_position, self.information_show_unit)
        from core.magnifier import MagnifierOptions

        MagnifierOptions.from_settings(self)
        if not isinstance(self.max_capture_pixels, int) or not 1 <= self.max_capture_pixels <= 200_000_000:
            raise ValueError("像素上限必须在 1～200000000 之间")
        if self.glass_effect not in VALID_GLASS_EFFECTS:
            raise ValueError("未知面板视觉材质模式")
        import re
        if self.capture_border_color_mode not in ('auto','color'):
            raise ValueError('未知选区边框颜色模式')
        if self.serial_outline_color_mode not in ('auto', 'color'):
            raise ValueError('未知序号前景色模式')
        for field,label in (('theme_color','主题颜色'),('tray_icon_color','托盘图标颜色'),('capture_border_color','选区颜色'),('capture_mask_color','截图遮罩颜色'),
                            ('pin_lock_color','锁定贴图颜色'),('pin_through_shadow_color','穿透阴影颜色'),
                            ('serial_outline_color','序号前景色')):
            value=getattr(self,field)
            if not isinstance(value,str) or re.fullmatch(r'#[0-9a-fA-F]{8}',value) is None:
                raise ValueError(f'{label}必须为 #AARRGGBB')
        if not isinstance(self.tray_icon_mode, str) or not self.tray_icon_mode.strip():
            raise ValueError('托盘图标模式无效')
        if self.tray_icon_mode not in ('auto', 'src', 'color', 'hide'):
            if any(ord(c) < 32 for c in self.tray_icon_mode):
                raise ValueError('自定义托盘图标路径无效')
            require_storage_path(self.tray_icon_mode, '自定义托盘图标路径')
        if self.color_dialog_style not in (0,1):
            raise ValueError('未知颜色对话框样式')
        if type(self.theme_mode) is not int or self.theme_mode not in (0, 1, 2):
            raise ValueError('未知主题模式')
        if type(self.toolbar_icon_size) is not int or self.toolbar_icon_size not in (0, 1, 2):
            raise ValueError('未知工具栏图标大小')
        if type(self.serial_text_size_level) is not int or self.serial_text_size_level not in (0, 1, 2):
            raise ValueError('未知序号文字大小档位')
        if type(self.pencil_cursor_type) is not int or self.pencil_cursor_type not in (1, 2, 3):
            raise ValueError('未知画笔光标样式')
        if type(self.pencil_shift_mode) is not int or self.pencil_shift_mode not in (0, 1, 2, 3, 4, 5):
            raise ValueError('未知画笔 Shift 绘制模式')
        if type(self.highlighter_default_mode) is not int or self.highlighter_default_mode not in (0, 1):
            raise ValueError('未知荧光笔默认模式')
        if type(self.quick_set_mark_rect) is not int or self.quick_set_mark_rect not in (0, 1):
            raise ValueError('未知快速设置标注框模式')
        if type(self.text_auto_line_wrap) is not int or self.text_auto_line_wrap not in (0, 3, 4):
            raise ValueError('未知文字自动换行模式')
        if type(self.geometry_control_point_display) is not int or self.geometry_control_point_display not in (0, 1, 2):
            raise ValueError('未知圆角控制点显示模式')
        if type(self.serial_arrow_size_level) is not int or self.serial_arrow_size_level not in (0, 1, 2):
            raise ValueError('未知序号箭头大小档位')
        if type(self.broken_line_join_style) is not int or self.broken_line_join_style not in (0, 1):
            raise ValueError('未知折线连接样式')
        if type(self.broken_line_cap_style) is not int or self.broken_line_cap_style not in (0, 1):
            raise ValueError('未知折线端点样式')
        if type(self.mark_secondary_editing) is not int or self.mark_secondary_editing not in (0, 1, 2, 4):
            raise ValueError('未知标注二次编辑模式')
        from core.annotations import parse_mark_toolbar_buttons
        parse_mark_toolbar_buttons(self.mark_toolbar_buttons, strict=True)
        from core.capture_function_buttons import parse_capture_function_buttons
        parse_capture_function_buttons(self.capture_function_buttons, strict=True)
        from core.mouse_actions import (
            GLOBAL_MOUSE_ACTION_SPECS,
            PIN_MOUSE_ACTION_KINDS,
            MouseActionKind,
            validate_mouse_action,
        )
        for mouse_field, mouse_kind in PIN_MOUSE_ACTION_KINDS.items():
            validate_mouse_action(getattr(self, mouse_field), mouse_kind)
        for gm_field, _gm_label, _gm_target, _gm_default in GLOBAL_MOUSE_ACTION_SPECS:
            validate_mouse_action(getattr(self, gm_field), MouseActionKind.DRAG, modifier_required=True)
        from core.global_mouse import parse_ignore_process_list
        parse_ignore_process_list(self.global_mouse_ignore_processes, strict=True)
        if self.save_dialog_style not in (0,1):
            raise ValueError('未知保存对话框样式')
        if self.pin_restore_order not in (0,1):
            raise ValueError('未知贴图恢复顺序')
        if self.pin_position not in (0,1,2,3):
            raise ValueError('未知贴图显示位置')
        if self.capture_auxiliary_timing not in (0, 1, 2):
            raise ValueError('未知辅助线显示时机')
        for name,label,minimum,maximum in (
            ('capture_detection_padding','元素探测边距',-50,999),
            ('capture_polygon_corner_radius','多边形圆角半径',0,10),
            ('capture_history_screenshots_limit','历史截图保留数量',0,99999),
            ('capture_history_areas_limit','历史截图区域保留数量',0,99999),
            ('capture_border_width','选区边框宽度',0,20),('capture_anchor_display','锚点显示',0,2),
            ('capture_auxiliary_lines','辅助线项目',0,31),
            ('capture_sound_timing','音效播放时机',0,31),
            ('capture_wheel_functions','截图滚轮功能',0,3),
            ('pin_lock_type','锁定时禁止的操作',0,15),
            ('pin_supported_types','支持贴图类型',0,31),
            ('pin_confirmation_flags','贴图二次确认操作',0,15),
            ('pin_wheel_scale_mode','鼠标滚轮缩放模式',0,6),
            ('pin_mid_button_scale_mode','鼠标中键缩放模式',0,6),
            ('pin_repeat_action','重复贴图时的操作',0,3),
            ('pin_replace_action','贴图被替换时的操作',0,2),
            ('pin_title_position','贴图标题位置',0,1),
            ('pin_thumbnail_zoom_mode','缩略图缩放模式',0,1),
            ('pin_default_opacity','贴图默认透明度',10,100),
            ('pin_wheel_step','滚轮缩放步长',1,100),('pin_wheel_fine_step','滚轮微调步长',1,100),
            ('pin_wheel_opacity_step','滚轮透明度步长',1,100),('pin_through_opacity','穿透时最高透明度',10,100),
            ('pin_history_limit','关闭历史保留数量',0,99999),('save_quality','图像质量',0,100),
            ('max_pencil_width','画笔最大宽度',0,999),
            ('quick_mark_padding','快速标注边距',0,999)):
            value=getattr(self,name)
            if type(value) is not int or not minimum<=value<=maximum:
                raise ValueError(f'{label} 必须在 {minimum}–{maximum} 之间')
        for name in ('capture_auto_expand','capture_confirm_close_by_key','capture_shortcut_tips',
                     'capture_show_info','capture_show_magnifier','capture_pin_copy',
                     'capture_paste_after_copy',
                     'pin_show_taskbar_when_unpinned','pin_default_text_selectable','pin_border_resize','pin_show_shadow','pin_show_lock_tips','pin_show_menu_shortcut','pin_through_toolbar',
                     'pin_export_original','pin_auto_shrink','pin_wheel_zoom_in_thumbnail','pin_text_selectable_in_thumbnail','save_write_exif',
                     'serial_auto_update_on_delete','serial_start_from_zero','serial_global_counting',
                     'mark_same_color_for_all','mark_remember_last_tool_screenshot','mark_remember_last_tool_pin',
                     'mark_limit_to_selection','mark_disable_wheel_adjust',
                     'pencil_smooth_handwriting','mark_remember_toolbar_selection',
                     'arrow_disable_double_click_comment','arrow_disable_curve_control_point',
                     'eraser_re_editing','capture_display_secondary_buttons',
                     'watermark_auto_add_screenshot','auto_process_privacy_mosaic',
                     'global_mouse_display_mask',
                     'shortcuts_disable_fullscreen_game','shortcuts_mix_keypad','ignore_copy_macros'):
            if type(getattr(self,name)) is not bool:
                raise ValueError(f'{name} 必须为布尔值')
        if self.save_format not in ('png','tiff','bmp','jpg','webp','avif'):
            raise ValueError('不支持的图像保存格式')
        for key,allowed in (('save_quick_conflict',(0,1)),('save_auto_conflict',(0,1)),
                            ('save_quick_notification_action',(0,1,2)),('save_after_actions',range(4)),
                            ('save_auto_types',range(128)),('save_auto_days',range(1,366)),
                            ('capture_double_action',(16,1,7,6,2,5,9)),('capture_middle_action',(16,1,7,6,2,5,9))):
            if getattr(self,key) not in allowed:
                raise ValueError(f'保存或截图动作设置无效：{key}')
        if self.clipboard_image_file_format not in (-1,0,1,2,3,7,4):
            raise ValueError('未知剪贴板图像文件格式')
        if self.ocr_layout not in (0,1,2) or self.ocr_punctuation not in (0,1,2):
            raise ValueError('文字识别布局或标点设置无效')
        if self.ocr_confirmation not in range(8):
            raise ValueError('文字识别弹窗时机无效')
        from core.ocr_languages import valid_ocr_language
        if not valid_ocr_language(self.ocr_language):
            raise ValueError('文字识别语言无效')
        from core.network_proxy import validate_network_proxy
        validate_network_proxy(self.network_proxy)
        from core.save_paths import DEFAULT_RECORDING_TEMPLATE, formatted_output_path
        root=Path(self.capture_directory) if self.capture_directory else data_directory()/'captures'
        formatted_output_path(self.save_manual_template,root,manual=True)
        formatted_output_path(self.save_quick_template,root)
        formatted_output_path(
            self.save_quick_recording_template,
            root,
            default_template=DEFAULT_RECORDING_TEMPLATE,
            default_ext='mp4',
        )
        formatted_output_path(self.save_auto_template,root/'PixelPinAutoSave')
        if self.translate_provider not in VALID_TRANSLATE_PROVIDERS:
            raise ValueError("未知翻译服务类型")
        if type(self.translate_mode) is not int or self.translate_mode not in VALID_TRANSLATE_MODES:
            raise ValueError("未知翻译模式")
        if type(self.translate_enable_fallback) is not bool:
            raise ValueError("启用回退语言开关必须为布尔值")
        if not isinstance(self.translate_target_lang, str) or not self.translate_target_lang.strip():
            raise ValueError("目标翻译语言无效")
        if not isinstance(self.translate_fallback_lang, str) or not self.translate_fallback_lang.strip():
            raise ValueError("回退翻译语言无效")
        if self.translate_display_mode not in VALID_TRANSLATE_DISPLAY_MODES:
            raise ValueError("未知翻译显示模式")
        for bool_val, label in (
            (self.pin_default_topmost, "贴图默认置顶"),
            (self.translate_topmost, "翻译窗口置顶"),
            (self.youdao_use_custom_key, "自定义有道密钥开关"),
            (self.ai_use_vision, "AI 视觉识图开关"),
            (self.run_after_boot, "开机自动启动开关"),
            (self.run_as_admin, "以管理员身份运行开关"),
            (self.upload_crash_information, "本地崩溃诊断记录开关"),
            (self.long_shot_auto_crop, "长截图方向改变自动裁剪开关"),
            (self.long_shot_respond_shortcuts, "长截图响应快捷键开关"),
        ):
            if not isinstance(bool_val, bool):
                raise ValueError(f"{label}必须为布尔值")
        if (
            type(self.explorer_context_menu_mode) is not int
            or self.explorer_context_menu_mode not in (0, 1, 2)
        ):
            raise ValueError("未知右键菜单模式")
        from core.system_misc import VALID_APP_LANGUAGES, VALID_UPGRADE_MODES, VALID_UPGRADE_TYPES

        if not isinstance(self.app_language, str) or self.app_language not in VALID_APP_LANGUAGES:
            raise ValueError("未知软件界面语言")
        if type(self.upgrade_mode) is not int or self.upgrade_mode not in VALID_UPGRADE_MODES:
            raise ValueError("未知升级检查模式")
        if type(self.upgrade_type) is not int or self.upgrade_type not in VALID_UPGRADE_TYPES:
            raise ValueError("未知升级通道类型")
        from core.long_screenshot import VALID_LONG_SHOT_INIT_ACTIONS

        if (
            type(self.long_shot_init_action) is not int
            or self.long_shot_init_action not in VALID_LONG_SHOT_INIT_ACTIONS
        ):
            raise ValueError("未知长截图初始动作")

        from core.screen_recorder import (
            RECORDING_FORMATS,
            RECORDING_FPS_VALUES,
            VALID_RECORD_TOOLBAR_MODES,
        )

        for rec_bool, rec_label in (
            (self.save_quick_recording_enabled, "启用快速录制开关"),
            (self.record_show_key_mouse, "录屏显示键鼠开关"),
            (self.record_smooth_mouse_track, "平滑鼠标轨迹开关"),
            (self.record_simplify_mouse_animation, "简化鼠标动画开关"),
            (self.record_exit_after_encode, "编码后退出录屏开关"),
            (self.pin_hide_original_window, "窗口贴图隐藏原窗口开关"),
        ):
            if type(rec_bool) is not bool:
                raise ValueError(f"{rec_label}必须为布尔值")
        if (
            type(self.save_quick_recording_conflict) is not int
            or self.save_quick_recording_conflict not in (0, 1)
        ):
            raise ValueError("快速录制重名策略无效")
        if type(self.record_fps) is not int or self.record_fps not in RECORDING_FPS_VALUES:
            raise ValueError("未知录屏帧率")
        if not isinstance(self.record_format, str) or self.record_format not in RECORDING_FORMATS:
            raise ValueError("未知录屏编码格式")
        if (
            type(self.record_toolbar_display_mode) is not int
            or self.record_toolbar_display_mode not in VALID_RECORD_TOOLBAR_MODES
        ):
            raise ValueError("未知录屏工具栏显示模式")
        for rec_field, rec_name, rmin, rmax in (
            ("record_keyboard_max_history", "按键历史记录条数", 1, 10),
            ("record_keyboard_keep_time", "按键显示秒数", 1, 10),
            ("record_keyboard_max_continue_char", "连续字符合并上限", 1, 50),
        ):
            rv = getattr(self, rec_field)
            if type(rv) is not int or not (rmin <= rv <= rmax):
                raise ValueError(f"{rec_name}必须在 {rmin}–{rmax} 之间")

    def save(self):
        self.validate()
        path = data_directory() / "settings.json"
        temporary = path.with_suffix(".json.tmp")
        temporary.write_text(json.dumps(asdict(self), ensure_ascii=False, indent=2), encoding="utf-8")
        temporary.replace(path)

    def capture_path(self):
        raw = Path(self.capture_directory) if self.capture_directory else data_directory() / "captures"
        path = require_storage_path(raw, "截图保存目录")
        path.mkdir(parents=True, exist_ok=True)
        return path
