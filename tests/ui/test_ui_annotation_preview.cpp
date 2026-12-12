#include <QFile>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "pixelpin/contracts/core_factories.hpp"
#include "pixelpin/fakes/fake_settings_store.hpp"
#include "ui/overlay/overlay_canvas_bridge.hpp"

using namespace pixelpin::contracts;
using pixelpin::ui::OverlayCanvasBridge;

class AnnotationPreviewTest final : public QObject {
    Q_OBJECT

private slots:
    void legacyTextStyleAndPinScaleReachTheEditorAndTheAnnotation() {
        const QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto previous = qgetenv("PIXELPIN_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("PIXELPIN_DATA_DIR");
            else qputenv("PIXELPIN_DATA_DIR", previous);
        });
        qputenv("PIXELPIN_DATA_DIR", directory.path().toUtf8());
        QFile state(directory.filePath(QStringLiteral("mark_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly));
        QVERIFY(state.write(R"({"text_style":{"text_font_family":"Consolas","text_custom_size":24,
            "text_bold":false,"text_italic":true,"text_outline":false,"text_outline_color":"#abcdef",
            "text_background":true,"text_background_color":"#80334455","future_option":true}})") > 0);
        state.close();

        pixelpin::fakes::FakeSettingsStore store;
        auto engine = pixelpin::core::createAnnotationEngine();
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
        auto engine = pixelpin::core::createAnnotationEngine();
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

    void curvedArrowAndCommentMatchTheExportPreview() {
        auto engine = pixelpin::core::createAnnotationEngine();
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
