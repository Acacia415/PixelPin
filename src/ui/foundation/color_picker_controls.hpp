#pragma once

#include <array>

#include <QColor>
#include <QIcon>
#include <QRectF>
#include <QSize>
#include <QWidget>

class QPainter;

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

enum class ColorFormatMode : int {
    Hex = 0,
    Rgb = 1,
    Hsv = 2
};

[[nodiscard]] ColorFormatMode loadColorPickerFormat(const contracts::ISettingsStore* store);
void saveColorPickerFormat(const contracts::ISettingsStore* store, ColorFormatMode mode);
void configureClassicColorPickerStorage(const contracts::ISettingsStore* store);

void paintCheckerboard(QPainter& painter, const QRectF& rect, int cell = 4);

[[nodiscard]] QIcon makeColorSwatchIcon(const QColor& color, QSize size = QSize(16, 16));

class ColorPickerState {
public:
    explicit ColorPickerState(const QColor& initial = QColor(QStringLiteral("#ff3388ff")));

    [[nodiscard]] QColor color() const noexcept;
    [[nodiscard]] double hue() const noexcept { return hue_; }
    [[nodiscard]] double saturation() const noexcept { return saturation_; }
    [[nodiscard]] double value() const noexcept { return value_; }
    [[nodiscard]] int opacity() const noexcept { return opacity_; }

    bool setColor(const QColor& color) noexcept;
    void setSv(double saturation, double value) noexcept;
    void setHue(double hue) noexcept;
    void setOpacity(int opacityPercent) noexcept;
    bool setHex(const QString& hexText) noexcept;
    bool setChannels(ColorFormatMode mode, const std::array<int, 3>& values) noexcept;
    [[nodiscard]] std::array<int, 3> channels(ColorFormatMode mode) const noexcept;

private:
    double hue_ = 0.0;
    double saturation_ = 0.0;
    double value_ = 0.0;
    int opacity_ = 100;
};

class ColorPlaneWidget final : public QWidget {
    Q_OBJECT

public:
    explicit ColorPlaneWidget(const ColorPickerState* state, QWidget* parent = nullptr);
    [[nodiscard]] QSize sizeHint() const override { return QSize(210, 210); }
    [[nodiscard]] QRectF planeRect() const noexcept;

signals:
    void svChanged(double saturation, double value);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    void chooseAt(const QPointF& pos);
    const ColorPickerState* state_ = nullptr;
};

class ColorSliderBar final : public QWidget {
    Q_OBJECT

public:
    explicit ColorSliderBar(const ColorPickerState* state, bool isOpacity = false, QWidget* parent = nullptr);
    [[nodiscard]] QSize sizeHint() const override { return QSize(150, 13); }
    [[nodiscard]] QRectF trackRect() const noexcept;
    [[nodiscard]] double normalizedValue() const noexcept;
    [[nodiscard]] QColor handleFillColor() const noexcept;

signals:
    void valueChanged(double normalized);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void chooseAt(const QPointF& pos);
    const ColorPickerState* state_ = nullptr;
    bool isOpacity_ = false;
};

}  // namespace swooframe::ui
