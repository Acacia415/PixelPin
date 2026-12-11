#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/native_save_dialog.hpp"
#include "ui/foundation/theme_manager.hpp"

#include <algorithm>
#include <filesystem>

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>

namespace pixelpin::ui {

QString expandSaveFilenameTemplate(const QString& rawTemplate, const QString& fallbackExt) {
    const QFileInfo fi(expandSaveTemplate(rawTemplate, fallbackExt));
    return fi.completeBaseName().isEmpty() ? QStringLiteral("PixelPin_Capture") : fi.completeBaseName();
}

OverlaySaveDialog::OverlaySaveDialog(
    const contracts::ImageBuffer& imageBuffer,
    const contracts::SettingsData& settings,
    const QString& initialDirectory,
    contracts::ISettingsStore* settingsStore,
    std::shared_ptr<const contracts::IImageCodec> imageCodec,
    QWidget* parent, const SaveFilenameContext& filenameContext)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect),
                  QColor(QString::fromStdString(settings.theme_color)), resolveEffectiveDarkMode(settings.theme_mode)),
      imageSize_(QSize(imageBuffer.width(), imageBuffer.height())),
      settings_(settings),
      settingsStore_(settingsStore),
      imageCodec_(std::move(imageCodec)) {
    setObjectName(QStringLiteral("overlaySaveDialog"));
    setWindowTitle(QStringLiteral("导出图像"));
    setThemedCaption(true);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
    setMinimumHeight(330);
    resize(1200, 800);

    if (!imageBuffer.empty()) {
        const QImage view(imageBuffer.data(), imageBuffer.width(), imageBuffer.height(), imageBuffer.stride(), QImage::Format_RGBA8888);
        previewImage_ = view.copy();
        for (int y = 0; y < imageBuffer.height() && !hasTransparency_; ++y) {
            const auto* pixels = imageBuffer.rowPtr(y);
            for (int x = 0; x < imageBuffer.width(); ++x) {
                if (pixels[4 * x + 3] == 255) continue;
                hasTransparency_ = true;
                break;
            }
        }
    }

    QString dirPath = initialDirectory.trimmed();
    if (dirPath.isEmpty()) dirPath = QString::fromStdString(settings_.capture_directory).trimmed();
    if (settingsStore_) {
        const auto root = settingsStore_->storagePolicy().dataDirectory;
        const auto state = root / "save-dialog.ini";
        if (settingsStore_->isStoragePathAllowed(state, true)) {
            preferences_ = new QSettings(QString::fromStdU16String(state.u16string()), QSettings::IniFormat, this);
            preferences_->setFallbacksEnabled(false);
        }
        if (dirPath.isEmpty()) {
            const auto captures = root / "captures";
            dirPath = QString::fromStdU16String(captures.u16string());
            if (settingsStore_->isStoragePathAllowed(captures, true)) QDir().mkpath(dirPath);
        }
    }
    if (dirPath.isEmpty()) dirPath = QDir::tempPath();
    if (preferences_ && settings_.save_dialog_style != 0) {
        const QString savedDir = preferences_->value(QStringLiteral("last_folder")).toString();
        if (QFileInfo(savedDir).isDir() && settingsStore_->isStoragePathAllowed(std::filesystem::path(savedDir.toStdU16String()), true))
            dirPath = savedDir;
    }

    QString fmt = QString::fromStdString(settings_.save_format).trimmed().toLower();
    if (fmt == QStringLiteral("jpeg")) fmt = QStringLiteral("jpg");
    if (fmt == QStringLiteral("tif")) fmt = QStringLiteral("tiff");
    if (!contracts::imageFormatForExtension(fmt.toStdString())) fmt = QStringLiteral("png");
    auto filename = filenameContext;
    filename.imageSize = previewImage_.size();
    const QString rendered = expandSaveTemplate(QString::fromStdString(settings_.save_manual_template), fmt, filename);
    QString stem = QStringLiteral("PixelPin_Capture");
    if (isValidSaveFilename(rendered)) {
        const QFileInfo suggestion(rendered);
        QString extension = suggestion.suffix().toLower();
        if (extension == QStringLiteral("jpeg")) extension = QStringLiteral("jpg");
        if (extension == QStringLiteral("tif")) extension = QStringLiteral("tiff");
        if (contracts::imageFormatForExtension(extension.toStdString())) {
            fmt = extension;
            stem = suggestion.completeBaseName();
        } else {
            stem = rendered;
        }
    }

    buildEditor(QDir::toNativeSeparators(QDir::cleanPath(dirPath)), stem, fmt);
    initializeJobs();
    refreshPathStatus();
    syncResizeControls();
    syncFormatControls();
}

QString OverlaySaveDialog::selectedFormat() const {
    return formatCombo_->currentData().toString();
}

int OverlaySaveDialog::selectedQuality() const {
    return qualitySlider_->value();
}

QString OverlaySaveDialog::targetFilePath() const {
    const QString dir = enteredDirectory();
    QString base = filenameEdit_->text().trimmed();
    if (!isValidSaveFilename(base) || !QDir::isAbsolutePath(dir)) return {};
    const QString ext = selectedFormat();
    if (!base.endsWith(QLatin1Char('.') + ext, Qt::CaseInsensitive)) {
        base += QLatin1Char('.') + ext;
    }
    return QDir(dir).filePath(base);
}

void OverlaySaveDialog::syncFormatControls() {
    const QString fmt = selectedFormat();
    const bool wasPdf = pdfMode_;
    pdfMode_ = fmt == QStringLiteral("pdf");
    resizeControls_->setVisible(!pdfMode_);
    qualityControls_->setVisible(!pdfMode_);
    previewMode_->setVisible(!pdfMode_);
    pdfControls_->setVisible(pdfMode_);
    if (pdfMode_ != wasPdf) {
        const QSignalBlocker blockPagination(paginationCombo_);
        paginationCombo_->setCurrentIndex(0);
       imageSize_.reset();
        syncResizeControls();
    }
    const bool lossy = (fmt == QStringLiteral("jpg") || fmt == QStringLiteral("webp") || fmt == QStringLiteral("avif"));
    qualitySlider_->setEnabled(lossy);
    qualityValueLabel_->setText(lossy ? QString::number(selectedQuality()) : QStringLiteral("—"));
    QStringList notes;
    if (!lossy && !pdfMode_) notes.append(QStringLiteral("%1 不支持质量调整").arg(fmt.toUpper()));
    if (fmt == QStringLiteral("tiff")) notes.append(QStringLiteral("分辨率 300 DPI"));
    if (hasTransparency_ && (fmt == QStringLiteral("jpg") || fmt == QStringLiteral("bmp")))
        notes.append(QStringLiteral("%1 不支持透明背景").arg(fmt.toUpper()));
    formatNote_->setText(notes.join(QStringLiteral("。")));
    formatNote_->setVisible(!notes.isEmpty());
    refreshPathStatus();
    refreshPreview();
}

void OverlaySaveDialog::openForSettings(QWidget* nativeOwner) {
    nativeOwner_ = nativeOwner ? nativeOwner : parentWidget();
    if (settings_.save_dialog_style == 0 && hasNativeSaveDialog()) {
        QTimer::singleShot(0, this, [this]() { useNativeSaveDialog(true); });
    } else {
        showModernDialog();
    }
}

void OverlaySaveDialog::useNativeSaveDialog(bool classic) {
    const QString initialPath = targetFilePath();
    if (pickerOpen_ || writing_) return;
    const auto optionsBeforePicker = exportOptions(selectedFormat());
    if (initialPath.isEmpty() || !optionsBeforePicker || (!classic && preparedExport_.bytes.isEmpty())) {
        statusLabel_->setText(QStringLiteral("请选择有效的保存位置及图像尺寸"));
        if (classic) showModernDialog();
        return;
    }
    QStringList formats{selectedFormat()};
    if (classic) {
        formats.clear();
        for (int index = 0; index < formatCombo_->count(); ++index) {
            const QString ext = formatCombo_->itemData(index).toString();
            if (ext != QStringLiteral("pdf")) formats.append(ext);
        }
    }
    QPointer<OverlaySaveDialog> lifetime(this);
    pickerOpen_ = true;
    updateSaveActions();
    const QString chosen = pickNativeSavePath(classic ? nativeOwner_.data() : this, initialPath, formats, selectedFormat());
    if (!lifetime) return;
    pickerOpen_ = false;
    updateSaveActions();
    if (chosen.isEmpty()) {
        if (classic) reject();
        return;
    }
    QString format = QFileInfo(chosen).suffix().toLower();
    if (format == QStringLiteral("jpeg")) format = QStringLiteral("jpg");
    if (format == QStringLiteral("tif")) format = QStringLiteral("tiff");
    if (!formats.contains(format)) {
        statusLabel_->setText(QStringLiteral("图像保存格式无效"));
        if (classic) showModernDialog();
        return;
    }
    if (!classic && optionsBeforePicker != exportOptions(selectedFormat())) {
        statusLabel_->setText(QStringLiteral("导出内容已更新，请重新选择保存位置"));
        return;
    }
    classicWrite_ = classic;
    if (!saveToPath(chosen, format, QFileInfo::exists(chosen)) && classic && lifetime) showModernDialog();
}

bool OverlaySaveDialog::saveToTargetPath() { return saveToPath(targetFilePath(), selectedFormat(), false); }

}  // namespace pixelpin::ui
