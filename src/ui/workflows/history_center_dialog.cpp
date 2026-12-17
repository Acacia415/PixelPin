#include "ui/workflows/history_center_dialog.hpp"

#include <algorithm>

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#include "history_screenshots.hpp"

namespace swooframe::ui {

namespace {

constexpr QSize kThumbIconSize = historyThumbnailSize;

QIcon makePinThumbnailIcon(const contracts::ImageBuffer& buf) {
    QPixmap canvas(kThumbIconSize);
    canvas.fill(QColor(QStringLiteral("#eef2f7")));
    if (!buf.empty()) {
        const QImage view(buf.data(), buf.width(), buf.height(), buf.stride(), QImage::Format_RGBA8888);
        const QImage scaled = view.scaled(kThumbIconSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPainter p(&canvas);
        p.drawImage((kThumbIconSize.width() - scaled.width()) / 2,
                    (kThumbIconSize.height() - scaled.height()) / 2,
                    scaled);
    }
    return QIcon(canvas);
}

QString pinDate(int64_t closedAtEpochNs) {
    return QDateTime::fromMSecsSinceEpoch(closedAtEpochNs / 1'000'000).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

}  // namespace

HistoryCenterDialog::HistoryCenterDialog(
    contracts::IPinArchiveStore* archiveStore,
    const QString& glassEffect,
    QWidget* parent)
    : GlassDialog(parent, glassEffect, {}, false) {
    setObjectName(QStringLiteral("historyCenterDialog"));
    setWindowTitle(QStringLiteral("历史记录"));
    thumbnailPool_.setMaxThreadCount(1);
    resize(690, 500);
    setArchiveStore(archiveStore);

    auto* root = new QVBoxLayout(this);
    auto* filterRow = new QHBoxLayout();
    kindCombo_ = new QComboBox(this);
    kindCombo_->addItem(QStringLiteral("已关闭贴图"), QStringLiteral("pin"));
    kindCombo_->addItem(QStringLiteral("历史截图"), QStringLiteral("screenshot"));

    groupCombo_ = new QComboBox(this);
    for (auto* filter : {kindCombo_, groupCombo_}) {
        filter->setStyleSheet(QStringLiteral(
            "QComboBox::drop-down {border:0;width:16px;}"
            "QComboBox::down-arrow {image:url(\":/swooframe/ui/icons/spin-down.svg\");width:9px;height:5px;}"));
    }

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setPlaceholderText(QStringLiteral("搜索名称、时间或编号"));

    groupMenu_ = new QMenu(this);
    manageButton_ = new QPushButton(QStringLiteral("贴图组"), this);
    manageButton_->setMenu(groupMenu_);
    manageButton_->setStyleSheet(QStringLiteral(
        "QPushButton::menu-indicator {subcontrol-origin:padding;subcontrol-position:right center;"
        "image:url(\":/swooframe/ui/icons/spin-down.svg\");width:8px;height:5px;}"));

    filterRow->addWidget(kindCombo_);
    filterRow->addWidget(groupCombo_);
    filterRow->addWidget(searchEdit_);
    filterRow->addWidget(manageButton_);
    root->addLayout(filterRow);

    grid_ = new QListWidget(this);
    grid_->setObjectName(QStringLiteral("historyThumbnailGrid"));
    grid_->setAccessibleName(QStringLiteral("历史缩略图"));
    grid_->setViewMode(QListView::IconMode);
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setIconSize(kThumbIconSize);
    grid_->setGridSize(QSize(148, 122));
    grid_->setSpacing(4);
    root->addWidget(grid_, 1);

    auto* footer = new QHBoxLayout();
    prevButton_ = new QPushButton(QStringLiteral("上一页"), this);
    nextButton_ = new QPushButton(QStringLiteral("下一页"), this);
    statusLabel_ = new QLabel(this);
    pruneButton_ = new QPushButton(QStringLiteral("清理失效项"), this);
    removeButton_ = new QPushButton(QStringLiteral("删除记录"), this);
    restoreButton_ = new QPushButton(QStringLiteral("重贴"), this);

    footer->addWidget(prevButton_);
    footer->addWidget(nextButton_);
    footer->addWidget(statusLabel_);
    footer->addStretch(1);
    footer->addWidget(pruneButton_);
    footer->addWidget(removeButton_);
    footer->addWidget(restoreButton_);
    root->addLayout(footer);

    connect(kindCombo_, &QComboBox::currentIndexChanged, this, [this](int) { page_ = 0; populateGrid(); });
    connect(groupCombo_, &QComboBox::currentIndexChanged, this, [this](int) { page_ = 0; populateGrid(); });
    connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString&) { page_ = 0; populateGrid(); });
    connect(grid_, &QListWidget::itemSelectionChanged, this, &HistoryCenterDialog::updateSelectionButtons);
    connect(grid_, &QListWidget::itemActivated, this, [this](QListWidgetItem*) { restoreSelectedItem(); });
    connect(restoreButton_, &QPushButton::clicked, this, &HistoryCenterDialog::restoreSelectedItem);
    connect(removeButton_, &QPushButton::clicked, this, &HistoryCenterDialog::deleteSelectedItem);
    connect(pruneButton_, &QPushButton::clicked, this, &HistoryCenterDialog::pruneInvalidEntries);
    connect(prevButton_, &QPushButton::clicked, this, [this]() { stepPage(-1); });
    connect(nextButton_, &QPushButton::clicked, this, [this]() { stepPage(1); });
    connect(groupMenu_, &QMenu::aboutToShow, this, &HistoryCenterDialog::rebuildGroupMenu);

    refresh();
}

HistoryCenterDialog::~HistoryCenterDialog() {
    cancelThumbnailJobs();
    thumbnailPool_.waitForDone();
}

void HistoryCenterDialog::setArchiveStore(contracts::IPinArchiveStore* archiveStore) {
    cancelThumbnailJobs();
    thumbnailPool_.waitForDone();
    if (archiveStore) {
        store_ = archiveStore;
        fallbackStore_.reset();
    } else {
        if (!fallbackStore_) fallbackStore_ = std::make_unique<fakes::FakePinArchiveStore>();
        store_ = fallbackStore_.get();
    }
}

void HistoryCenterDialog::showEvent(QShowEvent* event) {
    refresh();
    GlassDialog::showEvent(event);
}

void HistoryCenterDialog::hideEvent(QHideEvent* event) {
    cancelThumbnailJobs();
    GlassDialog::hideEvent(event);
}

void HistoryCenterDialog::refresh() {
    const QString prevSelected = groupCombo_->currentData().toString();
    groupCombo_->blockSignals(true);
    groupCombo_->clear();
    groupCombo_->addItem(QStringLiteral("全部贴图组"), QString{});
    for (const auto& g : store_->listGroups()) {
        groupCombo_->addItem(QString::fromStdString(g.name), QString::fromStdString(g.id));
    }
    const int restoreIdx = groupCombo_->findData(prevSelected);
    groupCombo_->setCurrentIndex(restoreIdx >= 0 ? restoreIdx : 0);
    groupCombo_->blockSignals(false);
    populateGrid();
}

void HistoryCenterDialog::stepPage(int delta) {
    page_ += delta;
    populateGrid();
}

bool HistoryCenterDialog::pinMode() const {
    return kindCombo_->currentData().toString() == QStringLiteral("pin");
}

void HistoryCenterDialog::updatePagination(int count) {
    const int pages = std::max(1, (count + kPageSize - 1) / kPageSize);
    page_ = std::clamp(page_, 0, pages - 1);
    prevButton_->setEnabled(page_ > 0);
    nextButton_->setEnabled(page_ + 1 < pages);
    statusLabel_->setText(QStringLiteral("%1 项 · %2/%3 页").arg(count).arg(page_ + 1).arg(pages));
}

void HistoryCenterDialog::populateGrid() {
    groupCombo_->setEnabled(pinMode());
    cancelThumbnailJobs();
    grid_->clear();
    pagePins_.clear();
    pageScreenshots_.clear();
    const auto query = searchEdit_->text().trimmed();
    if (pinMode()) populatePins(query);
    else populateScreenshots(query);
    updateSelectionButtons();
}

void HistoryCenterDialog::populatePins(const QString& query) {
    const auto groupFilter = groupCombo_->currentData().toString();
    const auto* index = dynamic_cast<const contracts::IClosedPinArchive*>(store_);
    std::vector<PinRow> rows;
    if (index) {
        auto entries = index->listClosedPins(groupFilter.toStdString());
        rows.reserve(entries.size());
        for (auto& entry : entries) rows.push_back({std::move(entry), std::nullopt});
    } else {
        for (const auto& group : store_->listGroups()) {
            if (!groupFilter.isEmpty() && QString::fromStdString(group.id) != groupFilter) continue;
            for (auto& pin : store_->loadGroupPins(group.id)) {
                if (!pin.closedAtEpochNs) continue;
                rows.push_back({{pin.id, pin.groupId, pin.title, *pin.closedAtEpochNs}, std::move(pin)});
            }
        }
        std::ranges::sort(rows, [](const PinRow& left, const PinRow& right) {
            return left.entry.closedAtEpochNs > right.entry.closedAtEpochNs;
        });
    }
    std::erase_if(rows, [&query](const PinRow& row) {
        const auto title = row.entry.title.empty() ? QStringLiteral("贴图") : QString::fromStdString(row.entry.title);
        const auto searchable = title + u' ' + pinDate(row.entry.closedAtEpochNs) + u' ' + QString::fromStdString(row.entry.id);
        return !searchable.contains(query, Qt::CaseInsensitive);
    });
    updatePagination(int(rows.size()));
    const int start = page_ * kPageSize;
    const int end = std::min(int(rows.size()), start + kPageSize);
    for (int i = start; i < end; ++i) {
        auto& row = rows[i];
        const auto title = row.entry.title.empty() ? QStringLiteral("贴图") : QString::fromStdString(row.entry.title);
        const auto when = pinDate(row.entry.closedAtEpochNs);
        const auto caption = when.isEmpty() ? title : title + u'\n' + when;
        auto* item = new QListWidgetItem(caption);
        if (row.cachedPin) item->setIcon(makePinThumbnailIcon(row.cachedPin->image));
        item->setToolTip(caption);
        item->setData(Qt::UserRole, QString::fromStdString(row.entry.id));
        grid_->addItem(item);
        if (index) queueThumbnail(item, [index, entry = row.entry] { return index->readClosedPinThumbnailSource(entry); });
        const auto id = row.entry.id;
        pagePins_[id] = std::move(row);
    }
}

void HistoryCenterDialog::updateSelectionButtons() {
    const bool hasSelection = grid_->currentItem() && grid_->currentItem()->isSelected();
    restoreButton_->setEnabled(hasSelection);
    removeButton_->setEnabled(hasSelection);
}

bool HistoryCenterDialog::restoreSelectedItem() {
    auto* item = grid_->currentItem();
    if (!item || !item->isSelected()) return false;
    const auto id = item->data(Qt::UserRole).toString().toStdString();
    if (pinMode()) {
        const auto it = pagePins_.find(id);
        if (it == pagePins_.end()) return false;
        if (it->second.cachedPin) {
            emit pinRestoreRequested(*it->second.cachedPin);
            return true;
        }
        const auto* index = dynamic_cast<const contracts::IClosedPinArchive*>(store_);
        if (const auto pin = index ? index->readClosedPin(it->second.entry) : std::nullopt) {
            emit pinRestoreRequested(*pin);
            return true;
        }
        statusLabel_->setText(QStringLiteral("历史贴图已丢失或损坏"));
        return false;
    }
    const auto it = pageScreenshots_.find(id);
    if (it == pageScreenshots_.end()) return false;
    const auto image = historySelectionImage(*store_, it->second);
    if (image.empty()) {
        statusLabel_->setText(QStringLiteral("历史截图已丢失或损坏"));
        return false;
    }
    emit screenshotPinRequested(image);
    return true;
}

bool HistoryCenterDialog::confirmRemoval(const QString& text) {
    return QMessageBox::question(this, QStringLiteral("历史记录"), text, QMessageBox::Yes | QMessageBox::No,
                                 QMessageBox::No) == QMessageBox::Yes;
}

bool HistoryCenterDialog::deleteSelectedItem() {
    auto* item = grid_->currentItem();
    if (!item || !item->isSelected()) return false;
    const bool removePin = pinMode();
    const auto id = item->data(Qt::UserRole).toString().toStdString();
    std::optional<int64_t> closed;
    if (removePin) {
        const auto entry = pagePins_.find(id);
        if (entry == pagePins_.end()) return false;
        closed = entry->second.entry.closedAtEpochNs;
    }
    if (!confirmRemoval(QStringLiteral("删除选中的历史记录？"))) return false;
    if (!(closed ? store_->discardClosedPin(id, *closed) : store_->removeScreenshot(id))) return false;
    populateGrid();
    emit archiveChanged();
    return true;
}

}  // namespace swooframe::ui
