#include <QtTest>

#include "ui/pin/pin_window.hpp"

using swooframe::ui::PinWindow;
using swooframe::contracts::ImageBuffer;
using swooframe::contracts::PinArchiveItem;
using swooframe::contracts::PinArchiveThumbnail;
using swooframe::contracts::PixelPoint;
using swooframe::contracts::SettingsData;

class PinArchiveUiTest final : public QObject {
    Q_OBJECT

private slots:
    void preservesThumbnailAnchorsAtHalfPixels() {
        using namespace swooframe::ui;
        const auto collapsed = computePinThumbnailCollapse(QSize(200, 120), 1, 1, QRectF(34.5, 36.5, 100, 80));
        QCOMPARE(collapsed.windowPos, QPoint(40, 32));

        const auto scaled = scalePinThumbnail(QRectF(50, 40, 50, 52), QRectF(14, 14, 50, 52),
            QPoint(100, 120), QPointF(64, 66), QSize(200, 120), 1.25, 1, false);
        QCOMPARE(scaled.logicalContentSize, QSize(62, 65));
        QCOMPARE(scaled.windowPos, QPoint(88, 107));

        QCOMPARE(computePinRestoreFromThumbnailPos(QSize(125, 100), 1, 0.5,
            QRectF(31, 41, 60, 60), QRectF(53.25, 40, 60, 60)), QPoint(6, 22));
        QCOMPARE(computeZoomedPinGeometry(QRect(100, 120, 155, 130), QPointF(15, 15), 1, 0.5,
            QSize(125, 100), 1, 15), QRect(100, 120, 92, 80));
    }

    void shadowLeavesTheOriginalPixelsAndTransparentAreasIntact() {
        SettingsData settings;
        QImage image(80, 54, QImage::Format_ARGB32);
        image.fill(QColor("#579acf"));
        image.setPixelColor(30, 20, Qt::transparent);
        PinWindow pin(image, settings);
        QCOMPARE(pin.contentRect(), QRect(15, 15, 80, 54));
        const auto withShadow = pin.grab().toImage();
        QVERIFY(withShadow.pixelColor(14, 40).alpha() > 0);
        QCOMPARE(withShadow.pixelColor(15, 15), QColor("#579acf"));
        QCOMPARE(withShadow.pixelColor(45, 35).alpha(), 0);
        QCOMPARE(pin.exportImage(true), image);

        settings.pin_show_shadow = false;
        pin.applySettings(settings);
        QCOMPARE(pin.grab().toImage().pixelColor(14, 40).alpha(), 0);
    }

    void clickThroughKeepsTheOriginalOpacityInTheArchive() {
        SettingsData settings;
        settings.pin_through_opacity = 50;
        QImage source(120, 80, QImage::Format_RGB32);
        source.fill(QColor("#579acf"));
        PinWindow pin(source, settings);
        pin.setPinOpacityPercent(80, false);
        pin.setClickThrough(true);
        QCOMPARE(pin.pinOpacityPercent(), 50);

        const auto snapshot = pin.toArchiveItem();
        QCOMPARE(snapshot.opacityPercent, 80);
        const auto restored = PinWindow::fromArchiveItem(snapshot, settings);
        QCOMPARE(restored->pinOpacityPercent(), 80);
        QVERIFY(!restored->isClickThrough());

        pin.setClickThrough(false);
        pin.setPinOpacityPercent(40, false);
        pin.setClickThrough(true);
        QCOMPARE(pin.toArchiveItem().opacityPercent, 40);
    }

    void legacySnapshotRestoresIndependentDisplayAndThumbnailState() {
        PinArchiveItem original;
        original.image = ImageBuffer(120, 80);
        original.displayImage = ImageBuffer(120, 80);
        original.image.fillRgba(210, 30, 51, 255);
        original.displayImage.fillRgba(30, 57, 192, 255);
        original.windowPosition = PixelPoint{30, 40};
        original.screenBounds = {30, 40, 58, 47};
        original.devicePixelRatio = 1.5;
        original.scale = 0.5;
        original.locked = true;
        original.textSelectable = false;
        original.thumbnailCollapsed = true;
        original.thumbnail = PinArchiveThumbnail{{8.25, 9.5, 60.0, 43.0}, 58, 47, 0.75, {}, true};
        SettingsData settings;
        settings.pin_ensure_displayed = false;
        const auto restored = PinWindow::fromArchiveItem(original, settings);
        QCOMPARE(restored->pos(), QPoint(30, 40));
        QCOMPARE(restored->size(), QSize(58, 47) + QSize(30, 30));
        QVERIFY(restored->isThumbnailCollapsed());
        QVERIFY(restored->viewportState().locked);
        QVERIFY(!restored->isTextSelectable());
        QVERIFY(restored->toolTip().startsWith(QStringLiteral("缩放 50% · 透明度 100% · 缩略图 / 已锁定\n")));
        restored->setTranslationStatus(QStringLiteral("正在识别并翻译…"));
        QVERIFY(restored->toolTip().startsWith(QStringLiteral("正在识别并翻译…\n缩放 50%")));
        restored->setTranslationStatus({});
        QCOMPARE(restored->exportImage(true).pixelColor(0, 0), QColor(210, 30, 51));
        QCOMPARE(restored->exportImage().pixelColor(0, 0), QColor(30, 57, 192));

        const auto snapshot = restored->toArchiveItem();
        QVERIFY(snapshot.thumbnail);
        QCOMPARE(snapshot.thumbnail->sourceRect, original.thumbnail->sourceRect);
        QCOMPARE(snapshot.thumbnail->normalScale, 0.75);
        QCOMPARE(snapshot.devicePixelRatio, 1.5);
        restored->setThumbnailCollapsed(false);
        QCOMPARE(restored->zoom(), 0.75);
        QVERIFY(!restored->isThumbnailCollapsed());
        QVERIFY(restored->toolTip().startsWith(QStringLiteral("缩放 75% · 透明度 100% · 已锁定\n")));
    }

    void transformedNativeSnapshotRoundTripsWithoutRepeatingItsTransforms() {
        const SettingsData settings;
        QImage image(60, 30, QImage::Format_RGBA8888);
        image.fill(QColor(10, 20, 30, 255));
        image.setPixelColor(4, 7, QColor(100, 23, 190, 255));
        PinWindow pin(image, settings);
        pin.toggleFlipVertical();
        pin.rotateBy90();
        const auto displayed = pin.exportImage();
        auto snapshot = pin.toArchiveItem();
        QVERIFY(snapshot.imageTransformed);
        QVERIFY(snapshot.flipVertical);
        QCOMPARE(snapshot.image.width(), displayed.width());
        QCOMPARE(snapshot.image.height(), displayed.height());

        const auto restored = PinWindow::fromArchiveItem(snapshot, settings);
        QCOMPARE(restored->exportImage(), displayed);
        QCOMPARE(restored->exportImage(true), image);
        QCOMPARE(restored->rotationDegrees(), 90);
        QVERIFY(restored->viewportState().flipVertical);
    }
};

QTEST_MAIN(PinArchiveUiTest)
#include "test_ui_pin_archive.moc"
