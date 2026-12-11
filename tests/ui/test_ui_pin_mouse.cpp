#include <QApplication>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QtTest>

#include "ui/pin/pin_window.hpp"

using pixelpin::contracts::SettingsData;
using pixelpin::ui::PinWindow;

namespace {

QImage sampleImage() {
    QImage image(240, 160, QImage::Format_RGBA8888);
    image.fill(Qt::blue);
    return image;
}

void wheelAt(PinWindow& pin, const QPointF& position) {
    QWheelEvent event(position, pin.mapToGlobal(position), {}, QPoint(0, 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&pin, &event);
}

void dragPin(PinWindow& pin, Qt::MouseButton button, Qt::KeyboardModifiers modifiers,
             const QPoint& from, const QPoint& to) {
    QTest::mousePress(&pin, button, modifiers, from);
    const QPoint target = pin.mapToGlobal(to);
    QMouseEvent move(QEvent::MouseMove, to, target, Qt::NoButton, button, modifiers);
    QCoreApplication::sendEvent(&pin, &move);
    QTest::mouseRelease(&pin, button, modifiers, pin.mapFromGlobal(target));
}

}  // namespace

class PinMouseTest final : public QObject {
    Q_OBJECT

private slots:
    void dragSelectionKeepsTheOriginalImageAndZoom() {
        PinWindow pin(sampleImage());
        pin.move(100, 100);
        pin.show();
        const QRect content = pin.contentRect();
        const QPoint from = content.topLeft() + QPoint(29, 23);
        const QPoint to = from + QPoint(76, 48);
        const QPoint expectedPosition = pin.mapToGlobal(from);
        const QRectF source(pin.mapLocalToSource(from).value(), pin.mapLocalToSource(to).value());

        dragPin(pin, Qt::RightButton, Qt::NoModifier, to, from);
        QVERIFY(pin.isThumbnailCollapsed());
        QCOMPARE(pin.globalContentRect().topLeft(), expectedPosition);
        QCOMPARE(pin.contentRect().size(), QSize(76, 48));
        QCOMPARE(pin.visibleSourceRect(), source);
        QCOMPARE(pin.transformedImage().size(), QSize(240, 160));

        const qreal cropX = pin.visibleSourceRect().left();
        const QPoint center = pin.contentRect().center();
        dragPin(pin, Qt::LeftButton, Qt::ShiftModifier, center, center + QPoint(-13, 0));
        QCOMPARE(pin.contentRect().size(), QSize(76, 48));
        QVERIFY(pin.visibleSourceRect().left() > cropX);
        pin.setThumbnailCollapsed(false);
        QCOMPARE(pin.zoom(), 1.0);
        QCOMPARE(pin.visibleSourceRect(), QRectF(0, 0, 240, 160));
    }

    void thumbnailZoomSupportsBothLegacyModes() {
        SettingsData cfg{};
        cfg.pin_wheel_zoom_in_thumbnail = true;
        for (int mode : {0, 1}) {
            cfg.pin_thumbnail_zoom_mode = mode;
            PinWindow pin(sampleImage(), cfg);
            pin.move(100, 100);
            pin.show();
            pin.setThumbnailCollapsed(true);
            const QPoint topLeft = pin.geometry().topLeft();
            const QRectF crop = pin.visibleSourceRect();
            const double before = pin.zoom();
            wheelAt(pin, pin.contentRect().center());

            QVERIFY(qAbs(pin.zoom() - before - 0.10) < 1e-6);
            QCOMPARE(pin.geometry().topLeft(), topLeft);
            if (mode == 0) {
                QVERIFY(pin.contentRect().width() > 60);
                QCOMPARE(pin.visibleSourceRect(), crop);
            } else {
                QCOMPARE(pin.contentRect().size(), QSize(60, 60));
                QVERIFY(pin.visibleSourceRect().width() < crop.width());
                QCOMPARE(pin.visibleSourceRect().topLeft(), crop.topLeft());
            }
        }
    }

    void borderDragResizesAndKeepsTheOppositeEdgeFixed() {
        SettingsData cfg{};
        for (bool enabled : {true, false}) {
            cfg.pin_border_resize = enabled;
            PinWindow pin(sampleImage(), cfg);
            pin.move(100, 100);
            pin.show();
            const QRect original = pin.globalContentRect();
            const QPoint from(pin.contentRect().right(), pin.contentRect().center().y());
            dragPin(pin, Qt::LeftButton, Qt::NoModifier, from, from + QPoint(36, 0));
            const QRect resized = pin.globalContentRect();
            if (enabled) {
                QCOMPARE(resized.left(), original.left());
                QCOMPARE(resized.width(), original.width() + 36);
                QVERIFY(qAbs(resized.center().y() - original.center().y()) <= 1);
                pin.setThumbnailCollapsed(true);
                const QRect thumbnail = pin.globalContentRect();
                const QPoint edge(pin.contentRect().right(), pin.contentRect().center().y());
                dragPin(pin, Qt::LeftButton, Qt::NoModifier, edge, edge + QPoint(24, 0));
                QCOMPARE(pin.globalContentRect().left(), thumbnail.left());
                QCOMPARE(pin.globalContentRect().width(), thumbnail.width() + 24);
            } else {
                QCOMPARE(resized.size(), original.size());
                QCOMPARE(resized.left(), original.left() + 36);
            }
        }
    }
};

QTEST_MAIN(PinMouseTest)
#include "test_ui_pin_mouse.moc"
