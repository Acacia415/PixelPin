#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "custom_shortcut_actions.hpp"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace pixelpin::ui {
namespace {

std::optional<QJsonObject> editAction(QWidget* owner, const QString& material, const QJsonObject& old) {
    GlassDialog dialog(owner, material);
    dialog.setWindowTitle(old.isEmpty() ? QStringLiteral("新增动作") : QStringLiteral("编辑动作"));
    auto* fields = new QFormLayout(&dialog);
    auto* name = new QLineEdit(old.value("name").toString(), &dialog);
    name->setMaxLength(48);
    auto* keyRow = new QWidget(&dialog);
    auto* keyLayout = new QHBoxLayout(keyRow);
    keyLayout->setContentsMargins(0, 0, 0, 0);
    auto* key = new SettingsHotkeyEdit(old.value("shortcut").toString());
    auto* clear = new QPushButton(QStringLiteral("清除"), keyRow);
    keyLayout->addWidget(key, 1);
    keyLayout->addWidget(clear);
    QObject::connect(clear, &QPushButton::clicked, key, &QLineEdit::clear);
    auto* command = new QComboBox(&dialog);
    for (const auto& spec : customCommands) {
        const auto id = QString::fromLatin1(spec.action);
        if (command->findData(id) < 0) command->addItem(QString::fromUtf8(spec.label), id);
    }
    command->setCurrentIndex(qMax(0, command->findData(old.value("command").toString())));
    auto* variant = new QComboBox(&dialog);
    const auto refreshVariants = [command, variant]() {
        variant->clear();
        const auto selected = command->currentData().toString();
        for (const auto& spec : customCommands) {
            if (selected == QLatin1StringView(spec.action))
                variant->addItem(QString::fromUtf8(spec.variantLabel), QString::fromLatin1(spec.variant));
        }
        variant->setEnabled(variant->count() > 1);
    };
    refreshVariants();
    variant->setCurrentIndex(qMax(0, variant->findData(old.value("variant").toString())));
    QObject::connect(command, &QComboBox::currentIndexChanged, &dialog, refreshVariants);
    auto* enabled = new SettingsCheckBox(QStringLiteral("启用动作"), &dialog);
    auto* tray = new SettingsCheckBox(QStringLiteral("加入托盘菜单"), &dialog);
    enabled->setChecked(old.value("enabled").toBool(true));
    tray->setChecked(old.value("show_in_tray").toBool(false));
    auto* error = new QLabel(&dialog);
    error->setWordWrap(true);
    fields->addRow(QStringLiteral("名称"), name);
    fields->addRow(QStringLiteral("快捷键"), keyRow);
    fields->addRow(QStringLiteral("动作"), command);
    fields->addRow(QStringLiteral("子动作"), variant);
    fields->addRow(enabled);
    fields->addRow(tray);
    fields->addRow(error);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    fields->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        if (name->text().trimmed().isEmpty()) {
            error->setText(QStringLiteral("请输入动作名称。"));
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    const auto id = old.value("id").toString(QUuid::createUuid().toString(QUuid::Id128));
    return QJsonObject{{"id", id}, {"name", name->text().trimmed()}, {"shortcut", key->text()},
        {"command", command->currentData().toString()}, {"variant", variant->currentData().toString()},
        {"enabled", enabled->isChecked()}, {"show_in_tray", tray->isChecked()}};
}

}  // namespace

void SettingsDialogShell::addGlobalActionsEditor(SettingsRows* rows) {
    auto* editor = new QWidget();
    editor->setObjectName(QStringLiteral("globalShortcutActions"));
    auto* layout = new QVBoxLayout(editor);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* table = new QTableWidget(0, 4, editor);
    table->setMinimumHeight(145);
    table->setHorizontalHeaderLabels({QStringLiteral("启用"), QStringLiteral("名称"), QStringLiteral("快捷键"), QStringLiteral("动作")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);

    auto* error = new QLabel(editor);
    error->setObjectName(QStringLiteral("globalShortcutActionError"));
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    const auto read = [this]() { return readCustomActions(settingsStore_->shortcutPreferences().globalActions); };
    const auto refresh = [read, table, error]() {
        const int selected = table->currentRow();
        const auto actions = read();
        table->setRowCount(int(actions.size()));
        for (int i = 0; i < int(actions.size()); ++i) {
            const auto action = actions[i].toObject();
            const std::array labels{
                action.value("enabled").toBool(true) ? QStringLiteral("启用") : QStringLiteral("停用"),
                action.value("name").toString(), action.value("shortcut").toString(), customActionLabel(action)};
            for (int col = 0; col < int(labels.size()); ++col) table->setItem(i, col, new QTableWidgetItem(labels[col]));
        }
        if (!actions.isEmpty()) table->selectRow(qBound(0, selected, int(actions.size()) - 1));
        error->clear();
    };

    auto* toolbar = new QHBoxLayout();
    const auto apply = [this, refresh, error](const QJsonArray& actions) {
        auto preferences = settingsStore_->shortcutPreferences();
        preferences.globalActions = actions.isEmpty() ? std::string{} :
            QJsonDocument(actions).toJson(QJsonDocument::Compact).toStdString();
        const auto result = settingsStore_->stage(data_, preferences);
        if (!result.ok) {
            error->setText(result.errorMessage.empty()
                ? QStringLiteral("无法保存动作。请检查快捷键是否有效或有冲突。")
                : QString::fromStdString(result.errorMessage));
            return;
        }
        refresh();
        emit settingsChanged(data_);
    };
    const auto openEditor = [this, read, apply, error](int row) {
        auto actions = read();
        if (row < 0 && actions.size() >= 40) {
            error->setText(QStringLiteral("最多可配置 40 个动作。"));
            return;
        }
        const auto revised = editAction(this, glassEffect(), row < 0 ? QJsonObject{} : actions.at(row).toObject());
        if (!revised) return;
        if (row < 0) actions.append(*revised);
        else actions.replace(row, *revised);
        apply(actions);
    };

    const auto addButton = [this, toolbar](const QString& label, auto callback) {
        auto* button = new QPushButton(label);
        toolbar->addWidget(button);
        connect(button, &QPushButton::clicked, this, callback);
    };
    addButton(QStringLiteral("新增"), [openEditor]() { openEditor(-1); });
    addButton(QStringLiteral("编辑"), [table, openEditor]() {
        if (table->currentRow() >= 0) openEditor(table->currentRow());
    });
    addButton(QStringLiteral("删除"), [table, read, apply]() {
        auto actions = read();
        if (table->currentRow() < 0) return;
        actions.removeAt(table->currentRow());
        apply(actions);
    });
    addButton(QStringLiteral("清除按键"), [table, read, apply]() {
        auto actions = read();
        const int row = table->currentRow();
        if (row < 0) return;
        auto action = actions[row].toObject();
        action.insert("shortcut", QString());
        actions.replace(row, action);
        apply(actions);
    });
    addButton(QStringLiteral("还原动作列表"), [apply]() { apply({}); });
    connect(table, &QTableWidget::cellDoubleClicked, this, [openEditor](int row, int) { openEditor(row); });
    toolbar->addStretch();
    layout->addLayout(toolbar);
    layout->addWidget(error);
    rows->addRow(editor);
    registerBoundWidget("global_shortcut_actions", editor, refresh);
    refresh();
}

}  // namespace pixelpin::ui
