#include "annotation_internal.hpp"

#include <QGlyphRun>
#include <QGuiApplication>
#include <QPainter>
#include <QRawFont>
#include <QTextLayout>

namespace pixelpin::core::annotations {
namespace {

struct TextGeometry {
    QPainterPath glyphs;
    QRectF bounds;
};

TextGeometry layoutText(const AnnotationPrimitive& item, bool glyphPaths) {
    const auto origin = box(item.bounds).topLeft();
    if (item.text.empty() || !qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return {{}, box(item.bounds)};
    const auto font = annotationFont(item);
    const QFontMetricsF metrics(font);
    auto text = QString::fromStdString(item.text);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    TextGeometry result;
    result.glyphs.setFillRule(Qt::WindingFill);
    qreal height = 0;
    qreal width = 0;
    for (const auto& paragraph : text.split(u'\n')) {
        if (paragraph.isEmpty()) {
            height += metrics.height();
            continue;
        }
        QTextLayout layout(paragraph, font);
        QTextOption option;
        option.setWrapMode(item.bounds.width > 0 ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
        layout.setTextOption(option);
        const auto paragraphOrigin = origin + QPointF(0, height);
        layout.beginLayout();
        for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(item.bounds.width > 0 ? std::max(8, item.bounds.width) : 10000000);
            line.setPosition(QPointF(0, height - (paragraphOrigin.y() - origin.y())));
            width = std::max(width, line.naturalTextWidth());
            height += line.height();
        }
        layout.endLayout();
        if (!glyphPaths) continue;
        for (const auto& run : layout.glyphRuns()) {
            const auto fontFace = run.rawFont();
            const auto glyphs = run.glyphIndexes();
            const auto positions = run.positions();
            for (qsizetype i = 0; i < std::min(glyphs.size(), positions.size()); ++i)
                result.glyphs.addPath(fontFace.pathForGlyph(glyphs[i]).translated(paragraphOrigin + positions[i]));
        }
    }
    result.bounds = QRectF(origin, QSizeF(std::max(4.0, width + 4.0), std::max(4.0, height)));
    if (item.style.filled) result.bounds.adjust(-4, -2, 4, 2);
    return result;
}

void drawHalo(QPainter& painter, const QPainterPath& glyphs, QColor outline, const QRect& canvas) {
    const auto area = glyphs.controlPointRect().adjusted(-6, -6, 6, 6).intersected(QRectF(canvas)).toAlignedRect();
    if (area.isEmpty() || outline.alpha() == 0) return;
    QImage mask(area.size(), QImage::Format_ARGB32_Premultiplied);
    if (mask.isNull()) return;
    mask.fill(Qt::transparent);
    {
        QPainter layer(&mask);
        layer.setRenderHint(QPainter::Antialiasing);
        layer.translate(-area.topLeft());
        layer.setPen(QPen(outline, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        layer.setBrush(outline);
        layer.drawPath(glyphs);
    }
    painter.drawImage(area.topLeft(), gaussianBlur(std::move(mask), 1.15));
}

}  // namespace

QFont annotationFont(const AnnotationPrimitive& item) {
    QFont font(QString::fromStdString(item.style.fontFamily));
    font.setPixelSize(std::clamp(item.style.fontSize, 1, 512));
    return font;
}

QRectF textBounds(const AnnotationPrimitive& item) { return layoutText(item, false).bounds; }

void drawText(QPainter& painter, const AnnotationPrimitive& item, const QRect& canvas) {
    const auto text = layoutText(item, true);
    if (text.glyphs.isEmpty()) return;
    const auto ink = color(item.style.strokeColor);
    if (item.style.filled) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color(item.style.fillColor));
        painter.drawRoundedRect(text.bounds, 4, 4);
    }
    if (item.style.featheredOutline) drawHalo(painter, text.glyphs, color(item.style.outlineColor), canvas);
    painter.fillPath(text.glyphs, ink);
}

}  // namespace pixelpin::core::annotations
