#include <algorithm>

#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/fakes/fake_annotation_engine.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/toolbar/annotation_subbar.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

class ToolbarAndCanvasM2SuiteTest final : public QObject {
    Q_OBJECT

private slots:
    void testAnnotationShortcutsSelectTheOriginalSubmodes() {
        using namespace swooframe::contracts;
        swooframe::fakes::FakeCaptureBackend capture;
        SettingsData settings;
        settings.mark_toolbar_buttons = "arrow,pencil";
        swooframe::ui::CaptureSession session(capture, settings);
        QVERIFY(session.start());
        session.setSelection(PixelRect{20, 30, 200, 130});
        const auto press = [&](int key) {
            QKeyEvent event(QEvent::KeyPress, key, Qt::ShiftModifier);
            return session.handleKeyPress(&event);
        };
        QVERIFY(press(Qt::Key_At));
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("arrow"));
        QCOMPARE(session.canvasBridge().uiStyle().arrowKind, AnnotationKind::Line);
        QVERIFY(press(Qt::Key_2));
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("arrow"));
        QVERIFY(press(Qt::Key_3));
        QCOMPARE(session.canvasBridge().uiStyle().arrowKind, AnnotationKind::Arrow);
        QVERIFY(press(Qt::Key_6));
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("pencil"));
        QCOMPARE(session.canvasBridge().uiStyle().pencilKind, AnnotationKind::Highlighter);
        QVERIFY(press(Qt::Key_5));
        QCOMPARE(session.canvasBridge().uiStyle().pencilKind, AnnotationKind::Brush);
        QVERIFY(!press(Qt::Key_1));
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("pencil"));
        session.cancel();
    }

    void testCaptureQrModesAndClipboardKeepTheSelectionActive() {
        using namespace swooframe::contracts;
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeOcrEngine ocr;
        ocr.setCannedQrPayload("https://swooframe.local/qr-regression");
        const PixelRect selected{100, 100, 160, 120};
        const QPoint marker(132, 132), card(132, 161);
        for (int mode = 0; mode <= 3; ++mode) {
            SettingsData settings;
            settings.element_detection = 0;
            settings.capture_qrcode_detect = mode;
            swooframe::ui::CaptureSession session(capture, settings);
            session.bindServices(nullptr, nullptr, nullptr, nullptr, &ocr);
            session.showOverlays();
            session.setSelection(selected);
            auto* screen = session.screenWindows().front().get();
            auto* action = screen->toolbar()->actionButton(QStringLiteral("qrcode"));
            QVERIFY(action);
            QCOMPARE(action->isHidden(), mode == 0);
            QCOMPARE(session.qrLayer().enabled(), mode >= 2);
            QCOMPARE(session.qrLayer().hitAt(*screen, marker).has_value(), mode == 2);
            QCOMPARE(session.qrLayer().hitAt(*screen, card).has_value(), mode == 3);
            if (mode == 0) {
                session.cancel();
                continue;
            }
            if (mode == 1) {
                action->click();
                QVERIFY(session.qrLayer().enabled());
            }
            const auto captured = session.currentAnnotatedSelectionImage();
            QSignalSpy copied(&session, &swooframe::ui::CaptureSession::qrCodeCopied);
            QTest::mouseClick(screen, Qt::LeftButton, Qt::NoModifier, mode == 3 ? card : marker);
            QCOMPARE(copied.count(), 1);
            QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("https://swooframe.local/qr-regression"));
            QVERIFY(session.isActive());
            QCOMPARE(session.selection().value(), selected);
            QVERIFY(std::ranges::equal(captured.bytes(), session.currentAnnotatedSelectionImage().bytes()));
            action->click();
            QVERIFY(!session.qrLayer().enabled());
            QVERIFY(!session.qrLayer().hitAt(*screen, marker));
            session.cancel();
        }
    }

    void initTestCase() {
        Q_INIT_RESOURCE(assets);
    }

    void testToolbarFrostedSurfaceCaretSubmodesAndFontSizeDropdown() {
        QImage backdrop(640, 140, QImage::Format_RGBA8888);
        for (int y = 0; y < backdrop.height(); ++y) {
            for (int x = 0; x < backdrop.width(); ++x) {
                backdrop.setPixelColor(x, y, QColor((x * 3) % 255, (y * 5) % 255, 180, 255));
            }
        }

        QWidget host;
        host.resize(640, 140);
        auto* toolbar = new swooframe::ui::CaptureMainToolbar(&host, 1);
        toolbar->setBackdropImage(backdrop);
        toolbar->move(16, 12);
        host.show();
        toolbar->show();

        // Main bar buttons have inMainBar=true (continuous frosted bar), secondary buttons have inMainBar=false
        auto* copyBtn = toolbar->actionButton(QStringLiteral("copy"));
        auto* ocrBtn = toolbar->actionButton(QStringLiteral("ocr"));
        QVERIFY(copyBtn != nullptr);
        QVERIFY(ocrBtn != nullptr);
        QVERIFY(copyBtn->isInMainBar());
        QVERIFY(!ocrBtn->isInMainBar());

        const QPixmap mainGrab = toolbar->grab();
        QVERIFY(!mainGrab.isNull());

        // Unified vector icons render non-empty transparent pixmaps
        for (const QString& act : {QStringLiteral("long_shot"), QStringLiteral("record"), QStringLiteral("copy")}) {
            const QPixmap iconPm = swooframe::ui::renderCaptureActionPixmap(act, 22, true);
            QVERIFY(!iconPm.isNull());
        }

        // Toggle "更多功能" secondary bar
        QVERIFY(toolbar->secondaryBar()->isHidden());
        toolbar->moreButton()->click();
        QVERIFY(!toolbar->secondaryBar()->isHidden());
        toolbar->moreButton()->click();
        QVERIFY(toolbar->secondaryBar()->isHidden());

        // Click right-side thin V caret on geometry, pencil, and arrow buttons to cycle submodes
        auto* geomBtn = toolbar->toolButton(QStringLiteral("geometry"));
        auto* pencilBtn = toolbar->toolButton(QStringLiteral("pencil"));
        auto* arrowBtn = toolbar->toolButton(QStringLiteral("arrow"));
        QVERIFY(geomBtn && geomBtn->hasSubmodeCaret());
        QCOMPARE(toolbar->uiStyle().geometryKind, swooframe::contracts::AnnotationKind::Rectangle);
        QTest::mouseClick(geomBtn, Qt::LeftButton, Qt::NoModifier, geomBtn->caretHitRect().center().toPoint());
        QCOMPARE(toolbar->activeToolSlot(), QStringLiteral("geometry"));
        QCOMPARE(toolbar->uiStyle().geometryKind, swooframe::contracts::AnnotationKind::Ellipse);

        QTest::mouseClick(pencilBtn, Qt::LeftButton, Qt::NoModifier, pencilBtn->caretHitRect().center().toPoint());
        QCOMPARE(toolbar->uiStyle().pencilKind, swooframe::contracts::AnnotationKind::Highlighter);

        QTest::mouseClick(arrowBtn, Qt::LeftButton, Qt::NoModifier, arrowBtn->caretHitRect().center().toPoint());
        QCOMPARE(toolbar->uiStyle().arrowKind, swooframe::contracts::AnnotationKind::Line);
        QTest::mouseClick(arrowBtn, Qt::LeftButton, Qt::NoModifier, arrowBtn->caretHitRect().center().toPoint());
        QCOMPARE(toolbar->uiStyle().arrowKind, swooframe::contracts::AnnotationKind::Polyline);

        // Select "text" tool and verify clickable font-size dropdown selector in AnnotationSubBar
        auto* textBtn = toolbar->toolButton(QStringLiteral("text"));
        QVERIFY(textBtn != nullptr);
        textBtn->click();
        QCOMPARE(toolbar->activeToolSlot(), QStringLiteral("text"));
        QVERIFY(!toolbar->subBar()->isHidden());

        QComboBox* fontCombo = toolbar->subBar()->fontSizeCombo();
        QVERIFY(fontCombo != nullptr);
        QVERIFY(!fontCombo->isHidden());
        QCOMPARE(fontCombo->objectName(), QStringLiteral("textAnnotationSizeCombo"));

        QSignalSpy styleSpy(toolbar, &swooframe::ui::CaptureMainToolbar::styleChanged);
        const int idx36 = fontCombo->findText(QStringLiteral("36"));
        QVERIFY(idx36 >= 0);
        fontCombo->setCurrentIndex(idx36);
        QCOMPARE(toolbar->uiStyle().coreStyle.fontSize, 36);
        QVERIFY(styleSpy.count() >= 1);
    }

    void testToolbarCustomizerDragReorderVisibilityAndWhiteScreenProtection() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::fakes::FakeSettingsStore fakeStore;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.bindServices(nullptr, &fakeStore, nullptr);
        session.showOverlays();
        session.setSelection(swooframe::contracts::PixelRect{60, 50, 280, 180});

        auto* primaryOverlay = session.screenWindows()[0].get();
        QVERIFY(primaryOverlay->toolbar()->isVisible());

        auto* dlg = session.openToolbarCustomizer(primaryOverlay, QStringLiteral("ocr"));
        QVERIFY(dlg != nullptr);
        QVERIFY(session.isModalOpen());
        QVERIFY(primaryOverlay->toolbar()->isHidden());

        // Offscreen render & white-screen protection audit (dialog must not render pure blank white)
        const QImage snap = dlg->grab().toImage();
        QVERIFY(!snap.isNull());
        int nonWhiteSamples = 0;
        for (int y = 8; y < snap.height() - 8; y += 16) {
            for (int x = 8; x < snap.width() - 8; x += 24) {
                const QColor c = snap.pixelColor(x, y);
                if (c.red() < 252 || c.green() < 252 || c.blue() < 252) ++nonWhiteSamples;
            }
        }
        QVERIFY(nonWhiteSamples > 10);

        // Adaptive dropdown width and three visibility options
        QVERIFY(!dlg->rowWidgets().empty());
        QComboBox* firstCombo = dlg->rowWidgets().front()->visibilityCombo();
        QVERIFY(firstCombo->width() >= 136);
        QCOMPARE(firstCombo->count(), 3);

        QSignalSpy cfgSpy(&session, &swooframe::ui::CaptureSession::functionButtonsChanged);
        QVERIFY(dlg->dragMoveAction(QStringLiteral("ocr"), 0));
        QCOMPARE(cfgSpy.count(), 0);
        QCOMPARE(fakeStore.saveCount(), 0);
        auto* cancel = dlg->findChild<QPushButton*>(QStringLiteral("cancelCaptureToolbarChanges"));
        QVERIFY(cancel);
        cancel->click();
        QVERIFY(primaryOverlay->toolbar()->isVisible());
        QVERIFY(!session.isModalOpen());

        dlg = session.openToolbarCustomizer(primaryOverlay, QStringLiteral("ocr"));
        QVERIFY(dlg);
        QCOMPARE(dlg->serializedValue(), QLatin1StringView(swooframe::ui::kDefaultCaptureFunctionButtons));
        QVERIFY(dlg->dragMoveAction(QStringLiteral("ocr"), 0));
        QVERIFY(dlg->setActionVisibility(QStringLiteral("ocr"), 0));
        QVERIFY(dlg->setActionVisibility(QStringLiteral("record"), 2));
        QCOMPARE(dlg->entries().front().first, QStringLiteral("ocr"));
        QCOMPARE(dlg->entries().front().second, 0);
        auto otherSettings = fakeStore.current();
        otherSettings.record_fps = 30;
        QVERIFY(fakeStore.save(otherSettings).ok);
        dlg->accept();
        QCOMPARE(cfgSpy.count(), 1);
        QCOMPARE(fakeStore.saveCount(), 2);
        QCOMPARE(fakeStore.current().record_fps, 30);
        QVERIFY(primaryOverlay->toolbar()->actionButton(QStringLiteral("ocr"))->isInMainBar());
        QVERIFY(primaryOverlay->toolbar()->actionButton(QStringLiteral("record"))->isHidden());

        dlg = session.openToolbarCustomizer(primaryOverlay, {});
        QVERIFY(dlg);
        dlg->restoreDefaults();
        QCOMPARE(dlg->serializedValue(), QLatin1StringView(swooframe::ui::kDefaultCaptureFunctionButtons));
        session.cancel();
        QCOMPARE(cfgSpy.count(), 1);
    }

    void testCanvasPrimitivesUndoRedoAndStrokeEdgeContinuation() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::fakes::FakeAnnotationEngine fakeEngine;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.bindServices(&fakeEngine, nullptr, nullptr);
        session.showOverlays();
        session.setSelection(swooframe::contracts::PixelRect{80, 60, 260, 180});

        auto* overlay = session.screenWindows()[0].get();
        QVERIFY(overlay->toolbar()->isVisible());

        // Activate geometry tool via Shift+1 shortcut and draw a rectangle inside selection
        QKeyEvent shift1(QEvent::KeyPress, Qt::Key_1, Qt::ShiftModifier);
        QVERIFY(session.handleKeyPress(&shift1));
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("geometry"));

        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(100, 80));
        QTest::mouseMove(overlay, QPoint(170, 130));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(170, 130));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));
        QCOMPARE(fakeEngine.primitives()[0].kind, swooframe::contracts::AnnotationKind::Rectangle);

        // Undo & Redo via Ctrl+Z / Ctrl+Y
        QKeyEvent ctrlZ(QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(session.handleKeyPress(&ctrlZ));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(0));
        QKeyEvent ctrlY(QEvent::KeyPress, Qt::Key_Y, Qt::ControlModifier);
        QVERIFY(session.handleKeyPress(&ctrlY));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));

        // Switch to pencil tool and test endpoint stroke continuation (within 8px)
        overlay->toolbar()->toolButton(QStringLiteral("pencil"))->click();
        QCOMPARE(session.canvasBridge().activeToolSlot(), QStringLiteral("pencil"));

        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(180, 100));
        QTest::mouseMove(overlay, QPoint(210, 120));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(230, 135));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(2));
        const uint64_t strokeId = fakeEngine.primitives()[1].id;
        const std::size_t initialPts = fakeEngine.primitives()[1].points.size();

        // Start second stroke 4px from previous endpoint (230, 135) -> continues same strokeId!
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(233, 137));
        QTest::mouseMove(overlay, QPoint(280, 150));
        // End right at the right selection border (80 + 260 - 1 = 339)
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(337, 155));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(2));
        QCOMPARE(fakeEngine.primitives()[1].id, strokeId);
        QVERIFY(fakeEngine.primitives()[1].points.size() > initialPts);

        // Selection-edge continuation: start 14px lower along the right selection border (beyond 8px endpoint tol, within 28px border tol)
        const std::size_t beforeEdgePts = fakeEngine.primitives()[1].points.size();
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(338, 169));
        QTest::mouseMove(overlay, QPoint(300, 190));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(270, 205));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(2));
        QVERIFY(fakeEngine.primitives()[1].points.size() > beforeEdgePts);

        // Wheel adjusts stroke width when annotation tool is active
        const int prevWidth = session.canvasBridge().uiStyle().coreStyle.strokeWidth;
        QVERIFY(session.handleWheel({200, 120}, 120));
        QCOMPARE(session.canvasBridge().uiStyle().coreStyle.strokeWidth, prevWidth + 1);

        // Commit "copy" rasterizes annotations onto output ImageBuffer
        const swooframe::contracts::ImageBuffer rawBefore =
            fakeCapture.composeSelection(session.snapshot(), *session.selection());
        QSignalSpy doneSpy(&session, &swooframe::ui::CaptureSession::completed);
        QVERIFY(session.commit(QStringLiteral("copy")));
        QCOMPARE(doneSpy.count(), 1);
        const auto outImg = doneSpy.takeFirst().at(1).value<swooframe::contracts::ImageBuffer>();
        QCOMPARE(outImg.width(), 260);
        QCOMPARE(outImg.height(), 180);
        QVERIFY(!std::ranges::equal(outImg.bytes(), rawBefore.bytes()));
    }

    void testAltSecondaryEditingInlineTextAndDoubleClickDotRemoval() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::fakes::FakeAnnotationEngine fakeEngine;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;
        cfg.capture_double_action = 1;  // Double-click => copy

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.bindServices(&fakeEngine, nullptr, nullptr);
        session.showOverlays();
        session.setSelection(swooframe::contracts::PixelRect{80, 60, 280, 200});
        auto* overlay = session.screenWindows()[0].get();

        // 1. Draw a rectangle at world (100, 80) -> (180, 140) => canvas bounds (20, 20, 81, 61)
        session.canvasBridge().setActiveToolSlot(QStringLiteral("geometry"));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(100, 80));
        QTest::mouseMove(overlay, QPoint(180, 140));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(180, 140));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));
        QCOMPARE(fakeEngine.primitives()[0].bounds, (swooframe::contracts::PixelRect{20, 20, 81, 61}));

        // 2. Switch to "pencil", hold Alt, and drag inside the rectangle body by (+30, +20) => moves rectangle!
        session.canvasBridge().setActiveToolSlot(QStringLiteral("pencil"));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::AltModifier, QPoint(130, 105));
        QTest::mouseMove(overlay, QPoint(160, 125));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::AltModifier, QPoint(160, 125));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));
        QCOMPARE(fakeEngine.primitives()[0].bounds, (swooframe::contracts::PixelRect{50, 40, 81, 61}));

        // Live color update on focused primitive + Delete key removal
        auto blueStyle = session.canvasBridge().uiStyle();
        blueStyle.setQStrokeColor(QColor(0, 120, 255));
        session.canvasBridge().setUiStyle(blueStyle);
        QCOMPARE(fakeEngine.primitives()[0].style.strokeColor.b, uint8_t(255));

        QKeyEvent delEv(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&delEv));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(0));

        // 3. Inline text annotation
        session.canvasBridge().setActiveToolSlot(QStringLiteral("text"));
        QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(120, 100));
        QVERIFY(session.canvasBridge().hasInlineTextEditor());
        session.canvasBridge().inlineTextEditor()->setPlainText(QStringLiteral("Swooframe M2"));
        QKeyEvent enterEv(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&enterEv));
        QVERIFY(!session.canvasBridge().hasInlineTextEditor());
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));
        QCOMPARE(fakeEngine.primitives()[0].kind, swooframe::contracts::AnnotationKind::FeatheredText);

        // 4. Double-click copy with "pencil" active must strip the initial single-click dot!
        session.canvasBridge().setActiveToolSlot(QStringLiteral("pencil"));
        QSignalSpy doneSpy(&session, &swooframe::ui::CaptureSession::completed);
        QTest::mouseDClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(240, 180));

        QCOMPARE(doneSpy.count(), 1);
        QCOMPARE(doneSpy.first().at(2).toString(), QStringLiteral("copy"));
        // Only the committed FeatheredText primitive remains; zero transient Brush dots!
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));
        QCOMPARE(fakeEngine.primitives()[0].kind, swooframe::contracts::AnnotationKind::FeatheredText);
    }

    void testOverlaySaveDialogExportAndDriveSandbox() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::fakes::FakeAnnotationEngine fakeEngine;
        swooframe::fakes::FakeSettingsStore fakeStore;
        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;
        cfg.capture_directory = tempDir.path().toStdString();

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.bindServices(&fakeEngine, &fakeStore, nullptr);
        session.showOverlays();
        session.setSelection(swooframe::contracts::PixelRect{40, 30, 160, 120});
        auto* overlay = session.screenWindows()[0].get();

        // Draw one serial number badge before saving
        session.canvasBridge().setActiveToolSlot(QStringLiteral("serial"));
        QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(90, 80));
        QCOMPARE(fakeEngine.primitives().size(), std::size_t(1));

        // Trigger "save" action from toolbar
        QSignalSpy savedSpy(&session, &swooframe::ui::CaptureSession::imageSaved);
        QSignalSpy doneSpy(&session, &swooframe::ui::CaptureSession::completed);
        overlay->toolbar()->actionButton(QStringLiteral("save"))->click();
        QVERIFY(session.isModalOpen());

        auto* saveDlg = session.activeSaveDialog();
        QVERIFY(saveDlg != nullptr);
        saveDlg->filenameEdit()->setText(QStringLiteral("m2_export_test.png"));
        QTRY_VERIFY(saveDlg->saveButton()->isEnabled());
        QVERIFY(saveDlg->saveToTargetPath());

        QTRY_COMPARE(savedSpy.count(), 1);
        QCOMPARE(doneSpy.count(), 1);
        QCOMPARE(doneSpy.first().at(2).toString(), QStringLiteral("save"));

        const QString savedFile = savedSpy.first().at(0).toString();
        QVERIFY(QFileInfo::exists(savedFile));
        const QImage loaded(savedFile);
        QVERIFY(!loaded.isNull());
        QCOMPARE(loaded.size(), QSize(160, 120));
        QVERIFY(saveDlg->isVisible());
        saveDlg->accept();
    }
};

QTEST_MAIN(ToolbarAndCanvasM2SuiteTest)
#include "test_ui_toolbar_and_canvas_m2.moc"
