#include "app_controller.hpp"

#include <filesystem>
#include <utility>

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QPromise>

#ifdef _WIN32
#include <windows.h>
#endif

#include "app_auto_save_ledger.hpp"
#include "ui/foundation/native_save_dialog.hpp"
#include "ui/foundation/screenshot_sound.hpp"
#include "ui/overlay/save_export_job.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/workflows/image_edit_window.hpp"

namespace swooframe::app {
namespace {

struct CaptureSaveJob {
    QString path;
    contracts::EncodedImageFormat format = contracts::EncodedImageFormat::Png;
    int quality = 100;
    bool writeExif = false;
    bool replaceExisting = false;
    bool automatic = false;
    bool cleanup = false;
    int cleanupDays = 7;
};

bool allowedSavePath(const QString& path, const contracts::ISettingsStore* store) {
    const std::filesystem::path native(path.toStdU16String());
    if (!native.is_absolute() || (store && !store->isStoragePathAllowed(native, true))) return false;
    for (const auto& part : native.lexically_normal().relative_path()) {
        if (!isValidSaveFilename(QString::fromStdU16String(part.u16string()))) return false;
    }
    return true;
}

std::optional<CaptureSaveJob> captureSaveJob(const contracts::SettingsData& settings, SaveFilenameContext context,
                                              const contracts::ImageBuffer& image, const contracts::ISettingsStore* store,
                                              bool automatic) {
    if (image.empty() || (automatic && !store)) return {};
    QString directory = QString::fromStdString(settings.capture_directory).trimmed();
    if (directory.isEmpty() && store)
        directory = QString::fromStdU16String((store->storagePolicy().dataDirectory / "captures").u16string());
    if (directory.isEmpty()) directory = QDir::tempPath();
    if (automatic) directory = QDir(directory).filePath(QStringLiteral("SwooframeAutoSave"));
    context.imageSize = QSize(image.width(), image.height());
    const auto& pattern = automatic ? settings.save_auto_template : settings.save_quick_template;
    const auto rendered = expandSaveTemplate(QString::fromStdString(pattern), QStringLiteral("png"), context);
    if (rendered.isEmpty()) return {};
    const QString path = QDir::cleanPath(QDir::isAbsolutePath(rendered) ? rendered : QDir(directory).filePath(rendered));
    const auto format = contracts::imageFormatForExtension(QFileInfo(path).suffix().toLower().toStdString());
    if (!format || !allowedSavePath(path, store)) return {};
    const int conflict = automatic ? settings.save_auto_conflict : settings.save_quick_conflict;
    return CaptureSaveJob{path, *format, settings.save_quality, settings.save_write_exif, conflict == 0, automatic,
                          settings.save_auto_cleanup, settings.save_auto_days};
}

QString writeCaptureSave(const CaptureSaveJob& job, const contracts::ImageBuffer& image,
                         const contracts::IImageCodec& codec, const contracts::ISettingsStore* store) {
    std::optional<AutoSaveLedger> ledger;
    if (job.automatic) {
        ledger.emplace(*store);
        if (!ledger->load()) {
            qWarning("Swooframe: failed to read automatic-save ledger");
            return {};
        }
    }
    const auto bytes = codec.encode(image, job.format, job.quality, job.writeExif);
    if (bytes.empty()) return {};
    const auto encoded = QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const QFileInfo target(job.path);
    QString path = job.path;
    int index = 0;
    for (;;) {
        if (!allowedSavePath(path, store)) return {};
        const bool replacing = job.replaceExisting && QFileInfo(path).isFile();
        const bool track = ledger && (!replacing || ledger->owns(path));
        if (ui::writePreparedSaveExport(path, encoded, replacing).isEmpty()) {
            if (ledger) {
                if (track) ledger->record(path);
                if (job.cleanup) ledger->removeExpiredFiles(job.cleanupDays);
                if (!ledger->save()) qWarning("Swooframe: failed to update automatic-save ledger");
            }
            return path;
        }
        if (replacing || !QFileInfo(path).isFile()) return {};
        if (!job.replaceExisting)
            path = target.dir().filePath(QStringLiteral("%1_%2.%3").arg(target.baseName()).arg(++index).arg(target.suffix()));
    }
}

}  // namespace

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
    if (!services_.imageCodec) return {};
    const auto settings = currentSettings();
    const auto job = captureSaveJob(settings, captureSaveContext_, image, services_.settings.get(), false);
    if (!job) return {};
    const QString path = writeCaptureSave(*job, image, *services_.imageCodec, services_.settings.get());
    if (!path.isEmpty()) completeQuickSave(path, settings);
    return path;
}

bool AppController::queueQuickSave(const contracts::ImageBuffer& image) {
    if (!services_.imageCodec) return false;
    const auto settings = currentSettings();
    const auto job = captureSaveJob(settings, captureSaveContext_, image, services_.settings.get(), false);
    if (!job) return false;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, settings]() {
        const QString path = watcher->result();
        watcher->deleteLater();
        if (!path.isEmpty()) completeQuickSave(path, settings);
        else showTrayMessage(QStringLiteral("快速保存失败"), QSystemTrayIcon::Warning);
    });
    QPromise<QString> promise;
    promise.start();
    watcher->setFuture(promise.future());
    captureSavePool_.start([promise = std::move(promise), job = *job, image,
                            codec = services_.imageCodec, store = services_.settings.get()]() mutable {
        QString path;
        try { path = writeCaptureSave(job, image, *codec, store); }
        catch (...) { qWarning("Swooframe: failed to write quick save"); }
        promise.addResult(std::move(path));
        promise.finish();
    });
    return true;
}

void AppController::queueAutomaticSave(const contracts::ImageBuffer& image, int actionFlags) {
    const auto settings = currentSettings();
    if (!services_.imageCodec || !settings.save_auto_enabled || (settings.save_auto_types & actionFlags) == 0) return;
    const auto job = captureSaveJob(settings, captureSaveContext_, image, services_.settings.get(), true);
    if (!job) return;
    captureSavePool_.start([job = *job, image, codec = services_.imageCodec, store = services_.settings.get()]() {
        try { (void)writeCaptureSave(job, image, *codec, store); }
        catch (...) { qWarning("Swooframe: failed to write automatic save"); }
    });
}

void AppController::completeQuickSave(const QString& path, const contracts::SettingsData& settings) {
    lastQuickSavedPath_ = path;
    if (interactiveUi_) ui::playScreenshotSound(settings.capture_sound_timing, ui::ScreenshotSoundTiming::QuickSaved);
    ui::copySavedExportToClipboard(path, settings.save_after_actions);
    if (settings.save_quick_notification && trayIcon_ && trayIcon_->isVisible()) {
        showTrayMessage(QStringLiteral("已保存：%1").arg(QDir::toNativeSeparators(path)));
        quickSaveNotice_ = QuickSaveNotice{path, settings.save_quick_notification_action, {}};
        quickSaveNotice_->shown.start();
    }
    emit quickSaveCompleted(path);
}

void AppController::showTrayMessage(const QString& message, QSystemTrayIcon::MessageIcon icon, int milliseconds) {
    quickSaveNotice_.reset();
    if (trayIcon_ && trayIcon_->isVisible())
        trayIcon_->showMessage(QStringLiteral("Swooframe"), message, icon, milliseconds);
}

void AppController::handleQuickSaveNotice() {
    const auto notice = std::exchange(quickSaveNotice_, std::nullopt);
    if (!notice || notice->shown.hasExpired(30'000) || !QFileInfo(notice->path).isFile()) return;
    if (notice->action == 0) {
        if (!ui::revealNativeSavedFile(notice->path)) showTrayMessage(QStringLiteral("无法定位已保存的文件"), QSystemTrayIcon::Warning);
    } else {
        ui::copySavedExportToClipboard(notice->path, notice->action == 1 ? 1 : 2);
    }
}

}  // namespace swooframe::app
