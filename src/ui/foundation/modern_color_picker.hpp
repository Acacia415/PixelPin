#pragma once

#include <array>
#include <functional>
#include <memory>

#include <QColor>
#include <QPoint>

#include "ui/foundation/color_picker_controls.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QComboBox;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTimer;
class QWindow;

namespace swooframe::ui {

class ModernColorPickerDialog final : public GlassDialog {
    Q_OBJECT

public:
    using ScreenSampler = std::function<QColor(const QPoint&)>;

    explicit ModernColorPickerDialog(
        const QColor& initialColor,
        QWidget* parent = nullptr,
        const QString& effect = QStringLiteral("liquid"),
        ScreenSampler sampler = {},
        const contracts::ISettingsStore* settingsStore = nullptr);
    ~ModernColorPickerDialog() override;

    [[nodiscard]] QColor currentColor() const noexcept { return state_.color(); }
    [[nodiscard]] QColor selectedColor() const noexcept { return currentColor(); }
    void setColor(const QColor& color);

    [[nodiscard]] ColorFormatMode colorFormatMode() const noexcept { return formatMode_; }
    void setColorFormatMode(ColorFormatMode mode);

    [[nodiscard]] bool isPickingScreenColor() const noexcept { return picking_; }
    void startScreenPick();
    void finishScreenPick(bool cancel = false);

    [[nodiscard]] ColorPlaneWidget* planeWidget() const noexcept { return plane_; }
    [[nodiscard]] ColorSliderBar* hueSlider() const noexcept { return hueBar_; }
    [[nodiscard]] ColorSliderBar* opacitySlider() const noexcept { return alphaBar_; }
    [[nodiscard]] QPushButton* pickButton() const noexcept { return pickButton_; }
    [[nodiscard]] QPushButton* confirmButton() const noexcept { return confirmButton_; }
    [[nodiscard]] QPushButton* cancelButton() const noexcept { return cancelButton_; }
    [[nodiscard]] QLineEdit* hexEdit() const noexcept { return hexEdit_; }
    [[nodiscard]] const std::array<QSpinBox*, 3>& channelSpins() const noexcept { return channelSpins_; }
    [[nodiscard]] QSpinBox* opacitySpin() const noexcept { return opacitySpin_; }
    [[nodiscard]] QWindow* pickHelperWindow() const noexcept { return pickWindow_.get(); }

signals:
    void currentColorChanged(const QColor& color);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void done(int result) override;

private:
    void refreshControls();
    bool sampleAtGlobalPoint(const QPoint& point);
    void syncPickHelperWindow(const QPoint& cursorPoint);
    void hidePickHelperWindow(bool destroyHandle);

    ColorPickerState state_;
    QColor lastEmitted_;
    QColor prePickColor_;
    QPoint lastCursorPos_{-999999, -999999};
    ScreenSampler sampler_;
    ColorFormatMode formatMode_ = ColorFormatMode::Hex;
    const contracts::ISettingsStore* settingsStore_ = nullptr;
    bool picking_ = false;

    std::unique_ptr<QWindow> pickWindow_;
    QTimer* pickTimer_ = nullptr;
    ColorPlaneWidget* plane_ = nullptr;
    ColorSliderBar* hueBar_ = nullptr;
    ColorSliderBar* alphaBar_ = nullptr;
    QPushButton* pickButton_ = nullptr;
    QComboBox* formatCombo_ = nullptr;
    QLineEdit* hexEdit_ = nullptr;
    std::array<QSpinBox*, 3> channelSpins_{nullptr, nullptr, nullptr};
    QSpinBox* opacitySpin_ = nullptr;
    QPushButton* confirmButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
};

}  // namespace swooframe::ui
