#include "history_screenshots.hpp"
#include "history_center_dialog.hpp"

#include <algorithm>
#include <cmath>

#include <QDateTime>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>

namespace pixelpin::ui {

contracts::ImageBuffer historySelectionImage(const contracts::IPinArchiveStore& store,
                                             const contracts::ScreenshotHistoryEntry& entry) {
    const auto frame = store.readScreenshotFrame(entry);
    if (frame.empty() || !entry.frameBounds.isValid()) return {};
    const auto overlap = entry.frameBounds.intersection(entry.selection);
    if (!overlap) return {};
    const auto sx = qreal(frame.width()) / entry.frameBounds.width;
    const auto sy = qreal(frame.height()) / entry.frameBounds.height;
    const int x0 = int(std::floor((overlap->x - entry.frameBounds.x) * sx));
    const int y0 = int(std::floor((overlap->y - entry.frameBounds.y) * sy));
    const int x1 = int(std::ceil((overlap->right() - entry.frameBounds.x) * sx));
    const int y1 = int(std::ceil((overlap->bottom() - entry.frameBounds.y) * sy));
    return frame.crop({x0, y0, x1 - x0, y1 - y0});
}

void HistoryCenterDialog::populateScreenshots(const QString& query) {
    struct Row {
        contracts::ScreenshotHistoryEntry entry;
        QString label, when;
    };
    std::vector<Row> rows;
    auto history = store_->listScreenshots();
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        const auto id = QString::fromStdString(it->key);
        const auto label = QStringLiteral("%1 × %2").arg(it->selection.width).arg(it->selection.height);
        bool timestampOk = false;
        const auto timestamp = id.section(u'_', 0, 0).toLongLong(&timestampOk);
        const auto when = timestampOk ? QDateTime::fromMSecsSinceEpoch(timestamp).toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString{};
        if ((label + u' ' + when + u' ' + id).contains(query, Qt::CaseInsensitive))
            rows.push_back({std::move(*it), label, when});
    }

    updatePagination(int(rows.size()));
    const auto revision = gridRevision_;
    const int start = page_ * kPageSize;
    const int end = std::min(int(rows.size()), start + kPageSize);
    for (int i = start; i < end; ++i) {
        auto& row = rows[i];
        const auto key = QString::fromStdString(row.entry.key);
        const auto caption = row.when.isEmpty() ? row.label : row.label + u'\n' + row.when;
        auto* item = new QListWidgetItem(caption);
        item->setToolTip(caption);
        item->setData(Qt::UserRole, key);
        grid_->addItem(item);
        pageScreenshots_[row.entry.key] = row.entry;
        thumbnailPool_.start([this, store = store_, entry = std::move(row.entry), revision, item]() {
            const auto cropped = historySelectionImage(*store, entry);
            if (cropped.empty()) return;
            const QImage view(cropped.data(), cropped.width(), cropped.height(), cropped.stride(), QImage::Format_RGBA8888);
            const auto scaled = view.scaled(historyThumbnailSize, Qt::KeepAspectRatio, Qt::SmoothTransformation).copy();
            QMetaObject::invokeMethod(this, [this, revision, item, scaled]() {
                if (gridRevision_ == revision) item->setIcon(QPixmap::fromImage(scaled));
            }, Qt::QueuedConnection);
        });
    }
}

void HistoryCenterDialog::pruneInvalidEntries() {
    const bool pins = pinMode();
    if (!confirmRemoval(pins ? QStringLiteral("清理无法读取的已关闭贴图？") : QStringLiteral("清理无法读取的历史截图？"))) return;
    int removed = 0;
    if (pins) removed = store_->pruneInvalidClosedPins();
    else for (const auto& entry : store_->listScreenshots()) {
        if (historySelectionImage(*store_, entry).empty() && store_->removeScreenshot(entry.key)) ++removed;
    }
    populateGrid();
    statusLabel_->setText(QStringLiteral("已清理 %1 项").arg(removed));
    if (removed > 0) emit archiveChanged();
}

}  // namespace pixelpin::ui
