#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QTimer>
#include <QtTest>

#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

class IgnoredProcessesTest final : public QObject {
    Q_OBJECT

private slots:
    void legacyEntriesCanBeEditedAndOnlyConfirmationSaves() {
        swooframe::contracts::SettingsData data;
        data.global_mouse_ignore_processes = " legacy-cad.exe , \"Game.EXE\",legacy-cad.exe";
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(data).ok);
        swooframe::ui::SettingsDialogShell settings(data, &store);
        settings.setCurrentPageIndex(7);
        auto* selector = settings.fieldControl<QWidget>("global_mouse_ignore_processes");
        QVERIFY(selector);
        auto* button = selector->findChild<QPushButton*>(QStringLiteral("AddAction"));
        QVERIFY(button);
        QCOMPARE(button->text(), QStringLiteral("忽略进程列表(2)"));
        QCOMPARE(button->toolTip(), QStringLiteral("legacy-cad.exe,Game.EXE"));

        const auto edit = [&](bool confirm) {
            QTimer::singleShot(0, &settings, [confirm]() {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                const auto rejectOnFailure = qScopeGuard([dialog]() {
                    if (dialog->isVisible()) dialog->reject();
                });
                QCOMPARE(dialog->objectName(), QStringLiteral("processIgnoreListDialog"));
                auto* list = dialog->findChild<QListWidget*>(QStringLiteral("ignoreProcessListWidget"));
                auto* entry = dialog->findChild<QLineEdit*>();
                QVERIFY(list && entry);
                const auto action = [dialog](const QString& text) -> QPushButton* {
                    for (auto* candidate : dialog->findChildren<QPushButton*>()) {
                        if (candidate->text() == text) return candidate;
                    }
                    return nullptr;
                };
                auto* add = action(QStringLiteral("添加"));
                auto* refresh = action(QStringLiteral("刷新进程"));
                auto* done = action(confirm ? QStringLiteral("确定") : QStringLiteral("取消"));
                QVERIFY(add && refresh && done);
                QCOMPARE(list->item(0)->text(), QStringLiteral("legacy-cad.exe"));
                QCOMPARE(list->item(1)->checkState(), Qt::Checked);
#ifdef _WIN32
                QVERIFY(list->count() > 2);
#endif
                entry->setText(QStringLiteral("game.exe,NewLegacyFixture.EXE"));
                add->click();
                refresh->click();
                QCOMPARE(list->item(0)->text(), QStringLiteral("NewLegacyFixture.EXE"));
                QCOMPARE(list->item(0)->checkState(), Qt::Checked);
                QCOMPARE(list->item(2)->text(), QStringLiteral("Game.EXE"));
                QCOMPARE(list->item(2)->checkState(), Qt::Checked);
                done->click();
            });
            button->click();
        };
        edit(false);
        QCOMPARE(store.current().global_mouse_ignore_processes, data.global_mouse_ignore_processes);
        QCOMPARE(button->text(), QStringLiteral("忽略进程列表(2)"));
        edit(true);
        QCOMPARE(store.current().global_mouse_ignore_processes, std::string("NewLegacyFixture.EXE,legacy-cad.exe,Game.EXE"));
        QCOMPARE(button->text(), QStringLiteral("忽略进程列表(3)"));
    }

    void mouseBindingsShowConflictsWithinEachGroupAndKeepInvalidEditsUnapplied() {
        constexpr int control = 0x04000000;
        swooframe::contracts::SettingsData data;
        data.pin_mouse_close = control | 4;
        data.pin_mouse_destroy = control | 8;
        data.pin_mouse_drag_content = control | 128;
        data.global_mouse_shot_and_copy = control | 128;
        data.global_mouse_shot_and_edit = 0;
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(data).ok);
        swooframe::ui::SettingsDialogShell settings(data, &store);
        const auto badge = [&settings](const char* key) {
            auto* group = settings.fieldControl<QWidget>(key);
            return group ? group->findChild<QLabel*>(QStringLiteral("mouseActionStatus")) : nullptr;
        };
        auto* close = badge("pin_mouse_close");
        auto* destroy = badge("pin_mouse_destroy");
        auto* pinDrag = badge("pin_mouse_drag_content");
        auto* globalCopy = badge("global_mouse_shot_and_copy");
        auto* globalEdit = badge("global_mouse_shot_and_edit");
        QVERIFY(close && destroy && pinDrag && globalCopy && globalEdit);
        QCOMPARE(close->property("statusKind").toString(), QStringLiteral("conflict"));
        QVERIFY(close->toolTip().contains(QStringLiteral("销毁")));
        QCOMPARE(destroy->property("statusKind").toString(), QStringLiteral("conflict"));
        QCOMPARE(pinDrag->property("statusKind").toString(), QStringLiteral("ok"));
        QCOMPARE(globalCopy->property("statusKind").toString(), QStringLiteral("ok"));
        QCOMPARE(globalEdit->property("statusKind").toString(), QStringLiteral("none"));

        auto* selector = settings.fieldControl<QWidget>("global_mouse_shot_and_edit");
        const auto combos = selector->findChildren<QComboBox*>();
        QCOMPARE(combos.size(), 2);
        auto* trigger = combos.back();
        const int drag = trigger->findData(128);
        QVERIFY(drag >= 0);
        trigger->setCurrentIndex(drag);
        QCOMPARE(globalEdit->property("statusKind").toString(), QStringLiteral("error"));
        QCOMPARE(store.current().global_mouse_shot_and_edit, 0);
    }

    void builtInEntriesAllowRebindingEscapeAndCursor() {
        swooframe::contracts::SettingsData data;
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(data).ok);
        swooframe::ui::SettingsDialogShell settings(data, &store);
        auto* editor = settings.fieldControl<QWidget>("builtin_shortcut_overrides");
        QVERIFY(editor);
        auto* escape = editor->findChild<QLineEdit*>(QStringLiteral("capture.close"));
        auto* cursor = editor->findChild<QLineEdit*>(QStringLiteral("capture.cursor"));
        QVERIFY(escape && cursor);
        QVERIFY(escape->isEnabled());
        QVERIFY(cursor->isEnabled());
        cursor->setText(QStringLiteral("F8"));
        QVERIFY(store.shortcutPreferences().builtinOverrides.find("\"capture.cursor\":\"F8\"") != std::string::npos);
    }

    void shortcutExclusionsDialogManagesProcessesKeepWhitelistAndGlassTheme() {
        swooframe::contracts::SettingsData data;
        data.capture_hotkey = "F1";
        data.pin_hotkey = "F3";
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(data).ok);
        swooframe::ui::SettingsDialogShell settings(data, &store);
        settings.setCurrentPageIndex(6);
        auto* editor = settings.fieldControl<QWidget>("shortcuts_ignore_processes");
        QVERIFY(editor);
        auto* button = editor->findChild<QPushButton*>(QStringLiteral("editShortcutExclusionsButton"));
        auto* summary = editor->findChild<QLabel*>(QStringLiteral("shortcutExclusionsSummary"));
        QVERIFY(button && summary);
        QCOMPARE(button->text(), QStringLiteral("配置排除程序"));
        QCOMPARE(summary->text(), QStringLiteral("未配置"));

        const auto runDialog = [&](bool confirm) {
            QTimer::singleShot(0, &settings, [confirm]() {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                const auto guard = qScopeGuard([dialog]() { if (dialog->isVisible()) dialog->reject(); });
                QCOMPARE(dialog->objectName(), QStringLiteral("shortcutExclusionDialog"));
                QVERIFY(dialog->property("swooframeGlassDialog").toBool());
                auto* scroll = dialog->findChild<QScrollArea*>(QStringLiteral("shortcutExclusionKeepScroll"));
                QVERIFY(scroll && !scroll->autoFillBackground() && !scroll->viewport()->autoFillBackground());
                auto* combo = dialog->findChild<QComboBox*>(QStringLiteral("shortcutExclusionProcessCombo"));
                auto* addBtn = dialog->findChild<QPushButton*>(QStringLiteral("addExcludedProcessButton"));
                auto* list = dialog->findChild<QListWidget*>(QStringLiteral("shortcutExclusionProcessList"));
                QVERIFY(combo && addBtn && list);
                combo->setEditText(QStringLiteral("acad.exe, notepad.exe"));
                addBtn->click();
                QCOMPARE(list->count(), 2);
                list->setCurrentRow(0);
                QCheckBox* captureCb = nullptr;
                for (auto* cb : dialog->findChildren<QCheckBox*>()) {
                    if (cb->property("shortcutField").toString() == QStringLiteral("capture_hotkey")) {
                        captureCb = cb;
                        break;
                    }
                }
                QVERIFY(captureCb && captureCb->isEnabled());
                QVERIFY(captureCb->text().contains(QStringLiteral("F1")));
                captureCb->setChecked(true);
                QCOMPARE(list->item(0)->text(), QStringLiteral("acad.exe · 保留 1 项"));
                QCOMPARE(list->item(1)->text(), QStringLiteral("notepad.exe · 全部禁用"));

                QPushButton* done = nullptr;
                const QString targetText = confirm ? QStringLiteral("确定") : QStringLiteral("取消");
                for (auto* b : dialog->findChildren<QPushButton*>()) {
                    if (b->text() == targetText) { done = b; break; }
                }
                QVERIFY(done);
                done->click();
            });
            button->click();
        };

        runDialog(false);
        QVERIFY(store.current().shortcuts_ignore_processes.empty());
        QCOMPARE(button->text(), QStringLiteral("配置排除程序"));

        runDialog(true);
        QCOMPARE(store.current().shortcuts_ignore_processes,
                 std::string(R"([{"keep":["capture_hotkey"],"process":"acad.exe"},{"keep":[],"process":"notepad.exe"}])"));
        QCOMPARE(button->text(), QStringLiteral("配置排除程序 (2)"));
        QVERIFY(summary->text().contains(QStringLiteral("acad.exe")));
        QVERIFY(summary->toolTip().contains(QStringLiteral("仅保留 截图")));

        settings.restoreAllDefaults();
        QVERIFY(store.current().shortcuts_ignore_processes.empty());
        QCOMPARE(button->text(), QStringLiteral("配置排除程序"));
        QCOMPARE(summary->text(), QStringLiteral("未配置"));
    }
};

QTEST_MAIN(IgnoredProcessesTest)
#include "test_ui_settings_ignored_processes.moc"
