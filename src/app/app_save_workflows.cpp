#include "app_controller.hpp"

#include <filesystem>

#include <QDir>
#include <QFileInfo>

#ifdef _WIN32
#include <windows.h>
#endif

#include "ui/overlay/save_export_job.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/workflows/image_edit_window.hpp"

namespace pixelpin::app {

void AppController::updateCaptureSaveContext() {
    captureSaveContext_ = {};
#ifdef _WIN32
    if (const HWND window = GetForegroundWindow()) {
        wchar_t title[1024]{};
        const int titleLength = GetWindowTextW(window, title, 1024);
        if (titleLength > 0) captureSaveContext_.title = QString::fromWCharArray(title, titleLength);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != 0) {
            const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (process) {
                std::vector<wchar_t> path(32768);
                DWORD length = static_cast<DWORD>(path.size());
                if (QueryFullProcessImageNameW(process, 0, path.data(), &length))
                    captureSaveContext_.process = QFileInfo(QString::fromWCharArray(path.data(), length)).fileName();
                CloseHandle(process);
            }
        }
    }
#endif
    for (const auto& pin : openPins_) if (pin) pin->setSaveFilenameContext(captureSaveContext_);
    if (lastImageEditor_) lastImageEditor_->setSaveFilenameContext(captureSaveContext_);
}

QString AppController::quickSaveBuffer(const contracts::ImageBuffer& image) {
    if (image.empty() || !services_.imageCodec) return {};
    const auto cfg = currentSettings();
    QString directory = QString::fromStdString(cfg.capture_directory).trimmed();
    if (directory.isEmpty() && services_.settings)
        directory = QString::fromStdU16String((services_.settings->storagePolicy().dataDirectory / "captures").u16string());
    if (directory.isEmpty()) directory = QDir::tempPath();

    auto context = captureSaveContext_;
    context.imageSize = QSize(image.width(), image.height());
    const QString rendered = expandSaveTemplate(QString::fromStdString(cfg.save_quick_template), QStringLiteral("png"), context);
    if (rendered.isEmpty()) return {};
    const QDir folder(directory);
    const QString path = QDir::cleanPath(QDir::isAbsolutePath(rendered) ? rendered : folder.filePath(rendered));
    const std::filesystem::path output(path.toStdU16String());
    if (!output.is_absolute()) return {};
    for (const auto& part : output.lexically_normal().relative_path()) {
        if (!isValidSaveFilename(QString::fromStdU16String(part.u16string()))) return {};
    }
    const QFileInfo target(path);
    const auto format = contracts::imageFormatForExtension(target.suffix().toLower().toStdString());
    if (!format || (services_.settings && !services_.settings->isStoragePathAllowed(output, true))) return {};
    const auto bytes = services_.imageCodec->encode(image, *format, cfg.save_quality, cfg.save_write_exif);
    if (bytes.empty()) return {};
    const auto encoded = QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()), bytes.size());

    QString adjustedPath = path;
    const bool replace = cfg.save_quick_conflict == 0;
    for (int index = 1;; ++index) {
        if (ui::writePreparedSaveExport(adjustedPath, encoded, replace).isEmpty()) break;
        if (replace || !QFileInfo(adjustedPath).isFile()) return {};
        adjustedPath = target.dir().filePath(QStringLiteral("%1_%2.%3").arg(target.baseName()).arg(index).arg(target.suffix()));
    }
    lastQuickSavedPath_ = adjustedPath;
    ui::copySavedExportToClipboard(adjustedPath, cfg.save_after_actions);
    if (cfg.save_quick_notification && trayIcon_ && trayIcon_->isVisible())
        trayIcon_->showMessage(QStringLiteral("PixelPin"), QStringLiteral("已保存：%1").arg(QDir::toNativeSeparators(adjustedPath)),
                               QSystemTrayIcon::Information, 3500);
    emit quickSaveCompleted(adjustedPath);
    return adjustedPath;
}

}  // namespace pixelpin::app
