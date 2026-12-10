#include "ui/pin/pin_thumbnail_collapse.hpp"

#include <algorithm>
#include <cmath>

#include "ui/pin/pin_window.hpp"

namespace pixelpin::ui {

PinThumbnailCollapseResult computePinThumbnailCollapse(
    const QSize& sourceImageSize,
    double dpr,
    double currentZoom,
    const QRectF& currentGlobalContentRect,
    std::optional<QPointF> anchorGlobal,
    int thumbnailLogicalSize,
    int shadowMargin) noexcept {
    PinThumbnailCollapseResult out;
    const double safeDpr = std::max(0.5, dpr);
    const double safeZoom = std::max(0.05, currentZoom);
    const int imgW = std::max(1, sourceImageSize.width());
    const int imgH = std::max(1, sourceImageSize.height());
    const int targetSide = std::max(48, thumbnailLogicalSize);

    const int logicalFullW = std::max(1, static_cast<int>(std::lround(imgW * safeZoom / safeDpr)));
    const int logicalFullH = std::max(1, static_cast<int>(std::lround(imgH * safeZoom / safeDpr)));
    const int contentW = std::min(targetSide, logicalFullW);
    const int contentH = std::min(targetSide, logicalFullH);
    out.logicalContentSize = QSize(std::max(24, contentW), std::max(24, contentH));
    out.thumbnailZoom = safeZoom;

    const double cropW = std::min<double>(imgW, out.logicalContentSize.width() * safeDpr / safeZoom);
    const double cropH = std::min<double>(imgH, out.logicalContentSize.height() * safeDpr / safeZoom);

    QPointF anchor = anchorGlobal.value_or(currentGlobalContentRect.center());
    if (!currentGlobalContentRect.isEmpty()) {
        anchor.setX(std::clamp(anchor.x(), currentGlobalContentRect.left(), currentGlobalContentRect.right()));
        anchor.setY(std::clamp(anchor.y(), currentGlobalContentRect.top(), currentGlobalContentRect.bottom()));
    }

    double relX = 0.5;
    double relY = 0.5;
    if (!currentGlobalContentRect.isEmpty()) {
        relX = (anchor.x() - currentGlobalContentRect.left()) / std::max(1.0, currentGlobalContentRect.width());
        relY = (anchor.y() - currentGlobalContentRect.top()) / std::max(1.0, currentGlobalContentRect.height());
    }

    const double srcCenterX = relX * imgW;
    const double srcCenterY = relY * imgH;
    const double cropX = std::clamp(srcCenterX - cropW * 0.5, 0.0, std::max(0.0, imgW - cropW));
    const double cropY = std::clamp(srcCenterY - cropH * 0.5, 0.0, std::max(0.0, imgH - cropH));
    out.sourceCropRect = QRectF(cropX, cropY, std::max(1.0, cropW), std::max(1.0, cropH));

    const int winX = static_cast<int>(std::lround(anchor.x() - out.logicalContentSize.width() * 0.5 - shadowMargin));
    const int winY = static_cast<int>(std::lround(anchor.y() - out.logicalContentSize.height() * 0.5 - shadowMargin));
    out.windowPos = QPoint(winX, winY);
    return out;
}

QPoint computePinRestoreFromThumbnailPos(
    const QSize& sourceImageSize,
    double dpr,
    double restoredZoom,
    const QRectF& thumbnailGlobalContentRect,
    const QRectF& sourceCropRect,
    int shadowMargin) noexcept {
    const double safeDpr = std::max(0.5, dpr);
    const double safeZoom = std::max(0.05, restoredZoom);
    const int imgW = std::max(1, sourceImageSize.width());
    const int imgH = std::max(1, sourceImageSize.height());

    const double fullLogicalW = std::max(1.0, imgW * safeZoom / safeDpr);
    const double fullLogicalH = std::max(1.0, imgH * safeZoom / safeDpr);

    const QPointF cropCenter = sourceCropRect.isEmpty()
        ? QPointF(imgW * 0.5, imgH * 0.5)
        : sourceCropRect.center();
    const double relX = std::clamp(cropCenter.x() / imgW, 0.0, 1.0);
    const double relY = std::clamp(cropCenter.y() / imgH, 0.0, 1.0);

    const QPointF thumbCenter = thumbnailGlobalContentRect.center();
    const int winX = static_cast<int>(std::lround(thumbCenter.x() - relX * fullLogicalW - shadowMargin));
    const int winY = static_cast<int>(std::lround(thumbCenter.y() - relY * fullLogicalH - shadowMargin));
    return QPoint(winX, winY);
}

QRectF panThumbnailSourceCrop(
    const QRectF& currentCrop,
    const QPointF& sourceDelta,
    const QSize& sourceImageSize) noexcept {
    const double maxW = std::max(1, sourceImageSize.width());
    const double maxH = std::max(1, sourceImageSize.height());
    const double w = std::min(maxW, std::max(1.0, currentCrop.width()));
    const double h = std::min(maxH, std::max(1.0, currentCrop.height()));
    const double nx = std::clamp(currentCrop.x() + sourceDelta.x(), 0.0, std::max(0.0, maxW - w));
    const double ny = std::clamp(currentCrop.y() + sourceDelta.y(), 0.0, std::max(0.0, maxH - h));
    return QRectF(nx, ny, w, h);
}

QRectF zoomThumbnailSourceCrop(
    const QRectF& currentCrop,
    int wheelDelta,
    const QSize& sourceImageSize) noexcept {
    if (wheelDelta == 0 || currentCrop.isEmpty()) return currentCrop;
    const double maxW = std::max(1, sourceImageSize.width());
    const double maxH = std::max(1, sourceImageSize.height());
    const double scale = (wheelDelta > 0) ? 0.88 : (1.0 / 0.88);
    const double nw = std::clamp(currentCrop.width() * scale, std::min(16.0, maxW), maxW);
    const double nh = std::clamp(currentCrop.height() * scale, std::min(16.0, maxH), maxH);
    const QPointF c = currentCrop.center();
    const double nx = std::clamp(c.x() - nw * 0.5, 0.0, std::max(0.0, maxW - nw));
    const double ny = std::clamp(c.y() - nh * 0.5, 0.0, std::max(0.0, maxH - nh));
    return QRectF(nx, ny, nw, nh);
}

void PinWindow::setThumbnailCollapsed(bool collapsed, std::optional<QPointF> anchorGlobal) {
    if (thumbnail_.collapsed == collapsed) return;
    if (collapsed) {
        if (markup_->isToolbarVisible()) markup_->setToolbarVisible(false);
        thumbnail_.savedNormalZoom = viewport_.zoom;
        thumbnail_.savedNormalPos = pos();
        thumbnail_.movedWhileCollapsed = false;
        const auto res = computePinThumbnailCollapse(
            transformedImage_.size(), dpr_, viewport_.zoom, QRectF(globalContentRect()),
            anchorGlobal, kDefaultPinThumbnailLogicalSize, kShadowMargin);
        thumbnail_.collapsed = true;
        thumbnail_.sourceCropRect = res.sourceCropRect;
        thumbnail_.logicalContentSize = res.logicalContentSize;
        viewport_.zoom = res.thumbnailZoom;
        setGeometry(QRect(res.windowPos,
                          QSize(res.logicalContentSize.width() + kShadowMargin * 2,
                                res.logicalContentSize.height() + kShadowMargin * 2)));
    } else {
        const QRectF thumbGlobal(globalContentRect());
        const QRectF crop = thumbnail_.sourceCropRect;
        const double restoredZoom = thumbnail_.savedNormalZoom;
        const bool wasMoved = thumbnail_.movedWhileCollapsed;
        const QPoint savedPos = thumbnail_.savedNormalPos;
        thumbnail_.collapsed = false;
        viewport_.zoom = restoredZoom;
        const int cw = std::max(16, static_cast<int>(std::lround(transformedImage_.width() * restoredZoom / dpr_)));
        const int ch = std::max(16, static_cast<int>(std::lround(transformedImage_.height() * restoredZoom / dpr_)));
        resize(cw + kShadowMargin * 2, ch + kShadowMargin * 2);
        move(wasMoved ? computePinRestoreFromThumbnailPos(
                 transformedImage_.size(), dpr_, restoredZoom, thumbGlobal, crop, kShadowMargin)
                      : savedPos);
    }
    syncAuxiliaryBars();
    update();
    emit stateChanged();
}

}  // namespace pixelpin::ui
