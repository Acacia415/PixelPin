#include "ui/overlay/save_export_job.hpp"

#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QUrl>

namespace swooframe::ui {

PreparedSaveExport prepareSaveExport(const QImage& source, const SaveExportOptions& options,
                                     const std::shared_ptr<const contracts::IImageCodec>& codec,
                                     bool preparePreview, const std::function<bool()>& cancelled) {
    if (source.isNull() || cancelled()) return {};
    PreparedSaveExport output;
    if (options.pdf) {
        output.pdf = planSavePdf(source, *options.pdf);
        if (!output.pdf) return {};
        output.bytes = encodeSavePdf(source, *output.pdf, cancelled);
        if (preparePreview && !output.bytes.isEmpty() && !cancelled())
            output.preview = renderSavePdfPreview(source, *output.pdf);
        return output;
    }

    const auto image = options.size == source.size()
        ? source : source.scaled(options.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.isNull() || cancelled()) return {};
    if (codec) {
        const auto format = contracts::imageFormatForExtension(options.format.toStdString());
        if (!format) return {};
        const auto pixels = contracts::ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
        const auto encoded = codec->encode(pixels, *format, options.quality, options.writeExif);
        if (encoded.empty()) return {};
        output.bytes = QByteArray(reinterpret_cast<const char*>(encoded.data()), static_cast<qsizetype>(encoded.size()));
        if (!preparePreview || cancelled()) return output;
        const auto decoded = codec->decode(encoded);
        if (decoded) {
            const QImage pixels(decoded->data(), decoded->width(), decoded->height(), decoded->stride(), QImage::Format_RGBA8888);
            output.preview = pixels.copy();
        }
    } else {
        QBuffer buffer(&output.bytes);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, options.format.toLatin1().constData(), options.quality))
            return {};
        if (preparePreview && !cancelled()) output.preview = QImage::fromData(output.bytes);
    }
    return output;
}

QString writePreparedSaveExport(const QString& path, const QByteArray& bytes, bool replaceExisting) {
    if (bytes.isEmpty()) return QStringLiteral("无法准备导出图像");
    const QDir directory = QFileInfo(path).dir();
    if (!directory.exists() && !QDir().mkpath(directory.absolutePath()))
        return QStringLiteral("无法创建保存目录");
    if (replaceExisting) {
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
            return output.errorString();
    } else {
        QTemporaryFile output(directory.filePath(QStringLiteral(".swooframe-save-XXXXXX")));
        if (!output.open() || output.write(bytes) != bytes.size() || !output.flush()) return output.errorString();
        if (!output.rename(path)) {
            if (QFileInfo::exists(path)) return QStringLiteral("已出现同名文件，请重新确认是否替换");
            return output.errorString();
        }
        output.setAutoRemove(false);
    }
    return {};
}

void copySavedExportToClipboard(const QString& path, int actions) {
    auto* clipboard = QGuiApplication::clipboard();
    if (!clipboard || actions == 0 || path.isEmpty()) return;
    auto* mime = new QMimeData;
    if (actions & 1) mime->setUrls({QUrl::fromLocalFile(path)});
    if (actions & 2) mime->setText(QDir::toNativeSeparators(path));
    clipboard->setMimeData(mime);
}

}  // namespace swooframe::ui
