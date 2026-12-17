#include <QAction>
#include <QToolButton>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QtTest>

#include "../core/a7/local_http_server.hpp"
#include "app/service_registry.hpp"
#include "app/app_controller.hpp"
#include "swooframe/fakes/fake_global_input.hpp"
#include "swooframe/contracts/global_shortcuts.hpp"
#include "ui/foundation/builtin_key_router.hpp"
#include "swooframe/contracts/core_factories.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

using namespace swooframe;

class AppSettingsPersistenceTest final : public QObject {
    Q_OBJECT

    const QByteArray originalData_ = qgetenv("SWOOFRAME_DATA_DIR");
    std::unique_ptr<QTemporaryDir> data_;
    std::unique_ptr<contracts::ISettingsStore> store_;

    QByteArray fileBytes(const QString& name = QStringLiteral("settings.json")) const {
        QFile file(data_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

    bool diskValue() const {
        return QJsonDocument::fromJson(fileBytes()).object().value("shortcuts_disabled").toBool();
    }

private slots:
    void init() {
        data_ = std::make_unique<QTemporaryDir>();
        QVERIFY(data_->isValid());
        qputenv("SWOOFRAME_DATA_DIR", data_->path().toUtf8());
        store_ = core::createSettingsStore();
    }

    void cleanup() {
        store_.reset();
        data_.reset();
        if (originalData_.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", originalData_);
    }

    void hotkeysRecordWithoutFiringAndClearedKeysStayUnbound() {
        auto cfg = store_->defaults();
        cfg.capture_hotkey = "F1";
        cfg.pin_hotkey = "F3";
        QVERIFY(store_->save(cfg).ok);
        const auto original = fileBytes();
        auto services = app::ServiceRegistry::createDefault(false);
        services.settings = std::move(store_);
        auto input = std::make_unique<fakes::FakeGlobalInputManager>();
        auto* manager = input.get();
        services.globalInput = std::move(input);
        app::AppController controller(std::move(services));
        QVERIFY(controller.initializeTray(false, false));
        manager->setSimulatedConflicts({contracts::GlobalActionId::Capture});
        auto* dialog = controller.openSettingsCenter(6, false);
        dialog->show();
        dialog->activateWindow();
        auto* edit = dialog->fieldControl<QLineEdit>("capture_hotkey");
        auto* restore = dialog->findChild<QPushButton*>("capture_hotkey.restore");
        QVERIFY(edit && restore && !edit->actions().isEmpty());
        QCOMPARE(edit->text(), QStringLiteral("F1"));
        const auto bound = [manager](std::string_view chord) {
            for (const auto& binding : manager->registeredBindings())
                if (binding.chord == chord && binding.enabled) return true;
            return false;
        };
        auto* retry = dialog->findChild<QToolButton*>("capture_hotkey.registration");
        QVERIFY(retry && edit->property("registrationFailed").toBool());
        manager->setSimulatedConflicts({});
        retry->click();
        QVERIFY(!edit->property("registrationFailed").toBool());
        QVERIFY(dialog->connectivityStatusLabel()->text().isEmpty());
        QVERIFY(bound("F1"));
        QTRY_VERIFY(edit->isVisible());
        QTest::mouseClick(edit, Qt::LeftButton);
        QTRY_VERIFY(edit->hasFocus());
        QVERIFY(manager->registeredBindings().empty());
        manager->simulateHotkey(contracts::GlobalActionId::Capture);
        QVERIFY(!controller.activeCaptureSession());
        QTest::keyClick(edit, Qt::Key_F8, Qt::ControlModifier);
        QCOMPARE(edit->text(), QStringLiteral("Ctrl+F8"));
        QVERIFY(!bound("F1") && bound("Ctrl+F8"));
        auto* clear = edit->findChild<QToolButton*>();
        QVERIFY(clear && clear->isVisible());
        QTest::mouseClick(clear, Qt::LeftButton);
        QVERIFY(!bound("Ctrl+F8"));
        QVERIFY(dialog->currentSettings().capture_hotkey.empty());
        restore->click();
        QVERIFY(bound("Ctrl+1"));
        QCOMPARE(dialog->currentSettings().pin_hotkey, std::string("F3"));
        QVERIFY(dialog->connectivityStatusLabel()->text().isEmpty());
        QTest::mouseClick(edit, Qt::LeftButton);
        QTest::keyClick(edit, Qt::Key_F12);
        QVERIFY(!dialog->connectivityStatusLabel()->text().isEmpty());
        QCOMPARE(edit->text(), QStringLiteral("Ctrl+1"));
        QTRY_VERIFY_WITH_TIMEOUT(dialog->connectivityStatusLabel()->text().isEmpty(), 5000);
        edit->actions().front()->trigger();
        QCOMPARE(fileBytes(), original);
        QVERIFY(dialog->close());
        const auto disk = QJsonDocument::fromJson(fileBytes()).object();
        QCOMPARE(disk.value("capture_hotkey").toString("missing"), QStringLiteral(""));
        QCOMPARE(disk.value("pin_hotkey").toString(), QStringLiteral("F3"));
    }

    void restoreConflictIsAtomicAndBuiltinResetClearsErrors() {
        auto cfg = store_->defaults();
        cfg.capture_hotkey.clear();
        cfg.pin_hotkey = "Ctrl+1";
        QVERIFY(store_->save(cfg).ok);
        ui::SettingsDialogShell dialog(cfg, store_.get());
        dialog.setCurrentPageIndex(6);
        dialog.show();
        auto* restore = dialog.findChild<QPushButton*>("capture_hotkey.restore");
        QVERIFY(restore);
        const auto answer = [](QMessageBox::StandardButton response) {
            QTimer::singleShot(0, [response] {
                auto* prompt = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(prompt);
                prompt->button(response)->click();
            });
        };
        auto* capture = dialog.fieldControl<QLineEdit>("capture_hotkey");
        QVERIFY(capture);
        answer(QMessageBox::Cancel);
        QTest::keyClick(capture, Qt::Key_X);
        QVERIFY(store_->current().capture_hotkey.empty());
        answer(QMessageBox::Yes);
        QTest::keyClick(capture, Qt::Key_X);
        QCOMPARE(store_->current().capture_hotkey, std::string("X"));
        capture->actions().front()->trigger();
        answer(QMessageBox::Cancel);
        restore->click();
        QCOMPARE(store_->current().pin_hotkey, std::string("Ctrl+1"));
        QVERIFY(store_->current().capture_hotkey.empty());
        answer(QMessageBox::Yes);
        restore->click();
        QCOMPARE(store_->current().capture_hotkey, std::string("Ctrl+1"));
        QVERIFY(store_->current().pin_hotkey.empty());
        auto* close = dialog.findChild<QLineEdit*>("capture.close");
        auto* clear = dialog.findChild<QPushButton*>("capture.close.clear");
        auto* reset = dialog.findChild<QPushButton*>("capture.close.restore");
        QVERIFY(close && clear && reset);
        clear->click();
        QVERIFY(ui::builtinShortcutText("capture.close", store_.get()).isEmpty());
        QTest::keyClick(close, Qt::Key_F7);
        QCOMPARE(ui::builtinShortcutText("capture.close", store_.get()), QStringLiteral("F7"));
        dialog.showShortcutError("invalid");
        reset->click();
        QCOMPARE(close->text(), QStringLiteral("Esc"));
        QVERIFY(dialog.connectivityStatusLabel()->text().isEmpty());
        auto* clearAll = dialog.findChild<QPushButton*>("clearAllGlobalShortcuts");
        QVERIFY(clearAll);
        answer(QMessageBox::Yes);
        clearAll->click();
        for (const auto& spec : contracts::globalShortcuts) QVERIFY((store_->current().*spec.key).empty());
        auto* restoreAll = dialog.findChild<QPushButton*>("restoreAllGlobalShortcuts");
        QVERIFY(restoreAll);
        answer(QMessageBox::Yes);
        restoreAll->click();
        for (const auto& spec : contracts::globalShortcuts)
            QCOMPARE(store_->current().*spec.key, store_->defaults().*spec.key);
        QVERIFY(dialog.connectivityStatusLabel()->text().isEmpty());
        answer(QMessageBox::Yes);
        clearAll->click();
        QVERIFY(dialog.close());
        const auto onDisk = QJsonDocument::fromJson(fileBytes()).object();
        for (const auto& spec : contracts::globalShortcuts) QCOMPARE(onDisk.value(spec.field).toString("missing"), QString(""));
        auto reopened = core::createSettingsStore();
        QVERIFY(reopened->load().ok);
        const auto reloaded = reopened->current();
        for (const auto& spec : contracts::globalShortcuts) QVERIFY2((reloaded.*spec.key).empty(), spec.field);
    }

    void oldBindingsWinOverNewDefaultsAndSurvivePixconf() {
        QFile settings(data_->filePath("settings.json"));
        QVERIFY(settings.open(QIODevice::WriteOnly));
        QJsonObject legacy;
        legacy.insert("capture_hotkey", "Ctrl+3");
        legacy.insert("pin_hotkey", "F3");
        legacy.insert("global_shortcut_actions", R"([{"id":"delayed","name":"custom","shortcut":"Alt+1","command":"pin"}])");
        legacy.insert("builtin_shortcut_overrides", R"({"capture.polygon":"G","pin.lock":"Y"})");
        settings.write(QJsonDocument(legacy).toJson());
        settings.close();
        const auto result = store_->load();
        QVERIFY(result.ok && result.warnings.empty());
        QCOMPARE(store_->current().capture_hotkey, std::string("Ctrl+3"));
        QVERIFY(store_->current().restore_pin_hotkey.empty());
        QVERIFY(store_->current().delay_capture_hotkey.empty());
        QCOMPARE(ui::builtinShortcutText("capture.polygon", store_.get()), QStringLiteral("G"));
        QVERIFY(ui::builtinShortcutText("capture.record", store_.get()).isEmpty());
        QVERIFY(ui::builtinShortcutText("pin.shadow", store_.get()).isEmpty());
        const auto prefs = store_->shortcutPreferences();
        QVERIFY(prefs.globalActions.find("Alt+1") != std::string::npos);

        ui::SettingsDialogShell dialog(store_->current(), store_.get());
        dialog.setCurrentPageIndex(6);
        dialog.show();
        auto* clearAll = dialog.findChild<QPushButton*>("clearAllGlobalShortcuts");
        QVERIFY(clearAll);
        QTimer::singleShot(0, [] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(QMessageBox::Yes)->click();
        });
        clearAll->click();
        QVERIFY(dialog.close());
        const auto cleared = store_->shortcutPreferences();
        const auto actions = QJsonDocument::fromJson(QByteArray::fromStdString(cleared.globalActions)).array();
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.first().toObject().value("shortcut").toString("missing"), QString(""));
        QCOMPARE(actions.first().toObject().value("name").toString(), QStringLiteral("custom"));

        const std::filesystem::path profile(data_->filePath("keys.pixconf").toStdWString());
        QVERIFY(store_->exportPixconf(profile).ok);
        QVERIFY(store_->save({}, contracts::ShortcutPreferences{}).ok);
        QVERIFY(store_->importPixconf(profile).ok);
        for (const auto& spec : contracts::globalShortcuts) QVERIFY2((store_->current().*spec.key).empty(), spec.field);
        QCOMPARE(store_->shortcutPreferences().globalActions, cleared.globalActions);
        QCOMPARE(ui::builtinShortcutText("pin.lock", store_.get()), QStringLiteral("Y"));
        QVERIFY(ui::builtinShortcutText("pin.shadow", store_.get()).isEmpty());
    }

    void closePersistsLiveEdits_data() {
        QTest::addColumn<int>("method");
        QTest::newRow("window-close") << 0;
        QTest::newRow("escape") << 1;
        QTest::newRow("accept") << 2;
        QTest::newRow("shutdown") << 3;
    }

    void closePersistsLiveEdits() {
        QFETCH(int, method);
        QVERIFY(store_->save({}).ok);
        const auto original = fileBytes();
        {
            ui::SettingsDialogShell dialog(store_->current(), store_.get());
            dialog.show();
            auto* check = dialog.fieldControl<QCheckBox>("shortcuts_disabled");
            QVERIFY(check);
            QSignalSpy changes(&dialog, &ui::SettingsDialogShell::settingsChanged);
            check->click();
            QCOMPARE(changes.size(), 1);
            QVERIFY(store_->current().shortcuts_disabled);
            QCOMPARE(fileBytes(), original);
            if (method == 0) QVERIFY(dialog.close());
            if (method == 1) QTest::keyClick(&dialog, Qt::Key_Escape);
            if (method == 2) dialog.accept();
            if (method != 3) {
                QVERIFY(!dialog.isVisible());
                QVERIFY(diskValue());
            }
        }
        QVERIFY(diskValue());
    }

    void focusedEditPersistsOnClose_data() {
        QTest::addColumn<int>("method");
        QTest::newRow("window-close") << 0;
        QTest::newRow("escape") << 1;
        QTest::newRow("accept") << 2;
    }

    void focusedEditPersistsOnClose() {
        QFETCH(int, method);
        auto settings = store_->defaults();
        settings.translate_provider = "ai";
        settings.ai_model = "original";
        QVERIFY(store_->save(settings).ok);
        const auto original = fileBytes();
        ui::SettingsDialogShell dialog(settings, store_.get());
        auto* field = dialog.fieldControl<QLineEdit>("ai_model");
        QVERIFY(field);
        dialog.show();
        for (int page = 0; page < dialog.pageCount() && !field->isVisible(); ++page)
            dialog.setCurrentPageIndex(page);
        QVERIFY(field->isVisible());
        dialog.activateWindow();
        field->setFocus();
        QTRY_VERIFY(field->hasFocus());
        field->selectAll();
        QTest::keyClicks(field, "edited");
        QCOMPARE(store_->current().ai_model, std::string("original"));
        QCOMPARE(fileBytes(), original);
        if (method == 0) QVERIFY(dialog.close());
        if (method == 1) QTest::keyClick(field, Qt::Key_Escape);
        if (method == 2) dialog.accept();
        QVERIFY(!dialog.isVisible());
        QCOMPARE(store_->current().ai_model, std::string("edited"));
        const auto reader = core::createSettingsStore();
        QVERIFY(reader->load().ok);
        QCOMPARE(reader->current().ai_model, std::string("edited"));
    }

#if defined(SWOOFRAME_HAS_CORE_AITOOLBOX)
    void recognitionUsesTheEditedModelBeforeTheSettingsWindowCloses() {
        QStringList requested;
        LocalHttpServer server([&](QTcpSocket& socket, const TestRequest& request) {
            requested.append(request.json().value("model").toString());
            LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("fixture")));
        });
        auto services = app::ServiceRegistry::createDefault(false);
        auto settings = services.settings->defaults();
        settings.translate_provider = "ai";
        settings.ai_api_base_url = server.url();
        settings.ai_api_key = "fixture";
        settings.ai_model = "original";
        settings.ai_use_vision = true;
        QVERIFY(services.settings->save(settings).ok);
        const auto original = fileBytes();
        ui::SettingsDialogShell dialog(settings, services.settings.get());
        dialog.show();
        auto* model = dialog.fieldControl<QLineEdit>("ai_model");
        QVERIFY(model);
        model->setText(QStringLiteral("edited"));
        QVERIFY(QMetaObject::invokeMethod(model, "editingFinished"));
        QCOMPARE(services.settings->current().ai_model, std::string("edited"));
        contracts::ImageBuffer frame(128, 64);
        frame.fillRgba(255, 255, 255);
        QVERIFY(services.aiToolbox->recognizeDocument(frame).ok);
        QCOMPARE(requested, QStringList{QStringLiteral("edited")});
        QCOMPARE(fileBytes(), original);
        QVERIFY(dialog.close());
        QVERIFY(store_->load().ok);
        QCOMPARE(store_->current().ai_model, std::string("edited"));
    }
#endif

    void failedCloseLeavesWindowAndDraftAvailableForRetry() {
        QDir folder(data_->path());
        QVERIFY(folder.mkdir("settings.json"));
        ui::SettingsDialogShell dialog(store_->current(), store_.get());
        dialog.show();
        auto* check = dialog.fieldControl<QCheckBox>("shortcuts_disabled");
        QVERIFY(check);
        check->click();
        QVERIFY(!dialog.close());
        QVERIFY(dialog.isVisible());
        QVERIFY(dialog.connectivityStatusLabel()->text().startsWith(QStringLiteral("设置未保存：")));
        QVERIFY(check->isChecked());
        QVERIFY(store_->current().shortcuts_disabled);
        QVERIFY(folder.rmdir("settings.json"));
        QVERIFY(dialog.close());
        QVERIFY(diskValue());
    }

    void importAndRestoreUseTheOpenDialogValuesUntilClose() {
        QVERIFY(store_->save({}).ok);
        const auto original = fileBytes();
        ui::SettingsDialogShell dialog(store_->current(), store_.get());
        dialog.show();
        auto* check = dialog.fieldControl<QCheckBox>("shortcuts_disabled");
        QVERIFY(check);
        check->click();
        const auto path = data_->filePath("profile.json");
        QFile profile(path);
        QVERIFY(profile.open(QIODevice::WriteOnly));
        profile.write(R"({"schema":"swooframe-settings","version":1,"settings":{"shortcuts_disabled":false}})");
        profile.close();
        QSignalSpy changes(&dialog, &ui::SettingsDialogShell::settingsChanged);
        QVERIFY(dialog.importPixconfFile(path));
        QVERIFY(!check->isChecked());
        QCOMPARE(fileBytes(), original);
        QCOMPARE(changes.size(), 1);
        QVERIFY(dialog.importPixconfFile(data_->filePath("settings-before-import.json")));
        QVERIFY(check->isChecked());
        QCOMPARE(fileBytes(), original);
        QCOMPARE(changes.size(), 2);
        QVERIFY(dialog.close());
        QVERIFY(diskValue());
    }

    void appHotkeysForwardsProcessExclusionsAndKeepWhitelist() {
        auto cfg = store_->defaults();
        cfg.capture_hotkey = "F1";
        cfg.pin_hotkey = "F3";
        cfg.shortcuts_ignore_processes =
            R"([{"process":"acad.exe","keep":["capture_hotkey","custom:poly"]},{"process":"excel.exe","keep":[]}])";
        const contracts::ShortcutPreferences prefs{
            R"([{"id":"poly","name":"Polygon","shortcut":"Ctrl+F9","command":"screenshot","variant":"polygon","enabled":true,"show_in_tray":false}])",
            {}};
        QVERIFY(store_->save(cfg, prefs).ok);

        auto services = app::ServiceRegistry::createDefault(false);
        services.settings = std::move(store_);
        auto input = std::make_unique<fakes::FakeGlobalInputManager>();
        auto* manager = input.get();
        services.globalInput = std::move(input);
        app::AppController controller(std::move(services));
        QVERIFY(controller.initializeTray(false, false));

        const auto& rules = manager->shortcutExclusionRules();
        QCOMPARE(rules.size(), std::size_t(2));
        QCOMPARE(rules[0].process, std::string("acad.exe"));
        QCOMPARE(rules[0].keepActions.size(), std::size_t(2));
        QCOMPARE(rules[0].keepActions[0], contracts::GlobalActionId::Capture);
        QCOMPARE(static_cast<int>(rules[0].keepActions[1]), 32);
        QCOMPARE(rules[1].process, std::string("excel.exe"));
        QVERIFY(rules[1].keepActions.empty());
    }
};

QTEST_MAIN(AppSettingsPersistenceTest)
#include "test_app_settings_persistence.moc"
