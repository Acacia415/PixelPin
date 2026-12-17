#pragma once

#include <optional>
#include <span>

#include <QAbstractButton>
#include <QDialog>
#include <QFont>
#include <QFontMetricsF>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QWidget>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/overlay/capture_presets.hpp"

class QMenu;
class QPainter;
class QPushButton;
class QRadioButton;
class QSpinBox;

namespace swooframe::ui {

struct MeasurementOptions {
    QString unit = QStringLiteral("px");
    bool showPosition = true;
    bool showUnit = true;

    [[nodiscard]] static MeasurementOptions fromSettings(const contracts::SettingsData& settings);
    bool operator==(const MeasurementOptions&) const = default;
};

[[nodiscard]] double computeMeasurementScale(
    const contracts::PixelRect& rect,
    std::span<const contracts::DisplayGeometry> displays) noexcept;

[[nodiscard]] QString formatMeasurementText(
    const contracts::PixelRect& rect,
    const MeasurementOptions& options,
    std::span<const contracts::DisplayGeometry> displays = {});

[[nodiscard]] QRectF computeSelectionInfoPillGeometry(
    const contracts::PixelRect& selection,
    const contracts::DisplayGeometry& screenDisplay,
    const QSize& screenLogicalSize,
    const QString& text,
    const QFontMetricsF& fontMetrics);

void paintSelectionInfoPill(
    QPainter& painter,
    const QRectF& pillRect,
    const QString& text,
    const QFont& font);

class ToggleSwitchWidget final : public QAbstractButton {
    Q_OBJECT

public:
    explicit ToggleSwitchWidget(const QString& accessibleLabel, bool checked = false, QWidget* parent = nullptr,
                                bool compact = false);
    [[nodiscard]] QSize sizeHint() const override { return QSize(compact_ ? 32 : 38, 20); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    const bool compact_;
};

class InformationOptionsPanel final : public QWidget {
    Q_OBJECT

public:
    explicit InformationOptionsPanel(const MeasurementOptions& initial, QWidget* parent = nullptr);

    void setOptions(const MeasurementOptions& options);
    [[nodiscard]] const MeasurementOptions& options() const noexcept { return options_; }

    [[nodiscard]] QRadioButton* pxRadio() const noexcept { return pxButton_; }
    [[nodiscard]] QRadioButton* dpRadio() const noexcept { return dpButton_; }
    [[nodiscard]] ToggleSwitchWidget* positionSwitch() const noexcept { return positionSwitch_; }
    [[nodiscard]] ToggleSwitchWidget* unitSwitch() const noexcept { return unitSwitch_; }

signals:
    void optionsChanged(const MeasurementOptions& updated);
    void cancelCaptureRequested();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    void applyChange(const MeasurementOptions& candidate);

    MeasurementOptions options_;
    QWidget* unitSection_ = nullptr;
    QRadioButton* pxButton_ = nullptr;
    QRadioButton* dpButton_ = nullptr;
    ToggleSwitchWidget* positionSwitch_ = nullptr;
    ToggleSwitchWidget* unitSwitch_ = nullptr;
};

class SelectionCoordinateDialog final : public QDialog {
    Q_OBJECT

public:
    explicit SelectionCoordinateDialog(
        const contracts::PixelRect& initialSelection,
        const contracts::PixelRect& desktopBounds,
        QWidget* parent = nullptr,
        std::optional<double> lockedAspectRatio = std::nullopt,
        std::optional<contracts::PixelRect> lastSelection = std::nullopt,
        const contracts::ISettingsStore* settingsStore = nullptr);

    [[nodiscard]] contracts::PixelRect requestedRect() const;
    [[nodiscard]] std::optional<double> lockedAspectRatio() const;
    bool applyLastSelection();
    void swapDimensions();

    [[nodiscard]] ToggleSwitchWidget* sizeEnabledSwitch() const noexcept { return sizeEnabled_; }
    [[nodiscard]] ToggleSwitchWidget* positionEnabledSwitch() const noexcept { return positionEnabled_; }
    [[nodiscard]] ToggleSwitchWidget* lockRatioSwitch() const noexcept { return lockRatio_; }
    [[nodiscard]] QSpinBox* widthInput() const noexcept { return widthInput_; }
    [[nodiscard]] QSpinBox* heightInput() const noexcept { return heightInput_; }
    [[nodiscard]] QSpinBox* xInput() const noexcept { return xInput_; }
    [[nodiscard]] QSpinBox* yInput() const noexcept { return yInput_; }
    [[nodiscard]] QPushButton* swapButton() const noexcept { return swapButton_; }
    [[nodiscard]] QPushButton* applyButton() const noexcept { return applyButton_; }

signals:
    void cancelCaptureRequested();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void adjustLockedRatio(bool changedWidth, int newValue);
    void resetPresetLabel();
    void openPresetMenu();
    void applyPreset(const CapturePreset& preset);
    void promptAddPreset();
    void openManagePresets();
    void showPresetNotice(const QString& message);
    static QSpinBox* makeSpinBox(const QString& name, int minVal, int maxVal, int initialVal, QWidget* parent);

    contracts::PixelRect original_;
    contracts::PixelRect bounds_;
    std::optional<contracts::PixelRect> lastSelection_;
    CapturePresetStore presetStore_;
    double ratioW_ = 1.0;
    double ratioH_ = 1.0;
    bool updating_ = false;

    ToggleSwitchWidget* sizeEnabled_ = nullptr;
    ToggleSwitchWidget* lockRatio_ = nullptr;
    ToggleSwitchWidget* positionEnabled_ = nullptr;
    QWidget* sizeFields_ = nullptr;
    QWidget* positionFields_ = nullptr;
    QSpinBox* widthInput_ = nullptr;
    QSpinBox* heightInput_ = nullptr;
    QSpinBox* xInput_ = nullptr;
    QSpinBox* yInput_ = nullptr;
    QPushButton* swapButton_ = nullptr;
    QPushButton* presetButton_ = nullptr;
    QMenu* presetMenu_ = nullptr;
    QPushButton* applyButton_ = nullptr;
};

}  // namespace swooframe::ui
