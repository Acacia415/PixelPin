#include "ui/workflows/recorder_hud_window.hpp"

#include <algorithm>

#include <QComboBox>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>

#include "ui/foundation/capture_window_geometry.hpp"

namespace swooframe::ui {

using namespace contracts;

RecorderCameraOverlay::RecorderCameraOverlay(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint |
                      Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus) {
    setObjectName(QStringLiteral("recorderCameraOverlay"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_ShowWithoutActivating);
    hide();
}

void RecorderCameraOverlay::setPreview(std::shared_ptr<const ImageBuffer> frame) {
    if (frame_ == frame) return;
    frame_ = std::move(frame);
    update();
}

void RecorderCameraOverlay::setAppearance(bool mirrored, CameraBorder border) {
    mirror_ = mirrored;
    border_ = border;
    update();
}

void RecorderCameraOverlay::paintEvent(QPaintEvent*) {
    if (!frame_) return;
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF target = QRectF(rect()).adjusted(2, 2, -2, -2);
    const QImage image(frame_->data(), frame_->width(), frame_->height(), frame_->stride(), QImage::Format_RGBA8888);
    const int side = std::min(image.width(), image.height());
    const QRectF source((image.width() - side) / 2, (image.height() - side) / 2, side, side);
    QPainterPath clip;
    clip.addEllipse(target);
    painter.save();
    painter.setClipPath(clip);
    if (mirror_) {
        painter.translate(2 * target.center().x(), 0);
        painter.scale(-1, 1);
    }
    painter.drawImage(target, image, source);
    painter.restore();
    if (border_ != CameraBorder::None) {
        painter.setPen(QPen(QColor(255, 255, 255, 235), 2.5));
        painter.drawEllipse(target);
    }
    if (border_ == CameraBorder::Accent) {
        painter.setPen(QPen(QColor(QStringLiteral("#3388ff")), 1.2));
        painter.drawEllipse(target.adjusted(-1.5, -1.5, 1.5, 1.5));
    }
}

RecordingVisuals RecorderHudWindow::currentVisuals() const {
    const int smallest = std::max(1, std::min(region_.width, region_.height));
    const int diameter = std::min({cameraSizeCombo_->currentData().toInt(), smallest,
                                   std::max(36, int(smallest * 0.42))});
    const PixelRect bounds{std::max(0, region_.width - diameter - 14),
                           std::max(0, region_.height - diameter - 14), diameter, diameter};
    return {keyMouseBtn_->isChecked(), keyMouseBtn_->isChecked(), camPipBtn_->isChecked(), mirrorCamera_,
            bounds, cameraBorder_};
}

void RecorderHudWindow::updateRecordingVisuals() {
    const auto options = currentVisuals();
    recorder_->setRecordingVisuals(options);
    if (region_.isValid()) {
        const auto box = options.cameraBounds;
        const double sx = double(logicalRegion_.width()) / region_.width;
        const double sy = double(logicalRegion_.height()) / region_.height;
        cameraOverlay_->setGeometry(logicalRegion_.x() + qRound(box.x * sx), logicalRegion_.y() + qRound(box.y * sy),
                                    std::max(1, qRound(box.width * sx)), std::max(1, qRound(box.height * sy)));
    }
    cameraOverlay_->setAppearance(mirrorCamera_, cameraBorder_);
}

void RecorderHudWindow::setCameraPreview(bool enabled) {
    if (!enabled) {
        const QSignalBlocker blocker(camPipBtn_);
        camPipBtn_->setChecked(false);
        cameraTimer_.stop();
        cameraOverlay_->hide();
        cameraOverlay_->setPreview({});
    }
    updateRecordingVisuals();
    recorder_->setCameraPreviewEnabled(enabled);
    if (enabled) {
        cameraTimer_.start();
        pollCamera();
    }
}

void RecorderHudWindow::pollCamera() {
    const auto preview = recorder_->cameraPreview();
    if (preview.image) {
        cameraOverlay_->setPreview(preview.image);
        if (isVisible() && !cameraOverlay_->isVisible()) {
            setCaptureExcluded(cameraOverlay_);
            cameraOverlay_->show();
        }
    } else if (preview.state == CameraPreviewState::Unavailable) {
        setCameraPreview(false);
        emit recordingWarning(QStringLiteral("未检测到可用的摄像头设备。"));
    }
}

}  // namespace swooframe::ui
