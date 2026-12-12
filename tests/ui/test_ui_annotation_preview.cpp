#include <QPainter>
#include <QtTest>

#include "pixelpin/contracts/core_factories.hpp"
#include "ui/overlay/overlay_canvas_bridge.hpp"

using namespace pixelpin::contracts;
using pixelpin::ui::OverlayCanvasBridge;

class AnnotationPreviewTest final : public QObject {
    Q_OBJECT

private slots:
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
