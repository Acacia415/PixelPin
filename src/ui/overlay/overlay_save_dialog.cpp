#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/native_save_dialog.hpp"

#include <algorithm>
#include <filesystem>

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QTimer>
#include <QSlider>
#include <QVBoxLayout>

namespace pixelpin::ui {

namespace {

class SaveImagePreviewCard final : public QWidget {
public:
    explicit SaveImagePreviewCard(const QImage& image, QWidget* parent)
        : QWidget(parent), image_(image) {
        setMinimumSize(180, 150);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(QStringLiteral("#e7eef8")));
        p.drawRoundedRect(QRectF(rect()), 10.0, 10.0);
        if (!image_.isNull()) {
            const QRect area = rect().adjusted(12, 12, -12, -12);
            const QSize scaled = image_.size().scaled(area.size(), Qt::KeepAspectRatio);
            const QRectF dst(area.center().x() - scaled.width() * 0.5, area.center().y() - scaled.height() * 0.5,
                             scaled.width(), scaled.height());
            p.fillRect(dst, Qt::white);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(dst, image_, QRectF(image_.rect()));
        }
    }

private:
    QImage image_;
};

contracts::EncodedImageFormat toEncodedFormat(const QString& ext) noexcept {
    if (ext == QStringLiteral("jpg") || ext == QStringLiteral("jpeg")) return contracts::EncodedImageFormat::Jpeg;
    if (ext == QStringLiteral("webp")) return contracts::EncodedImageFormat::Webp;
    if (ext == QStringLiteral("bmp")) return contracts::EncodedImageFormat::Bmp;
    return contracts::EncodedImageFormat::Png;
}

}  // namespace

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
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      rawBuffer_(imageBuffer),
      settings_(settings),
      settingsStore_(settingsStore),
      imageCodec_(imageCodec) {
    setObjectName(QStringLiteral("overlaySaveDialog"));
    setWindowTitle(QStringLiteral("导出图像"));
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
    resize(520, 340);

    if (!rawBuffer_.empty()) {
        const QImage view(rawBuffer_.data(), rawBuffer_.width(), rawBuffer_.height(), rawBuffer_.stride(), QImage::Format_RGBA8888);
        previewImage_ = view.copy();
    }

    QString dirPath = initialDirectory.trimmed();
    if (dirPath.isEmpty()) dirPath = QString::fromStdString(settings_.capture_directory).trimmed();
    if (dirPath.isEmpty()) dirPath = QDir::tempPath();

    const QString initFmt = QString::fromStdString(settings_.save_format).trimmed().toLower();
    const QString fmt = (initFmt == QStringLiteral("jpg") || initFmt == QStringLiteral("webp") || initFmt == QStringLiteral("bmp"))
        ? initFmt : QStringLiteral("png");
    const QString stem = expandSaveFilenameTemplate(QString::fromStdString(settings_.save_manual_template), fmt);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);

    auto* body = new QHBoxLayout();
    body->setSpacing(14);
    body->addWidget(new SaveImagePreviewCard(previewImage_, this), 1);

    auto* formHost = new QWidget(this);
    auto* form = new QFormLayout(formHost);
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(8);

    directoryEdit_ = new QLineEdit(QDir::cleanPath(dirPath), formHost);
    filenameEdit_ = new QLineEdit(stem, formHost);
    formatCombo_ = new QComboBox(formHost);
    for (const QString& f : {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("webp"), QStringLiteral("bmp")}) {
        formatCombo_->addItem(f.toUpper(), f);
    }
    const int fIdx = formatCombo_->findData(fmt);
    if (fIdx >= 0) formatCombo_->setCurrentIndex(fIdx);

    auto* qRow = new QHBoxLayout();
    qualitySlider_ = new QSlider(Qt::Horizontal, formHost);
    qualitySlider_->setRange(1, 100);
    qualitySlider_->setValue(std::clamp(settings_.save_quality, 1, 100));
    qualityValueLabel_ = new QLabel(QStringLiteral("%1%").arg(qualitySlider_->value()), formHost);
    qRow->addWidget(qualitySlider_, 1);
    qRow->addWidget(qualityValueLabel_);

    form->addRow(QStringLiteral("保存目录"), directoryEdit_);
    form->addRow(QStringLiteral("文件名"), filenameEdit_);
    form->addRow(QStringLiteral("图像格式"), formatCombo_);
    form->addRow(QStringLiteral("图像质量"), qRow);
    body->addWidget(formHost, 1);
    root->addLayout(body, 1);

    statusLabel_ = new QLabel(this);
    statusLabel_->setStyleSheet(QStringLiteral("color: #dc2626; font-size: 12px;"));
    statusLabel_->hide();
    root->addWidget(statusLabel_);

    auto* footer = new QHBoxLayout();
    if (hasNativeSaveDialog()) {
        auto* useSystem = new QPushButton(QStringLiteral("使用系统保存对话框"), this);
        connect(useSystem, &QPushButton::clicked, this, [this]() { useNativeSaveDialog(false); });
        auto* shortcut = new QShortcut(QKeySequence(Qt::Key_F6), this);
        connect(shortcut, &QShortcut::activated, this, [this]() { useNativeSaveDialog(false); });
        footer->addWidget(useSystem);
    }
    footer->addStretch(1);
    cancelButton_ = new QPushButton(QStringLiteral("取消"), this);
    saveButton_ = new QPushButton(QStringLiteral("保存"), this);
    saveButton_->setObjectName(QStringLiteral("primary"));
    saveButton_->setDefault(true);
    footer->addWidget(cancelButton_);
    footer->addWidget(saveButton_);
    root->addLayout(footer);

    connect(cancelButton_, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveButton_, &QPushButton::clicked, this, &OverlaySaveDialog::saveToTargetPath);
    connect(formatCombo_, &QComboBox::currentIndexChanged, this, [this](int) { syncFormatControls(); });
    connect(qualitySlider_, &QSlider::valueChanged, this, [this](int v) {
        qualityValueLabel_->setText(QStringLiteral("%1%").arg(v));
    });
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
    if (base.isEmpty()) base = QStringLiteral("PixelPin_Capture");
    const QString ext = selectedFormat();
    if (!base.endsWith(QLatin1Char('.') + ext, Qt::CaseInsensitive)) {
        base += QLatin1Char('.') + ext;
    }
    return QDir(dir).filePath(base);
}

void OverlaySaveDialog::syncFormatControls() {
    const QString fmt = selectedFormat();
    const bool lossy = (fmt == QStringLiteral("jpg") || fmt == QStringLiteral("webp"));
    qualitySlider_->setEnabled(lossy);
    qualityValueLabel_->setEnabled(lossy);
}

void OverlaySaveDialog::openForSettings() {
    if (settings_.save_dialog_style == 0 && hasNativeSaveDialog()) {
        QTimer::singleShot(0, this, [this]() { useNativeSaveDialog(true); });
    } else {
        open();
    }
}

void OverlaySaveDialog::useNativeSaveDialog(bool classic) {
    QStringList formats;
    for (int index = 0; index < formatCombo_->count(); ++index) formats.append(formatCombo_->itemData(index).toString());
    QPointer<OverlaySaveDialog> lifetime(this);
    const QString chosen = pickNativeSavePath(classic ? parentWidget() : this, targetFilePath(), formats, selectedFormat());
    if (!lifetime) return;
    if (chosen.isEmpty()) {
        if (classic) reject();
        return;
    }
    QString format = QFileInfo(chosen).suffix().toLower();
    if (format == QStringLiteral("jpeg")) format = QStringLiteral("jpg");
    if (!saveToPath(chosen, formats.contains(format) ? format : selectedFormat(), true) && classic && lifetime) open();
}

bool OverlaySaveDialog::saveToTargetPath() { return saveToPath(targetFilePath(), selectedFormat(), false); }

bool OverlaySaveDialog::saveToPath(const QString& outPath, const QString& format, bool overwriteConfirmed) {
    if (previewImage_.isNull() || rawBuffer_.empty()) {
        statusLabel_->setText(QStringLiteral("当前没有可导出的图像数据"));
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

    bool ok = false;
    if (imageCodec_) {
        const auto encoded = imageCodec_->encode(rawBuffer_, toEncodedFormat(format), selectedQuality());
        ok = !encoded.empty() && file.write(reinterpret_cast<const char*>(encoded.data()), static_cast<qint64>(encoded.size())) == static_cast<qint64>(encoded.size());
    } else {
        ok = previewImage_.save(&file, format.toLatin1().constData(), selectedQuality());
    }
    if (!ok || !file.commit()) {
        statusLabel_->setText(QStringLiteral("写入图像文件失败"));
        statusLabel_->show();
        return false;
    }

    const QString emittedPath = QFileInfo(outPath).absoluteFilePath();
    savedPath_ = emittedPath;
    statusLabel_->hide();
    QPointer<OverlaySaveDialog> lifetime(this);
    accept();
    if (lifetime) emit imageSaved(emittedPath);
    return true;
}

}  // namespace pixelpin::ui
