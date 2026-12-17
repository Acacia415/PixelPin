#include "ui/pin/pin_thumbnail_collapse.hpp"

#include <algorithm>
#include <cmath>

#include "ui/pin/pin_window.hpp"

namespace swooframe::ui {

PinThumbnailCollapseResult computePinThumbnailCollapse(
    const QSize& sourceImageSize,
    double dpr,
    double currentZoom,
    const QRectF& currentGlobalContentRect,
    std::optional<QPointF> anchorGlobal,
    int thumbnailLogicalSize,
    int shadowMargin) noexcept {
    PinThumbnailCollapseResult out;
    const double safeDpr = std::max(0.1, dpr);
    const int imgW = std::max(1, sourceImageSize.width());
    const int imgH = std::max(1, sourceImageSize.height());
    const int targetSide = std::max(1, thumbnailLogicalSize);
    const double safeZoom = std::max(currentZoom, targetSide * safeDpr / std::min(imgW, imgH));
    out.logicalContentSize = QSize(targetSide, targetSide);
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

    const int winX = static_cast<int>(std::nearbyint(anchor.x() - out.logicalContentSize.width() * 0.5)) - shadowMargin;
    const int winY = static_cast<int>(std::nearbyint(anchor.y() - out.logicalContentSize.height() * 0.5)) - shadowMargin;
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
    const double safeDpr = std::max(0.1, dpr);
    const int imgW = std::max(1, sourceImageSize.width());
    const int imgH = std::max(1, sourceImageSize.height());

    const double fullLogicalW = std::max(1.0, std::nearbyint(imgW * restoredZoom / safeDpr));
    const double fullLogicalH = std::max(1.0, std::nearbyint(imgH * restoredZoom / safeDpr));

    const QPointF cropCenter = sourceCropRect.isEmpty()
        ? QPointF(imgW * 0.5, imgH * 0.5)
        : sourceCropRect.center();
    const double relX = std::clamp(cropCenter.x() / imgW, 0.0, 1.0);
    const double relY = std::clamp(cropCenter.y() / imgH, 0.0, 1.0);

    const QPointF thumbCenter = thumbnailGlobalContentRect.center();
    const int winX = static_cast<int>(std::nearbyint(thumbCenter.x() - relX * fullLogicalW)) - shadowMargin;
    const int winY = static_cast<int>(std::nearbyint(thumbCenter.y() - relY * fullLogicalH)) - shadowMargin;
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

PinThumbnailCollapseResult scalePinThumbnail(
    const QRectF& crop, const QRectF& localContent, const QPoint& windowPos, const QPointF& anchor,
    const QSize& sourceImageSize, double zoom, double dpr, bool contentOnly) noexcept {
    const double rx = std::clamp((anchor.x() - localContent.left()) / localContent.width(), 0.0, 1.0);
    const double ry = std::clamp((anchor.y() - localContent.top()) / localContent.height(), 0.0, 1.0);
    if (contentOnly) {
        const double imgW = std::max(1, sourceImageSize.width());
        const double imgH = std::max(1, sourceImageSize.height());
        const double newZoom = std::max({zoom, localContent.width() * dpr / imgW,
                                             localContent.height() * dpr / imgH});
        const double w = std::min(imgW, localContent.width() * dpr / newZoom);
        const double h = std::min(imgH, localContent.height() * dpr / newZoom);
        const double x = std::clamp(crop.left() + rx * (crop.width() - w), 0.0, imgW - w);
        const double y = std::clamp(crop.top() + ry * (crop.height() - h), 0.0, imgH - h);
        return {newZoom, QRectF(x, y, w, h), localContent.size().toSize(), windowPos};
    }
    const QSize size(int(std::max(1.0, std::nearbyint(crop.width() * zoom / dpr))),
                     int(std::max(1.0, std::nearbyint(crop.height() * zoom / dpr))));
    const QPointF newAnchor = localContent.topLeft() + QPointF(rx * size.width(), ry * size.height());
    return {zoom, crop, size, (QPointF(windowPos) + anchor - newAnchor).toPoint()};
}

void PinWindow::applyThumbnailGeometry(const PinThumbnailCollapseResult& geometry) {
    if (!settings_.pin_text_selectable_in_thumbnail) ocrLayer_.clearSelection();
    viewport_.zoom = geometry.thumbnailZoom;
    thumbnail_.sourceCropRect = geometry.sourceCropRect;
    thumbnail_.logicalContentSize = geometry.logicalContentSize;
    thumbnail_.movedWhileCollapsed |= geometry.windowPos != pos();
    setGeometry(QRect(geometry.windowPos, geometry.logicalContentSize.grownBy(
        QMargins(kShadowMargin, kShadowMargin, kShadowMargin, kShadowMargin))));
}

bool PinWindow::setThumbnailRegionFromLocalRect(const QRectF& localRect) {
    if (viewport_.locked && (settings_.pin_lock_type & 1)) return false;
    const QRectF clipped = localRect.normalized().intersected(QRectF(contentRect()));
    if (clipped.width() < 4.0 || clipped.height() < 4.0) return false;
    const auto from = mapLocalToSource(clipped.topLeft(), true);
    const auto to = mapLocalToSource(clipped.bottomRight(), true);
    if (!from || !to) return false;
    const QRectF crop(*from, *to);
    const QSize size(std::max(24, qRound(clipped.width())), std::max(24, qRound(clipped.height())));
    const QPoint position = pos() + clipped.topLeft().toPoint() - QPoint(kShadowMargin, kShadowMargin);
    if (!thumbnail_.collapsed) {
        thumbnail_.savedNormalZoom = viewport_.zoom;
        thumbnail_.savedNormalPos = pos();
    }
    if (markup_->isToolbarVisible()) markup_->setToolbarVisible(false);
    thumbnail_.collapsed = true;
    thumbnail_.movedWhileCollapsed = true;
    applyThumbnailGeometry({std::max(0.05, size.width() * dpr_ / std::max(1.0, crop.width())), crop, size, position});
    syncAuxiliaryBars();
    update();
    emit stateChanged();
    return true;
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
        applyThumbnailGeometry(res);
        thumbnail_.movedWhileCollapsed = false;
        ensureDisplayed();
    } else {
        const QRectF thumbGlobal(globalContentRect());
        const QRectF crop = thumbnail_.sourceCropRect;
        const double restoredZoom = thumbnail_.savedNormalZoom;
        const bool wasMoved = thumbnail_.movedWhileCollapsed;
        const QPoint savedPos = thumbnail_.savedNormalPos;
        thumbnail_.collapsed = false;
        viewport_.zoom = restoredZoom;
        const int cw = int(std::max(1.0, std::nearbyint(transformedImage_.width() * restoredZoom / dpr_)));
        const int ch = int(std::max(1.0, std::nearbyint(transformedImage_.height() * restoredZoom / dpr_)));
        resize(cw + kShadowMargin * 2, ch + kShadowMargin * 2);
        move(wasMoved ? computePinRestoreFromThumbnailPos(
                 transformedImage_.size(), dpr_, restoredZoom, thumbGlobal, crop, kShadowMargin)
                      : savedPos);
        if (wasMoved) ensureDisplayed();
    }
    syncAuxiliaryBars();
    update();
    emit stateChanged();
}

}  // namespace swooframe::ui
