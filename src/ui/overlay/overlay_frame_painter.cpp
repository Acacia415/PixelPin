#include "ui/overlay/overlay_frame_painter.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>

namespace pixelpin::ui {

QCursor buildCaptureCrossCursor(qreal dpr) {
    const double scale = std::clamp(static_cast<double>(dpr), 1.0, 4.0);
    const int half = static_cast<int>(scale * 11.0 + 0.5) | 1;
    static std::map<int, QCursor> sCache;
    if (const auto it = sCache.find(half); it != sCache.end()) {
        return it->second;
    }

    const int size = half * 2 + 1;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(QColor(0, 0, 0), 1.0, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    painter.setBrush(QColor(255, 255, 255));

    const qreal a = half - 1;
    const qreal b = half + 1;
    const qreal end = half * 2;
    QPainterPath path;
    path.moveTo(0.0, a); path.lineTo(a, a); path.lineTo(a, 0.0); path.lineTo(b, 0.0);
    path.lineTo(b, a); path.lineTo(end, a); path.lineTo(end, b); path.lineTo(b, b);
    path.lineTo(b, end); path.lineTo(a, end); path.lineTo(a, b); path.lineTo(0.0, b);
    path.closeSubpath();
    painter.drawPath(path);
    painter.end();

    QCursor cursor(pixmap, half, half);
    sCache.emplace(half, cursor);
    return cursor;
}

std::pair<QRectF, std::vector<SelectionMarker>> computeSelectionFrameGeometry(
    const QRectF& physicalRect, qreal borderWidth, qreal dpr, int anchorMode, bool confirmed) {
    const qreal half = borderWidth * 0.5;
    const QRectF frame = physicalRect.adjusted(-half, -half, half, half);
    std::vector<SelectionMarker> markers;
    if (confirmed && anchorMode > 0) {
        const qreal radius = 5.0 * std::max(1.0, dpr);
        const qreal minDim = std::min(frame.width(), frame.height());
        if (minDim >= 4.0 * radius + 10.0) {
            for (const QPointF& pt : {frame.topLeft(), frame.topRight(), frame.bottomRight(), frame.bottomLeft()}) {
                markers.push_back(SelectionMarker{pt, radius, std::max(1.0, radius / 3.0), true});
            }
        }
        if (anchorMode == 2 && minDim >= 2.0 * radius) {
            for (const QPointF& pt : {
                     QPointF(frame.center().x(), frame.top()), QPointF(frame.center().x(), frame.bottom()),
                     QPointF(frame.left(), frame.center().y()), QPointF(frame.right(), frame.center().y())}) {
                markers.push_back(SelectionMarker{pt, radius, std::max(1.0, radius / 4.0), false});
            }
        }
    }
    return {frame, std::move(markers)};
}

void paintSelectionFrame(
    QPainter& painter, const QRectF& physicalRect, qreal borderWidth, qreal dpr,
    int anchorMode, const QColor& color, bool confirmed, bool drawOutline) {
    const auto [frame, markers] = computeSelectionFrameGeometry(physicalRect, borderWidth, dpr, anchorMode, confirmed);
    painter.save();
    if (drawOutline && borderWidth > 0.0) {
        painter.setRenderHint(QPainter::Antialiasing, false);
        QPen pen(color, borderWidth);
        pen.setJoinStyle(Qt::MiterJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(frame);
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    for (const auto& m : markers) {
        painter.setBrush(Qt::white);
        painter.drawEllipse(m.center, m.radius + m.ring, m.radius + m.ring);
        painter.setBrush(color);
        painter.drawEllipse(m.center, m.radius, m.radius);
    }
    painter.restore();
}

void paintCaptureAuxiliaryGuides(
    QPainter& painter, const contracts::PixelRect& bounds, contracts::PixelPoint cursor,
    const std::optional<contracts::PixelRect>& selection, int auxiliaryMask,
    qreal borderWidth, const QColor& color) {
    if (auxiliaryMask == 0 || !bounds.isValid()) return;
    const qreal bx0 = bounds.x, by0 = bounds.y, bx1 = bounds.right(), by1 = bounds.bottom();
    QPainterPath dashedPath;
    if (selection.has_value() && selection->isValid() && (auxiliaryMask & (2 | 4 | 16))) {
        const int wInt = std::max(0, static_cast<int>(std::floor(borderWidth + 0.5)));
        const int half = wInt / 2;
        const int offset = ((wInt & 1) == 0) ? -half : -(half + 1);
        const qreal rx = selection->x + offset;
        const qreal ry = selection->y + offset;
        const qreal rw = selection->width + half - offset;
        const qreal rh = selection->height + half - offset;
        if (auxiliaryMask & 4) {
            dashedPath.moveTo(rx, by0); dashedPath.lineTo(rx, by1);
            dashedPath.moveTo(rx + rw, by0); dashedPath.lineTo(rx + rw, by1);
            dashedPath.moveTo(bx0, ry); dashedPath.lineTo(bx1, ry);
            dashedPath.moveTo(bx0, ry + rh); dashedPath.lineTo(bx1, ry + rh);
        }
        if (auxiliaryMask & 2) {
            dashedPath.moveTo(rx + rw * 0.5, by0); dashedPath.lineTo(rx + rw * 0.5, by1);
            dashedPath.moveTo(bx0, ry + rh * 0.5); dashedPath.lineTo(bx1, ry + rh * 0.5);
        }
        if (auxiliaryMask & 16) {
            const qreal sx = selection->x, sy = selection->y, sw = selection->width, sh = selection->height;
            for (int k = 1; k <= 2; ++k) {
                dashedPath.moveTo(sx + sw * k / 3.0, sy); dashedPath.lineTo(sx + sw * k / 3.0, sy + sh);
                dashedPath.moveTo(sx, sy + sh * k / 3.0); dashedPath.lineTo(sx + sw, sy + sh * k / 3.0);
            }
        }
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setBrush(Qt::NoBrush);
    if (!dashedPath.isEmpty()) {
        painter.setPen(QPen(color, std::max(3.0, borderWidth), Qt::DashLine));
        painter.drawPath(dashedPath);
    }
    if (auxiliaryMask & 1) {
        painter.setPen(QPen(Qt::white, 1.0, Qt::SolidLine));
        painter.setCompositionMode(QPainter::RasterOp_SourceAndNotDestination);
        painter.drawLine(QPointF(bx0, cursor.y), QPointF(bx1, cursor.y));
        painter.drawLine(QPointF(cursor.x, by0), QPointF(cursor.x, by1));
    }
    painter.restore();
}

}  // namespace pixelpin::ui
