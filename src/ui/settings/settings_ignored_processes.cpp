#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace swooframe::ui {
namespace {

QStringList parseProcesses(const QString& text) {
    for (const auto ch : text) {
        if (ch.unicode() < 32) return {};
    }
    QStringList result;
    QSet<QString> seen;
    for (auto name : text.split(u',')) {
        name = name.trimmed();
        for (const auto quote : {u'"', u'\''}) {
            while (name.startsWith(quote)) name.removeFirst();
            while (name.endsWith(quote)) name.chop(1);
        }
        auto key = name.toCaseFolded().replace(u'\\', u'/');
        if (key.isEmpty() || seen.contains(key)) continue;
        seen.insert(std::move(key));
        result.push_back(std::move(name));
    }
    return result;
}

QStringList runningProcesses() {
    QStringList names;
#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"

#ifdef _WIN32
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return names;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    QSet<QString> seen;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == GetCurrentProcessId()) continue;
        const auto name = QString::fromWCharArray(entry.szExeFile).trimmed();
        const auto key = name.toCaseFolded();
        if (!key.endsWith(QStringLiteral(".exe")) || seen.contains(key)) continue;
        seen.insert(key);
        names.push_back(name);
    }
    CloseHandle(snapshot);
    names.sort(Qt::CaseInsensitive);
#endif
    return names;
}

QStringList checkedProcesses(const QListWidget& list) {
    QStringList names;
    for (int i = 0; i < list.count(); ++i) {
        const auto* item = list.item(i);
        if (item->checkState() == Qt::Checked) names.push_back(item->text());
    }
    return names;
}

void populate(QListWidget& list, const QStringList& selected) {
    list.clear();
    QSet<QString> seen;
    for (const auto& name : selected) {
        auto* item = new QListWidgetItem(name, &list);
        item->setCheckState(Qt::Checked);
        seen.insert(name.toCaseFolded());
    }
    for (const auto& name : runningProcesses()) {
        if (seen.contains(name.toCaseFolded())) continue;
        auto* item = new QListWidgetItem(name, &list);
        item->setCheckState(Qt::Unchecked);
    }
}

std::optional<QString> editProcesses(
    QWidget* parent, const QStringList& selected, const QString& effect,
    const QColor& accent, bool dark) {
    GlassDialog dialog(parent, effect, accent, dark);
    dialog.setThemedCaption(true);
    dialog.setObjectName(QStringLiteral("processIgnoreListDialog"));
    dialog.setWindowTitle(QStringLiteral("忽略进程列表"));
    dialog.setMinimumSize(440, 420);
    auto* root = new QVBoxLayout();
    if (needsGlassCaption()) {
        auto* caption = new GlassCaptionBar(&dialog, false);
        dialog.enableGlassWindowFrame(caption, true);
        auto* frame = new QVBoxLayout(&dialog);
        frame->setContentsMargins(0, 0, 0, 0);
        frame->setSpacing(0);
        frame->addWidget(caption);
        root->setContentsMargins(16, 10, 16, 14);
        frame->addLayout(root, 1);
    } else {
        dialog.setLayout(root);
        root->setContentsMargins(16, 14, 16, 14);
    }
    root->setSpacing(10);
    auto* hint = new QLabel(QStringLiteral("勾选当前运行中的程序或手动输入进程文件名（如 acad.exe），在其处于前台时禁用全局鼠标截图："));
    hint->setWordWrap(true);
    root->addWidget(hint);

    auto* entryRow = new QHBoxLayout();
    entryRow->setSpacing(8);
    auto* entry = new QLineEdit();
    entry->setPlaceholderText(QStringLiteral("输入进程名，例如 acad.exe 或 game.exe"));
    auto* add = new QPushButton(QStringLiteral("添加"));
    auto* refresh = new QPushButton(QStringLiteral("刷新进程"));
    entryRow->addWidget(entry, 1);
    entryRow->addWidget(add);
    entryRow->addWidget(refresh);
    root->addLayout(entryRow);

    auto* list = new QListWidget();
    list->setObjectName(QStringLiteral("ignoreProcessListWidget"));
    root->addWidget(list, 1);
    populate(*list, selected);

    auto* buttons = new QHBoxLayout();
    auto* clear = new QPushButton(QStringLiteral("清空全部"));
    auto* cancel = new QPushButton(QStringLiteral("取消"));
    auto* accept = new QPushButton(QStringLiteral("确定"));
    accept->setDefault(true);
    buttons->addWidget(clear);
    buttons->addStretch(1);
    buttons->addWidget(cancel);
    buttons->addWidget(accept);
    root->addLayout(buttons);

    const auto addManual = [entry, list]() {
        const auto names = parseProcesses(entry->text());
        if (names.isEmpty()) return;
        for (const auto& name : names) {
            const auto matches = list->findItems(name, Qt::MatchFixedString);
            auto* item = matches.isEmpty() ? new QListWidgetItem(name) : matches.front();
            if (matches.isEmpty()) list->insertItem(0, item);
            item->setCheckState(Qt::Checked);
        }
        entry->clear();
    };
    QObject::connect(entry, &QLineEdit::returnPressed, &dialog, addManual);
    QObject::connect(add, &QPushButton::clicked, &dialog, addManual);
    QObject::connect(refresh, &QPushButton::clicked, &dialog, [list]() { populate(*list, checkedProcesses(*list)); });
    QObject::connect(clear, &QPushButton::clicked, &dialog, [list]() {
        for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(Qt::Unchecked);
    });
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(accept, &QPushButton::clicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return parseProcesses(checkedProcesses(*list).join(u',')).join(u',');
}

}  // namespace

void SettingsDialogShell::bindIgnoredProcesses(SettingsRows* rows) {
    auto* editor = new QWidget();
    auto* layout = new QHBoxLayout(editor);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* button = new QPushButton(editor);
    button->setObjectName(QStringLiteral("AddAction"));
    button->setProperty("DangerButton", true);
    layout->addWidget(button);
    layout->addStretch(1);
    const auto sync = [this, button, editor]() {
        const auto selected = parseProcesses(QString::fromStdString(data_.global_mouse_ignore_processes));
        button->setText(QStringLiteral("忽略进程列表(%1)").arg(selected.size()));
        const auto formatted = selected.join(u',');
        button->setToolTip(formatted);
        editor->setProperty("settingsValue", formatted);
    };
    sync();
    registerBoundWidget("global_mouse_ignore_processes", editor, sync);
    rows->addRow(QStringLiteral("忽略进程列表"), editor);
    connect(button, &QPushButton::clicked, this, [this, editor, sync]() {
        const auto selected = parseProcesses(QString::fromStdString(data_.global_mouse_ignore_processes));
        const auto edited = editProcesses(
            this, selected, glassEffect(), QColor(QString::fromStdString(data_.theme_color)),
            resolveEffectiveDarkMode(data_.theme_mode));
        if (!edited || *edited == selected.join(u',')) return;
        data_.global_mouse_ignore_processes = edited->toStdString();
        editor->setProperty("settingsValue", *edited);
        notifyFieldMutated();
        sync();
    });
}

}  // namespace swooframe::ui
