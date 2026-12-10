#include "ui/workflows/image_edit_window.hpp"

#include <algorithm>
#include <cmath>

#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QWheelEvent>

namespace pixelpin::ui {

QImage applyImageStripDelete(
    const QImage& source,
    const QRectF& selectionInImage,
    StripDeleteMode mode) {
    if (source.isNull()) return source;
    const QImage rgba = source.convertToFormat(QImage::Format_RGBA8888);

    if (mode == StripDeleteMode::Horizontal) {
        const int y0 = std::clamp(static_cast<int>(std::floor(selectionInImage.top())), 0, rgba.height());
        const int y1 = std::clamp(static_cast<int>(std::ceil(selectionInImage.bottom())), 0, rgba.height());
        const int cutH = y1 - y0;
        if (cutH <= 0 || cutH >= rgba.height()) return rgba;

        QImage out(rgba.width(), rgba.height() - cutH, QImage::Format_RGBA8888);
        QPainter p(&out);
        if (y0 > 0) p.drawImage(0, 0, rgba, 0, 0, rgba.width(), y0);
        if (y1 < rgba.height()) p.drawImage(0, y0, rgba, 0, y1, rgba.width(), rgba.height() - y1);
        return out;
    }

    const int x0 = std::clamp(static_cast<int>(std::floor(selectionInImage.left())), 0, rgba.width());
    const int x1 = std::clamp(static_cast<int>(std::ceil(selectionInImage.right())), 0, rgba.width());
    const int cutW = x1 - x0;
    if (cutW <= 0 || cutW >= rgba.width()) return rgba;

    QImage out(rgba.width() - cutW, rgba.height(), QImage::Format_RGBA8888);
    QPainter p(&out);
    if (x0 > 0) p.drawImage(0, 0, rgba, 0, 0, x0, rgba.height());
    if (x1 < rgba.width()) p.drawImage(x0, 0, rgba, x1, 0, rgba.width() - x1, rgba.height());
    return out;
}

QImage applyImageResize(
    const QImage& source,
    int targetWidth,
    int targetHeight,
    bool smooth) {
    if (source.isNull()) return source;
    const int w = std::clamp(targetWidth, 1, 16384);
    const int h = std::clamp(targetHeight, 1, 16384);
    return source.scaled(w, h, Qt::IgnoreAspectRatio,
                         smooth ? Qt::SmoothTransformation : Qt::FastTransformation)
        .convertToFormat(QImage::Format_RGBA8888);
}

QImage applyImagePadding(
    const QImage& source,
    const QMargins& margins,
    const QColor& fillColor) {
    if (source.isNull()) return source;
    const int left = std::max(0, margins.left());
    const int top = std::max(0, margins.top());
    const int right = std::max(0, margins.right());
    const int bottom = std::max(0, margins.bottom());
    if (left == 0 && top == 0 && right == 0 && bottom == 0) return source;

    QImage out(source.width() + left + right, source.height() + top + bottom, QImage::Format_RGBA8888);
    out.fill(fillColor.isValid() ? fillColor : Qt::white);
    QPainter p(&out);
    p.drawImage(left, top, source);
    return out;
}

StripEditCanvas::StripEditCanvas(const QImage& image, QWidget* parent)
    : QWidget(parent),
      image_(image.isNull() ? QImage(160, 120, QImage::Format_RGBA8888) : image.convertToFormat(QImage::Format_RGBA8888)) {
    if (image.isNull()) image_.fill(Qt::white);
    setObjectName(QStringLiteral("imageEditBodyWidget"));
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);

    cropButton_ = new QPushButton(QStringLiteral("裁切"), this);
    cropButton_->setObjectName(QStringLiteral("stripDeleteCropButton"));
    cropButton_->setFocusPolicy(Qt::NoFocus);
    cropButton_->setCursor(Qt::PointingHandCursor);
    cropButton_->setStyleSheet(QStringLiteral(
        "QPushButton#stripDeleteCropButton {"
        " background: #ef4444; color: #ffffff; border: none; border-radius: 5px;"
        " padding: 4px 12px; font-weight: 600; font-size: 12px;"
        "}"
        "QPushButton#stripDeleteCropButton:hover { background: #dc2626; }"));
    cropButton_->hide();
    connect(cropButton_, &QPushButton::clicked, this, &StripEditCanvas::triggerStripCrop);
    syncCanvasDimensions();
}

void StripEditCanvas::setImage(const QImage& image) {
    if (image.isNull()) return;
    image_ = image.convertToFormat(QImage::Format_RGBA8888);
    clearSelection();
    syncCanvasDimensions();
}

void StripEditCanvas::setZoom(double zoom) {
    const double clamped = std::clamp(zoom, 0.2, 4.0);
    if (std::abs(clamped - zoom_) > 1e-4) {
        zoom_ = clamped;
        syncCanvasDimensions();
    }
}

void StripEditCanvas::setStripMode(StripDeleteMode mode) {
    if (mode_ != mode) {
        mode_ = mode;
        clearSelection();
    }
}

void StripEditCanvas::setSelectionBand(int startCoord, int endCoord) {
    if (image_.isNull()) return;
    const int lo = std::min(startCoord, endCoord);
    const int hi = std::max(startCoord, endCoord);
    if (mode_ == StripDeleteMode::Horizontal) {
        const int y0 = std::clamp(lo, 0, image_.height());
        const int y1 = std::clamp(hi, 0, image_.height());
        if (y1 - y0 >= 2 && y1 - y0 < image_.height()) {
            selectionImgRect_ = QRectF(0.0, y0, image_.width(), y1 - y0);
        } else {
            selectionImgRect_.reset();
        }
    } else {
        const int x0 = std::clamp(lo, 0, image_.width());
        const int x1 = std::clamp(hi, 0, image_.width());
        if (x1 - x0 >= 2 && x1 - x0 < image_.width()) {
            selectionImgRect_ = QRectF(x0, 0.0, x1 - x0, image_.height());
        } else {
            selectionImgRect_.reset();
        }
    }
    repositionCropButton();
    update();
    emit selectionChanged();
}

void StripEditCanvas::clearSelection() {
    selectionImgRect_.reset();
    dragging_ = false;
    cropButton_->hide();
    update();
    emit selectionChanged();
}

bool StripEditCanvas::triggerStripCrop() {
    if (!selectionImgRect_.has_value() || selectionImgRect_->isEmpty()) return false;
    const QRectF band = *selectionImgRect_;
    emit stripCropRequested(band, mode_);
    return true;
}

QRectF StripEditCanvas::imageTargetRect() const noexcept {
    const double dw = image_.width() * zoom_;
    const double dh = image_.height() * zoom_;
    const double ox = std::max(16.0, (width() - dw) * 0.5);
    const double oy = std::max(16.0, (height() - dh) * 0.5);
    return QRectF(ox, oy, dw, dh);
}

QPointF StripEditCanvas::mapWidgetToImage(const QPointF& localPos) const noexcept {
    const QRectF dst = imageTargetRect();
    if (dst.isEmpty()) return {};
    const double ix = std::clamp((localPos.x() - dst.left()) / zoom_, 0.0, static_cast<double>(image_.width()));
    const double iy = std::clamp((localPos.y() - dst.top()) / zoom_, 0.0, static_cast<double>(image_.height()));
    return QPointF(ix, iy);
}

void StripEditCanvas::syncCanvasDimensions() {
    constexpr int kPad = 32;
    const int w = std::max(240, static_cast<int>(std::lround(image_.width() * zoom_)) + kPad * 2);
    const int h = std::max(180, static_cast<int>(std::lround(image_.height() * zoom_)) + kPad * 2);
    setMinimumSize(w, h);
    resize(w, h);
    repositionCropButton();
    update();
}

void StripEditCanvas::repositionCropButton() {
    if (!selectionImgRect_.has_value() || dragging_) {
        cropButton_->hide();
        return;
    }
    cropButton_->adjustSize();
    const QRectF dst = imageTargetRect();
    const QRectF bandWidget(
        dst.left() + selectionImgRect_->left() * zoom_,
        dst.top() + selectionImgRect_->top() * zoom_,
        selectionImgRect_->width() * zoom_,
        selectionImgRect_->height() * zoom_);
    const int bx = std::clamp(static_cast<int>(std::lround(bandWidget.center().x() - cropButton_->width() * 0.5)),
                              4, std::max(4, width() - cropButton_->width() - 4));
    const int by = std::clamp(static_cast<int>(std::lround(bandWidget.center().y() - cropButton_->height() * 0.5)),
                              4, std::max(4, height() - cropButton_->height() - 4));
    cropButton_->move(bx, by);
    cropButton_->show();
    cropButton_->raise();
}

void StripEditCanvas::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QStringLiteral("#eef2f6")));
    const QRectF dst = imageTargetRect();
    p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 2.0);
    p.drawImage(dst, image_);
    p.setPen(QPen(QColor(148, 163, 184, 180), 1.0));
    p.drawRect(dst);

    if (selectionImgRect_.has_value()) {
        const QRectF bandWidget(
            dst.left() + selectionImgRect_->left() * zoom_,
            dst.top() + selectionImgRect_->top() * zoom_,
            selectionImgRect_->width() * zoom_,
            selectionImgRect_->height() * zoom_);
        p.fillRect(bandWidget, QColor(239, 68, 68, 72));
        p.setPen(QPen(QColor(QStringLiteral("#ef4444")), 1.6, Qt::DashLine));
        p.drawRect(bandWidget);
    }
}

void StripEditCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        dragStartImg_ = mapWidgetToImage(event->position());
        selectionImgRect_.reset();
        cropButton_->hide();
        update();
        event->accept();
    } else if (event->button() == Qt::RightButton) {
        clearSelection();
        event->accept();
    }
}

void StripEditCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) return;
    const QPointF cur = mapWidgetToImage(event->position());
    if (mode_ == StripDeleteMode::Horizontal) {
        setSelectionBand(static_cast<int>(std::lround(dragStartImg_.y())),
                         static_cast<int>(std::lround(cur.y())));
    } else {
        setSelectionBand(static_cast<int>(std::lround(dragStartImg_.x())),
                         static_cast<int>(std::lround(cur.x())));
    }
    event->accept();
}

void StripEditCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && dragging_) {
        dragging_ = false;
        repositionCropButton();
        update();
        event->accept();
    }
}

void StripEditCanvas::wheelEvent(QWheelEvent* event) {
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        emit zoomStepRequested(event->angleDelta().y());
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

}  // namespace pixelpin::ui
