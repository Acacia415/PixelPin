#include "ui/overlay/overlay_frame_painter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>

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
    const QRectF& selection, int auxiliaryMask,
    qreal borderWidth, const QColor& color) {
    if (auxiliaryMask == 0 || !bounds.isValid()) return;
    const qreal bx0 = bounds.x, by0 = bounds.y, bx1 = bounds.right(), by1 = bounds.bottom();
    QPainterPath dashedPath;
    if (selection.isValid() && (auxiliaryMask & (2 | 4 | 16))) {
        const int wInt = std::max(0, static_cast<int>(std::floor(borderWidth + 0.5)));
        const int half = wInt / 2;
        const int offset = ((wInt & 1) == 0) ? -half : -(half + 1);
        const qreal rx = selection.x() + offset;
        const qreal ry = selection.y() + offset;
        const qreal rw = selection.width() + half - offset;
        const qreal rh = selection.height() + half - offset;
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
            const qreal sx = selection.x(), sy = selection.y(), sw = selection.width(), sh = selection.height();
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

void paintAnnotationPrimitive(
    QPainter& painter,
    const contracts::AnnotationPrimitive& item,
    const contracts::PixelRect& selection,
    const QImage& baseImg) {
    if (!item.visible) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor stroke(item.style.strokeColor.r, item.style.strokeColor.g, item.style.strokeColor.b, item.style.strokeColor.a);
    const qreal sw = std::max(1, item.style.strokeWidth);
    const QRectF r(selection.x + item.bounds.x, selection.y + item.bounds.y, item.bounds.width, item.bounds.height);

    switch (item.kind) {
        case contracts::AnnotationKind::Rectangle:
        case contracts::AnnotationKind::Ellipse: {
            painter.setPen(QPen(stroke, sw, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            if (item.style.filled) { QColor fill = stroke; fill.setAlpha(72); painter.setBrush(fill); }
            else painter.setBrush(Qt::NoBrush);
            if (item.kind == contracts::AnnotationKind::Ellipse) painter.drawEllipse(r);
            else {
                const auto radius = std::clamp<double>(item.style.cornerRadius, 0.0, std::min(r.width(), r.height()) / 2);
                painter.drawRoundedRect(r, radius, radius);
            }
            break;
        }
        case contracts::AnnotationKind::Line:
        case contracts::AnnotationKind::Arrow:
        case contracts::AnnotationKind::Polyline:
        case contracts::AnnotationKind::Brush:
        case contracts::AnnotationKind::Highlighter: {
            if (item.points.empty()) break;
            QColor penCol = stroke;
            qreal penW = sw;
            if (item.kind == contracts::AnnotationKind::Highlighter) { penCol.setAlpha(110); penW = std::max(10.0, sw * 3.0); }
            painter.setPen(QPen(penCol, penW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(Qt::NoBrush);
            if (item.points.size() == 1) {
                painter.setPen(Qt::NoPen); painter.setBrush(penCol);
                painter.drawEllipse(QPointF(selection.x + item.points[0].x, selection.y + item.points[0].y), penW * 0.5, penW * 0.5);
            } else {
                QPainterPath path(QPointF(selection.x + item.points[0].x, selection.y + item.points[0].y));
                for (std::size_t i = 1; i < item.points.size(); ++i) path.lineTo(selection.x + item.points[i].x, selection.y + item.points[i].y);
                painter.drawPath(path);
                if (item.kind == contracts::AnnotationKind::Arrow) {
                    const QPointF p1(selection.x + item.points[item.points.size() - 2].x, selection.y + item.points[item.points.size() - 2].y);
                    const QPointF p2(selection.x + item.points.back().x, selection.y + item.points.back().y);
                    const double ang = std::atan2(p2.y() - p1.y(), p2.x() - p1.x());
                    const double head = std::max(9.0, penW * 3.2);
                    QPolygonF wing;
                    wing << p2
                         << QPointF(p2.x() - head * std::cos(ang - 0.45), p2.y() - head * std::sin(ang - 0.45))
                         << QPointF(p2.x() - head * std::cos(ang + 0.45), p2.y() - head * std::sin(ang + 0.45));
                    painter.setPen(Qt::NoPen); painter.setBrush(penCol);
                    painter.drawPolygon(wing);
                }
            }
            break;
        }
        case contracts::AnnotationKind::SerialNumber: {
            const QPointF center = item.points.empty() ? r.center() : QPointF(selection.x + item.points[0].x, selection.y + item.points[0].y);
            if (item.leaderTarget.has_value()) {
                painter.setPen(QPen(stroke, 2.2, Qt::SolidLine, Qt::RoundCap));
                painter.drawLine(center, QPointF(selection.x + item.leaderTarget->x, selection.y + item.leaderTarget->y));
            }
            painter.setPen(QPen(Qt::white, 1.8)); painter.setBrush(stroke);
            painter.drawEllipse(center, 12.0, 12.0);
            painter.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10, QFont::Bold));
            painter.setPen(Qt::white);
            painter.drawText(QRectF(center.x() - 12.0, center.y() - 12.0, 24.0, 24.0), Qt::AlignCenter, QString::number(item.serialNumber));
            break;
        }
        case contracts::AnnotationKind::Mosaic:
        case contracts::AnnotationKind::GaussianBlur:
        case contracts::AnnotationKind::SmartErase: {
            const auto& fill = item.style.fillColor;
            if (item.kind == contracts::AnnotationKind::Mosaic && fill.a == 255 && item.mosaicRegions.empty()) {
                painter.fillRect(r, QColor(fill.r, fill.g, fill.b));
                break;
            }
            if (baseImg.isNull()) break;
            const int block = std::max(2, item.style.effectStrength);
            const auto method = item.kind == contracts::AnnotationKind::GaussianBlur ? Qt::SmoothTransformation : Qt::FastTransformation;
            const auto drawRegion = [&](const contracts::PixelRect& rect) {
                const auto sub = QRect(rect.x, rect.y, rect.width, rect.height).intersected(baseImg.rect());
                if (sub.isEmpty()) return;
                const QImage out = baseImg.copy(sub)
                    .scaled(std::max(1, sub.width() / block), std::max(1, sub.height() / block), Qt::IgnoreAspectRatio, method)
                    .scaled(sub.size(), Qt::IgnoreAspectRatio, method);
                painter.drawImage(QPointF(selection.x + sub.x(), selection.y + sub.y()), out);
            };
            if (item.mosaicRegions.empty()) drawRegion(item.bounds);
            else for (const auto& region : item.mosaicRegions) drawRegion(region);
            break;
        }
        case contracts::AnnotationKind::Spotlight: {
            QPainterPath outer; outer.addRect(QRectF(selection.x, selection.y, selection.width, selection.height));
            QPainterPath hole; hole.addEllipse(r);
            painter.fillPath(outer.subtracted(hole), QColor(0, 0, 0, 130));
            painter.setPen(QPen(Qt::white, 1.5));
            painter.drawEllipse(r);
            break;
        }
        case contracts::AnnotationKind::MagnifierLens: {
            if (!baseImg.isNull() && item.bounds.isValid()) {
                const QRect sub = QRect(item.bounds.x + item.bounds.width / 4, item.bounds.y + item.bounds.height / 4,
                                        std::max(2, item.bounds.width / 2), std::max(2, item.bounds.height / 2)).intersected(baseImg.rect());
                if (!sub.isEmpty()) {
                    QPainterPath clip; clip.addEllipse(r);
                    painter.save(); painter.setClipPath(clip); painter.drawImage(r, baseImg, QRectF(sub)); painter.restore();
                }
                painter.setPen(QPen(Qt::white, 2.0));
                painter.drawEllipse(r);
            }
            break;
        }
        case contracts::AnnotationKind::Watermark:
        case contracts::AnnotationKind::EraserRectangle:
            break;
        case contracts::AnnotationKind::FeatheredText: {
            const QString txt = QString::fromStdString(item.text);
            if (txt.isEmpty()) break;
            QFont f(QString::fromStdString(item.style.fontFamily));
            f.setPixelSize(std::max(8, item.style.fontSize));
            painter.setFont(f);
            if (item.style.featheredOutline) {
                painter.setPen(QColor(255, 255, 255, 210));
                for (const auto& [ox, oy] : std::array<std::pair<int, int>, 4>{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}}) {
                    painter.drawText(r.translated(ox, oy), Qt::AlignLeft | Qt::AlignTop, txt);
                }
            }
            painter.setPen(stroke);
            painter.drawText(r, Qt::AlignLeft | Qt::AlignTop, txt);
            break;
        }
    }
    painter.restore();
}

}  // namespace pixelpin::ui
