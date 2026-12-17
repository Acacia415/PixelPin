#include "history_center_dialog.hpp"
#include "history_screenshots.hpp"

#include <utility>

#include <QImage>
#include <QListWidgetItem>
#include <QPixmap>

namespace swooframe::ui {

void HistoryCenterDialog::cancelThumbnailJobs() {
    ++gridRevision_;
    thumbnailPool_.clear();
}

void HistoryCenterDialog::queueThumbnail(QListWidgetItem* item, std::function<contracts::ImageBuffer()> read) {
    const auto revision = gridRevision_.load();
    thumbnailPool_.start([this, item, revision, read = std::move(read)] {
        if (gridRevision_ != revision) return;
        contracts::ImageBuffer image;
        try {
            image = read();
        } catch (...) {
            return;
        }
        if (image.empty() || gridRevision_ != revision) return;
        const QImage view(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
        auto thumbnail = view.scaled(historyThumbnailSize, Qt::KeepAspectRatio, Qt::SmoothTransformation).copy();
        QMetaObject::invokeMethod(this, [this, item, revision, thumbnail = std::move(thumbnail)] {
            if (gridRevision_ == revision) item->setIcon(QPixmap::fromImage(thumbnail));
        }, Qt::QueuedConnection);
    });
}

}  // namespace swooframe::ui
