#include <QFile>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/contracts/core_factories.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_canvas_bridge.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

using namespace swooframe::contracts;
using swooframe::ui::OverlayCanvasBridge;

class AnnotationPreviewTest final : public QObject {
    Q_OBJECT

private slots:
    void legacyTextStyleAndPinScaleReachTheEditorAndTheAnnotation() {
        const QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", directory.path().toUtf8());
        QFile state(directory.filePath(QStringLiteral("mark_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly));
        QVERIFY(state.write(R"({"text_style":{"text_font_family":"Consolas","text_custom_size":24,
            "text_bold":false,"text_italic":true,"text_outline":false,"text_outline_color":"#abcdef",
            "text_background":true,"text_background_color":"#80334455","future_option":true}})") > 0);
        state.close();

        swooframe::fakes::FakeSettingsStore store;
        auto engine = swooframe::core::createAnnotationEngine();
        auto settings = store.current();
        settings.text_auto_line_wrap = 3;
        OverlayCanvasBridge canvas(engine.get(), settings);
        canvas.bindMarkingServices(nullptr, &store);
        canvas.restoreMarkToolbar(true);
        canvas.setActiveToolSlot(QStringLiteral("text"));
        canvas.setPinTextEditorMapping(QTransform(0.5, 0, 0, 0.5, 20, 30), QRect(20, 30, 320, 200));

        QWidget host;
        host.resize(360, 260);
        host.setStyleSheet(QStringLiteral("QWidget {font-family: 'Segoe UI'; font-size: 45px;}"));
        host.show();
        const PixelRect area{0, 0, 640, 400};
        QVERIFY(canvas.beginPointerInteraction({40, 40}, area, false, false, &host));
        auto* editor = canvas.inlineTextEditor();
        QVERIFY(editor);
        QCOMPARE(editor->pos(), QPoint(40, 50));
        QCOMPARE(editor->font().pixelSize(), 12);
        QCOMPARE(editor->font().family(), QStringLiteral("Consolas"));
        QVERIFY(editor->font().italic());
        QVERIFY(!editor->font().bold());
        editor->insertPlainText(QStringLiteral(" leading"));
        QTest::keyClick(editor, Qt::Key_Return, Qt::ShiftModifier);
        editor->insertPlainText(QStringLiteral("second "));
        QTest::keyClick(editor, Qt::Key_Return);
        QCOMPARE(engine->primitives().size(), std::size_t(1));
        const auto original = engine->primitives().front();
        QCOMPARE(original.text, std::string(" leading\nsecond "));
        QCOMPARE(original.textWrapMode, 3);
        QCOMPARE(original.textWrapWidth, 596);
        QVERIFY(original.style.textBackground);
        QCOMPARE(original.style.textBackgroundColor, (RgbaColor{51, 68, 85, 128}));
        QVERIFY(original.style.textItalic);
        QVERIFY(!original.style.textBold);
        QVERIFY(!original.style.featheredOutline);
        QVERIFY(canvas.beginPointerInteraction({56, 50}, area, false, false, &host));
        QVERIFY(canvas.hasInlineTextEditor());
        canvas.inlineTextEditor()->setPlainText(QStringLiteral("temporary edit"));
        QTest::keyClick(canvas.inlineTextEditor(), Qt::Key_Escape);
        QCOMPARE(engine->findById(original.id)->text, original.text);

        auto style = canvas.uiStyle();
        style.coreStyle.textBold = true;
        canvas.setUiStyle(style);
        QVERIFY(state.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(state.readAll()).object().value("text_style").toObject();
        QCOMPARE(saved.value("text_bold").toBool(), true);
        QCOMPARE(saved.value("future_option").toBool(), true);
        QCOMPARE(saved.value("text_background_color").toString(), QStringLiteral("#80334455"));
    }

    void wrapAnywhereAndWordBoundaryUseDistinctLayouts() {
        auto engine = swooframe::core::createAnnotationEngine();
        const PixelRect viewport{0, 0, 360, 180};
        AnnotationPrimitive text;
        text.kind = AnnotationKind::FeatheredText;
        text.text = "aaaa aaaa";
        text.bounds = {20, 20, 70, 32};
        text.style.fontFamily = "Consolas";
        text.style.fontSize = 20;
        text.style.featheredOutline = false;
        QFont font(QStringLiteral("Consolas"));
        font.setPixelSize(text.style.fontSize);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        text.textWrapWidth = qRound(metrics.horizontalAdvance(QStringLiteral("aaaa aa"))) + 1;
        text.textWrapMode = 0;
        const auto noWrap = engine->rasterizeOverlay(text, viewport);
        text.textWrapMode = 3;
        const auto anywhere = engine->rasterizeOverlay(text, viewport);
        text.textWrapMode = 4;
        const auto wordBoundary = engine->rasterizeOverlay(text, viewport);
        QVERIFY(noWrap && anywhere && wordBoundary);
        QVERIFY(!noWrap->pixels.empty() && !anywhere->pixels.empty() && !wordBoundary->pixels.empty());
        QVERIFY(noWrap->bounds.height < anywhere->bounds.height);
        QVERIFY(noWrap->bounds.width > anywhere->bounds.width);
        QVERIFY(anywhere->bounds.width > wordBoundary->bounds.width);
    }

    void rectangularEraserRestoresTheDimmedCaptureOutsideTheSelection() {
        auto engine = swooframe::core::createAnnotationEngine();
        swooframe::fakes::FakeCaptureBackend capture;
        SettingsData settings;
        settings.mark_limit_to_selection = false;
        settings.eraser_re_editing = true;
        settings.magnifier_content = swooframe::ui::MagnifierContent::AnnotationGuides;
        settings.capture_show_magnifier = false;
        settings.capture_shortcut_tips = false;
        swooframe::ui::CaptureSession session(capture, settings);
        session.bindServices(engine.get());
        QVERIFY(session.start());
        session.setSelection(PixelRect{100, 80, 200, 140});
        auto* screen = session.screenWindows().front().get();
        const auto location = screen->displayGeometry().physicalToLocal({60, 105});
        const auto pixel = [&] {
            const auto image = screen->grab().toImage();
            return image.pixelColor(qRound(location.x * image.devicePixelRatio()), qRound(location.y * image.devicePixelRatio()));
        };
        const auto original = pixel();
        AnnotationPrimitive marker;
        marker.kind = AnnotationKind::Rectangle;
        marker.bounds = {-48, 18, 75, 60};
        marker.style.filled = true;
        const auto markerId = engine->addPrimitive(marker);
        QVERIFY(markerId);
        QVERIFY(pixel() != original);
        AnnotationPrimitive erase;
        erase.kind = AnnotationKind::EraserRectangle;
        erase.bounds = {-50, 15, 25, 28};
        QVERIFY(engine->addPrimitive(erase));
        QCOMPARE(pixel(), original);

        auto& canvas = session.canvasBridge();
        canvas.setActiveToolSlot(QStringLiteral("eraser"));
        auto style = canvas.uiStyle();
        style.eraserRectangle = true;
        canvas.setUiStyle(style);
        QVERIFY(canvas.beginPointerInteraction({60, 105}, *session.selection(), false, false));
        QVERIFY(canvas.endPointerInteraction({60, 105}, *session.selection(), false));
        QImage guides(640, 360, QImage::Format_RGBA8888);
        guides.fill(Qt::transparent);
        QPainter painter(&guides);
        screen->paintMagnifierSceneLayers(painter);
        painter.end();
        QVERIFY(guides.pixelColor(50, 95).alpha() > 0);
        QCOMPARE(guides.pixelColor(85, 110).alpha(), 0);
    }

    void rectangularEraserUsesCleanPixelsAndCanBeResizedWithUndo() {
        auto engine = swooframe::core::createAnnotationEngine();
        SettingsData settings;
        settings.eraser_re_editing = true;
        OverlayCanvasBridge canvas(engine.get(), settings);
        const PixelRect area{0, 0, 190, 155};
        const QColor background(233, 239, 244);
        const QColor ink(208, 29, 61);
        QImage clean(area.width, area.height, QImage::Format_RGBA8888);
        clean.fill(background);
        const auto base = ImageBuffer::fromRaw(clean.constBits(), clean.width(), clean.height(), clean.bytesPerLine());
        AnnotationPrimitive marker;
        marker.kind = AnnotationKind::Rectangle;
        marker.bounds = {10, 10, 150, 130};
        marker.style.strokeColor = {208, 29, 61, 255};
        marker.style.filled = true;
        QVERIFY(engine->addPrimitive(marker));

        canvas.setActiveToolSlot(QStringLiteral("eraser"));
        auto style = canvas.uiStyle();
        style.eraserRectangle = true;
        canvas.setUiStyle(style);
        const auto preview = [&] {
            auto image = clean.copy();
            QPainter painter(&image);
            canvas.paintAnnotations(painter, area, clean);
            painter.end();
            return image;
        };
        QVERIFY(canvas.beginPointerInteraction({30, 30}, area, false, false));
        canvas.updatePointerInteraction({120, 108}, area, false);
        QCOMPARE(preview().pixelColor(90, 72), background);
        QCOMPARE(engine->primitives().size(), std::size_t(1));
        QVERIFY(canvas.endPointerInteraction({120, 108}, area, false));
        const auto id = engine->primitives().back().id;
        QCOMPARE(engine->findById(id)->kind, AnnotationKind::EraserRectangle);
        QCOMPARE(preview().pixelColor(36, 36), background);

        QVERIFY(canvas.beginPointerInteraction({42, 42}, area, false, false));
        canvas.updatePointerInteraction({70, 63}, area, false);
        QCOMPARE(engine->findById(id)->style.cornerRadius, 0);
        QCOMPARE(preview().pixelColor(36, 36), ink);
        QVERIFY(canvas.endPointerInteraction({70, 63}, area, false));
        QCOMPARE(engine->findById(id)->style.cornerRadius, 33);
        const auto exported = canvas.composeAnnotatedSelection(base, area);
        const QImage saved(exported.data(), exported.width(), exported.height(), exported.stride(), QImage::Format_RGBA8888);
        QCOMPARE(saved.pixelColor(36, 36), ink);
        QCOMPARE(saved.pixelColor(90, 72), background);

        QVERIFY(canvas.beginPointerInteraction({30, 30}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({44, 36}, area, false));
        const auto resized = engine->findById(id)->bounds;
        QCOMPARE(resized.x, 44);
        QCOMPARE(resized.y, 36);
        QVERIFY(canvas.undo());
        QCOMPARE(engine->findById(id)->bounds.x, 30);
        QCOMPARE(engine->findById(id)->style.cornerRadius, 33);
    }

    void brushEraserPreviewsTheStrokeAndUndoesTheWholeEdit() {
        auto engine = swooframe::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect area{0, 0, 230, 140};
        canvas.setActiveToolSlot(QStringLiteral("eraser"));
        const auto addSerial = [&](int x, int number) {
            AnnotationPrimitive serial;
            serial.kind = AnnotationKind::SerialNumber;
            serial.bounds = {x - 10, 30, 20, 20};
            serial.points = {{x, 40}};
            serial.serialNumber = number;
            return engine->addPrimitive(serial);
        };
        const auto first = addSerial(32, 1);
        const auto second = addSerial(90, 2);
        const auto third = addSerial(165, 3);
        AnnotationPrimitive masks;
        masks.kind = AnnotationKind::Mosaic;
        masks.bounds = {20, 59, 171, 23};
        masks.mosaicRegions = {{20, 59, 20, 23}, {175, 62, 16, 20}};
        const auto group = engine->addPrimitive(masks);

        const auto preview = [&] {
            QImage image(area.width, area.height, QImage::Format_RGBA8888);
            image.fill(Qt::white);
            QPainter painter(&image);
            canvas.paintAnnotations(painter, area, {});
            painter.end();
            return image;
        };
        const auto original = preview();
        QVERIFY(canvas.beginPointerInteraction({32, 40}, area, false, false));
        QVERIFY(engine->findById(first));
        QVERIFY(preview() != original);
        QVERIFY(canvas.cancelPointerInteraction());
        QCOMPARE(preview(), original);

        QVERIFY(canvas.beginPointerInteraction({32, 40}, area, false, false));
        canvas.updatePointerInteraction({26, 67}, area, false);
        QVERIFY(canvas.endPointerInteraction({90, 40}, area, false));
        QVERIFY(!engine->findById(first) && !engine->findById(second));
        QCOMPARE(engine->findById(third)->serialNumber, 1);
        QCOMPARE(engine->findById(group)->mosaicRegions, std::vector<PixelRect>({{175, 62, 16, 20}}));
        QVERIFY(canvas.undo());
        QVERIFY(engine->findById(first) && engine->findById(second));
        QCOMPARE(engine->findById(third)->serialNumber, 3);
        QCOMPARE(engine->findById(group)->mosaicRegions, masks.mosaicRegions);
    }

    void manualMosaicFillsTheSelectedShapeAndTracksTheBrushStroke() {
        auto engine = swooframe::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect area{0, 0, 180, 120};
        QImage clean(area.width, area.height, QImage::Format_RGBA8888);
        for (int y = 0; y < clean.height(); ++y)
            for (int x = 0; x < clean.width(); ++x)
                clean.setPixelColor(x, y, (x + y) % 2 ? QColor(224, 220, 215) : QColor(24, 20, 15));
        const auto base = ImageBuffer::fromRaw(clean.constBits(), clean.width(), clean.height(), clean.bytesPerLine());

        canvas.setActiveToolSlot(QStringLiteral("mosaic"));
        auto style = canvas.uiStyle();
        style.coreStyle.mosaicShape = MosaicShape::Ellipse;
        canvas.setUiStyle(style);
        QVERIFY(canvas.beginPointerInteraction({20, 20}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({100, 80}, area, false));
        QVERIFY(engine->primitives().front().points.empty());
        const auto preview = [&] {
            auto image = clean.copy();
            QPainter painter(&image);
            canvas.paintAnnotations(painter, area, clean);
            painter.end();
            return image;
        };
        auto image = preview();
        QVERIFY(image.pixelColor(40, 60) != clean.pixelColor(40, 60));
        QCOMPARE(image.pixelColor(28, 28), clean.pixelColor(28, 28));
        const auto exported = canvas.composeAnnotatedSelection(base, area);
        const QImage saved(exported.data(), exported.width(), exported.height(), exported.stride(), QImage::Format_RGBA8888);
        QCOMPARE(image.pixelColor(40, 60), saved.pixelColor(40, 60));

        QVERIFY(canvas.undo());
        style.coreStyle.mosaicShape = MosaicShape::Brush;
        canvas.setUiStyle(style);
        QVERIFY(canvas.beginPointerInteraction({18, 60}, area, false, false));
        canvas.updatePointerInteraction({82, 32}, area, false);
        QVERIFY(canvas.endPointerInteraction({138, 61}, area, false));
        const auto stroke = engine->primitives().front();
        QCOMPARE(stroke.style.strokeWidth, 26);
        QCOMPARE(stroke.points.size(), std::size_t(3));
        image = preview();
        QVERIFY(image.pixelColor(82, 32) != clean.pixelColor(82, 32));
        QCOMPARE(image.pixelColor(82, 70), clean.pixelColor(82, 70));
    }

    void spotlightAndMagnifierRespectShapeShadowAndTheirSampleSource() {
        auto engine = swooframe::core::createAnnotationEngine();
        OverlayCanvasBridge canvas(engine.get(), {});
        const PixelRect area{0, 0, 180, 120};
        const QColor background(235, 240, 245);
        const QColor ink(210, 30, 45);
        QImage clean(area.width, area.height, QImage::Format_RGBA8888);
        clean.fill(background);
        const auto base = ImageBuffer::fromRaw(clean.constBits(), clean.width(), clean.height(), clean.bytesPerLine());

        AnnotationPrimitive marker;
        marker.kind = AnnotationKind::Rectangle;
        marker.bounds = {90, 50, 10, 10};
        marker.style.strokeColor = {210, 30, 45, 255};
        marker.style.strokeWidth = 1;
        marker.style.filled = true;
        QVERIFY(engine->addPrimitive(marker));
        AnnotationPrimitive lens;
        lens.kind = AnnotationKind::MagnifierLens;
        lens.bounds = {70, 30, 50, 50};
        lens.style.strokeWidth = 0;
        lens.style.lens = {.magnification = 2.0, .cornerRadius = 14.0, .rectangular = true, .shadow = false};
        const auto lensId = engine->addPrimitive(lens);
        QVERIFY(lensId);

        const auto preview = [&] {
            auto image = clean.copy();
            QPainter painter(&image);
            canvas.paintAnnotations(painter, area, clean);
            painter.end();
            return image;
        };
        auto output = preview();
        QCOMPARE(output.pixelColor(104, 55), ink);
        QCOMPARE(output.pixelColor(68, 55), background);

        lens.style.lens.eraseMarks = true;
        lens.style.lens.shadow = true;
        QVERIFY(engine->updatePrimitive(lensId, lens));
        output = preview();
        QCOMPARE(output.pixelColor(104, 55), background);
        QVERIFY(output.pixelColor(68, 55).red() < background.red());

        lens.kind = AnnotationKind::Spotlight;
        lens.style.lens.shadow = false;
        QVERIFY(engine->updatePrimitive(lensId, lens));
        output = preview();
        QCOMPARE(output.pixelColor(95, 53), background);
        QVERIFY(output.pixelColor(72, 32).red() < background.red());
        QVERIFY(output.pixelColor(4, 4).red() < background.red());

        const auto exported = canvas.composeAnnotatedSelection(base, area);
        const QImage saved(exported.data(), exported.width(), exported.height(), exported.stride(), QImage::Format_RGBA8888);
        QCOMPARE(saved.pixelColor(4, 4), output.pixelColor(4, 4));
        QCOMPARE(saved.pixelColor(95, 53), output.pixelColor(95, 53));

        canvas.setActiveToolSlot(QStringLiteral("spotlight"));
        QVERIFY(canvas.beginPointerInteraction({95, 30}, area, true, false));
        QVERIFY(canvas.endPointerInteraction({95, 30}, area, false));
        QCOMPARE(canvas.focusedPrimitiveId(), std::optional(lensId));
        auto style = canvas.uiStyle();
        style.spotlightKind = AnnotationKind::MagnifierLens;
        canvas.setUiStyle(style);
        QCOMPARE(engine->findById(lensId)->kind, AnnotationKind::MagnifierLens);
        QCOMPARE(engine->findById(lensId)->style.lens.cornerRadius, 14.0);
    }

    void curvedArrowAndCommentMatchTheExportPreview() {
        auto engine = swooframe::core::createAnnotationEngine();
        SettingsData settings;
        settings.arrow_disable_curve_control_point = true;
        OverlayCanvasBridge canvas(engine.get(), settings);
        const PixelRect area{0, 0, 240, 160};
        AnnotationPrimitive arrow;
        arrow.kind = AnnotationKind::Arrow;
        arrow.bounds = {135, 35, 101, 1};
        arrow.points = {{135, 35}, {235, 35}};
        arrow.curveControl = PixelPoint{185, 95};
        arrow.style.strokeColor = {216, 36, 64, 255};
        arrow.style.strokeWidth = 5;
        const auto id = engine->addPrimitive(arrow);
        QVERIFY(id);

        const auto preview = [&] {
            QImage image(area.width, area.height, QImage::Format_RGBA8888);
            image.fill(Qt::white);
            QPainter painter(&image);
            canvas.paintAnnotations(painter, area, {});
            painter.end();
            return image;
        };
        const auto withoutNote = preview();
        QCOMPARE(withoutNote.pixelColor(185, 95), QColor(216, 36, 64));
        QCOMPARE(withoutNote.pixelColor(185, 35), QColor(Qt::white));

        arrow.text = "备注 / note";
        QVERIFY(engine->updatePrimitive(id, arrow));
        const auto withNote = preview();
        QVERIFY(withNote != withoutNote);
        QCOMPARE(withNote, preview());

        ImageBuffer blank(area.width, area.height);
        blank.fillRgba(255, 255, 255);
        const auto exported = canvas.composeAnnotatedSelection(blank, area);
        const QImage result(exported.data(), exported.width(), exported.height(), exported.stride(), QImage::Format_RGBA8888);
        QCOMPARE(result.pixelColor(185, 95), withNote.pixelColor(185, 95));
        const QRect noteZone(1, 18, 124, 35);
        QVERIFY(result.copy(noteZone) != withoutNote.copy(noteZone));
        int maxChannelError = 0;
        int totalChannelError = 0;
        for (int y = noteZone.top(); y <= noteZone.bottom(); ++y) {
            for (int x = noteZone.left(); x <= noteZone.right(); ++x) {
                const auto expected = result.pixelColor(x, y);
                const auto actual = withNote.pixelColor(x, y);
                const auto error = std::max({std::abs(actual.red() - expected.red()),
                    std::abs(actual.green() - expected.green()), std::abs(actual.blue() - expected.blue())});
                maxChannelError = std::max(maxChannelError, error);
                totalChannelError += error;
            }
        }
        QVERIFY2(maxChannelError <= 1, qPrintable(QStringLiteral("max=%1, total=%2")
            .arg(maxChannelError).arg(totalChannelError)));
    }
};

QTEST_MAIN(AnnotationPreviewTest)
#include "test_ui_annotation_preview.moc"
