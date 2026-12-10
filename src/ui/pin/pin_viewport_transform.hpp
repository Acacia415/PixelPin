#pragma once

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QWidget>

class QLabel;
class QPushButton;
class QSlider;

namespace pixelpin::ui {

class PinWindow;

struct PinViewportState {
    double zoom = 1.0;
    int opacityPercent = 100;
    int rotationDeg = 0;  // 0, 90, 180, 270
    bool flipHorizontal = false;
    bool flipVertical = false;
    double borderRadius = 6.0;
    bool topmost = true;
    bool locked = false;
    bool clickThrough = false;
    double shadowEntrance = 1.0;
};

[[nodiscard]] QImage applyViewportImageTransform(
    const QImage& base,
    int rotationDeg,
    bool flipHorizontal,
    bool flipVertical);

[[nodiscard]] double computeNextWheelZoom(
    double currentZoom,
    int wheelDelta,
    int stepPercent = 10,
    int fineStepPercent = 1,
    bool fineMode = false) noexcept;

[[nodiscard]] QRect computeZoomedPinGeometry(
    const QRect& currentFrame,
    const QPointF& anchorLocal,
    double oldZoom,
    double newZoom,
    const QSize& transformedImageSize,
    double dpr,
    int margin) noexcept;

[[nodiscard]] QPoint placePinAuxiliaryBar(
    const QRect& pinGlobalContentRect,
    const QSize& barSize,
    const QRect& screenAvailableGeometry,
    int gap = 8) noexcept;

class PinPenetrationBar final : public QWidget {
    Q_OBJECT

public:
    explicit PinPenetrationBar(PinWindow* ownerPin);

    void syncFromPin();
    [[nodiscard]] QSlider* opacitySlider() const noexcept { return slider_; }
    [[nodiscard]] QPushButton* exitButton() const noexcept { return exitButton_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    PinWindow* pin_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* percentLabel_ = nullptr;
    QPushButton* exitButton_ = nullptr;
    bool dragging_ = false;
    QPoint dragLastGlobal_;
};

class PinToastBadge final : public QWidget {
    Q_OBJECT

public:
    explicit PinToastBadge(QWidget* parent = nullptr);

    void showToast(const QString& text, int durationMs = 1300);
    [[nodiscard]] const QString& currentText() const noexcept { return text_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString text_;
    QTimer hideTimer_;
};

}  // namespace pixelpin::ui
