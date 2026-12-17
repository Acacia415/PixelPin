#include "ui/workflows/recorder_hud_window.hpp"

#include <optional>

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>

namespace swooframe::ui {

namespace {

using namespace contracts;

std::optional<RecordingFormat> outputFormat(const QString& suffix) {
    if (suffix == QStringLiteral("mp4")) return RecordingFormat::Mp4H264;
    if (suffix == QStringLiteral("gif")) return RecordingFormat::Gif;
    if (suffix == QStringLiteral("webp")) return RecordingFormat::Webp;
    return {};
}

bool allowedSavePath(const std::filesystem::path& path, const ISettingsStore* store) {
    if (!path.is_absolute() || (store && !store->isStoragePathAllowed(path, true))) return false;
    for (const auto& part : path.lexically_normal().relative_path()) {
        if (!isValidSaveFilename(QString::fromStdU16String(part.u16string()))) return false;
    }
    return true;
}

}  // namespace

QString RecorderHudWindow::resolvedOutputFilePath() const {
    if (!explicitOutputPath_.trimmed().isEmpty()) return explicitOutputPath_.trimmed();
    QString base = QString::fromStdString(settings_.capture_directory).trimmed();
    if (base.isEmpty() && settingsStore_)
        base = QString::fromStdU16String((settingsStore_->storagePolicy().dataDirectory / "captures").u16string());
    if (base.isEmpty()) base = QDir::tempPath();

    const auto extension = formatCombo_->currentData().toString();
    auto context = filenameContext_;
    context.imageSize = QSize(region_.width, region_.height);
    auto rendered = expandSaveTemplate(QString::fromStdString(settings_.save_quick_recording_template), extension, context);
    if (rendered.isEmpty()) return {};
    const auto suffix = QFileInfo(rendered).suffix().toLower();
    if (suffix != extension) {
        if (outputFormat(suffix)) rendered.chop(suffix.size() + 1);
        rendered += QStringLiteral(".") + extension;
    }
    return QDir::cleanPath(QDir::isAbsolutePath(rendered) ? rendered : QDir(base).filePath(rendered));
}

bool RecorderHudWindow::exportManual() {
    if (!hasRecording_ || closed_ || state_ != RecorderState::Idle || chooserOpen_) return false;
    if (!explicitOutputPath_.isEmpty()) return beginExport(explicitOutputPath_, false);
    if (!savePathPicker_) return false;
    const auto extension = formatCombo_->currentData().toString();
    auto suggested = resolvedOutputFilePath();
    if (suggested.isEmpty()) {
        emit recordingFailed(QStringLiteral("录屏文件名模板无效"));
        return false;
    }
    if (!savedDirectory_.isEmpty()) suggested = QDir(savedDirectory_).filePath(QFileInfo(suggested).fileName());
    QString chosen;
    {
        chooserOpen_ = true;
        applyStateVisuals(state_);
        const auto restore = qScopeGuard([this] {
            chooserOpen_ = false;
            applyStateVisuals(state_);
        });
        chosen = savePathPicker_(this, suggested, extension);
    }
    return !chosen.isEmpty() && !closed_ && beginExport(chosen, false);
}

bool RecorderHudWindow::beginExport(const QString& path, bool quick) {
    if (closed_ || state_ != RecorderState::Idle || path.trimmed().isEmpty()) {
        if (path.trimmed().isEmpty()) emit recordingFailed(QStringLiteral("录屏保存路径无效"));
        return false;
    }
    QString chosen = QDir::cleanPath(path.trimmed());
    auto suffix = QFileInfo(chosen).suffix().toLower();
    if (suffix.isEmpty()) {
        suffix = formatCombo_->currentData().toString();
        chosen += QStringLiteral(".") + suffix;
    }
    const auto format = outputFormat(suffix);
    const auto target = std::filesystem::path(chosen.toStdU16String());
    if (!format || !allowedSavePath(target, settingsStore_)) {
        emit recordingFailed(QStringLiteral("录屏保存路径或文件格式无效"));
        return false;
    }

    exportStop_ = std::stop_source{};
    encodeProgress_->setValue(0);
    encodeProgress_->setFormat(QStringLiteral("正在转码 %p%..."));
    cancelEncodeBtn_->setEnabled(true);
    applyStateVisuals(RecorderState::Encoding);
    const auto token = exportStop_.get_token();
    const RecordExportRequest request{target, *format, !quick || settings_.save_quick_recording_conflict == 0};
    exportPool_.start([this, request, token, quick] {
        const auto result = recorder_->exportRecording(request, token, [this, token](int percent) {
            QMetaObject::invokeMethod(this, [this, token, percent] {
                if (!closed_ && state_ == RecorderState::Encoding && !token.stop_requested())
                    encodeProgress_->setValue(percent);
            }, Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(this, [this, result, quick] { completeExport(result, quick); }, Qt::QueuedConnection);
    });
    return true;
}

void RecorderHudWindow::cancelExport() {
    if (state_ != RecorderState::Encoding || !exportStop_.request_stop()) return;
    encodeProgress_->setFormat(QStringLiteral("正在取消转码..."));
    cancelEncodeBtn_->setEnabled(false);
}

void RecorderHudWindow::completeExport(const RecordExportResult& result, bool quick) {
    if (closed_ || state_ != RecorderState::Encoding) return;
    applyStateVisuals(RecorderState::Idle);
    if (result.cancelled) return;
    if (result.outputPath.empty()) {
        emit recordingFailed(result.errorMessage.empty() ? QStringLiteral("保存录屏失败")
                                                          : QString::fromStdString(result.errorMessage));
        return;
    }

    const auto path = QString::fromStdU16String(result.outputPath.u16string());
    savedDirectory_ = QFileInfo(path).absolutePath();
    auto stats = lastStats_;
    stats.outputBytes = result.outputBytes;
    saveCompleted_ = true;
    updateStats(stats);
    if (settings_.record_exit_after_encode) {
        endedByExport_ = true;
        close();
    }
    emit recordingSaved(path, stats, quick);
}

}  // namespace swooframe::ui
