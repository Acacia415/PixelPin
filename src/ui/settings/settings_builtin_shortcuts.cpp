#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"
#include "ui/foundation/builtin_key_router.hpp"

#include <array>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QVBoxLayout>

namespace pixelpin::ui {

void SettingsDialogShell::addBuiltinShortcutsEditor(SettingsRows* rows) {
    using namespace contracts;
    auto* editor = new QWidget();
    editor->setObjectName(QStringLiteral("builtinShortcutsEditor"));
    auto* layout = new QVBoxLayout(editor);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* tabs = new QTabWidget(editor);
    layout->addWidget(tabs);
    auto* error = new QLabel(editor);
    error->setWordWrap(true);
    layout->addWidget(error);
    const std::array labels{QStringLiteral("截图"), QStringLiteral("贴图"), QStringLiteral("标注"),
                            QStringLiteral("长截图"), QStringLiteral("编辑窗口")};
    std::array<QFormLayout*, 5> forms{};
    for (int i = 0; i < int(labels.size()); ++i) {
        auto* page = new QWidget(tabs);
        forms[i] = new QFormLayout(page);
        tabs->addTab(page, labels[i]);
    }
    using Entry = std::pair<const BuiltinShortcut*, SettingsHotkeyEdit*>;
    auto entries = std::make_shared<std::vector<Entry>>();
    const auto read = [this]() {
        return QJsonDocument::fromJson(QByteArray::fromStdString(settingsStore_->shortcutPreferences().builtinOverrides)).object();
    };
    const auto value = [](const BuiltinShortcut& spec, const QJsonObject& prefs) {
        return prefs.value(QLatin1StringView(spec.id)).toString(QString::fromLatin1(spec.defaultKey));
    };
    const auto refresh = [entries, read, value, error]() {
        const auto prefs = read();
        for (const auto& [spec, edit] : *entries) {
            const QSignalBlocker blocker(edit);
            edit->setText(value(*spec, prefs));
        }
        error->clear();
    };
    const auto save = [this, refresh, error](const QJsonObject& settings) {
        auto prefs = settingsStore_->shortcutPreferences();
        prefs.builtinOverrides = settings.isEmpty() ? std::string{} :
            QJsonDocument(settings).toJson(QJsonDocument::Compact).toStdString();
        const auto result = settingsStore_->save(data_, prefs);
        refresh();
        if (!result.ok) {
            error->setText(QStringLiteral("无法保存内置快捷键。"));
            return;
        }
        emit settingsChanged(data_);
    };
    const auto modify = [this, read, refresh, value, save, error](const BuiltinShortcut& spec, const QString& key) {
        auto prefs = read();
        if (key == value(spec, prefs)) return;
        QStringList labels;
        std::vector<const BuiltinShortcut*> conflicts;
        if (!key.isEmpty()) {
            for (const auto& other : builtinShortcuts) {
                if (&other == &spec || !(spec.windows & other.windows) || value(other, prefs) != key) continue;
                if (other.fixed) {
                    refresh();
                    error->setText(QStringLiteral("此按键是窗口保留键。"));
                    return;
                }
                labels.push_back(QString::fromUtf8(other.label));
                conflicts.push_back(&other);
            }
        }
        if (!conflicts.empty() && QMessageBox::question(this, QStringLiteral("快捷键冲突"),
                QStringLiteral("%1 已分配给%2。清除旧绑定并改为当前动作？").arg(key, labels.join(QStringLiteral("、"))),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
            refresh();
            return;
        }
        for (const auto* conflict : conflicts) prefs.insert(QString::fromLatin1(conflict->id), QString());
        const auto id = QString::fromLatin1(spec.id);
        if (key == QLatin1StringView(spec.defaultKey)) prefs.remove(id);
        else prefs.insert(id, key);
        save(prefs);
    };

    for (const auto& spec : builtinShortcuts) {
        auto* row = new QWidget();
        auto* fields = new QHBoxLayout(row);
        fields->setContentsMargins(0, 0, 0, 0);
        auto* key = new SettingsHotkeyEdit(QString::fromLatin1(spec.defaultKey), false);
        key->setObjectName(QString::fromLatin1(spec.id));
        key->setEnabled(!spec.fixed && spec.routedWindows);
        fields->addWidget(key, 1);
        entries->emplace_back(&spec, key);
        if (!spec.fixed && spec.routedWindows) {
            auto* clear = new QPushButton(QStringLiteral("清除"), row);
            auto* restore = new QPushButton(QStringLiteral("还原"), row);
            fields->addWidget(clear);
            fields->addWidget(restore);
            connect(key, &QLineEdit::textChanged, editor, [modify, &spec](const QString& text) { modify(spec, text); });
            connect(clear, &QPushButton::clicked, editor, [modify, &spec]() { modify(spec, {}); });
            connect(restore, &QPushButton::clicked, editor, [modify, &spec]() {
                modify(spec, QString::fromLatin1(spec.defaultKey));
            });
        }
        forms[static_cast<std::size_t>(spec.group)]->addRow(QString::fromUtf8(spec.label), row);
    }
    auto* restoreAll = new QPushButton(QStringLiteral("还原内置快捷键"), editor);
    layout->addWidget(restoreAll, 0, Qt::AlignLeft);
    connect(restoreAll, &QPushButton::clicked, editor, [save]() { save({}); });
    rows->addRow(editor);
    registerBoundWidget("builtin_shortcut_overrides", editor, refresh);
    refresh();
}

}  // namespace pixelpin::ui
