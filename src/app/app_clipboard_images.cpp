#include "app_controller.hpp"

#include <cmath>
#include <filesystem>
#include <limits>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMimeData>
#include <QPromise>
#include <QScreen>
#include <QUrl>

#ifdef _WIN32
#include <windows.h>
#endif

#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/save_export_job.hpp"

namespace swooframe::app {
namespace {

std::optional<quint32> windowsClipboardSequence() {
#ifdef _WIN32
    if (QApplication::platformName() == QStringLiteral("windows")) return GetClipboardSequenceNumber();
#endif
    return std::nullopt;
}

struct ClipboardCacheFile {
    QString path;
    QString canonicalPath;
    QByteArray png;
    qint64 size = 0;
    QDateTime lastModified;
    bool published = false;

    ~ClipboardCacheFile() {
        if (published) return;
        const QFileInfo info(path);
        if (info.isFile() && info.canonicalFilePath() == canonicalPath &&
            info.size() == size && info.lastModified() == lastModified) QFile::remove(path);
    }
};

QString clipboardExtension(int mode, const contracts::ImageBuffer& image) {
    switch (mode) {
    case 0: return QStringLiteral("png");
    case 1: return QStringLiteral("jpg");
    case 2: return QStringLiteral("webp");
    case 3: return QStringLiteral("bmp");
    case 7: return QStringLiteral("avif");
    case 4: return image.hasTransparency() ? QStringLiteral("png") : QString{};
    default: return {};
    }
}

QImage clipboardImage(const contracts::ImageBuffer& image) {
    if (image.empty()) return {};
    return QImage(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888).copy();
}

QString clipboardFilePath(const QString& extension, const contracts::SettingsData& settings,
                         SaveFilenameContext context, const contracts::ImageBuffer& image,
                         const contracts::ISettingsStore& store) {
    QString pattern = QString::fromStdString(settings.save_manual_template);
    if (pattern.isEmpty()) pattern = QStringLiteral("Swooframe_$yyyy-MM-dd_HH-mm-ss$.png");
    const auto slash = std::max(pattern.lastIndexOf(u'/'), pattern.lastIndexOf(u'\\'));
    const auto dot = pattern.lastIndexOf(u'.');
    if (dot > slash + 1) pattern.truncate(dot);
    context.imageSize = QSize(image.width(), image.height());
    const QString rendered = expandSaveTemplate(pattern + u'.' + extension, extension, context);
    if (!isValidSaveFilename(rendered)) return {};
    const auto path = store.storagePolicy().dataDirectory / "clipboard" / rendered.toStdU16String();
    return store.isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

std::shared_ptr<ClipboardCacheFile> stageClipboardFile(const QString& requested, const contracts::ImageBuffer& image,
                                                      const contracts::IImageCodec& codec, int quality, bool writeExif) {
    const QFileInfo original(requested);
    const auto extension = original.suffix();
    const auto format = contracts::imageFormatForExtension(extension.toStdString());
    if (!format) return {};
    const auto encoded = codec.encode(image, *format, quality, writeExif);
    if (encoded.empty()) return {};
    const auto bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(encoded.data()), encoded.size());
    QString path = requested;
    for (int index = 1; !ui::writePreparedSaveExport(path, bytes, false).isEmpty(); ++index) {
        if (!QFileInfo(path).isFile()) return {};
        path = original.dir().filePath(QStringLiteral("%1_%2.%3").arg(original.baseName()).arg(index).arg(extension));
    }
    const QFileInfo staged(path);
    auto result = std::make_shared<ClipboardCacheFile>();
    result->path = path;
    result->canonicalPath = staged.canonicalFilePath();
    result->size = staged.size();
    result->lastModified = staged.lastModified();
    if (*format == contracts::EncodedImageFormat::Png) result->png = QByteArray(bytes.constData(), bytes.size());
    return result;
}

void publishImage(const QImage& image, const std::shared_ptr<ClipboardCacheFile>& file = {}) {
    auto* mime = new QMimeData;
    mime->setImageData(image);
    if (file) {
        file->published = true;
        mime->setUrls({QUrl::fromLocalFile(file->path)});
        if (!file->png.isEmpty()) mime->setData(QStringLiteral("image/png"), file->png);
    }
    QApplication::clipboard()->setMimeData(mime);
}

}  // namespace

void AppController::onClipboardChanged() {
    // The Windows notification for a write can arrive after a new copy has already started.
    if (!clipboardSequence_ || !clipboardContentStillCurrent()) invalidateClipboardIntent();
}

bool AppController::clipboardContentStillCurrent() const {
    return !clipboardSequence_ || windowsClipboardSequence() == clipboardSequence_;
}

void AppController::invalidateClipboardIntent() {
    pasteAfterCopyTimer_.stop();
    clipboardSequence_ = windowsClipboardSequence();
    ++clipboardGeneration_;
    if (clipboardOcr_) {
        clipboardOcr_->request_stop();
        clipboardOcr_.reset();
    }
}

bool AppController::copyClipboardImage(const contracts::ImageBuffer& image, bool report, bool pasteAfterCopy) {
    if (image.empty() || !QApplication::clipboard()) return false;
    invalidateClipboardIntent();
    const auto generation = clipboardGeneration_;
    const auto settings = currentSettings();
    const QString extension = clipboardExtension(settings.clipboard_image_file_format, image);
    const auto afterCopy = [this, report, pasteAfterCopy, size = QSize(image.width(), image.height())]() {
        clipboardSequence_ = windowsClipboardSequence();
        if (report) showTrayMessage(QStringLiteral("已复制 %1 × %2 像素截图").arg(size.width()).arg(size.height()));
        if (pasteAfterCopy && !exitPending_ && currentSettings().capture_paste_after_copy)
            pasteAfterCopyTimer_.start(300);
    };
    if (extension.isEmpty()) {
        publishImage(clipboardImage(image));
        afterCopy();
        return true;
    }
    if (!services_.settings || !services_.imageCodec) return false;
    const QString path = clipboardFilePath(extension, settings, captureSaveContext_, image, *services_.settings);
    if (path.isEmpty()) return false;

    using FileResult = std::shared_ptr<ClipboardCacheFile>;
    auto* watcher = new QFutureWatcher<FileResult>(this);
    connect(watcher, &QFutureWatcher<FileResult>::finished, this,
        [this, watcher, generation, image = clipboardImage(image), afterCopy]() {
            const auto result = watcher->result();
            watcher->deleteLater();
            if (generation != clipboardGeneration_ || !clipboardContentStillCurrent()) return;
            if (result) {
                publishImage(image, result);
                afterCopy();
            } else {
                showTrayMessage(QStringLiteral("复制图像为文件失败"), QSystemTrayIcon::Warning);
            }
        });
    QPromise<FileResult> promise;
    promise.start();
    watcher->setFuture(promise.future());
    captureSavePool_.start([promise = std::move(promise), path, image, codec = services_.imageCodec,
                            quality = settings.save_quality, writeExif = settings.save_write_exif]() mutable {
        FileResult result;
        try { result = stageClipboardFile(path, image, *codec, quality, writeExif); }
        catch (...) { qWarning("Swooframe: failed to encode clipboard image"); }
        promise.addResult(std::move(result));
        promise.finish();
    });
    return true;
}

contracts::ImageBuffer AppController::scaleCopyForDisplay(const contracts::ImageBuffer& image,
                                                           const contracts::PixelRect& selection, int targetPercent) const {
    if (image.empty() || targetPercent <= 0) return {};
    const auto* primary = QGuiApplication::primaryScreen();
    double dpr = primary ? primary->devicePixelRatio() : 1.0;
    if (activeCapture_ && selection.isValid()) {
        const auto& frames = activeCapture_->snapshot().frames;
        const contracts::PixelPoint center{
            static_cast<int32_t>((2LL * selection.x + selection.width - 1) / 2),
            static_cast<int32_t>((2LL * selection.y + selection.height - 1) / 2)
        };
        const contracts::DisplayGeometry* selected = nullptr;
        int64_t bestOverlap = 0;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto& frame : frames) {
            const auto& display = frame.display;
            if (display.physical.contains(center)) {
                selected = &display;
                break;
            }
            const auto overlap = display.physical.intersection(selection);
            const int64_t area = overlap ? static_cast<int64_t>(overlap->width) * overlap->height : 0;
            const double distance = std::hypot(display.physical.x + display.physical.width / 2.0 - center.x,
                                               display.physical.y + display.physical.height / 2.0 - center.y);
            if (area > bestOverlap || (bestOverlap == 0 && distance < bestDistance)) {
                selected = &display;
                bestOverlap = area;
                bestDistance = distance;
            }
        }
        if (selected && selected->dpr > 0) dpr = selected->dpr;
    }
    const double target = targetPercent / 100.0;
    if (dpr <= target) return {};
    const double ratio = target / dpr;
    const QSize size = QSizeF(image.width() * ratio, image.height() * ratio).toSize().expandedTo(QSize(1, 1));
    if (size == QSize(image.width(), image.height())) return {};
    const auto reduced = clipboardImage(image).scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return contracts::ImageBuffer::fromRaw(reduced.constBits(), reduced.width(), reduced.height(), reduced.bytesPerLine());
}

}  // namespace swooframe::app
