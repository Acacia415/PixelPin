#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/foundation/screenshot_sound.hpp"

#include <filesystem>
#include <utility>

#include <QCheckBox>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPromise>
#include <QPushButton>
#include <QSettings>
#include <QThreadPool>

namespace swooframe::ui {
namespace {

template<class Result, class Work>
void runSaveJob(QFutureWatcher<Result>& watcher, Result fallback, Work work) {
    QPromise<Result> promise;
    promise.start();
    watcher.setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), fallback = std::move(fallback),
                                         work = std::move(work)]() mutable {
        if (!promise.isCanceled()) {
            try {
                const auto cancelled = [&promise]() { return promise.isCanceled(); };
                promise.addResult(work(cancelled));
            } catch (...) {
                promise.addResult(std::move(fallback));
            }
        }
        promise.finish();
    });
}

}  // namespace

void OverlaySaveDialog::initializeJobs() {
    prepareTimer_.setInterval(90);
    prepareTimer_.setSingleShot(true);
    connect(&prepareTimer_, &QTimer::timeout, this, &OverlaySaveDialog::startPreviewJob);
    connect(&previewJob_, &QFutureWatcher<PreparedSaveExport>::finished, this, &OverlaySaveDialog::previewJobFinished);
    connect(&writeJob_, &QFutureWatcher<QString>::finished, this, &OverlaySaveDialog::writeJobFinished);
}

std::optional<SaveExportOptions> OverlaySaveDialog::exportOptions(const QString& format) const {
    if (format == QStringLiteral("pdf")) {
        if (previewImage_.isNull()) return {};
        return SaveExportOptions{format, previewImage_.size(), 100, false, currentPdfOptions()};
    }
    if (!validExportSize() || !contracts::imageFormatForExtension(format.toStdString())) return {};
    const bool hasQuality = format == QStringLiteral("jpg") || format == QStringLiteral("webp") || format == QStringLiteral("avif");
    return SaveExportOptions{format, exportSize(), hasQuality ? selectedQuality() : 100, settings_.save_write_exif, {}};
}

void OverlaySaveDialog::updateExportRequest() {
    if (!previewEnabled_ || writing_ || !savedPath_.isEmpty()) return;
    const auto requested = exportOptions(selectedFormat());
    if (requested == requestedExport_) return;
    requestedExport_ = requested;
    preparedExport_ = {};
    prepareTimer_.stop();
    if (processingExport_) previewJob_.cancel();
    if (requestedExport_) {
        statusLabel_->setText(QStringLiteral("正在准备导出…"));
        if (!processingExport_) prepareTimer_.start();
    } else {
        statusLabel_->setText(QStringLiteral("目标尺寸超出可导出范围"));
    }
}

void OverlaySaveDialog::startPreviewJob() {
    if (!previewEnabled_ || !requestedExport_ || processingExport_) return;
    processingExport_ = requestedExport_;
    runSaveJob(previewJob_, PreparedSaveExport{},
        [source = previewImage_, options = *processingExport_, codec = imageCodec_](const auto& cancelled) {
            return prepareSaveExport(source, options, codec, true, cancelled);
        });
}

void OverlaySaveDialog::previewJobFinished() {
    if (previewEnabled_ && !previewJob_.isCanceled() && processingExport_ == requestedExport_) {
        preparedExport_ = previewJob_.result();
        statusLabel_->setText(preparedExport_.bytes.isEmpty() ? QStringLiteral("无法准备导出")
            : QStringLiteral("%1 字节").arg(QLocale().toString(preparedExport_.bytes.size())));
    } else if (previewEnabled_ && requestedExport_) {
        prepareTimer_.start();
    }
    processingExport_.reset();
    if (previewEnabled_) refreshPreview();
}

void OverlaySaveDialog::updateSaveActions() {
    const QString path = targetFilePath();
    const bool enabled = !writing_ && !pickerOpen_ && savedPath_.isEmpty() && !preparedExport_.bytes.isEmpty() &&
                         !path.isEmpty() && isSaveDirectory(enteredDirectory()) && !QFileInfo(path).isDir() &&
                         (!settingsStore_ || settingsStore_->isStoragePathAllowed(std::filesystem::path(path.toStdU16String()), true));
    saveButton_->setEnabled(enabled);
    if (systemButton_) systemButton_->setEnabled(enabled);
}

bool OverlaySaveDialog::saveToPath(const QString& path, const QString& format, bool overwriteConfirmed) {
    if (writing_ || !savedPath_.isEmpty()) return false;
    const auto options = exportOptions(format);
    if (path.isEmpty() || !options || (!classicWrite_ && preparedExport_.bytes.isEmpty())) {
        statusLabel_->setText(QStringLiteral("请选择有效的保存位置及图像尺寸"));
        return false;
    }
    if (settingsStore_ && !settingsStore_->isStoragePathAllowed(std::filesystem::path(path.toStdU16String()), true)) {
        statusLabel_->setText(QStringLiteral("目标保存路径不在允许的磁盘沙盒范围内"));
        return false;
    }

    const bool exists = QFileInfo::exists(path);
    const bool skip = preferences_ && preferences_->value(QStringLiteral("skip_overwrite"), false).toBool();
    if (exists && !overwriteConfirmed && !skip) {
        QPointer<OverlaySaveDialog> lifetime(this);
        auto* confirmation = new QMessageBox(this);
        const QPointer<QMessageBox> prompt(confirmation);
        confirmation->setWindowTitle(QStringLiteral("文件已存在"));
        confirmation->setText(QStringLiteral("要替换「%1」吗？").arg(QFileInfo(path).fileName()));
        confirmation->setTextFormat(Qt::PlainText);
        auto* cancel = confirmation->addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
        auto* replace = confirmation->addButton(QStringLiteral("替换"), QMessageBox::AcceptRole);
        confirmation->setDefaultButton(cancel);
        auto* remember = new QCheckBox(QStringLiteral("以后直接替换"), confirmation);
        confirmation->setCheckBox(remember);
        confirmation->exec();
        if (!lifetime || !prompt) return false;
        confirmation->deleteLater();
        if (confirmation->clickedButton() != replace || options != exportOptions(format) ||
            writing_ || (!classicWrite_ && !previewEnabled_)) return false;
        if (remember->isChecked() && preferences_) preferences_->setValue(QStringLiteral("skip_overwrite"), true);
    }

    const QByteArray prepared = requestedExport_ == options ? preparedExport_.bytes : QByteArray{};
    const bool replaceExisting = exists;
    writingPath_ = QFileInfo(path).absoluteFilePath();
    writing_ = true;
    editorForm_->setEnabled(false);
    statusLabel_->setText(QStringLiteral("正在保存…"));
    updateSaveActions();
    runSaveJob(writeJob_, QStringLiteral("保存失败"),
        [source = previewImage_, options = *options, codec = imageCodec_, prepared, path = writingPath_,
         replaceExisting](const auto& cancelled) {
            const auto bytes = prepared.isEmpty() ? prepareSaveExport(source, options, codec, false, cancelled).bytes
                                                  : prepared;
            return writePreparedSaveExport(path, bytes, replaceExisting);
        });
    return true;
}

void OverlaySaveDialog::writeJobFinished() {
    const auto error = writeJob_.result();
    writing_ = false;
    if (!error.isEmpty()) {
        editorForm_->setEnabled(true);
        if (classicWrite_) showModernDialog();
        classicWrite_ = false;
        statusLabel_->setText(QStringLiteral("保存失败：%1").arg(error));
        updateSaveActions();
        return;
    }

    savedPath_ = writingPath_;
    const auto config = settingsStore_ ? settingsStore_->current() : settings_;
    playScreenshotSound(config.capture_sound_timing, ScreenshotSoundTiming::Saved);
    const QString path = savedPath_;
    if (preferences_ && !classicWrite_) preferences_->setValue(QStringLiteral("last_folder"), QFileInfo(path).absolutePath());
    copySavedItem(settings_.save_after_actions);
    rememberSavedExtension();
    QPointer<OverlaySaveDialog> lifetime(this);
    if (!showSavedPage()) accept();
    if (lifetime) emit imageSaved(path);
}

void OverlaySaveDialog::done(int result) {
    if (writing_) return;
    pickerOpen_ = false;
    previewEnabled_ = false;
    prepareTimer_.stop();
    if (processingExport_) previewJob_.cancel();
    GlassDialog::done(result);
}

}  // namespace swooframe::ui
