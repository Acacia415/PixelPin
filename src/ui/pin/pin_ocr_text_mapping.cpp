#include "ui/pin/pin_ocr_text_layer.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <tuple>

#include <QRegularExpression>

namespace swooframe::ui {
namespace {

using contracts::OcrLine;

struct ReadingLine {
    int index;
    int verticalColumn = -1;
};

double columnCenter(const OcrLine& line) {
    return line.bounds.x + line.bounds.width * 0.5;
}

bool isVertical(const OcrLine& line) {
    const auto text = QString::fromStdString(line.text);
    return line.bounds.isValid() && line.bounds.height > line.bounds.width * 1.6 &&
           std::ranges::count_if(text, [](QChar ch) { return !ch.isSpace(); }) >= 2;
}

struct Column {
    std::vector<int> lines;
    double center = 0;
    double width = 0;
    int left = 0, right = 0, top = 0;
};

std::vector<ReadingLine> readingOrder(const std::vector<OcrLine>& lines, int verticalOrder) {
    std::vector<int> vertical;
    std::vector<ReadingLine> ordered;
    ordered.reserve(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (isVertical(lines[i])) vertical.push_back(static_cast<int>(i));
        else ordered.push_back({static_cast<int>(i)});
    }
    std::ranges::sort(vertical, {}, [&](int i) { return std::tuple(columnCenter(lines[i]), lines[i].bounds.y, i); });
    std::vector<Column> columns;
    for (const int i : vertical) {
        const auto& line = lines[i];
        const auto& area = line.bounds;
        const auto cx = columnCenter(line);
        auto match = std::ranges::find_if(columns, [&](const Column& col) {
            const auto width = std::min(double(area.width), col.width);
            const auto overlap = std::min(area.right(), col.right) - std::max(area.x, col.left);
            return overlap >= 0.35 * width || std::abs(cx - col.center) <= 0.55 * std::max(1.0, width);
        });
        if (match == columns.end()) {
            columns.push_back({{i}, cx, double(area.width), area.x, area.right(), area.y});
        } else {
            match->lines.push_back(i);
            match->center += (cx - match->center) / match->lines.size();
            match->width += (area.width - match->width) / match->lines.size();
            match->left = std::min(match->left, area.x);
            match->right = std::max(match->right, area.right());
            match->top = std::min(match->top, area.y);
        }
    }
    const auto direction = verticalOrder == 0 ? -1 : 1;
    std::ranges::sort(columns, {}, [direction](const Column& column) {
        return std::pair(column.center * direction, column.top);
    });
    for (std::size_t columnIndex = 0; columnIndex < columns.size(); ++columnIndex) {
        auto& entries = columns[columnIndex].lines;
        std::ranges::sort(entries, {}, [&](int i) { return std::pair(lines[i].bounds.y, i); });
        for (const int i : entries) ordered.push_back({i, static_cast<int>(columnIndex)});
    }
    return ordered;
}

}  // namespace

void PinOcrTextLayer::setVerticalOrder(int order) {
    order = std::clamp(order, 0, 1);
    if (verticalOrder_ == order) return;
    verticalOrder_ = order;
    if (!result_.lines.empty()) setOcrResult(result_);
}

void PinOcrTextLayer::setOcrResult(const contracts::OcrResult& result) {
    auto original = result;
    clear();
    result_ = std::move(original);
    qrCodes_ = result_.qrCodes;

    static const QRegularExpression urls(QStringLiteral(R"(https?://[^\s<>"“”]+)"));
    for (const auto& entry : readingOrder(result_.lines, verticalOrder_)) {
        const auto& line = result_.lines[entry.index];
        const auto text = QString::fromStdString(line.text);
        if (text.isEmpty()) continue;
        const double x = line.bounds.x, y = line.bounds.y;
        const double w = std::max(4, line.bounds.width), h = std::max(8, line.bounds.height);
        const bool vertical = entry.verticalColumn >= 0;
        const auto step = (vertical ? h : w) / text.size();
        const auto bounds = [&](qsizetype start, qsizetype length) {
            return vertical ? QRectF(x, y + start * step, w, std::max(2.0, length * step))
                            : QRectF(x + start * step, y, std::max(2.0, length * step), h);
        };
        const auto lineStart = cells_.size();
        for (qsizetype i = 0; i < text.size(); ++i)
            cells_.push_back({text[i], bounds(i, 1), entry.index, i + 1 == text.size(), entry.verticalColumn, {}});
        qsizetype offset = 0;
        for (const auto& word : line.words) {
            if (word.text.empty() || !word.bounds.isValid()) continue;
            const auto token = QString::fromStdString(word.text);
            const auto start = text.indexOf(token, offset);
            if (start < 0) continue;
            offset = start + token.size();
            QPolygonF outline;
            for (const auto& point : word.polygon) outline.push_back(QPointF(point.x, point.y));
            const auto measured = outline.boundingRect();
            const QRectF rect(word.bounds.x, word.bounds.y, word.bounds.width, word.bounds.height);
            if (measured.isEmpty()) outline = QPolygonF{rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()};
            const auto first = static_cast<int>(lineStart + start);
            const auto last = static_cast<int>(lineStart + offset - 1);
            for (auto i = first; i <= last; ++i) {
                auto& cell = cells_[i];
                cell.sourceBounds = measured.isEmpty() ? rect : measured;
                cell.sourcePolygon = outline;
                cell.unitFirst = first;
                cell.unitLast = last;
            }
        }
        if (offset > 0) {
            for (auto i = lineStart; i < cells_.size(); ++i) {
                if (cells_[i].unitFirst < 0) cells_[i].sourceBounds = {};
            }
        }
        auto matches = urls.globalMatch(text);
        while (matches.hasNext()) {
            const auto match = matches.next();
            QRectF link;
            for (auto i = match.capturedStart(); i < match.capturedEnd(); ++i)
                link = link.united(cells_[lineStart + i].sourceBounds);
            if (link.isEmpty()) link = bounds(match.capturedStart(), match.capturedLength());
            if (vertical) link.setHeight(std::max(8.0, link.height()));
            else link.setWidth(std::max(8.0, link.width()));
            links_.push_back({match.captured(), link});
        }
    }
}

}  // namespace swooframe::ui
