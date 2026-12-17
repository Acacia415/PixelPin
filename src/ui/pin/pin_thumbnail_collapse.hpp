#pragma once

#include <optional>

#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSize>

namespace swooframe::ui {

inline constexpr int kDefaultPinThumbnailLogicalSize = 60;

struct PinThumbnailCollapseResult {
    double thumbnailZoom = 1.0;
    QRectF sourceCropRect;
    QSize logicalContentSize;
    QPoint windowPos;
};

struct PinThumbnailState {
    bool collapsed = false;
    bool movedWhileCollapsed = false;
    double savedNormalZoom = 1.0;
    QPoint savedNormalPos;
    QRectF sourceCropRect;
    QSize logicalContentSize{kDefaultPinThumbnailLogicalSize, kDefaultPinThumbnailLogicalSize};
};

[[nodiscard]] PinThumbnailCollapseResult computePinThumbnailCollapse(
    const QSize& sourceImageSize,
    double dpr,
    double currentZoom,
    const QRectF& currentGlobalContentRect,
    std::optional<QPointF> anchorGlobal = std::nullopt,
    int thumbnailLogicalSize = kDefaultPinThumbnailLogicalSize,
    int shadowMargin = 14) noexcept;

[[nodiscard]] QPoint computePinRestoreFromThumbnailPos(
    const QSize& sourceImageSize,
    double dpr,
    double restoredZoom,
    const QRectF& thumbnailGlobalContentRect,
    const QRectF& sourceCropRect,
    int shadowMargin = 14) noexcept;

[[nodiscard]] QRectF panThumbnailSourceCrop(
    const QRectF& currentCrop,
    const QPointF& sourceDelta,
    const QSize& sourceImageSize) noexcept;

[[nodiscard]] PinThumbnailCollapseResult scalePinThumbnail(
    const QRectF& crop, const QRectF& localContent, const QPoint& windowPos, const QPointF& anchor,
    const QSize& sourceImageSize, double zoom, double dpr, bool contentOnly) noexcept;

}  // namespace swooframe::ui
