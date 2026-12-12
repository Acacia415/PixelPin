#include "ocr_internal.hpp"

#include "common/ocr_text_format.hpp"
#include <QStringList>

namespace pixelpin::core::ocr {
namespace {

bool eastAsian(QChar c) {
    const auto n = c.unicode();
    return (n >= 0x3000 && n <= 0x30ff) || (n >= 0x3100 && n <= 0x312f) ||
           (n >= 0x3400 && n <= 0x9fff) || (n >= 0xd800 && n <= 0xdfff);
}

bool latinAlpha(QChar c) {
    return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z');
}

std::vector<std::vector<OcrLine>> columns(std::vector<OcrLine> lines) {
    std::vector<std::vector<OcrLine>> result;
    if (lines.empty()) return result;
    std::vector<int> heights;
    for (const auto& line : lines) heights.push_back(line.bounds.height);
    const auto middle = heights.begin() + static_cast<std::ptrdiff_t>(heights.size() / 2);
    std::nth_element(heights.begin(), middle, heights.end());
    const auto gap = std::max(12, *middle);
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.bounds.x < b.bounds.x; });
    int right = lines.front().bounds.x;
    for (auto& line : lines) {
        if (result.empty() || int64_t(line.bounds.x) - right >= gap) {
            result.emplace_back();
            right = line.bounds.right();
        }
        right = std::max(right, line.bounds.right());
        result.back().push_back(std::move(line));
    }
    // Disjoint labels at different heights still follow top-to-bottom order.
    if (result.size() > 1) {
        std::vector<std::pair<int, int>> ranges;
        for (const auto& col : result) {
            int top = INT32_MAX, bottom = INT32_MIN;
            for (const auto& line : col) {
                top = std::min(top, line.bounds.y);
                bottom = std::max(bottom, line.bounds.bottom());
            }
            ranges.emplace_back(top, bottom);
        }
        for (std::size_t i = 1; i < result.size(); ++i) {
            if (std::min(ranges[i - 1].second, ranges[i].second) <= std::max(ranges[i - 1].first, ranges[i].first)) {
                std::vector<OcrLine> all;
                for (auto& col : result)
                    all.insert(all.end(), std::make_move_iterator(col.begin()), std::make_move_iterator(col.end()));
                return {std::move(all)};
            }
        }
    }
    return result;
}

PixelRect mergeBounds(PixelRect a, PixelRect b) {
    const auto x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.right(), b.right()) - x, std::max(a.bottom(), b.bottom()) - y};
}

bool followingLine(const OcrLine& last, const OcrLine& next, int left, int right) {
    const double h = (last.bounds.height + double(next.bounds.height)) / 2;
    const auto gap = double(next.bounds.y) - last.bounds.bottom();
    const auto tail = QString::fromStdString(last.text).trimmed();
    if (tail.endsWith(u'-') && gap >= -0.25 * h && gap <= 0.75 * h) return true;
    if (!tail.isEmpty() && QStringLiteral(".!?。！？：:;；…").contains(tail.back())) return false;
    return std::max(last.bounds.height, next.bounds.height) <= 1.35 * std::min(last.bounds.height, next.bounds.height) &&
           gap >= -0.25 * h && gap <= 0.55 * h && last.bounds.right() >= right - 1.8 * h &&
           next.bounds.x <= left + 1.2 * h;
}

QString joinWrapped(QString prefix, const QString& suffix, bool removeSpaces) {
    if (prefix.isEmpty() || suffix.isEmpty()) return prefix + suffix;
    if (prefix.size() >= 2 && prefix.endsWith(u'-') && latinAlpha(prefix[prefix.size() - 2]) &&
        suffix.front() >= u'a' && suffix.front() <= u'z') {
        prefix.chop(1);
        return prefix + suffix;
    }
    if (!removeSpaces && !eastAsian(prefix.back()) && !eastAsian(suffix.front())) prefix += u' ';
    return prefix + suffix;
}

}  // namespace

void assembleText(OcrResult& result, const OcrOptions& options) {
    auto groups = columns(std::move(result.lines));
    result.lines.clear();
    result.paragraphs.clear();
    QStringList text;
    for (auto& col : groups) {
        std::sort(col.begin(), col.end(), [](const auto& a, const auto& b) {
            return std::tie(a.bounds.y, a.bounds.x) < std::tie(b.bounds.y, b.bounds.x);
        });
        int left = INT32_MAX, right = INT32_MIN;
        for (const auto& line : col) {
            left = std::min(left, line.bounds.x);
            right = std::max(right, line.bounds.right());
        }
        bool first = true;
        for (auto& line : col) {
            const auto printable = ocr_text::formatOcrText(QString::fromStdString(line.text), options.punctuationMode, options.removeSpaces).trimmed();
            if (printable.isEmpty()) continue;
            line.text = printable.toStdString();
            if (first || !options.mergeParagraphs ||
                !followingLine(result.paragraphs.back().lines.back(), line, left, right)) {
                result.paragraphs.push_back({line.text, line.bounds, {line}});
            } else {
                auto& paragraph = result.paragraphs.back();
                paragraph.text = joinWrapped(QString::fromStdString(paragraph.text), printable, options.removeSpaces).toStdString();
                paragraph.bounds = mergeBounds(paragraph.bounds, line.bounds);
                paragraph.lines.push_back(line);
            }
            first = false;
            result.lines.push_back(std::move(line));
        }
    }
    for (const auto& paragraph : result.paragraphs) text.push_back(QString::fromStdString(paragraph.text));
    result.fullText = text.join(options.mergeParagraphs ? QStringLiteral("\n\n") : QStringLiteral("\n")).toStdString();
}

}  // namespace pixelpin::core::ocr
