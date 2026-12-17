#include "settings_internal.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QRegularExpression>

#include <map>

namespace swooframe::core::config {
namespace {

struct LegacyField {
    QLatin1StringView key;
    QLatin1StringView field;
};

constexpr LegacyField legacyFields[] = {
    {QLatin1StringView("AfterSaveActions"), QLatin1StringView("save_after_actions")},
    {QLatin1StringView("Appearance.ColorDialogStyle"), QLatin1StringView("color_dialog_style")},
    {QLatin1StringView("Appearance.Lock Color"), QLatin1StringView("pin_lock_color")},
    {QLatin1StringView("Appearance.Mask Color"), QLatin1StringView("capture_mask_color")},
    {QLatin1StringView("Appearance.Mouse Penetration Color"), QLatin1StringView("pin_through_shadow_color")},
    {QLatin1StringView("Appearance.SaveDialogStyle"), QLatin1StringView("save_dialog_style")},
    {QLatin1StringView("Appearance.Screenshot.AnchorDisplayMode"), QLatin1StringView("capture_anchor_display")},
    {QLatin1StringView("Appearance.Screenshot.SelectionBorderWidth"), QLatin1StringView("capture_border_width")},
    {QLatin1StringView("Appearance.Screenshot.ShowPresetSwitchAnimation"), QLatin1StringView("capture_switch_animation")},
    {QLatin1StringView("Appearance.Theme Color"), QLatin1StringView("theme_color")},
    {QLatin1StringView("Appearance.ThemeFont"), QLatin1StringView("theme_font")},
    {QLatin1StringView("Appearance.ThemeMode"), QLatin1StringView("theme_mode")},
    {QLatin1StringView("Appearance.ToolBarIconSize"), QLatin1StringView("toolbar_icon_size")},
    {QLatin1StringView("Arrow.disableArrowCurveControlPoint"), QLatin1StringView("arrow_disable_curve_control_point")},
    {QLatin1StringView("Arrow.disableArrowDoubleClickComment"), QLatin1StringView("arrow_disable_double_click_comment")},
    {QLatin1StringView("Auto Mosaic.autoProcessPrivacyMosaic"), QLatin1StringView("auto_process_privacy_mosaic")},
    {QLatin1StringView("Broken line.brokenLineCapStyle"), QLatin1StringView("broken_line_cap_style")},
    {QLatin1StringView("Broken line.brokenLineJoinStyle"), QLatin1StringView("broken_line_join_style")},
    {QLatin1StringView("Built-in Shortcut.MixingKeypadMainKeyboard"), QLatin1StringView("shortcuts_mix_keypad")},
    {QLatin1StringView("Clipboard.CopyImageFileFormat"), QLatin1StringView("clipboard_image_file_format")},
    {QLatin1StringView("DisableMouseWheelAdjustTool"), QLatin1StringView("mark_disable_wheel_adjust")},
    {QLatin1StringView("displayMaskOnShot"), QLatin1StringView("global_mouse_display_mask")},
    {QLatin1StringView("Eraser.eraserReEditing"), QLatin1StringView("eraser_re_editing")},
    {QLatin1StringView("Geometry.controlPointDisplay"), QLatin1StringView("geometry_control_point_display")},
    {QLatin1StringView("Highlighter.defaultMode"), QLatin1StringView("highlighter_default_mode")},
    {QLatin1StringView("IgnoreCopyMacros"), QLatin1StringView("ignore_copy_macros")},
    {QLatin1StringView("LimitContentToSelection"), QLatin1StringView("mark_limit_to_selection")},
    {QLatin1StringView("MarkSecondaryEditing"), QLatin1StringView("mark_secondary_editing")},
    {QLatin1StringView("MaxPencilWidth"), QLatin1StringView("max_pencil_width")},
    {QLatin1StringView("NonDefaultConfigItemsFontNotBold"), QLatin1StringView("settings_nondefault_plain")},
    {QLatin1StringView("Pencil.pencilShiftMode"), QLatin1StringView("pencil_shift_mode")},
    {QLatin1StringView("Pencil.smoothHandwriting"), QLatin1StringView("pencil_smooth_handwriting")},
    {QLatin1StringView("PencilCursorType"), QLatin1StringView("pencil_cursor_type")},
    {QLatin1StringView("Pin.ActionOnRepeatPin"), QLatin1StringView("pin_repeat_action")},
    {QLatin1StringView("Pin.ActionOnReplace"), QLatin1StringView("pin_replace_action")},
    {QLatin1StringView("Pin.ConfirmationFlags"), QLatin1StringView("pin_confirmation_flags")},
    {QLatin1StringView("Pin.defalutTextSelectable"), QLatin1StringView("pin_default_text_selectable")},
    {QLatin1StringView("Pin.DefaultTransparency"), QLatin1StringView("pin_default_opacity")},
    {QLatin1StringView("Pin.enableWheelZoomInRoiMode"), QLatin1StringView("pin_wheel_zoom_in_thumbnail")},
    {QLatin1StringView("Pin.ensureDisplayed"), QLatin1StringView("pin_ensure_displayed")},
    {QLatin1StringView("Pin.fitToScreen"), QLatin1StringView("pin_auto_shrink")},
    {QLatin1StringView("Pin.hideOthersOnShake"), QLatin1StringView("pin_hide_on_shake")},
    {QLatin1StringView("Pin.keepOtherPinsHiddenOnNewPin"), QLatin1StringView("pin_keep_hidden_on_new")},
    {QLatin1StringView("Pin.LockType"), QLatin1StringView("pin_lock_type")},
    {QLatin1StringView("Pin.MaxHistoryCount"), QLatin1StringView("pin_history_limit")},
    {QLatin1StringView("Pin.maxOpacityMousePenetration"), QLatin1StringView("pin_through_opacity")},
    {QLatin1StringView("Pin.MidButtonScaleMode"), QLatin1StringView("pin_mid_button_scale_mode")},
    {QLatin1StringView("Pin.mouseAdjust"), QLatin1StringView("pin_mouse_adjust")},
    {QLatin1StringView("Pin.mouseAdjustWithoutFloatLayer"), QLatin1StringView("pin_mouse_adjust_ignore_ocr")},
    {QLatin1StringView("Pin.mouseClose"), QLatin1StringView("pin_mouse_close")},
    {QLatin1StringView("Pin.mouseCopy"), QLatin1StringView("pin_mouse_copy")},
    {QLatin1StringView("Pin.mouseCopyAndClose"), QLatin1StringView("pin_mouse_copy_and_close")},
    {QLatin1StringView("Pin.mouseCopyText"), QLatin1StringView("pin_mouse_copy_text")},
    {QLatin1StringView("Pin.mouseDestory"), QLatin1StringView("pin_mouse_destroy")},
    {QLatin1StringView("Pin.mouseDragContent"), QLatin1StringView("pin_mouse_drag_content")},
    {QLatin1StringView("Pin.mouseMarkBar"), QLatin1StringView("pin_mouse_mark_bar")},
    {QLatin1StringView("Pin.mouseMenu"), QLatin1StringView("pin_mouse_menu")},
    {QLatin1StringView("Pin.mouseMultiSelect"), QLatin1StringView("pin_mouse_multi_select")},
    {QLatin1StringView("Pin.mouseOpacity"), QLatin1StringView("pin_mouse_opacity")},
    {QLatin1StringView("Pin.mouseReset"), QLatin1StringView("pin_mouse_reset")},
    {QLatin1StringView("Pin.mouseRoi"), QLatin1StringView("pin_mouse_roi")},
    {QLatin1StringView("Pin.mouseScale"), QLatin1StringView("pin_mouse_scale")},
    {QLatin1StringView("Pin.mouseScaleFineTune"), QLatin1StringView("pin_mouse_scale_fine")},
    {QLatin1StringView("Pin.MouseWheelScaleMode"), QLatin1StringView("pin_wheel_scale_mode")},
    {QLatin1StringView("Pin.moveRoiRegion"), QLatin1StringView("pin_move_roi_region")},
    {QLatin1StringView("Pin.PinPosition"), QLatin1StringView("pin_position")},
    {QLatin1StringView("Pin.PinSupportedType"), QLatin1StringView("pin_supported_types")},
    {QLatin1StringView("Pin.resizeByMouseOnBorder"), QLatin1StringView("pin_border_resize")},
    {QLatin1StringView("Pin.restorePinRange"), QLatin1StringView("pin_restore_order")},
    {QLatin1StringView("Pin.restoreUnclosedOnStartup"), QLatin1StringView("pin_restore_on_startup")},
    {QLatin1StringView("Pin.SaveCopyImageType"), QLatin1StringView("pin_export_original")},
    {QLatin1StringView("Pin.selectRoiRegion"), QLatin1StringView("pin_select_roi_region")},
    {QLatin1StringView("Pin.showLockTips"), QLatin1StringView("pin_show_lock_tips")},
    {QLatin1StringView("Pin.showMenuShortcut"), QLatin1StringView("pin_show_menu_shortcut")},
    {QLatin1StringView("Pin.showMouseThroughToolBar"), QLatin1StringView("pin_through_toolbar")},
    {QLatin1StringView("Pin.showTaskbarIconWhenUnpinned"), QLatin1StringView("pin_show_taskbar_when_unpinned")},
    {QLatin1StringView("Pin.ShowWindowShadow"), QLatin1StringView("pin_show_shadow")},
    {QLatin1StringView("Pin.staysOnTop"), QLatin1StringView("pin_default_topmost")},
    {QLatin1StringView("Pin.textSelectableInRoiMode"), QLatin1StringView("pin_text_selectable_in_thumbnail")},
    {QLatin1StringView("Pin.thumbnailZoomMode"), QLatin1StringView("pin_thumbnail_zoom_mode")},
    {QLatin1StringView("Pin.TitlePosition"), QLatin1StringView("pin_title_position")},
    {QLatin1StringView("Pin.WheelOpacityStep"), QLatin1StringView("pin_wheel_opacity_step")},
    {QLatin1StringView("Pin.WheelScaleStep"), QLatin1StringView("pin_wheel_step")},
    {QLatin1StringView("Pin.WheelScaleStepFine"), QLatin1StringView("pin_wheel_fine_step")},
    {QLatin1StringView("Pin.Window Pin.HideOriginalWindow"), QLatin1StringView("pin_hide_original_window")},
    {QLatin1StringView("QuicklySetMarkRect"), QLatin1StringView("quick_set_mark_rect")},
    {QLatin1StringView("QuickMarkPadding"), QLatin1StringView("quick_mark_padding")},
    {QLatin1StringView("rememberLastToolInPin"), QLatin1StringView("mark_remember_last_tool_pin")},
    {QLatin1StringView("rememberLastToolInScreenShot"), QLatin1StringView("mark_remember_last_tool_screenshot")},
    {QLatin1StringView("RememberToolbarToolSelection"), QLatin1StringView("mark_remember_toolbar_selection")},
    {QLatin1StringView("SaveQuality"), QLatin1StringView("save_quality")},
    {QLatin1StringView("Screenshot.AdjustmentFunctionButtons"), QLatin1StringView("capture_function_buttons")},
    {QLatin1StringView("Screenshot.AutoDetectBoundaries"), QLatin1StringView("capture_auto_expand")},
    {QLatin1StringView("Screenshot.AuxiliaryItem"), QLatin1StringView("capture_auxiliary_lines")},
    {QLatin1StringView("Screenshot.ConfirmOnCloseByKey"), QLatin1StringView("capture_confirm_close_by_key")},
    {QLatin1StringView("Screenshot.DisplaySecondaryButton"), QLatin1StringView("capture_display_secondary_buttons")},
    {QLatin1StringView("Screenshot.ElementDetectionPadding"), QLatin1StringView("capture_detection_padding")},
    {QLatin1StringView("Screenshot.HDRScreenshotFilter"), QLatin1StringView("capture_hdr_filter")},
    {QLatin1StringView("Screenshot.MagnifierContent"), QLatin1StringView("magnifier_content")},
    {QLatin1StringView("Screenshot.MagnifierPower"), QLatin1StringView("magnifier_power")},
    {QLatin1StringView("Screenshot.MagnifierSmoothZoom"), QLatin1StringView("magnifier_smooth_zoom")},
    {QLatin1StringView("Screenshot.MagnifyingGridLinesColor"), QLatin1StringView("magnifier_grid_color")},
    {QLatin1StringView("Screenshot.MagnifyingShortCutTips"), QLatin1StringView("magnifier_shortcut_tips")},
    {QLatin1StringView("Screenshot.MaxHistoryScreenshotAreasCount"), QLatin1StringView("capture_history_areas_limit")},
    {QLatin1StringView("Screenshot.MaxHistoryScreenshotCount"), QLatin1StringView("capture_history_screenshots_limit")},
    {QLatin1StringView("Screenshot.PasteAfterCopy"), QLatin1StringView("capture_paste_after_copy")},
    {QLatin1StringView("Screenshot.Polygon screenshot.PolygonCornerRadius"), QLatin1StringView("capture_polygon_corner_radius")},
    {QLatin1StringView("Screenshot.qrCodeDetect"), QLatin1StringView("capture_qrcode_detect")},
    {QLatin1StringView("Screenshot.SaveAndCopy"), QLatin1StringView("capture_pin_copy")},
    {QLatin1StringView("Screenshot.Screenshot mode"), QLatin1StringView("capture_screenshot_mode")},
    {QLatin1StringView("Screenshot.ScreenshotLeftDoubleClickAction"), QLatin1StringView("capture_double_action")},
    {QLatin1StringView("Screenshot.ScreenshotMidClickAction"), QLatin1StringView("capture_middle_action")},
    {QLatin1StringView("Screenshot.ScreenShotSoundTiming"), QLatin1StringView("capture_sound_timing")},
    {QLatin1StringView("Screenshot.ScreenshotWheelFunction"), QLatin1StringView("capture_wheel_functions")},
    {QLatin1StringView("Screenshot.ShowAuxiliaryTiming"), QLatin1StringView("capture_auxiliary_timing")},
    {QLatin1StringView("Screenshot.ShowInfoBar"), QLatin1StringView("capture_show_info")},
    {QLatin1StringView("Screenshot.ShowMagnifying"), QLatin1StringView("capture_show_magnifier")},
    {QLatin1StringView("Screenshot.showShortCutTips"), QLatin1StringView("capture_shortcut_tips")},
    {QLatin1StringView("Screenshot.UIDetection"), QLatin1StringView("element_detection")},
    {QLatin1StringView("Screenshot.ZoomOutOnCopy"), QLatin1StringView("capture_zoom_out_on_copy")},
    {QLatin1StringView("Serial.arrowSizeLevel"), QLatin1StringView("serial_arrow_size_level")},
    {QLatin1StringView("Serial.autoUpdateSerialItemWhenDelteSerialItem"), QLatin1StringView("serial_auto_update_on_delete")},
    {QLatin1StringView("Serial.globalCounting"), QLatin1StringView("serial_global_counting")},
    {QLatin1StringView("Serial.startFromZero"), QLatin1StringView("serial_start_from_zero")},
    {QLatin1StringView("Serial.textSizeLevel"), QLatin1StringView("serial_text_size_level")},
    {QLatin1StringView("Share Analytics.UploadCrashInformation"), QLatin1StringView("upload_crash_information")},
    {QLatin1StringView("Shortcuts/Actions.disableOnGameFullScreen"), QLatin1StringView("shortcuts_disable_fullscreen_game")},
    {QLatin1StringView("Taskbar Tray.DoubleClickAction"), QLatin1StringView("tray_double_action")},
    {QLatin1StringView("Taskbar Tray.MidClickAction"), QLatin1StringView("tray_middle_action")},
    {QLatin1StringView("Taskbar Tray.SingleClickAction"), QLatin1StringView("tray_single_action")},
    {QLatin1StringView("Text Recognition.CopyTextConfirmation"), QLatin1StringView("ocr_confirmation")},
    {QLatin1StringView("Text Recognition.OcrLayout"), QLatin1StringView("ocr_layout")},
    {QLatin1StringView("Text Recognition.PunctuationProcessing"), QLatin1StringView("ocr_punctuation")},
    {QLatin1StringView("Text Recognition.RemoveSpaces"), QLatin1StringView("ocr_remove_spaces")},
    {QLatin1StringView("Text.textAutoLineWrap"), QLatin1StringView("text_auto_line_wrap")},
    {QLatin1StringView("Translate.TranslationMode"), QLatin1StringView("translate_mode")},
    {QLatin1StringView("UseTheSameColorForAllTools"), QLatin1StringView("mark_same_color_for_all")},
    {QLatin1StringView("Watermark.autoAddWatermarkInScreenShot"), QLatin1StringView("watermark_auto_add_screenshot")},
    {QLatin1StringView("WriteExif"), QLatin1StringView("save_write_exif")},
    {QLatin1StringView("System.Explorer Context Menu"), QLatin1StringView("explorer_context_menu_mode")},
    {QLatin1StringView("System.Run After Boot"), QLatin1StringView("run_after_boot")},
    {QLatin1StringView("System.Run After Boot.RunAsAdmin"), QLatin1StringView("run_as_admin")},
};

constexpr LegacyField aliases[] = {
    {QLatin1StringView("MixingKeypadMainKeyboard"), QLatin1StringView("shortcuts_mix_keypad")},
    {QLatin1StringView("disableOnGameFullScreen"), QLatin1StringView("shortcuts_disable_fullscreen_game")},
};

bool secret(const QString& field) {
    return field == "youdao_app_key" || field == "youdao_app_secret" ||
           field == "baidu_app_id" || field == "baidu_app_secret" || field == "ai_api_key";
}

bool systemLocal(const QString& field) {
    return field == "desktop_toolbar_mode" || field == "tray_icon_mode" ||
           field == "network_proxy" || field == "run_after_boot" ||
           field == "run_as_admin" || field == "explorer_context_menu_mode";
}

bool saveLocation(const QString& field) {
    return field == "capture_directory" ||
           field == "save_manual_template" || field == "save_auto_template" ||
           field == "save_quick_template" || field == "save_quick_recording_template";
}

bool windowsScoped(const QString& field) {
    return field == "theme_font" || field == "shortcuts_mix_keypad" ||
           field == "shortcuts_disable_fullscreen_game" || field == "shortcuts_ignore_processes";
}

bool originalColor(const QString& field) {
    return field == "magnifier_grid_color" || field == "theme_color" ||
           field == "pin_lock_color" || field == "capture_mask_color" ||
           field == "pin_through_shadow_color";
}

QJsonObject profileValues(const SettingsData& data, const QJsonObject& extras) {
    auto values = encode(data);
    for (const auto& key : extras.keys())
        if (isShortcutExtension(key)) values.insert(key, extras.value(key));
    return values;
}

QString nativeKey(const QString& name, const QJsonObject& defaults, int& priority) {
    for (const auto& entry : legacyFields) {
        if (entry.key == name) {
            priority += 2;
            return entry.field.toString();
        }
    }
    for (const auto& entry : aliases) {
        if (entry.key == name) {
            priority += 1;
            return entry.field.toString();
        }
    }
    return defaults.contains(name) ? name : QString{};
}

QJsonValue decodedColor(const QJsonValue& value) {
    quint64 number = 0;
    if (value.isString()) {
        static const QRegularExpression decimal(QStringLiteral("^[0-9]{1,10}$"));
        const auto text = value.toString();
        if (!decimal.match(text).hasMatch()) return {};
        number = text.toULongLong();
    } else {
        number = value.toInteger(-1);
    }
    if (number > 0xffffffffULL) return {};
    return QStringLiteral("#%1").arg(number, 8, 16, QLatin1Char('0'));
}

QJsonObject redactProxy(const QString& input) {
    const auto proxy = QJsonDocument::fromJson(input.toUtf8()).object();
    const auto type = proxy.value("type").toInt();
    const auto port = proxy.value("port").toInt();
    const auto host = proxy.value("host").toString().trimmed();
    const auto username = proxy.value("username").toString();
    if (!type && !port && host.isEmpty() && username.isEmpty()) return {};
    return {{"type", type}, {"host", host}, {"port", port}, {"username", username}, {"password", ""}};
}

QJsonValue withoutProxyPassword(const QJsonValue& value) {
    if (value.toString().isEmpty()) return value;
    const auto proxy = redactProxy(value.toString());
    return proxy.isEmpty() ? QString{} : QString::fromUtf8(QJsonDocument(proxy).toJson(QJsonDocument::Compact));
}

}  // namespace

QJsonObject encodeProfile(const SettingsData& data, const QJsonObject& extras,
                          const contracts::PixconfExportOptions& options) {
    const auto values = profileValues(data, extras);
    const auto defaults = profileValues({}, {{"global_shortcut_actions", ""}, {"builtin_shortcut_overrides", ""}});
    const auto timestamp = QDateTime::currentSecsSinceEpoch();
    QJsonObject profile;
    for (auto it = values.constBegin(); it != values.constEnd(); ++it) {
        const auto field = it.key();
        QJsonValue value = it.value();
        if ((!options.includeSecrets && secret(field)) ||
            (!options.includeSystemLocal && (systemLocal(field) || saveLocation(field))))
            continue;
        if (value == defaults.value(field)) continue;
        auto key = field;
        for (const auto& entry : legacyFields) {
            if (entry.field == field) {
                key = entry.key.toString();
                break;
            }
        }
        if (key != field && originalColor(field))
            value = QString::number(value.toString().mid(1).toUInt(nullptr, 16));
        if (key != field && windowsScoped(field)) key += QStringLiteral("#s.win");
        if (field == "network_proxy" && !options.includeSecrets) value = withoutProxyPassword(value);
        profile.insert(key, QJsonObject{{"t", timestamp}, {"v", value}});
    }
    return profile;
}

QJsonObject encodeProjectProfile(const SettingsData& data, const QJsonObject& extras,
                                 const contracts::PixconfExportOptions& options) {
    auto values = profileValues(data, extras);
    for (const auto field : {"global_shortcut_actions", "builtin_shortcut_overrides"})
        if (!values.contains(field)) values.insert(field, QString{});
    // Python's versioned JSON contains the full profile except secrets. Host
    // preferences are protected on import, including when restoring the backup.
    if (!options.includeSecrets)
        for (const auto& field : values.keys())
            if (secret(field)) values.remove(field);
    if (!options.includeSecrets && values.contains("network_proxy"))
        values.insert("network_proxy", withoutProxyPassword(values.value("network_proxy")));
    return {{"schema", "swooframe-settings"}, {"version", 1}, {"settings", values}};
}

SettingsIoResult applyProfile(const QJsonObject& object, bool pixconfExtension,
                              const contracts::PixconfImportOptions& options, SettingsData& data, QJsonObject& extras) {
    const auto defaults = profileValues({}, {{"global_shortcut_actions", ""}, {"builtin_shortcut_overrides", ""}});
    QJsonObject values;
    if (object.contains("schema")) {
        if (!supportedProfileSchema(object.value("schema")) ||
            object.value("version").toInteger() != 1 || !object.value("settings").isObject())
            return {false, "Invalid Swooframe settings profile", {}};
        values = object.value("settings").toObject();
    } else {
        if (object.isEmpty() && !pixconfExtension) return {false, "Invalid .pixconf profile", {}};
        std::map<QString, int> priorities;
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            auto key = it.key();
            int priority = 0;
            const auto scope = key.lastIndexOf(u'#');
            if (scope >= 0) {
                if (key.mid(scope) != QStringLiteral("#s.win")) continue;
                priority = 4;
                key.truncate(scope);
            }
            const auto field = nativeKey(key, defaults, priority);
            if (field.isEmpty()) {
                if (!it.value().isObject()) return {false, "Invalid .pixconf record", {}};
                continue;
            }
            if ((!options.applySecrets && secret(field)) ||
                (!options.applySystemLocal && (systemLocal(field) || saveLocation(field))))
                continue;
            const auto record = it.value().toObject();
            if (record.isEmpty() || (!record.contains("v") && !record.contains("t")) ||
                (record.contains("t") && record.value("t").toInteger(-1) < 0))
                return {false, "Invalid .pixconf record: " + key.toStdString(), {}};
            if (priorities.contains(field) && priorities[field] >= priority) continue;
            auto value = record.value("v");
            if (value.isUndefined()) {
                value = defaults.value(field);
            } else if (field != key && originalColor(field)) {
                value = decodedColor(value);
            }
            values.insert(field, value);
            priorities[field] = priority;
        }
    }

    for (const auto& field : values.keys()) {
        if (isShortcutExtension(field)) {
            extras.insert(field, values.take(field));
            continue;
        }
        if ((!options.applySecrets && secret(field)) || (!options.applySystemLocal && systemLocal(field))) {
            values.remove(field);
        } else if (field == "network_proxy" && !options.applySecrets && values.value(field).isString()) {
            const auto incoming = values.value(field).toString();
            const auto parsed = QJsonDocument::fromJson(incoming.toUtf8());
            if (parsed.isObject()) {
                auto proxy = parsed.object();
                proxy.remove(QStringLiteral("password"));
                const auto existing = QJsonDocument::fromJson(QByteArray::fromStdString(data.network_proxy)).object();
                if (existing.value("type") == proxy.value("type") &&
                    existing.value("host") == proxy.value("host") &&
                    existing.value("port") == proxy.value("port") &&
                    existing.value("username") == proxy.value("username") &&
                    existing.contains("password"))
                    proxy.insert("password", existing.value("password"));
                values.insert(field, QString::fromUtf8(QJsonDocument(proxy).toJson(QJsonDocument::Compact)));
            }
        }
    }
    auto result = decode(values, data, true);
    if (result.ok && values.contains("save_manual_template")) migrateSaveTemplate(data);
    if (result.ok && values.contains("capture_hotkey") && !values.contains("delay_capture_hotkey")) preserveShortcutOverrides(data, extras, values);
    return result;
}

}  // namespace swooframe::core::config
