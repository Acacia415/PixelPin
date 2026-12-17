#pragma once

#include <utility>
#include <vector>

#include <QColor>
#include <QCursor>
#include <QImage>
#include <QPointF>
#include <QRectF>

#include "swooframe/contracts/annotation_types.hpp"
#include "swooframe/contracts/geometry.hpp"

class QPainter;

namespace swooframe::ui {

inline constexpr const char* kSelectionBlueHex = "#3288ff";

struct SelectionMarker {
    QPointF center;
    qreal radius = 5.0;
    qreal ring = 1.5;
    bool isCorner = true;
};

[[nodiscard]] QCursor buildCaptureCrossCursor(qreal dpr = 1.0);

[[nodiscard]] std::pair<QRectF, std::vector<SelectionMarker>> computeSelectionFrameGeometry(
    const QRectF& physicalRect, qreal borderWidth, qreal dpr, int anchorMode, bool confirmed = true);

void paintSelectionFrame(
    QPainter& painter,
    const QRectF& physicalRect,
    qreal borderWidth,
    qreal dpr,
    int anchorMode,
    const QColor& color,
    bool confirmed = true,
    bool drawOutline = true);

void paintCaptureAuxiliaryGuides(
    QPainter& painter,
    const contracts::PixelRect& bounds,
    contracts::PixelPoint cursor,
    const QRectF& selection,
    int auxiliaryMask,
    qreal borderWidth,
    const QColor& color);

void paintAnnotationPrimitive(
    QPainter& painter,
    const contracts::AnnotationPrimitive& item,
    const contracts::PixelRect& selection,
    const QImage& baseImg);

}  // namespace swooframe::ui
