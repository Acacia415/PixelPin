#pragma once

#include <QImage>
#include <QString>

#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/image_buffer.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;

namespace pixelpin::ui {

[[nodiscard]] QString expandSaveFilenameTemplate(const QString& rawTemplate, const QString& fallbackExt = QStringLiteral("png"));

class OverlaySaveDialog final : public GlassDialog {
    Q_OBJECT

public:
    explicit OverlaySaveDialog(
        const contracts::ImageBuffer& imageBuffer,
        const contracts::SettingsData& settings = {},
        const QString& initialDirectory = {},
        contracts::ISettingsStore* settingsStore = nullptr,
        contracts::IImageCodec* imageCodec = nullptr,
        QWidget* parent = nullptr);

    [[nodiscard]] QString targetFilePath() const;
    [[nodiscard]] const QString& savedFilePath() const noexcept { return savedPath_; }
    [[nodiscard]] QString selectedFormat() const;
    [[nodiscard]] int selectedQuality() const;

    [[nodiscard]] QLineEdit* directoryEdit() const noexcept { return directoryEdit_; }
    [[nodiscard]] QLineEdit* filenameEdit() const noexcept { return filenameEdit_; }
    [[nodiscard]] QComboBox* formatCombo() const noexcept { return formatCombo_; }
    [[nodiscard]] QSlider* qualitySlider() const noexcept { return qualitySlider_; }
    [[nodiscard]] QPushButton* saveButton() const noexcept { return saveButton_; }
    [[nodiscard]] QLabel* statusLabel() const noexcept { return statusLabel_; }

    void openForSettings();
    bool saveToTargetPath();

signals:
    void imageSaved(const QString& filePath);

private:
    void syncFormatControls();
    void useNativeSaveDialog(bool classic);
    bool saveToPath(const QString& outPath, const QString& format, bool overwriteConfirmed);

    contracts::ImageBuffer rawBuffer_;
    QImage previewImage_;
    contracts::SettingsData settings_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    contracts::IImageCodec* imageCodec_ = nullptr;
    QString savedPath_;

    QLineEdit* directoryEdit_ = nullptr;
    QLineEdit* filenameEdit_ = nullptr;
    QComboBox* formatCombo_ = nullptr;
    QSlider* qualitySlider_ = nullptr;
    QLabel* qualityValueLabel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
};

}  // namespace pixelpin::ui
