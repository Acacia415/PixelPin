#include "save_image_preview.hpp"

#include <QPainter>

namespace pixelpin::ui {

SaveImagePreview::SaveImagePreview(QWidget* parent) : QWidget(parent) {
    setMinimumSize(170, 160);
}

void SaveImagePreview::setImage(const QImage& image, QSize exportSize) {
    image_ = image;
    exportSize_ = exportSize.isEmpty() ? image.size() : exportSize;
    update();
}

void SaveImagePreview::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#e7eef8")));
    painter.drawRoundedRect(QRectF(rect()), 12, 12);
    if (image_.isNull()) return;
    const QRect area = rect().adjusted(14, 14, -14, -14);
    const QSize scaled = exportSize_.scaled(area.size(), Qt::KeepAspectRatio);
    const QRectF target(area.center().x() - scaled.width() * 0.5, area.center().y() - scaled.height() * 0.5,
                        scaled.width(), scaled.height());
    painter.fillRect(target, Qt::white);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(target, image_, QRectF(image_.rect()));
}

}  // namespace pixelpin::ui
