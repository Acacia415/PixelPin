#include <algorithm>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QtTest>
#include <QUuid>

#include "app_controller.hpp"
#include "elevated_system_integration.hpp"
#include "swooframe/contracts/global_shortcuts.hpp"
#include "swooframe/fakes/fake_global_input.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "service_registry.hpp"
#include "single_instance_ipc.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

class AppTraySmokeTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        Q_INIT_RESOURCE(config);
    }

    void testDefaultsJsonResourceParity() {
        QFile f(QStringLiteral(":/swooframe/config/defaults.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        QVERIFY(doc.isObject());
        const QJsonObject obj = doc.object();
        QCOMPARE(obj.size(), 242);
        QCOMPARE(obj.value(QStringLiteral("shortcuts_ignore_processes")).toString(),
                 QString::fromStdString(swooframe::contracts::SettingsData{}.shortcuts_ignore_processes));

        const swooframe::contracts::SettingsData def{};
        for (const auto& spec : swooframe::contracts::globalShortcuts) {
            QVERIFY(obj.value(spec.field).isString());
            QCOMPARE(obj.value(spec.field).toString(), QString::fromStdString(def.*spec.key));
        }
        QCOMPARE(obj.value(QStringLiteral("theme_color")).toString(), QString::fromStdString(def.theme_color));
        QCOMPARE(obj.value(QStringLiteral("record_fps")).toInt(), def.record_fps);
        QCOMPARE(obj.value(QStringLiteral("global_mouse_shot_and_copy")).toInteger(), def.global_mouse_shot_and_copy);
    }

    void testServiceRegistryAndTrayController() {
        auto services = swooframe::app::ServiceRegistry::createDefault(true);
        QVERIFY(services.allInitialized());

        auto* fakeInput = dynamic_cast<swooframe::fakes::FakeGlobalInputManager*>(services.globalInput.get());
        QVERIFY(fakeInput != nullptr);

        swooframe::app::AppController controller(std::move(services));
        QVERIFY(!controller.appIcon().isNull());
        QVERIFY(controller.initializeTray(false));
        QVERIFY(controller.trayMenu() != nullptr);
        QVERIFY(controller.trayMenu()->actions().size() >= 8);

        const QImage preview = controller.capturePrimaryPreview();
        QVERIFY(!preview.isNull());
        QCOMPARE(preview.width(), 640);
        QCOMPARE(preview.height(), 360);

        QSignalSpy captureSpy(&controller, &swooframe::app::AppController::captureRequested);
        fakeInput->simulateHotkey(swooframe::contracts::GlobalActionId::Capture);
        QCOMPARE(captureSpy.count(), 1);
        QCOMPARE(controller.captureTriggerCount(), 1);

        controller.handleCliArguments({QStringLiteral("--capture"), QStringLiteral("--pin")});
        QCOMPARE(controller.captureTriggerCount(), 2);
        QCOMPARE(controller.pinTriggerCount(), 1);
    }

    void testTrayClickTimingAndConfiguredActions() {
        swooframe::app::AppController controller(swooframe::app::ServiceRegistry::createDefault(true));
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
        auto services = swooframe::app::ServiceRegistry::createDefault(true);
        auto* input = dynamic_cast<swooframe::fakes::FakeGlobalInputManager*>(services.globalInput.get());
        QVERIFY(input);
        const swooframe::contracts::ShortcutPreferences preferences{
            R"([{"id":"shape","name":"多边形预设","shortcut":"Ctrl+F9","command":"screenshot","variant":"polygon","enabled":true,"show_in_tray":true}])", {}};
        QVERIFY(services.settings->save(services.settings->current(), preferences).ok);
        swooframe::app::AppController controller(std::move(services));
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

    void testTrayMenuRestoresLegacyOrderPinControlsAndLanguage() {
        using namespace swooframe;
        auto services = app::ServiceRegistry::createDefault(true);
        services.systemIntegration = std::make_unique<tests::ElevatedSystemIntegration>();
        auto* input = dynamic_cast<fakes::FakeGlobalInputManager*>(services.globalInput.get());
        auto* archive = services.pinArchive.get();
        QVERIFY(input && archive);
        app::AppController controller(std::move(services));
        auto settings = controller.currentSettings();
        settings.app_language = "zh-cn";
        settings.shortcuts_disabled = false;
        settings.shortcuts_disable_fullscreen_game = false;
        settings.desktop_toolbar_mode = 2;
        controller.applyUpdatedSettings(settings);
        QVERIFY(controller.initializeTray(false));
        controller.setInteractiveUiEnabled(true);
        auto* icon = controller.findChild<QSystemTrayIcon*>();
        QVERIFY(icon);

        auto findAction = [](QMenu* menu, const QString& name) -> QAction* {
            for (auto* action : menu->actions()) if (action->text() == name) return action;
            return nullptr;
        };
        const QStringList captureActions{QStringLiteral("截图"), QStringLiteral("多边形截图"),
            QStringLiteral("长截图"), QStringLiteral("录制屏幕"), QStringLiteral("截图翻译"), QStringLiteral("贴出剪贴板图片")};
        QStringList titles;
        for (auto* action : controller.trayMenu()->actions()) titles.append(action->text());
        QCOMPARE(titles.first(6), captureActions);
        QCOMPARE(icon->toolTip(), QStringLiteral("衔帧 Swooframe · 截图与贴图"));

        auto* root = controller.trayMenu();
        auto* managerAction = findAction(root, QStringLiteral("贴图管理"));
        QVERIFY(managerAction && managerAction->menu());
        auto* manager = managerAction->menu();
        auto* thumbnails = findAction(manager, QStringLiteral("全部设为缩略图"));
        auto* unthumbnail = findAction(manager, QStringLiteral("全部取消缩略图"));
        auto* restore = findAction(root, QStringLiteral("恢复所有贴图交互"));
        auto* nextGroup = findAction(manager, QStringLiteral("切换至下一贴图组"));
        QVERIFY(thumbnails && unthumbnail && restore && nextGroup);
        QVERIFY(!thumbnails->isEnabled());
        QVERIFY(!restore->isEnabled());
        QVERIFY(archive->upsertGroup({"second", "第二组", false}));

        QImage source(150, 120, QImage::Format_RGBA8888);
        source.fill(QColor("#1976d2"));
        auto* first = controller.spawnPinFromImage(source);
        auto* second = controller.spawnPinFromImage(source);
        QVERIFY(first && second);
        second->setLocked(true);
        first->setClickThrough(true);
        manager->aboutToShow();
        QVERIFY(thumbnails->isEnabled() && restore->isEnabled());
        restore->trigger();
        QVERIFY(!first->isClickThrough());
        thumbnails->trigger();
        QVERIFY(first->isThumbnailCollapsed());
        QVERIFY(!second->isThumbnailCollapsed());
        unthumbnail->trigger();
        QVERIFY(!first->isThumbnailCollapsed());
        nextGroup->trigger();
        const auto groups = archive->listGroups();
        const auto active = std::ranges::find(groups, true, &contracts::PinGroup::active);
        QVERIFY(active != groups.end());
        QCOMPARE(active->id, std::string("second"));

        auto* shortcutToggle = findAction(controller.trayMenu(), QStringLiteral("禁用快捷键"));
        QVERIFY(shortcutToggle && shortcutToggle->isCheckable() && !shortcutToggle->isChecked());
        shortcutToggle->trigger();
        QTRY_VERIFY(!input->shortcutsEnabled());
        auto* fullscreenToggle = findAction(controller.trayMenu(), QStringLiteral("全屏游戏时禁用快捷键"));
        QVERIFY(fullscreenToggle && fullscreenToggle->isCheckable() && !fullscreenToggle->isChecked());
        fullscreenToggle->trigger();
        QTRY_VERIFY(input->fullscreenGameDnd());
        auto* desktop = findAction(controller.trayMenu(), QStringLiteral("显示桌面工具栏"));
        QVERIFY(desktop);
        desktop->trigger();
        QCOMPARE(controller.currentSettings().desktop_toolbar_mode, 0);

        settings = controller.currentSettings();
        settings.app_language = "zh-tw";
        controller.applyUpdatedSettings(settings);
        QCOMPARE(icon->toolTip(), QStringLiteral("銜幀 Swooframe · 截圖與貼圖"));
        settings.run_as_admin = true;
        settings.app_language = "en-us";
        controller.applyUpdatedSettings(settings);
        QCOMPARE(controller.trayMenu()->actions().first()->text(), QStringLiteral("Capture"));
        QCOMPARE(icon->toolTip(), QStringLiteral("Swooframe · Capture & Pin"));
        QVERIFY(findAction(controller.trayMenu(), QStringLiteral("Configuration")));
    }

    void testStartupSyncsInheritedShellSettingsOutsideInstallerHealthCheck() {
        using namespace swooframe;
        const auto previousLanguage = qApp->property("appLanguage");
        const QLocale previousLocale;
        const auto restore = qScopeGuard([previousLanguage, previousLocale] {
            qApp->setProperty("appLanguage", previousLanguage);
            QLocale::setDefault(previousLocale);
        });
        auto useFixture = [](bool synchronize) {
            auto services = app::ServiceRegistry::createDefault(true);
            auto* system = services.systemIntegration.get();
            auto settings = services.settings->current();
            settings.app_language = "en-us";
            settings.run_after_boot = true;
            settings.explorer_context_menu_mode = 2;
            QVERIFY(services.settings->save(settings).ok);
            app::AppController controller(std::move(services));
            QVERIFY(controller.initializeTray(true, synchronize));
            QCOMPARE(system->isAutorunEnabled(), synchronize);
            QCOMPARE(system->explorerContextMenuMode(), synchronize ? 2 : 1);
            if (!synchronize) return;
            QCOMPARE(qApp->property("appLanguage").toString(), QStringLiteral("en-US"));

            settings.app_language = "zh-cht";
            settings.run_after_boot = false;
            settings.explorer_context_menu_mode = 0;
            controller.applyUpdatedSettings(settings);
            QCOMPARE(system->isAutorunEnabled(), false);
            QCOMPARE(system->explorerContextMenuMode(), 0);
            QCOMPARE(qApp->property("appLanguage").toString(), QStringLiteral("zh-Hant-TW"));
        };
        useFixture(false);
        useFixture(true);
    }

    void testAdministratorRestartReleasesTheOriginalInstance() {
        auto services = swooframe::app::ServiceRegistry::createDefault(true);
        auto* system = dynamic_cast<swooframe::fakes::FakeSystemIntegration*>(services.systemIntegration.get());
        QVERIFY(system);
        swooframe::app::AppController controller(std::move(services));
        auto* configuration = controller.openSettingsCenter(0, false);
        QVERIFY(configuration && configuration->restartAdminButton());
        QSignalSpy quit(&controller, &swooframe::app::AppController::quitRequested);
        configuration->restartAdminButton()->click();
        QVERIFY(system->restartRequested());
        QTRY_COMPARE(quit.count(), 1);
        QVERIFY(!controller.settingsDialog());
    }

    void testGlobalMouseDragUsesOneCaptureAndConfiguredMask() {
        using namespace swooframe;
        auto services = app::ServiceRegistry::createDefault(true);
        auto* input = dynamic_cast<fakes::FakeGlobalInputManager*>(services.globalInput.get());
        QVERIFY(input);
        app::AppController controller(std::move(services));
        auto settings = controller.currentSettings();
        settings.global_mouse_display_mask = false;
        settings.ocr_confirmation = 1;
        settings.capture_mask_color = "#ff000000";
        controller.applyUpdatedSettings(settings);

        using Phase = contracts::MouseGesturePhase;
        using Action = contracts::GlobalActionId;
        const contracts::PixelPoint origin{40, 32};
        auto send = [&](Phase phase, Action action, contracts::PixelPoint point) {
            input->simulateGesture({action, phase, origin, point});
        };
        auto outsideColor = [](ui::CaptureSession& capture) {
            const auto screenshot = capture.screenWindows().front()->grab().toImage();
            return screenshot.pixelColor(qRound(13 * screenshot.devicePixelRatio()),
                                         qRound(12 * screenshot.devicePixelRatio()));
        };

        send(Phase::Started, Action::OcrCapture, {50, 46});
        auto* capture = controller.activeCaptureSession();
        QVERIFY(capture && capture->isActive() && capture->isDragging());
        QVERIFY(!capture->showCaptureMask());
        QCOMPARE(outsideColor(*capture), QColor(88, 61, 60));
        const auto originalTimestamp = capture->snapshot().timestampMs;
        QSignalSpy workflows(&controller, &app::AppController::workflowDispatched);
        send(Phase::Dragging, Action::OcrCapture, {110, 88});
        QCOMPARE(capture->selection(), std::optional(contracts::PixelRect{40, 32, 71, 57}));

        auto* window = capture->screenWindows().front().get();
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(110, 88), QPointF(110, 88),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &release);
        QVERIFY(capture->isDragging());
        QVERIFY(workflows.isEmpty());

        send(Phase::Completed, Action::OcrCapture, {41, 33});
        QCOMPARE(capture->selection(), std::optional(contracts::PixelRect{40, 32, 2, 2}));
        QTRY_COMPARE(workflows.count(), 1);
        QCOMPARE(workflows.first().first().toString(), QStringLiteral("ocr"));
        QVERIFY(!capture->isActive());
        QCOMPARE(capture->snapshot().timestampMs, originalTimestamp);

        send(Phase::Started, Action::EditCapture, {62, 59});
        capture = controller.activeCaptureSession();
        QVERIFY(capture && capture->isActive() && capture->isDragging());
        QVERIFY(capture->showCaptureMask());
        QCOMPARE(outsideColor(*capture), QColor(Qt::black));
        send(Phase::Completed, Action::EditCapture, {95, 79});
        QVERIFY(capture->isActive() && !capture->isDragging());
        QCOMPARE(capture->selection(), std::optional(contracts::PixelRect{40, 32, 56, 48}));
        QCOMPARE(workflows.count(), 1);
        capture->cancel();

        settings.global_mouse_display_mask = true;
        controller.applyUpdatedSettings(settings);
        send(Phase::Started, Action::OcrCapture, {55, 60});
        capture = controller.activeCaptureSession();
        QVERIFY(capture && capture->showCaptureMask());
        send(Phase::Cancelled, Action::OcrCapture, {61, 66});
        QVERIFY(!capture->isActive());

        capture = controller.startCaptureSession({}, false);
        QVERIFY(capture && capture->isActive());
        send(Phase::Started, Action::OcrCapture, {55, 60});
        send(Phase::Completed, Action::OcrCapture, {61, 66});
        QCOMPARE(controller.activeCaptureSession(), capture);
        QVERIFY(capture->isActive() && !capture->isDragging());
        QVERIFY(!capture->selection());
        QCoreApplication::processEvents();
        QCOMPARE(workflows.count(), 1);
    }

    void testIgnoreCopyMacrosTracksMouseAndRespectsSettings() {
        class KeyReceiver final : public QWidget {
        public:
            int copies = 0;
            void keyPressEvent(QKeyEvent* event) override {
                if (event->key() == Qt::Key_C) ++copies;
            }
        } receiver;
        swooframe::app::AppController controller(swooframe::app::ServiceRegistry::createDefault(true));
        auto settings = controller.currentSettings();
        settings.ignore_copy_macros = true;
        controller.applyUpdatedSettings(settings);
        auto press = [&](int key, Qt::KeyboardModifiers modifiers) {
            QKeyEvent event(QEvent::KeyPress, key, modifiers);
            QCoreApplication::sendEvent(&receiver, &event);
        };
        auto releaseMouse = [&] {
            const QPointF point(5, 8);
            QMouseEvent event(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&receiver, &event);
        };

        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(receiver.copies, 1);
        releaseMouse();
        press(Qt::Key_Control, Qt::NoModifier);
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(receiver.copies, 1);
        press(Qt::Key_C, Qt::NoModifier);
        QCOMPARE(receiver.copies, 2);
        QTest::qWait(125);
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(receiver.copies, 3);
        releaseMouse();
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(receiver.copies, 4);

        settings.ignore_copy_macros = false;
        controller.applyUpdatedSettings(settings);
        releaseMouse();
        press(Qt::Key_Control, Qt::NoModifier);
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(receiver.copies, 5);
    }

    void testPortableInstancesUseSeparateDataDirectories() {
        const QTemporaryDir sandbox(QDir::temp().filePath(QStringLiteral("ipc-portable-XXXXXX")));
        QVERIFY(sandbox.isValid());
        swooframe::contracts::StoragePolicyInfo normal;
        normal.dataDirectory = sandbox.filePath(QStringLiteral("normal")).toStdWString();
        QCOMPARE(swooframe::app::singleInstanceKey(normal), QStringLiteral("SwooframeNative_DefaultInstance"));
        auto first = normal;
        first.isPortableMode = true;
        first.dataDirectory = sandbox.filePath(QStringLiteral("portable-one/data")).toStdWString();
        auto second = first;
        second.dataDirectory = sandbox.filePath(QStringLiteral("portable-two/data")).toStdWString();

        swooframe::app::SingleInstanceIpc one(swooframe::app::singleInstanceKey(first));
        swooframe::app::SingleInstanceIpc two(swooframe::app::singleInstanceKey(second));
        swooframe::app::SingleInstanceIpc sameFolder(swooframe::app::singleInstanceKey(first));
        QVERIFY(one.acquirePrimary());
        QVERIFY(two.acquirePrimary());
        QVERIFY(!sameFolder.acquirePrimary());
    }

    void testSingleInstanceIpcForwarding() {
        const QString uniqueKey = QStringLiteral("swooframe_test_") + QUuid::createUuid().toString(QUuid::Id128);
        swooframe::app::SingleInstanceIpc primary(uniqueKey);
        QVERIFY(primary.acquirePrimary());

        swooframe::app::SingleInstanceIpc secondary(uniqueKey);
        QVERIFY(!secondary.acquirePrimary());

        QSignalSpy argsSpy(&primary, &swooframe::app::SingleInstanceIpc::secondaryArgumentsReceived);
        QVERIFY(secondary.sendArgumentsToPrimary({QStringLiteral("--capture")}));
        QVERIFY(argsSpy.count() == 1 || argsSpy.wait(1500));
        QCOMPARE(argsSpy.count(), 1);
        const QStringList received = argsSpy.takeFirst().at(0).toStringList();
        QCOMPARE(received, QStringList{QStringLiteral("--capture")});
    }
};

QTEST_MAIN(AppTraySmokeTest)
#include "test_app_tray_smoke.moc"
