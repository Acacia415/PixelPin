#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScopeGuard>
#include <QTimer>
#include <QtTest>

#include "pixelpin/fakes/fake_settings_store.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

class IgnoredProcessesTest final : public QObject {
    Q_OBJECT

private slots:
    void legacyEntriesCanBeEditedAndOnlyConfirmationSaves() {
        pixelpin::contracts::SettingsData data;
        data.global_mouse_ignore_processes = " legacy-cad.exe , \"Game.EXE\",legacy-cad.exe";
        pixelpin::fakes::FakeSettingsStore store;
        QVERIFY(store.save(data).ok);
        pixelpin::ui::SettingsDialogShell settings(data, &store);
        settings.setCurrentPageIndex(7);
        auto* selector = settings.fieldControl<QWidget>("global_mouse_ignore_processes");
        QVERIFY(selector);
        auto* button = selector->findChild<QPushButton*>(QStringLiteral("AddAction"));
        QVERIFY(button);
        QCOMPARE(button->text(), QStringLiteral("忽略进程列表(2)"));
        QCOMPARE(button->toolTip(), QStringLiteral("legacy-cad.exe,Game.EXE"));

        const auto edit = [&](bool confirm) {
            QTimer::singleShot(0, &settings, [&settings, confirm]() {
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
};

QTEST_MAIN(IgnoredProcessesTest)
#include "test_ui_settings_ignored_processes.moc"
