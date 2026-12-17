#pragma once

#include "swooframe/contracts/i_global_input.hpp"
#include "swooframe/contracts/settings_data.hpp"

namespace swooframe::contracts {

struct GlobalShortcut {
    GlobalActionId action;
    const char* field;
    const char* label;
    std::string SettingsData::*key;
};

inline constexpr GlobalShortcut globalShortcuts[]{
    {GlobalActionId::Capture, "capture_hotkey", "截图", &SettingsData::capture_hotkey},
    {GlobalActionId::DelayCapture, "delay_capture_hotkey", "自定义 / 延时截图", &SettingsData::delay_capture_hotkey},
    {GlobalActionId::CaptureCopy, "capture_copy_hotkey", "截图并复制", &SettingsData::capture_copy_hotkey},
    {GlobalActionId::PinClipboard, "pin_hotkey", "贴图", &SettingsData::pin_hotkey},
    {GlobalActionId::RestorePin, "restore_pin_hotkey", "恢复上次关闭的贴图", &SettingsData::restore_pin_hotkey},
    {GlobalActionId::SwitchPinGroup, "pin_group_hotkey", "切换贴图组", &SettingsData::pin_group_hotkey},
    {GlobalActionId::ClosePins, "close_pins_hotkey", "关闭所有贴图", &SettingsData::close_pins_hotkey},
    {GlobalActionId::TogglePins, "toggle_pins_hotkey", "隐藏 / 显示所有贴图", &SettingsData::toggle_pins_hotkey},
    {GlobalActionId::ToggleOthers, "toggle_others_hotkey", "隐藏 / 显示其他贴图", &SettingsData::toggle_others_hotkey},
    {GlobalActionId::PinFile, "pin_file_hotkey", "贴图当前选中文件", &SettingsData::pin_file_hotkey},
    {GlobalActionId::TogglePenetration, "penetration_hotkey", "切换鼠标穿透", &SettingsData::penetration_hotkey},
    {GlobalActionId::ToggleShortcuts, "toggle_shortcuts_hotkey", "禁用 / 启用其他快捷键", &SettingsData::toggle_shortcuts_hotkey},
    {GlobalActionId::TranslateCapture, "translate_hotkey", "截图翻译", &SettingsData::translate_hotkey},
};

}  // namespace swooframe::contracts
