"""Local transfer between project JSON and the observed PixPin .pixconf format."""
from __future__ import annotations

from dataclasses import asdict, replace
import json
from pathlib import Path
import time

from core.image_export import atomic_write_bytes
from core.network_proxy import strip_network_proxy_secret
from utils.settings import Settings

SECRET_FIELDS = frozenset(
    {"youdao_app_key", "youdao_app_secret", "baidu_app_id", "baidu_app_secret", "ai_api_key"}
)
_LOCAL_FIELDS = SECRET_FIELDS | {
    "desktop_toolbar_mode", "tray_icon_mode", "network_proxy",
    "run_after_boot", "run_as_admin", "explorer_context_menu_mode",
}
MAX_PROFILE_BYTES = 512 * 1024
PROFILE_BACKUP_NAME = "settings-before-import.json"
_WINDOWS_SUFFIX = "#s.win"
_WINDOWS_FIELDS = frozenset({"theme_font", "shortcuts_mix_keypad", "shortcuts_disable_fullscreen_game"})
_COLOR_FIELDS = frozenset(["magnifier_grid_color","theme_color","pin_lock_color","capture_mask_color","pin_through_shadow_color"])

# Local registration keys identified in the configuration inventory and ConfItem::getFullName.
_ORIGINAL_FIELDS = {
    "AfterSaveActions": "save_after_actions",
    "Appearance.ColorDialogStyle": "color_dialog_style",
    "Appearance.Lock Color": "pin_lock_color",
    "Appearance.Mask Color": "capture_mask_color",
    "Appearance.Mouse Penetration Color": "pin_through_shadow_color",
    "Appearance.SaveDialogStyle": "save_dialog_style",
    "Appearance.Screenshot.AnchorDisplayMode": "capture_anchor_display",
    "Appearance.Screenshot.SelectionBorderWidth": "capture_border_width",
    "Appearance.Screenshot.ShowPresetSwitchAnimation": "capture_switch_animation",
    "Appearance.Theme Color": "theme_color",
    "Appearance.ThemeFont": "theme_font",
    "Appearance.ThemeMode": "theme_mode",
    "Appearance.ToolBarIconSize": "toolbar_icon_size",
    "Arrow.disableArrowCurveControlPoint": "arrow_disable_curve_control_point",
    "Arrow.disableArrowDoubleClickComment": "arrow_disable_double_click_comment",
    "Auto Mosaic.autoProcessPrivacyMosaic": "auto_process_privacy_mosaic",
    "Broken line.brokenLineCapStyle": "broken_line_cap_style",
    "Broken line.brokenLineJoinStyle": "broken_line_join_style",
    "Built-in Shortcut.MixingKeypadMainKeyboard": "shortcuts_mix_keypad",
    "Clipboard.CopyImageFileFormat": "clipboard_image_file_format",
    "DisableMouseWheelAdjustTool": "mark_disable_wheel_adjust",
    "displayMaskOnShot": "global_mouse_display_mask",
    "Eraser.eraserReEditing": "eraser_re_editing",
    "Geometry.controlPointDisplay": "geometry_control_point_display",
    "Highlighter.defaultMode": "highlighter_default_mode",
    "IgnoreCopyMacros": "ignore_copy_macros",
    "LimitContentToSelection": "mark_limit_to_selection",
    "MarkSecondaryEditing": "mark_secondary_editing",
    "MaxPencilWidth": "max_pencil_width",
    "NonDefaultConfigItemsFontNotBold": "settings_nondefault_plain",
    "Pencil.pencilShiftMode": "pencil_shift_mode",
    "Pencil.smoothHandwriting": "pencil_smooth_handwriting",
    "PencilCursorType": "pencil_cursor_type",
    "Pin.ActionOnRepeatPin": "pin_repeat_action",
    "Pin.ActionOnReplace": "pin_replace_action",
    "Pin.ConfirmationFlags": "pin_confirmation_flags",
    "Pin.defalutTextSelectable": "pin_default_text_selectable",
    "Pin.DefaultTransparency": "pin_default_opacity",
    "Pin.enableWheelZoomInRoiMode": "pin_wheel_zoom_in_thumbnail",
    "Pin.ensureDisplayed": "pin_ensure_displayed",
    "Pin.fitToScreen": "pin_auto_shrink",
    "Pin.hideOthersOnShake": "pin_hide_on_shake",
    "Pin.keepOtherPinsHiddenOnNewPin": "pin_keep_hidden_on_new",
    "Pin.LockType": "pin_lock_type",
    "Pin.MaxHistoryCount": "pin_history_limit",
    "Pin.maxOpacityMousePenetration": "pin_through_opacity",
    "Pin.MidButtonScaleMode": "pin_mid_button_scale_mode",
    "Pin.mouseAdjust": "pin_mouse_adjust",
    "Pin.mouseAdjustWithoutFloatLayer": "pin_mouse_adjust_ignore_ocr",
    "Pin.mouseClose": "pin_mouse_close",
    "Pin.mouseCopy": "pin_mouse_copy",
    "Pin.mouseCopyAndClose": "pin_mouse_copy_and_close",
    "Pin.mouseCopyText": "pin_mouse_copy_text",
    "Pin.mouseDestory": "pin_mouse_destroy",
    "Pin.mouseDragContent": "pin_mouse_drag_content",
    "Pin.mouseMarkBar": "pin_mouse_mark_bar",
    "Pin.mouseMenu": "pin_mouse_menu",
    "Pin.mouseMultiSelect": "pin_mouse_multi_select",
    "Pin.mouseOpacity": "pin_mouse_opacity",
    "Pin.mouseReset": "pin_mouse_reset",
    "Pin.mouseRoi": "pin_mouse_roi",
    "Pin.mouseScale": "pin_mouse_scale",
    "Pin.mouseScaleFineTune": "pin_mouse_scale_fine",
    "Pin.MouseWheelScaleMode": "pin_wheel_scale_mode",
    "Pin.moveRoiRegion": "pin_move_roi_region",
    "Pin.PinPosition": "pin_position",
    "Pin.PinSupportedType": "pin_supported_types",
    "Pin.resizeByMouseOnBorder": "pin_border_resize",
    "Pin.restorePinRange": "pin_restore_order",
    "Pin.restoreUnclosedOnStartup": "pin_restore_on_startup",
    "Pin.SaveCopyImageType": "pin_export_original",
    "Pin.selectRoiRegion": "pin_select_roi_region",
    "Pin.showLockTips": "pin_show_lock_tips",
    "Pin.showMenuShortcut": "pin_show_menu_shortcut",
    "Pin.showMouseThroughToolBar": "pin_through_toolbar",
    "Pin.showTaskbarIconWhenUnpinned": "pin_show_taskbar_when_unpinned",
    "Pin.ShowWindowShadow": "pin_show_shadow",
    "Pin.staysOnTop": "pin_default_topmost",
    "Pin.textSelectableInRoiMode": "pin_text_selectable_in_thumbnail",
    "Pin.thumbnailZoomMode": "pin_thumbnail_zoom_mode",
    "Pin.TitlePosition": "pin_title_position",
    "Pin.WheelOpacityStep": "pin_wheel_opacity_step",
    "Pin.WheelScaleStep": "pin_wheel_step",
    "Pin.WheelScaleStepFine": "pin_wheel_fine_step",
    "Pin.Window Pin.HideOriginalWindow": "pin_hide_original_window",
    "QuicklySetMarkRect": "quick_set_mark_rect",
    "QuickMarkPadding": "quick_mark_padding",
    "rememberLastToolInPin": "mark_remember_last_tool_pin",
    "rememberLastToolInScreenShot": "mark_remember_last_tool_screenshot",
    "RememberToolbarToolSelection": "mark_remember_toolbar_selection",
    "SaveQuality": "save_quality",
    "Screenshot.AdjustmentFunctionButtons": "capture_function_buttons",
    "Screenshot.AutoDetectBoundaries": "capture_auto_expand",
    "Screenshot.AuxiliaryItem": "capture_auxiliary_lines",
    "Screenshot.ConfirmOnCloseByKey": "capture_confirm_close_by_key",
    "Screenshot.DisplaySecondaryButton": "capture_display_secondary_buttons",
    "Screenshot.ElementDetectionPadding": "capture_detection_padding",
    "Screenshot.HDRScreenshotFilter": "capture_hdr_filter",
    "Screenshot.MagnifierContent": "magnifier_content",
    "Screenshot.MagnifierPower": "magnifier_power",
    "Screenshot.MagnifierSmoothZoom": "magnifier_smooth_zoom",
    "Screenshot.MagnifyingGridLinesColor": "magnifier_grid_color",
    "Screenshot.MagnifyingShortCutTips": "magnifier_shortcut_tips",
    "Screenshot.MaxHistoryScreenshotAreasCount": "capture_history_areas_limit",
    "Screenshot.MaxHistoryScreenshotCount": "capture_history_screenshots_limit",
    "Screenshot.PasteAfterCopy": "capture_paste_after_copy",
    "Screenshot.Polygon screenshot.PolygonCornerRadius": "capture_polygon_corner_radius",
    "Screenshot.qrCodeDetect": "capture_qrcode_detect",
    "Screenshot.SaveAndCopy": "capture_pin_copy",
    "Screenshot.Screenshot mode": "capture_screenshot_mode",
    "Screenshot.ScreenshotLeftDoubleClickAction": "capture_double_action",
    "Screenshot.ScreenshotMidClickAction": "capture_middle_action",
    "Screenshot.ScreenShotSoundTiming": "capture_sound_timing",
    "Screenshot.ScreenshotWheelFunction": "capture_wheel_functions",
    "Screenshot.ShowAuxiliaryTiming": "capture_auxiliary_timing",
    "Screenshot.ShowInfoBar": "capture_show_info",
    "Screenshot.ShowMagnifying": "capture_show_magnifier",
    "Screenshot.showShortCutTips": "capture_shortcut_tips",
    "Screenshot.UIDetection": "element_detection",
    "Screenshot.ZoomOutOnCopy": "capture_zoom_out_on_copy",
    "Serial.arrowSizeLevel": "serial_arrow_size_level",
    "Serial.autoUpdateSerialItemWhenDelteSerialItem": "serial_auto_update_on_delete",
    "Serial.globalCounting": "serial_global_counting",
    "Serial.startFromZero": "serial_start_from_zero",
    "Serial.textSizeLevel": "serial_text_size_level",
    "Share Analytics.UploadCrashInformation": "upload_crash_information",
    "Shortcuts/Actions.disableOnGameFullScreen": "shortcuts_disable_fullscreen_game",
    "Taskbar Tray.DoubleClickAction": "tray_double_action",
    "Taskbar Tray.MidClickAction": "tray_middle_action",
    "Taskbar Tray.SingleClickAction": "tray_single_action",
    "Text Recognition.CopyTextConfirmation": "ocr_confirmation",
    "Text Recognition.OcrLayout": "ocr_layout",
    "Text Recognition.PunctuationProcessing": "ocr_punctuation",
    "Text Recognition.RemoveSpaces": "ocr_remove_spaces",
    "Text.textAutoLineWrap": "text_auto_line_wrap",
    "Translate.TranslationMode": "translate_mode",
    "UseTheSameColorForAllTools": "mark_same_color_for_all",
    "Watermark.autoAddWatermarkInScreenShot": "watermark_auto_add_screenshot",
    "WriteExif": "save_write_exif",
}
_ORIGINAL_ALIASES = {
    "MixingKeypadMainKeyboard": "shortcuts_mix_keypad",
    "disableOnGameFullScreen": "shortcuts_disable_fullscreen_game",
}


def profile_path(path) -> Path:
    from utils.storage_policy import require_storage_path

    return require_storage_path(Path(path).absolute(), "配置文件")


def _decode_color(value) -> str:
    if type(value) is int:
        number = value
    elif type(value) is str and value.isascii() and value.isdecimal() and len(value) <= 10:
        number = int(value)
    else:
        raise ValueError("原版配置中的十进制颜色值无效")
    if not 0 <= number <= 0xffffffff:
        raise ValueError("原版配置中的颜色值超出范围")
    return f"#{number:08x}"


def _encode_original(settings: Settings) -> dict:
    defaults = Settings()
    timestamp = int(time.time())
    records = {}
    for name, field in _ORIGINAL_FIELDS.items():
        value = getattr(settings, field)
        if field in _LOCAL_FIELDS or value == getattr(defaults, field):
            continue
        if field in _COLOR_FIELDS:
            value = str(int(value[1:], 16))
        key = name + _WINDOWS_SUFFIX if field in _WINDOWS_FIELDS else name
        records[key] = {"t": timestamp, "v": value}
    return records


def export_settings(settings: Settings, path, *, profile_format: str | None = None) -> None:
    target = profile_path(path)
    settings.validate()
    selected = profile_format or ("pixconf" if target.suffix.lower() == ".pixconf" else "pixelpin")
    if selected == "pixconf":
        payload = _encode_original(settings)
    elif selected == "pixelpin":
        values = {key: value for key, value in asdict(settings).items() if key not in SECRET_FIELDS}
        values["network_proxy"] = strip_network_proxy_secret(values["network_proxy"])
        payload = {"schema": "pixelpin-settings", "version": 1, "settings": values}
    else:
        raise ValueError("配置文件格式无效")
    content = json.dumps(payload, ensure_ascii=False, indent=2).encode("utf-8")
    if len(content) > MAX_PROFILE_BYTES:
        raise ValueError("配置文件过大")
    atomic_write_bytes(target, content)


def _unique_json_object(items):
    pairs = {}
    for key, value in items:
        if key in pairs:
            raise ValueError("配置文件包含重复键")
        pairs[key] = value
    return pairs


def _decode_original(payload: dict) -> dict:
    defaults = Settings()
    merged = {}
    priorities = {}
    for original, row in payload.items():
        key, has_scope, scope = original.rpartition("#")
        if has_scope:
            if scope != "s.win":
                continue
        else:
            key = original
        field = _ORIGINAL_FIELDS.get(key) or _ORIGINAL_ALIASES.get(key)
        if field is None or field in _LOCAL_FIELDS:
            continue
        if not isinstance(row, dict):
            raise ValueError(f"原版配置项格式无效：{key}")
        if "t" in row and (type(row["t"]) is not int or row["t"] < 0):
            raise ValueError(f"原版配置项时间戳无效：{key}")
        if "v" not in row and "t" not in row:
            raise ValueError(f"原版配置项缺少值：{key}")
        priority = (bool(has_scope), key in _ORIGINAL_FIELDS)
        if field in priorities and priorities[field] >= priority:
            continue
        if "v" in row:
            value = _decode_color(row["v"]) if field in _COLOR_FIELDS else row["v"]
        else:
            value = getattr(defaults, field)
        priorities[field] = priority
        merged[field] = value
    return merged


def _is_original_profile(payload: dict, target: Path) -> bool:
    return (bool(payload) or target.suffix.lower() == ".pixconf") and all(
        isinstance(row, dict) and ("t" in row or "v" in row)
        for row in payload.values()
    )


def import_settings(path, current: Settings) -> Settings:
    target = profile_path(path)
    with target.open("rb") as stream:
        content = stream.read(MAX_PROFILE_BYTES + 1)
    if len(content) > MAX_PROFILE_BYTES:
        raise ValueError("配置文件过大")
    try:
        payload = json.loads(content.decode("utf-8-sig"), object_pairs_hook=_unique_json_object)
    except (UnicodeError, RecursionError) as exc:
        raise ValueError("配置文件不是有效的 UTF-8 JSON") from exc
    if not isinstance(payload, dict):
        raise ValueError("请选择 PixelPin JSON 或 PixPin .pixconf 文件")
    if "schema" in payload:
        if (payload["schema"] != "pixelpin-settings" or type(payload.get("version")) is not int
                or payload["version"] != 1 or not isinstance(payload.get("settings"), dict)):
            raise ValueError("请选择 PixelPin 版本 1 配置 JSON 文件")
        values = payload["settings"]
    elif _is_original_profile(payload, target):
        values = _decode_original(payload)
    else:
        raise ValueError("请选择 PixelPin JSON 或 PixPin .pixconf 文件")

    defaults = asdict(Settings())
    normalized = {}
    for key, value in values.items():
        if key not in defaults:
            raise ValueError(f"未知配置项：{key}")
        if key == "element_detection" and type(value) is bool:
            value = 2 if value else 0
        if type(value) is not type(defaults[key]):
            raise ValueError(f"配置项类型无效：{key}")
        if key not in SECRET_FIELDS:
            normalized[key] = value
    imported = replace(current, **normalized)
    imported.validate()
    candidate = replace(imported, **{name: getattr(current, name) for name in _LOCAL_FIELDS})
    candidate.validate()
    return candidate


def import_with_backup(path, current: Settings, backup_path) -> Settings:
    imported = import_settings(path, current)
    export_settings(current, backup_path, profile_format="pixelpin")
    return imported
