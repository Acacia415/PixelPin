#pragma once

#include <QImage>
#include <QString>

#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/image_buffer.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/overlay/save_image_size.hpp"
#include "ui/overlay/save_pdf_export.hpp"

class QComboBox;
class QLabel;
class QFormLayout;
class QSettings;
class QSpinBox;
class QLineEdit;
class QPushButton;
class QSlider;

namespace pixelpin::ui {

class SaveImagePreview;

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
    [[nodiscard]] QSize exportSize() const noexcept { return imageSize_.pixels(); }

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
    void buildEditor(const QString& directory, const QString& name, const QString& format);
    void showModernDialog();
    void syncFormatControls();
    void syncResizeControls();
    void refreshPreview();
    [[nodiscard]] bool validExportSize() const;
    [[nodiscard]] std::optional<SavePdfPlan> currentPdfPlan() const;
    void syncPaperControls();
    void useNativeSaveDialog(bool classic);
    bool saveToPath(const QString& outPath, const QString& format, bool overwriteConfirmed);

    contracts::ImageBuffer rawBuffer_;
    QImage previewImage_;
    SaveImageSize imageSize_;
    bool hasTransparency_ = false;
    bool pdfMode_ = false;
    contracts::SettingsData settings_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    contracts::IImageCodec* imageCodec_ = nullptr;
    QString savedPath_;
    QSettings* preferences_ = nullptr;

    QLineEdit* directoryEdit_ = nullptr;
    QLineEdit* filenameEdit_ = nullptr;
    QComboBox* formatCombo_ = nullptr;
    QComboBox* unitCombo_ = nullptr;
    QComboBox* previewMode_ = nullptr;
    SaveImagePreview* preview_ = nullptr;
    QLabel* previewCaption_ = nullptr;
    QLabel* formatNote_ = nullptr;
    QSpinBox* widthInput_ = nullptr;
    QSpinBox* heightInput_ = nullptr;
    QPushButton* resetSize_ = nullptr;
    QWidget* resizeControls_ = nullptr;
    QWidget* qualityControls_ = nullptr;
    QWidget* pdfControls_ = nullptr;
    QComboBox* paperCombo_ = nullptr;
    QComboBox* orientationCombo_ = nullptr;
    QComboBox* marginCombo_ = nullptr;
    QComboBox* paginationCombo_ = nullptr;
    QFormLayout* paperForm_ = nullptr;
    QSpinBox* previewPage_ = nullptr;
    QSlider* qualitySlider_ = nullptr;
    QLabel* qualityValueLabel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* saveButton_ = nullptr;
};

}  // namespace pixelpin::ui
