"""Light, grouped nonmodal configuration; existing fields stay compatible."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
from dataclasses import replace

from PySide6.QtCore import QEvent, QSize, Qt, Signal, QSignalBlocker
from PySide6.QtGui import QFontDatabase,QColor
from PySide6.QtWidgets import (QApplication, QCheckBox, QComboBox, QHBoxLayout,QGridLayout,
                               QLabel, QLineEdit, QListWidget, QListWidgetItem, QSpinBox,
                               QStackedWidget, QVBoxLayout, QWidget, QPushButton, QMessageBox,QFileDialog)

from core.translator import (AI_API_PRESETS, AsyncTranslateRunner, SOURCE_LANGUAGES, TARGET_LANGUAGES)
from core.hdr_capture import HDR_FILTER_CHOICES, has_hdr_monitor
from core.magnifier import MagnifierContent, current_color_format, parse_color_formats
from core.tray_actions import TRAY_ACTION_CHOICES
from core.desktop_tools import MODE_CHOICES
from ui.glass import GlassDialog, GlassCard, glass_stylesheet
from ui.settings_frame import SettingsCaption, client_resize_hit, needs_client_caption
from ui.settings_layout import SettingsCheckBox, SettingsFields, SettingsFlags,SettingsPage, navigation_icon
from ui.theme import THEME_MODE_CHOICES, resolve_effective_dark_mode
from utils.settings import Settings,data_directory
from core.settings_transfer import (
    PROFILE_BACKUP_NAME, export_settings, import_settings, import_with_backup,
)
from core.custom_actions import global_action_bindings
from ui.shortcut_editor import BuiltinShortcutsEditor, GlobalActionsEditor, ShortcutKeyEdit
from ui.save_settings import SaveSettingsSection,CAPTURE_CLICK_CHOICES
from ui.settings_flags import SettingsFlagsCombo
from core.clipboard_policy import COPY_FILE_CHOICES
from ui.ocr_language_button import OcrLanguageButton
from ui.color_mode_selector import (
    ColorModeSelector,
    ColorSelectButton,
    ColorValueSelector,
    TrayIconConfigSelector,
)
from ui.function_buttons_dialog import FunctionButtonsConfigButton
from ui.magnifier_formats import MagnifierFormatsButton
from ui.mark_buttons_dialog import MarkButtonsConfigButton
from ui.mouse_action_selector import MouseActionSelector
from ui.ignore_process_dialog import IgnoreProcessListSelector
from ui.network_proxy_selector import NetworkProxySelector
from ui.system_integration_widgets import RunAsAdminControl
from ui.system_misc_widgets import UpgradeConfigWidget, UpgradeTypeFieldBinding
from core.system_integration import CONTEXT_MENU_CHOICES, is_current_process_admin
from core.system_misc import APP_LANGUAGE_CHOICES
from core.mouse_actions import GLOBAL_MOUSE_ACTION_SPECS, PIN_MOUSE_ACTION_SPECS, MouseActionKind
from core.annotations import (
    BROKEN_LINE_CAP_CHOICES,
    BROKEN_LINE_JOIN_CHOICES,
    GEOMETRY_CONTROL_POINT_CHOICES,
    HIGHLIGHTER_DEFAULT_MODE_CHOICES,
    MARK_SECONDARY_EDITING_CHOICES,
    PENCIL_CURSOR_TYPE_CHOICES,
    PENCIL_SHIFT_MODE_CHOICES,
    QUICK_SET_MARK_CHOICES,
    SERIAL_ARROW_SIZE_CHOICES,
    SERIAL_TEXT_SIZE_CHOICES,
    TEXT_AUTO_WRAP_CHOICES,
)
from core.capture_guides import AuxiliaryItem
from core.copy_zoom import ZOOM_OUT_ON_COPY_CHOICES
from core.pin_confirm import PIN_CONFIRMATION_CHOICES
from core.pin_geometry import PIN_SCALE_MODE_CHOICES, THUMBNAIL_ZOOM_MODE_CHOICES
from core.pin_lock import PIN_LOCK_TYPE_CHOICES
from core.pin_repeat import REPEAT_PIN_ACTION_CHOICES
from core.pin_replace import REPLACE_PIN_ACTION_CHOICES
from core.pin_supported_types import PIN_SUPPORTED_TYPE_CHOICES
from core.pin_title import PIN_TITLE_POSITION_CHOICES
from core.qrcode_detector import QRCODE_DETECT_CHOICES
from core.screenshot_mode import SCREENSHOT_MODE_CHOICES
from core.screenshot_sound import SCREENSHOT_SOUND_TIMING_CHOICES
from core.long_screenshot import LONG_SHOT_INIT_ACTION_CHOICES
from core.screen_recorder import (
    RECORDING_FORMAT_CHOICES,
    RECORDING_FPS_CHOICES,
    RECORD_TOOLBAR_DISPLAY_CHOICES,
)

BASE_BINDINGS={
    'desktop_mode':'desktop_toolbar_mode','theme_font':'theme_font',
    'tray_single':'tray_single_action','tray_double':'tray_double_action','tray_middle':'tray_middle_action',
    'capture':'capture_hotkey','pin':'pin_hotkey','translate':'translate_hotkey','shortcuts_disabled':'shortcuts_disabled',
    'material':'glass_effect','directory':'capture_directory','maximum_pixels':'max_capture_pixels',
    'element_detection':'element_detection','information_unit':'information_unit','show_position':'information_show_position',
    'show_unit':'information_show_unit','color_format':'magnifier_color_format','relative_coords':'magnifier_relative_coords',
    'pin_topmost':'pin_default_topmost','provider':'translate_provider','local_model':'local_model',
    'source_lang':'translate_source_lang','target_lang':'translate_target_lang','fallback_lang':'translate_fallback_lang',
    'display_mode':'translate_display_mode','translate_topmost':'translate_topmost','youdao_custom':'youdao_use_custom_key',
    'youdao_key':'youdao_app_key','youdao_secret':'youdao_app_secret',
    'baidu_key':'baidu_app_id','baidu_secret':'baidu_app_secret',
    'ai_preset':'ai_api_preset',
    'ai_url':'ai_api_base_url','ai_key':'ai_api_key','ai_model':'ai_model','vision':'ai_use_vision',
}


class SettingsDialog(GlassDialog):
    _themed_caption = True
    settings_changed = Signal(object)
    restart_as_admin_requested = Signal()
    check_updates_requested = Signal()

    def __init__(
        self,
        settings,
        parent=None,
        *,
        has_hdr_display=None,
        is_admin=None,
        dev_mode=False,
    ):
        app_inst = QApplication.instance()
        is_offscreen = app_inst is not None and app_inst.platformName() == "offscreen"
        if is_admin is None:
            is_admin = False if is_offscreen else is_current_process_admin()
        self._is_admin = bool(is_admin)
        self._dev_mode = bool(dev_mode)
        if not self._is_admin and settings.run_as_admin:
            settings = replace(settings, run_as_admin=False)
        super().__init__(
            parent,
            settings.glass_effect,
            settings.theme_color,
            dark=resolve_effective_dark_mode(settings.theme_mode),
        )
        if has_hdr_display is None:
            has_hdr_display = False if is_offscreen else has_hdr_monitor()
        self._has_hdr_display = bool(has_hdr_display)
        self.original, self.updated = settings, None
        self._applied = settings
        self._saved = settings
        self._shutdown_close = False
        self._runner = None
        self._probe_id = None
        self._probe_settings = None
        self.setWindowTitle("PixelPin 配置")
        self.setWindowFlag(Qt.WindowType.WindowMinMaxButtonsHint, True)
        self.setWindowFlag(Qt.WindowType.WindowContextHelpButtonHint, False)
        self._client_caption = None
        self.resize(883, 795)
        self.setMinimumSize(768, 600)
        if needs_client_caption():
            self.setWindowFlag(Qt.WindowType.FramelessWindowHint, True)
            self._client_caption = SettingsCaption(self)
            window_layout = QVBoxLayout(self)
            window_layout.setContentsMargins(0, 0, 0, 0)
            window_layout.setSpacing(0)
            window_layout.addWidget(self._client_caption)
            root = QHBoxLayout()
            window_layout.addLayout(root, 1)
        else:
            root = QHBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)
        sidebar = QWidget(self)
        sidebar.setObjectName("settingsSidebar")
        sidebar.setAttribute(Qt.WidgetAttribute.WA_StyledBackground)
        sidebar.setFixedWidth(153)
        sidebar_layout = QVBoxLayout(sidebar)
        sidebar_layout.setContentsMargins(9, 13, 8, 9)
        sidebar_layout.setSpacing(10)
        self.navigation = QListWidget()
        self.navigation.setObjectName("settingsNavigation")
        self.navigation.setIconSize(QSize(20, 20))
        sidebar_layout.addWidget(self.navigation, 1)
        self.restore_button = QPushButton("恢复所有默认设置")
        self.restore_button.setObjectName("restoreSettings")
        self.restore_button.clicked.connect(self.restore_defaults)
        sidebar_layout.addWidget(self.restore_button)
        root.addWidget(sidebar)
        body = QVBoxLayout()
        body.setContentsMargins(0, 0, 0, 0)
        body.setSpacing(0)
        self.pages = QStackedWidget()
        body.addWidget(self.pages, 1)
        root.addLayout(body, 1)
        self._page_widgets = {}
        self.extra_controls={}

        def page(name, title):
            widget = SettingsPage()
            self._page_widgets[name] = widget
            self.pages.addWidget(widget)
            return widget.add_group(title)

        def combo(items, value):
            widget = QComboBox()
            for label, data in items:
                widget.addItem(label, data)
                widget.setItemData(widget.count() - 1, label, Qt.ItemDataRole.ToolTipRole)
            widget.setCurrentIndex(max(0, widget.findData(value)))
            widget.setToolTip(widget.currentText())
            widget.currentTextChanged.connect(widget.setToolTip)
            return widget

        def check(label, value):
            widget = SettingsCheckBox(label)
            widget.setChecked(value)
            return widget

        def extra(key,group,label,minimum=None,maximum=None,choices=None):
            value=getattr(settings,key)
            if choices is not None:
                widget=combo(choices,value)
            elif type(value) is bool:
                widget=check(label,value)
            else:
                widget=QSpinBox()
                widget.setRange(minimum,maximum)
                widget.setValue(value)
            widget.setProperty('settingsField',key)
            self.extra_controls[key]=widget
            group.addRow(widget) if type(value) is bool and choices is None else group.addRow(label,widget)
            return widget

        appearance = page("外观", "外观")
        extra('theme_mode', appearance, '主题模式', choices=THEME_MODE_CHOICES)
        fonts = sorted(set(QFontDatabase.families()) | {settings.theme_font})
        self.theme_font = combo(tuple((font, font) for font in fonts), settings.theme_font)
        appearance.addRow("主题字体", self.theme_font)
        initial_material = "liquid" if settings.glass_effect == "acrylic" else settings.glass_effect
        self.material = combo((("毛玻璃", "liquid"), ("纯色", "solid")), initial_material)
        appearance.addRow("面板材质", self.material)
        note = QLabel("默认采用浅色配色；可按需切换深色模式或跟随系统。")
        note.setWordWrap(True)
        appearance.addRow(note)
        self.theme_color = ColorValueSelector(settings.theme_color, Settings().theme_color)
        self.theme_color.color_button.dialog_style = lambda: self.extra_controls['color_dialog_style'].currentData()
        self.theme_color.color_button.material = lambda: self.material.currentData()
        self.extra_controls['theme_color'] = self.theme_color
        appearance.addRow('主题颜色', self.theme_color)
        self.mask_color=ColorValueSelector(settings.capture_mask_color,Settings().capture_mask_color)
        self.mask_color.color_button.dialog_style=lambda:self.extra_controls['color_dialog_style'].currentData()
        self.mask_color.color_button.material=lambda:self.material.currentData()
        self.extra_controls['capture_mask_color']=self.mask_color
        appearance.addRow('截图未选中区域颜色',self.mask_color)
        for field,label in (('pin_lock_color','锁定贴图颜色'),
                            ('pin_through_shadow_color','鼠标穿透时的阴影颜色')):
            control=ColorValueSelector(getattr(settings,field),getattr(Settings(),field))
            control.color_button.dialog_style=lambda:self.extra_controls['color_dialog_style'].currentData()
            control.color_button.material=lambda:self.material.currentData()
            self.extra_controls[field]=control
            appearance.addRow(label,control)
        self.tray_icon = TrayIconConfigSelector(
            settings.tray_icon_mode,
            settings.tray_icon_color,
            settings.theme_color,
        )
        self.tray_icon.color_button.dialog_style = lambda: self.extra_controls['color_dialog_style'].currentData()
        self.tray_icon.color_button.material = lambda: self.material.currentData()
        self.extra_controls['tray_icon_mode'] = self.tray_icon
        self.extra_controls['tray_icon_color'] = self.tray_icon.color_button
        appearance.addRow('托盘图标', self.tray_icon)
        self.tray_icon.setMaximumWidth(420)
        extra('toolbar_icon_size', appearance, '工具栏图标大小', choices=(('小', 0), ('中', 1), ('大', 2)))
        extra('color_dialog_style',appearance,'颜色对话框样式',choices=(('经典',0),('现代',1)))
        extra('save_dialog_style',appearance,'保存对话框样式',choices=(('经典',0),('现代',1)))
        capture_appearance=self._page_widgets['外观'].add_group('截图')
        extra('capture_border_width',capture_appearance,'选区边框宽度',0,20)
        self.border_color=ColorModeSelector(settings.capture_border_color_mode,settings.capture_border_color)
        self.border_color.color_button.dialog_style=lambda:self.extra_controls['color_dialog_style'].currentData()
        self.border_color.color_button.material=lambda:self.material.currentData()
        self.extra_controls['capture_border_color_mode']=self.border_color
        self.extra_controls['capture_border_color']=self.border_color.color_button
        capture_appearance.addRow('选区边框颜色',self.border_color)
        extra('capture_anchor_display',capture_appearance,'锚点显示',
              choices=(('禁用',0),('显示四个方向',1),('显示八个方向',2)))
        extra('capture_switch_animation',capture_appearance,'显示选区框切换动画')

        selection = page("截图", "选区与信息栏")
        self.element_detection = combo((("不探测", 0), ("仅窗口", 1), ("探测界面元素", 2)), settings.element_detection)
        self.information_unit = combo((("物理像素 px", "px"), ("屏幕缩放后 dp", "dp")), settings.information_unit)
        self.show_position = check("显示位置", settings.information_show_position)
        self.show_unit = check("显示单位", settings.information_show_unit)
        self.color_format = combo((), settings.magnifier_color_format)
        self.relative_coords = check("使用相对坐标", settings.magnifier_relative_coords)
        selection.addRow("智能选区", self.element_detection)
        extra('capture_detection_padding', selection, '元素探测边距', -50, 999)
        extra('capture_auto_expand', selection, '在选区外点击时自动扩展选区')
        extra('capture_confirm_close_by_key', selection, '按键关闭截图时需确认')
        for name, widget in (("尺寸单位", self.information_unit),
                             ("信息栏", self.show_position), ("", self.show_unit)):
            selection.addRow(name, widget)
        extra('capture_auxiliary_timing', selection, '显示辅助线',
              choices=(('不显示', 0), ('按 Alt 显示', 1), ('始终显示', 2)))
        auxiliary_choices = (
            ('鼠标指示线', int(AuxiliaryItem.MOUSE_LINE)),
            ('选区中心线', int(AuxiliaryItem.SELECTION_CENTER)),
            ('选区边界线', int(AuxiliaryItem.SELECTION_BORDER)),
            ('放大镜', int(AuxiliaryItem.MAGNIFIER)),
            ('三分法网格', int(AuxiliaryItem.THIRDS_GRID)),
        )
        auxiliary_lines = SettingsFlagsCombo(auxiliary_choices, settings.capture_auxiliary_lines)
        self.extra_controls['capture_auxiliary_lines'] = auxiliary_lines
        selection.addRow('辅助线', auxiliary_lines)
        extra('capture_show_info',selection,'显示信息栏')
        extra('capture_show_magnifier',selection,'显示放大镜')
        extra('capture_shortcut_tips', selection, '显示快捷键提示')
        extra('capture_qrcode_detect', selection, '二维码识别模式', choices=QRCODE_DETECT_CHOICES)
        extra('capture_history_screenshots_limit', selection, '历史截图数量', 0, 99999)
        extra('capture_history_areas_limit', selection, '历史截图区域数量', 0, 99999)
        magnifier = self._page_widgets['截图'].add_group('放大镜')
        magnifier_choices = (
            ('网格线', MagnifierContent.GRID), ('十字线', MagnifierContent.CROSS),
            ('中心线', MagnifierContent.CENTER), ('选区边框', MagnifierContent.SELECTION_BORDER),
            ('选区锚点', MagnifierContent.SELECTION_HANDLES), ('标注内容', MagnifierContent.ANNOTATIONS),
            ('标注控制线', MagnifierContent.ANNOTATION_GUIDES), ('鼠标坐标', MagnifierContent.COORDINATES),
        )
        flags = SettingsFlagsCombo(tuple((label, int(flag)) for label, flag in magnifier_choices),
                                  settings.magnifier_content)
        self.extra_controls['magnifier_content'] = flags
        magnifier.addRow('放大内容', flags)
        extra('magnifier_power', magnifier, '放大倍率', 1, 100)
        extra('magnifier_shortcut_tips', magnifier, '显示放大镜快捷提示')
        grid = ColorValueSelector(settings.magnifier_grid_color, Settings().magnifier_grid_color)
        grid.color_button.dialog_style = lambda: self.extra_controls['color_dialog_style'].currentData()
        grid.color_button.material = lambda: self.material.currentData()
        self.extra_controls['magnifier_grid_color'] = grid
        magnifier.addRow('网格线颜色', grid)
        extra('magnifier_smooth_zoom', magnifier, '平滑放大画面')
        self.magnifier_formats = MagnifierFormatsButton(settings.magnifier_color_formats)
        self.extra_controls['magnifier_color_formats'] = self.magnifier_formats
        magnifier.addRow('取色格式', self.magnifier_formats)
        magnifier.addRow('当前取色格式', self.color_format)
        magnifier.addRow('坐标', self.relative_coords)
        self._refresh_color_formats(settings.magnifier_color_format)
        self.magnifier_formats.valueChanged.connect(self._apply_color_formats)
        extra('capture_pin_copy',selection,'贴图时同时复制到剪贴板')
        extra('capture_paste_after_copy', selection, '复制截图后粘贴到输入焦点')
        extra(
            'capture_zoom_out_on_copy',
            selection,
            '高分屏下复制图像缩放到',
            choices=ZOOM_OUT_ON_COPY_CHOICES,
        )
        extra('capture_screenshot_mode', selection, '截图模式', choices=SCREENSHOT_MODE_CHOICES)
        hdr_filter = extra('capture_hdr_filter', selection, 'HDR 截图滤镜', choices=HDR_FILTER_CHOICES)
        hdr_filter._settings_row.setVisible(self._has_hdr_display)
        if hdr_filter._settings_separator is not None:
            hdr_filter._settings_separator.setVisible(self._has_hdr_display)
        sound_timing = SettingsFlagsCombo(SCREENSHOT_SOUND_TIMING_CHOICES, settings.capture_sound_timing)
        self.extra_controls['capture_sound_timing'] = sound_timing
        selection.addRow('音效播放时机', sound_timing)
        wheel=SettingsFlags((('切换智能选区层级',1),('调整选区大小',2)),settings.capture_wheel_functions)
        self.extra_controls['capture_wheel_functions']=wheel
        selection.addRow('滚轮功能',wheel)
        extra('capture_double_action',selection,'左键双击动作',choices=CAPTURE_CLICK_CHOICES)
        extra('capture_middle_action',selection,'中键点击动作',choices=CAPTURE_CLICK_CHOICES)
        self.function_buttons = FunctionButtonsConfigButton(settings.capture_function_buttons, self)
        self.function_buttons.material = lambda: self.material.currentData()
        self.function_buttons.theme_color_provider = lambda: self.theme_color.value()
        self.extra_controls['capture_function_buttons'] = self.function_buttons
        selection.addRow('调整功能按钮', self.function_buttons)
        extra('capture_display_secondary_buttons', selection, '显示二级按钮区域')
        polygon_group = self._page_widgets['截图'].add_group('多边形截图')
        extra('capture_polygon_corner_radius', polygon_group, '多边形圆角半径', 0, 10)
        long_shot_group = self._page_widgets['截图'].add_group('长截图')
        extra(
            'long_shot_init_action',
            long_shot_group,
            '进入长截图后',
            choices=LONG_SHOT_INIT_ACTION_CHOICES,
        )
        extra('long_shot_auto_crop', long_shot_group, '滚动方向改变时自动裁剪')
        extra('long_shot_respond_shortcuts', long_shot_group, '响应快捷键')
        dynamic_group = self._page_widgets['截图'].add_group('动态截图')
        extra('record_exit_after_encode', dynamic_group, '编码完成后退出录屏')
        extra(
            'record_toolbar_display_mode',
            dynamic_group,
            '录制时工具栏显示模式',
            choices=RECORD_TOOLBAR_DISPLAY_CHOICES,
        )
        extra('record_fps', dynamic_group, '默认录制帧率', choices=RECORDING_FPS_CHOICES)
        extra('record_format', dynamic_group, '默认导出格式', choices=RECORDING_FORMAT_CHOICES)
        extra('record_show_key_mouse', dynamic_group, '默认显示按键与鼠标点击')
        extra('record_smooth_mouse_track', dynamic_group, '平滑鼠标轨迹')
        extra('record_simplify_mouse_animation', dynamic_group, '简化鼠标点击动画')
        extra('record_keyboard_max_history', dynamic_group, '按键历史记录条数', 1, 10)
        extra('record_keyboard_keep_time', dynamic_group, '按键显示停留时间（秒）', 1, 10)
        extra('record_keyboard_max_continue_char', dynamic_group, '连续字符键最大合并数', 1, 50)

        mark_general = page("标注", "标注")
        extra('mark_same_color_for_all', mark_general, '所有标注工具使用相同颜色')
        extra('mark_secondary_editing', mark_general, '标注二次编辑', choices=MARK_SECONDARY_EDITING_CHOICES)
        extra('quick_set_mark_rect', mark_general, '快速设置标注框', choices=QUICK_SET_MARK_CHOICES)
        extra('pencil_cursor_type', mark_general, '画笔光标样式', choices=PENCIL_CURSOR_TYPE_CHOICES)
        extra('max_pencil_width', mark_general, '画笔最大宽度', 0, 999)
        extra('mark_remember_last_tool_pin', mark_general, '记住贴图中上次使用的标注工具')
        extra('mark_remember_last_tool_screenshot', mark_general, '记住截图中上次使用的标注工具')
        extra('mark_limit_to_selection', mark_general, '限制标注内容在选区内')
        extra('mark_remember_toolbar_selection', mark_general, '记住工具栏工具选择')
        self.mark_buttons = MarkButtonsConfigButton(settings.mark_toolbar_buttons, self)
        self.mark_buttons.material = lambda: self.material.currentData()
        self.mark_buttons.theme_color_provider = lambda: self.theme_color.value()
        self.extra_controls['mark_toolbar_buttons'] = self.mark_buttons
        mark_general.addRow('调整标注按钮', self.mark_buttons)
        extra('mark_disable_wheel_adjust', mark_general, '禁止使用鼠标滚轮调整标注工具')
        extra('quick_mark_padding', mark_general, '快速标注边距', 0, 999)

        geometry_group = self._page_widgets["标注"].add_group("几何")
        extra('geometry_control_point_display', geometry_group, '圆角控制点显示', choices=GEOMETRY_CONTROL_POINT_CHOICES)

        serial_group = self._page_widgets["标注"].add_group("序号")
        extra('serial_auto_update_on_delete', serial_group, '删除序号项时自动更新其他序号')
        extra('serial_start_from_zero', serial_group, '序号默认从 0 开始')
        extra('serial_global_counting', serial_group, '全局序号递增编号')
        self.serial_outline = ColorModeSelector(settings.serial_outline_color_mode, settings.serial_outline_color)
        self.serial_outline.color_button.dialog_style = lambda: self.extra_controls['color_dialog_style'].currentData()
        self.serial_outline.color_button.material = lambda: self.material.currentData()
        self.extra_controls['serial_outline_color_mode'] = self.serial_outline
        self.extra_controls['serial_outline_color'] = self.serial_outline.color_button
        serial_group.addRow('序号前景色', self.serial_outline)
        extra('serial_text_size_level', serial_group, '序号文字大小', choices=SERIAL_TEXT_SIZE_CHOICES)
        extra('serial_arrow_size_level', serial_group, '序号箭头大小', choices=SERIAL_ARROW_SIZE_CHOICES)

        pencil_group = self._page_widgets["标注"].add_group("画笔")
        extra('pencil_shift_mode', pencil_group, '按住 Shift 时的画笔绘制模式', choices=PENCIL_SHIFT_MODE_CHOICES)
        extra('pencil_smooth_handwriting', pencil_group, '平滑手写')

        broken_line_group = self._page_widgets["标注"].add_group("折线")
        extra('broken_line_join_style', broken_line_group, '折线连接样式', choices=BROKEN_LINE_JOIN_CHOICES)
        extra('broken_line_cap_style', broken_line_group, '折线端点样式', choices=BROKEN_LINE_CAP_CHOICES)

        arrow_group = self._page_widgets["标注"].add_group("箭头")
        extra('arrow_disable_double_click_comment', arrow_group, '双击箭头禁止添加备注')
        extra('arrow_disable_curve_control_point', arrow_group, '隐藏曲线控制点')

        highlighter_group = self._page_widgets["标注"].add_group("荧光笔")
        extra('highlighter_default_mode', highlighter_group, '默认模式', choices=HIGHLIGHTER_DEFAULT_MODE_CHOICES)

        text_group = self._page_widgets["标注"].add_group("文字")
        extra('text_auto_line_wrap', text_group, '自动换行模式', choices=TEXT_AUTO_WRAP_CHOICES)

        eraser_group = self._page_widgets["标注"].add_group("橡皮擦")
        extra('eraser_re_editing', eraser_group, '橡皮擦启用二次编辑')

        watermark_group = self._page_widgets["标注"].add_group("水印")
        extra('watermark_auto_add_screenshot', watermark_group, '截图时自动添加水印')
        self.watermark_template_button = QPushButton(self)
        self.watermark_template_button.setObjectName("editWatermarkTemplateButton")
        self.watermark_template_button.clicked.connect(self._edit_default_watermark_template)
        self._refresh_watermark_template_button()
        watermark_group.addRow('默认水印内容', self.watermark_template_button)

        auto_mosaic_group = self._page_widgets["标注"].add_group("自动马赛克")
        extra('auto_process_privacy_mosaic', auto_mosaic_group, '自动处理隐私马赛克')

        pin = page("贴图", "贴图")
        supported_types = SettingsFlagsCombo(PIN_SUPPORTED_TYPE_CHOICES, settings.pin_supported_types)
        self.extra_controls['pin_supported_types'] = supported_types
        pin.addRow('支持贴图类型', supported_types)
        self.pin_topmost = check("新贴图默认置顶", settings.pin_default_topmost)
        pin.addRow(self.pin_topmost)
        extra('pin_show_taskbar_when_unpinned', pin, '取消置顶时显示任务栏图标')
        extra('pin_default_opacity',pin,'贴图窗口默认透明度 (%)',10,100)
        extra('pin_export_original',pin,'保存或复制时的图像',choices=(('显示的图像',False),('原始图像',True)))
        extra('pin_show_shadow',pin,'显示窗口阴影')
        extra('pin_border_resize',pin,'使用边框控制窗口大小')
        lock_type = SettingsFlagsCombo(PIN_LOCK_TYPE_CHOICES, settings.pin_lock_type)
        self.extra_controls['pin_lock_type'] = lock_type
        pin.addRow('锁定时禁止的操作', lock_type)
        extra('pin_show_lock_tips', pin, '显示锁定提示')
        extra('pin_show_menu_shortcut', pin, '显示菜单快捷键')
        pin_confirm = SettingsFlagsCombo(PIN_CONFIRMATION_CHOICES, settings.pin_confirmation_flags)
        self.extra_controls['pin_confirmation_flags'] = pin_confirm
        pin.addRow('需要二次确认的操作', pin_confirm)
        extra('pin_auto_shrink',pin,'贴图过大时自动缩小')
        extra('pin_position', pin, '贴图显示位置',
              choices=(('截图原位置',0),('鼠标位置',1),('主屏幕居中',2),('鼠标屏幕居中',3)))
        extra('pin_repeat_action', pin, '重复贴图时', choices=REPEAT_PIN_ACTION_CHOICES)
        extra('pin_replace_action', pin, '当贴图被替换时', choices=REPLACE_PIN_ACTION_CHOICES)
        extra('pin_title_position', pin, '标题位置', choices=PIN_TITLE_POSITION_CHOICES)
        extra('pin_ensure_displayed', pin, '自动调整贴图至可见')
        extra('pin_hide_on_shake', pin, '摇晃时隐藏其他贴图')
        extra('pin_keep_hidden_on_new', pin, '新建贴图时保持其他贴图隐藏')
        extra('pin_default_text_selectable', pin, '默认可选择贴图上的文字')
        extra('pin_wheel_zoom_in_thumbnail', pin, '缩略图模式下启用滚轮缩放')
        extra('pin_text_selectable_in_thumbnail', pin, '缩略图模式下允许选择文字')
        extra('pin_thumbnail_zoom_mode', pin, '缩略图缩放模式', choices=THUMBNAIL_ZOOM_MODE_CHOICES)
        extra('pin_wheel_step',pin,'滚轮缩放步长 (%)',1,100)
        extra('pin_wheel_fine_step',pin,'滚轮微调缩放步长 (%)',1,100)
        extra('pin_wheel_opacity_step',pin,'滚轮调整透明度步长 (%)',1,100)
        extra('pin_wheel_scale_mode', pin, '鼠标滚轮缩放模式', choices=PIN_SCALE_MODE_CHOICES)
        extra('pin_mid_button_scale_mode', pin, '鼠标中键缩放模式', choices=PIN_SCALE_MODE_CHOICES)
        extra('pin_through_opacity',pin,'鼠标穿透时的最高透明度 (%)',10,100)
        extra('pin_through_toolbar',pin,'鼠标穿透时显示工具栏')
        help_pin = QLabel("滚轮缩放，Ctrl+滚轮调整透明度；Shift+双击切换缩略图。\n锁定、穿透和关闭历史也可从贴图菜单管理。")
        help_pin.setWordWrap(True)
        pin.addRow(help_pin)
        history = self._page_widgets['贴图'].add_group('贴图历史')
        extra('pin_restore_on_startup', history, '启动时恢复未关闭贴图')
        extra('pin_restore_order', history, '恢复顺序',
              choices=(('最近关闭',0),('最近创建',1)))
        history_limit = extra('pin_history_limit', history, '关闭历史保留数量', 0, 99999)
        history_limit.setKeyboardTracking(False)
        history_limit.setSpecialValueText('不保留')
        window_pin_group = self._page_widgets['贴图'].add_group('窗口贴图')
        extra('pin_hide_original_window', window_pin_group, '隐藏原窗口')

        system = page("系统", "系统")
        extra('app_language', system, '语言', choices=APP_LANGUAGE_CHOICES)
        extra('run_after_boot', system, '开机自动启动')
        extra('explorer_context_menu_mode', system, '右键菜单模式', choices=CONTEXT_MENU_CHOICES)
        self.desktop_mode = combo(MODE_CHOICES, settings.desktop_toolbar_mode)
        system.addRow('桌面工具栏显示', self.desktop_mode)
        self.run_as_admin_control = RunAsAdminControl(settings.run_as_admin, is_admin=self._is_admin)
        self.extra_controls['run_as_admin'] = self.run_as_admin_control
        system.addRow(self.run_as_admin_control)
        extra('ignore_copy_macros', system, '忽略复制按键宏')
        self._desktop_dialog = None
        clipboard=self._page_widgets['系统'].add_group('剪贴板')
        extra('clipboard_image_file_format',clipboard,'复制图像为文件',choices=COPY_FILE_CHOICES)
        recognition=self._page_widgets['系统'].add_group('文字识别')
        extra('ocr_layout',recognition,'文本布局',choices=(('自动',0),('移除换行',1),('多行',2)))
        confirm=SettingsFlagsCombo((('截图',1),('复制选定文本',2),('复制所有文本',4)),settings.ocr_confirmation)
        self.extra_controls['ocr_confirmation']=confirm
        recognition.addRow('显示对话框时机',confirm)
        extra('ocr_punctuation',recognition,'标点处理',choices=(('无动作',0),('转为半角',1),('转为全角',2)))
        self.ocr_language=OcrLanguageButton(settings.ocr_language)
        self.extra_controls['ocr_language']=self.ocr_language
        self.ocr_language_catalog_button=QPushButton('语言包管理')
        self.ocr_language_catalog_button.clicked.connect(self.ocr_language.open_catalog_dialog)
        ocr_lang_row=QWidget()
        ocr_lang_layout=QHBoxLayout(ocr_lang_row)
        ocr_lang_layout.setContentsMargins(0,0,0,0)
        ocr_lang_layout.setSpacing(8)
        ocr_lang_layout.addWidget(self.ocr_language)
        ocr_lang_layout.addWidget(self.ocr_language_catalog_button)
        ocr_lang_layout.addStretch()
        recognition.addRow('语言',ocr_lang_row)
        self.ocr_language._settings_label=getattr(ocr_lang_row,'_settings_label',None)
        self.finished.connect(self.ocr_language.shutdown)
        extra('ocr_remove_spaces',recognition,'移除空格')
        tray_options = self._page_widgets['系统'].add_group('任务栏托盘')
        system_page=self._page_widgets['系统']
        tray_heading=system_page.body.itemAt(system_page.body.count()-2).widget()
        tray_choices = tuple((label, int(action)) for label, action in TRAY_ACTION_CHOICES)
        self.tray_single = combo(tray_choices, settings.tray_single_action)
        self.tray_double = combo(tray_choices, settings.tray_double_action)
        self.tray_middle = combo(tray_choices, settings.tray_middle_action)
        for label, control in (("单击动作", self.tray_single), ("双击动作", self.tray_double),
                               ("中键动作", self.tray_middle)):
            tray_options.addRow(label, control)
        translation = self._page_widgets["系统"].add_group("翻译")
        self.provider = combo(
            (
                ("有道图片翻译（有道智云）", "youdao"),
                ("百度图片翻译（百度翻译开放平台）", "baidu"),
                ("AI 大模型翻译（GPT / DeepSeek 等）", "ai"),
                ("本地 Ollama（离线免费）", "local"),
            ),
            settings.translate_provider,
        )
        self.source_lang = combo(tuple((label, value) for value, label in SOURCE_LANGUAGES), settings.translate_source_lang)
        self.target_lang = combo(tuple((label, value) for value, label in TARGET_LANGUAGES), settings.translate_target_lang)
        self.fallback_lang = combo(tuple((label, value) for value, label in TARGET_LANGUAGES), settings.translate_fallback_lang)
        self.enable_fallback = check("启用回退语言", settings.translate_enable_fallback)
        self.extra_controls['translate_enable_fallback'] = self.enable_fallback
        self.fallback_lang.setEnabled(self.enable_fallback.isChecked())
        self.enable_fallback.toggled.connect(self.fallback_lang.setEnabled)
        fallback_container = QWidget()
        fallback_layout = QHBoxLayout(fallback_container)
        fallback_layout.setContentsMargins(0, 0, 0, 0)
        fallback_layout.setSpacing(8)
        fallback_layout.addWidget(self.enable_fallback)
        self.fallback_lang.setFixedWidth(156)
        fallback_layout.addWidget(self.fallback_lang)
        fallback_layout.addStretch()
        self._fallback_container = fallback_container
        self.display_mode = combo((("原图覆盖", "overlay"), ("双语对照", "bilingual")), settings.translate_display_mode)
        self.translate_topmost = check("翻译窗口置顶", settings.translate_topmost)
        # Legacy separate-result preferences are retained for TranslateWindow view switching.
        for control in (self.display_mode, self.translate_topmost):
            control.setParent(self)
            control.hide()
        self.vision = check("使用支持图像的模型辅助翻译", settings.ai_use_vision)
        self.vision.setToolTip("关闭时仅发送已识别的文字。开启后，图像也会发送到所选的视觉模型。")
        translation.addRow("翻译服务", self.provider)
        translation.addRow("原文语言", self.source_lang)
        translation.addRow("目标语言", self.target_lang)
        extra('translate_mode', translation, '翻译模式', choices=(('图片转文字', 1), ('图片转图片', 2)))
        translation.addRow("同语言时改译为", fallback_container)
        fallback_container.setMaximumWidth(360)
        self.fallback_lang._settings_label = fallback_container._settings_label
        fallback_hint = QLabel("当源语言与目标语言相同时，自动翻译为回退语言。")
        fallback_hint.setWordWrap(True)
        fallback_hint.setStyleSheet("color:#888888;font-size:12px;")
        translation.addRow(fallback_hint)
        translation.addRow("图像翻译", self.vision)
        self.local_section = SettingsFields()
        local_form = self.local_section
        self.local_model = QLineEdit(settings.local_model)
        local_form.addRow("本地模型", self.local_model)
        local_hint = QLabel("需先在本机运行 Ollama，并准备所选模型。")
        local_hint.setWordWrap(True)
        local_form.addRow(local_hint)
        translation.addRow(self.local_section)

        self.youdao_section = SettingsFields()
        youdao = self.youdao_section
        self.youdao_custom = check("使用自有智云密钥", settings.youdao_use_custom_key)
        self.youdao_key = QLineEdit(settings.youdao_app_key)
        self.youdao_secret = QLineEdit(settings.youdao_app_secret)
        for field in (self.youdao_key, self.youdao_secret):
            field.setEchoMode(QLineEdit.EchoMode.Password)
            field.textEdited.connect(self._auto_enable_youdao_custom)
        youdao.addRow(self.youdao_custom)
        youdao.addRow("APP ID", self.youdao_key)
        youdao.addRow("Secret Key", self.youdao_secret)
        youdao_hint = QLabel("请为有道智云应用开通「图片翻译」并填写 APP ID 与密钥。截图时提交所选图像，连通性测试提交内置小图。")
        youdao_hint.setWordWrap(True)
        youdao_hint.setStyleSheet("color:#888888;font-size:12px;")
        youdao.addRow(youdao_hint)
        translation.addRow(self.youdao_section)

        self.baidu_section = SettingsFields()
        baidu = self.baidu_section
        self.baidu_key = QLineEdit(settings.baidu_app_id)
        self.baidu_secret = QLineEdit(settings.baidu_app_secret)
        for field in (self.baidu_key, self.baidu_secret):
            field.setEchoMode(QLineEdit.EchoMode.Password)
        baidu.addRow("APP ID", self.baidu_key)
        baidu.addRow("密钥 (Secret Key)", self.baidu_secret)
        baidu_hint = QLabel("请在百度翻译开放平台开通「图片翻译」并填写 APP ID 与密钥。截图时提交所选图像，连通性测试提交内置小图。")
        baidu_hint.setWordWrap(True)
        baidu_hint.setStyleSheet("color:#888888;font-size:12px;")
        baidu.addRow(baidu_hint)
        translation.addRow(self.baidu_section)

        self.ai_section = SettingsFields()
        ai = self.ai_section
        self.ai_preset = combo(tuple((label, code) for code, label, _, _ in AI_API_PRESETS), settings.ai_api_preset)
        self.ai_url = QLineEdit(settings.ai_api_base_url)
        self.ai_key = QLineEdit(settings.ai_api_key)
        self.ai_key.setEchoMode(QLineEdit.EchoMode.Password)
        self.ai_model = QLineEdit(settings.ai_model)
        for name, widget in (("AI 厂商预设", self.ai_preset), ("Base URL", self.ai_url), ("API Key", self.ai_key), ("模型", self.ai_model)):
            ai.addRow(name, widget)
        translation.addRow(self.ai_section)
        self.verify_button = QPushButton("测试连通性")
        self.verify_button.clicked.connect(self.verify_service)
        translation.addRow(self.verify_button)

        for widget in (tray_heading,tray_options):
            system_page.body.removeWidget(widget)
            system_page.body.addWidget(widget)
        system_page.groups.remove(tray_options)
        system_page.groups.append(tray_options)
        proxy_group = self._page_widgets["系统"].add_group("网络代理")
        self.network_proxy = NetworkProxySelector(settings.network_proxy)
        self.extra_controls["network_proxy"] = self.network_proxy
        proxy_group.addRow("网络代理", self.network_proxy)
        self.finished.connect(self.network_proxy.shutdown)

        update_group = self._page_widgets["系统"].add_group("更新")
        self.upgrade_config = UpgradeConfigWidget(
            settings.upgrade_mode,
            settings.upgrade_type,
            dev_mode=self._dev_mode,
        )
        self.extra_controls["upgrade_mode"] = self.upgrade_config
        self.extra_controls["upgrade_type"] = self.upgrade_config.type_binding
        update_group.addRow("升级配置", self.upgrade_config)
        self.upgrade_config.setMaximumWidth(420)

        analytics_group = self._page_widgets["系统"].add_group("共享分析")
        extra(
            "upload_crash_information",
            analytics_group,
            "在本地记录脱敏崩溃诊断信息（绝不联网上传，不含隐私数据）",
        )
        saving = page("保存", "图像保存")
        self.directory = QLineEdit(settings.capture_directory)
        self.directory.setPlaceholderText("默认使用本地数据目录")
        self.maximum_pixels = QSpinBox()
        self.maximum_pixels.setRange(1, 200_000_000)
        self.maximum_pixels.setValue(settings.max_capture_pixels)
        saving.addRow("图像保存目录", self.directory)
        saving.addRow("最大截图像素", self.maximum_pixels)
        extra('save_quality',saving,'保存图像质量 (0–100)',0,100)
        self.directory.setPlaceholderText('默认使用本地数据目录')
        after=SettingsFlagsCombo((('复制文件',1),('复制路径',2)),settings.save_after_actions)
        self.extra_controls['save_after_actions']=after
        saving.addRow('保存后的动作',after)
        extra('save_write_exif', saving, '复制或保存图像时写入 EXIF 信息')
        self.save_sections=[]
        self.quick_recording_section=None
        root_getter=lambda: self.directory.text().strip() or str(data_directory()/'captures')
        for kind,title in (('manual','手动保存'),('quick','快速保存'),('quick_recording','快速录制'),('auto','自动保存')):
            group=self._page_widgets['保存'].add_group(title)
            section=SaveSettingsSection(kind,settings,root_getter)
            group.addRow(section)
            self.extra_controls.update(section.controls)
            if kind == 'quick_recording':
                self.quick_recording_section = section
            else:
                self.save_sections.append(section)
            self.directory.textChanged.connect(section.refresh_preview)
            if kind in ('quick_recording','auto'):
                enable_field = 'save_quick_recording_enabled' if kind == 'quick_recording' else 'save_auto_enabled'
                body_layout=self._page_widgets['保存'].body
                heading=body_layout.itemAt(body_layout.count()-2).widget()
                heading.hide()
                enabled=check(title,getattr(settings,enable_field))
                enabled.setStyleSheet('font-size:20px;')
                body_layout.insertWidget(body_layout.count()-2,enabled)
                self.extra_controls[enable_field]=enabled
                if kind == 'quick_recording':
                    self.quick_recording_group=group
                else:
                    self.auto_save_group=group
                enabled.toggled.connect(group.setEnabled)
                group.setEnabled(enabled.isChecked())

        shortcuts = page("快捷键/动作", "全局快捷键")
        self.capture = ShortcutKeyEdit(settings.capture_hotkey, global_key=True)
        self.pin = ShortcutKeyEdit(settings.pin_hotkey, global_key=True)
        self.translate = ShortcutKeyEdit(settings.translate_hotkey, global_key=True)
        self.shortcuts_disabled = check("暂时禁用全局快捷键", settings.shortcuts_disabled)
        defaults = Settings()
        for label, control, default in (
            ("截图", self.capture, defaults.capture_hotkey),
            ("贴图", self.pin, defaults.pin_hotkey),
            ("截图翻译", self.translate, defaults.translate_hotkey),
        ):
            row = self._shortcut_row(control, default)
            shortcuts.addRow(label, row)
            control._settings_label = row._settings_label
        shortcuts.addRow(self.shortcuts_disabled)
        global_editor = GlobalActionsEditor(
            settings.global_shortcut_actions,
            lambda actions: global_action_bindings(
                self.capture.text(), self.pin.text(), self.translate.text(), actions,
            ),
        )
        self.extra_controls["global_shortcut_actions"] = global_editor
        global_editor.valueChanged.connect(self.apply_changes)
        shortcuts.addRow(global_editor)
        extra('shortcuts_disable_fullscreen_game', shortcuts, '全屏游戏时禁用快捷键')
        shortcut_hint = QLabel("翻译快捷键留空时不注册。Esc 仅在本软件截图窗口内取消，不占用其他应用的 Esc。")
        shortcut_hint.setWordWrap(True)
        shortcuts.addRow(shortcut_hint)
        builtin_shortcuts = self._page_widgets["快捷键/动作"].add_group("内置快捷键")
        builtin_editor = BuiltinShortcutsEditor(settings.builtin_shortcut_overrides)
        self.extra_controls["builtin_shortcut_overrides"] = builtin_editor
        builtin_editor.valueChanged.connect(self.apply_changes)
        builtin_shortcuts.addRow(builtin_editor)
        extra('shortcuts_mix_keypad', builtin_shortcuts, '混用小键盘与主键盘')

        mouse_pin = page("鼠标", "贴图")
        self.mouse_action_selectors = []
        for field_key, label_text, action_kind, _default_val in PIN_MOUSE_ACTION_SPECS:
            selector = MouseActionSelector(
                action_kind,
                getattr(settings, field_key),
                action_title=label_text,
                parent=self,
            )
            selector.setProperty('settingsField', field_key)
            self.extra_controls[field_key] = selector
            mouse_pin.addRow(label_text, selector)
            selector.setMaximumWidth(360)
            self.mouse_action_selectors.append(selector)
        for selector in self.mouse_action_selectors:
            selector.set_peers(self.mouse_action_selectors, refresh=False)
        if self.mouse_action_selectors:
            self.mouse_action_selectors[0].refresh_all_conflict_states()

        global_mouse = self._page_widgets["鼠标"].add_group("全局鼠标")
        self.global_mouse_selectors = []
        for field_key, label_text, _target_action, _default_val in GLOBAL_MOUSE_ACTION_SPECS:
            gm_selector = MouseActionSelector(
                MouseActionKind.DRAG,
                getattr(settings, field_key),
                action_title=label_text,
                modifier_required=True,
                parent=self,
            )
            gm_selector.setProperty('settingsField', field_key)
            self.extra_controls[field_key] = gm_selector
            global_mouse.addRow(label_text, gm_selector)
            gm_selector.setMaximumWidth(360)
            self.global_mouse_selectors.append(gm_selector)
        for gm_selector in self.global_mouse_selectors:
            gm_selector.set_peers(self.global_mouse_selectors, refresh=False)
        if self.global_mouse_selectors:
            self.global_mouse_selectors[0].refresh_all_conflict_states()
        extra('global_mouse_display_mask', global_mouse, '使用全局鼠标截图时显示遮罩')
        self.ignore_process_list = IgnoreProcessListSelector(settings.global_mouse_ignore_processes, self)
        self.extra_controls['global_mouse_ignore_processes'] = self.ignore_process_list
        global_mouse.addRow('忽略进程列表', self.ignore_process_list)

        transfer=page('导出/导入','导出/导入')
        self.export_button=QPushButton('导出配置')
        self.import_button=QPushButton('导入配置')
        self.restore_import_button = QPushButton("恢复导入前备份")
        self.export_button.clicked.connect(self.export_profile)
        self.import_button.clicked.connect(self.import_profile)
        self.restore_import_button.clicked.connect(self.restore_import_profile)
        self.restore_import_button.setEnabled(self._profile_backup_path().is_file())
        transfer_actions=QWidget()
        transfer_layout=QGridLayout(transfer_actions)
        transfer_layout.setContentsMargins(0,0,0,0)
        transfer_layout.setVerticalSpacing(8)
        transfer_layout.addWidget(self.export_button,1,0)
        transfer_layout.addWidget(self.import_button,1,1)
        transfer_layout.setColumnStretch(1,1)
        transfer.addRow(transfer_actions)
        transfer.addRow(self.restore_import_button)
        extra('settings_nondefault_plain',transfer,'非默认设置项不加粗显示')
        transfer_note=QLabel('配置文件保存在本地数据目录。导出会剥离密钥，导入会保留当前桌面显示模式。')
        transfer_note.setWordWrap(True)
        transfer.addRow(transfer_note)
        self.status = QLabel("")
        self.status.setTextFormat(Qt.TextFormat.PlainText)
        self.status.setWordWrap(True)
        self.status.setContentsMargins(16, 4, 16, 8)
        self.status.hide()
        body.addWidget(self.status)
        for name in ("系统", "外观", "截图", "标注", "贴图", "保存", "快捷键/动作", "鼠标", '导出/导入'):
            item = QListWidgetItem(navigation_icon(name, settings.theme_color, dark=self.dark), name)
            item.setData(Qt.ItemDataRole.UserRole, self.pages.indexOf(self._page_widgets[name]))
            self.navigation.addItem(item)
        self.navigation.currentRowChanged.connect(self.select_page)
        self.navigation.setCurrentRow(0)
        self.provider.currentIndexChanged.connect(self.provider_changed)
        self.ai_preset.currentIndexChanged.connect(self.preset_changed)
        self.finished.connect(self.stop_probe)
        self.provider_changed()
        for section in (*self.save_sections, self.quick_recording_section):
            if section is not None:
                section.refresh_dependencies()
        for group in self.findChildren(GlassCard):
            group.effect = settings.glass_effect
            group.dark = self.dark
        for control in self.findChildren(QComboBox):
            if not control.property('settingsInternalControl'):
                control.currentIndexChanged.connect(self.apply_changes)
        for control in self.findChildren(QCheckBox):
            if not control.property('settingsInternalControl'):
                control.toggled.connect(self.apply_changes)
        for control in self.findChildren(QSpinBox):
            control.valueChanged.connect(self.apply_changes)
        for control in self.findChildren(QLineEdit):
            if not control.property('settingsInternalControl'):
                control.editingFinished.connect(self.apply_changes)
        for control in self.findChildren(SettingsFlagsCombo):
            if not control.property('settingsInternalControl'):
                control.valueChanged.connect(self.apply_changes)
        for selector in self.mouse_action_selectors:
            selector.valueChanged.connect(self.apply_changes)
        for gm_selector in self.global_mouse_selectors:
            gm_selector.valueChanged.connect(self.apply_changes)
        self.ignore_process_list.valueChanged.connect(self.apply_changes)
        self.ocr_language.valueChanged.connect(self.apply_changes)
        self.border_color.valueChanged.connect(self.apply_changes)
        self.border_color.color_button.valueChanged.connect(self.apply_changes)
        self.serial_outline.valueChanged.connect(self.apply_changes)
        self.serial_outline.color_button.valueChanged.connect(self.apply_changes)
        self.tray_icon.valueChanged.connect(self.apply_changes)
        self.tray_icon.color_button.valueChanged.connect(self.apply_changes)
        self.network_proxy.valueChanged.connect(self.apply_changes)
        self.run_as_admin_control.valueChanged.connect(self.apply_changes)
        self.run_as_admin_control.restartRequested.connect(self.restart_as_admin_requested.emit)
        self.upgrade_config.valueChanged.connect(self.apply_changes)
        self.upgrade_config.typeChanged.connect(self.apply_changes)
        self.upgrade_config.checkRequested.connect(self.check_updates_requested.emit)
        self.mark_buttons.valueChanged.connect(self.apply_changes)
        self.function_buttons.valueChanged.connect(self.apply_changes)
        for control in self.extra_controls.values():
            if isinstance(control,ColorValueSelector):
                control.valueChanged.connect(self.apply_changes)
        self.update_changed_labels(settings)

    def select_page(self, row):
        item = self.navigation.item(row)
        if item is not None:
            self.pages.setCurrentIndex(item.data(Qt.ItemDataRole.UserRole))

    def _shortcut_row(self, control, default):
        row = QWidget()
        layout = QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.addWidget(control, 1)
        restore = QPushButton("还原" if default else "清除")
        restore.clicked.connect(lambda: self._restore_shortcut_key(control, default))
        layout.addWidget(restore)
        control.recorded.connect(self.apply_changes)
        control.rejected.connect(self.show_status)
        return row

    def _restore_shortcut_key(self, control, default):
        previous = control.text()
        control.setText(default)
        if not self.apply_changes():
            control.setText(previous)

    def select_category(self, category_name: str) -> bool:
        alias_map = {"System": "系统"}
        resolved = alias_map.get(category_name, category_name)
        for idx in range(self.navigation.count()):
            nav_item = self.navigation.item(idx)
            if nav_item is not None and nav_item.text() == resolved:
                self.navigation.setCurrentRow(idx)
                return True
        return False

    def _refresh_color_formats(self, preferred):
        value = self.magnifier_formats.value()
        formats = parse_color_formats(value)
        active = current_color_format(preferred, formats, include_disabled=not value)
        with QSignalBlocker(self.color_format):
            self.color_format.clear()
            for item in formats:
                if item.enabled or not value:
                    self.color_format.addItem(item.name, item.name)
            if not self.color_format.count():
                self.color_format.addItem('无启用格式', '')
            self.color_format.setCurrentIndex(self.color_format.findData(active))
        self.color_format.setToolTip(self.color_format.currentText())

    def _apply_color_formats(self, _):
        self._refresh_color_formats(self.color_format.currentData())
        self.apply_changes()

    def show_status(self, message):
        self.status.setText(message)
        self.status.setVisible(bool(message))

    def apply_changes(self, *_):
        try:
            candidate = self.candidate()
            candidate.validate()
        except (ValueError, OSError) as exc:
            self.show_status(f"设置未应用：{exc}")
            return False
        self.update_changed_labels(candidate)
        if candidate != self._applied:
            prev_color = self._applied.theme_color
            prev_mode = self._applied.theme_mode
            prev_effect = self._applied.glass_effect
            self._applied = candidate
            self.updated = candidate
            self.effect = candidate.glass_effect
            new_dark = resolve_effective_dark_mode(candidate.theme_mode)
            dark_changed = bool(self.dark) != new_dark
            self.dark = new_dark
            if (
                candidate.theme_color != prev_color
                or candidate.theme_mode != prev_mode
                or candidate.glass_effect != prev_effect
                or dark_changed
            ):
                self.setStyleSheet(
                    glass_stylesheet(candidate.theme_color, dark=new_dark, effect=candidate.glass_effect)
                )
                self.tray_icon.refresh_preview_icon(candidate.theme_color)
                for idx in range(self.navigation.count()):
                    nav_item = self.navigation.item(idx)
                    if nav_item is not None:
                        nav_item.setIcon(navigation_icon(nav_item.text(), candidate.theme_color, dark=new_dark))
            if candidate.glass_effect != prev_effect or dark_changed:
                for group in self.findChildren(GlassCard):
                    group.effect = self.effect
                    group.dark = self.dark
                    group.update()
                if self.isVisible():
                    self._refresh_native_backdrop()
                self.update()
            self.show_status("")
            self.settings_changed.emit(candidate)
        return True

    def sync_external_options(self, settings):
        """Keep tray/capture choices in sync while this nonmodal window is open."""
        fields = {'desktop_mode': 'desktop_toolbar_mode', 'shortcuts_disabled': 'shortcuts_disabled',
                  'information_unit': 'information_unit',
                  'show_position': 'information_show_position',
                  'show_unit': 'information_show_unit',
                  'color_format': 'magnifier_color_format',
                  'relative_coords': 'magnifier_relative_coords'}
        updates = {field: getattr(settings, field) for field in fields.values()}
        updates.update({key:getattr(settings,key) for key in Settings.__dataclass_fields__ if key.startswith('desktop_')})
        if settings.capture_function_buttons != self._applied.capture_function_buttons:
            self.function_buttons.setValue(settings.capture_function_buttons)
            updates['capture_function_buttons'] = settings.capture_function_buttons
        for name, field in fields.items():
            control = getattr(self, name)
            current = control.currentData() if isinstance(control, QComboBox) else control.isChecked()
            if current == getattr(self._applied, field):
                with QSignalBlocker(control):
                    if isinstance(control, QComboBox):
                        control.setCurrentIndex(control.findData(updates[field]))
                    else:
                        control.setChecked(updates[field])
        for field in (
            'save_format',
            'save_manual_template',
            'save_quality',
            'ocr_confirmation',
            'ocr_remove_spaces',
            'capture_confirm_close_by_key',
            'pin_confirmation_flags',
            'pin_show_taskbar_when_unpinned',
            'shortcuts_disable_fullscreen_game',
            'run_after_boot',
            'run_as_admin',
            'explorer_context_menu_mode',
            'app_language',
            'upgrade_mode',
            'upgrade_type',
            'upload_crash_information',
            'long_shot_init_action',
            'long_shot_auto_crop',
            'long_shot_respond_shortcuts',
            'pin_hide_original_window',
        ):
            control=self.extra_controls.get(field)
            value=getattr(settings,field)
            if control is not None and self.control_value(control)==getattr(self._applied,field):
                with QSignalBlocker(control):
                    if isinstance(control,QComboBox):
                        control.setCurrentIndex(control.findData(value))
                    elif isinstance(control,(SettingsFlags,RunAsAdminControl,UpgradeConfigWidget,UpgradeTypeFieldBinding)):
                        control.setValue(value)
                    elif isinstance(control,QCheckBox):
                        control.setChecked(value)
                    elif isinstance(control,QSpinBox):
                        control.setValue(value)
                    else:
                        control.setText(value)
            updates[field]=value
        for section in (*self.save_sections, self.quick_recording_section):
            if section is not None:
                section.refresh_preview()
        self.original = replace(self.original, **updates)
        self._applied = replace(self._applied, **updates)
        self.updated = self._applied
        self.update_changed_labels(self._applied)

    def open_desktop_options(self):
        from ui.desktop_tools import DesktopOptionsDialog
        if self._desktop_dialog is None:
            self._desktop_dialog = DesktopOptionsDialog(self._applied, self)
            self._desktop_dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
            self._desktop_dialog.settings_changed.connect(self.desktop_options_changed)
            self._desktop_dialog.finished.connect(self.desktop_options_closed)
        self._desktop_dialog.show()
        self._desktop_dialog.raise_()

    def desktop_options_closed(self,*_):
        self._desktop_dialog = None

    def desktop_options_changed(self, settings):
        fields = {key:getattr(settings,key) for key in Settings.__dataclass_fields__ if key.startswith('desktop_')}
        self.sync_external_options(replace(self._applied,**fields))
        self.settings_changed.emit(self._applied)

    def restore_defaults(self):
        if QMessageBox.question(self, "恢复默认设置", "恢复本软件的所有默认设置？截图和贴图不会被删除。",
                                QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
                                QMessageBox.StandardButton.No) != QMessageBox.StandardButton.Yes:
            return
        self.load_settings(Settings())
        self.apply_changes()

    def load_settings(self,default):
        """Load a fully validated preference set without intermediate emissions."""
        self.original=default
        controls=[(control,getattr(default,key)) for key,control in self.setting_controls().items()]
        blockers = [QSignalBlocker(control) for control, _ in controls]
        for control, value in controls:
            if isinstance(control, QComboBox):
                norm_val = "liquid" if (control is self.material and value == "acrylic") else value
                index=control.findData(norm_val)
                if index<0:
                    control.addItem(str(norm_val),norm_val)
                    index=control.count()-1
                control.setCurrentIndex(index)
            elif isinstance(control, QCheckBox):
                control.setChecked(value)
            elif isinstance(control, (QSpinBox,SettingsFlags)):
                control.setValue(value)
            elif isinstance(control,(OcrLanguageButton,ColorModeSelector,ColorSelectButton,ColorValueSelector,
                                     TrayIconConfigSelector,MagnifierFormatsButton,MarkButtonsConfigButton,
                                     FunctionButtonsConfigButton,MouseActionSelector,IgnoreProcessListSelector,
                                     NetworkProxySelector,RunAsAdminControl,UpgradeConfigWidget,UpgradeTypeFieldBinding,
                                     GlobalActionsEditor,BuiltinShortcutsEditor)):
                control.setValue(value)
            else:
                control.setText(value)
        del blockers
        if self.mouse_action_selectors:
            self.mouse_action_selectors[0].refresh_all_conflict_states()
        if self.global_mouse_selectors:
            self.global_mouse_selectors[0].refresh_all_conflict_states()
        self._refresh_color_formats(default.magnifier_color_format)
        self.provider_changed()
        self.quick_recording_group.setEnabled(self.extra_controls['save_quick_recording_enabled'].isChecked())
        self.auto_save_group.setEnabled(self.extra_controls['save_auto_enabled'].isChecked())
        self.fallback_lang.setEnabled(self.enable_fallback.isChecked())
        for section in (*self.save_sections, self.quick_recording_section):
            if section is not None:
                section.refresh_dependencies()

    @staticmethod
    def control_value(control):
        if isinstance(control,QComboBox):
            return control.currentData()
        if isinstance(control,QCheckBox):
            return control.isChecked()
        if isinstance(control,QLineEdit):
            return control.text().strip()
        return control.value()

    def setting_controls(self):
        controls={field:getattr(self,name) for name,field in BASE_BINDINGS.items()}
        controls.update(self.extra_controls)
        return controls

    def update_changed_labels(self,settings):
        defaults=Settings()
        for field,control in self.setting_controls().items():
            label=getattr(control,'_settings_label',control if isinstance(control,QCheckBox) else None)
            if label is None:
                continue
            font=label.font()
            font.setFamily(settings.theme_font)
            value,default=getattr(settings,field),getattr(defaults,field)
            if isinstance(control,ColorValueSelector):value,default=QColor(value),QColor(default)
            changed = value != default
            if isinstance(control, TrayIconConfigSelector):
                changed = changed or QColor(settings.tray_icon_color) != QColor(defaults.tray_icon_color)
            if control is self.border_color:
                changed = changed or QColor(settings.capture_border_color) != QColor(defaults.capture_border_color)
            if control is self.serial_outline:
                changed = changed or QColor(settings.serial_outline_color) != QColor(defaults.serial_outline_color)
            if control is self.fallback_lang:
                changed = changed or (settings.translate_enable_fallback != defaults.translate_enable_fallback)
            if control is self.upgrade_config:
                changed = changed or (settings.upgrade_type != defaults.upgrade_type)
            font.setBold(not settings.settings_nondefault_plain and changed)
            label.setFont(font)

    def export_profile(self):
        path, selected = QFileDialog.getSaveFileName(
            self, "导出配置", str(data_directory() / "PixelPin-settings.json"),
            "PixelPin JSON (*.json);;PixPin 配置 (*.pixconf)",
            options=QFileDialog.Option.DontUseNativeDialog,
        )
        if not path:
            return
        if not path.lower().endswith((".json", ".pixconf")):
            path += ".pixconf" if "*.pixconf" in selected else ".json"
        try:
            export_settings(self.candidate(),path)
        except (ValueError,OSError) as exc:
            self.show_status(f'导出失败：{exc}')
            return
        self.show_status('配置已导出（不含 API 密钥）。')

    def import_profile(self):
        path, _ = QFileDialog.getOpenFileName(
            self, "导入配置", str(data_directory()),
            "本地配置 (*.json *.pixconf);;PixelPin JSON (*.json);;PixPin 配置 (*.pixconf)",
            options=QFileDialog.Option.DontUseNativeDialog,
        )
        if not path:
            return
        try:
            imported = import_with_backup(path, self.candidate(), self._profile_backup_path())
        except (ValueError,OSError) as exc:
            self.show_status(f'导入失败：{exc}')
            return
        self.load_settings(imported)
        self.apply_changes()
        self.restore_import_button.setEnabled(True)
        self.show_status('配置已导入并保留原桌面显示模式。关闭配置窗口时保存。')

    def _profile_backup_path(self):
        return data_directory() / PROFILE_BACKUP_NAME

    def restore_import_profile(self):
        try:
            previous = import_settings(self._profile_backup_path(), self.candidate())
        except (ValueError, OSError) as exc:
            self.show_status(f"恢复配置失败：{exc}")
            return
        self.load_settings(previous)
        self.apply_changes()
        self.show_status("已恢复导入前的设置。关闭配置窗口时保存。")

    def _auto_enable_youdao_custom(self, text: str) -> None:
        if text.strip() and not self.youdao_custom.isChecked():
            self.youdao_custom.setChecked(True)

    def provider_changed(self, *args):
        provider = self.provider.currentData()
        for section, value in (
            (self.local_section, "local"),
            (self.youdao_section, "youdao"),
            (self.baidu_section, "baidu"),
            (self.ai_section, "ai"),
        ):
            visible = provider == value
            section.setVisible(visible)
            section._settings_row.setVisible(visible)
            if section._settings_separator is not None:
                section._settings_separator.setVisible(visible)
        supports_vision = provider in ("ai", "local")
        self.vision.setEnabled(supports_vision)
        if hasattr(self.vision, "_settings_row") and self.vision._settings_row is not None:
            self.vision._settings_row.setVisible(supports_vision)
        if getattr(self.vision, "_settings_separator", None) is not None:
            self.vision._settings_separator.setVisible(supports_vision)

    def preset_changed(self, *args):
        for code, _, url, model in AI_API_PRESETS:
            if code == self.ai_preset.currentData() and url:
                self.ai_url.setText(url)
                self.ai_model.setText(model)
                self.ai_key.clear()
                break

    def candidate(self):
        return replace(self.original,
            **{key:self.control_value(control) for key,control in self.setting_controls().items()})

    def verify_service(self):
        try:
            settings = self.candidate()
            settings.validate()
            if self._runner is None:
                self._runner = AsyncTranslateRunner()
                self._runner.verified.connect(self.probe_completed)
                self._runner.failed.connect(self.probe_failed)
            self._probe_settings = settings
            self._probe_id = self._runner.verify(settings)
            self.verify_button.setEnabled(False)
            self.show_status("正在发送固定测试文本…")
        except (ValueError, OSError) as exc:
            self.show_status(str(exc))

    def probe_completed(self, request_id, sample, elapsed):
        if request_id != self._probe_id:
            return
        self.verify_button.setEnabled(True)
        if self.candidate() != self._probe_settings:
            self.show_status("配置已更改，请重新测试。")
        else:
            self.show_status(f"连接成功 · {elapsed:.0f} ms · {sample}")

    def probe_failed(self, request_id, message):
        if request_id == self._probe_id:
            self.verify_button.setEnabled(True)
            self.show_status(message)

    def stop_probe(self, *args):
        self._probe_id = None
        if self._runner is not None:
            self._runner.shutdown(wait=False)

    def persist(self):
        if not self._shutdown_close and not self.apply_changes():
            return False
        try:
            if self._applied != self._saved:
                self._applied.save()
                self._saved = self._applied
        except (OSError, ValueError) as exc:
            self.show_status(f"设置未保存：{exc}")
            return self._shutdown_close
        self.updated = self._applied
        return True

    def accept(self):
        if self.persist():
            super().accept()

    def reject(self):
        if self.persist():
            super().reject()

    def _glass_corner_radius(self):
        return 0

    def changeEvent(self, event):
        super().changeEvent(event)
        caption = getattr(self, "_client_caption", None)
        if caption is not None and event.type() == QEvent.Type.WindowStateChange:
            caption.sync_maximize_button()

    def nativeEvent(self, event_type, message):
        if getattr(self, "_client_caption", None) is not None and event_type == b"windows_generic_MSG":
            msg = wintypes.MSG.from_address(int(message))
            if msg.message == 0x0084 and not self.isMaximized():  # WM_NCHITTEST
                hit = client_resize_hit(msg, max(1, round(self.devicePixelRatioF() * 6)))
                if hit:
                    return True, hit
        return super().nativeEvent(event_type, message)

    def closeEvent(self, event):
        if self.persist():
            super().closeEvent(event)
        else:
            event.ignore()

    def _refresh_watermark_template_button(self) -> None:
        from core.watermark import load_watermark_state

        wm = load_watermark_state()
        summary = wm.text.strip().replace("\n", " ↵ ")
        if not summary:
            self.watermark_template_button.setText("设置水印文字…")
        else:
            if len(summary) > 18:
                summary = summary[:18] + "…"
            self.watermark_template_button.setText(f"编辑：{summary}")

    def _edit_default_watermark_template(self) -> None:
        from PySide6.QtWidgets import QDialog
        from core.watermark import load_watermark_state, save_watermark_state
        from ui.watermark_dialog import WatermarkInputDialog

        wm = load_watermark_state()
        dlg = WatermarkInputDialog(wm.text, self)
        if dlg.exec() == QDialog.DialogCode.Accepted:
            save_watermark_state(wm, text=dlg.watermark_text())
            self._refresh_watermark_template_button()
            self.show_status("默认水印内容已保存。")

    def close_for_shutdown(self):
        # Retain the last valid settings if a field currently contains unfinished input.
        self._shutdown_close = True
        self.stop_probe()
        self.network_proxy.shutdown()
        self.mark_buttons.shutdown()
        self.function_buttons.shutdown()
        self.close()
