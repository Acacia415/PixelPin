#include "history_center_dialog.hpp"

#include <algorithm>

#include <QActionGroup>
#include <QComboBox>
#include <QDateTime>
#include <QInputDialog>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QUuid>

namespace swooframe::ui {

QString HistoryCenterDialog::activeGroupId() const {
    for (const auto& group : store_->listGroups()) {
        if (group.active) return QString::fromStdString(group.id);
    }
    return QStringLiteral("default");
}

bool HistoryCenterDialog::createPinGroup(const QString& groupId, const QString& displayName) {
    const auto id = groupId.trimmed();
    const auto name = displayName.trimmed().isEmpty() ? id : displayName.trimmed();
    if (id.isEmpty() || !store_->upsertGroup({id.toStdString(), name.toStdString(), false})) return false;
    refresh();
    return true;
}

bool HistoryCenterDialog::activatePinGroup(const QString& groupId) {
    const auto target = groupId.trimmed().toStdString();
    auto groups = store_->listGroups();
    const auto it = std::ranges::find(groups, target, &contracts::PinGroup::id);
    if (it == groups.end()) return false;
    if (it->active) return true;
    it->active = true;
    if (!store_->upsertGroup(*it)) return false;
    refresh();
    emit activeGroupChanged(QString::fromStdString(target));
    return true;
}

bool HistoryCenterDialog::renamePinGroup(const QString& groupId, const QString& name) {
    const auto target = groupId.trimmed().toStdString();
    auto groups = store_->listGroups();
    const auto it = std::ranges::find(groups, target, &contracts::PinGroup::id);
    if (it == groups.end() || name.trimmed().isEmpty()) return false;
    it->name = name.trimmed().toStdString();
    it->updatedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    if (!store_->upsertGroup(*it)) return false;
    refresh();
    return true;
}

bool HistoryCenterDialog::clearPinGroup(const QString& groupId) {
    if (!store_->clearGroup(groupId.toStdString())) return false;
    emit groupMembersChanged(groupId, {});
    refresh();
    emit archiveChanged();
    return true;
}

bool HistoryCenterDialog::deletePinGroup(const QString& groupId, std::optional<QString> moveTo) {
    const auto id = groupId.trimmed();
    const auto before = activeGroupId();
    if (!store_->deleteGroup(id.toStdString(), moveTo ? std::optional(moveTo->toStdString()) : std::nullopt)) return false;
    emit groupMembersChanged(id, moveTo.value_or(QString{}));
    const auto active = activeGroupId();
    if (before != active) emit activeGroupChanged(active);
    refresh();
    emit archiveChanged();
    return true;
}

bool HistoryCenterDialog::moveHistoryPin(const QString& pinId, const QString& groupId) {
    if (!store_->assignPinToGroup(pinId.toStdString(), groupId.toStdString())) return false;
    refresh();
    return true;
}

void HistoryCenterDialog::rebuildGroupMenu() {
    groupMenu_->clear();
    const auto groups = store_->listGroups();
    const auto active = activeGroupId();
    const auto filter = groupCombo_->currentData().toString();
    const auto target = filter.isEmpty() ? active : filter;
    connect(groupMenu_->addAction(QStringLiteral("新建贴图组")), &QAction::triggered, this, [this]() {
        bool ok = false;
        const auto name = QInputDialog::getText(this, QStringLiteral("新建贴图组"),
                                                QStringLiteral("名称"), QLineEdit::Normal, {}, &ok).trimmed();
        if (ok && (name.isEmpty() || !createPinGroup(QUuid::createUuid().toString(QUuid::Id128), name)))
            statusLabel_->setText(QStringLiteral("无法创建贴图组，请检查组名称"));
    });

    auto* switchMenu = groupMenu_->addMenu(QStringLiteral("切换活跃组"));
    auto* switchActions = new QActionGroup(switchMenu);
    for (const auto& group : groups) {
        const auto id = QString::fromStdString(group.id);
        auto* action = switchMenu->addAction(QString::fromStdString(group.name));
        switchActions->addAction(action);
        action->setCheckable(true);
        action->setChecked(id == active);
        connect(action, &QAction::triggered, this, [this, id]() { activatePinGroup(id); });
    }

    const auto selectedGroup = std::ranges::find(groups, target.toStdString(), &contracts::PinGroup::id);
    if (selectedGroup == groups.end()) return;
    const auto selectedName = QString::fromStdString(selectedGroup->name);
    connect(groupMenu_->addAction(QStringLiteral("重命名所选组")), &QAction::triggered, this, [this, target, selectedName]() {
        bool ok = false;
        const auto updated = QInputDialog::getText(this, QStringLiteral("重命名贴图组"),
                                                   QStringLiteral("名称"), QLineEdit::Normal, selectedName, &ok);
        if (ok && !renamePinGroup(target, updated)) statusLabel_->setText(QStringLiteral("无法重命名贴图组，请检查组名称"));
    });
    connect(groupMenu_->addAction(QStringLiteral("清空所选组")), &QAction::triggered, this, [this, target]() {
        if (confirmRemoval(QStringLiteral("清空此组的桌面贴图和已关闭历史？")) && !clearPinGroup(target))
            statusLabel_->setText(QStringLiteral("无法清空贴图组"));
    });

    if (target != QStringLiteral("default")) {
        connect(groupMenu_->addAction(QStringLiteral("删除所选组")), &QAction::triggered, this, [this, groups, target]() {
            QStringList labels, keys;
            for (const auto& group : groups) {
                const auto id = QString::fromStdString(group.id);
                if (id == target) continue;
                labels.append(QStringLiteral("移至 %1").arg(QString::fromStdString(group.name)));
                keys.append(id);
            }
            labels.append(QStringLiteral("删除组及其中的贴图"));
            bool ok = false;
            const auto chosen = QInputDialog::getItem(this, QStringLiteral("删除贴图组"),
                                                       QStringLiteral("处理组内贴图"), labels, 0, false, &ok);
            if (!ok) return;
            const auto index = labels.indexOf(chosen);
            if (index < 0) return;
            const bool discard = index == keys.size();
            if (discard && !confirmRemoval(QStringLiteral("删除此组及全部桌面贴图和已关闭历史？"))) return;
            if (!deletePinGroup(target, discard ? std::nullopt : std::optional(keys[index])))
                statusLabel_->setText(QStringLiteral("无法删除贴图组"));
        });
    }

    const auto* item = grid_->currentItem();
    if (!pinMode() || !item || !item->isSelected()) return;
    const auto key = item->data(Qt::UserRole).toString();
    auto* moveMenu = groupMenu_->addMenu(QStringLiteral("将所选贴图移至"));
    for (const auto& group : groups) {
        const auto groupId = QString::fromStdString(group.id);
        connect(moveMenu->addAction(QString::fromStdString(group.name)), &QAction::triggered, this, [this, key, groupId]() {
            if (!moveHistoryPin(key, groupId)) statusLabel_->setText(QStringLiteral("无法移动贴图"));
        });
    }
}

}  // namespace swooframe::ui
