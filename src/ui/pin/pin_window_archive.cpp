#include "ui/pin/pin_window.hpp"

#include <QApplication>
#include <QDateTime>
#include <QScreen>
#include <QWindow>

namespace swooframe::ui {
namespace {

QImage imageFromPixels(const contracts::ImageBuffer& pixels) {
    if (pixels.empty()) return {};
    const QImage view(pixels.data(), pixels.width(), pixels.height(), pixels.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

contracts::ImageBuffer imagePixels(const QImage& image) {
    if (image.isNull()) return {};
    const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
    return contracts::ImageBuffer::fromRaw(rgba.constBits(), rgba.width(), rgba.height(), rgba.bytesPerLine());
}

QImage restoredSourceImage(const contracts::ImageBuffer& pixels, const contracts::PinArchiveItem& item, int rotation) {
    auto image = imageFromPixels(pixels);
    if (!item.imageTransformed || image.isNull()) return image;
    image = applyViewportImageTransform(image, -rotation, false, false);
    return applyViewportImageTransform(image, 0, item.flipHorizontal, item.flipVertical);
}

}  // namespace

std::unique_ptr<PinWindow> PinWindow::fromArchiveItem(const contracts::PinArchiveItem& item,
                                                       const contracts::SettingsData& settings) {
    const int rotation = (((item.rotationDeg / 90) % 4) + 4) % 4 * 90;
    auto win = std::make_unique<PinWindow>(restoredSourceImage(item.image, item, rotation), settings);
    if (item.screenBounds.isValid()) {
        const QPoint archivedCenter(item.screenBounds.x + item.screenBounds.width / 2,
                                    item.screenBounds.y + item.screenBounds.height / 2);
        if (auto* screen = QApplication::screenAt(archivedCenter); screen && win->windowHandle()) {
            win->windowHandle()->setScreen(screen);
            win->dpr_ = std::max(0.1, screen->devicePixelRatio());
        }
    }
    if (item.windowPosition && item.devicePixelRatio > 0) win->dpr_ = item.devicePixelRatio;
    win->archiveId_ = QString::fromStdString(item.id);
    win->groupId_ = item.groupId.empty() ? QStringLiteral("default") : QString::fromStdString(item.groupId);
    win->setPinTitle(QString::fromStdString(item.title));
    win->setAlwaysOnTop(item.topmost);
    win->setPinOpacityPercent(item.opacityPercent, false);
    win->viewport_.rotationDeg = rotation;
    win->viewport_.flipHorizontal = item.imageTransformed && item.flipHorizontal;
    win->viewport_.flipVertical = item.imageTransformed && item.flipVertical;
    win->viewport_.locked = item.locked;
    if (item.textSelectable) win->ocr_.selectable = *item.textSelectable;
    win->displayImage_ = restoredSourceImage(item.displayImage, item, rotation);
    win->rebuildTransformedImage();
    win->setZoom(item.scale);

    if (item.thumbnailCollapsed && item.thumbnail) {
        const auto& thumbnail = *item.thumbnail;
        const auto& source = thumbnail.sourceRect;
        const QRectF crop(source[0], source[1], source[2], source[3]);
        const QRectF bounded = crop.intersected(QRectF(win->transformedImage_.rect()));
        if (!bounded.isEmpty()) {
            win->thumbnail_.collapsed = true;
            win->thumbnail_.sourceCropRect = bounded;
            win->thumbnail_.savedNormalZoom = thumbnail.normalScale;
            win->thumbnail_.movedWhileCollapsed = thumbnail.moved || !thumbnail.normalPosition.has_value();
            if (thumbnail.normalPosition) win->thumbnail_.savedNormalPos = QPoint(thumbnail.normalPosition->x, thumbnail.normalPosition->y);
            win->thumbnail_.logicalContentSize = QSize(thumbnail.width, thumbnail.height);
            win->resize(thumbnail.width + 2 * kShadowMargin, thumbnail.height + 2 * kShadowMargin);
        }
    } else if (item.thumbnailCollapsed) {
        win->setThumbnailCollapsed(true);
    }
    if (item.windowPosition) {
        win->move(item.windowPosition->x, item.windowPosition->y);
    } else if (item.screenBounds.isValid()) {
        win->move(item.screenBounds.x - kShadowMargin, item.screenBounds.y - kShadowMargin);
    }
    if (settings.pin_ensure_displayed) win->ensureDisplayed();
    win->userHidden_ = item.hidden;
    win->archiveDirty_ = item.closedAtEpochNs.has_value();
    win->updateStateTooltip();
    return win;
}

contracts::PinArchiveItem PinWindow::toArchiveItem() const {
    contracts::PinArchiveItem item;
    item.id = archiveId_.toStdString();
    item.groupId = groupId_.isEmpty() ? "default" : groupId_.toStdString();
    item.title = pinTitle_.toStdString();
    const QRect bounds = globalContentRect();
    item.screenBounds = {bounds.x(), bounds.y(), bounds.width(), bounds.height()};
    item.windowPosition = contracts::PixelPoint{pos().x(), pos().y()};
    item.scale = viewport_.zoom;
    item.devicePixelRatio = dpr_;
    item.opacityPercent = viewport_.clickThrough
        ? opacityBeforePenetration_.value_or(viewport_.opacityPercent) : viewport_.opacityPercent;
    item.rotationDeg = viewport_.rotationDeg;
    item.imageTransformed = true;
    item.flipHorizontal = viewport_.flipHorizontal;
    item.flipVertical = viewport_.flipVertical;
    item.topmost = viewport_.topmost;
    item.locked = viewport_.locked;
    item.textSelectable = ocr_.selectable;
    item.thumbnailCollapsed = thumbnail_.collapsed;
    if (thumbnail_.collapsed) {
        const QRectF source = thumbnail_.sourceCropRect;
        const auto normal = thumbnail_.savedNormalPos;
        item.thumbnail = contracts::PinArchiveThumbnail{
            {source.x(), source.y(), source.width(), source.height()},
            thumbnail_.logicalContentSize.width(), thumbnail_.logicalContentSize.height(),
            thumbnail_.savedNormalZoom, contracts::PixelPoint{normal.x(), normal.y()}, thumbnail_.movedWhileCollapsed
        };
    }
    item.createdAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    item.hidden = userHidden_;
    const auto source = applyViewportImageTransform(baseImage_, viewport_.rotationDeg, viewport_.flipHorizontal,
                                                    viewport_.flipVertical);
    item.image = imagePixels(source);
    const auto displayed = markup_->composeAnnotatedImage(transformedImage_);
    if (displayed != source) item.displayImage = imagePixels(displayed);
    return item;
}

}  // namespace swooframe::ui
