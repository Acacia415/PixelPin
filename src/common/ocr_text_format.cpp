#include "common/ocr_text_format.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include <QBitArray>
#include <QRegularExpression>
#include <QStringList>

namespace swooframe::ocr_text {
namespace {

constexpr QStringView halfWide = u"、。〈〉《》【】〔〕！（），．／：；＜＞？＠［＼］～";
constexpr QStringView halfNarrow = u",.<><>[][]!(),./:;<>?@[\\]~";
constexpr QStringView fullNarrow = u"!(),.:;<>?[]~";
constexpr QStringView fullWide = u"！（），。：；《》？【】～";
static_assert(halfWide.size() == halfNarrow.size() && fullWide.size() == fullNarrow.size());

bool asciiAlnum(QChar ch) { return ch.unicode() < 128 && ch.isLetterOrNumber(); }

QChar mapCharacter(QChar ch, QStringView from, QStringView to) {
    const auto index = from.indexOf(ch);
    return index < 0 ? ch : to[index];
}

bool hasCjk(QStringView text) {
    static const QRegularExpression pattern(QStringLiteral(
        R"([\x{3040}-\x{30ff}\x{3100}-\x{312f}\x{31a0}-\x{31bf}\x{31f0}-\x{31ff}\x{3400}-\x{9fff}\x{20000}-\x{3134f}])"));
    return pattern.matchView(text).hasMatch();
}

QBitArray protectedTokens(const QString& text) {
    static const QRegularExpression tokens(QStringLiteral(R"([^\s\x{3040}-\x{30ff}\x{3100}-\x{312f}\x{31a0}-\x{31bf}\x{3400}-\x{9fff}]+)"),
                                           QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression paths(QStringLiteral(R"([:：]//|[:：][\\＼/]|[@＠])"));
    static const QRegularExpression version(QStringLiteral(R"(^[vV]?\d+(?:[.。．]\d+){2,}(?:[:：]\d+)?$)"),
                                             QRegularExpression::UseUnicodePropertiesOption);
    constexpr QStringView wrappers = u"()（）[]【】\"'“”‘’「」『』,，;；";
    QBitArray result(text.size());
    auto matches = tokens.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto token = match.capturedView();
        auto stripped = token;
        while (!stripped.isEmpty() && wrappers.contains(stripped.front())) stripped = stripped.mid(1);
        while (!stripped.isEmpty() && wrappers.contains(stripped.back())) stripped.chop(1);
        if (paths.matchView(token).hasMatch() || token.startsWith(u"www.", Qt::CaseInsensitive) ||
            token.startsWith(u"www。", Qt::CaseInsensitive) || version.matchView(stripped).hasMatch())
            result.fill(true, match.capturedStart(), match.capturedEnd());
    }
    return result;
}

QString contextualParentheses(const QString& text) {
    QString result = text;
    std::vector<qsizetype> opening;
    const QStringView raw(text);
    const auto apply = [&](qsizetype first, qsizetype last) {
        auto left = first;
        while (left > 0 && raw[left - 1].isSpace()) --left;
        auto right = last + 1;
        while (right < raw.size() && raw[right].isSpace()) ++right;
        const bool wide = hasCjk(raw.sliced(first + 1, std::max<qsizetype>(0, last - first - 1))) ||
                          (left > 0 && hasCjk(raw.sliced(left - 1, 1))) ||
                          (right < raw.size() && hasCjk(raw.sliced(right, 1)));
        const auto replace = [&](qsizetype index) {
            const bool isOpening = raw[index] == u'(' || raw[index] == u'（';
            result[index] = wide ? (isOpening ? u'（' : u'）') : (isOpening ? u'(' : u')');
        };
        replace(first);
        replace(last);
    };
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] == u'(' || raw[i] == u'（') {
            opening.push_back(i);
        } else if (raw[i] == u')' || raw[i] == u'）') {
            const auto first = opening.empty() ? i : opening.back();
            if (!opening.empty()) opening.pop_back();
            apply(first, i);
        }
    }
    for (const auto index : opening) apply(index, index);
    return result;
}

QChar convertQuote(QChar ch, QChar before, QChar after, int mode, std::array<bool, 2>& nextOpening) {
    constexpr QStringView openContext = u"([{〈《「『【〔（［｛“‘";
    constexpr QStringView closeContext = u")]}〉》」』】〕）］｝,.:;!?，。：；！？、";
    const auto ascii = mapCharacter(ch, u"“”＂‘’＇", u"\"\"\"'''");
    const bool single = ascii == u'\'';
    if (mode == 1 || (single && asciiAlnum(before) && asciiAlnum(after))) return ascii;
    auto& next = nextOpening[single];
    bool opening = next;
    if (ch == u'“' || ch == u'‘') opening = true;
    else if (ch == u'”' || ch == u'’') opening = false;
    else if (before.isNull() || before.isSpace() || openContext.contains(before)) opening = true;
    else if (after.isNull() || after.isSpace() || (!next && closeContext.contains(after))) opening = false;
    next = !opening;
    return single ? (opening ? u'‘' : u'’') : (opening ? u'“' : u'”');
}

}  // namespace

QString formatOcrText(QString text, int mode, bool removeSpaces, std::vector<int>* origins) {
    if (mode != 1 && mode != 2) {
        if (mode == 0) text = contextualParentheses(text);
        if (!removeSpaces) return text;
        mode = 0;
    }
    const auto protect = mode ? protectedTokens(text) : QBitArray{};
    const bool mapped = origins && origins->size() == static_cast<std::size_t>(text.size());
    QString out;
    std::vector<int> mappedOrigins;
    std::array nextOpening{true, true};
    out.reserve(text.size());
    if (origins) mappedOrigins.reserve(static_cast<std::size_t>(text.size()));
    const auto append = [&](QChar ch, int origin, int count = 1) {
        if (removeSpaces && ch.isSpace() && ch != u'\r' && ch != u'\n') return;
        for (int i = 0; i < count; ++i) {
            out.append(ch);
            if (origins) mappedOrigins.push_back(origin);
        }
    };
    const QStringView raw(text);
    for (qsizetype i = 0; i < raw.size(); ++i) {
        const auto ch = raw[i];
        const auto origin = mapped ? (*origins)[static_cast<std::size_t>(i)] : -1;
        if (!mode) {
            append(ch, origin);
            continue;
        }
        const QChar before = i > 0 ? raw[i - 1] : QChar{};
        const QChar after = i + 1 < raw.size() ? raw[i + 1] : QChar{};
        const bool numeric = before.isDigit() && after.isDigit() && QStringView(u".,:。，．：").contains(ch);
        const bool domain = asciiAlnum(before) && after.isLetterOrNumber() && QStringView(u".。．").contains(ch);
        const bool protectedPosition = protect.testBit(i);
        QChar converted;
        int count = 1;
        if (numeric || domain || protectedPosition) {
            converted = mapCharacter(ch, halfWide, halfNarrow);
        } else if (QStringView(u"「」『』").contains(ch)) {
            converted = mode == 1 ? mapCharacter(ch, u"「」『』", u"\"\"''") : ch;
        } else if (QStringView(u"\"'“”‘’＂＇").contains(ch)) {
            converted = convertQuote(ch, before, after, mode, nextOpening);
        } else if (ch == u'…' || ch == u'—' || (mode == 2 && raw.mid(i).startsWith(u"..."))) {
            while (i + 1 < raw.size() && raw[i + 1] == ch) ++i;
            converted = ch == u'…' && mode == 1 ? u'.' : ch == u'.' ? u'…' : ch;
            count = mode == 2 ? 2 : ch == u'…' ? 3 : 1;
        } else {
            converted = mode == 1 ? mapCharacter(ch, halfWide, halfNarrow) : mapCharacter(ch, fullNarrow, fullWide);
        }
        append(converted, origin, count);
        if (count == 1 && converted != ch && QStringView(u"!,.:;?。，：；？！").contains(converted) &&
            !protectedPosition && !numeric && !domain) {
            if (mode == 1 && after.isLetterOrNumber()) append(u' ', -1);
            else if (mode == 2 && after == u' ') ++i;
        }
    }
    if (origins) *origins = std::move(mappedOrigins);
    return out;
}

QString formatOcrClipboardText(QString text, int layout, int punctuationMode, bool removeSpaces) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    if (layout == 1) {
        auto rows = text.split(u'\n');
        for (auto& row : rows) row = row.trimmed();
        rows.removeAll(QString{});
        text = rows.join(u' ');
    }
    return formatOcrText(std::move(text), punctuationMode, removeSpaces);
}

}  // namespace swooframe::ocr_text
