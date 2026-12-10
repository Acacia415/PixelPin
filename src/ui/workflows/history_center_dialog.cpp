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
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

namespace {

constexpr QSize kThumbIconSize(128, 88);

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

QIcon makeAreaThumbnailIcon(const contracts::PixelRect& area) {
    QPixmap canvas(kThumbIconSize);
    canvas.fill(QColor(QStringLiteral("#eff6ff")));
    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QStringLiteral("#1677ff")), 1.6, Qt::DashLine));
    p.setBrush(QColor(22, 119, 255, 28));
    p.drawRoundedRect(QRectF(18, 14, kThumbIconSize.width() - 36, kThumbIconSize.height() - 28), 5.0, 5.0);
    p.setFont(labelFont(8.5, true));
    p.setPen(QColor(QStringLiteral("#1e40af")));
    p.drawText(canvas.rect(), Qt::AlignCenter, QStringLiteral("%1 × %2").arg(area.width).arg(area.height));
    return QIcon(canvas);
}

}  // namespace

HistoryCenterDialog::HistoryCenterDialog(
    contracts::IPinArchiveStore* archiveStore,
    const QString& glassEffect,
    QWidget* parent)
    : GlassDialog(parent, glassEffect) {
    setObjectName(QStringLiteral("historyCenterDialog"));
    setWindowTitle(QStringLiteral("历史记录与贴图组"));
    resize(690, 500);
    setArchiveStore(archiveStore);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(10);

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);
    kindCombo_ = new QComboBox(this);
    kindCombo_->addItem(QStringLiteral("已归档贴图"), QStringLiteral("pin"));
    kindCombo_->addItem(QStringLiteral("历史截图选区"), QStringLiteral("area"));

    groupCombo_ = new QComboBox(this);
    groupCombo_->setMinimumWidth(130);

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setPlaceholderText(QStringLiteral("搜索名称、贴图组或编号"));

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
    grid_->setGridSize(QSize(148, 126));
    grid_->setSpacing(4);
    root->addWidget(grid_, 1);

    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);
    prevButton_ = new QPushButton(QStringLiteral("上一页"), this);
    nextButton_ = new QPushButton(QStringLiteral("下一页"), this);
    statusLabel_ = new QLabel(this);
    removeButton_ = new QPushButton(QStringLiteral("删除记录"), this);
    restoreButton_ = new QPushButton(QStringLiteral("重贴"), this);
    restoreButton_->setObjectName(QStringLiteral("primary"));

    footer->addWidget(prevButton_);
    footer->addWidget(nextButton_);
    footer->addWidget(statusLabel_);
    footer->addStretch(1);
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
    connect(prevButton_, &QPushButton::clicked, this, [this]() { stepPage(-1); });
    connect(nextButton_, &QPushButton::clicked, this, [this]() { stepPage(1); });
    connect(groupMenu_, &QMenu::aboutToShow, this, &HistoryCenterDialog::rebuildGroupMenu);

    refresh();
}

void HistoryCenterDialog::setArchiveStore(contracts::IPinArchiveStore* archiveStore) {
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

void HistoryCenterDialog::populateGrid() {
    const bool pinMode = (kindCombo_->currentData().toString() == QStringLiteral("pin"));
    groupCombo_->setEnabled(pinMode);
    restoreButton_->setText(pinMode ? QStringLiteral("重贴") : QStringLiteral("恢复选区"));
    removeButton_->setEnabled(false);
    restoreButton_->setEnabled(false);

    const QString query = searchEdit_->text().trimmed();
    grid_->clear();
    pagePins_.clear();
    pageAreas_.clear();

    if (pinMode) {
        const QString groupFilter = groupCombo_->currentData().toString();
        std::vector<contracts::PinArchiveItem> allPins;
        for (const auto& g : store_->listGroups()) {
            if (!groupFilter.isEmpty() && QString::fromStdString(g.id) != groupFilter) continue;
            auto groupItems = store_->loadGroupPins(g.id);
            allPins.insert(allPins.end(), groupItems.begin(), groupItems.end());
        }
        std::vector<contracts::PinArchiveItem> filtered;
        for (const auto& p : allPins) {
            const QString title = p.title.empty() ? QStringLiteral("贴图") : QString::fromStdString(p.title);
            const QString hay = QStringLiteral("%1 %2 %3 %4x%5")
                                    .arg(title, QString::fromStdString(p.groupId), QString::fromStdString(p.id))
                                    .arg(p.image.width()).arg(p.image.height());
            if (query.isEmpty() || hay.contains(query, Qt::CaseInsensitive)) {
                filtered.push_back(p);
            }
        }
        const int totalPages = std::max(1, (static_cast<int>(filtered.size()) + kPageSize - 1) / kPageSize);
        page_ = std::clamp(page_, 0, totalPages - 1);
        prevButton_->setEnabled(page_ > 0);
        nextButton_->setEnabled(page_ + 1 < totalPages);
        statusLabel_->setText(QStringLiteral("%1 项 · %2/%3 页").arg(filtered.size()).arg(page_ + 1).arg(totalPages));

        const int start = page_ * kPageSize;
        const int end = std::min(static_cast<int>(filtered.size()), start + kPageSize);
        for (int i = start; i < end; ++i) {
            const auto& entry = filtered[static_cast<std::size_t>(i)];
            const QString title = entry.title.empty() ? QStringLiteral("贴图") : QString::fromStdString(entry.title);
            const QString caption = QStringLiteral("%1\n[%2]").arg(title, QString::fromStdString(entry.groupId));
            auto* item = new QListWidgetItem(makePinThumbnailIcon(entry.image), caption);
            item->setData(Qt::UserRole, QString::fromStdString(entry.id));
            grid_->addItem(item);
            pagePins_[entry.id] = entry;
        }
    } else {
        std::vector<contracts::PixelRect> filtered;
        for (const auto& area : store_->recentCaptureAreas()) {
            const QString hay = QStringLiteral("%1x%2 (%3,%4)").arg(area.width).arg(area.height).arg(area.x).arg(area.y);
            if (query.isEmpty() || hay.contains(query, Qt::CaseInsensitive)) filtered.push_back(area);
        }
        const int totalPages = std::max(1, (static_cast<int>(filtered.size()) + kPageSize - 1) / kPageSize);
        page_ = std::clamp(page_, 0, totalPages - 1);
        prevButton_->setEnabled(page_ > 0);
        nextButton_->setEnabled(page_ + 1 < totalPages);
        statusLabel_->setText(QStringLiteral("%1 项 · %2/%3 页").arg(filtered.size()).arg(page_ + 1).arg(totalPages));

        const int start = page_ * kPageSize;
        const int end = std::min(static_cast<int>(filtered.size()), start + kPageSize);
        for (int i = start; i < end; ++i) {
            const auto& area = filtered[static_cast<std::size_t>(i)];
            const int localIdx = static_cast<int>(pageAreas_.size());
            pageAreas_.push_back(area);
            auto* item = new QListWidgetItem(
                makeAreaThumbnailIcon(area),
                QStringLiteral("%1 × %2\n(%3, %4)").arg(area.width).arg(area.height).arg(area.x).arg(area.y));
            item->setData(Qt::UserRole, localIdx);
            grid_->addItem(item);
        }
    }
    updateSelectionButtons();
}

void HistoryCenterDialog::updateSelectionButtons() {
    const bool hasSel = (grid_->currentItem() != nullptr);
    const bool pinMode = (kindCombo_->currentData().toString() == QStringLiteral("pin"));
    restoreButton_->setEnabled(hasSel);
    removeButton_->setEnabled(hasSel && pinMode);
}

bool HistoryCenterDialog::restoreSelectedItem() {
    auto* item = grid_->currentItem();
    if (!item) return false;
    const bool pinMode = (kindCombo_->currentData().toString() == QStringLiteral("pin"));
    if (pinMode) {
        const std::string id = item->data(Qt::UserRole).toString().toStdString();
        const auto it = pagePins_.find(id);
        if (it == pagePins_.end()) return false;
        emit pinRestoreRequested(it->second);
        return true;
    }
    const int idx = item->data(Qt::UserRole).toInt();
    if (idx < 0 || static_cast<std::size_t>(idx) >= pageAreas_.size()) return false;
    emit captureAreaRestoreRequested(pageAreas_[static_cast<std::size_t>(idx)]);
    return true;
}

bool HistoryCenterDialog::deleteSelectedItem() {
    auto* item = grid_->currentItem();
    if (!item || kindCombo_->currentData().toString() != QStringLiteral("pin")) return false;
    const std::string id = item->data(Qt::UserRole).toString().toStdString();
    if (!store_->removePin(id)) return false;
    populateGrid();
    return true;
}

}  // namespace pixelpin::ui
