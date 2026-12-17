#pragma once

#include <QFutureWatcher>
#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QString>

#include "common/save_filename_template.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/overlay/save_export_job.hpp"
#include "ui/foundation/image_resize_state.hpp"

class QComboBox;
class QLabel;
class QFormLayout;
class QSettings;
class QSpinBox;
class QStackedWidget;
class QLineEdit;
class QPushButton;
class QSlider;

namespace swooframe::ui {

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
        std::shared_ptr<const contracts::IImageCodec> imageCodec = {},
        QWidget* parent = nullptr, const SaveFilenameContext& filenameContext = {});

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

    void openForSettings(QWidget* nativeOwner = nullptr);
    bool saveToTargetPath();
    void done(int result) override;

signals:
    void imageSaved(const QString& filePath);

private:
    void buildEditor(const QString& directory, const QString& name, const QString& format);
    void showModernDialog();
    void syncFormatControls();
    void syncResizeControls();
    void refreshPreview();
    [[nodiscard]] bool validExportSize() const;
    [[nodiscard]] SavePdfOptions currentPdfOptions() const;
    [[nodiscard]] std::optional<SaveExportOptions> exportOptions(const QString& format) const;
    void initializeJobs();
    void updateExportRequest();
    void startPreviewJob();
    void previewJobFinished();
    void writeJobFinished();
    void updateSaveActions();
    [[nodiscard]] QString enteredDirectory() const;
    [[nodiscard]] bool isSaveDirectory(const QString& directory) const;
    void refreshPathStatus();
    void browseSaveDirectory();
    void showDirectoryTags();
    [[nodiscard]] bool showSavedPage();
    void copySavedItem(int actions) const;
    void rememberSavedExtension();
    void syncPaperControls();
    void useNativeSaveDialog(bool classic);
    bool saveToPath(const QString& outPath, const QString& format, bool overwriteConfirmed);

    QImage previewImage_;
    ImageResizeState imageSize_;
    bool hasTransparency_ = false;
    bool pdfMode_ = false;
    contracts::SettingsData settings_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    std::shared_ptr<const contracts::IImageCodec> imageCodec_;
    std::optional<SaveExportOptions> requestedExport_;
    std::optional<SaveExportOptions> processingExport_;
    PreparedSaveExport preparedExport_;
    QTimer prepareTimer_;
    QFutureWatcher<PreparedSaveExport> previewJob_;
    QFutureWatcher<QString> writeJob_;
    bool previewEnabled_ = false;
    bool pickerOpen_ = false;
    bool writing_ = false;
    bool classicWrite_ = false;
    QString writingPath_;
    QString savedPath_;
    QSettings* preferences_ = nullptr;
    QPointer<QWidget> nativeOwner_;
    QStackedWidget* views_ = nullptr;

    QLineEdit* directoryEdit_ = nullptr;
    QLineEdit* filenameEdit_ = nullptr;
    QComboBox* formatCombo_ = nullptr;
    QComboBox* unitCombo_ = nullptr;
    QComboBox* previewMode_ = nullptr;
    SaveImagePreview* preview_ = nullptr;
    QLabel* previewCaption_ = nullptr;
    QLabel* formatNote_ = nullptr;
    QLabel* pathStatus_ = nullptr;
    QSpinBox* widthInput_ = nullptr;
    QSpinBox* heightInput_ = nullptr;
    QPushButton* resetSize_ = nullptr;
    QWidget* editorForm_ = nullptr;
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
    QPushButton* systemButton_ = nullptr;
};

}  // namespace swooframe::ui
