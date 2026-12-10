#include "math_expression.hpp"

#include <algorithm>
#include <cmath>

#include <QBuffer>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QSvgGenerator>

namespace pixelpin::core::toolbox {
namespace {

struct Glyph {
    QPointF baseline;
    QFont font;
    QString text;
};

struct Layout {
    double width = 0, ascent = 0, descent = 0;
    std::vector<Glyph> glyphs;
    std::vector<QLineF> rules;

    void place(Layout child, double x, double baseline) {
        width = std::max(width, x + child.width);
        ascent = std::max(ascent, child.ascent - baseline);
        descent = std::max(descent, child.descent + baseline);
        for (auto& glyph : child.glyphs) {
            glyph.baseline += QPointF(x, baseline);
            glyphs.push_back(std::move(glyph));
        }
        for (auto& rule : child.rules) {
            rule.translate(x, baseline);
            rules.push_back(rule);
        }
    }
};

Layout glyphLayout(const MathNode& node, double size) {
    QFont font(QStringLiteral("Cambria Math"));
    font.setPixelSize(std::max(8, static_cast<int>(std::lround(size))));
    font.setItalic(node.kind == MathKind::Identifier && node.text.size() == 1);
    const QFontMetricsF metrics(font);
    const double margin = node.kind == MathKind::Operator ? size * 0.10 : 0;
    Layout result;
    result.width = metrics.horizontalAdvance(node.text) + 2 * margin;
    const auto tight = metrics.tightBoundingRect(node.text);
    result.ascent = std::max(size * 0.56, -tight.top());
    result.descent = std::max(size * 0.12, tight.bottom());
    result.glyphs.push_back({QPointF(margin, 0), std::move(font), node.text});
    return result;
}

Layout layout(const MathNode& node, double size) {
    using enum MathKind;
    Layout result;
    switch (node.kind) {
    case Number: case Text: case Identifier: case Operator: return glyphLayout(node, size);
    case Row:
        for (const auto& child : node.children) result.place(layout(child, size), result.width, 0);
        return result;
    case Fraction: {
        auto top = layout(node.children[0], size * 0.82);
        auto bottom = layout(node.children[1], size * 0.82);
        const auto width = std::max(top.width, bottom.width) + size * 0.22;
        const auto ruleY = -size * 0.24;
        const auto topX = (width - top.width) / 2, topY = ruleY - top.descent - size * 0.10;
        const auto bottomX = (width - bottom.width) / 2, bottomY = ruleY + bottom.ascent + size * 0.12;
        result.place(std::move(top), topX, topY);
        result.place(std::move(bottom), bottomX, bottomY);
        result.width = width;
        result.rules.emplace_back(size * 0.06, ruleY, width - size * 0.06, ruleY);
        return result;
    }
    case Root: case IndexedRoot: {
        auto body = layout(node.children[0], size);
        const auto top = -std::max(body.ascent, size * 0.60) - size * 0.12;
        const auto foot = std::max(body.descent * 0.6, size * 0.10);
        const auto lead = size * 0.57;
        result.place(std::move(body), lead + size * 0.10, 0);
        result.ascent = std::max(result.ascent, -top);
        result.descent = std::max(result.descent, foot);
        result.rules.emplace_back(size * 0.05, -size * 0.12, size * 0.18, -size * 0.20);
        result.rules.emplace_back(size * 0.18, -size * 0.20, size * 0.32, foot);
        result.rules.emplace_back(size * 0.32, foot, lead, top);
        result.rules.emplace_back(lead, top, result.width + size * 0.07, top);
        result.width += size * 0.10;
        if (node.kind == IndexedRoot) result.place(layout(node.children[1], size * 0.53), 0, -size * 0.48);
        return result;
    }
    case Script: {
        auto base = layout(node.children[0], size);
        const auto x = base.width;
        const auto below = std::max(size * 0.24, base.descent + size * 0.15);
        const auto above = -std::max(size * 0.53, base.ascent * 0.70);
        result.place(std::move(base), 0, 0);
        result.place(layout(node.children[1], size * 0.66), x, below);
        result.place(layout(node.children[2], size * 0.66), x, above);
        return result;
    }
    }
    return result;
}

}  // namespace

QString formulaSvg(const MathNode& node) {
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return {};
    const auto drawing = layout(node, 29);
    constexpr double border = 7;
    const QSize size(static_cast<int>(std::ceil(drawing.width + 2 * border)),
                     static_cast<int>(std::ceil(drawing.ascent + drawing.descent + 2 * border)));
    QBuffer output;
    if (!output.open(QIODevice::WriteOnly)) return {};
    QSvgGenerator svg;
    svg.setOutputDevice(&output);
    svg.setSize(size);
    svg.setViewBox(QRect(QPoint(), size));
    svg.setTitle(QStringLiteral("Formula"));
    QPainter painter;
    if (!painter.begin(&svg)) return {};
    painter.translate(border, border + drawing.ascent);
    painter.setPen(QPen(Qt::black, 1.25));
    for (const auto& rule : drawing.rules) painter.drawLine(rule);
    for (const auto& glyph : drawing.glyphs) {
        painter.setFont(glyph.font);
        painter.drawText(glyph.baseline, glyph.text);
    }
    painter.end();
    return QString::fromUtf8(output.data());
}

}  // namespace pixelpin::core::toolbox
