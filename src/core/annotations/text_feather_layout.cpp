#include "annotation_internal.hpp"

#include <QGlyphRun>
#include <QGuiApplication>
#include <QPainter>
#include <QRawFont>
#include <QTextLayout>

namespace swooframe::core::annotations {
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
    const int wrapWidth = item.textWrapWidth < 0 ? item.bounds.width : item.textWrapWidth;
    const bool wrap = wrapWidth > 0 && (item.textWrapMode == 3 || item.textWrapMode == 4);
    QTextOption option;
    option.setWrapMode(wrap ? item.textWrapMode == 3 ? QTextOption::WrapAnywhere
                                                   : QTextOption::WrapAtWordBoundaryOrAnywhere
                            : QTextOption::NoWrap);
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
        layout.setTextOption(option);
        const auto paragraphOrigin = origin + QPointF(0, height);
        layout.beginLayout();
        for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(wrap ? std::max(8, wrapWidth) : 10000000);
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
    result.bounds = QRectF(origin, QSizeF(std::max(1.0, width), std::max(1.0, height)));
    if (item.style.textBackground || item.style.filled) {
        const auto padX = std::max(5.0, item.style.fontSize * 0.30);
        const auto padY = std::max(3.0, item.style.fontSize * 0.16);
        result.bounds.adjust(-padX, -padY, padX, padY);
    }
    return result;
}

void drawHalo(QPainter& painter, const QPainterPath& glyphs, QColor outline, int fontSize, const QRect& canvas) {
    const auto area = glyphs.controlPointRect().adjusted(-6, -6, 6, 6).intersected(QRectF(canvas)).toAlignedRect();
    if (area.isEmpty() || outline.alpha() == 0) return;
    QImage mask(area.size(), QImage::Format_ARGB32_Premultiplied);
    if (mask.isNull()) return;
    mask.fill(Qt::transparent);
    {
        QPainter layer(&mask);
        layer.setRenderHint(QPainter::Antialiasing);
        layer.translate(-area.topLeft());
        const auto width = std::clamp(fontSize * 0.075, 1.4, 3.0);
        layer.setPen(QPen(Qt::white, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        layer.setBrush(Qt::white);
        layer.drawPath(glyphs);
    }
    const auto sigma = std::clamp(fontSize * 0.055, 1.05, 1.85);
    auto feathered = gaussianBlur(std::move(mask), sigma).convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < feathered.height(); ++y) {
        auto* pixel = feathered.scanLine(y);
        for (int x = 0; x < feathered.width(); ++x, pixel += 4) {
            pixel[0] = outline.red();
            pixel[1] = outline.green();
            pixel[2] = outline.blue();
            pixel[3] = std::min(qreal(pixel[3]) * 1.32, 232.0) * outline.alphaF();
        }
    }
    painter.drawImage(area.topLeft(), feathered);
}

}  // namespace

QFont annotationFont(const AnnotationPrimitive& item) {
    QFont font(QString::fromStdString(item.style.fontFamily));
    font.setPixelSize(std::clamp(item.style.fontSize, 1, 512));
    font.setWeight(item.style.textBold ? QFont::DemiBold : QFont::Normal);
    font.setItalic(item.style.textItalic);
    return font;
}

QRectF textBounds(const AnnotationPrimitive& item) { return layoutText(item, false).bounds; }

void drawText(QPainter& painter, const AnnotationPrimitive& item, const QRect& canvas) {
    const auto text = layoutText(item, true);
    if (text.glyphs.isEmpty()) return;
    const auto ink = color(item.style.strokeColor);
    if (item.style.textBackground || item.style.filled) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color(item.style.textBackground ? item.style.textBackgroundColor : item.style.fillColor));
        painter.drawRoundedRect(text.bounds, 5, 5);
    }
    if (item.style.featheredOutline) {
        auto outline = color(item.style.outlineColor);
        if (ink.lightnessF() > 0.86 && outline.lightnessF() > 0.85)
            outline = QColor(24, 24, 27, outline.alpha());
        drawHalo(painter, text.glyphs, outline, item.style.fontSize, canvas);
    }
    painter.fillPath(text.glyphs, ink);
}

}  // namespace swooframe::core::annotations
