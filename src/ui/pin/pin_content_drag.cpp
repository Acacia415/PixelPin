#include "ui/pin/pin_image_identity.hpp"
#include "ui/pin/pin_window.hpp"

#include <algorithm>

#include <QCryptographicHash>
#include <QDir>
#include <QDrag>
#include <QMimeData>
#include <QPainter>
#include <QSaveFile>
#include <QUrl>
#include <QtEndian>

namespace pixelpin::ui {

QByteArray pinImageDigest(const QImage& image) {
    if (image.isNull()) return {};
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    const quint32 dimensions[]{qToLittleEndian(quint32(rgba.width())), qToLittleEndian(quint32(rgba.height()))};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(dimensions), sizeof(dimensions)));
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(rgba.constBits()), rgba.sizeInBytes()));
    return hash.result();
}

namespace {

QPixmap dragPreview(const QImage& image) {
    const QPixmap full = QPixmap::fromImage(image);
    constexpr int maxSide = 256;
    const int largest = std::max(full.width(), full.height());
    if (largest <= maxSide) return full;
    const QSize size(std::max(1, int(qint64(full.width()) * maxSide / largest)),
                     std::max(1, int(qint64(full.height()) * maxSide / largest)));
    QPixmap scaled(size);
    scaled.fill(Qt::transparent);
    QPainter painter(&scaled);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setOpacity(0.8);
    painter.drawPixmap(scaled.rect(), full);
    return scaled;
}

QUrl writeDragPng(const QImage& image, const QImage& base, const contracts::ISettingsStore& settings) {
    const QByteArray digest = pinImageDigest(base).toHex().left(12);
    const auto folder = settings.storagePolicy().dataDirectory / "drag-export";
    const auto path = folder / ("PixelPin_drag_" + digest.toStdString() + ".png");
    if (!settings.isStoragePathAllowed(path, true)) return {};
    const QString fileName = QString::fromStdU16String(path.u16string());
    if (!QDir().mkpath(QString::fromStdU16String(folder.u16string()))) return {};
    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit()) return {};
    return QUrl::fromLocalFile(fileName);
}

}  // namespace

void PinWindow::startContentDrag() {
    if (closed_ || findChild<QDrag*>(QStringLiteral("pinContentDrag"), Qt::FindDirectChildrenOnly)) return;
    const QImage image = exportImage();
    if (image.isNull()) return;
    auto* drag = new QDrag(this);
    drag->setObjectName(QStringLiteral("pinContentDrag"));
    auto* mime = new QMimeData;
    const QString selected = ocrLayer_.selectedText();
    if (!selected.isEmpty()) {
        mime->setText(selected);
    } else {
        mime->setImageData(image);
        if (settingsStore_) {
            const QUrl file = writeDragPng(image, baseImage_, *settingsStore_);
            if (file.isValid()) mime->setUrls({file});
        }
    }
    drag->setMimeData(mime);
    const QPixmap preview = dragPreview(image);
    drag->setPixmap(preview);
    drag->setHotSpot(QPoint(preview.width() / 2, preview.height() / 2));
    const QPointer<QDrag> active(drag);
    drag->exec(Qt::CopyAction | Qt::MoveAction);
    if (active) {
        active->setObjectName({});
        active->deleteLater();
    }
}

}  // namespace pixelpin::ui
