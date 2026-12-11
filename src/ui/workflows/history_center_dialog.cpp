#include "ui/workflows/history_center_dialog.hpp"

#include <algorithm>

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QInputDialog>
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

namespace pixelpin::ui {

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

QString pinDate(const contracts::PinArchiveItem& pin) {
    if (!pin.closedAtEpochNs) return {};
    return QDateTime::fromMSecsSinceEpoch(*pin.closedAtEpochNs / 1'000'000).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

}  // namespace

HistoryCenterDialog::HistoryCenterDialog(
    contracts::IPinArchiveStore* archiveStore,
    const QString& glassEffect,
    QWidget* parent)
    : GlassDialog(parent, glassEffect) {
    setObjectName(QStringLiteral("historyCenterDialog"));
    setWindowTitle(QStringLiteral("历史记录"));
    thumbnailPool_.setMaxThreadCount(1);
    resize(690, 500);
    setArchiveStore(archiveStore);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(10);

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);
    kindCombo_ = new QComboBox(this);
    kindCombo_->addItem(QStringLiteral("已关闭贴图"), QStringLiteral("pin"));
    kindCombo_->addItem(QStringLiteral("历史截图"), QStringLiteral("screenshot"));

    groupCombo_ = new QComboBox(this);
    groupCombo_->setMinimumWidth(130);

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setPlaceholderText(QStringLiteral("搜索名称、时间或编号"));

    groupMenu_ = new QMenu(this);
    manageButton_ = new QPushButton(QStringLiteral("贴图组"), this);
    manageButton_->setMenu(groupMenu_);

    filterRow->addWidget(kindCombo_);
    filterRow->addWidget(groupCombo_);
    filterRow->addWidget(searchEdit_, 1);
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
    footer->setSpacing(8);
    prevButton_ = new QPushButton(QStringLiteral("上一页"), this);
    nextButton_ = new QPushButton(QStringLiteral("下一页"), this);
    statusLabel_ = new QLabel(this);
    pruneButton_ = new QPushButton(QStringLiteral("清理失效项"), this);
    removeButton_ = new QPushButton(QStringLiteral("删除记录"), this);
    restoreButton_ = new QPushButton(QStringLiteral("重贴"), this);
    restoreButton_->setObjectName(QStringLiteral("primary"));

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
    thumbnailPool_.clear();
    thumbnailPool_.waitForDone();
}

void HistoryCenterDialog::setArchiveStore(contracts::IPinArchiveStore* archiveStore) {
    ++gridRevision_;
    thumbnailPool_.clear();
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

QString HistoryCenterDialog::activeGroupId() const {
    for (const auto& g : store_->listGroups()) {
        if (g.active) return QString::fromStdString(g.id);
    }
    return QStringLiteral("default");
}

bool HistoryCenterDialog::createPinGroup(const QString& groupId, const QString& displayName) {
    const QString cleanId = groupId.trimmed();
    const QString cleanName = displayName.trimmed().isEmpty() ? cleanId : displayName.trimmed();
    if (cleanId.isEmpty()) return false;
    contracts::PinGroup grp;
    grp.id = cleanId.toStdString();
    grp.name = cleanName.toStdString();
    grp.active = false;
    grp.updatedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    if (!store_->upsertGroup(grp)) return false;
    refresh();
    return true;
}

bool HistoryCenterDialog::activatePinGroup(const QString& groupId) {
    const std::string target = groupId.trimmed().toStdString();
    if (target.empty()) return false;
    bool found = false;
    auto groups = store_->listGroups();
    for (auto& g : groups) {
        if (g.id == target) found = true;
    }
    if (!found) return false;
    for (auto& g : groups) {
        g.active = (g.id == target);
        store_->upsertGroup(g);
    }
    const int idx = groupCombo_->findData(groupId.trimmed());
    if (idx >= 0) groupCombo_->setCurrentIndex(idx);
    refresh();
    emit activeGroupChanged(groupId.trimmed());
    return true;
}

bool HistoryCenterDialog::deletePinGroup(const QString& groupId) {
    const QString clean = groupId.trimmed();
    if (clean.isEmpty() || clean == QStringLiteral("default")) return false;
    const bool wasActive = (activeGroupId() == clean);
    if (!store_->deleteGroup(clean.toStdString())) return false;
    if (wasActive) activatePinGroup(QStringLiteral("default"));
    else refresh();
    return true;
}

void HistoryCenterDialog::rebuildGroupMenu() {
    groupMenu_->clear();
    connect(groupMenu_->addAction(QStringLiteral("新建贴图组...")), &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("新建贴图组"),
                                                   QStringLiteral("贴图组名称："), QLineEdit::Normal, {}, &ok);
        if (ok && !name.trimmed().isEmpty()) {
            const QString id = QStringLiteral("grp_%1").arg(QDateTime::currentMSecsSinceEpoch());
            createPinGroup(id, name.trimmed());
            activatePinGroup(id);
        }
    });
    groupMenu_->addSeparator();
    const QString curActive = activeGroupId();
    for (const auto& g : store_->listGroups()) {
        const QString qid = QString::fromStdString(g.id);
        auto* act = groupMenu_->addAction(QString::fromStdString(g.name));
        act->setCheckable(true);
        act->setChecked(qid == curActive);
        connect(act, &QAction::triggered, this, [this, qid]() { activatePinGroup(qid); });
    }
    const QString selectedFilter = groupCombo_->currentData().toString();
    if (!selectedFilter.isEmpty() && selectedFilter != QStringLiteral("default")) {
        groupMenu_->addSeparator();
        connect(groupMenu_->addAction(QStringLiteral("删除当前筛选组")), &QAction::triggered, this, [this, selectedFilter]() {
            deletePinGroup(selectedFilter);
        });
    }
}

void HistoryCenterDialog::refresh() {
    const QString prevSelected = groupCombo_->currentData().toString();
    groupCombo_->blockSignals(true);
    groupCombo_->clear();
    groupCombo_->addItem(QStringLiteral("全部贴图组"), QString{});
    for (const auto& g : store_->listGroups()) {
        const QString suffix = g.active ? QStringLiteral(" (当前)") : QString{};
        groupCombo_->addItem(QString::fromStdString(g.name) + suffix, QString::fromStdString(g.id));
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
    ++gridRevision_;
    thumbnailPool_.clear();
    grid_->clear();
    pagePins_.clear();
    pageScreenshots_.clear();
    const auto query = searchEdit_->text().trimmed();
    if (!pinMode()) {
        populateScreenshots(query);
        updateSelectionButtons();
        return;
    }

    const auto groupFilter = groupCombo_->currentData().toString();
    std::vector<contracts::PinArchiveItem> filtered;
    for (const auto& group : store_->listGroups()) {
        if (!groupFilter.isEmpty() && QString::fromStdString(group.id) != groupFilter) continue;
        for (auto& pin : store_->loadGroupPins(group.id)) {
            if (!pin.closedAtEpochNs) continue;
            const auto title = pin.title.empty() ? QStringLiteral("贴图") : QString::fromStdString(pin.title);
            const auto searchable = title + u' ' + pinDate(pin) + u' ' + QString::fromStdString(pin.id);
            if (searchable.contains(query, Qt::CaseInsensitive)) filtered.push_back(std::move(pin));
        }
    }
    std::ranges::sort(filtered, std::greater{}, &contracts::PinArchiveItem::closedAtEpochNs);
    updatePagination(int(filtered.size()));
    const int start = page_ * kPageSize;
    const int end = std::min(int(filtered.size()), start + kPageSize);
    for (int i = start; i < end; ++i) {
        auto& pin = filtered[i];
        const auto title = pin.title.empty() ? QStringLiteral("贴图") : QString::fromStdString(pin.title);
        const auto when = pinDate(pin);
        const auto caption = when.isEmpty() ? title : title + u'\n' + when;
        auto* item = new QListWidgetItem(makePinThumbnailIcon(pin.image), caption);
        item->setToolTip(caption);
        item->setData(Qt::UserRole, QString::fromStdString(pin.id));
        grid_->addItem(item);
        const auto id = pin.id;
        pagePins_[id] = std::move(pin);
    }
    updateSelectionButtons();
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
        const auto pin = it->second;
        emit pinRestoreRequested(pin);
        return true;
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
        if (entry == pagePins_.end() || !entry->second.closedAtEpochNs) return false;
        closed = entry->second.closedAtEpochNs;
    }
    if (!confirmRemoval(QStringLiteral("删除选中的历史记录？"))) return false;
    if (!(closed ? store_->discardClosedPin(id, *closed) : store_->removeScreenshot(id))) return false;
    populateGrid();
    emit archiveChanged();
    return true;
}

}  // namespace pixelpin::ui
