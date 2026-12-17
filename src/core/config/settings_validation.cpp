#include "settings_internal.hpp"
#include "swooframe/contracts/global_shortcuts.hpp"
#include "../input/hotkey_chord.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace swooframe::core::config {
namespace {

bool controlCharacters(const QString& text, unsigned maxCode = 31) {
    return std::any_of(text.begin(), text.end(), [maxCode](QChar ch) { return ch.unicode() <= maxCode; });
}

bool validShortcutExclusions(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    if (text.size() > 16384 || controlCharacters(text)) return false;
    const auto doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isArray()) return false;
    for (const auto& entry : doc.array()) {
        if (!entry.isObject()) return false;
        const auto obj = entry.toObject();
        const auto proc = obj.value(QLatin1StringView("process"));
        if (!proc.isString() || proc.toString().trimmed().isEmpty() || proc.toString().size() > 260) return false;
        const auto keep = obj.value(QLatin1StringView("keep"));
        if (!keep.isUndefined()) {
            if (!keep.isArray()) return false;
            for (const auto& item : keep.toArray()) {
                if (!item.isString() || item.toString().trimmed().isEmpty() || item.toString().size() > 128) return false;
            }
        }
    }
    return true;
}

bool validProxy(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    const auto doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject()) return false;
    const auto proxy = doc.object();
    const auto type = proxy.value("type").isUndefined() ? 0 : proxy.value("type").toInteger(-1);
    const auto port = proxy.value("port").isUndefined() ? 0 : proxy.value("port").toInteger(-1);
    if (type < 0 || type > 3 || port < 0 || port > 65535) return false;
    for (const auto& [name, limit] : {std::pair{"host", 255}, {"username", 256}, {"password", 512}}) {
        const auto value = proxy.value(name);
        if (value.isUndefined()) continue;
        if (!value.isString() || value.toString().size() > limit) return false;
        if (QLatin1StringView(name) == "host") {
            if (controlCharacters(value.toString().trimmed(), 32)) return false;
        } else if (controlCharacters(value.toString())) {
            return false;
        }
    }
    return true;
}

bool validColorFormats(const QString& text) {
    if (text.isEmpty()) return true;
    const auto doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isArray() || doc.array().size() > 32) return false;
    QSet<QString> names;
    for (const auto& item : doc.array()) {
        const auto row = item.toObject();
        const auto name = row.value("name").toString().trimmed().toCaseFolded();
        const auto pattern = row.value("template").toString();
        if (row.size() != 3 || name.isEmpty() || row.value("name").toString().size() > 40 ||
            pattern.trimmed().isEmpty() || pattern.size() > 256 || !row.value("enabled").isBool() ||
            names.contains(name)) return false;
        names.insert(name);
    }
    return true;
}

bool validCommand(const QString& command, const QString& variant) {
    if (command == "screenshot") return variant.isEmpty() || variant == "copy" || variant == "polygon";
    if (command == "pinWindows") return variant == "hideShow" || variant == "closeAll" || variant == "togglePenetration";
    static const QSet<QString> commands{"delayScreenshot", "pin", "restorePin", "translate", "ocr",
        "longScreenshot", "gif", "tableRecognition", "documentRecognition", "formulaRecognition"};
    return variant.isEmpty() && commands.contains(command);
}

bool validActionList(const QString& text, QSet<unsigned>& used) {
    if (text.trimmed().isEmpty()) return true;
    const auto doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isArray() || doc.array().size() > 40) return false;
    const QRegularExpression idPattern(QStringLiteral("^[A-Za-z0-9_-]{1,36}$"));
    QSet<QString> ids;
    for (const auto& item : doc.array()) {
        const auto row = item.toObject();
        const auto id = row.value("id").toString();
        const auto name = row.value("name").toString();
        if (!idPattern.match(id).hasMatch() || ids.contains(id) || name.trimmed().isEmpty() ||
            name.size() > 48 || name.contains(u'\n') || !row.value("shortcut").isString() ||
            !validCommand(row.value("command").toString(), row.value("variant").toString())) return false;
        ids.insert(id);
        static const QSet<QString> fields{"id", "name", "shortcut", "command", "variant", "enabled", "show_in_tray"};
        for (const auto& key : row.keys()) {
            if (!fields.contains(key)) return false;
        }
        if (row.contains("variant") && !row.value("variant").isString()) return false;
        for (auto key : {"enabled", "show_in_tray"}) {
            if (row.contains(key) && !row.value(key).isBool()) return false;
        }
        const auto chord = row.value("shortcut").toString();
        if (chord.trimmed().isEmpty()) continue;
        const auto parsed = input::parseHotkey(chord);
        if (!parsed) return false;
        if (row.value("enabled").toBool(true)) {
            const auto code = parsed->modifiers << 8 | parsed->key;
            if (used.contains(code)) return false;
            used.insert(code);
        }
    }
    return true;
}

bool validCaptureButtons(const QString& text) {
    static const QSet<QString> actions{"translate", "long_shot", "record", "pin", "save", "cancel", "copy",
        "ocr", "ocr_doc", "ocr_table", "quick_save", "latex_ocr", "win_pin", "print", "image_edit"};
    QSet<QString> seen;
    for (const auto& token : text.split(u',')) {
        const auto action = token.section(u':', 0, 0).trimmed();
        bool ok = false;
        const int visibility = token.section(u':', 1).trimmed().toInt(&ok);
        if (!ok || visibility < 0 || visibility > 2 || !actions.contains(action) || seen.contains(action))
            return false;
        seen.insert(action);
    }
    return true;
}

bool validMarkButtons(const QString& text) {
    if (controlCharacters(text)) return false;
    if (text.trimmed().isEmpty()) return true;
    static const QSet<QString> tools{"geometry", "pencil", "arrow", "text", "serial", "mosaic", "eraser", "spotlight"};
    static const QRegularExpression separator(QStringLiteral("[+,]"));
    QSet<QString> seen;
    for (const auto& token : text.split(separator)) {
        const auto name = token.trimmed();
        if (!tools.contains(name) || seen.contains(name)) return false;
        seen.insert(name);
    }
    return true;
}

}  // namespace

bool isShortcutExtension(const QString& name) {
    return name == "global_shortcut_actions" || name == "builtin_shortcut_overrides";
}

std::vector<std::string> invalidShortcutExtensions(const SettingsData& data, const QJsonObject& extras) {
    std::vector<std::string> warnings;
    QSet<unsigned> used;
    for (const auto& binding : contracts::globalShortcuts) {
        if (auto chord = input::parseHotkey(QString::fromStdString(data.*binding.key)))
            used.insert(chord->modifiers << 8 | chord->key);
    }
    for (const auto& name : extras.keys()) {
        if (!isShortcutExtension(name)) continue;
        const auto value = extras.value(name);
        const auto text = value.toString();
        if (!value.isString() || text.toUcs4().size() > 8192 ||
            !(name == "global_shortcut_actions" ? validActionList(text, used) : validBuiltinShortcuts(text)))
            warnings.push_back(name.toStdString());
    }
    return warnings;
}

void validateValues(SettingsData& data, const StoragePolicyInfo& policy, std::vector<std::string>& warnings) {
    const auto defaults = encode({});
    auto values = encode(data);
    const auto reset = [&](const char* name) {
        values.insert(name, defaults.value(name));
        warnings.emplace_back(name);
    };
    const auto number = [&](const char* name) { return values.value(name).toInteger(); };
    const auto string = [&](const char* name) { return values.value(name).toString(); };
    const auto range = [&](const char* name, qint64 low, qint64 high) {
        const auto value = number(name);
        if (value < low || value > high) {
            values.insert(name, std::clamp(value, low, high));
            warnings.emplace_back(name);
        }
    };
    const auto choices = [&](const char* name, std::initializer_list<int> valid) {
        if (std::find(valid.begin(), valid.end(), number(name)) == valid.end()) reset(name);
    };
    const auto strings = [&](const char* name, std::initializer_list<const char*> valid) {
        const auto value = string(name);
        if (std::none_of(valid.begin(), valid.end(), [&](const char* item) { return value == item; }))
            reset(name);
    };
    for (const auto& name : values.keys()) {
        if (values.value(name).isString() && values.value(name).toString().toUcs4().size() > 8192)
            reset(name.toUtf8().constData());
    }

    struct Range { const char* field; qint64 low, high; };
    constexpr Range ranges[] = {
        {"desktop_toolbar_mode", 0, 2}, {"desktop_idle_opacity", 10, 100},
        {"capture_screenshot_mode", 0, 2}, {"capture_hdr_filter", 2, 3},
        {"element_detection", 0, 2}, {"max_capture_pixels", 1, 200000000},
        {"capture_qrcode_detect", 0, 3}, {"capture_detection_padding", -50, 999},
        {"capture_polygon_corner_radius", 0, 10}, {"capture_history_screenshots_limit", 0, 99999},
        {"capture_history_areas_limit", 0, 99999}, {"capture_border_width", 0, 20},
        {"capture_anchor_display", 0, 2}, {"capture_auxiliary_timing", 0, 2},
        {"capture_auxiliary_lines", 0, 31}, {"capture_sound_timing", 0, 31}, {"capture_wheel_functions", 0, 3},
        {"magnifier_content", 0, 255}, {"magnifier_power", 1, 100},
        {"theme_mode", 0, 2}, {"toolbar_icon_size", 0, 2}, {"color_dialog_style", 0, 1},
        {"serial_text_size_level", 0, 2}, {"serial_arrow_size_level", 0, 2}, {"pencil_cursor_type", 1, 3},
        {"pencil_shift_mode", 0, 5}, {"highlighter_default_mode", 0, 1}, {"quick_set_mark_rect", 0, 1},
        {"geometry_control_point_display", 0, 2}, {"broken_line_join_style", 0, 1}, {"broken_line_cap_style", 0, 1},
        {"max_pencil_width", 0, 999}, {"quick_mark_padding", 0, 999}, {"save_dialog_style", 0, 1},
        {"pin_restore_order", 0, 1}, {"pin_position", 0, 3}, {"pin_lock_type", 0, 15},
        {"pin_supported_types", 0, 31}, {"pin_confirmation_flags", 0, 15}, {"pin_wheel_scale_mode", 0, 6},
        {"pin_mid_button_scale_mode", 0, 6}, {"pin_repeat_action", 0, 3}, {"pin_replace_action", 0, 2},
        {"pin_title_position", 0, 1}, {"pin_thumbnail_zoom_mode", 0, 1}, {"pin_default_opacity", 10, 100},
        {"pin_wheel_step", 1, 100}, {"pin_wheel_fine_step", 1, 100}, {"pin_wheel_opacity_step", 1, 100},
        {"pin_through_opacity", 10, 100}, {"pin_history_limit", 0, 99999}, {"save_quality", 0, 100},
        {"save_quick_conflict", 0, 1}, {"save_auto_conflict", 0, 1}, {"save_quick_notification_action", 0, 2},
        {"save_after_actions", 0, 3}, {"save_auto_types", 0, 127}, {"save_auto_days", 1, 366},
        {"ocr_layout", 0, 2}, {"ocr_punctuation", 0, 2}, {"ocr_confirmation", 0, 7},
        {"translate_mode", 1, 2}, {"explorer_context_menu_mode", 0, 2}, {"upgrade_mode", 0, 2},
        {"upgrade_type", 0, 2}, {"long_shot_init_action", 0, 3}, {"save_quick_recording_conflict", 0, 1},
        {"record_toolbar_display_mode", 0, 2}, {"record_keyboard_max_history", 1, 10},
        {"record_keyboard_keep_time", 1, 10}, {"record_keyboard_max_continue_char", 1, 50},
    };
    for (const auto& [name, low, high] : ranges) range(name, low, high);
    for (auto name : {"tray_single_action", "tray_double_action", "tray_middle_action"})
        choices(name, {0, 1, 2, 4, 8, 16});
    for (auto name : {"capture_double_action", "capture_middle_action"})
        choices(name, {1, 2, 5, 6, 7, 9, 16});
    choices("text_auto_line_wrap", {0, 3, 4});
    choices("mark_secondary_editing", {0, 1, 2, 4});
    choices("capture_zoom_out_on_copy", {0, 100, 150, 200, 250, 300});
    choices("clipboard_image_file_format", {-1, 0, 1, 2, 3, 4, 7});
    choices("record_fps", {15, 24, 30, 60});
    strings("information_unit", {"px", "dp"});
    strings("glass_effect", {"liquid", "acrylic", "solid"});
    strings("capture_backend", {"auto", "dxcam", "qt"});
    strings("capture_border_color_mode", {"auto", "color"});
    strings("serial_outline_color_mode", {"auto", "color"});
    strings("save_format", {"png", "tiff", "bmp", "jpg", "webp", "avif"});
    strings("translate_provider", {"local", "youdao", "baidu", "ai"});
    strings("translate_display_mode", {"overlay", "bilingual"});
    strings("record_format", {"mp4", "gif", "webp"});
    strings("app_language", {"auto", "zh-cn", "zh-cht", "en-us", "ja-jp", "ko-kr", "fr-fr", "de-de", "es-es", "pt-pt"});

    const QRegularExpression color(QStringLiteral("^#[0-9a-fA-F]{8}$"));
    for (auto name : {"theme_color", "tray_icon_color", "capture_border_color", "capture_mask_color",
                      "pin_lock_color", "pin_through_shadow_color", "serial_outline_color", "magnifier_grid_color"})
        if (!color.match(string(name)).hasMatch()) reset(name);

    const auto font = string("theme_font");
    if (font.trimmed().isEmpty() || font.size() > 128 || controlCharacters(font) ||
        font.contains(QRegularExpression(QStringLiteral(R"(['"{};\\])")))) reset("theme_font");
    for (auto name : {"desktop_always_show", "desktop_more", "desktop_always_hide", "desktop_hide_processes",
                      "global_mouse_ignore_processes"})
        if (controlCharacters(string(name))) reset(name);
    if (!validShortcutExclusions(string("shortcuts_ignore_processes"))) reset("shortcuts_ignore_processes");
    for (auto name : {"translate_target_lang", "translate_fallback_lang"})
        if (string(name).trimmed().isEmpty()) reset(name);
    const QRegularExpression ocrTag(QStringLiteral("^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*$"));
    const auto language = string("ocr_language");
    if (language != "follow_software" && (language.size() > 64 || !ocrTag.match(language).hasMatch()))
        reset("ocr_language");

    const auto tray = string("tray_icon_mode");
    if (tray != "auto" && tray != "src" && tray != "color" && tray != "hide" &&
        (controlCharacters(tray) || permittedPath(policy, nativePath(tray)).empty())) reset("tray_icon_mode");
    const auto dir = string("capture_directory");
    if (!dir.isEmpty() && permittedPath(policy, nativePath(dir)).empty()) reset("capture_directory");
    const auto root = string("capture_directory").isEmpty() ? policy.dataDirectory / "captures"
                                                            : nativePath(string("capture_directory"));
    for (auto name : {"save_manual_template", "save_quick_template", "save_auto_template", "save_quick_recording_template"}) {
        const auto field = QLatin1StringView(name);
        const auto directory = field == "save_auto_template" ? root / "SwooframeAutoSave" : root;
        if (!validSaveTemplate(string(name), field == "save_manual_template", field == "save_quick_recording_template",
                               directory, policy)) reset(name);
    }
    if (!validProxy(string("network_proxy"))) reset("network_proxy");
    if (!validColorFormats(string("magnifier_color_formats"))) reset("magnifier_color_formats");
    if (!validCaptureButtons(string("capture_function_buttons"))) reset("capture_function_buttons");
    if (!validMarkButtons(string("mark_toolbar_buttons"))) reset("mark_toolbar_buttons");
    if (string("magnifier_color_formats").isEmpty())
        strings("magnifier_color_format", {"RGB", "BGR", "HEX", "#HEX", "HSV", "HSL"});

    QSet<unsigned> used;
    for (const auto& binding : contracts::globalShortcuts) {
        const auto* name = binding.field;
        if (string(name).isEmpty()) continue;
        auto chord = input::parseHotkey(string(name));
        if (!chord || used.contains(chord->modifiers << 8 | chord->key)) {
            reset(name);
            chord = input::parseHotkey(string(name));
            if (chord && used.contains(chord->modifiers << 8 | chord->key)) {
                values.insert(name, QString{});
                continue;
            }
        }
        if (chord) used.insert(chord->modifiers << 8 | chord->key);
    }
    for (const auto& name : values.keys()) {
        const bool global = name.startsWith(QStringLiteral("global_mouse_shot_and_"));
        if (!global && !name.startsWith(QStringLiteral("pin_mouse_")) &&
            name != "pin_select_roi_region" && name != "pin_move_roi_region") continue;
        const auto value = values.value(name).toInteger();
        if (value == 0) continue;
        const auto trigger = value & 0xffff;
        qint64 allowed = 0x6c3f;
        if (global || name.endsWith("region") || name.startsWith("pin_mouse_adjust") || name == "pin_mouse_drag_content")
            allowed = 0x9380;
        if (name.startsWith("pin_mouse_scale") || name == "pin_mouse_opacity") allowed = 0x40;
        if ((value & ~0x1e00ffffLL) || !trigger || (trigger & (trigger - 1)) ||
            !(allowed & trigger) || (global && !(value & 0x1e000000))) reset(name.toUtf8().constData());
    }
    decode(values, data, false);
}

}  // namespace swooframe::core::config
