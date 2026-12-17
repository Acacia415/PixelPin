#include <algorithm>
#include <cstring>

#include <QApplication>
#include <QCheckBox>
#include <QFileInfo>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMargins>
#include <QPainter>
#include <QPrinter>
#include <QScopeGuard>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/fakes/fake_annotation_engine.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_longshot_stitcher.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_translator_service.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/workflows/image_edit_window.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"

Q_DECLARE_METATYPE(swooframe::contracts::TranslatedBlock)
Q_DECLARE_METATYPE(swooframe::contracts::StitchUpdate)

namespace {

swooframe::contracts::ImageBuffer makePatternBuffer(int w, int h, uint8_t seedR) {
    swooframe::contracts::ImageBuffer buf(w, h);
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
    void translatedImageUsesTheSameReadableInkInBothThemes() {
        using namespace swooframe;
        const auto original = qApp->palette();
        const auto restore = qScopeGuard([original] { qApp->setPalette(original); });
        QImage source(700, 124, QImage::Format_RGBA8888);
        source.fill(Qt::white);
        source.setDevicePixelRatio(1.5);
        const std::vector<contracts::TranslatedBlock> blocks{
            {0, {8, 8, 204, 24}, {}, "你好，Irish：", true},
            {1, {8, 44, 672, 70}, {}, "感谢你的更新！\n请确认订阅状态。", true}};
        QImage reference;
        for (bool dark : {false, true}) {
            auto palette = original;
            palette.setColor(QPalette::Text, dark ? QColor("#eaf2fc") : QColor("#1b2d44"));
            qApp->setPalette(palette);
            const auto image = ui::renderInPlaceTranslatedImage(source, blocks);
            if (qEnvironmentVariableIsSet("SWOOFRAME_RELEASE_PREVIEWS")) {
                const auto name = dark ? "translated-dark.png" : "translated-light.png";
                QVERIFY(image.save(QDir(qEnvironmentVariable("SWOOFRAME_RELEASE_PREVIEWS")).filePath(name)));
            }
            QCOMPARE(image.devicePixelRatio(), source.devicePixelRatio());
            QCOMPARE(image.pixelColor(0, 0), QColor(Qt::white));
            for (const auto& block : blocks) {
                const auto r = block.bounds;
                int legible = 0;
                for (int y = r.y; y < r.y + r.height; ++y)
                    for (int x = r.x; x < r.x + r.width; ++x)
                        if (ui::contrastRatio(image.pixelColor(x, y), QColor("#f8fafc")) >= 4.5) ++legible;
                QVERIFY2(legible > 40, dark ? "Dark UI washed out translated text" : "Missing translated text");
            }
            if (reference.isNull()) reference = image;
            else QCOMPARE(image, reference);
        }
    }

    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        qRegisterMetaType<swooframe::contracts::TranslatedBlock>();
        qRegisterMetaType<swooframe::contracts::StitchUpdate>();
    }

    void translationBoundsArePhysicalPixelsAtFractionalAndDoubleScale() {
        QImage source(240, 120, QImage::Format_RGBA8888);
        source.fill(Qt::black);
        const std::vector<swooframe::contracts::TranslatedBlock> blocks{
            {0, {132, 66, 84, 40}, "source", "Target", true}};
        const auto reference = swooframe::ui::renderInPlaceTranslatedImage(source, blocks);
        QCOMPARE(reference.format(), QImage::Format_ARGB32);
        QCOMPARE(reference.pixelColor(215, 105), QColor("#f8fafc"));
        for (const auto scale : {1.25, 1.5, 1.75, 2.0}) {
            source.setDevicePixelRatio(scale);
            auto result = swooframe::ui::renderInPlaceTranslatedImage(source, blocks);
            QCOMPARE(result.devicePixelRatio(), scale);
            result.setDevicePixelRatio(1);
            QCOMPARE(result, reference);
            QCOMPARE(source.pixelColor(215, 105), QColor(Qt::black));
        }
        swooframe::ui::OverlayTranslateLayer layer;
        layer.beginSimulatedStream();
        layer.applyStreamBlock(blocks.front());
        layer.finishSimulatedStream(true);
        const auto original = makePatternBuffer(240, 120, 42);
        const auto output = layer.composeTranslatedSelection(original, {0, 0, 240, 120});
        const QImage rgba(output.data(), 240, 120, output.stride(), QImage::Format_RGBA8888);
        QCOMPARE(rgba.pixelColor(0, 0), QColor(42, 40, 175));
        QCOMPARE(rgba.pixelColor(215, 105), QColor("#f8fafc"));
    }

    void renderedTranslationUsesOriginalPixelSizeAndClearsWithTheSelection() {
        using namespace swooframe;
        class PictureService final : public contracts::ITranslatorService {
        public:
            contracts::TranslationOutcome translate(const contracts::TranslateRequest& request, StreamCallback,
                                                    std::stop_token) override {
                auto image = std::make_shared<contracts::ImageBuffer>(request.image.width(), request.image.height());
                image->fillRgba(171, 205, 239);
                contracts::TranslationOutcome outcome;
                outcome.renderedImage = std::move(image);
                return outcome;
            }
            contracts::ConnectivityReport verifyConnectivity(const contracts::TranslateRequest&, std::stop_token) override {
                return {};
            }
            void clearCache() override {}
        } translator;
        contracts::SettingsData settings;
        settings.translate_provider = "baidu";
        const auto input = makePatternBuffer(90, 40, 42);
        const contracts::PixelRect selection{10, 15, 90, 40};
        ui::OverlayTranslateLayer layer(&translator);
        QVERIFY(layer.startInPlaceTranslation(input, settings));
        QVERIFY(layer.hasTranslatedBlocks());
        QVERIFY(layer.blocks().empty());
        const auto translated = layer.composeTranslatedSelection(input, selection);
        QCOMPARE(translated.rowPtr(39)[89 * 4], 171);
        QImage preview(120, 60, QImage::Format_RGBA8888);
        preview.fill(Qt::black);
        QPainter painter(&preview);
        layer.paintInPlaceBlocks(painter, selection);
        painter.end();
        QCOMPARE(preview.pixelColor(10, 15), QColor("#abcdef"));
        QCOMPARE(preview.pixelColor(99, 54), QColor("#abcdef"));
        QCOMPARE(preview.pixelColor(9, 15), QColor(Qt::black));
        layer.clear();
        QVERIFY(!layer.hasTranslatedBlocks());
        QCOMPARE(layer.composeTranslatedSelection(input, selection).rowPtr(0)[0], 42);
    }

    void testInPlaceOverlayStreamingTranslationWithoutPopupWindow() {
        swooframe::fakes::FakeCaptureBackend fakeCapture;
        swooframe::fakes::FakeAnnotationEngine fakeAnnot;
        swooframe::fakes::FakeTranslatorService fakeTranslator;
        swooframe::fakes::FakeOcrEngine fakeOcr;
        fakeOcr.setCannedText("System Preferences", "Network Configuration");

        swooframe::contracts::SettingsData cfg{};
        cfg.element_detection = 0;
        cfg.translate_provider = "local";
        cfg.translate_target_lang = "zh-CHS";

        swooframe::ui::CaptureSession session(fakeCapture, cfg, nullptr);
        session.bindServices(&fakeAnnot, nullptr, nullptr, &fakeTranslator, &fakeOcr);
        session.showOverlays();
        session.setSelection(swooframe::contracts::PixelRect{60, 50, 280, 180});

        auto* overlay = session.screenWindows()[0].get();
        QVERIFY(overlay->toolbar()->isVisible());

        const int windowsBefore = visibleTopLevelCount();
        QSignalSpy streamSpy(&session.translateLayer(), &swooframe::ui::OverlayTranslateLayer::blockStreamed);

        QVERIFY(session.startInPlaceTranslation());

        QVERIFY(session.isActive());
        QVERIFY(!session.isModalOpen());
        QCOMPARE(visibleTopLevelCount(), windowsBefore);
        QVERIFY(session.translateLayer().isVisibleOverlay());
        QVERIFY(session.translateLayer().hasTranslatedBlocks());
        QVERIFY(streamSpy.count() >= 2);  // Partial stream token + completed block

        const QPixmap renderedWithTranslation = overlay->grab();
        QVERIFY(!renderedWithTranslation.isNull());

        QVERIFY(session.startInPlaceTranslation());
        QVERIFY(!session.translateLayer().isVisibleOverlay());
        QVERIFY(session.startInPlaceTranslation());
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

        QSignalSpy doneSpy(&session, &swooframe::ui::CaptureSession::completed);
        QVERIFY(session.commit(QStringLiteral("copy")));
        QCOMPARE(doneSpy.count(), 1);
        const auto finalBuf = doneSpy.first().at(1).value<swooframe::contracts::ImageBuffer>();
        QCOMPARE(finalBuf.width(), 280);
        QCOMPARE(finalBuf.height(), 180);
        QVERIFY(!std::ranges::equal(finalBuf.bytes(), rawBuf.bytes()));
    }

    void testLongShotPreviewHudGuideThumbnailManualUndoAndMismatchBanner() {
        swooframe::fakes::FakeLongShotStitcher fakeStitcher;
        swooframe::contracts::SettingsData cfg{};
        cfg.long_shot_init_action = 0;
        int seedCounter = 15;

        swooframe::ui::LongShotPreviewHud hud({80, 60, 220, 120}, cfg, &fakeStitcher, nullptr);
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
        QTRY_COMPARE(hud.frameCount(), 2);
        QCOMPARE(hud.totalHeightPx(), 180);

        QKeyEvent ctrlZ(QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier);
        QCoreApplication::sendEvent(&hud, &ctrlZ);
        QTRY_COMPARE(hud.frameCount(), 1);
        QCOMPARE(hud.totalHeightPx(), 120);
        QVERIFY(!hud.undoFrameButton()->isEnabled());

        // Inject overlap mismatch warning -> banner shows amber warning & thumbnail flags mismatch
        swooframe::contracts::StitchUpdate mismatchUpd;
        mismatchUpd.status = swooframe::contracts::StitchStatus::OverlapMismatchWarning;
        mismatchUpd.frameCount = 1;
        mismatchUpd.totalHeightPx = 120;
        mismatchUpd.previewImage = makePatternBuffer(220, 120, 50);
        mismatchUpd.warningMessage = "滚动过快导致重叠区失配";
        hud.applyStitchUpdate(mismatchUpd);

        QVERIFY(!hud.mismatchBanner()->isHidden());
        QCOMPARE(hud.mismatchLabel()->text(),
                 QStringLiteral("滚动太快或画面已变化。请缓慢滚回上一次匹配的位置，再继续截图。"));
        QVERIFY(hud.thumbnailWidget()->hasMismatchWarning());

        // Subsequent successful manual capture clears mismatch warning banner
        hud.manualCaptureButton()->click();
        QTRY_VERIFY(hud.mismatchBanner()->isHidden());
        QCOMPARE(hud.frameCount(), 2);
        QCOMPARE(hud.totalHeightPx(), 180);

        // Finish session into "image_edit" action
        QSignalSpy finishSpy(&hud, &swooframe::ui::LongShotPreviewHud::finishedWithImage);
        hud.editButton()->click();
        QTRY_COMPARE(finishSpy.count(), 1);
        QCOMPARE(finishSpy.first().at(1).toString(), QStringLiteral("longshot_edit"));
        const auto stitched = finishSpy.first().at(0).value<swooframe::contracts::ImageBuffer>();
        QCOMPARE(stitched.width(), 220);
        QCOMPARE(stitched.height(), 180);
    }

    void testImageEditWindowStripDeleteResizePadUndoRedoAndHeadlessPrint() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        swooframe::contracts::SettingsData cfg{};
        swooframe::ui::ImageEditWindow editor(makePatternBuffer(240, 180, 90), cfg);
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
        editor.setStripMode(swooframe::ui::StripDeleteMode::Vertical);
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
        QSignalSpy commitSpy(&editor, &swooframe::ui::ImageEditWindow::actionCommitted);
        QVERIFY(editor.copyAndClose());
        QCOMPARE(commitSpy.count(), 1);
        QCOMPARE(commitSpy.first().at(1).toString(), QStringLiteral("copy"));
    }
};

QTEST_MAIN(TranslateAndLongshotM4SuiteTest)
#include "test_ui_translate_and_longshot_m4.moc"
