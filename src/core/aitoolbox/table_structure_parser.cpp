#include "toolbox_internal.hpp"

#include <cmath>
#include <map>
#include <numeric>

#include <QJsonArray>
#include <QJsonDocument>

namespace swooframe::core::toolbox {
namespace {

constexpr int cellBudget = 200'000;

TableRecognitionResult noTable(std::string error = "No table text found") {
    return {false, std::move(error), 0, 0, {}, {}};
}

int luminance(const uint8_t* rgba) {
    const int gray = (77 * rgba[0] + 150 * rgba[1] + 29 * rgba[2]) >> 8;
    return (gray * rgba[3] + 255 * (255 - rgba[3])) / 255;
}

struct Ink {
    const ImageBuffer& image;
    bool dark;

    bool at(int x, int y) const {
        const int gray = luminance(image.rowPtr(y) + std::size_t(x) * 4);
        return dark ? gray < 142 : gray > 155;
    }
};

bool darkInk(const ImageBuffer& image) {
    int light = 0;
    for (int i = 0; i < 16; ++i) {
        const int x = static_cast<int>(int64_t(i) * (image.width() - 1) / 15);
        const int y = static_cast<int>(int64_t(i) * (image.height() - 1) / 15);
        light += luminance(image.rowPtr(0) + std::size_t(x) * 4) > 128;
        light += luminance(image.rowPtr(image.height() - 1) + std::size_t(x) * 4) > 128;
        light += luminance(image.rowPtr(y)) > 128;
        light += luminance(image.rowPtr(y) + std::size_t(image.width() - 1) * 4) > 128;
    }
    if (light == 0) return luminance(image.rowPtr(image.height() / 2) + std::size_t(image.width() / 2) * 4) > 128;
    return light >= 32;
}

std::vector<int> rules(const Ink& ink, bool vertical, std::stop_token stop) {
    const int across = vertical ? ink.image.width() : ink.image.height();
    const int length = vertical ? ink.image.height() : ink.image.width();
    const int minimum = std::max(18, length / 4);
    std::vector<int> points;
    int start = -1;
    for (int p = 0; p < across; ++p) {
        if ((p & 31) == 0 && stop.stop_requested()) return {};
        int run = 0, gaps = 0;
        for (int i = 0; i < length && run < minimum; ++i) {
            if (vertical ? ink.at(p, i) : ink.at(i, p)) {
                ++run;
                gaps = 0;
            } else if (++gaps > 1) {
                run = 0;
            }
        }
        if (run >= minimum && start < 0) start = p;
        if (run < minimum && start >= 0) {
            if (p - start <= 8) points.push_back((start + p - 1) / 2);
            start = -1;
        }
    }
    if (start >= 0 && across - start <= 8) points.push_back((start + across - 1) / 2);
    return points;
}

bool linePresent(const Ink& ink, bool vertical, int at, int from, int to) {
    if (to - from < 2) return true;
    int hit = 0, samples = 0;
    const auto step = std::max(1, (to - from) / 96);
    const auto limit = vertical ? ink.image.width() : ink.image.height();
    for (int i = from + 1; i < to; i += step) {
        ++samples;
        for (int across = std::max(0, at - 1); across <= std::min(limit - 1, at + 1); ++across) {
            if (vertical ? ink.at(across, i) : ink.at(i, across)) {
                ++hit;
                break;
            }
        }
    }
    return hit * 5 >= samples * 3;
}

int medianHeight(const std::vector<TextToken>& tokens) {
    std::vector<int> heights;
    heights.reserve(tokens.size());
    for (const auto& token : tokens) heights.push_back(token.box.height);
    const auto middle = heights.begin() + heights.size() / 2;
    std::nth_element(heights.begin(), middle, heights.end());
    return *middle;
}

int centerY(const PixelRect& box) { return box.y + box.height / 2; }

class CellGroups {
public:
    explicit CellGroups(int count) : parents_(count) { std::iota(parents_.begin(), parents_.end(), 0); }
    int root(int pos) {
        while (parents_[pos] != pos) {
            parents_[pos] = parents_[parents_[pos]];
            pos = parents_[pos];
        }
        return pos;
    }
    void combine(int a, int b) { parents_[root(b)] = root(a); }

private:
    std::vector<int> parents_;
};

TableRecognitionResult byGrid(const Ink& ink, const std::vector<TextToken>& tokens, const std::vector<int>& x,
                              const std::vector<int>& y, std::stop_token stop) {
    const int rows = static_cast<int>(y.size()) - 1, cols = static_cast<int>(x.size()) - 1;
    if (rows <= 0 || cols <= 0 || rows * int64_t(cols) > cellBudget ||
        !linePresent(ink, false, y.front(), x.front(), x.back()) ||
        !linePresent(ink, false, y.back(), x.front(), x.back()) ||
        !linePresent(ink, true, x.front(), y.front(), y.back()) ||
        !linePresent(ink, true, x.back(), y.front(), y.back())) return noTable();

    CellGroups groups(rows * cols);
    for (int r = 0; r < rows; ++r) {
        if (stop.stop_requested()) return noTable("Recognition cancelled");
        for (int c = 0; c < cols; ++c) {
            const auto k = r * cols + c;
            if (c > 0 && !linePresent(ink, true, x[c], y[r], y[r + 1])) groups.combine(k - 1, k);
            if (r > 0 && !linePresent(ink, false, y[r], x[c], x[c + 1])) groups.combine(k - cols, k);
        }
    }

    struct Bounds { int top, left, bottom, right, size = 0; };
    std::vector<Bounds> bounds(rows * cols, {rows, cols, 0, 0, 0});
    for (int k = 0; k < rows * cols; ++k) {
        auto& box = bounds[groups.root(k)];
        const int r = k / cols, c = k % cols;
        box.top = std::min(box.top, r);
        box.left = std::min(box.left, c);
        box.bottom = std::max(box.bottom, r);
        box.right = std::max(box.right, c);
        ++box.size;
    }
    TableRecognitionResult result{true, {}, rows, cols, {}, {}};
    std::vector<int> anchor(rows * cols, -1);
    for (int k = 0; k < rows * cols; ++k) {
        const int r = k / cols, c = k % cols;
        const auto& box = bounds[groups.root(k)];
        const int height = box.bottom - box.top + 1, width = box.right - box.left + 1;
        if (height * width != box.size) {
            anchor[k] = static_cast<int>(result.cells.size());
            result.cells.push_back({r, c, 1, 1, {}});
        } else if (r == box.top && c == box.left) {
            anchor[k] = static_cast<int>(result.cells.size());
            result.cells.push_back({r, c, height, width, {}});
        } else {
            anchor[k] = anchor[box.top * cols + box.left];
        }
    }

    std::map<int, std::vector<const TextToken*>> contents;
    for (const auto& token : tokens) {
        const auto r = std::upper_bound(y.begin(), y.end(), centerY(token.box)) - y.begin() - 1;
        const auto c = std::upper_bound(x.begin(), x.end(), token.box.x + token.box.width / 2) - x.begin() - 1;
        if (r >= 0 && r < rows && c >= 0 && c < cols) contents[anchor[r * cols + c]].push_back(&token);
    }
    if (contents.empty()) return noTable();
    const int tolerance = std::max(2, medianHeight(tokens) / 2);
    for (auto& [index, words] : contents) {
        std::stable_sort(words.begin(), words.end(), [](auto a, auto b) { return centerY(a->box) < centerY(b->box); });
        QString text;
        auto first = words.begin();
        while (first != words.end()) {
            const int baseline = centerY((*first)->box);
            const auto last = std::find_if(first, words.end(), [&](auto word) { return centerY(word->box) > baseline + tolerance; });
            std::sort(first, last, [](auto a, auto b) { return a->box.x < b->box.x; });
            QString row;
            for (auto it = first; it != last; ++it) row = joinText(row, (*it)->text);
            if (!text.isEmpty()) text += u'\n';
            text += row;
            first = last;
        }
        result.cells[index].text = text.toStdString();
    }
    return result;
}

TableRecognitionResult byCoordinates(std::vector<TextToken> tokens, std::stop_token stop) {
    const int height = medianHeight(tokens);
    std::stable_sort(tokens.begin(), tokens.end(), [](const auto& a, const auto& b) { return centerY(a.box) < centerY(b.box); });
    std::vector<std::vector<TextToken>> rows;
    auto first = tokens.begin();
    while (first != tokens.end()) {
        if (stop.stop_requested()) return noTable("Recognition cancelled");
        const int edge = centerY(first->box) + std::max(3, height * 3 / 5);
        const auto last = std::find_if(first, tokens.end(), [&](const auto& t) { return centerY(t.box) > edge; });
        std::sort(first, last, [](const auto& a, const auto& b) { return a.box.x < b.box.x; });
        auto& row = rows.emplace_back();
        for (auto item = first; item != last; ++item) {
            if (!row.empty() && item->box.x - row.back().box.right() <= std::max(3, height / 2)) {
                auto& cell = row.back();
                cell.text = joinText(cell.text, item->text);
                cell.box.width = std::max(cell.box.right(), item->box.right()) - cell.box.x;
            } else {
                row.push_back(*item);
            }
        }
        first = last;
    }

    std::vector<int> starts;
    for (const auto& row : rows)
        for (const auto& cell : row) starts.push_back(cell.box.x);
    std::sort(starts.begin(), starts.end());
    std::vector<int> columns;
    for (const auto x : starts)
        if (columns.empty() || x - columns.back() > std::max(5, height)) columns.push_back(x);
    if (rows.size() * columns.size() > cellBudget) return noTable("Table has too many cells");

    TableRecognitionResult result{true, {}, static_cast<int>(rows.size()), static_cast<int>(columns.size()), {}, {}};
    for (int r = 0; r < result.rows; ++r) {
        if (stop.stop_requested()) return noTable("Recognition cancelled");
        for (const auto& cell : rows[r]) {
            const int col = static_cast<int>(std::upper_bound(columns.begin(), columns.end(), cell.box.x) - columns.begin() - 1);
            if (!result.cells.empty() && result.cells.back().row == r && result.cells.back().col == col) {
                auto& text = result.cells.back().text;
                text = joinText(fromUtf8(text), cell.text).toStdString();
            } else {
                result.cells.push_back({r, col, 1, 1, cell.text.toStdString()});
            }
        }
    }
    return result;
}

}  // namespace

void makeMarkdownPreview(TableRecognitionResult& table) {
    if (table.rows <= 0 || table.cols <= 0 || int64_t(table.rows) * table.cols > cellBudget) return;
    std::vector<QString> cellText(static_cast<std::size_t>(table.rows) * table.cols);
    for (const auto& cell : table.cells) {
        if (cell.row < 0 || cell.col < 0 || cell.row >= table.rows || cell.col >= table.cols) continue;
        auto text = fromUtf8(cell.text);
        text.replace(u'\\', QStringLiteral("\\\\")).replace(u'|', QStringLiteral("\\|"));
        text.replace(QStringLiteral("\r\n"), QStringLiteral("<br>")).replace(u'\r', QStringLiteral("<br>"))
            .replace(u'\n', QStringLiteral("<br>"));
        cellText[cell.row * table.cols + cell.col] = std::move(text);
    }
    QString markdown;
    for (int r = 0; r < table.rows; ++r) {
        if (r) markdown += u'\n';
        markdown += u'|';
        for (int c = 0; c < table.cols; ++c) markdown += QStringLiteral(" ") + cellText[r * table.cols + c] + QStringLiteral(" |");
        if (!r) markdown += QStringLiteral("\n|") + QStringLiteral(" --- |").repeated(table.cols);
    }
    table.markdownPreview = markdown.toStdString();
}

TableRecognitionResult recognizeGrid(const ImageBuffer& image, const OcrResult& ocr, std::stop_token stop) {
    auto tokens = readTokens(ocr);
    if (stop.stop_requested()) return noTable("Recognition cancelled");
    if (tokens.empty()) return noTable();
    const Ink ink{image, darkInk(image)};
    const auto x = rules(ink, true, stop), y = rules(ink, false, stop);
    auto table = byGrid(ink, tokens, x, y, stop);
    if (!table.ok && !stop.stop_requested()) table = byCoordinates(std::move(tokens), stop);
    if (stop.stop_requested()) return noTable("Recognition cancelled");
    if (table.ok) makeMarkdownPreview(table);
    return table;
}

TableRecognitionResult parseVisionTable(const QString& json) {
    const auto parsed = QJsonDocument::fromJson(json.toUtf8());
    if (!parsed.isArray() || parsed.array().isEmpty()) return noTable();
    const auto rows = parsed.array();
    int width = 0;
    for (const auto& row : rows) {
        if (!row.isArray() || row.toArray().size() > cellBudget) return noTable();
        width = std::max(width, static_cast<int>(row.toArray().size()));
    }
    if (!width || rows.size() * int64_t(width) > cellBudget) return noTable();
    TableRecognitionResult result{true, {}, static_cast<int>(rows.size()), width, {}, {}};
    for (int r = 0; r < result.rows; ++r) {
        const auto row = rows.at(r).toArray();
        for (int c = 0; c < row.size(); ++c) {
            const auto value = row.at(c);
            if (!value.isString() && !value.isDouble() && !value.isBool() && !value.isNull()) return noTable();
            const auto text = value.isString() ? value.toString() : value.isNull() ? QString{} : value.toVariant().toString();
            if (!text.isEmpty()) result.cells.push_back({r, c, 1, 1, text.toStdString()});
        }
    }
    if (result.cells.empty()) return noTable();
    makeMarkdownPreview(result);
    return result;
}

}  // namespace swooframe::core::toolbox
