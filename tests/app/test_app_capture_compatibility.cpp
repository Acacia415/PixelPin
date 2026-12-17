#include <QtTest>

#include "app_controller.hpp"
#include "autocad_capture_focus.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"
#include "ui/workflows/recorder_hud_window.hpp"

using namespace swooframe;

namespace {

class MixedBackend final : public contracts::ICaptureBackend {
public:
    std::vector<contracts::DisplayGeometry> enumerateDisplays() const override {
        return fake_.enumerateDisplays();
    }

    contracts::CaptureSnapshot captureAllDisplays(contracts::CaptureBackendKind preferred,
                                                  contracts::HdrToneMapFilter filter) override {
        auto snapshot = fake_.captureAllDisplays(preferred, filter);
        snapshot.frames.back().usedBackend = contracts::CaptureBackendKind::GdiFallback;
        return snapshot;
    }

    contracts::ImageBuffer composeSelection(const contracts::CaptureSnapshot& snapshot,
                                           const contracts::PixelRect& selection) const override {
        return fake_.composeSelection(snapshot, selection);
    }
private:
    fakes::FakeCaptureBackend fake_;
};

}  // namespace

class AppCaptureCompatibilityTest final : public QObject {
    Q_OBJECT

private slots:
    void drawingFocusOnlyForWinDragStartingInAutoCadViewport() {
        using app::AutoCadCaptureFocus;
        using contracts::MouseGesturePhase;
        contracts::MouseGestureEvent gesture;
        gesture.chordMask = 0x10000080;
        QVERIFY(AutoCadCaptureFocus::matches(&gesture, u"ACAD.exe", u"Afx:123:28", u"MDIClient"));
        QVERIFY(AutoCadCaptureFocus::matches(&gesture, u"acadlt.exe", u"Afx:123:28", u"MDIClient"));
        QVERIFY(!AutoCadCaptureFocus::matches(nullptr, u"acad.exe", u"Afx:123:28", u"MDIClient"));
        QVERIFY(!AutoCadCaptureFocus::matches(&gesture, u"other.exe", u"Afx:123:28", u"MDIClient"));
        QVERIFY(!AutoCadCaptureFocus::matches(&gesture, u"acad.exe", u"Edit", u"MDIClient"));
        QVERIFY(!AutoCadCaptureFocus::matches(&gesture, u"acad.exe", u"Afx:123:28", u"Toolbar"));
        gesture.phase = MouseGesturePhase::Dragging;
        QVERIFY(!AutoCadCaptureFocus::matches(&gesture, u"acad.exe", u"Afx:123:28", u"MDIClient"));
        gesture.phase = MouseGesturePhase::Started;
        gesture.chordMask = 0x02000080;
        QVERIFY(!AutoCadCaptureFocus::matches(&gesture, u"acad.exe", u"Afx:123:28", u"MDIClient"));
    }

    void explicitLegacyDxcamRejectsFallbackOnlyInAutoMode() {
        auto services = app::ServiceRegistry::createDefault(true);
        services.capture = std::make_unique<MixedBackend>();
        app::AppController controller(std::move(services));
        controller.setInteractiveUiEnabled(true);
        auto cfg = controller.currentSettings();
        cfg.capture_backend = "dxcam";
        cfg.capture_screenshot_mode = 2;
        controller.applyUpdatedSettings(cfg);
        QVERIFY(!controller.startCaptureSession({}, false));
        QVERIFY(!controller.activeCaptureSession());
        QVERIFY(controller.settingsDialog() && controller.settingsDialog()->isVisible());
        controller.settingsDialog()->hide();
        for (int mode : {0, 1}) {
            cfg.capture_screenshot_mode = mode;
            controller.applyUpdatedSettings(cfg);
            auto* capture = controller.startCaptureSession({}, false);
            QVERIFY(capture && capture->isActive());
            QCOMPARE(controller.currentSettings().capture_screenshot_mode, mode);
            QCOMPARE(capture->snapshot().frames.back().usedBackend, contracts::CaptureBackendKind::GdiFallback);
            capture->cancel();
        }
        cfg.capture_screenshot_mode = 2;
        cfg.capture_backend = "auto";
        controller.applyUpdatedSettings(cfg);
        QVERIFY(controller.startCaptureSession({}, false));
    }

    void emptyDesktopOpensSettingsAndAllowsRetry() {
        app::AppController controller(app::ServiceRegistry::createDefault(true));
        controller.setInteractiveUiEnabled(true);
        auto empty = std::make_unique<fakes::FakeCaptureBackend>();
        empty->setDisplays({});
        controller.services().capture = std::move(empty);
        QVERIFY(!controller.triggerCapture());
        QVERIFY(!controller.activeCaptureSession());
        QVERIFY(controller.settingsDialog() && controller.settingsDialog()->isVisible());
        controller.services().capture = std::make_unique<fakes::FakeCaptureBackend>();
        QVERIFY(controller.startCaptureSession({}, false));
    }

    void recorderAndLongShotOwnTheDesktopUntilCancelled() {
        app::AppController controller(app::ServiceRegistry::createDefault(true));
        const contracts::PixelRect rect{20, 20, 240, 180};
        auto* recorder = controller.openRecorderHud(rect);
        QVERIFY(recorder);
        QVERIFY(!controller.triggerCapture());
        QVERIFY(!controller.startCaptureSession({}, false));
        QCOMPARE(controller.captureTriggerCount(), 0);
        recorder->cancelRecording();
        QTRY_VERIFY(!controller.activeRecorderHud());
        contracts::ImageBuffer initial(rect.width, rect.height);
        initial.fillRgba(15, 30, 90, 255);
        auto* longShot = controller.openLongShotHud(rect, initial);
        QVERIFY(longShot);
        QVERIFY(!controller.triggerCapture());
        QVERIFY(!controller.startCaptureSession({}, false));
        QCOMPARE(controller.captureTriggerCount(), 0);
        longShot->cancelSession();
        QTRY_VERIFY(!controller.activeLongShotHud());
        QVERIFY(controller.startCaptureSession({}, false));
    }

    void immediateCaptureSupersedesPendingCountdown() {
        app::AppController controller(app::ServiceRegistry::createDefault(true));
        controller.desktopEntry()->actionRequested(QStringLiteral("delayScreenshot"));
        auto* capture = controller.startCaptureSession({}, false);
        QVERIFY(capture);
        capture->cancel();
        QTest::qWait(3300);
        QCOMPARE(controller.captureTriggerCount(), 0);
    }
};

QTEST_MAIN(AppCaptureCompatibilityTest)
#include "test_app_capture_compatibility.moc"
