#include "ui/workflows/image_edit_window.hpp"

#include <algorithm>
#include <cmath>

#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QWheelEvent>

namespace swooframe::ui {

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
    setSelectionRange(startCoord, endCoord);
}

void StripEditCanvas::setSelectionRange(double start, double end) {
    const QSizeF logical = logicalImageSize();
    const bool horizontal = mode_ == StripDeleteMode::Horizontal;
    const double extent = horizontal ? logical.height() : logical.width();
    const double first = std::clamp(std::min(start, end), 0.0, extent);
    const double last = std::clamp(std::max(start, end), 0.0, extent);
    const double length = last - first;
    if (length < 2.0 || length >= extent - 1.0) {
        clearSelection();
        return;
    }
    selectionImgRect_ = horizontal ? QRectF(0, first, logical.width(), length)
                                   : QRectF(first, 0, length, logical.height());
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

QSizeF StripEditCanvas::logicalImageSize() const noexcept {
    return QSizeF(image_.size()) / std::max(1.0, image_.devicePixelRatio());
}

QRectF StripEditCanvas::imageTargetRect() const noexcept {
    const QSizeF logical = logicalImageSize() * zoom_;
    const double dw = logical.width();
    const double dh = logical.height();
    const double ox = std::max(16.0, (width() - dw) * 0.5);
    const double oy = std::max(16.0, (height() - dh) * 0.5);
    return QRectF(ox, oy, dw, dh);
}

QPointF StripEditCanvas::mapWidgetToImage(const QPointF& localPos) const noexcept {
    const QRectF dst = imageTargetRect();
    if (dst.isEmpty()) return {};
    const QSizeF logical = logicalImageSize();
    const double ix = std::clamp((localPos.x() - dst.left()) / zoom_, 0.0, logical.width());
    const double iy = std::clamp((localPos.y() - dst.top()) / zoom_, 0.0, logical.height());
    return QPointF(ix, iy);
}

void StripEditCanvas::syncCanvasDimensions() {
    constexpr int kPad = 32;
    const QSizeF logical = logicalImageSize() * zoom_;
    const int w = std::max(200, qRound(logical.width()) + kPad * 2);
    const int h = std::max(160, qRound(logical.height()) + kPad * 2);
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
    const int bw = cropButton_->width();
    const int bh = cropButton_->height();
    const bool horizontal = mode_ == StripDeleteMode::Horizontal;
    const int bx = horizontal ? std::min(width() - bw - 8, static_cast<int>(bandWidget.right()) - bw - 8)
                              : static_cast<int>(bandWidget.center().x() - bw * 0.5);
    const int by = horizontal ? static_cast<int>(bandWidget.center().y() - bh * 0.5)
                              : std::min(height() - bh - 8, static_cast<int>(bandWidget.bottom()) - bh - 8);
    cropButton_->move(std::max(8, bx), std::max(8, by));
    cropButton_->show();
    cropButton_->raise();
}

void StripEditCanvas::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.fillRect(rect(), QColor(QStringLiteral("#f2f3f5")));
    const QRectF dst = imageTargetRect();
    p.setPen(QPen(QColor(QStringLiteral("#dcdfe6")), 1.0));
    p.setBrush(Qt::white);
    p.drawRect(dst.adjusted(-0.5, -0.5, 0.5, 0.5));
    p.drawImage(dst, image_);

    if (selectionImgRect_.has_value()) {
        const QRectF bandWidget(
            dst.left() + selectionImgRect_->left() * zoom_,
            dst.top() + selectionImgRect_->top() * zoom_,
            selectionImgRect_->width() * zoom_,
            selectionImgRect_->height() * zoom_);
        p.fillRect(bandWidget, QColor(239, 68, 68, 72));
        p.setPen(QPen(QColor(QStringLiteral("#ef4444")), 1.6, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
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
    } else if (event->button() == Qt::RightButton && selectionImgRect_) {
        clearSelection();
        event->accept();
    }
}

void StripEditCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) return;
    const QPointF cur = mapWidgetToImage(event->position());
    const QSizeF logical = logicalImageSize();
    if (mode_ == StripDeleteMode::Horizontal)
        selectionImgRect_ = QRectF(0, std::min(dragStartImg_.y(), cur.y()), logical.width(),
                                   std::max(1.0, std::abs(cur.y() - dragStartImg_.y())));
    else
        selectionImgRect_ = QRectF(std::min(dragStartImg_.x(), cur.x()), 0,
                                   std::max(1.0, std::abs(cur.x() - dragStartImg_.x())), logical.height());
    update();
    event->accept();
}

void StripEditCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && dragging_) {
        dragging_ = false;
        if (selectionImgRect_) {
            const auto band = *selectionImgRect_;
            if (mode_ == StripDeleteMode::Horizontal) setSelectionRange(band.top(), band.bottom());
            else setSelectionRange(band.left(), band.right());
        }
        event->accept();
    }
}

void StripEditCanvas::wheelEvent(QWheelEvent* event) {
    if (event->modifiers().testFlag(Qt::ControlModifier) && event->angleDelta().y() != 0) {
        emit zoomStepRequested(event->angleDelta().y());
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

}  // namespace swooframe::ui
