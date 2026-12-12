#include <QtTest>

#include "pixelpin/contracts/core_factories.hpp"
#include "pixelpin/fakes/fake_capture_backend.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

using namespace pixelpin::contracts;

class CaptureCropAnnotationsTest final : public QObject {
    Q_OBJECT

private slots:
    void movingAndResizingTheCropPreservesDesktopCoordinates_data() {
        QTest::addColumn<bool>("limitToCrop");
        QTest::newRow("clipped marks") << true;
        QTest::newRow("outside marks") << false;
    }

    void movingAndResizingTheCropPreservesDesktopCoordinates() {
        QFETCH(bool, limitToCrop);
        pixelpin::fakes::FakeCaptureBackend capture;
        auto engine = pixelpin::core::createAnnotationEngine();
        SettingsData settings;
        settings.mark_limit_to_selection = limitToCrop;
        settings.mark_secondary_editing = 2;
        settings.capture_mask_color = "#ff000000";
        settings.capture_show_magnifier = false;
        settings.capture_shortcut_tips = false;
        settings.capture_qrcode_detect = 0;
        pixelpin::ui::CaptureSession session(capture, settings);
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
