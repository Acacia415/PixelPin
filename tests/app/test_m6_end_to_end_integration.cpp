#include <cstring>
#include <filesystem>
#include <memory>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include "app_controller.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_global_input.hpp"
#include "service_registry.hpp"
#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/workflows/history_center_dialog.hpp"
#include "ui/workflows/image_edit_window.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"
#include "ui/workflows/ocr_split_window.hpp"
#include "ui/workflows/recorder_hud_window.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"

namespace {

class ScopedEnvVar final {
public:
    ScopedEnvVar(const char* name, const QByteArray& value) : name_(name), hadOld_(qEnvironmentVariableIsSet(name)) {
        if (hadOld_) oldValue_ = qgetenv(name);
        qputenv(name, value);
    }
    ~ScopedEnvVar() {
        if (hadOld_) qputenv(name_.constData(), oldValue_);
        else qunsetenv(name_.constData());
    }

private:
    QByteArray name_;
    QByteArray oldValue_;
    bool hadOld_ = false;
};

swooframe::contracts::ImageBuffer qimageToBuffer(const QImage& src) {
    const QImage rgba = src.convertToFormat(QImage::Format_RGBA8888);
    swooframe::contracts::ImageBuffer out(rgba.width(), rgba.height());
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(out.rowPtr(y), rgba.constScanLine(y), static_cast<std::size_t>(rgba.width()) * 4);
    }
    return out;
}

}  // namespace

class M6EndToEndIntegrationTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        Q_INIT_RESOURCE(config);
    }

    void testZeroFakeRealCoreServiceBinding() {
        auto reg = swooframe::app::ServiceRegistry::createDefault(false);
        QVERIFY(reg.allInitialized());
        QVERIFY(!reg.usingFakeConfig);
        QVERIFY(!reg.usingFakeCapture);
        QVERIFY(!reg.usingFakeOcr);
        QVERIFY2(!reg.anyFakeBound(), "Merged main build must bind 100% real swooframe_core_* implementations");
    }

    void testLegacyPythonSettingsAndPixconfCompatibility() {
        const QString sandboxBase = QDir::tempPath() + QStringLiteral("/m6_legacy_cfg_check");
        QDir(sandboxBase).removeRecursively();
        QVERIFY(QDir().mkpath(sandboxBase));
        const ScopedEnvVar dataEnv("SWOOFRAME_DATA_DIR", sandboxBase.toUtf8());

        // 1. Craft legacy Python v1.0.10 settings.json with extra legacy keys & custom fields
        QJsonObject legacyObj;
        legacyObj.insert(QStringLiteral("capture_hotkey"), QStringLiteral("Ctrl+Shift+A"));
        legacyObj.insert(QStringLiteral("pin_hotkey"), QStringLiteral("Ctrl+Shift+P"));
        legacyObj.insert(QStringLiteral("theme_color"), QStringLiteral("#ff1677ff"));
        legacyObj.insert(QStringLiteral("capture_hdr_filter"), 3);
        legacyObj.insert(QStringLiteral("pin_default_opacity"), 88);
        legacyObj.insert(QStringLiteral("record_fps"), 30);
        legacyObj.insert(QStringLiteral("translate_target_lang"), QStringLiteral("en"));
        legacyObj.insert(QStringLiteral("ai_api_key"), QStringLiteral("sk-test-secret-do-not-leak"));
        // Extra legacy Python v1.0.10 shortcut extension string & forward-compat key
        legacyObj.insert(
            QStringLiteral("global_shortcut_actions"),
            QStringLiteral("[{\"id\":\"shot_alt_z\",\"name\":\"快捷截图\",\"shortcut\":\"Alt+Z\","
                           "\"command\":\"screenshot\",\"enabled\":true}]"));
        legacyObj.insert(QStringLiteral("legacy_python_only_flag"), true);

        const QString settingsPath = sandboxBase + QStringLiteral("/settings.json");
        {
            QFile f(settingsPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(legacyObj).toJson(QJsonDocument::Indented));
        }

        auto reg = swooframe::app::ServiceRegistry::createDefault(false);
        QVERIFY(!reg.anyFakeBound());
        const auto loadRes = reg.settings->load();
        QVERIFY2(loadRes.ok, loadRes.errorMessage.c_str());
        const auto loaded = reg.settings->current();
        QCOMPARE(QString::fromStdString(loaded.capture_hotkey), QStringLiteral("Ctrl+Shift+A"));
        QCOMPARE(QString::fromStdString(loaded.pin_hotkey), QStringLiteral("Ctrl+Shift+P"));
        QCOMPARE(QString::fromStdString(loaded.theme_color), QStringLiteral("#ff1677ff"));
        QCOMPARE(loaded.capture_hdr_filter, 3);
        QCOMPARE(loaded.pin_default_opacity, 88);
        QCOMPARE(loaded.record_fps, 30);
        QCOMPARE(QString::fromStdString(loaded.translate_target_lang), QStringLiteral("en"));

        // Verify .pixconf export (redacting secrets) & import via real SettingsDialogShell + real ConfigStore
        swooframe::ui::SettingsDialogShell dlg(
            loaded, reg.settings.get(), reg.translator.get(), reg.systemIntegration.get(), reg.updater.get());
        QCOMPARE(dlg.pageCount(), 9);
        QCOMPARE(dlg.currentSettings(), loaded);
        QVERIFY(dlg.findFieldWidget("capture_hotkey"));
        QVERIFY(dlg.findFieldWidget("record_fps"));
        QVERIFY(dlg.findFieldWidget("pin_default_opacity"));
        const QString pixconfPath = sandboxBase + QStringLiteral("/backup.pixconf");
        QVERIFY(dlg.exportPixconfFile(pixconfPath, false));
        QVERIFY(QFileInfo::exists(pixconfPath));

        dlg.restoreAllDefaults();
        QCOMPARE(QString::fromStdString(reg.settings->current().capture_hotkey), QStringLiteral("Ctrl+1"));
        QVERIFY(dlg.importPixconfFile(pixconfPath));
        QCOMPARE(QString::fromStdString(reg.settings->current().capture_hotkey), QStringLiteral("Ctrl+Shift+A"));
        QVERIFY(reg.settings->current().ai_api_key.empty());
        const auto backup = sandboxBase + QStringLiteral("/settings-before-import.json");
        QFile backupFile(backup);
        QVERIFY(backupFile.open(QIODevice::ReadOnly));
        const auto savedBackup = backupFile.readAll();
        backupFile.close();
        QVERIFY(dlg.importPixconfFile(backup));
        QCOMPARE(reg.settings->current().capture_hotkey, std::string("Ctrl+1"));
        QVERIFY(backupFile.open(QIODevice::ReadOnly));
        QCOMPARE(backupFile.readAll(), savedBackup);

        // 2. If host %LOCALAPPDATA%\Swooframe\data\settings.json exists on this machine, verify zero-loss read-only load
        const QString hostLocalAppData = qEnvironmentVariable("LOCALAPPDATA");
        if (!hostLocalAppData.isEmpty()) {
            const QString hostSettings = QDir(hostLocalAppData).filePath(QStringLiteral("Swooframe/data/settings.json"));
            QFile hostFile(hostSettings);
            if (hostFile.exists() && hostFile.open(QIODevice::ReadOnly)) {
                const QByteArray rawBytes = hostFile.readAll();
                hostFile.close();
                const QString hostMirrorDir = QDir::tempPath() + QStringLiteral("/m6_host_mirror_cfg");
                QDir(hostMirrorDir).removeRecursively();
                QVERIFY(QDir().mkpath(hostMirrorDir));
                QFile mirrorFile(hostMirrorDir + QStringLiteral("/settings.json"));
                QVERIFY(mirrorFile.open(QIODevice::WriteOnly));
                mirrorFile.write(rawBytes);
                mirrorFile.close();

                const ScopedEnvVar mirrorEnv("SWOOFRAME_DATA_DIR", hostMirrorDir.toUtf8());
                auto hostReg = swooframe::app::ServiceRegistry::createDefault(false);
                const auto hostRes = hostReg.settings->load();
                QVERIFY2(hostRes.ok, hostRes.errorMessage.c_str());
            }
        }
    }

    void testStartupArchiveAndF1AreIndependent() {
        using namespace swooframe::contracts;
        QTemporaryDir sandbox;
        QVERIFY(sandbox.isValid());
        const ScopedEnvVar dataEnv("SWOOFRAME_DATA_DIR", sandbox.path().toUtf8());
        auto registry = swooframe::app::ServiceRegistry::createDefault(false);
        registry.capture = std::make_unique<swooframe::fakes::FakeCaptureBackend>();
        auto input = std::make_unique<swooframe::fakes::FakeGlobalInputManager>();
        auto* hotkeys = input.get();
        registry.globalInput = std::move(input);
        registry.ocr.reset();
        QVERIFY(registry.pinArchive->upsertGroup({"work", "Work", false}));

        PinArchiveItem record;
        record.image = ImageBuffer(80, 56);
        record.image.fillRgba(32, 90, 144, 255);
        record.screenBounds = {15, 20, 80, 56};
        const auto write = [&](const char* title, bool hidden, const char* group, bool closed) {
            record.id = title;
            record.title = title;
            record.hidden = hidden;
            record.groupId = group;
            record.closedAtEpochNs = closed ? std::optional<int64_t>(1796850000000000000) : std::nullopt;
            return registry.pinArchive->savePin(record);
        };
        QCOMPARE(write("visible", false, "default", false), "visible");
        QCOMPARE(write("hidden", true, "default", false), "hidden");
        QCOMPARE(write("other-group", false, "work", false), "other-group");
        QCOMPARE(write("closed", false, "default", true), "closed");

        const auto visibleTitles = [] {
            QStringList titles;
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* pin = qobject_cast<swooframe::ui::PinWindow*>(widget);
                if (pin && pin->isVisible()) titles.push_back(pin->pinTitle());
            }
            titles.sort();
            return titles;
        };
        {
            swooframe::app::AppController controller(std::move(registry));
            QVERIFY(controller.initializeTray(false));
            QCOMPARE(controller.openPinCount(), std::size_t(0));
            controller.setInteractiveUiEnabled(true);
            QCOMPARE(controller.openPinCount(), std::size_t(3));
            QCOMPARE(visibleTitles(), QStringList{QStringLiteral("visible")});

            hotkeys->simulateHotkey(GlobalActionId::Capture);
            auto* session = controller.activeCaptureSession();
            QVERIFY(session && session->isActive());
            const PixelRect selection{20, 20, 90, 70};
            session->setSelection(selection);
            hotkeys->simulateHotkey(GlobalActionId::Capture);
            QCOMPARE(controller.captureTriggerCount(), 1);
            QCOMPARE(controller.activeCaptureSession(), session);
            QCOMPARE(session->displaySelection().value(), selection);
            QCOMPARE(visibleTitles(), QStringList{QStringLiteral("visible")});

            session->cancel();
            hotkeys->simulateHotkey(GlobalActionId::Capture);
            QCOMPARE(controller.captureTriggerCount(), 2);
            QVERIFY(controller.activeCaptureSession()->isActive());
            controller.activeCaptureSession()->cancel();
            QCOMPARE(controller.openPinCount(), std::size_t(3));
            QCOMPARE(controller.services().pinArchive->loadGroupPins("default").size(), std::size_t(3));

            auto* history = controller.openHistoryCenter();
            QVERIFY(history->activatePinGroup(QStringLiteral("work")));
            QCOMPARE(visibleTitles(), QStringList{QStringLiteral("other-group")});

            auto settings = controller.currentSettings();
            settings.tray_middle_action = 16;
            controller.applyUpdatedSettings(settings);
            auto* tray = controller.findChild<QSystemTrayIcon*>();
            QVERIFY(tray);
            tray->activated(QSystemTrayIcon::MiddleClick);
            QCOMPARE(visibleTitles(), QStringList{QStringLiteral("other-group")});
            tray->activated(QSystemTrayIcon::MiddleClick);
            QVERIFY(visibleTitles().isEmpty());

            QVERIFY(history->activatePinGroup(QStringLiteral("default")));
            history->searchEdit()->setText(QStringLiteral("closed"));
            QCOMPARE(history->gridWidget()->count(), 1);
            history->gridWidget()->setCurrentRow(0);
            QVERIFY(history->restoreSelectedItem());
            QCOMPARE(visibleTitles(), QStringList{QStringLiteral("closed")});
            QCOMPARE(controller.openPinCount(), std::size_t(4));
            QCOMPARE(history->gridWidget()->count(), 0);
            QVERIFY(!history->restoreSelectedItem());
            QCOMPARE(controller.openPinCount(), std::size_t(4));
            QCOMPARE(controller.services().pinArchive->loadGroupPins("default", false).size(), std::size_t(3));
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* pin = qobject_cast<swooframe::ui::PinWindow*>(widget);
                if (pin && pin->pinTitle() == QStringLiteral("closed")) pin->close();
            }
            QCOMPARE(controller.openPinCount(), std::size_t(3));
            QCOMPARE(controller.services().pinArchive->loadGroupPins("default", false).size(), std::size_t(2));

            settings = controller.currentSettings();
            settings.pin_restore_on_startup = false;
            controller.applyUpdatedSettings(settings);
        }

        auto reopened = swooframe::app::ServiceRegistry::createDefault(false);
        QVERIFY(reopened.pinArchive);
        const auto work = reopened.pinArchive->loadGroupPins("work", false);
        QCOMPARE(work.size(), std::size_t(1));
        QVERIFY(work.front().hidden);
        reopened.globalInput = std::make_unique<swooframe::fakes::FakeGlobalInputManager>();
        swooframe::app::AppController controller(std::move(reopened));
        QVERIFY(controller.initializeTray(false));
        controller.setInteractiveUiEnabled(true);
        QCOMPARE(controller.openPinCount(), std::size_t(0));
        QVERIFY(visibleTitles().isEmpty());
    }

    void testGroupTransferAndClearUpdateTheOpenPinWindows() {
        using swooframe::app::AppController;
        using swooframe::app::ServiceRegistry;
        const QTemporaryDir sandbox(QDir::temp().filePath(QStringLiteral("m6-pin-groups-XXXXXX")));
        QVERIFY(sandbox.isValid());
        const ScopedEnvVar data("SWOOFRAME_DATA_DIR", sandbox.path().toUtf8());
        AppController controller(ServiceRegistry::createDefault(false));
        controller.setInteractiveUiEnabled(true);
        auto* history = controller.openHistoryCenter();
        QVERIFY(history->createPinGroup(QStringLiteral("work"), QStringLiteral("工作")));
        QVERIFY(history->createPinGroup(QStringLiteral("review"), QStringLiteral("评审")));
        QVERIFY(history->renamePinGroup(QStringLiteral("review"), QStringLiteral("最终评审")));
        QVERIFY(history->activatePinGroup(QStringLiteral("work")));
        QImage image(30, 20, QImage::Format_RGBA8888);
        image.fill(Qt::red);
        auto* pin = controller.spawnPinFromImage(image);
        QVERIFY(pin);
        QCOMPARE(pin->groupId(), QStringLiteral("work"));
        auto* other = controller.spawnPinFromImage(image);
        QVERIFY(other);
        swooframe::contracts::AnnotationPrimitive mark;
        mark.bounds = {3, 4, 12, 8};
        QVERIFY(pin->markup().canvas().engine().addPrimitive(mark) != 0);
        QVERIFY(other->markup().canvas().engine().primitives().empty());
        QVERIFY(controller.services().annotations->primitives().empty());
        QVERIFY(history->deletePinGroup(QStringLiteral("work"), QStringLiteral("review")));
        QCOMPARE(history->activeGroupId(), QStringLiteral("review"));
        QCOMPARE(pin->groupId(), QStringLiteral("review"));
        QVERIFY(pin->isVisible());
        QVERIFY(history->clearPinGroup(QStringLiteral("review")));
        QCOMPARE(controller.openPinCount(), std::size_t(0));
        QVERIFY(controller.services().pinArchive->loadGroupPins("review").empty());
        QCOMPARE(history->activeGroupId(), QStringLiteral("review"));
    }

    void testEndToEndWorkflowsOverRealCoreEngines() {
        const QString sandboxBase = QDir::tempPath() + QStringLiteral("/m6_e2e_workflows");
        QDir(sandboxBase).removeRecursively();
        QVERIFY(QDir().mkpath(sandboxBase));
        const ScopedEnvVar dataEnv("SWOOFRAME_DATA_DIR", sandboxBase.toUtf8());

        const QString sourceRoot = QStringLiteral(SWOOFRAME_SOURCE_ROOT);
        const QString modelsDir = QDir(sourceRoot).filePath(QStringLiteral("runtime/models"));
        const ScopedEnvVar modelEnv("SWOOFRAME_OCR_MODEL_DIR", modelsDir.toUtf8());

        auto reg = swooframe::app::ServiceRegistry::createDefault(false);
        QVERIFY(!reg.anyFakeBound());

        // In headless offscreen sessions without a Win32 desktop surface, supply a deterministic frame buffer
        // ONLY for display capture while keeping all other 13 Core engines 100% real.
        if (reg.capture->captureAllDisplays().empty()) {
            reg.capture = std::make_unique<swooframe::fakes::FakeCaptureBackend>();
        }

        swooframe::app::AppController controller(std::move(reg));
        QVERIFY(controller.initializeTray(false));
        controller.setInteractiveUiEnabled(true);
        QVERIFY(controller.desktopEntry() != nullptr);

        // 1. Capture -> Real AnnotationEngine draw -> Commit to Real PinWindow -> Archive to Real SQLite
        auto* session = controller.triggerCapture();
        QVERIFY(session != nullptr);
        QVERIFY(session->isActive());
        const swooframe::contracts::PixelRect sel{40, 30, 220, 140};
        session->setSelection(sel);
        session->canvasBridge().setActiveToolSlot(QStringLiteral("geometry"));
        QVERIFY(session->canvasBridge().beginPointerInteraction({60, 50}, sel, false, false));
        session->canvasBridge().updatePointerInteraction({180, 120}, sel, false);
        QVERIFY(session->canvasBridge().endPointerInteraction({180, 120}, sel, false));
        QVERIFY(session->canvasBridge().canUndo());

        QSignalSpy dispatchedSpy(&controller, &swooframe::app::AppController::workflowDispatched);
        QVERIFY(session->commit(QStringLiteral("pin")));
        QCOMPARE(controller.openPinCount(), static_cast<std::size_t>(1));
        QCOMPARE(dispatchedSpy.count(), 1);

        // Close active pins into real SQLite PinArchiveStore via HistoryCenter check
        auto* history = controller.openHistoryCenter();
        QVERIFY(history != nullptr);
        QVERIFY(!controller.services().pinArchive->recentCaptureAreas().empty());
        const auto entries = controller.services().pinArchive->listScreenshots();
        QCOMPARE(entries.size(), std::size_t(1));
        QVERIFY(!controller.services().pinArchive->readScreenshotFrame(entries.front()).empty());
        history->kindCombo()->setCurrentIndex(1);
        QCOMPARE(history->gridWidget()->count(), 1);
        history->gridWidget()->setCurrentRow(0);
        QVERIFY(history->restoreSelectedItem());
        QCOMPARE(controller.openPinCount(), std::size_t(2));
        auto historySettings = controller.currentSettings();
        historySettings.capture_history_areas_limit = 0;
        historySettings.capture_history_screenshots_limit = 0;
        controller.applyUpdatedSettings(historySettings);
        QVERIFY(controller.services().pinArchive->listScreenshots().empty());
        QVERIFY(controller.services().pinArchive->recentCaptureAreas().empty());
        QCOMPARE(controller.openPinCount(), std::size_t(2));
        QCOMPARE(history->gridWidget()->count(), 0);

        // 2. Quick-save workflow through real ImageCodec
        const QString englishFixture = QDir(sourceRoot).filePath(
            QStringLiteral("tests/core/m3/fixtures/english.png"));
        QImage fixtureImg(englishFixture);
        if (fixtureImg.isNull()) {
            fixtureImg = QImage(200, 80, QImage::Format_RGBA8888);
            fixtureImg.fill(Qt::white);
        }
        const auto fixtureBuf = qimageToBuffer(fixtureImg);
        QVERIFY(controller.dispatchSelectionAction({0, 0, fixtureBuf.width(), fixtureBuf.height()},
                                                   fixtureBuf, QStringLiteral("quick_save")));
        QTRY_VERIFY(!controller.lastQuickSavedPath().isEmpty());
        QVERIFY(QFileInfo::exists(controller.lastQuickSavedPath()));

        // 3. CLI --pin-file through real ImageCodec + real PinWindow
        const std::size_t pinsBeforeCli = controller.openPinCount();
        controller.handleCliArguments({QStringLiteral("--pin-file"), controller.lastQuickSavedPath()});
        QCOMPARE(controller.openPinCount(), pinsBeforeCli + 1);

        // 4. Real ONNX Runtime PP-OCRv6 inference -> OcrSplitWindow
        if (QFileInfo::exists(englishFixture) && QDir(modelsDir).exists()) {
            QVERIFY(controller.dispatchSelectionAction(
                {0, 0, fixtureBuf.width(), fixtureBuf.height()}, fixtureBuf, QStringLiteral("ocr")));
            QVERIFY(controller.lastOcrWindow() != nullptr);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.lastOcrWindow()->editor()->toPlainText().trimmed().isEmpty(), 20'000);
        }

        // 5. Real AI Toolbox Table Recognition & XLSX export + ImageEdit + LongShot + Recorder + Settings
        QVERIFY(controller.dispatchSelectionAction(
            {0, 0, fixtureBuf.width(), fixtureBuf.height()}, fixtureBuf, QStringLiteral("ocr_table")));
        QVERIFY(controller.lastAiDialog() != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(controller.lastAiDialog()->currentTableResult().ok, 20'000);
        const QString xlsxOut = sandboxBase + QStringLiteral("/m6_table.xlsx");
        QVERIFY(controller.lastAiDialog()->exportTableToXlsx(xlsxOut));
        QVERIFY(QFileInfo(xlsxOut).size() > 100);

        QVERIFY(controller.dispatchSelectionAction(
            {0, 0, fixtureBuf.width(), fixtureBuf.height()}, fixtureBuf, QStringLiteral("image_edit")));
        QVERIFY(controller.lastImageEditor() != nullptr);
        QVERIFY(controller.lastImageEditor()->rotate90(true));

        QVERIFY(controller.dispatchSelectionAction({10, 10, 200, 160}, fixtureBuf, QStringLiteral("long_shot")));
        QVERIFY(controller.activeLongShotHud() != nullptr);

        QVERIFY(controller.dispatchSelectionAction({10, 10, 200, 160}, fixtureBuf, QStringLiteral("record")));
        QVERIFY(controller.activeRecorderHud() != nullptr);

        auto* settingsDlg = controller.openSettingsCenter(3);
        QVERIFY(settingsDlg != nullptr);
        QCOMPARE(settingsDlg->currentPageIndex(), 3);
    }
};

QTEST_MAIN(M6EndToEndIntegrationTest)
#include "test_m6_end_to_end_integration.moc"
