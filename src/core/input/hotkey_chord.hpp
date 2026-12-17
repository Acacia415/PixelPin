#pragma once

#include <optional>
#include <utility>

#include <QString>
#include <QStringList>

namespace swooframe::core::input {

struct HotkeyChord {
    unsigned modifiers;
    unsigned key;
};

inline std::optional<HotkeyChord> parseHotkey(const QString& text) {
    auto normalized = text.trimmed().toUpper();
    if (normalized.endsWith("++")) normalized.replace(normalized.size() - 1, 1, "PLUS");
    auto parts = normalized.split(u'+');
    const auto key = parts.takeLast().trimmed();
    unsigned modifiers = 0;
    for (const auto& part : parts) {
        const auto name = part.trimmed();
        if (name == "ALT") modifiers |= 1;
        else if (name == "CTRL" || name == "CONTROL") modifiers |= 2;
        else if (name == "SHIFT") modifiers |= 4;
        else if (name == "WIN" || name == "META") modifiers |= 8;
        else if (name == "NUM") {
            if (key.size() != 1 || key[0] < u'0' || key[0] > u'9') return {};
            modifiers |= 16;
        } else return {};
    }
    if (key.startsWith(u'F') && key.size() > 1) {
        bool ok = false;
        const auto number = key.mid(1).toUInt(&ok);
        if (ok && number >= 1 && number <= 24 && number != 12)
            return HotkeyChord{modifiers, 0x6f + number};
    }
    if (key == "PRINT" || key == "PRTSC" || key == "PRINTSCREEN") return HotkeyChord{modifiers, 0x2c};
    if (modifiers & 16) return HotkeyChord{modifiers & 15, 0x60u + key[0].unicode() - '0'};
    if (!modifiers && key.size() != 1 && key != "SPACE") return {};
    if (key == "PLUS") return HotkeyChord{modifiers, 0xbb};
    if (key.size() == 1) {
        constexpr std::pair<char16_t, unsigned> punctuation[]{
            {u'`', 0xc0}, {u'-', 0xbd}, {u'=', 0xbb}, {u'[', 0xdb}, {u']', 0xdd},
            {u'\\', 0xdc}, {u';', 0xba}, {u'\'', 0xde}, {u',', 0xbc}, {u'.', 0xbe}, {u'/', 0xbf}
        };
        for (const auto& [symbol, code] : punctuation)
            if (key[0] == symbol) return HotkeyChord{modifiers, code};
    }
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

}  // namespace swooframe::core::input
