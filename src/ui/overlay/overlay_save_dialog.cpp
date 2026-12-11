#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/native_save_dialog.hpp"
#include "ui/foundation/theme_manager.hpp"

#include <algorithm>
#include <filesystem>

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>

namespace pixelpin::ui {

QString expandSaveFilenameTemplate(const QString& rawTemplate, const QString& fallbackExt) {
    QString tmpl = rawTemplate.trimmed();
    if (tmpl.isEmpty()) {
        tmpl = QStringLiteral("PixelPin_$yyyy-MM-dd_HH-mm-ss$.") + fallbackExt;
    }
    const QDateTime now = QDateTime::currentDateTime();
    int start = tmpl.indexOf(QLatin1Char('$'));
    while (start >= 0) {
        const int end = tmpl.indexOf(QLatin1Char('$'), start + 1);
        if (end < 0) break;
        const QString pattern = tmpl.mid(start + 1, end - start - 1);
        tmpl.replace(start, end - start + 1, now.toString(pattern));
        start = tmpl.indexOf(QLatin1Char('$'), start);
    }
    const QFileInfo fi(tmpl);
    return fi.completeBaseName().isEmpty() ? QStringLiteral("PixelPin_Capture") : fi.completeBaseName();
}

OverlaySaveDialog::OverlaySaveDialog(
    const contracts::ImageBuffer& imageBuffer,
    const contracts::SettingsData& settings,
    const QString& initialDirectory,
    contracts::ISettingsStore* settingsStore,
    contracts::IImageCodec* imageCodec,
    QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect),
                  QColor(QString::fromStdString(settings.theme_color)), resolveEffectiveDarkMode(settings.theme_mode)),
      rawBuffer_(imageBuffer),
      imageSize_(QSize(imageBuffer.width(), imageBuffer.height())),
      settings_(settings),
      settingsStore_(settingsStore),
      imageCodec_(imageCodec) {
    setObjectName(QStringLiteral("overlaySaveDialog"));
    setWindowTitle(QStringLiteral("导出图像"));
    setThemedCaption(true);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
    setMinimumHeight(330);
    resize(1200, 800);

    if (!rawBuffer_.empty()) {
        const QImage view(rawBuffer_.data(), rawBuffer_.width(), rawBuffer_.height(), rawBuffer_.stride(), QImage::Format_RGBA8888);
        previewImage_ = view.copy();
        for (int y = 0; y < rawBuffer_.height() && !hasTransparency_; ++y) {
            const auto* pixels = rawBuffer_.rowPtr(y);
            for (int x = 0; x < rawBuffer_.width(); ++x) {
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
        if (dirPath.isEmpty()) dirPath = QString::fromStdU16String((root / "captures").u16string());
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
    const QString stem = expandSaveFilenameTemplate(QString::fromStdString(settings_.save_manual_template), fmt);

    buildEditor(QDir::cleanPath(dirPath), stem, fmt);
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
    const QString dir = directoryEdit_->text().trimmed();
    QString base = filenameEdit_->text().trimmed();
    static const QRegularExpression invalidName(
        QStringLiteral(R"pixpin([\\/:*?"<>|\x00-\x1f]|[. ]$|^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$))pixpin"),
        QRegularExpression::CaseInsensitiveOption);
    if (base.isEmpty() || invalidName.match(base).hasMatch() || !QDir::isAbsolutePath(dir)) return {};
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
    refreshPreview();
}

void OverlaySaveDialog::openForSettings() {
    if (settings_.save_dialog_style == 0 && hasNativeSaveDialog()) {
        QTimer::singleShot(0, this, [this]() { useNativeSaveDialog(true); });
    } else {
        showModernDialog();
    }
}

void OverlaySaveDialog::useNativeSaveDialog(bool classic) {
    const QString initialPath = targetFilePath();
    const bool validOutput = pdfMode_ ? currentPdfPlan().has_value() : validExportSize();
    if (initialPath.isEmpty() || !validOutput) {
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
    const QString chosen = pickNativeSavePath(classic ? parentWidget() : this, initialPath, formats, selectedFormat());
    if (!lifetime) return;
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
    if (!saveToPath(chosen, format, true) && classic && lifetime) showModernDialog();
}

bool OverlaySaveDialog::saveToTargetPath() { return saveToPath(targetFilePath(), selectedFormat(), false); }

bool OverlaySaveDialog::saveToPath(const QString& outPath, const QString& format, bool overwriteConfirmed) {
    if (previewImage_.isNull() || rawBuffer_.empty()) {
        statusLabel_->setText(QStringLiteral("当前没有可导出的图像数据"));
        statusLabel_->show();
        return false;
    }
    const bool pdf = format == QStringLiteral("pdf");
    const auto pdfPlan = pdf ? currentPdfPlan() : std::nullopt;
    if (outPath.isEmpty() || (pdf ? !pdfPlan.has_value() : !validExportSize())) {
        statusLabel_->setText(QStringLiteral("请选择有效的保存位置及图像尺寸"));
        statusLabel_->show();
        return false;
    }
    const std::filesystem::path fsPath(outPath.toStdU16String());
    if (settingsStore_ && !settingsStore_->isStoragePathAllowed(fsPath, true)) {
        statusLabel_->setText(QStringLiteral("目标保存路径不在允许的磁盘沙盒范围内"));
        statusLabel_->show();
        return false;
    }

    if (!overwriteConfirmed && QFileInfo::exists(outPath)) {
        QPointer<OverlaySaveDialog> lifetime(this);
        const auto choice = QMessageBox::question(this, QStringLiteral("文件已存在"),
            QStringLiteral("要替换 %1 吗？").arg(QFileInfo(outPath).fileName()),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (!lifetime || choice != QMessageBox::Yes) return false;
    }
    QDir().mkpath(QFileInfo(outPath).absolutePath());
    QSaveFile file(outPath);
    if (!file.open(QIODevice::WriteOnly)) {
        statusLabel_->setText(QStringLiteral("无法打开保存路径：%1").arg(outPath));
        statusLabel_->show();
        return false;
    }

    const QSize outputSize = exportSize();
    const bool resized = outputSize != previewImage_.size();
    const QImage exportImage = resized ? previewImage_.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                      : previewImage_;
    bool ok = false;
    if (pdfPlan) {
        const auto bytes = encodeSavePdf(previewImage_, *pdfPlan);
        ok = !bytes.isEmpty() && file.write(bytes) == bytes.size();
    } else if (imageCodec_ && !exportImage.isNull()) {
        const auto selected = contracts::imageFormatForExtension(format.toStdString());
        const auto resizedBuffer = resized
            ? contracts::ImageBuffer::fromRaw(exportImage.constBits(), exportImage.width(), exportImage.height(), exportImage.bytesPerLine())
            : contracts::ImageBuffer{};
        const auto encoded = selected ? imageCodec_->encode(resized ? resizedBuffer : rawBuffer_, *selected, selectedQuality())
                                      : std::vector<uint8_t>{};
        ok = !encoded.empty() && file.write(reinterpret_cast<const char*>(encoded.data()), static_cast<qint64>(encoded.size())) == static_cast<qint64>(encoded.size());
    } else {
        ok = exportImage.save(&file, format.toLatin1().constData(), selectedQuality());
    }
    if (!ok || !file.commit()) {
        statusLabel_->setText(QStringLiteral("写入图像文件失败"));
        statusLabel_->show();
        return false;
    }

    const QString emittedPath = QFileInfo(outPath).absoluteFilePath();
    savedPath_ = emittedPath;
    if (preferences_ && settings_.save_dialog_style != 0)
        preferences_->setValue(QStringLiteral("last_folder"), QFileInfo(emittedPath).absolutePath());
    statusLabel_->clear();
    QPointer<OverlaySaveDialog> lifetime(this);
    accept();
    if (lifetime) emit imageSaved(emittedPath);
    return true;
}

}  // namespace pixelpin::ui
