#include "ui/overlay/capture_session.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <QLineF>
#include <QPainter>
#include <QTransform>

namespace swooframe::ui {
namespace {

constexpr qreal closeRadius = 10.0;

QPointF asPoint(contracts::PixelPoint point) { return {qreal(point.x), qreal(point.y)}; }

QPainterPath roundedPath(const std::vector<QPointF>& points, qreal radius) {
    QPainterPath path;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const QPointF vertex = points[i];
        const QLineF previous(vertex, points[(i + points.size() - 1) % points.size()]);
        const QLineF next(vertex, points[(i + 1) % points.size()]);
        const qreal trim = std::min({radius, previous.length() / 2, next.length() / 2});
        const QPointF entry = trim > 0 ? previous.pointAt(trim / previous.length()) : vertex;
        const QPointF exit = trim > 0 ? next.pointAt(trim / next.length()) : vertex;
        if (i == 0) path.moveTo(entry);
        else path.lineTo(entry);
        if (trim > 0) path.quadTo(vertex, exit);
    }
    path.closeSubpath();
    path.setFillRule(Qt::WindingFill);
    return path;
}

}  // namespace

bool CaptureSession::setPolygonMode(bool enabled) {
    if (!active_ || selection_ || dragging_ || isModalOpen() || polygonMode_ == enabled) return false;
    polygonMode_ = enabled;
    hoverProbeTimer_.stop();
    polygonVertices_.clear();
    hoverRawRect_.reset();
    hoverTransition_.stop(true);
    hoverStack_ = {};
    if (!enabled) probeHoverElement(cursor_);
    refreshAllOverlays();
    return true;
}

void CaptureSession::addPolygonVertex(contracts::PixelPoint point) {
    if (!active_ || !polygonMode_ || selection_ || isModalOpen()) return;
    const auto bounds = virtualBounds();
    point.x = std::clamp(point.x, bounds.x, bounds.right() - 1);
    point.y = std::clamp(point.y, bounds.y, bounds.bottom() - 1);
    cursor_ = point;
    if (polygonVertices_.size() >= 3 && QLineF(polygonVertices_.front(), asPoint(point)).length() <= closeRadius) {
        finishPolygon();
        return;
    }
    if (polygonVertices_.empty() || polygonVertices_.back() != asPoint(point)) polygonVertices_.push_back(asPoint(point));
    refreshAllOverlays();
}

bool CaptureSession::finishPolygon() {
    if (!active_ || !polygonMode_ || selection_ || isModalOpen() || polygonVertices_.size() < 3) return false;
    const auto path = roundedPath(polygonVertices_, settings_.capture_polygon_corner_radius);
    const auto box = path.boundingRect().toAlignedRect();
    if (box.width() < 2 || box.height() < 2 || path.simplified().isEmpty()) return false;
    polygonClip_ = path.translated(-box.x(), -box.y());
    polygonVertices_.clear();
    lockedAspectRatio_.reset();
    setSelection(contracts::PixelRect{box.x(), box.y(), box.width(), box.height()});
    return true;
}

QPainterPath CaptureSession::polygonPath() const {
    if (selection_ && !polygonClip_.isEmpty()) return polygonClip_.translated(selection_->x, selection_->y);
    return {};
}

void CaptureSession::paintPolygonDraft(QPainter& painter, const QColor& color) const {
    if (!polygonMode_ || selection_ || polygonVertices_.empty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 2));
    QPainterPath draft(polygonVertices_.front());
    for (const auto& vertex : polygonVertices_) draft.lineTo(vertex);
    draft.lineTo(asPoint(cursor_));
    painter.drawPath(draft);
    painter.setBrush(color);
    painter.setPen(Qt::NoPen);
    for (const auto& vertex : polygonVertices_) painter.drawEllipse(vertex, 3, 3);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 2));
    painter.drawEllipse(polygonVertices_.front(), 6, 6);
    painter.restore();
}

contracts::ImageBuffer CaptureSession::applyPolygonMask(contracts::ImageBuffer image) const {
    if (polygonClip_.isEmpty() || image.empty()) return image;
    const QImage source(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    QImage clipped(source.size(), QImage::Format_RGBA8888);
    clipped.fill(Qt::transparent);
    QPainter painter(&clipped);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QBrush(source));
    painter.drawPath(polygonClip_);
    painter.end();
    for (int y = 0; y < image.height(); ++y) {
        std::memcpy(image.rowPtr(y), clipped.constScanLine(y), std::size_t(image.width()) * 4);
    }
    return image;
}

bool CaptureSession::handlePolygonKey(int key) {
    if (key == Qt::Key_G && !selection_) return setPolygonMode(!polygonMode_);
    if (!polygonMode_ || selection_) return false;
    if (key == Qt::Key_Return || key == Qt::Key_Enter) { finishPolygon(); return true; }
    if (polygonVertices_.empty()) return false;
    if (key == Qt::Key_Backspace) polygonVertices_.pop_back();
    else if (key == Qt::Key_Escape) polygonVertices_.clear();
    else return false;
    refreshAllOverlays();
    return true;
}

}  // namespace swooframe::ui
