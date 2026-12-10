#include "annotation_internal.hpp"

#include <QPainter>

namespace pixelpin::core::annotations {

bool brushKind(AnnotationKind kind) { return kind == AnnotationKind::Brush || kind == AnnotationKind::Highlighter; }

QPainterPath brushPath(const AnnotationPrimitive& item) {
    if (item.points.empty()) return {};
    QPainterPath path(pixel(item.points.front()));
    if (item.points.size() < 6 || item.kind == AnnotationKind::Highlighter) {
        for (const auto& point : item.points) path.lineTo(pixel(point));
    } else {
        std::vector<QPointF> smoothed;
        smoothed.reserve(item.points.size() + 1);
        for (const auto& point : item.points) smoothed.push_back(pixel(point));
        smoothed.push_back(smoothed.back());
        for (int pass = 0; pass < 3; ++pass) {
            for (std::size_t i = 1; i + 2 < smoothed.size(); ++i)
                smoothed[i] = (smoothed[i] + smoothed[i + 1]) * 0.5;
            smoothed[smoothed.size() - 2] = smoothed.back();
            smoothed.pop_back();
        }
        for (std::size_t i = 1; i + 2 < smoothed.size(); ++i)
            path.quadTo(smoothed[i], (smoothed[i] + smoothed[i + 1]) * 0.5);
        path.quadTo(smoothed[smoothed.size() - 2], smoothed.back());
    }
    if (path.isEmpty()) path.lineTo(pixel(item.points.front()) + QPointF(0.01, 0));
    return path;
}

void drawBrush(QPainter& painter, const AnnotationPrimitive& item) {
    auto ink = color(item.style.strokeColor);
    const bool highlighter = item.kind == AnnotationKind::Highlighter;
    const auto cap = highlighter ? Qt::FlatCap : Qt::RoundCap;
    if (highlighter) {
        ink.setAlpha(std::min(ink.alpha(), 96));
        painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    }
    painter.setPen(QPen(ink, penWidth(item), Qt::SolidLine, cap, Qt::RoundJoin));
    const auto path = brushPath(item);
    if (path.isEmpty()) return;
    if (highlighter && path.length() < 0.1) painter.fillRect(QRectF(path.currentPosition() - QPointF(.5, penWidth(item) / 2),
                                                                    QSizeF(1, penWidth(item))), ink);
    else painter.drawPath(path);
}

}  // namespace pixelpin::core::annotations
