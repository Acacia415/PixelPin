#include "toolbox_internal.hpp"
#include "markdown_document.hpp"

#include <QRegularExpression>

namespace swooframe::core::toolbox {
namespace {

QString texEscape(QStringView input) {
    QString result;
    for (const QChar ch : input) {
        switch (ch.unicode()) {
        case '\\': result += QStringLiteral("\\textbackslash{}"); break;
        case '~': result += QStringLiteral("\\textasciitilde{}"); break;
        case '^': result += QStringLiteral("\\textasciicircum{}"); break;
        case '&': case '%': case '$': case '#': case '_': case '{': case '}':
            result += u'\\';
            result += ch;
            break;
        case 0x2028: result += QStringLiteral("\\newline{}"); break;
        case 0xfffc: break;
        default: result += ch;
        }
    }
    return result;
}

QString latexRuns(const QTextBlock& block) {
    QString out;
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const auto fragment = it.fragment();
        if (!fragment.isValid() || fragment.charFormat().isImageFormat()) continue;
        const auto style = fragment.charFormat();
        auto text = texEscape(fragment.text());
        if (style.fontItalic()) text = QStringLiteral("\\emph{") + text + u'}';
        if (style.fontWeight() >= QFont::Bold && !block.blockFormat().headingLevel())
            text = QStringLiteral("\\textbf{") + text + u'}';
        if (style.fontUnderline() && !style.isAnchor()) text = QStringLiteral("\\underline{") + text + u'}';
        out += text;
    }
    return out;
}

QString latexTable(const QTextTable& table) {
    QString out = QStringLiteral("\\begin{tabular}{") + QString(table.columns(), u'l') + QStringLiteral("}\n\\toprule\n");
    for (int r = 0; r < table.rows(); ++r) {
        QStringList cells;
        for (int c = 0; c < table.columns(); ++c) {
            const auto cell = table.cellAt(r, c);
            QStringList lines;
            for (auto it = cell.begin(); !it.atEnd(); ++it)
                if (it.currentBlock().isValid()) lines.append(latexRuns(it.currentBlock()));
            cells.append(lines.join(u' '));
        }
        out += cells.join(QStringLiteral(" & ")) + QStringLiteral(" \\\\\n");
        if (!r) out += QStringLiteral("\\midrule\n");
    }
    return out + QStringLiteral("\\bottomrule\n\\end{tabular}\n\n");
}

}  // namespace

QString documentMarkdown(const OcrResult& ocr, std::stop_token stop) {
    struct Line { QString text; PixelRect box; };
    std::vector<Line> lines;
    std::vector<int> heights;
    for (const auto& item : ocr.lines) {
        auto text = fromUtf8(item.text).trimmed();
        if (!text.isEmpty() && item.bounds.isValid()) {
            lines.push_back({std::move(text), item.bounds});
            heights.push_back(item.bounds.height);
        }
    }
    if (stop.stop_requested()) return {};
    if (lines.empty()) return fromUtf8(ocr.fullText).trimmed();
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) {
        return std::pair(a.box.y, a.box.x) < std::pair(b.box.y, b.box.x);
    });
    const auto middle = heights.begin() + heights.size() / 2;
    std::nth_element(heights.begin(), middle, heights.end());
    const double height = *middle;
    int left = lines.front().box.x, right = lines.front().box.right();
    for (const auto& line : lines) {
        left = std::min(left, line.box.x);
        right = std::max(right, line.box.right());
    }

    static const QRegularExpression list(QStringLiteral(R"(^(?:(\d+)[.)、]|[-*+•●·])\s+(.+)$)"));
    static const QRegularExpression section(QStringLiteral(R"(^(?:\d+(?:\.\d+)+\s+|[一二三四五六七八九十]+[、．]))"));
    const QString ends = QStringLiteral("。！？.!?；;");
    QStringList blocks;
    QString paragraph, items;
    const auto flush = [&](QString& block) {
        if (!block.isEmpty()) blocks.append(std::exchange(block, {}));
    };
    const Line* previous = nullptr;
    for (const auto& line : lines) {
        if (stop.stop_requested()) return {};
        const auto match = list.match(line.text);
        const auto gap = previous ? line.box.y - previous->box.bottom() : 0;
        const bool shortLine = line.text.size() <= 36 || line.box.width <= (right - left) * 0.78;
        const int heading = lines.size() > 1 && shortLine && line.box.height >= height * 1.24 ?
                            (line.box.height >= height * 1.52 ? 1 : 2) :
                            shortLine && (gap >= height * 0.35 || !previous) && section.match(line.text).hasMatch() ? 2 : 0;
        if (heading) {
            flush(paragraph);
            flush(items);
            blocks.append(QString(heading, u'#') + u' ' + line.text);
        } else if (match.hasMatch()) {
            flush(paragraph);
            if (!items.isEmpty()) items += u'\n';
            items += (match.captured(1).isEmpty() ? QStringLiteral("- ") : match.captured(1) + QStringLiteral(". ")) +
                     match.captured(2).trimmed();
        } else {
            flush(items);
            if (previous && (gap >= height * 1.05 || line.box.x - left >= height * 1.45 ||
                (ends.contains(previous->text.back()) && right - previous->box.right() > height * 2.4)))
                flush(paragraph);
            paragraph = joinText(paragraph, line.text);
        }
        previous = &line;
    }
    flush(paragraph);
    flush(items);
    return blocks.join(QStringLiteral("\n\n"));
}

QString documentLatex(const QString& markdown) {
    const MarkdownDocument doc(markdown);
    QString out = QStringLiteral("\\documentclass[UTF8]{ctexart}\n\\usepackage{amsmath,amssymb,booktabs,geometry}\n"
                                 "\\geometry{a4paper,margin=2.5cm}\n\\begin{document}\n\n");
    std::vector<const QTextList*> lists;
    const auto endLists = [&](std::size_t keep) {
        while (lists.size() > keep) {
            out += orderedList(*lists.back()) ? QStringLiteral("\\end{enumerate}\n") : QStringLiteral("\\end{itemize}\n");
            lists.pop_back();
        }
    };
    for (auto it = doc.rootFrame()->begin(); !it.atEnd(); ++it) {
        if (const auto* table = qobject_cast<QTextTable*>(it.currentFrame())) {
            endLists(0);
            out += latexTable(*table);
            continue;
        }
        const auto block = it.currentBlock();
        if (!block.isValid() || block.text().trimmed().isEmpty()) continue;
        const auto text = latexRuns(block);
        const auto* list = block.textList();
        if (list) {
            const auto depth = list->format().indent();
            while (!lists.empty() && lists.back() != list && lists.back()->format().indent() >= depth)
                endLists(lists.size() - 1);
            if (lists.empty() || lists.back() != list) {
                lists.push_back(list);
                out += orderedList(*list) ? QStringLiteral("\\begin{enumerate}\n") : QStringLiteral("\\begin{itemize}\n");
            }
            out += QStringLiteral("\\item ") + text + u'\n';
        } else {
            endLists(0);
            const auto level = block.blockFormat().headingLevel();
            if (level) {
                const auto section = level == 1 ? QStringLiteral("\\section{") : level == 2 ?
                                     QStringLiteral("\\subsection{") : QStringLiteral("\\subsubsection{");
                out += section + text + QStringLiteral("}\n\n");
            } else {
                out += text + QStringLiteral("\n\n");
            }
        }
    }
    endLists(0);
    return out + QStringLiteral("\\end{document}\n");
}

}  // namespace swooframe::core::toolbox
