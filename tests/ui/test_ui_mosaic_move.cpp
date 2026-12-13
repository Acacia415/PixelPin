#include <QPainter>
#include <QtTest>

#include "pixelpin/contracts/core_factories.hpp"
#include "ui/overlay/overlay_canvas_bridge.hpp"
#include "ui/pin/pin_markup_bridge.hpp"
#include "ui/pin/pin_window.hpp"

using namespace pixelpin::contracts;
using pixelpin::ui::OverlayCanvasBridge;

class MosaicMoveTest final : public QObject {
    Q_OBJECT

    static QImage drawing() {
        QImage image(240, 160, QImage::Format_RGBA8888);
        image.fill(QColor(28, 35, 42));
        for (int y = 0; y < image.height(); ++y) {
            image.setPixelColor(35, y, Qt::white);
            image.setPixelColor(133, y, Qt::green);
        }
        return image;
    }

    static QImage render(OverlayCanvasBridge& canvas, PixelRect area, const QImage& clean, bool exportImage) {
        if (exportImage) {
            const auto source = ImageBuffer::fromRaw(clean.constBits(), clean.width(), clean.height(), clean.bytesPerLine());
            const auto out = canvas.composeAnnotatedSelection(source, area);
            return QImage(out.data(), out.width(), out.height(), out.stride(), QImage::Format_RGBA8888).copy();
        }
        auto out = clean.copy();
        QPainter painter(&out);
        painter.translate(-area.x, -area.y);
        canvas.paintAnnotations(painter, area, clean);
        painter.end();
        return out;
    }

private slots:
    void independentTilesKeepTheSamePixelsAcrossContentFocusAndDrag() {
        const PixelRect area{-135, 50, 240, 160};
        const auto base = drawing();
        auto changed = base.copy();
        { QPainter p(&changed); p.fillRect(20, 20, 60, 52, Qt::yellow); }
        for (auto shape : {MosaicShape::Rectangle, MosaicShape::Ellipse, MosaicShape::Brush}) {
            auto engine = pixelpin::core::createAnnotationEngine();
            OverlayCanvasBridge canvas(engine.get(), {});
            canvas.setDesktopBounds({-200, 0, 600, 400});
            int requests = 0;
            canvas.setMosaicSceneProvider([&] { ++requests; return ImageBuffer(600, 400); });
            canvas.setActiveToolSlot(QStringLiteral("mosaic"));
            auto style = canvas.uiStyle();
            style.selectManualMosaic(AnnotationKind::Mosaic, true);
            style.coreStyle.mosaicShape = shape;
            canvas.setUiStyle(style);
            QVERIFY(canvas.beginPointerInteraction({-115, 70}, area, false, false));
            canvas.updatePointerInteraction({-86, 95}, area, false);
            canvas.updatePointerInteraction({-56, 121}, area, false);
            const auto draft = render(canvas, area, base, false);
            QVERIFY(canvas.endPointerInteraction({-56, 121}, area, false));
            const auto original = engine->primitives().front();
            QVERIFY(pixelpin::ui::hasIndependentTiles(original));
            QCOMPARE(original.style.effectStrength, 12);
            const auto first = render(canvas, area, base, false);
            QCOMPARE(draft, first);
            QCOMPARE(first, render(canvas, area, base, true));
            const auto other = render(canvas, area, changed, false);
            QCOMPARE(first.copy(44, 41, 10, 8), other.copy(44, 41, 10, 8));
            if (shape == MosaicShape::Rectangle) QCOMPARE(first, other);
            QVERIFY(canvas.beginPointerInteraction({-86, 95}, area, false, false));
            canvas.updatePointerInteraction({14, 115}, area, false);
            const auto preview = render(canvas, area, base, false);
            QCOMPARE(preview, render(canvas, area, base, true));
            QVERIFY(canvas.endPointerInteraction({14, 115}, area, false));
            QCOMPARE(engine->primitives().size(), 1u);
            QCOMPARE(preview, render(canvas, area, base, false));
            QCOMPARE(preview.copy(144, 61, 10, 8), first.copy(44, 41, 10, 8));
            canvas.dismissMarkTool();
            QCOMPARE(preview, render(canvas, area, base, false));
            QVERIFY(canvas.undo());
            QCOMPARE(first, render(canvas, area, base, false));
            QVERIFY(canvas.redo());
            QCOMPARE(preview, render(canvas, area, base, false));
            QCOMPARE(requests, 0);
        }
    }

    void switchingEffectsChangesOnlyTheFocusedMaskAndRetainsBothSizes() {
        auto engine = pixelpin::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect area{0, 0, 240, 160};
        const auto base = drawing();
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.addElementMark({20, 20, 60, 40}, area));
        const auto ordinary = render(canvas, area, base, false);
        auto style = canvas.uiStyle();
        style.selectManualMosaic(AnnotationKind::Mosaic, true);
        canvas.setUiStyle(style);
        QVERIFY(pixelpin::ui::hasIndependentTiles(engine->primitives().front()));
        const auto tiled = render(canvas, area, base, false);
        QVERIFY(tiled != ordinary);
        QVERIFY(canvas.adjustStyleByWheel(120));
        QCOMPARE(canvas.uiStyle().manualTileSize, 13);
        QCOMPARE(canvas.uiStyle().manualPixelateStrength, 5);
        QVERIFY(render(canvas, area, base, false) != tiled);
        style = canvas.uiStyle();
        style.selectManualMosaic(AnnotationKind::Mosaic);
        canvas.setUiStyle(style);
        QCOMPARE(render(canvas, area, base, false), ordinary);
        style.selectManualMosaic(AnnotationKind::Mosaic, true);
        canvas.setUiStyle(style);
        QVERIFY(canvas.addElementMark({120, 40, 60, 40}, area));
        QVERIFY(pixelpin::ui::hasIndependentTiles(engine->primitives().back()));
        QCOMPARE(engine->primitives().back().style.effectStrength, 13);
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        QVERIFY(canvas.addElementMark({190, 30, 35, 40}, area));
        QVERIFY(!engine->primitives().back().style.independentMosaic);
        QCOMPARE(engine->primitives().back().style.fillColor.a, 0);
    }

    void moveRecomputesTheDestinationAndMakesOneHistoryEntry() {
        auto engine = pixelpin::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect area{-200, 50, 240, 160};
        canvas.anchorDocumentToSelection(area);
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({-180, 70}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({-121, 109}, area, false));
        const auto original = engine->primitives().front();
        const auto clean = drawing();
        const auto first = render(canvas, area, clean, false);
        QVERIFY(first.pixelColor(35, 30) != clean.pixelColor(35, 30));
        QVERIFY(canvas.movableMosaicAt({-160, 90}, area));
        QVERIFY(canvas.beginPointerInteraction({-160, 90}, area, false, false));
        for (int dx = 1; dx <= 100; ++dx) {
            canvas.updatePointerInteraction({-160 + dx, 90}, area, false);
            if (dx % 10 == 0) (void)render(canvas, area, clean, false);
        }
        QCOMPARE(engine->primitives().front(), original);
        const auto moved = render(canvas, area, clean, false);
        QCOMPARE(moved.copy(20, 20, 60, 40), clean.copy(20, 20, 60, 40));
        QVERIFY(moved.pixelColor(133, 30) != clean.pixelColor(133, 30));
        QCOMPARE(moved, render(canvas, area, clean, true));
        QVERIFY(canvas.endPointerInteraction({-60, 90}, area, false));
        QCOMPARE(engine->primitives().size(), 1u);
        auto expected = original;
        expected.bounds.x += 100;
        QCOMPARE(engine->primitives().front(), expected);
        QCOMPARE(render(canvas, area, clean, true), moved);
        QCOMPARE(render(canvas, area, clean, false), moved);
        QVERIFY(canvas.undo());
        QCOMPARE(engine->primitives().front(), original);
        QVERIFY(canvas.redo());
        QCOMPARE(engine->primitives().front(), expected);
        QVERIFY(canvas.beginPointerInteraction({-60, 90}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({-60, 90}, area, false));
        QVERIFY(canvas.undo());
        QCOMPARE(engine->primitives().front(), original);
    }

    void cancelAndClampWithoutResizingOrChangingLayerOrder() {
        const PixelRect area{0, 0, 240, 160};
        auto engine = pixelpin::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({20, 20}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({79, 59}, area, false));
        const auto original = engine->primitives().front();
        AnnotationPrimitive cover;
        cover.kind = AnnotationKind::Rectangle;
        cover.style.filled = true;
        cover.style.strokeColor = {50, 60, 70, 255};
        cover.bounds = {55, 25, 160, 120};
        const auto id = engine->addPrimitive(cover);
        QVERIFY(id);
        QVERIFY(!canvas.movableMosaicAt({68, 35}, area));
        const auto clean = drawing();
        const auto first = render(canvas, area, clean, false);
        QVERIFY(canvas.beginPointerInteraction({40, 35}, area, false, false));
        canvas.updatePointerInteraction({200, 140}, area, false);
        const auto preview = render(canvas, area, clean, false);
        QCOMPARE(preview.pixelColor(200, 137), first.pixelColor(200, 137));
        QCOMPARE(preview, render(canvas, area, clean, true));
        QVERIFY(canvas.handleRightClick(area));
        QVERIFY(!canvas.isAnnotationDragging());
        QCOMPARE(render(canvas, area, clean, false), first);
        QCOMPARE(engine->primitives().front(), original);
        QVERIFY(canvas.beginPointerInteraction({40, 35}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({400, 350}, area, false));
        QCOMPARE(engine->primitives().front().bounds, (PixelRect{180, 120, 60, 40}));
        QCOMPARE(engine->primitives().back().id, id);
        QCOMPARE(engine->primitives().size(), 2u);
    }

    void cancelRestoresThePreviousSamplingGridAndStrength() {
        auto engine = pixelpin::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect area{0, 0, 240, 160};
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({19, 20}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({85, 59}, area, false));
        QVERIFY(canvas.beginPointerInteraction({118, 50}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({184, 109}, area, false));
        auto style = canvas.uiStyle();
        style.setManualStrength(21);
        canvas.setUiStyle(style);
        const auto focus = canvas.focusedPrimitiveId();
        const auto clean = drawing();
        const auto before = render(canvas, area, clean, false);
        QVERIFY(canvas.beginPointerInteraction({40, 40}, area, false, false));
        canvas.updatePointerInteraction({60, 52}, area, false);
        QVERIFY(canvas.focusedPrimitiveId() != focus);
        QVERIFY(canvas.cancelPointerInteraction());
        QCOMPARE(canvas.focusedPrimitiveId(), focus);
        QCOMPARE(canvas.uiStyle().coreStyle.effectStrength, 21);
        QCOMPARE(render(canvas, area, clean, false), before);
        QCOMPARE(render(canvas, area, clean, true), before);
    }

    void ellipseAndBrushOnlyGrabPaintedPixels() {
        const PixelRect area{0, 0, 240, 160};
        for (const auto shape : {MosaicShape::Ellipse, MosaicShape::Brush}) {
            auto engine = pixelpin::core::createAnnotationEngine();
            OverlayCanvasBridge canvas(engine.get(), {});
            canvas.setActiveToolSlot(QStringLiteral("mosaic"));
            auto style = canvas.uiStyle();
            style.coreStyle.mosaicShape = shape;
            canvas.setUiStyle(style);
            QVERIFY(canvas.beginPointerInteraction({20, 20}, area, false, false));
            canvas.updatePointerInteraction({60, 50}, area, false);
            QVERIFY(canvas.endPointerInteraction({100, 80}, area, false));
            auto expected = engine->primitives().front();
            QVERIFY(!canvas.movableMosaicAt({21, 78}, area));
            QVERIFY(canvas.movableMosaicAt({60, 50}, area));
            QVERIFY(canvas.beginPointerInteraction({60, 50}, area, false, false));
            canvas.updatePointerInteraction({75, 70}, area, false);
            QVERIFY(canvas.endPointerInteraction({110, 71}, area, false));
            expected.bounds.x += 50;
            expected.bounds.y += 21;
            for (auto& p : expected.points) { p.x += 50; p.y += 21; }
            QCOMPARE(engine->primitives().size(), 1u);
            QCOMPARE(engine->primitives().front(), expected);
            const auto clean = drawing();
            QCOMPARE(render(canvas, area, clean, false), render(canvas, area, clean, true));
        }
    }

    void otherToolsAndDisabledEditingDoNotGrabTheMask() {
        const PixelRect area{0, 0, 240, 160};
        auto engine = pixelpin::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        QVERIFY(canvas.beginPointerInteraction({15, 10}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({85, 80}, area, false));
        const auto original = engine->primitives().front();
        const PixelPoint p{37, 30};
        canvas.setActiveToolSlot(QStringLiteral("pencil"));
        QVERIFY(!canvas.movableMosaicAt(p, area));
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        auto style = canvas.uiStyle();
        style.automaticMosaic = true;
        canvas.setUiStyle(style);
        QVERIFY(!canvas.movableMosaicAt(p, area));
        style.automaticMosaic = false;
        canvas.setUiStyle(style);
        SettingsData settings;
        settings.mark_secondary_editing = 2;
        canvas.setSettings(settings);
        QVERIFY(!canvas.movableMosaicAt(p, area));
        QVERIFY(canvas.beginPointerInteraction(p, area, false, false));
        QVERIFY(canvas.endPointerInteraction({77, 55}, area, false));
        QCOMPARE(engine->primitives().size(), 2u);
        QCOMPARE(engine->primitives().front(), original);
    }

    void zoomedPinRoutesMouseToTheMaskInsteadOfMovingTheWindow_data() {
        QTest::addColumn<bool>("tiles");
        QTest::newRow("ordinary") << false;
        QTest::newRow("independent tiles") << true;
    }

    void zoomedPinRoutesMouseToTheMaskInsteadOfMovingTheWindow() {
        QFETCH(bool, tiles);
        auto engine = pixelpin::core::createAnnotationEngine();
        pixelpin::ui::PinWindow pin(drawing(), {});
        pin.bindServices(nullptr, engine.get(), nullptr, nullptr);
        pin.show();
        pin.setZoom(1.5);
        pin.setMarkupToolbarVisible(true);
        auto& canvas = pin.markup().canvas();
        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        auto style = canvas.uiStyle();
        style.selectManualMosaic(AnnotationKind::Mosaic, tiles);
        canvas.setUiStyle(style);
        const auto local = [&](int x, int y) { return pin.mapSourceToLocal(QPointF(x, y)).toPoint(); };
        const auto moveMouse = [&pin](QPoint pos, Qt::MouseButtons buttons) {
            QMouseEvent event(QEvent::MouseMove, pos, pin.mapToGlobal(pos), Qt::NoButton, buttons, {});
            QCoreApplication::sendEvent(&pin, &event);
        };
        QTest::mousePress(&pin, Qt::LeftButton, {}, local(20, 20));
        QTest::mouseRelease(&pin, Qt::LeftButton, {}, local(80, 70));
        QCOMPARE(engine->primitives().size(), 1u);
        const auto original = engine->primitives().front();
        const auto position = pin.pos();
        QCOMPARE(pixelpin::ui::hasIndependentTiles(original), tiles);
        QVERIFY(canvas.movableMosaicAt({40, 40}, {0, 0, 240, 160}));
        moveMouse(local(40, 40), Qt::NoButton);
        QCOMPARE(pin.cursor().shape(), Qt::SizeAllCursor);
        QTest::mousePress(&pin, Qt::LeftButton, {}, local(40, 40));
        moveMouse(local(140, 40), Qt::LeftButton);
        const auto preview = pin.exportImage(false);
        QTest::mouseRelease(&pin, Qt::LeftButton, {}, local(140, 40));
        QCOMPARE(pin.pos(), position);
        QCOMPARE(engine->primitives().size(), 1u);
        const auto& mask = engine->primitives().front();
        QCOMPARE(pixelpin::ui::hasIndependentTiles(mask), tiles);
        QCOMPARE(mask.id, original.id);
        QVERIFY(std::abs(mask.bounds.x - original.bounds.x - 100) <= 1);
        QCOMPARE(mask.bounds.width, original.bounds.width);
        QCOMPARE(preview, pin.exportImage(false));
        QVERIFY(preview != pin.exportImage(true));
        QTest::mousePress(&pin, Qt::LeftButton, {}, local(140, 40));
        moveMouse(local(110, 35), Qt::LeftButton);
        QVERIFY(canvas.editingMosaic());
        QTest::keyClick(&pin, Qt::Key_Escape);
        QVERIFY(!canvas.isAnnotationDragging());
        QTest::mouseRelease(&pin, Qt::LeftButton, {}, local(110, 35));
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("mosaic"));
        QCOMPARE(pin.exportImage(false), preview);
    }
};

QTEST_MAIN(MosaicMoveTest)
#include "test_ui_mosaic_move.moc"
