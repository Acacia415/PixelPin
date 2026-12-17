#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QtTest>

#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/desktop/desktop_action_options.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

namespace {

using swooframe::contracts::SettingsData;
using swooframe::ui::DesktopActionOptionsDialog;
using swooframe::ui::SettingsDialogShell;

QComboBox* placementFor(const QListWidget& list, const QString& key) {
    for (int row = 0; row < list.count(); ++row) {
        auto* item = list.item(row);
        if (item->data(Qt::UserRole).toString() == key) {
            if (auto* widget = list.itemWidget(item)) return widget->findChild<QComboBox*>();
        }
    }
    return nullptr;
}

class DesktopActionOptionsTest final : public QObject {
    Q_OBJECT

private slots:
    void reorderingKeepsPlacementsAndRestoreLoadsDefaults() {
        SettingsData fields;
        const SettingsData defaults;
        fields.desktop_always_show = "screenshot,pin";
        fields.desktop_more = "tableRecognition";
        fields.desktop_always_hide = "delayScreenshot";
        DesktopActionOptionsDialog dialog(fields, defaults);
        dialog.show();
        auto* list = dialog.findChild<QListWidget*>(QStringLiteral("desktopActionOrder"));
        QVERIFY(list);
        QCOMPARE(list->count(), 10);
        QCOMPARE(list->dragDropMode(), QAbstractItemView::InternalMove);
        QCOMPARE(dialog.selectedActions().alwaysShow, QStringList({QStringLiteral("screenshot"), QStringLiteral("pin")}));
        QVERIFY(list->model()->moveRow({}, 1, {}, 0));
        QCOMPARE(dialog.selectedActions().alwaysShow, QStringList({QStringLiteral("pin"), QStringLiteral("screenshot")}));
        auto* pin = placementFor(*list, QStringLiteral("pin"));
        QVERIFY(pin);
        pin->setCurrentIndex(2);
        QCOMPARE(dialog.selectedActions().alwaysHide, QStringList({QStringLiteral("pin"), QStringLiteral("delayScreenshot")}));
        auto* reset = dialog.findChild<QPushButton*>(QStringLiteral("resetDesktopActions"));
        QVERIFY(reset);
        reset->click();
        QCOMPARE(dialog.selectedActions().alwaysShow.join(u',').toStdString(), defaults.desktop_always_show);
        QCOMPARE(dialog.selectedActions().more.join(u',').toStdString(), defaults.desktop_more);
        QCOMPARE(dialog.selectedActions().alwaysHide.join(u',').toStdString(), defaults.desktop_always_hide);
    }

    void settingsEntryOnlySavesConfirmedPlacementChanges() {
        SettingsData fields;
        fields.desktop_always_show = "screenshot,pin";
        fields.desktop_idle_opacity = 37;
        fields.desktop_hide_fullscreen = true;
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(fields).ok);
        SettingsDialogShell settings(fields, &store);

        const auto edit = [&](bool accept) {
            QTimer::singleShot(0, &settings, [&, accept] {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dialog) {
                    QTest::qFail("Desktop options dialog did not open", __FILE__, __LINE__);
                    return;
                }
                auto* list = dialog->findChild<QListWidget*>(QStringLiteral("desktopActionOrder"));
                auto* placement = list ? placementFor(*list, QStringLiteral("pin")) : nullptr;
                const auto key = accept ? QStringLiteral("confirmDesktopActions") : QStringLiteral("cancelDesktopActions");
                auto* button = dialog->findChild<QPushButton*>(key);
                if (!placement || !button) {
                    QTest::qFail("Desktop options controls are missing", __FILE__, __LINE__);
                    dialog->reject();
                    return;
                }
                placement->setCurrentIndex(2);
                button->click();
            });
            settings.openDesktopOptions();
        };
        edit(false);
        QCOMPARE(store.current().desktop_always_show, fields.desktop_always_show);
        edit(true);
        QCOMPARE(store.current().desktop_always_show, std::string("screenshot"));
        QCOMPARE(store.current().desktop_always_hide, std::string("pin"));
        QCOMPARE(store.current().desktop_idle_opacity, 37);
        QVERIFY(store.current().desktop_hide_fullscreen);
    }
};

}  // namespace

QTEST_MAIN(DesktopActionOptionsTest)
#include "test_ui_desktop_action_options.moc"
