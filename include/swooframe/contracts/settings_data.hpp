#pragma once

#include <cstdint>
#include <string>

namespace swooframe::contracts {

// Strongly-typed configuration schema matching 100% of field names & defaults in config/defaults.json.
struct SettingsData {
    // Hotkeys & Tray
    std::string capture_hotkey = "Ctrl+1", pin_hotkey = "Ctrl+2", translate_hotkey = "";
    bool shortcuts_disabled = false, shortcuts_disable_fullscreen_game = false;
    std::string shortcuts_ignore_processes = "";
    bool shortcuts_mix_keypad = true, ignore_copy_macros = true;
    int tray_single_action = 0, tray_double_action = 4, tray_middle_action = 0;

    // Theme, Tray Icon & Toolbar Appearance
    std::string theme_font = "Microsoft YaHei UI", theme_color = "#ff3388ff";
    std::string tray_icon_mode = "src", tray_icon_color = "#ffffffff";
    int toolbar_icon_size = 1, theme_mode = 0, color_dialog_style = 1;
    std::string glass_effect = "liquid";

    // Capture & Element Detection
    int capture_screenshot_mode = 2, capture_hdr_filter = 2, capture_sound_timing = 0;
    std::string capture_backend = "auto", capture_directory = "";
    int64_t max_capture_pixels = 100000000;
    int element_detection = 2, capture_detection_padding = 0, capture_qrcode_detect = 2;
    bool capture_auto_expand = true, capture_confirm_close_by_key = false, capture_shortcut_tips = true;
    int capture_history_screenshots_limit = 100, capture_history_areas_limit = 100;
    int capture_auxiliary_timing = 1, capture_auxiliary_lines = 15, capture_border_width = 4;
    bool capture_show_info = true, capture_show_magnifier = true, capture_switch_animation = true;
    std::string capture_border_color_mode = "auto", capture_border_color = "#ff3388ff";
    int capture_anchor_display = 2, capture_zoom_out_on_copy = 0, capture_wheel_functions = 3;
    std::string capture_mask_color = "#78000000";
    bool capture_pin_copy = true, capture_paste_after_copy = false;
    int capture_middle_action = 2, capture_double_action = 1, capture_polygon_corner_radius = 5;
    std::string capture_function_buttons =
        "translate:0,long_shot:0,record:0,pin:0,save:0,cancel:0,copy:0,"
        "ocr:1,ocr_doc:1,ocr_table:1,quick_save:1,latex_ocr:1,win_pin:1,print:2,image_edit:2";
    bool capture_display_secondary_buttons = true;
    bool watermark_auto_add_screenshot = false, auto_process_privacy_mosaic = true;

    // Selection Info & Magnifier
    std::string information_unit = "px";
    bool information_show_position = true, information_show_unit = true;
    std::string magnifier_color_format = "RGB", magnifier_color_formats = "";
    bool magnifier_relative_coords = false, magnifier_shortcut_tips = true, magnifier_smooth_zoom = false;
    int magnifier_content = 239, magnifier_power = 11;
    std::string magnifier_grid_color = "#80808080";

    // Translation & AI Providers
    std::string translate_provider = "local", local_model = "qwen2.5:7b";
    std::string translate_source_lang = "auto", translate_target_lang = "zh-CHS", translate_fallback_lang = "en";
    int translate_mode = 2;
    bool translate_enable_fallback = true, translate_topmost = true;
    std::string translate_display_mode = "overlay";
    bool youdao_use_custom_key = false, ai_use_vision = false;
    std::string youdao_app_key = "", youdao_app_secret = "", baidu_app_id = "", baidu_app_secret = "";
    std::string ai_api_preset = "openai", ai_api_base_url = "https://api.openai.com/v1";
    std::string ai_api_key = "", ai_model = "gpt-4o-mini";

    // Desktop Floating Ball & Fixed Toolbar
    int desktop_toolbar_mode = 2, desktop_idle_opacity = 60;
    std::string desktop_always_show = "screenshot,pin,delayScreenshot";
    std::string desktop_more = "ocr,longScreenshot,gif,translate,documentRecognition,tableRecognition,formulaRecognition";
    std::string desktop_always_hide = "", desktop_hide_processes = "";
    bool desktop_hide_fullscreen = true, desktop_hide_screenshot = true;

    // Pin Behavior & Mouse Bindings
    bool pin_default_topmost = true, pin_show_taskbar_when_unpinned = true, pin_restore_on_startup = true;
    bool pin_default_text_selectable = true, pin_ensure_displayed = true, pin_hide_on_shake = true;
    bool pin_keep_hidden_on_new = false, pin_wheel_zoom_in_thumbnail = true, pin_text_selectable_in_thumbnail = false;
    int pin_default_opacity = 100, pin_supported_types = 31, pin_restore_order = 0, pin_history_limit = 100;
    int pin_position = 0, pin_repeat_action = 1, pin_replace_action = 1, pin_title_position = 0;
    int pin_thumbnail_zoom_mode = 0, pin_wheel_step = 10, pin_wheel_fine_step = 1, pin_wheel_opacity_step = 5;
    int pin_wheel_scale_mode = 3, pin_mid_button_scale_mode = 1, pin_through_opacity = 50;
    bool pin_border_resize = true, pin_show_shadow = true, pin_show_lock_tips = true, pin_show_menu_shortcut = true;
    int pin_lock_type = 15, pin_confirmation_flags = 15;
    std::string pin_lock_color = "#ffff9800", pin_through_shadow_color = "#784caf50";
    bool pin_through_toolbar = true, pin_export_original = false, pin_auto_shrink = true, pin_hide_original_window = false;
    int64_t pin_mouse_scale = 64, pin_mouse_scale_fine = 134217792, pin_mouse_opacity = 67108928;
    int64_t pin_mouse_close = 2, pin_mouse_copy_and_close = 0, pin_mouse_destroy = 0, pin_mouse_reset = 16;
    int64_t pin_select_roi_region = 256, pin_mouse_roi = 33554434, pin_move_roi_region = 33554560;
    int64_t pin_mouse_copy = 0, pin_mouse_copy_text = 33554436, pin_mouse_menu = 4;
    int64_t pin_mouse_adjust = 128, pin_mouse_adjust_ignore_ocr = 134217856, pin_mouse_mark_bar = 0;
    int64_t pin_mouse_drag_content = 67108992, pin_mouse_multi_select = 67108865;

    // Save, Clipboard & OCR
    int save_dialog_style = 1, save_quality = 100, save_after_actions = 0, save_auto_days = 7;
    std::string save_format = "png", save_auto_template = "", save_quick_template = "";
    std::string save_manual_template = "Swooframe_$yyyy-MM-dd_HH-mm-ss$.png";
    bool settings_nondefault_plain = true, save_write_exif = false, save_auto_cleanup = false, save_auto_enabled = false;
    bool save_remember_extension = true, save_quick_notification = true;
    int save_quick_notification_action = 0, save_auto_types = 127, save_quick_conflict = 1, save_auto_conflict = 1;
    int clipboard_image_file_format = 4, ocr_layout = 0, ocr_confirmation = 7, ocr_punctuation = 0;
    bool ocr_remove_spaces = false;
    std::string ocr_language = "follow_software", network_proxy = "";

    // Annotations & Serial Numbers
    bool serial_auto_update_on_delete = true, serial_start_from_zero = false, serial_global_counting = false;
    std::string serial_outline_color_mode = "auto", serial_outline_color = "#ffffffff";
    int serial_text_size_level = 1, serial_arrow_size_level = 1, mark_secondary_editing = 1;
    bool mark_same_color_for_all = true, mark_remember_last_tool_screenshot = false, mark_remember_last_tool_pin = false;
    bool mark_limit_to_selection = true, mark_disable_wheel_adjust = false, mark_remember_toolbar_selection = false;
    std::string mark_toolbar_buttons = "geometry,pencil,arrow,text,serial,mosaic,eraser,spotlight";
    int pencil_cursor_type = 3, max_pencil_width = 50, pencil_shift_mode = 0, highlighter_default_mode = 0;
    bool pencil_smooth_handwriting = true, arrow_disable_double_click_comment = false;
    bool arrow_disable_curve_control_point = false, eraser_re_editing = false;
    int quick_set_mark_rect = 1, quick_mark_padding = 0, text_auto_line_wrap = 4, geometry_control_point_display = 2;
    int broken_line_join_style = 1, broken_line_cap_style = 1;

    // Global Mouse, System, Long Shot & Screen Recording
    int64_t global_mouse_shot_and_pin = 268435584, global_mouse_shot_and_copy = 268435968;
    int64_t global_mouse_shot_and_ocr = 268435712, global_mouse_shot_and_quick_save = 0;
    int64_t global_mouse_shot_and_translate = 0, global_mouse_shot_and_edit = 0, global_mouse_shot_and_save = 0;
    bool global_mouse_display_mask = false, run_after_boot = false, run_as_admin = false, upload_crash_information = false;
    std::string global_mouse_ignore_processes = "", app_language = "auto";
    int explorer_context_menu_mode = 1, upgrade_mode = 1, upgrade_type = 0;
    int long_shot_init_action = 1;
    bool long_shot_auto_crop = false, long_shot_respond_shortcuts = true;
    bool save_quick_recording_enabled = false, record_show_key_mouse = true, record_smooth_mouse_track = true;
    bool record_simplify_mouse_animation = false, record_exit_after_encode = true;
    std::string save_quick_recording_template = "", record_format = "mp4";
    int save_quick_recording_conflict = 1, record_fps = 24, record_keyboard_max_history = 3;
    int record_keyboard_keep_time = 2, record_keyboard_max_continue_char = 15, record_toolbar_display_mode = 1;

    std::string delay_capture_hotkey = "Alt+1";
    std::string capture_copy_hotkey = "Ctrl+Alt+1";
    std::string restore_pin_hotkey = "Ctrl+3";
    std::string pin_group_hotkey = "Ctrl+`";
    std::string close_pins_hotkey = "Alt+2";
    std::string toggle_pins_hotkey = "Ctrl+Shift+2";
    std::string toggle_others_hotkey = "";
    std::string pin_file_hotkey = "Alt+`";
    std::string penetration_hotkey = "";
    std::string toggle_shortcuts_hotkey = "";

    bool operator==(const SettingsData&) const = default;
};

}  // namespace swooframe::contracts
