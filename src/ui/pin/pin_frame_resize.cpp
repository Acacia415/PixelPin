#include "ui/pin/pin_window.hpp"

#include <algorithm>

namespace swooframe::ui {

Qt::Edges pinResizeEdges(const QPointF& point, const QRectF& content, int margin) {
    if (!content.adjusted(-margin, -margin, margin, margin).contains(point)) return {};
    const double inX = std::clamp((content.width() - 14.0) / 2, 0.0, 4.0);
    const double inY = std::clamp((content.height() - 14.0) / 2, 0.0, 4.0);
    const auto horizontal = [&](double span) -> Qt::Edges {
        if (point.x() <= content.left() + span) return Qt::LeftEdge;
        if (point.x() >= content.right() - span) return Qt::RightEdge;
        return {};
    };
    const auto vertical = [&](double span) -> Qt::Edges {
        if (point.y() <= content.top() + span) return Qt::TopEdge;
        if (point.y() >= content.bottom() - span) return Qt::BottomEdge;
        return {};
    };
    const auto x = horizontal(inX);
    const auto y = vertical(inY);
    if (x) return x | vertical(10);
    if (y) return horizontal(10) | y;
    return {};
}

Qt::CursorShape pinResizeCursor(Qt::Edges edges) {
    if (edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge))
        return Qt::SizeFDiagCursor;
    if (edges == (Qt::TopEdge | Qt::RightEdge) || edges == (Qt::BottomEdge | Qt::LeftEdge))
        return Qt::SizeBDiagCursor;
    return edges.testAnyFlags(Qt::LeftEdge | Qt::RightEdge) ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}

void PinWindow::resizeFromMouse(const QPointF& global) {
    const auto edges = mouse_.resizeEdges;
    const auto& start = mouse_.resizeStart;
    const QPointF delta = global - mouse_.pressGlobal;
    const bool left = edges.testFlag(Qt::LeftEdge), right = edges.testFlag(Qt::RightEdge);
    const bool top = edges.testFlag(Qt::TopEdge), bottom = edges.testFlag(Qt::BottomEdge);
    const double desiredW = start.width() + (left ? -delta.x() : right ? delta.x() : 0);
    const double desiredH = start.height() + (top ? -delta.y() : bottom ? delta.y() : 0);
    const auto position = [&](const QSize& size, bool centerOppositeEdge) {
        const double x = left ? start.right() - size.width() :
                         right || !centerOppositeEdge ? start.left() : start.center().x() - size.width() / 2.0;
        const double y = top ? start.bottom() - size.height() :
                         bottom || !centerOppositeEdge ? start.top() : start.center().y() - size.height() / 2.0;
        return QPoint(qRound(x) - kShadowMargin, qRound(y) - kShadowMargin);
    };
    const double imageW = std::max(1, transformedImage_.width());
    const double imageH = std::max(1, transformedImage_.height());
    if (thumbnail_.collapsed) {
        const double toSource = dpr_ / std::max(0.01, viewport_.zoom);
        const QSize size(std::clamp(qRound(desiredW), 24, std::max(24, qRound(imageW / toSource))),
                         std::clamp(qRound(desiredH), 24, std::max(24, qRound(imageH / toSource))));
        const double w = std::min(imageW, size.width() * toSource);
        const double h = std::min(imageH, size.height() * toSource);
        const QRectF crop = mouse_.resizeCrop;
        const double x = std::clamp(left ? crop.right() - w : crop.left(), 0.0, imageW - w);
        const double y = std::clamp(top ? crop.bottom() - h : crop.top(), 0.0, imageH - h);
        thumbnail_.movedWhileCollapsed = true;
        applyThumbnailGeometry({viewport_.zoom, QRectF(x, y, w, h), size, position(size, false)});
    } else {
        const double zoomW = desiredW * dpr_ / imageW;
        const double zoomH = desiredH * dpr_ / imageH;
        const double desiredZoom = left || right ? (top || bottom ? (zoomW + zoomH) / 2 : zoomW) : zoomH;
        viewport_.zoom = clampZoom(desiredZoom);
        const QSize size(std::max(1, qRound(imageW * viewport_.zoom / dpr_)),
                         std::max(1, qRound(imageH * viewport_.zoom / dpr_)));
        setGeometry(QRect(position(size, true), size + QSize(2 * kShadowMargin, 2 * kShadowMargin)));
    }
    syncAuxiliaryBars();
    update();
    emit stateChanged();
}

}  // namespace swooframe::ui
