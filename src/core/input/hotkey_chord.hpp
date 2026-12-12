#pragma once

#include <optional>
#include <utility>

#include <QString>
#include <QStringList>

namespace pixelpin::core::input {

struct HotkeyChord {
    unsigned modifiers;
    unsigned key;
};

inline std::optional<HotkeyChord> parseHotkey(const QString& text) {
    auto parts = text.toUpper().split(u'+');
    const auto key = parts.takeLast().trimmed();
    unsigned modifiers = 0;
    for (const auto& part : parts) {
        const auto name = part.trimmed();
        if (name == "ALT") modifiers |= 1;
        else if (name == "CTRL" || name == "CONTROL") modifiers |= 2;
        else if (name == "SHIFT") modifiers |= 4;
        else return {};
    }
    if (key.startsWith(u'F') && key.size() > 1) {
        bool ok = false;
        const auto number = key.mid(1).toUInt(&ok);
        if (ok && number >= 1 && number <= 24 && number != 12)
            return HotkeyChord{modifiers, 0x6f + number};
    }
    if (!modifiers) return {};
    if (key.size() == 1 && ((key[0] >= u'A' && key[0] <= u'Z') || (key[0] >= u'0' && key[0] <= u'9')))
        return HotkeyChord{modifiers, key[0].unicode()};
    constexpr std::pair<QLatin1StringView, unsigned> names[] = {
        {QLatin1StringView("BACKSPACE"), 0x08}, {QLatin1StringView("TAB"), 0x09},
        {QLatin1StringView("ENTER"), 0x0d}, {QLatin1StringView("RETURN"), 0x0d},
        {QLatin1StringView("SPACE"), 0x20}, {QLatin1StringView("PGUP"), 0x21},
        {QLatin1StringView("PGDOWN"), 0x22}, {QLatin1StringView("END"), 0x23},
        {QLatin1StringView("HOME"), 0x24}, {QLatin1StringView("LEFT"), 0x25},
        {QLatin1StringView("UP"), 0x26}, {QLatin1StringView("RIGHT"), 0x27},
        {QLatin1StringView("DOWN"), 0x28}, {QLatin1StringView("INSERT"), 0x2d},
        {QLatin1StringView("INS"), 0x2d}, {QLatin1StringView("DELETE"), 0x2e},
        {QLatin1StringView("DEL"), 0x2e},
    };
    for (const auto& [name, code] : names)
        if (name == key) return HotkeyChord{modifiers, code};
    return {};
}

}  // namespace pixelpin::core::input
