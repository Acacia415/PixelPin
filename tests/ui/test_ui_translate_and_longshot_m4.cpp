#include <algorithm>
#include <cstring>

#include <QApplication>
#include <QCheckBox>
#include <QFileInfo>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMargins>
#include <QPrinter>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

#include "pixelpin/fakes/fake_annotation_engine.hpp"
#include "pixelpin/fakes/fake_capture_backend.hpp"
#include "pixelpin/fakes/fake_longshot_stitcher.hpp"
#include "pixelpin/fakes/fake_ocr_engine.hpp"
#include "pixelpin/fakes/fake_translator_service.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/workflows/image_edit_window.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"

Q_DECLARE_METATYPE(pixelpin::contracts::TranslatedBlock)
Q_DECLARE_METATYPE(pixelpin::contracts::StitchUpdate)

namespace {

pixelpin::contracts::ImageBuffer makePatternBuffer(int w, int h, uint8_t seedR) {
    pixelpin::contracts::ImageBuffer buf(w, h);
    for (int y = 0; y < h; ++y) {
        uint8_t* row = buf.rowPtr(y);
        for (int x = 0; x < w; ++x) {
            row[x * 4 + 0] = static_cast<uint8_t>((seedR + x * 3) % 255);
            row[x * 4 + 1] = static_cast<uint8_t>((40 + y * 5) % 255);
            row[x * 4 + 2] = 175;
            row[x * 4 + 3] = 255;
        }
    }
    return buf;
}

int visibleTopLevelCount() {
    int count = 0;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w && w->isVisible()) ++count;
    }
    return count;
}

}  // namespace

class TranslateAndLongshotM4SuiteTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        qRegisterMetaType<pixelpin::contracts::TranslatedBlock>();
        qRegisterMetaType<pixelpin::contracts::StitchUpdate>();
    }

    void testInPlaceOverlayStreamingTranslationWithoutPopupWindow() {
        pixelpin::fakes::FakeCaptureBackend fakeCapture;
        pixelpin::fakes::FakeAnnotationEngine fakeAnnot;
        pixelpin::fakes::FakeTranslatorService fakeTranslator;
        pixelpin::fakes::FakeOcrEngine fakeOcr;
        fakeOcr.setCannedText("System Preferences", "Network Configuration");

        pixelpin::contracts::SettingsData cfg{};
        cfg.element_detection = 0;
        cfg.translate_provider = "local";
        cfg.translate_target_lang = "zh-CHS";

        pixelpin::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.bindServices(&fakeAnnot, nullptr, nullptr, &fakeTranslator, &fakeOcr);
        session.showOverlays();
        session.setSelection(pixelpin::contracts::PixelRect{60, 50, 280, 180});

        auto* overlay = session.screenWindows()[0].get();
        QVERIFY(overlay->toolbar()->isVisible());

        const int windowsBefore = visibleTopLevelCount();
        QSignalSpy streamSpy(&session.translateLayer(), &pixelpin::ui::OverlayTranslateLayer::blockStreamed);

        // Trigger "translate" on main capture toolbar: MUST stay in current overlay without opening a result window!
        auto* translateBtn = overlay->toolbar()->actionButton(QStringLiteral("translate"));
        QVERIFY(translateBtn != nullptr);
        translateBtn->click();

        QVERIFY(session.isActive());
        QVERIFY(!session.isModalOpen());
        QCOMPARE(visibleTopLevelCount(), windowsBefore);
        QVERIFY(session.translateLayer().isVisibleOverlay());
        QVERIFY(session.translateLayer().hasTranslatedBlocks());
        QVERIFY(streamSpy.count() >= 2);  // Partial stream token + completed block

        const QPixmap renderedWithTranslation = overlay->grab();
        QVERIFY(!renderedWithTranslation.isNull());

        // Clicking "translate" again toggles original view vs in-place translated overlay
        translateBtn->click();
        QVERIFY(!session.translateLayer().isVisibleOverlay());
        translateBtn->click();
        QVERIFY(session.translateLayer().isVisibleOverlay());

        // Second full translation request on same image hits translator LRU cache
        const auto rawBuf = fakeCapture.composeSelection(session.snapshot(), *session.selection());
        QVERIFY(session.translateLayer().startInPlaceTranslation(rawBuf, cfg));
        QVERIFY(session.translateLayer().lastFromCache());

        // Progressive chunk-by-chunk simulated SSE token streaming + annotation on top
        session.translateLayer().beginSimulatedStream();
        QVERIFY(session.translateLayer().isTranslating());
        session.translateLayer().applyStreamBlock(
            {0, {10, 12, 220, 34}, "Streaming Source", "正在流式回填第一段...", false});
        QVERIFY(!overlay->grab().isNull());
        session.translateLayer().applyStreamBlock(
            {0, {10, 12, 220, 34}, "Streaming Source", "第一段流式译文已完整回填", true});
        session.translateLayer().finishSimulatedStream(true);
        QVERIFY(!session.translateLayer().isTranslating());

        // Draw an arrow annotation on top of the in-place translated selection and commit "copy"
        session.canvasBridge().setActiveToolSlot(QStringLiteral("arrow"));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(90, 120));
        QTest::mouseMove(overlay, QPoint(210, 160));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(210, 160));
        QCOMPARE(fakeAnnot.primitives().size(), std::size_t(1));

        QSignalSpy doneSpy(&session, &pixelpin::ui::CaptureSession::completed);
        QVERIFY(session.commit(QStringLiteral("copy")));
        QCOMPARE(doneSpy.count(), 1);
        const auto finalBuf = doneSpy.first().at(1).value<pixelpin::contracts::ImageBuffer>();
        QCOMPARE(finalBuf.width(), 280);
        QCOMPARE(finalBuf.height(), 180);
        QVERIFY(!std::ranges::equal(finalBuf.bytes(), rawBuf.bytes()));
    }

    void testLongShotPreviewHudGuideThumbnailManualUndoAndMismatchBanner() {
        pixelpin::fakes::FakeLongShotStitcher fakeStitcher;
        pixelpin::contracts::SettingsData cfg{};
        int seedCounter = 15;

        pixelpin::ui::LongShotPreviewHud hud({80, 60, 220, 120}, cfg, &fakeStitcher, nullptr);
        hud.setFrameSupplier([&seedCounter]() {
            seedCounter += 35;
            return makePatternBuffer(220, 120, static_cast<uint8_t>(seedCounter % 255));
        });

        QVERIFY(hud.startSession(makePatternBuffer(220, 120, 15)));
        QVERIFY(hud.isVisible());
        QVERIFY(hud.guideOverlay() != nullptr);
        QVERIFY(hud.guideOverlay()->isVisible());
        QVERIFY(hud.guideOverlay()->windowFlags().testFlag(Qt::WindowTransparentForInput));
        QCOMPARE(hud.frameCount(), 1);
        QCOMPARE(hud.totalHeightPx(), 120);
        QVERIFY(!hud.undoFrameButton()->isEnabled());
        QVERIFY(!hud.thumbnailWidget()->grab().isNull());

        // Manual frame capture x2 -> 3 frames, stitched height 120 + 60 + 60 = 240
        hud.manualCaptureButton()->click();
        QTRY_COMPARE(hud.frameCount(), 2);
        hud.manualCaptureButton()->click();
        QTRY_COMPARE(hud.frameCount(), 3);
        QCOMPARE(hud.totalHeightPx(), 240);
        QVERIFY(hud.undoFrameButton()->isEnabled());
        QCOMPARE(hud.thumbnailWidget()->viewportRange().first, 0.5);
        QCOMPARE(hud.thumbnailWidget()->viewportRange().second, 1.0);

        // Undo last frame via button and via Ctrl+Z shortcut
        hud.undoFrameButton()->click();
        QCOMPARE(hud.frameCount(), 2);
        QTRY_COMPARE(hud.totalHeightPx(), 180);

        QKeyEvent ctrlZ(QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier);
        QCoreApplication::sendEvent(&hud, &ctrlZ);
        QTRY_COMPARE(hud.frameCount(), 1);
        QCOMPARE(hud.totalHeightPx(), 120);
        QVERIFY(!hud.undoFrameButton()->isEnabled());

        // Inject overlap mismatch warning -> banner shows amber warning & thumbnail flags mismatch
        pixelpin::contracts::StitchUpdate mismatchUpd;
        mismatchUpd.status = pixelpin::contracts::StitchStatus::OverlapMismatchWarning;
        mismatchUpd.frameCount = 1;
        mismatchUpd.totalHeightPx = 120;
        mismatchUpd.previewImage = makePatternBuffer(220, 120, 50);
        mismatchUpd.warningMessage = "滚动过快导致重叠区失配";
        hud.applyStitchUpdate(mismatchUpd);

        QVERIFY(!hud.mismatchBanner()->isHidden());
        QVERIFY(hud.mismatchLabel()->text().contains(QStringLiteral("失配")));
        QVERIFY(hud.thumbnailWidget()->hasMismatchWarning());

        // Subsequent successful manual capture clears mismatch warning banner
        hud.manualCaptureButton()->click();
        QTRY_VERIFY(hud.mismatchBanner()->isHidden());
        QCOMPARE(hud.frameCount(), 2);
        QCOMPARE(hud.totalHeightPx(), 180);

        // Finish session into "image_edit" action
        QSignalSpy finishSpy(&hud, &pixelpin::ui::LongShotPreviewHud::finishedWithImage);
        hud.editButton()->click();
        QTRY_COMPARE(finishSpy.count(), 1);
        QCOMPARE(finishSpy.first().at(1).toString(), QStringLiteral("longshot_edit"));
        const auto stitched = finishSpy.first().at(0).value<pixelpin::contracts::ImageBuffer>();
        QCOMPARE(stitched.width(), 220);
        QCOMPARE(stitched.height(), 180);
    }

    void testImageEditWindowStripDeleteResizePadUndoRedoAndHeadlessPrint() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        pixelpin::contracts::SettingsData cfg{};
        pixelpin::ui::ImageEditWindow editor(makePatternBuffer(240, 180, 90), cfg);
        editor.show();
        QVERIFY(!editor.grab().isNull());
        QCOMPARE(editor.currentImage().size(), QSize(240, 180));

        // 1. Horizontal strip selection exposes floating stripDeleteCropButton and deletes 50px band
        editor.canvas()->setSelectionBand(40, 90);
        QVERIFY(!editor.canvas()->cropButton()->isHidden());
        QCOMPARE(editor.canvas()->cropButton()->objectName(), QStringLiteral("stripDeleteCropButton"));
        editor.canvas()->cropButton()->click();
        QCOMPARE(editor.currentImage().size(), QSize(240, 130));
        QVERIFY(editor.canUndo());

        // 2. Vertical strip delete removes 40px column band -> 200x130
        editor.setStripMode(pixelpin::ui::StripDeleteMode::Vertical);
        QVERIFY(editor.applyStripBandDelete(60, 100));
        QCOMPARE(editor.currentImage().size(), QSize(200, 130));

        // 3. Undo x2 & Redo x1 via Ctrl+Z / Ctrl+Y
        QKeyEvent ctrlZ(QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier);
        QCoreApplication::sendEvent(&editor, &ctrlZ);
        QCOMPARE(editor.currentImage().size(), QSize(240, 130));
        QCoreApplication::sendEvent(&editor, &ctrlZ);
        QCOMPARE(editor.currentImage().size(), QSize(240, 180));

        QKeyEvent ctrlY(QEvent::KeyPress, Qt::Key_Y, Qt::ControlModifier);
        QCoreApplication::sendEvent(&editor, &ctrlY);
        QCOMPARE(editor.currentImage().size(), QSize(240, 130));

        // 4. Locked-aspect-ratio resize spinbox sync + apply resize (240x130 -> 120x65)
        auto* resizeAction = editor.findChild<QPushButton*>(QStringLiteral("editor_resize"));
        QVERIFY(resizeAction);
        resizeAction->click();
        auto* dialog = editor.findChild<QDialog*>(QStringLiteral("imageEditResizeDialog"));
        QVERIFY(dialog);
        dialog->findChild<QSpinBox*>(QStringLiteral("editorResizeWidth"))->setValue(120);
        QCOMPARE(dialog->findChild<QSpinBox*>(QStringLiteral("editorResizeHeight"))->value(), 65);
        dialog->accept();
        QCOMPARE(editor.currentImage().size(), QSize(120, 65));

        // 5. Border padding expansion (+10 left/right, +15 top/bottom => 140x95) & 90° rotation (=> 95x140)
        const QColor padFill(240, 248, 255);
        QVERIFY(editor.expandCanvasPadding(QMargins(10, 15, 10, 15), padFill));
        QCOMPARE(editor.currentImage().size(), QSize(140, 95));
        QCOMPARE(editor.currentImage().pixelColor(2, 2), padFill);

        QVERIFY(editor.rotate90(true));
        QCOMPARE(editor.currentImage().size(), QSize(95, 140));

        // 6. Headless print rendering to PDF QPrinter inside D: drive sandbox temp directory
        const QString pdfPath = tempDir.filePath(QStringLiteral("m4_edited_print.pdf"));
        QPrinter pdfPrinter(QPrinter::HighResolution);
        pdfPrinter.setOutputFormat(QPrinter::PdfFormat);
        pdfPrinter.setOutputFileName(pdfPath);
        QVERIFY(editor.renderToPrinter(&pdfPrinter));
        QFileInfo pdfInfo(pdfPath);
        QVERIFY(pdfInfo.exists());
        QVERIFY(pdfInfo.size() > 100);

        // 7. Copy and close emits actionCommitted(..., "copy")
        QSignalSpy commitSpy(&editor, &pixelpin::ui::ImageEditWindow::actionCommitted);
        QVERIFY(editor.copyAndClose());
        QCOMPARE(commitSpy.count(), 1);
        QCOMPARE(commitSpy.first().at(1).toString(), QStringLiteral("copy"));
    }
};

QTEST_MAIN(TranslateAndLongshotM4SuiteTest)
#include "test_ui_translate_and_longshot_m4.moc"
