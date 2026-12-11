#include <algorithm>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>
#include <QUuid>

#include "app_controller.hpp"
#include "pixelpin/fakes/fake_global_input.hpp"
#include "service_registry.hpp"
#include "single_instance_ipc.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

class AppTraySmokeTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        Q_INIT_RESOURCE(config);
    }

    void testDefaultsJsonResourceParity() {
        QFile f(QStringLiteral(":/pixelpin/config/defaults.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        QVERIFY(doc.isObject());
        const QJsonObject obj = doc.object();
        QCOMPARE(obj.size(), 231);

        const pixelpin::contracts::SettingsData def{};
        QCOMPARE(obj.value(QStringLiteral("capture_hotkey")).toString(), QString::fromStdString(def.capture_hotkey));
        QCOMPARE(obj.value(QStringLiteral("pin_hotkey")).toString(), QString::fromStdString(def.pin_hotkey));
        QCOMPARE(obj.value(QStringLiteral("theme_color")).toString(), QString::fromStdString(def.theme_color));
        QCOMPARE(obj.value(QStringLiteral("record_fps")).toInt(), def.record_fps);
        QCOMPARE(obj.value(QStringLiteral("global_mouse_shot_and_copy")).toInteger(), def.global_mouse_shot_and_copy);
    }

    void testServiceRegistryAndTrayController() {
        auto services = pixelpin::app::ServiceRegistry::createDefault(true);
        QVERIFY(services.allInitialized());

        auto* fakeInput = dynamic_cast<pixelpin::fakes::FakeGlobalInputManager*>(services.globalInput.get());
        QVERIFY(fakeInput != nullptr);

        pixelpin::app::AppController controller(std::move(services));
        QVERIFY(!controller.appIcon().isNull());
        QVERIFY(controller.initializeTray(false));
        QVERIFY(controller.trayMenu() != nullptr);
        QVERIFY(controller.trayMenu()->actions().size() >= 8);

        const QImage preview = controller.capturePrimaryPreview();
        QVERIFY(!preview.isNull());
        QCOMPARE(preview.width(), 640);
        QCOMPARE(preview.height(), 360);

        QSignalSpy captureSpy(&controller, &pixelpin::app::AppController::captureRequested);
        fakeInput->simulateHotkey(pixelpin::contracts::GlobalActionId::Capture);
        QCOMPARE(captureSpy.count(), 1);
        QCOMPARE(controller.captureTriggerCount(), 1);

        controller.handleCliArguments({QStringLiteral("--capture"), QStringLiteral("--pin")});
        QCOMPARE(controller.captureTriggerCount(), 2);
        QCOMPARE(controller.pinTriggerCount(), 1);
    }

    void testTrayClickTimingAndConfiguredActions() {
        pixelpin::app::AppController controller(pixelpin::app::ServiceRegistry::createDefault(true));
        QVERIFY(controller.initializeTray(false));
        controller.setInteractiveUiEnabled(true);
        auto* tray = controller.findChild<QSystemTrayIcon*>();
        QVERIFY(tray);

        using Reason = QSystemTrayIcon::ActivationReason;
        tray->activated(Reason::Trigger);
        tray->activated(Reason::DoubleClick);
        QVERIFY(controller.settingsDialog());
        QVERIFY(controller.settingsDialog()->isVisible());
        QCOMPARE(controller.captureTriggerCount(), 0);

        auto settings = controller.currentSettings();
        settings.tray_single_action = 1;
        settings.tray_middle_action = 8;
        controller.applyUpdatedSettings(settings);
        QTest::qWait(QApplication::doubleClickInterval());
        tray->activated(Reason::Trigger);
        tray->activated(Reason::DoubleClick);
        tray->activated(Reason::Trigger);
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        QCOMPARE(controller.captureTriggerCount(), 0);
        QCOMPARE(controller.pinTriggerCount(), 0);

        tray->activated(Reason::Trigger);
        tray->activated(Reason::Context);
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        QCOMPARE(controller.captureTriggerCount(), 0);

        tray->activated(Reason::Trigger);
        tray->activated(Reason::MiddleClick);
        QVERIFY(controller.currentSettings().shortcuts_disabled);
        QCOMPARE(controller.captureTriggerCount(), 0);
        tray->activated(Reason::Trigger);
        QTRY_COMPARE(controller.captureTriggerCount(), 1);
        QVERIFY(controller.activeCaptureSession());
        QVERIFY(controller.activeCaptureSession()->isActive());
        controller.activeCaptureSession()->cancel();
    }

    void testInheritedCustomActionRegistersHotkeyAndTrayEntry() {
        auto services = pixelpin::app::ServiceRegistry::createDefault(true);
        auto* input = dynamic_cast<pixelpin::fakes::FakeGlobalInputManager*>(services.globalInput.get());
        QVERIFY(input);
        const pixelpin::contracts::ShortcutPreferences preferences{
            R"([{"id":"shape","name":"多边形预设","shortcut":"Ctrl+F9","command":"screenshot","variant":"polygon","enabled":true,"show_in_tray":true}])", {}};
        QVERIFY(services.settings->save(services.settings->current(), preferences).ok);
        pixelpin::app::AppController controller(std::move(services));
        QVERIFY(controller.initializeTray(false));
        controller.setInteractiveUiEnabled(true);
        const auto bindings = input->registeredBindings();
        const auto binding = std::ranges::find_if(bindings, [](const auto& item) { return item.chord == "Ctrl+F9"; });
        QVERIFY(binding != bindings.end());
        input->simulateHotkey(binding->action);
        QVERIFY(controller.activeCaptureSession());
        QVERIFY(controller.activeCaptureSession()->isDrawingPolygon());
        controller.activeCaptureSession()->cancel();

        const auto menu = controller.trayMenu()->actions();
        const auto action = std::ranges::find_if(menu, [](const auto* item) { return item->text() == QStringLiteral("多边形预设"); });
        QVERIFY(action != menu.end());
        (*action)->trigger();
        QVERIFY(controller.activeCaptureSession()->isDrawingPolygon());
        controller.activeCaptureSession()->cancel();
    }

    void testPortableInstancesUseSeparateDataDirectories() {
        const QTemporaryDir sandbox(QDir::temp().filePath(QStringLiteral("ipc-portable-XXXXXX")));
        QVERIFY(sandbox.isValid());
        pixelpin::contracts::StoragePolicyInfo normal;
        normal.dataDirectory = sandbox.filePath(QStringLiteral("normal")).toStdWString();
        QCOMPARE(pixelpin::app::singleInstanceKey(normal), QStringLiteral("PixelPinNative_DefaultInstance"));
        auto first = normal;
        first.isPortableMode = true;
        first.dataDirectory = sandbox.filePath(QStringLiteral("portable-one/data")).toStdWString();
        auto second = first;
        second.dataDirectory = sandbox.filePath(QStringLiteral("portable-two/data")).toStdWString();

        pixelpin::app::SingleInstanceIpc one(pixelpin::app::singleInstanceKey(first));
        pixelpin::app::SingleInstanceIpc two(pixelpin::app::singleInstanceKey(second));
        pixelpin::app::SingleInstanceIpc sameFolder(pixelpin::app::singleInstanceKey(first));
        QVERIFY(one.acquirePrimary());
        QVERIFY(two.acquirePrimary());
        QVERIFY(!sameFolder.acquirePrimary());
    }

    void testSingleInstanceIpcForwarding() {
        const QString uniqueKey = QStringLiteral("pixelpin_test_") + QUuid::createUuid().toString(QUuid::Id128);
        pixelpin::app::SingleInstanceIpc primary(uniqueKey);
        QVERIFY(primary.acquirePrimary());

        pixelpin::app::SingleInstanceIpc secondary(uniqueKey);
        QVERIFY(!secondary.acquirePrimary());

        QSignalSpy argsSpy(&primary, &pixelpin::app::SingleInstanceIpc::secondaryArgumentsReceived);
        QVERIFY(secondary.sendArgumentsToPrimary({QStringLiteral("--capture")}));
        QVERIFY(argsSpy.count() == 1 || argsSpy.wait(1500));
        QCOMPARE(argsSpy.count(), 1);
        const QStringList received = argsSpy.takeFirst().at(0).toStringList();
        QCOMPARE(received, QStringList{QStringLiteral("--capture")});
    }
};

QTEST_MAIN(AppTraySmokeTest)
#include "test_app_tray_smoke.moc"
