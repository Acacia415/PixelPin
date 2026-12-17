#pragma once

#include <string_view>

#include "swooframe/contracts/builtin_shortcuts.hpp"

class QKeyEvent;
class QString;
namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

[[nodiscard]] QString builtinShortcutText(std::string_view id, const contracts::ISettingsStore* store);
[[nodiscard]] QString builtinKeyText(const QKeyEvent& event, bool mixKeypad);
[[nodiscard]] std::string_view matchBuiltinKey(const QKeyEvent& event, contracts::ShortcutWindow window,
                                              const contracts::ISettingsStore* store, bool mixKeypad);

}  // namespace swooframe::ui
