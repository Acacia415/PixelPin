#include <atomic>
#include <chrono>
#include <thread>

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QtTest>

#include "swooframe/fakes/fake_longshot_stitcher.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"

using namespace swooframe::contracts;
using swooframe::ui::LongShotPreviewHud;

namespace {

ImageBuffer solid(int width = 160, int height = 96) {
    ImageBuffer image(width, height);
    image.fillRgba(7, 35, 153);
    return image;
}

class LongShotTest final : public QObject {
    Q_OBJECT

private slots:
    void horizontalControlsKeepTheInitialFrameAndCropOnlyOnExport() {
        swooframe::fakes::FakeLongShotStitcher stitcher;
        swooframe::fakes::FakeSettingsStore store;
        SettingsData settings;
        settings.long_shot_init_action = 2;
        LongShotPreviewHud hud({40, 40, 160, 96}, settings, &stitcher);
        hud.setSettingsStore(&store);
        hud.setFrameSupplier([] { return solid(); });
        QVERIFY(hud.startSession(solid()));
        QVERIFY(hud.isCapturing());
        QVERIFY(!hud.isAutoScrollActive());
        QCOMPARE(hud.frameCount(), 1);
        auto* direction = hud.findChild<QComboBox*>(QStringLiteral("longShotDirection"));
        auto* dimensions = hud.findChild<QLabel*>(QStringLiteral("longShotSize"));
        QVERIFY(direction);
        QVERIFY(dimensions);
        QCOMPARE(direction->currentIndex(), 1);
        QCOMPARE(dimensions->text(), QStringLiteral("160 x 96"));
        QVERIFY(hud.thumbnailWidget()->isWindow());
        QVERIFY(hud.thumbnailWidget()->isVisible());

        hud.manualCaptureButton()->click();
        QTRY_COMPARE(hud.frameCount(), 2);
        QVERIFY(!hud.isCapturing());
        QCOMPARE(dimensions->text(), QStringLiteral("240 x 96"));
        QVERIFY(qFuzzyCompare(hud.thumbnailWidget()->viewportRange().first, 1.0 / 3));
        auto* crop = hud.findChild<QPushButton*>(QStringLiteral("longShotCrop"));
        auto* cropFirst = hud.findChild<QSlider*>(QStringLiteral("longShotCropStart"));
        auto* cropLast = hud.findChild<QSlider*>(QStringLiteral("longShotCropEnd"));
        auto* cropOnReverse = hud.findChild<QCheckBox*>(QStringLiteral("longShotAutoCrop"));
        QVERIFY(crop && cropFirst && cropLast && cropOnReverse);
        crop->click();
        QCOMPARE(cropFirst->maximum(), 119);
        cropFirst->setValue(17);
        cropLast->setValue(21);
        cropOnReverse->setChecked(true);
        QCOMPARE(store.current().long_shot_auto_crop, true);
        QCOMPARE(hud.thumbnailWidget()->previewImage().width(), 240);
        crop->click();

        QSignalSpy result(&hud, &LongShotPreviewHud::finishedWithImage);
        QVERIFY(hud.finishAndCommit(QStringLiteral("quick_save")));
        QTRY_COMPARE(result.count(), 1);
        const auto image = result.first().at(0).value<ImageBuffer>();
        QCOMPARE(image.width(), 202);
        QCOMPARE(image.height(), 96);
        QCOMPARE(result.first().at(1).toString(), QStringLiteral("quick_save"));
        QVERIFY(!hud.guideOverlay()->isVisible());
        QVERIFY(!hud.thumbnailWidget()->isVisible());
    }

    void manualStartKeepsSamplingIndependentOfAutoScrollAndEscapeAlwaysCloses() {
        swooframe::fakes::FakeLongShotStitcher stitcher;
        SettingsData settings;
        settings.long_shot_init_action = 3;
        settings.long_shot_respond_shortcuts = false;
        const auto cursor = QCursor::pos();
        LongShotPreviewHud hud({cursor.x() - 1, cursor.y() - 1, 160, 96}, settings, &stitcher);
        int wheelEvents = 0;
        int lastDelta = 0;
        hud.setFrameSupplier([] { return solid(); });
        hud.setScrollInjector([&](bool horizontal, int delta) {
            QCOMPARE(horizontal, false);
            ++wheelEvents;
            lastDelta = delta;
        });
        QVERIFY(hud.startSession(solid(), false));
        QVERIFY(!hud.isCapturing());
        QCOMPARE(hud.frameCount(), 1);
        auto* play = hud.findChild<QPushButton*>(QStringLiteral("longShotStartStop"));
        QVERIFY(play && !play->isHidden());
        play->click();
        QVERIFY(hud.isCapturing());
        QTRY_VERIFY(hud.frameCount() > 1);
        QCOMPARE(wheelEvents, 0);

        hud.setAutoScrollActive(true);
        QTRY_VERIFY(wheelEvents > 0);
        QCOMPARE(lastDelta, -25);
        hud.setAutoScrollActive(false);
        QVERIFY(hud.isCapturing());
        const int afterDisable = wheelEvents;
        hud.manualCaptureButton()->click();
        QVERIFY(!hud.isCapturing());
        QCOMPARE(wheelEvents, afterDisable);

        QSignalSpy cancelled(&hud, &LongShotPreviewHud::cancelled);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(&hud, &escape);
        QCOMPARE(cancelled.count(), 1);
    }

    void realWindowsSamplingUsesBackgroundWorkAndDropsLateResultsAfterClose() {
        if (QApplication::platformName() != QStringLiteral("windows")) QSKIP("Requires the Windows Qt platform");
        swooframe::fakes::FakeLongShotStitcher stitcher;
        SettingsData settings;
        settings.long_shot_init_action = 0;
        LongShotPreviewHud hud({40, 40, 160, 96}, settings, &stitcher);
        const auto foreground = std::this_thread::get_id();
        std::atomic_bool begun = false;
        std::atomic_bool background = false;
        hud.setFrameSupplier([&] {
            background = std::this_thread::get_id() != foreground;
            begun = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(220));
            return solid();
        });
        QVERIFY(hud.startSession(solid()));
        QSignalSpy updates(&hud, &LongShotPreviewHud::stitchUpdated);
        hud.manualCaptureButton()->click();
        QTRY_VERIFY(begun.load());
        QVERIFY(background.load());
        QCOMPARE(hud.frameCount(), 1);
        hud.cancelSession();
        QTest::qWait(270);
        QCOMPARE(updates.count(), 0);
        QVERIFY(!hud.isVisible());
        QVERIFY(!hud.guideOverlay()->isVisible());
    }
};

}  // namespace

QTEST_MAIN(LongShotTest)
#include "test_ui_longshot.moc"
