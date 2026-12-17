#pragma once

#include <QString>

namespace swooframe {

inline QString xmlSafe(QString text) {
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text.at(i);
        const auto scalar = c.unicode();
        if (c.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            ++i;
            continue;
        }
        if ((scalar < 0x20 && c != u'\t' && c != u'\n' && c != u'\r') || scalar == 0xfffe ||
            scalar == 0xffff || c.isSurrogate()) text[i] = QChar::ReplacementCharacter;
    }
    return text;
}

}  // namespace swooframe
