#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRadioButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QWidget>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "ui/foundation/watermark.hpp"
#include "swooframe/fakes/fake_element_detector.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/magnifier_hud.hpp"
#include "ui/overlay/overlay_frame_painter.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/overlay/selection_info_bar.hpp"
#include "ui/overlay/selection_rect_controller.hpp"

class OverlayM1SuiteTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
    }

    void testMultiScreenTopologyCrosshairAndElementWheelHierarchy() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::fakes::FakeElementDetector fakeDetector;
        swooframe::contracts::SettingsData cfg{};
        cfg.capture_switch_animation = false;

        swooframe::ui::CaptureSession session(fakeCapture, cfg, &fakeDetector);
        session.showOverlays();
        QVERIFY(session.isActive());
        QCOMPARE(session.screenWindows().size(), std::size_t(2));
        QVERIFY(fakeDetector.isWarmedUp());

        auto* primaryOverlay = session.screenWindows()[0].get();
        auto* leftHiDpiOverlay = session.screenWindows()[1].get();
        QCOMPARE(primaryOverlay->geometry(), QRect(0, 0, 640, 360));
        QCOMPARE(leftHiDpiOverlay->geometry(), QRect(-320, 0, 320, 240));
        QVERIFY(primaryOverlay->windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(primaryOverlay->windowFlags().testFlag(Qt::WindowStaysOnTopHint));

        // Original crosshair cursor scales with screen DPR (23x23 @ 1.0, 31x31 @ 1.25)
        const QCursor c1 = swooframe::ui::buildCaptureCrossCursor(1.0);
        const QCursor c2 = swooframe::ui::buildCaptureCrossCursor(1.25);
        QCOMPARE(c1.pixmap().size(), QSize(23, 23));
        QCOMPARE(c2.pixmap().size(), QSize(31, 31));

        // Element hover detection + wheel parent/child hierarchy stepping
        session.moveCursor({120, 95});
        QVERIFY(session.displaySelection().has_value());
        QCOMPARE(*session.displaySelection(), (swooframe::contracts::PixelRect{100, 80, 120, 36}));

        QVERIFY(session.handleWheel({120, 95}, 120));
        QCOMPARE(*session.displaySelection(), (swooframe::contracts::PixelRect{60, 50, 320, 180}));
        QVERIFY(session.handleWheel({120, 95}, 120));
        QCOMPARE(*session.displaySelection(), (swooframe::contracts::PixelRect{20, 20, 560, 320}));
        QVERIFY(session.handleWheel({120, 95}, -120));
        QCOMPARE(*session.displaySelection(), (swooframe::contracts::PixelRect{60, 50, 320, 180}));

        // Click without dragging locks hovered element into confirmed selection
        session.beginDrag({120, 95}, false);
        session.endDrag({120, 95});
        QVERIFY(session.selection().has_value());
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{60, 50, 320, 180}));

        // Offscreen paint verification of overlay surface
        QVERIFY(!primaryOverlay->grab().isNull());
        QVERIFY(!leftHiDpiOverlay->grab().isNull());
        session.cancel();
        QVERIFY(!session.isActive());
    }

    void testCrossMonitorDragAndAllEightSelectionHandles() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        QVERIFY(session.start());
        // Virtual bounds span (-400, 0) to (640, 360) => width 1040, height 360
        QCOMPARE(session.virtualBounds(), (swooframe::contracts::PixelRect{-400, 0, 1040, 360}));

        // Cross-monitor drag from negative HiDPI screen (-100, 40) to primary screen (149, 189)
        session.beginDrag({-100, 40}, true);
        session.updateDrag({149, 189});
        session.endDrag({149, 189});
        QVERIFY(session.selection().has_value());
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{-100, 40, 250, 150}));

        // Hit-test and micro-adjust all 8 handles: NW, N, NE, E, SE, S, SW, W
        const swooframe::contracts::PixelRect base{100, 80, 200, 120};  // right=300 (edge 299), bottom=200 (edge 199)
        session.setSelection(base);
        QCOMPARE(session.selectionHandleAt({100, 80}), swooframe::ui::SelectionHandle::NorthWest);
        QCOMPARE(session.selectionHandleAt({200, 80}), swooframe::ui::SelectionHandle::North);
        QCOMPARE(session.selectionHandleAt({299, 80}), swooframe::ui::SelectionHandle::NorthEast);
        QCOMPARE(session.selectionHandleAt({299, 140}), swooframe::ui::SelectionHandle::East);
        QCOMPARE(session.selectionHandleAt({299, 199}), swooframe::ui::SelectionHandle::SouthEast);
        QCOMPARE(session.selectionHandleAt({200, 199}), swooframe::ui::SelectionHandle::South);
        QCOMPARE(session.selectionHandleAt({100, 199}), swooframe::ui::SelectionHandle::SouthWest);
        QCOMPARE(session.selectionHandleAt({100, 140}), swooframe::ui::SelectionHandle::West);

        // Drag SE corner (+20, +10)
        session.beginDrag({299, 199}, false);
        session.updateDrag({319, 209});
        session.endDrag({319, 209});
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{100, 80, 220, 130}));

        // Drag NW corner (-10, -5)
        session.beginDrag({100, 80}, false);
        session.updateDrag({90, 75});
        session.endDrag({90, 75});
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{90, 75, 230, 135}));

        // Drag inside body to move (+15, +25)
        session.beginDrag({150, 120}, false);
        session.updateDrag({165, 145});
        session.endDrag({165, 145});
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{105, 100, 230, 135}));

        // Wheel symmetric expand (+1px each side) & arrow nudge
        QVERIFY(session.handleWheel({150, 120}, 120));
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{104, 99, 232, 137}));
        QVERIFY(session.nudgeSelection(1, 0, swooframe::ui::SelectionNudgeMode::Move));
        QCOMPARE(session.selection()->x, 105);

        // Outside auto-expand click
        session.beginDrag({360, 250}, false);
        session.endDrag({360, 250});
        QCOMPARE(session.selection()->right(), 361);
        QCOMPARE(session.selection()->bottom(), 251);
    }

    void testMagnifierHighestZOrderColorFormatsAndCopy() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.showOverlays();
        auto* primaryOverlay = session.screenWindows()[0].get();
        auto* magnifier = primaryOverlay->magnifierHud();

        session.moveCursor({120, 90});
        QVERIFY(magnifier->isVisible());
        QVERIFY(!magnifier->grab().isNull());

        // Inject extra sibling HUD widgets and open info options; magnifier must remain highest Z-order!
        session.setSelection(swooframe::contracts::PixelRect{80, 70, 160, 100});
        auto* dummyToolbar = new QWidget(primaryOverlay);
        dummyToolbar->setGeometry(80, 180, 200, 36);
        dummyToolbar->show();
        dummyToolbar->raise();
        primaryOverlay->registerOverlayHudChild(dummyToolbar);

        const QRectF pill = primaryOverlay->currentInfoPillRect();
        QVERIFY(!pill.isEmpty());
        primaryOverlay->updateInfoOptionsHover(pill.center());
        QVERIFY(primaryOverlay->infoOptionsPanel()->isVisible());

        // Move cursor away from pill so magnifier shows again and check child stacking order
        primaryOverlay->updateInfoOptionsHover(QPointF(350, 250));
        session.moveCursor({350, 250});
        QVERIFY(magnifier->isVisible());
        QCOMPARE(primaryOverlay->children().back(), static_cast<QObject*>(magnifier));

        // Shift tap cycles RGB -> #HEX; P toggles global/relative coordinates
        QCOMPARE(session.magnifierOptions().colorFormat, QStringLiteral("RGB"));
        QVERIFY(session.magnifierColorText().startsWith(QStringLiteral("rgb(")));

        QKeyEvent shiftPress(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
        QKeyEvent shiftRel(QEvent::KeyRelease, Qt::Key_Shift, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&shiftPress));
        QVERIFY(session.handleKeyRelease(&shiftRel));
        QCOMPARE(session.magnifierOptions().colorFormat, QStringLiteral("#HEX"));
        QVERIFY(session.magnifierColorText().startsWith(QLatin1Char('#')));

        QKeyEvent pPress(QEvent::KeyPress, Qt::Key_P, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&pPress));
        const auto relCoord = session.magnifierCoordinates();
        QVERIFY(relCoord.isRelative);
        QCOMPARE(relCoord.displayPoint, (swooframe::contracts::PixelPoint{350 - 80, 250 - 70}));

        // 'C' copies formatted color to clipboard and closes capture session
        QSignalSpy copySpy(&session, &swooframe::ui::CaptureSession::colorCopied);
        QKeyEvent cPress(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&cPress));
        QCOMPARE(copySpy.count(), 1);
        QVERIFY(!session.isActive());
        QCOMPARE(QApplication::clipboard()->text(), copySpy.takeFirst().at(0).toString());
    }

    void testPolygonDraftAndClippedOutput() {
        using namespace swooframe::contracts;
        swooframe::fakes::FakeCaptureBackend capture;
        SettingsData settings;
        settings.capture_polygon_corner_radius = 0;
        swooframe::ui::CaptureSession session(capture, settings);
        QVERIFY(session.start());

        auto* window = session.screenWindows().front().get();
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier);
        QVERIFY(session.isDrawingPolygon());
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(100, 100));
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(220, 100));
        QTest::keyClick(window, Qt::Key_Backspace);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(session.isActive());
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(100, 100));
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(220, 100));
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(100, 220));
        QTest::mouseClick(window, Qt::RightButton, {}, QPoint(100, 220));

        QCOMPARE(session.selection().value(), (PixelRect{100, 100, 120, 120}));
        QVERIFY(!session.polygonPath().isEmpty());
        QVERIFY(session.nudgeSelection(20, 10, swooframe::ui::SelectionNudgeMode::Move));
        QCOMPARE(session.selection().value(), (PixelRect{120, 110, 120, 120}));
        const auto preview = session.currentAnnotatedSelectionImage();
        QVERIFY(!preview.empty());
        QCOMPARE(preview.rowPtr(20)[20 * 4 + 3], uint8_t(255));
        QCOMPARE(preview.rowPtr(100)[100 * 4 + 3], uint8_t(0));

        QSignalSpy completed(&session, &swooframe::ui::CaptureSession::completed);
        QVERIFY(session.commit(QStringLiteral("pin")));
        QCOMPARE(completed.count(), 1);
        const auto result = completed.front().at(1).value<ImageBuffer>();
        QCOMPARE(result.rowPtr(20)[20 * 4 + 3], uint8_t(255));
        QCOMPARE(result.rowPtr(100)[100 * 4 + 3], uint8_t(0));
    }

    void testBuiltinHotkeyOverrideReplacesDefaultBinding() {
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeSettingsStore store;
        const auto settings = store.current();
        const swooframe::contracts::ShortcutPreferences overrides{
            {}, R"({"capture.copy":"Ctrl+Alt+F7","capture.mode_next":"F8"})"};
        QVERIFY(store.save(settings, overrides).ok);

        swooframe::ui::CaptureSession session(capture, settings);
        session.bindServices(nullptr, &store);
        QVERIFY(session.start());
        auto* window = session.screenWindows().front().get();
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier);
        QVERIFY(!session.isDrawingPolygon());
        QTest::keyClick(window, Qt::Key_F8);
        QVERIFY(session.isDrawingPolygon());
        QTest::keyClick(window, Qt::Key_F8);
        QVERIFY(!session.isDrawingPolygon());

        session.setSelection(swooframe::contracts::PixelRect{20, 20, 100, 70});
        QSignalSpy completed(&session, &swooframe::ui::CaptureSession::completed);
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(completed.count(), 0);
        QTest::keyClick(window, Qt::Key_F7, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(completed.count(), 1);
        QCOMPARE(completed.front().at(2).toString(), QStringLiteral("copy"));
    }

    void testLegacyWatermarkTemplateAndAutomaticOverlay() {
        QTemporaryDir sandbox;
        QVERIFY(sandbox.isValid());
        const QByteArray prior = qgetenv("SWOOFRAME_DATA_DIR");
        qputenv("SWOOFRAME_DATA_DIR", sandbox.path().toUtf8());
        const auto reset = qScopeGuard([prior]() {
            if (prior.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", prior);
        });
        swooframe::fakes::FakeSettingsStore store;
        QFile config(sandbox.filePath(QStringLiteral("watermark_state.json")));
        QVERIFY(config.open(QIODevice::WriteOnly));
        QVERIFY(config.write(R"({"text":"legacy","color":"#ff0000","position":7,"opacity":100,"angle":45})") > 0);
        config.close();
        QCOMPARE(swooframe::ui::watermarkTemplate(store), QStringLiteral("legacy"));
        QVERIFY(swooframe::ui::saveWatermarkTemplate(store, QStringLiteral("Swooframe $$ $yyyy-MM-dd$")));
        QVERIFY(config.open(QIODevice::ReadOnly));
        const auto state = QJsonDocument::fromJson(config.readAll()).object();
        config.close();
        QCOMPARE(state.value("position").toInt(), 7);
        QCOMPARE(state.value("angle").toInt(), 45);
        QCOMPARE(state.value("color").toString(), QStringLiteral("#ff0000"));
        const QDateTime date(QDate(2026, 12, 11), QTime(8, 9));
        QCOMPARE(swooframe::ui::expandWatermarkTemplate(swooframe::ui::watermarkTemplate(store), date),
                 QStringLiteral("Swooframe $ 2026-12-11"));

        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::contracts::SettingsData settings;
        settings.watermark_auto_add_screenshot = true;
        swooframe::ui::CaptureSession session(capture, settings);
        session.bindServices(nullptr, &store);
        QVERIFY(session.start());
        const swooframe::contracts::PixelRect area{30, 30, 250, 110};
        session.setSelection(area);
        const auto plain = capture.composeSelection(session.snapshot(), area);
        const auto stamped = session.currentAnnotatedSelectionImage();
        QVERIFY(!stamped.empty());
        QVERIFY(!std::ranges::equal(plain.bytes(), stamped.bytes()));
        QVERIFY(session.canvasBridge().undo());
        QVERIFY(std::ranges::equal(plain.bytes(), session.currentAnnotatedSelectionImage().bytes()));
        QKeyEvent watermark(QEvent::KeyPress, Qt::Key_Minus, Qt::ShiftModifier);
        QVERIFY(session.handleKeyPress(&watermark));
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("text"));
        QVERIFY(session.canvasBridge().uiStyle().watermarkMode);
        const auto manual = session.currentAnnotatedSelectionImage();
        QVERIFY(std::ranges::equal(manual.bytes(), stamped.bytes()));
        QSignalSpy complete(&session, &swooframe::ui::CaptureSession::completed);
        QVERIFY(session.commit(QStringLiteral("pin")));
        const auto saved = complete.front().at(1).value<swooframe::contracts::ImageBuffer>();
        QVERIFY(std::ranges::equal(saved.bytes(), stamped.bytes()));
    }

    void testLegacyHistoryShortcutsSwapTheCorrectScreenAndReturnToLive() {
        using namespace swooframe::contracts;
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakePinArchiveStore archive;
        SettingsData settings;
        settings.capture_history_areas_limit = 2;
        settings.capture_history_screenshots_limit = 1;
        const PixelRect older{-350, 30, 50, 70}, latest{30, 10, 60, 40};
        archive.recordCaptureArea({400, 500, 160, 120});
        archive.recordCaptureArea(older);
        archive.recordCaptureArea(latest);
        swooframe::ui::CaptureSession session(capture, settings);
        session.bindArchiveStore(&archive);
        const auto snapshot = capture.captureAllDisplays(CaptureBackendKind::Auto);
        const auto leftFrame = snapshot.frames[1].display.physical;
        const PixelPoint origin{snapshot.virtualBounds.x, snapshot.virtualBounds.y};
        const ImageBuffer& live = snapshot.frames[1].image;
        ImageBuffer history(25, 15);
        history.fillRgba(21, 31, 41);
        QVERIFY(archive.recordScreenshot(history, leftFrame, older, origin, 1));
        QVERIFY(session.start());

        const auto press = [&](int key, Qt::KeyboardModifiers buttons = Qt::NoModifier) {
            QKeyEvent event(QEvent::KeyPress, key, buttons);
            return session.handleKeyPress(&event);
        };
        QVERIFY(press(Qt::Key_R));
        QCOMPARE(session.selection().value(), latest);
        QVERIFY(press(Qt::Key_R));
        QCOMPARE(session.selection().value(), older);
        QVERIFY(press(Qt::Key_R));
        QCOMPARE(session.selection().value(), older);
        QVERIFY(press(Qt::Key_R, Qt::ShiftModifier));
        QCOMPARE(session.selection().value(), latest);

        QVERIFY(press(Qt::Key_Comma));
        QCOMPARE(session.selection().value(), older);
        QCOMPARE(session.snapshot().frames[1].image.width(), leftFrame.width);
        QCOMPARE(session.screenWindows()[1]->screenFrame().image.data()[0], 21);
        QCOMPARE(session.currentAnnotatedSelectionImage().data()[0], 21);
        QVERIFY(press(Qt::Key_Period));
        QCOMPARE(session.selection().value(), older);
        QVERIFY(std::ranges::equal(session.snapshot().frames[1].image.bytes(), live.bytes()));

        QVERIFY(press(Qt::Key_Comma));
        session.recordCaptureHistory(older);
        const auto recorded = archive.listScreenshots();
        QCOMPARE(recorded.size(), std::size_t(1));
        QVERIFY(std::ranges::equal(archive.readScreenshotFrame(recorded.front()).bytes(), live.bytes()));
        session.cancel();
    }

    void testPxDpInfoBarCoordinateEditorAndCommit() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;

        swooframe::ui::CaptureSession session(
            fakeCapture, cfg, nullptr, swooframe::contracts::PixelRect{10, 20, 300, 150});
        session.showOverlays();

        // Selection on DISPLAY2 (DPR = 1.25, physical -400..0): 250x125 px == 200x100 dp
        session.setSelection(swooframe::contracts::PixelRect{-300, 50, 250, 125});
        QVERIFY(session.informationText(*session.selection()).contains(QStringLiteral("250 × 125  px")));

        auto* leftOverlay = session.screenWindows()[1].get();
        leftOverlay->infoOptionsPanel()->dpRadio()->setChecked(true);
        QCOMPARE(session.measurementOptions().unit, QStringLiteral("dp"));
        QVERIFY(session.informationText(*session.selection()).contains(QStringLiteral("-240,40  200 × 100  dp")));

        // Open exact coordinate editor dialog ("自定义截图"), test negative coords, swap, ratio lock & accept
        auto* editor = session.openCoordinateEditor(leftOverlay);
        QVERIFY(editor != nullptr);
        QVERIFY(session.isModalOpen());

        QVERIFY(editor->applyLastSelection());
        QCOMPARE(editor->requestedRect(), (swooframe::contracts::PixelRect{10, 20, 300, 150}));

        editor->swapDimensions();
        QCOMPARE(editor->widthInput()->value(), 150);
        QCOMPARE(editor->heightInput()->value(), 300);

        editor->xInput()->setValue(-200);
        editor->yInput()->setValue(30);
        editor->widthInput()->setValue(320);
        editor->heightInput()->setValue(160);
        editor->lockRatioSwitch()->setChecked(true);
        editor->widthInput()->setValue(160);
        QCOMPARE(editor->heightInput()->value(), 80);

        editor->accept();
        QCoreApplication::processEvents();
        QVERIFY(!session.isModalOpen());
        QCOMPARE(*session.selection(), (swooframe::contracts::PixelRect{-200, 30, 160, 80}));
        QVERIFY(session.lockedAspectRatio().has_value());
        QVERIFY(std::abs(*session.lockedAspectRatio() - 2.0) < 1e-3);

        // Commit cross-screen / negative-coord selection via FakeCaptureBackend::composeSelection
        QSignalSpy completeSpy(&session, &swooframe::ui::CaptureSession::completed);
        QKeyEvent enterPress(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&enterPress));
        QCOMPARE(completeSpy.count(), 1);
        QVERIFY(!session.isActive());

        const auto args = completeSpy.takeFirst();
        const auto committedRect = args.at(0).value<swooframe::contracts::PixelRect>();
        const auto committedImg = args.at(1).value<swooframe::contracts::ImageBuffer>();
        QCOMPARE(committedRect, (swooframe::contracts::PixelRect{-200, 30, 160, 80}));
        QCOMPARE(committedImg.width(), 160);
        QCOMPARE(committedImg.height(), 80);

        session.showOverlays();
        session.setSelection(swooframe::contracts::PixelRect{100, 80, 200, 90});
        QVERIFY(session.openCoordinateEditor(nullptr));
        session.cancel();
        QVERIFY(!session.isActive());
        QVERIFY(!session.isModalOpen());
    }
};

QTEST_MAIN(OverlayM1SuiteTest)
#include "test_ui_overlay_m1.moc"
