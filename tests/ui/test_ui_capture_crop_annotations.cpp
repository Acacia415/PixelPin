#include <QtTest>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>

#include "swooframe/contracts/core_factories.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

using namespace swooframe::contracts;

class CaptureCropAnnotationsTest final : public QObject {
    Q_OBJECT

    static QImage imageOf(const ImageBuffer& data) {
        return QImage(data.data(), data.width(), data.height(), data.stride(), QImage::Format_RGBA8888).copy();
    }

    static QImage preview(swooframe::ui::OverlayCanvasBridge& canvas, PixelRect area, const QImage& input) {
        auto pixels = input.copy();
        QPainter painter(&pixels);
        painter.translate(-area.x, -area.y);
        canvas.paintAnnotations(painter, area, input);
        painter.end();
        return pixels;
    }

private slots:
    void manualStrengthSurvivesReopeningTheToolbarWithoutRememberingTheTool() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", folder.path().toUtf8());
        swooframe::fakes::FakeSettingsStore store;
        auto engine = swooframe::core::createAnnotationEngine();
        swooframe::ui::OverlayCanvasBridge canvas(engine.get(), {});
        canvas.bindMarkingServices(nullptr, &store);
        canvas.restoreMarkToolbar(false);
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QCOMPARE(canvas.uiStyle().coreStyle.effectStrength, 5);
        QVERIFY(canvas.adjustStyleByWheel(120));
        QCOMPARE(canvas.uiStyle().coreStyle.effectStrength, 6);
        auto style = canvas.uiStyle();
        style.selectManualMosaic(AnnotationKind::GaussianBlur);
        style.setManualStrength(34);
        canvas.setUiStyle(style);
        style.selectManualMosaic(AnnotationKind::Mosaic, true);
        style.setManualStrength(22);
        canvas.setUiStyle(style);
        swooframe::ui::OverlayCanvasBridge reopened(engine.get(), {});
        reopened.bindMarkingServices(nullptr, &store);
        reopened.restoreMarkToolbar(true);
        QCOMPARE(reopened.uiStyle().coreStyle.effectStrength, 6);
        QCOMPARE(reopened.uiStyle().manualBlurStrength, 34);
        QCOMPARE(reopened.uiStyle().manualTileSize, 22);
        QVERIFY(!reopened.uiStyle().manualIndependentTiles);
        SettingsData remember;
        remember.mark_remember_toolbar_selection = true;
        reopened.setSettings(remember);
        reopened.setActiveToolSlot(QStringLiteral("mosaic"));
        reopened.setUiStyle(style);
        swooframe::ui::OverlayCanvasBridge remembered(engine.get(), remember);
        remembered.bindMarkingServices(nullptr, &store);
        remembered.restoreMarkToolbar(false);
        QVERIFY(remembered.uiStyle().manualIndependentTiles);
        QCOMPARE(remembered.uiStyle().coreStyle.effectStrength, 22);
        QCOMPARE(remembered.uiStyle().manualPixelateStrength, 6);
    }

    void redactionsFollowDraftEditsLayerOrderAndUndoWithoutRevealingCoveredPixels() {
        auto engine = swooframe::core::createAnnotationEngine();
        swooframe::ui::OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect crop{-31, 12, 100, 80};
        ImageBuffer base(100, 80);
        base.fillRgba(201, 210, 220);
        const auto clean = imageOf(base);
        AnnotationPrimitive mask;
        mask.kind = AnnotationKind::Mosaic;
        mask.bounds = {1, 1, 96, 76};
        mask.style.mosaicShape = MosaicShape::Rectangle;
        mask.style.effectStrength = 14;
        QVERIFY(engine->addPrimitive(mask));
        AnnotationPrimitive cover;
        cover.bounds = {10, 10, 70, 58};
        cover.style.filled = true;
        cover.style.strokeColor = {0, 0, 0, 255};
        const auto id = engine->addPrimitive(cover);
        QVERIFY(id);
        mask.bounds = {18, 18, 54, 40};
        QVERIFY(engine->addPrimitive(mask));
        const auto compare = [&] {
            auto shown = preview(canvas, crop, clean);
            const auto exported = imageOf(canvas.composeAnnotatedSelection(base, crop));
            QCOMPARE(shown, exported);
        };
        compare();
        QCOMPARE(preview(canvas, crop, clean).pixelColor(43, 30), QColor(Qt::black));
        cover.style.strokeColor = {0, 255, 0, 255};
        QVERIFY(engine->updatePrimitive(id, cover));
        compare();
        QCOMPARE(preview(canvas, crop, clean).pixelColor(43, 30), QColor(Qt::green));
        cover.bounds.x += 52;
        QVERIFY(engine->updatePrimitive(id, cover));
        compare();
        QCOMPARE(preview(canvas, crop, clean).pixelColor(43, 30), clean.pixelColor(43, 30));
        QVERIFY(canvas.undo());
        compare();
        QCOMPARE(preview(canvas, crop, clean).pixelColor(43, 30), QColor(Qt::green));
        QVERIFY(canvas.redo());
        compare();
        auto changed = clean.copy();
        changed.fill(Qt::red);
        QCOMPARE(preview(canvas, crop, changed).pixelColor(43, 30), QColor(Qt::red));
        QVERIFY(engine->removePrimitive(id));
        compare();
        cover.bounds = {10, 10, 70, 58};
        QVERIFY(engine->addPrimitive(cover));
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({-15, 28}, crop, false, false));
        canvas.updatePointerInteraction({37, 65}, crop, false);
        QCOMPARE(preview(canvas, crop, clean).pixelColor(43, 30), QColor(Qt::green));
        QVERIFY(canvas.endPointerInteraction({37, 65}, crop, false));
        compare();
    }

    void focusedMosaicUsesVirtualDesktopAndMatchesCopyAndSavedPng_data() {
        QTest::addColumn<bool>("moveMask");
        QTest::addColumn<bool>("tiles");
        QTest::newRow("draw") << false << false;
        QTest::newRow("move") << true << false;
        QTest::newRow("independent tiles") << true << true;
    }

    void focusedMosaicUsesVirtualDesktopAndMatchesCopyAndSavedPng() {
        QFETCH(bool, moveMask);
        QFETCH(bool, tiles);
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        swooframe::fakes::FakeCaptureBackend capture;
        SettingsData settings;
        settings.capture_directory = folder.path().toStdString();
        settings.capture_show_magnifier = false;
        settings.capture_shortcut_tips = false;
        settings.capture_qrcode_detect = 0;
        settings.save_dialog_style = 1;
        const PixelRect crop{103, 75, 211, 153};
        QImage copied;
        for (bool save : {false, true}) {
            auto engine = swooframe::core::createAnnotationEngine();
            swooframe::ui::CaptureSession session(capture, settings);
            session.bindServices(engine.get());
            QVERIFY(session.start());
            session.setSelection(crop);
            auto& canvas = session.canvasBridge();
            canvas.setActiveToolSlot(QStringLiteral("mosaic"));
            auto style = canvas.uiStyle();
            style.selectManualMosaic(AnnotationKind::Mosaic, tiles);
            style.setManualStrength(14);
            canvas.setUiStyle(style);
            QVERIFY(canvas.beginPointerInteraction({121, 93}, crop, false, false));
            QVERIFY(canvas.endPointerInteraction({271, 202}, crop, false));
            QVERIFY(canvas.focusedPrimitiveId());
            const auto& clean = session.cleanSelectionImage();
            if (moveMask) {
                auto* screen = session.screenWindows().front().get();
                const auto start = engine->primitives().front();
                const auto mouseMove = [screen](QPoint pos, Qt::MouseButtons buttons) {
                    QMouseEvent event(QEvent::MouseMove, pos, screen->mapToGlobal(pos), Qt::NoButton, buttons, {});
                    QCoreApplication::sendEvent(screen, &event);
                };
                QVERIFY(canvas.movableMosaicAt({160, 130}, crop));
                mouseMove({160, 130}, Qt::NoButton);
                QCOMPARE(screen->cursor().shape(), Qt::SizeAllCursor);
                QTest::mousePress(screen, Qt::LeftButton, {}, QPoint(160, 130));
                mouseMove({180, 145}, Qt::LeftButton);
                const auto drag = preview(canvas, crop, clean);
                QCOMPARE(drag, imageOf(session.currentAnnotatedSelectionImage()));
                QTest::mouseRelease(screen, Qt::LeftButton, {}, QPoint(180, 145));
                QCOMPARE(engine->primitives().size(), 1u);
                QCOMPARE(engine->primitives().front().id, start.id);
                QCOMPARE(engine->primitives().front().bounds.x, start.bounds.x + 20);
                QCOMPARE(engine->primitives().front().bounds.y, start.bounds.y + 15);
                QCOMPARE(drag, preview(canvas, crop, clean));
            }
            auto shown = preview(canvas, crop, clean);
            auto full = capture.composeSelection(session.snapshot(), session.virtualBounds());
            auto item = engine->primitives().front();
            QCOMPARE(swooframe::ui::hasIndependentTiles(item), tiles);
            QVERIFY(!item.mosaicUsesScene);
            item.mosaicUsesScene = true;
            const auto x = crop.x - session.virtualBounds().x, y = crop.y - session.virtualBounds().y;
            item.bounds.x += x;
            item.bounds.y += y;
            const auto expected = engine->rasterizePrimitive(full, item).crop({x, y, crop.width, crop.height});
            QCOMPARE(shown, imageOf(expected));
            QCOMPARE(shown, imageOf(session.currentAnnotatedSelectionImage()));
            QVERIFY(shown != clean);
            if (!save) {
                connect(&session, &swooframe::ui::CaptureSession::completed, this,
                        [&](const PixelRect&, const ImageBuffer& image, const QString& action) {
                    if (action == QStringLiteral("copy")) copied = imageOf(image);
                });
                QVERIFY(session.commit(QStringLiteral("copy")));
                QCOMPARE(copied, shown);
            } else {
                QCOMPARE(copied, shown);
                auto* dialog = session.openSaveDialog();
                QVERIFY(dialog);
                dialog->filenameEdit()->setText(QStringLiteral("mosaic"));
                QTRY_VERIFY(dialog->saveButton()->isEnabled());
                QVERIFY(dialog->saveToTargetPath());
                const auto path = folder.filePath(QStringLiteral("mosaic.png"));
                QTRY_VERIFY(!QImage(path).isNull());
                QCOMPARE(QImage(path).convertToFormat(QImage::Format_RGBA8888), copied);
            }
        }
    }

    void losingFocusSwitchesFromScenePitchToLocalPitchAndRefreshesAfterSliderChange() {
        ImageBuffer base(42, 28);
        base.fillRgba(0, 0, 0);
        for (int y = 0; y < 28; ++y) base.rowPtr(y)[9 * 4] = 255;
        const auto clean = imageOf(base);
        const PixelRect crop{0, 0, 42, 28};
        auto engine = swooframe::core::createAnnotationEngine();
        swooframe::ui::OverlayCanvasBridge canvas(engine.get(), {});
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({7, 4}, crop, false, false));
        QVERIFY(canvas.endPointerInteraction({20, 17}, crop, false));
        const auto initial = preview(canvas, crop, clean);
        auto style = canvas.uiStyle();
        style.setManualStrength(14);
        canvas.setUiStyle(style);
        const auto focused = preview(canvas, crop, clean);
        QVERIFY(focused != initial);
        QCOMPARE(focused.pixelColor(14, 10).red(), 0);
        QCOMPARE(focused, imageOf(canvas.composeAnnotatedSelection(base, crop)));
        canvas.dismissMarkTool();
        const auto local = preview(canvas, crop, clean);
        QCOMPARE(local.pixelColor(14, 10).red(), 18);
        QCOMPARE(local, imageOf(canvas.composeAnnotatedSelection(base, crop)));
        QVERIFY(!engine->primitives().front().mosaicUsesScene);
    }

    void draggingReusesTheGridUntilTheUnderlyingSceneChanges() {
        const PixelRect crop{30, 15, 100, 80};
        ImageBuffer base(crop.width, crop.height);
        base.fillRgba(20, 30, 40);
        for (int y = 0; y < crop.height; ++y) base.rowPtr(y)[33 * 4] = 255;
        const auto clean = imageOf(base);
        auto engine = swooframe::core::createAnnotationEngine();
        swooframe::ui::OverlayCanvasBridge canvas(engine.get(), {});
        int reads = 0;
        canvas.setDesktopBounds({-70, 0, 300, 100});
        canvas.setMosaicSceneProvider([&] {
            ++reads;
            ImageBuffer full(300, 100);
            full.fillRgba(2, 3, 4);
            return full;
        });
        AnnotationPrimitive lower;
        lower.bounds = {45, 24, 38, 39};
        lower.style.filled = true;
        lower.style.strokeColor = {50, 50, 50, 255};
        const auto id = engine->addPrimitive(lower);
        QVERIFY(id);
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({41, 23}, crop, false, false));
        canvas.updatePointerInteraction({55, 63}, crop, false);
        const auto first = preview(canvas, crop, clean);
        canvas.updatePointerInteraction({113, 78}, crop, false);
        const auto second = preview(canvas, crop, clean);
        QVERIFY(first != second);
        QCOMPARE(reads, 1);
        lower.style.strokeColor = {0, 0, 0, 255};
        QVERIFY(engine->updatePrimitive(id, lower));
        const auto third = preview(canvas, crop, clean);
        QCOMPARE(reads, 2);
        QVERIFY(third != second);
        QCOMPARE(third.pixelColor(60, 40), QColor(Qt::black));
        QVERIFY(canvas.endPointerInteraction({113, 78}, crop, false));
        QCOMPARE(preview(canvas, crop, clean), third);
        QCOMPARE(imageOf(canvas.composeAnnotatedSelection(base, crop)), third);
    }

    void switchingBetweenBrushAndRectangleKeepsThePreviousMask() {
        auto engine = swooframe::core::createAnnotationEngine();
        swooframe::ui::OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect crop{0, 0, 120, 90};
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({10, 12}, crop, false, false));
        QVERIFY(canvas.endPointerInteraction({58, 60}, crop, false));
        const auto rectangle = engine->primitives().front();
        auto style = canvas.uiStyle();
        style.coreStyle.mosaicShape = MosaicShape::Brush;
        canvas.setUiStyle(style);
        QCOMPARE(engine->primitives().front(), rectangle);
        QVERIFY(canvas.beginPointerInteraction({70, 30}, crop, false, false));
        canvas.updatePointerInteraction({86, 42}, crop, false);
        QVERIFY(canvas.endPointerInteraction({95, 18}, crop, false));
        auto stroke = engine->primitives().back();
        style.setManualStrength(23);
        canvas.setUiStyle(style);
        stroke.style.effectStrength = 23;
        QCOMPARE(engine->primitives().back(), stroke);
        style.coreStyle.mosaicShape = MosaicShape::Rectangle;
        canvas.setUiStyle(style);
        QCOMPARE(engine->primitives().back(), stroke);
    }

    void movingAndResizingTheCropPreservesDesktopCoordinates_data() {
        QTest::addColumn<bool>("limitToCrop");
        QTest::newRow("clipped marks") << true;
        QTest::newRow("outside marks") << false;
    }

    void movingAndResizingTheCropPreservesDesktopCoordinates() {
        QFETCH(bool, limitToCrop);
        swooframe::fakes::FakeCaptureBackend capture;
        auto engine = swooframe::core::createAnnotationEngine();
        SettingsData settings;
        settings.mark_limit_to_selection = limitToCrop;
        settings.mark_secondary_editing = 2;
        settings.capture_mask_color = "#ff000000";
        settings.capture_show_magnifier = false;
        settings.capture_shortcut_tips = false;
        settings.capture_qrcode_detect = 0;
        swooframe::ui::CaptureSession session(capture, settings);
        session.bindServices(engine.get());
        QVERIFY(session.start());
        session.setSelection(PixelRect{100, 80, 180, 150});

        const QColor ink(226, 32, 54);
        const PixelPoint middle{155, 124};
        auto& canvas = session.canvasBridge();
        const auto draw = [&](PixelPoint start, PixelPoint end) {
            canvas.setActiveToolSlot(QStringLiteral("arrow"));
            auto style = canvas.uiStyle();
            style.arrowKind = AnnotationKind::Line;
            style.coreStyle.strokeColor = {226, 32, 54, 255};
            style.coreStyle.strokeWidth = 7;
            canvas.setUiStyle(style);
            return canvas.beginPointerInteraction(start, *session.selection(), false, false)
                && canvas.endPointerInteraction(end, *session.selection(), false);
        };
        const auto preview = [&](PixelPoint point) {
            auto* window = session.screenWindows().front().get();
            const auto local = window->displayGeometry().physicalToLocal(point);
            const auto image = window->grab().toImage();
            return image.pixelColor(qRound(local.x * image.devicePixelRatio()), qRound(local.y * image.devicePixelRatio()));
        };
        const auto output = [&](PixelPoint point) {
            const auto data = session.currentAnnotatedSelectionImage();
            const QImage image(data.data(), data.width(), data.height(), data.stride(), QImage::Format_RGBA8888);
            return image.pixelColor(point.x - session.selection()->x, point.y - session.selection()->y);
        };

        QVERIFY(draw({135, 124}, {190, 124}));
        QCOMPARE(preview(middle), ink);
        QCOMPARE(output(middle), ink);
        const auto initial = engine->primitives().front();

        canvas.dismissMarkTool();
        session.beginDrag({200, 160});
        QVERIFY(session.isDragging());
        session.moveCursor({224, 173});
        QCOMPARE(preview(middle), ink);
        session.endDrag({224, 173});
        QCOMPARE(session.selection(), std::optional(PixelRect{124, 93, 180, 150}));
        QCOMPARE(output(middle), ink);
        QCOMPARE(engine->primitives().front(), initial);
        QVERIFY(output({179, 137}) != ink);

        const PixelPoint second{165, 153};
        QVERIFY(draw({150, 153}, {190, 153}));
        QCOMPARE(output(second), ink);
        QVERIFY(canvas.undo());
        QCOMPARE(output(middle), ink);
        QVERIFY(output(second) != ink);
        QVERIFY(canvas.redo());
        QCOMPARE(preview(second), ink);

        session.setSelection(PixelRect{171, 110, 126, 105});
        QCOMPARE(preview(middle), limitToCrop ? QColor(Qt::black) : ink);
        QCOMPARE(preview({182, 124}), ink);
        const PixelPoint visibleInk{182, 124};
        QCOMPARE(output(visibleInk), ink);
        QCOMPARE(engine->primitives().front(), initial);

        const auto clean = [&](PixelPoint point) {
            const auto& image = session.cleanSelectionImage();
            return image.pixelColor(point.x - session.selection()->x, point.y - session.selection()->y);
        };
        AnnotationPrimitive mosaic;
        mosaic.kind = AnnotationKind::Mosaic;
        mosaic.bounds = {100, 70, 55, 50};
        mosaic.style.mosaicShape = MosaicShape::Rectangle;
        mosaic.style.effectStrength = 18;
        QVERIFY(engine->addPrimitive(mosaic));
        const PixelPoint maskCenter{212, 173};
        QVERIFY(output(maskCenter) != clean(maskCenter));
        QCOMPARE(preview(maskCenter), output(maskCenter));

        AnnotationPrimitive eraser;
        eraser.kind = AnnotationKind::EraserRectangle;
        eraser.bounds = {75, 38, 15, 18};
        QVERIFY(engine->addPrimitive(eraser));
        QCOMPARE(output(visibleInk), clean(visibleInk));
        QCOMPARE(preview(visibleInk), clean(visibleInk));
    }
};

QTEST_MAIN(CaptureCropAnnotationsTest)
#include "test_ui_capture_crop_annotations.moc"
