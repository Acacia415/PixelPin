#include "settings_internal.hpp"

#include <limits>
#include <type_traits>

namespace swooframe::core::config {
namespace {

template <typename Visitor>
void visitFields(Visitor visit) {
#define FIELD(name) visit(QLatin1StringView(#name), &SettingsData::name)
    FIELD(capture_hotkey);
    FIELD(pin_hotkey);
    FIELD(translate_hotkey);
    FIELD(delay_capture_hotkey);
    FIELD(capture_copy_hotkey);
    FIELD(restore_pin_hotkey);
    FIELD(pin_group_hotkey);
    FIELD(close_pins_hotkey);
    FIELD(toggle_pins_hotkey);
    FIELD(toggle_others_hotkey);
    FIELD(pin_file_hotkey);
    FIELD(penetration_hotkey);
    FIELD(toggle_shortcuts_hotkey);
    FIELD(shortcuts_disabled);
    FIELD(shortcuts_disable_fullscreen_game);
    FIELD(shortcuts_ignore_processes);
    FIELD(shortcuts_mix_keypad);
    FIELD(ignore_copy_macros);
    FIELD(tray_single_action);
    FIELD(tray_double_action);
    FIELD(tray_middle_action);
    FIELD(theme_font);
    FIELD(theme_color);
    FIELD(tray_icon_mode);
    FIELD(tray_icon_color);
    FIELD(toolbar_icon_size);
    FIELD(capture_screenshot_mode);
    FIELD(capture_hdr_filter);
    FIELD(capture_sound_timing);
    FIELD(capture_backend);
    FIELD(capture_directory);
    FIELD(max_capture_pixels);
    FIELD(element_detection);
    FIELD(capture_detection_padding);
    FIELD(capture_auto_expand);
    FIELD(capture_confirm_close_by_key);
    FIELD(capture_shortcut_tips);
    FIELD(capture_qrcode_detect);
    FIELD(capture_history_screenshots_limit);
    FIELD(capture_history_areas_limit);
    FIELD(information_unit);
    FIELD(information_show_position);
    FIELD(information_show_unit);
    FIELD(magnifier_color_format);
    FIELD(magnifier_color_formats);
    FIELD(magnifier_relative_coords);
    FIELD(magnifier_content);
    FIELD(magnifier_power);
    FIELD(magnifier_shortcut_tips);
    FIELD(magnifier_grid_color);
    FIELD(magnifier_smooth_zoom);
    FIELD(glass_effect);
    FIELD(pin_default_topmost);
    FIELD(translate_provider);
    FIELD(local_model);
    FIELD(translate_source_lang);
    FIELD(translate_target_lang);
    FIELD(translate_mode);
    FIELD(translate_enable_fallback);
    FIELD(translate_fallback_lang);
    FIELD(translate_display_mode);
    FIELD(translate_topmost);
    FIELD(youdao_use_custom_key);
    FIELD(youdao_app_key);
    FIELD(youdao_app_secret);
    FIELD(baidu_app_id);
    FIELD(baidu_app_secret);
    FIELD(ai_api_preset);
    FIELD(ai_api_base_url);
    FIELD(ai_api_key);
    FIELD(ai_model);
    FIELD(ai_use_vision);
    FIELD(desktop_toolbar_mode);
    FIELD(desktop_always_show);
    FIELD(desktop_more);
    FIELD(desktop_always_hide);
    FIELD(desktop_hide_fullscreen);
    FIELD(desktop_hide_screenshot);
    FIELD(desktop_hide_processes);
    FIELD(desktop_idle_opacity);
    FIELD(capture_auxiliary_timing);
    FIELD(capture_auxiliary_lines);
    FIELD(capture_show_info);
    FIELD(capture_show_magnifier);
    FIELD(capture_border_width);
    FIELD(capture_border_color_mode);
    FIELD(capture_border_color);
    FIELD(color_dialog_style);
    FIELD(capture_anchor_display);
    FIELD(capture_switch_animation);
    FIELD(capture_mask_color);
    FIELD(capture_pin_copy);
    FIELD(capture_paste_after_copy);
    FIELD(capture_zoom_out_on_copy);
    FIELD(capture_wheel_functions);
    FIELD(pin_default_opacity);
    FIELD(pin_supported_types);
    FIELD(pin_show_taskbar_when_unpinned);
    FIELD(pin_restore_on_startup);
    FIELD(pin_default_text_selectable);
    FIELD(pin_restore_order);
    FIELD(pin_history_limit);
    FIELD(pin_position);
    FIELD(pin_repeat_action);
    FIELD(pin_replace_action);
    FIELD(pin_title_position);
    FIELD(pin_ensure_displayed);
    FIELD(pin_hide_on_shake);
    FIELD(pin_keep_hidden_on_new);
    FIELD(pin_wheel_zoom_in_thumbnail);
    FIELD(pin_text_selectable_in_thumbnail);
    FIELD(pin_thumbnail_zoom_mode);
    FIELD(pin_wheel_step);
    FIELD(pin_wheel_fine_step);
    FIELD(pin_wheel_opacity_step);
    FIELD(pin_wheel_scale_mode);
    FIELD(pin_mid_button_scale_mode);
    FIELD(pin_through_opacity);
    FIELD(pin_border_resize);
    FIELD(pin_show_shadow);
    FIELD(pin_lock_type);
    FIELD(pin_show_lock_tips);
    FIELD(pin_show_menu_shortcut);
    FIELD(pin_confirmation_flags);
    FIELD(pin_lock_color);
    FIELD(pin_through_shadow_color);
    FIELD(pin_through_toolbar);
    FIELD(pin_export_original);
    FIELD(pin_auto_shrink);
    FIELD(save_dialog_style);
    FIELD(save_format);
    FIELD(save_quality);
    FIELD(settings_nondefault_plain);
    FIELD(save_after_actions);
    FIELD(save_write_exif);
    FIELD(save_auto_cleanup);
    FIELD(save_auto_enabled);
    FIELD(save_auto_days);
    FIELD(save_remember_extension);
    FIELD(save_quick_notification_action);
    FIELD(save_auto_template);
    FIELD(capture_middle_action);
    FIELD(save_quick_notification);
    FIELD(save_quick_template);
    FIELD(capture_double_action);
    FIELD(save_auto_types);
    FIELD(save_manual_template);
    FIELD(save_quick_conflict);
    FIELD(save_auto_conflict);
    FIELD(clipboard_image_file_format);
    FIELD(ocr_layout);
    FIELD(ocr_confirmation);
    FIELD(ocr_punctuation);
    FIELD(ocr_remove_spaces);
    FIELD(ocr_language);
    FIELD(network_proxy);
    FIELD(serial_auto_update_on_delete);
    FIELD(serial_start_from_zero);
    FIELD(serial_global_counting);
    FIELD(serial_outline_color_mode);
    FIELD(serial_outline_color);
    FIELD(serial_text_size_level);
    FIELD(mark_same_color_for_all);
    FIELD(mark_secondary_editing);
    FIELD(mark_toolbar_buttons);
    FIELD(mark_remember_last_tool_screenshot);
    FIELD(mark_limit_to_selection);
    FIELD(mark_disable_wheel_adjust);
    FIELD(pencil_cursor_type);
    FIELD(max_pencil_width);
    FIELD(pencil_shift_mode);
    FIELD(pencil_smooth_handwriting);
    FIELD(highlighter_default_mode);
    FIELD(quick_set_mark_rect);
    FIELD(mark_remember_toolbar_selection);
    FIELD(quick_mark_padding);
    FIELD(text_auto_line_wrap);
    FIELD(geometry_control_point_display);
    FIELD(serial_arrow_size_level);
    FIELD(broken_line_join_style);
    FIELD(broken_line_cap_style);
    FIELD(arrow_disable_double_click_comment);
    FIELD(arrow_disable_curve_control_point);
    FIELD(eraser_re_editing);
    FIELD(pin_mouse_scale);
    FIELD(pin_mouse_scale_fine);
    FIELD(pin_mouse_opacity);
    FIELD(pin_mouse_close);
    FIELD(pin_mouse_copy_and_close);
    FIELD(pin_mouse_destroy);
    FIELD(pin_mouse_reset);
    FIELD(pin_select_roi_region);
    FIELD(pin_mouse_roi);
    FIELD(pin_move_roi_region);
    FIELD(pin_mouse_copy);
    FIELD(pin_mouse_copy_text);
    FIELD(pin_mouse_menu);
    FIELD(pin_mouse_adjust);
    FIELD(pin_mouse_adjust_ignore_ocr);
    FIELD(capture_function_buttons);
    FIELD(capture_display_secondary_buttons);
    FIELD(theme_mode);
    FIELD(mark_remember_last_tool_pin);
    FIELD(pin_mouse_mark_bar);
    FIELD(pin_mouse_drag_content);
    FIELD(pin_mouse_multi_select);
    FIELD(capture_polygon_corner_radius);
    FIELD(watermark_auto_add_screenshot);
    FIELD(auto_process_privacy_mosaic);
    FIELD(global_mouse_shot_and_pin);
    FIELD(global_mouse_shot_and_copy);
    FIELD(global_mouse_shot_and_ocr);
    FIELD(global_mouse_shot_and_quick_save);
    FIELD(global_mouse_shot_and_translate);
    FIELD(global_mouse_shot_and_edit);
    FIELD(global_mouse_shot_and_save);
    FIELD(global_mouse_display_mask);
    FIELD(global_mouse_ignore_processes);
    FIELD(run_after_boot);
    FIELD(run_as_admin);
    FIELD(explorer_context_menu_mode);
    FIELD(app_language);
    FIELD(upgrade_mode);
    FIELD(upgrade_type);
    FIELD(upload_crash_information);
    FIELD(long_shot_init_action);
    FIELD(long_shot_auto_crop);
    FIELD(long_shot_respond_shortcuts);
    FIELD(save_quick_recording_enabled);
    FIELD(save_quick_recording_template);
    FIELD(save_quick_recording_conflict);
    FIELD(record_fps);
    FIELD(record_format);
    FIELD(record_show_key_mouse);
    FIELD(record_smooth_mouse_track);
    FIELD(record_simplify_mouse_animation);
    FIELD(record_keyboard_max_history);
    FIELD(record_keyboard_keep_time);
    FIELD(record_keyboard_max_continue_char);
    FIELD(record_exit_after_encode);
    FIELD(record_toolbar_display_mode);
    FIELD(pin_hide_original_window);
#undef FIELD
}

QJsonValue jsonValue(const std::string& value) { return QString::fromStdString(value); }
QJsonValue jsonValue(int64_t value) { return QJsonValue(static_cast<qint64>(value)); }
QJsonValue jsonValue(int value) { return value; }
QJsonValue jsonValue(bool value) { return value; }

template <typename T>
bool fromJson(const QJsonValue& value, T& field) {
    if constexpr (std::is_same_v<T, std::string>) {
        if (!value.isString()) return false;
        field = value.toString().toStdString();
    } else if constexpr (std::is_same_v<T, bool>) {
        if (!value.isBool()) return false;
        field = value.toBool();
    } else {
        constexpr auto invalid = std::numeric_limits<qint64>::min();
        const qint64 integer = value.toInteger(invalid);
        if (!value.isDouble() || integer == invalid ||
            integer < std::numeric_limits<T>::min() || integer > std::numeric_limits<T>::max())
            return false;
        field = static_cast<T>(integer);
    }
    return true;
}

}  // namespace

QJsonObject encode(const SettingsData& data) {
    QJsonObject object;
    visitFields([&](QLatin1StringView name, auto member) { object.insert(name, jsonValue(data.*member)); });
    return object;
}

SettingsIoResult decode(const QJsonObject& object, SettingsData& data, bool strict) {
    SettingsIoResult result;
    qsizetype recognized = 0;
    visitFields([&](QLatin1StringView name, auto member) {
        auto it = object.constFind(name);
        if (it == object.constEnd()) return;
        ++recognized;
        QJsonValue value = *it;
        if (name == QLatin1StringView("element_detection") && value.isBool())
            value = value.toBool() ? 2 : 0;
        if (!fromJson(value, data.*member))
            result.warnings.push_back(name.toString().toStdString());
    });
    if (strict && !result.warnings.empty())
        return {false, "Invalid configuration field type: " + result.warnings.front(), {}};
    if (strict && recognized != object.size())
        return {false, "Unknown configuration field", {}};
    return result;
}

}  // namespace swooframe::core::config
