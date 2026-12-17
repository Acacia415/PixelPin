#include "ui/toolbar/vector_icon_atlas.hpp"

#include <array>

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

namespace swooframe::ui {
void paintAnnotationToolVectorIcon(
    QPainter& painter, const QString& slot, const ToolbarUiStyle& style, const QColor& fg) {
    painter.save();
    const QPen pen(fg, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    if (slot == QStringLiteral("geometry")) {
        if (style.coreStyle.filled) { QColor fill(fg); fill.setAlpha(48); painter.setBrush(fill); }
        if (style.geometryKind == contracts::AnnotationKind::Ellipse) painter.drawEllipse(QRectF(2.5, 3.5, 13.0, 11.0));
        else painter.drawRoundedRect(QRectF(3.0, 3.0, 12.0, 12.0), 1.5, 1.5);
    } else if (slot == QStringLiteral("pencil")) {
        if (style.pencilKind == contracts::AnnotationKind::Highlighter) {
            QColor hl(fg); hl.setAlpha(85);
            painter.setPen(Qt::NoPen); painter.setBrush(hl);
            painter.drawRoundedRect(QRectF(2.5, 13.2, 13.0, 2.8), 1.2, 1.2);
            painter.setPen(pen); painter.setBrush(Qt::NoBrush);
            QPainterPath b(QPointF(5.0, 11.5)); b.lineTo(11.5, 3.0); b.lineTo(14.8, 5.8); b.lineTo(8.3, 14.0); b.closeSubpath();
            painter.drawPath(b);
        } else {
            QPainterPath b(QPointF(3.2, 14.8)); b.lineTo(4.2, 11.0); b.lineTo(12.2, 3.0); b.lineTo(15.0, 5.8); b.lineTo(7.0, 13.8); b.closeSubpath();
            painter.drawPath(b);
            painter.drawLine(QPointF(10.5, 4.7), QPointF(13.3, 7.5));
        }
    } else if (slot == QStringLiteral("arrow")) {
        if (style.arrowKind == contracts::AnnotationKind::Polyline) {
            QPainterPath p(QPointF(2.8, 14.2)); p.lineTo(7.2, 5.2); p.lineTo(11.0, 11.2); p.lineTo(15.2, 3.8);
            painter.drawPath(p);
        } else if (style.arrowKind == contracts::AnnotationKind::Line) {
            painter.drawLine(QPointF(3.5, 14.5), QPointF(14.5, 3.5));
            painter.setBrush(fg); painter.setPen(Qt::NoPen);
            painter.drawEllipse(QPointF(3.5, 14.5), 1.6, 1.6);
            painter.drawEllipse(QPointF(14.5, 3.5), 1.6, 1.6);
        } else {
            painter.drawLine(QPointF(3.5, 14.5), QPointF(14.5, 3.5));
            painter.drawLine(QPointF(8.8, 3.5), QPointF(14.5, 3.5));
            painter.drawLine(QPointF(14.5, 3.5), QPointF(14.5, 9.2));
        }
    } else if (slot == QStringLiteral("text")) {
        if (style.watermarkMode) {
            painter.translate(9.0, 9.0);
            painter.rotate(-28.0);
            painter.drawRoundedRect(QRectF(-6.2, -3.8, 12.4, 7.6), 1.4, 1.4);
            painter.drawLine(QPointF(-3.8, 0.0), QPointF(3.8, 0.0));
        } else {
            painter.drawLine(QPointF(3.8, 3.8), QPointF(14.2, 3.8));
            painter.drawLine(QPointF(3.8, 3.8), QPointF(3.8, 6.0));
            painter.drawLine(QPointF(14.2, 3.8), QPointF(14.2, 6.0));
            painter.drawLine(QPointF(9.0, 3.8), QPointF(9.0, 14.6));
            painter.drawLine(QPointF(6.5, 14.6), QPointF(11.5, 14.6));
        }
    } else if (slot == QStringLiteral("serial")) {
        painter.drawEllipse(QRectF(2.5, 2.5, 13.0, 13.0));
        painter.drawLine(QPointF(7.6, 7.2), QPointF(9.3, 5.8));
        painter.drawLine(QPointF(9.3, 5.8), QPointF(9.3, 12.3));
        painter.drawLine(QPointF(7.4, 12.3), QPointF(11.2, 12.3));
    } else if (slot == QStringLiteral("mosaic")) {
        using contracts::MosaicShape;
        painter.setPen(QPen(fg, 1.2));
        const auto shape = style.coreStyle.mosaicShape;
        if (style.automaticMosaic) {
            for (const qreal x : {2.5, 15.5}) {
                for (const qreal y : {2.5, 15.5}) {
                    painter.drawLine(QPointF(x, y), QPointF(x + (x < 9 ? 3 : -3), y));
                    painter.drawLine(QPointF(x, y), QPointF(x, y + (y < 9 ? 3 : -3)));
                }
            }
        } else if (shape == MosaicShape::Ellipse) {
            painter.drawEllipse(QRectF(2.8, 2.8, 12.4, 12.4));
        } else if (shape == MosaicShape::Brush) {
            painter.drawRoundedRect(QRectF(2.8, 3.2, 10.6, 10.6), 1.2, 1.2);
            painter.drawLine(QPointF(11.6, 11.6), QPointF(15.6, 15.6));
        } else {
            painter.drawRoundedRect(QRectF(3.0, 3.0, 12.0, 12.0), 1.2, 1.2);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(fg);
        constexpr std::array<std::pair<int, int>, 5> points{{{0, 0}, {2, 0}, {1, 1}, {0, 2}, {2, 2}}};
        if (style.automaticMosaic) {
            for (const auto [x, y] : points) painter.drawRect(QRectF(5.2 + x * 2.6, 5.2 + y * 2.6, 2.4, 2.4));
        } else if (shape == MosaicShape::Brush) {
            for (const auto [x, y] : std::array<std::pair<int, int>, 3>{{{0, 0}, {1, 1}, {0, 2}}})
                painter.drawRect(QRectF(3.3 + x * 3.2, 3.6 + y * 3.2, 3.0, 3.0));
        } else {
            for (const auto [x, y] : points) painter.drawRect(QRectF(3.4 + x * 3.8, 3.4 + y * 3.8, 3.6, 3.6));
        }
    } else if (slot == QStringLiteral("eraser")) {
        painter.drawPolygon(QPolygonF({QPointF(7.2, 14.5), QPointF(3.0, 10.3), QPointF(10.6, 2.8), QPointF(15.0, 7.2), QPointF(9.8, 14.5)}));
        painter.drawLine(QPointF(6.5, 6.9), QPointF(11.3, 11.7));
        painter.drawLine(QPointF(9.8, 14.5), QPointF(15.2, 14.5));
    } else if (slot == QStringLiteral("spotlight")) {
        if (style.spotlightKind == contracts::AnnotationKind::Spotlight) {
            QPainterPath outer; outer.addRoundedRect(QRectF(2.4, 2.4, 13.2, 13.2), 2.0, 2.0);
            QPainterPath hole;
            if (style.coreStyle.lens.rectangular) hole.addRoundedRect(QRectF(5.0, 5.0, 8.0, 8.0), 1.4, 1.4);
            else hole.addEllipse(QRectF(4.8, 4.8, 8.4, 8.4));
            QColor dim(fg); dim.setAlpha(95);
            painter.setPen(Qt::NoPen); painter.setBrush(dim);
            painter.drawPath(outer.subtracted(hole));
            painter.setPen(pen); painter.setBrush(Qt::NoBrush);
            painter.drawPath(hole);
        } else {
            if (style.coreStyle.lens.rectangular) {
                painter.drawRoundedRect(QRectF(2.6, 2.6, 9.6, 9.6), 1.8, 1.8);
                painter.drawLine(QPointF(11.4, 11.4), QPointF(15.4, 15.4));
            } else {
                painter.drawEllipse(QRectF(2.5, 2.5, 9.8, 9.8));
                painter.drawLine(QPointF(11.2, 11.2), QPointF(15.4, 15.4));
            }
            painter.drawLine(QPointF(5.5, 7.4), QPointF(9.3, 7.4));
            painter.drawLine(QPointF(7.4, 5.5), QPointF(7.4, 9.3));
        }
    }
    painter.restore();
}

}  // namespace swooframe::ui
