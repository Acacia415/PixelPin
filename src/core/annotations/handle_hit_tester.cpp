#include "annotation_internal.hpp"

#include <array>

namespace swooframe::core::annotations {
namespace {

qreal squaredDistance(QPointF a, QPointF b) {
    const auto d = a - b;
    return d.x() * d.x() + d.y() * d.y();
}

struct Handles {
    const uint64_t id;
    const QPointF point;
    qreal nearest;
    HitTestResult result{};

    void consider(QPointF position, HandleRole role, int index = -1, bool continuation = false) {
        const auto distance = squaredDistance(point, position);
        if (distance > nearest || (result.hit() && distance == nearest)) return;
        nearest = distance;
        result = {id, role, index, continuation};
    }
};

HitTestResult boxHandle(const AnnotationPrimitive& item, const QRectF& rect, PixelPoint pt, int tol) {
    if (rect.isEmpty()) return {};
    const auto c = rect.center();
    const std::array positions{
        std::pair{rect.topLeft(), HandleRole::TopLeft},
        std::pair{QPointF(c.x(), rect.top()), HandleRole::Top},
        std::pair{rect.topRight(), HandleRole::TopRight},
        std::pair{QPointF(rect.right(), c.y()), HandleRole::Right},
        std::pair{rect.bottomRight(), HandleRole::BottomRight},
        std::pair{QPointF(c.x(), rect.bottom()), HandleRole::Bottom},
        std::pair{rect.bottomLeft(), HandleRole::BottomLeft},
        std::pair{QPointF(rect.left(), c.y()), HandleRole::Left},
    };
    Handles handles{item.id, QPointF(pt.x, pt.y), qreal(tol) * tol};
    for (const auto& [position, role] : positions) handles.consider(position, role);
    if (handles.result.hit()) handles.result.canContinueFromEndpoint = nearContinuation(item, pt, tol);
    return handles.result;
}

HitTestResult vertexHandle(const AnnotationPrimitive& item, PixelPoint pt, int tol) {
    Handles handles{item.id, pixel(pt), qreal(tol) * tol};
    if (item.kind == AnnotationKind::Polyline && item.points.size() >= 2) {
        for (std::size_t i = 0; i < item.points.size(); ++i)
            handles.consider(pixel(item.points[i]), HandleRole::PolylineVertex, static_cast<int>(i),
                             i == 0 || i + 1 == item.points.size());
    } else {
        const auto [start, end] = endpoints(item);
        handles.consider(start, HandleRole::StartVertex, 0, true);
        handles.consider(end, HandleRole::EndVertex, static_cast<int>(item.points.size() > 1 ? item.points.size() - 1 : 1), true);
        if (item.kind == AnnotationKind::Arrow) {
            const auto mid = item.curveControl ? pixel(*item.curveControl) : (start + end) * 0.5;
            if (start != end) handles.consider(mid, HandleRole::CurveControl);
        }
    }
    return handles.result;
}

bool inOrNear(const QPainterPath& path, QPointF point, qreal padding) {
    return path.contains(point) || (padding > 0 && strokeOutline(path, padding * 2).contains(point));
}

bool edgeContinuationKind(AnnotationKind kind) {
    return kind == AnnotationKind::Rectangle || kind == AnnotationKind::Ellipse || kind == AnnotationKind::MagnifierLens;
}

}  // namespace

bool nearContinuation(const AnnotationPrimitive& item, PixelPoint pt, int tolerance) {
    const auto point = pixel(pt);
    if (pathKind(item.kind) || (brushKind(item.kind) && !item.points.empty())) {
        const auto [start, end] = endpoints(item);
        const auto limit = qreal(tolerance) * tolerance;
        return squaredDistance(point, start) <= limit || squaredDistance(point, end) <= limit;
    }
    return edgeContinuationKind(item.kind) &&
           strokeOutline(boxPath(item), std::max(1.0, penWidth(item) + 2.0 * tolerance)).contains(point);
}

HitTestResult hitPrimitive(const AnnotationPrimitive& item, PixelPoint pt, int tolerance) {
    if (!item.mosaicRegions.empty()) return {};
    const auto point = pixel(pt);
    const auto pad = qreal(tolerance);
    const auto body = [&](bool hit) {
        return hit ? HitTestResult{item.id, HandleRole::Body, -1, nearContinuation(item, pt, tolerance)} : HitTestResult{};
    };

    if (pathKind(item.kind)) {
        const auto handle = vertexHandle(item, pt, tolerance);
        if (handle.hit()) return handle;
        const auto path = linePath(item);
        if (strokeOutline(path, penWidth(item) + pad * 2).contains(point)) return body(true);
        if (item.kind == AnnotationKind::Arrow)
            return body(inOrNear(arrowHead(path, penWidth(item)), point, pad) ||
                        arrowCommentBounds(item).contains(point));
        return {};
    }
    if (brushKind(item.kind)) {
        if (nearContinuation(item, pt, tolerance)) {
            const auto [start, end] = endpoints(item);
            const auto role = squaredDistance(point, end) <= squaredDistance(point, start) ?
                              HandleRole::EndVertex : HandleRole::StartVertex;
            const auto vertex = role == HandleRole::EndVertex ? static_cast<int>(item.points.size() - 1) : 0;
            return {item.id, role, vertex, true};
        }
        return body(strokeOutline(brushPath(item), penWidth(item) + pad * 2).contains(point));
    }
    if (!boxKind(item.kind)) return {};
    if (item.kind == AnnotationKind::SerialNumber) {
        if (item.leaderTarget && squaredDistance(point, pixel(*item.leaderTarget)) <= pad * pad)
            return {item.id, HandleRole::SerialArrowTip};
        return body(inOrNear(boxPath(item), point, pad) || inOrNear(serialLeader(item), point, pad));
    }

    const bool text = item.kind == AnnotationKind::FeatheredText;
    const bool effect = effectKind(item.kind);
    const bool effectStroke = (item.kind == AnnotationKind::Mosaic || item.kind == AnnotationKind::GaussianBlur
                               || item.kind == AnnotationKind::SmartErase) && !item.points.empty();
    const auto bounds = text ? textBounds(item) : box(item.bounds);
    if (!effectStroke) {
        const auto handle = boxHandle(item, bounds, pt, tolerance);
        if (handle.hit()) return handle;
    }
    if (item.kind == AnnotationKind::EraserRectangle) return body(bounds.contains(point));
    if (text) return body(!bounds.isEmpty() && bounds.adjusted(-pad, -pad, pad, pad).contains(point));
    if (effect) return body(inOrNear(effectPath(item), point, pad));
    const auto path = boxPath(item);
    return body((item.style.filled && path.contains(point)) ||
                 strokeOutline(path, penWidth(item) + 2 * pad).contains(point));
}

}  // namespace swooframe::core::annotations
