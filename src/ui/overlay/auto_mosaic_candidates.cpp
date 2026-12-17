#include "auto_mosaic_candidates.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

#include <QRegularExpression>

namespace swooframe::ui {
namespace {

using namespace contracts;
struct Match { qsizetype start, end; int priority; };

std::vector<Match> privacyMatches(const QString& text) {
    using Regex = QRegularExpression;
    struct Pattern { Regex regex; int priority; bool bankCard = false; };
    static const Pattern patterns[]{
        {Regex(QStringLiteral(R"([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,})")), 4},
        {Regex(QStringLiteral(R"((?<!\d)[1-9]\d{5}(?:19|20)\d{2}(?:0[1-9]|1[0-2])(?:0[1-9]|[12]\d|3[01])\d{3}[\dXx](?!\d))")), 4},
        {Regex(QStringLiteral(R"((?<!\d)(?:\+?86[-\s]?)?1[3-9]\d[-\s]?\d{4}[-\s]?\d{4}(?!\d))")), 3},
        {Regex(QStringLiteral(R"((?<!\d)0\d{2,3}-\d{7,8}(?!\d))")), 3},
        {Regex(QStringLiteral(R"((?<!\d)(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)(?::\d{1,5})?(?!\d))")), 2},
        {Regex(QStringLiteral(R"([京津沪渝冀豫云辽黑湘皖鲁新苏浙赣鄂桂甘晋蒙陕吉闽贵粤青藏川宁琼][A-HJ-NP-Z][-\s·]?[A-HJ-NP-Z0-9]{5,6})")), 2},
        {Regex(QStringLiteral(R"((?<!\d)[3-6]\d{3}(?:[-\s]?\d{4}){2,3}[-\s]?\d{1,4}(?!\d))")), 1, true},
    };
    std::vector<Match> matches;
    for (const auto& pattern : patterns) {
        auto iterator = pattern.regex.globalMatch(text);
        while (iterator.hasNext()) {
            const auto item = iterator.next();
            if (pattern.bankCard) {
                const auto count = std::ranges::count_if(item.capturedView(), [](QChar value) { return value.isDigit(); });
                if (count < 13 || count > 19) continue;
            }
            matches.push_back({item.capturedStart(), item.capturedEnd(), pattern.priority});
        }
    }
    // Longer matches take precedence for a given priority, then earlier positions.
    std::ranges::sort(matches, [](const auto& a, const auto& b) {
        return std::tuple(-a.priority, a.start - a.end, a.start) < std::tuple(-b.priority, b.start - b.end, b.start);
    });
    std::vector<Match> kept;
    for (const auto candidate : matches) {
        if (std::ranges::none_of(kept, [&](const auto& m) { return m.start < candidate.end && m.end > candidate.start; }))
            kept.push_back(candidate);
    }
    std::ranges::sort(kept, {}, &Match::start);
    return kept;
}

double visualWeight(QChar ch) {
    if (ch.isSpace()) return 0.5;
    const auto code = ch.unicode();
    return (code >= 0x2e80 && code <= 0x9fff) || (code >= 0xac00 && code <= 0xd7af) ||
           (code >= 0xff01 && code <= 0xff60) ? 2.0 : 1.0;
}

PixelRect spanBounds(const OcrLine& line, const QString& text, Match span) {
    if (span.start == 0 && span.end == text.size()) return line.bounds;
    qsizetype offset = 0;
    std::vector<PixelRect> wordBoxes;
    for (const auto& word : line.words) {
        const auto token = QString::fromStdString(word.text);
        if (token.isEmpty()) continue;
        const auto position = text.indexOf(token, offset);
        if (position < 0) continue;
        offset = position + token.size();
        if (offset > span.start && position < span.end && word.bounds.isValid()) wordBoxes.push_back(word.bounds);
    }
    if (wordBoxes.size() > 1 && wordBoxes.size() < line.words.size()) {
        if (const auto joined = PixelRect::unionOf(wordBoxes)) return *joined;
    }
    double before = 0, through = 0, total = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto weight = visualWeight(text[i]);
        if (i < span.start) before += weight;
        if (i < span.end) through += weight;
        total += weight;
    }
    if (!(total > 0.0)) return line.bounds;
    const int left = qRound(line.bounds.width * before / total);
    const int right = qRound(line.bounds.width * through / total);
    auto width = std::max(4, right - left);
    if (left + width > line.bounds.width) width = std::max(2, line.bounds.width - left);
    return {line.bounds.x + left, line.bounds.y, width, std::max(2, line.bounds.height)};
}

double intersectionOverUnion(PixelRect a, PixelRect b) {
    const auto overlap = a.intersection(b);
    if (!overlap) return 0;
    const auto shared = double(overlap->width) * overlap->height;
    return shared / (double(a.width) * a.height + double(b.width) * b.height - shared);
}

}  // namespace

std::vector<AutoMosaicCandidate> makeAutoMosaicCandidates(const OcrResult& result, PixelRect bounds) {
    std::vector<AutoMosaicCandidate> candidates;
    const auto append = [&](PixelRect box, const QString& text, bool privacy) {
        const auto region = box.intersection(bounds);
        if (!region || region->width < 2 || region->height < 2) return;
        AutoMosaicCandidate candidate{*region, text.simplified().toCaseFolded(), privacy};
        const auto duplicate = std::ranges::find_if(candidates, [&](const auto& item) {
            return intersectionOverUnion(item.bounds, candidate.bounds) >= 0.88;
        });
        if (duplicate == candidates.end()) candidates.push_back(std::move(candidate));
        else if ((!duplicate->privacy && candidate.privacy) ||
                 (duplicate->privacy == candidate.privacy && candidate.group.size() > duplicate->group.size()))
            *duplicate = std::move(candidate);
    };
    for (const auto& line : result.lines) {
        const auto text = QString::fromStdString(line.text);
        if (text.trimmed().isEmpty()) continue;
        append(line.bounds, text, false);
        for (const auto span : privacyMatches(text))
            append(spanBounds(line, text, span), text.mid(span.start, span.end - span.start), true);
    }
    for (const auto& code : result.qrCodes) append(code.bounds, QString::fromStdString(code.payload), true);
    return candidates;
}

}  // namespace swooframe::ui
