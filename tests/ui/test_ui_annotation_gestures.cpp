#include <QtTest>

#include "ui/overlay/overlay_canvas_bridge.hpp"

using namespace swooframe::contracts;
using swooframe::ui::OverlayCanvasBridge;

class AnnotationGestureTest final : public QObject {
    Q_OBJECT

private slots:
    void captureAltCentersShapesAndShiftKeepsThemSquareInsideTheCanvas() {
        OverlayCanvasBridge canvas(nullptr, {});
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        const PixelRect selection{50, 40, 150, 100};
        QVERIFY(canvas.beginPointerInteraction({110, 90}, selection, false, false));
        canvas.updatePointerInteraction({130, 103}, selection, false, true);
        QVERIFY(canvas.endPointerInteraction({130, 103}, selection, false, true));
        QCOMPARE(canvas.engine().primitives().front().bounds, (PixelRect{40, 37, 41, 27}));

        QVERIFY(canvas.beginPointerInteraction({54, 56}, selection, true, true));
        QVERIFY(canvas.endPointerInteraction({88, 64}, selection, true, true));
        QCOMPARE(canvas.engine().primitives().back().bounds, (PixelRect{0, 12, 9, 9}));
    }

    void pinSquareGestureClipsAtTheSourceImageEdge() {
        OverlayCanvasBridge canvas(nullptr, {});
        canvas.restoreMarkToolbar(true);
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        const PixelRect source{0, 0, 100, 80};
        QVERIFY(canvas.beginPointerInteraction({80, 30}, source, false, true));
        QVERIFY(canvas.endPointerInteraction({99, 65}, source, true));
        QCOMPARE(canvas.engine().primitives().front().bounds, (PixelRect{80, 30, 20, 36}));
    }

    void unlimitedCaptureUsesThePhysicalDesktopBoundsForMarks() {
        SettingsData settings;
        settings.mark_limit_to_selection = false;
        OverlayCanvasBridge canvas(nullptr, settings);
        canvas.setDesktopBounds(PixelRect{0, 0, 300, 180});
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        const PixelRect selection{50, 40, 150, 100};
        QVERIFY(canvas.beginPointerInteraction({31, 70}, selection, false, false));
        QVERIFY(canvas.endPointerInteraction({43, 82}, selection, false));
        QCOMPARE(canvas.engine().primitives().front().bounds, (PixelRect{-19, 30, 13, 13}));
    }

    void polylineSnapsEachVertexFromTheLastCommittedPoint() {
        OverlayCanvasBridge canvas(nullptr, {});
        auto style = canvas.uiStyle();
        style.arrowKind = AnnotationKind::Polyline;
        canvas.setUiStyle(style);
        canvas.setActiveToolSlot(QStringLiteral("arrow"));
        const PixelRect selection{0, 0, 240, 180};
        QVERIFY(canvas.beginPointerInteraction({20, 20}, selection, false, false));
        QVERIFY(canvas.endPointerInteraction({20, 20}, selection, false));
        QVERIFY(canvas.beginPointerInteraction({60, 42}, selection, false, true));
        QVERIFY(canvas.endPointerInteraction({60, 42}, selection, true));
        QVERIFY(canvas.finishPolylineAt({85, 54}, selection, true));
        const auto points = canvas.engine().primitives().front().points;
        QCOMPARE(points, std::vector<PixelPoint>({{20, 20}, {52, 52}, {85, 52}}));
    }
};

QTEST_MAIN(AnnotationGestureTest)
#include "test_ui_annotation_gestures.moc"
