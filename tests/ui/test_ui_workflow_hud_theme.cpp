#include <QAbstractItemView>
#include <QComboBox>
#include <QLabel>
#include <QProgressBar>
#include <QMenu>
#include <QPushButton>
#include <QStyleOptionComboBox>
#include <QToolButton>
#include <QtTest>

#include "swooframe/fakes/fake_longshot_stitcher.hpp"
#include "swooframe/fakes/fake_screen_recorder.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"
#include "ui/workflows/recorder_hud_window.hpp"

using namespace swooframe::contracts;
using namespace swooframe::ui;

namespace {

QImage render(QWidget& w) {
    QCoreApplication::processEvents();
    const QImage pixels = w.grab().toImage();
    return pixels.scaled(w.size());
}

QColor overDesktop(const QImage& pixels, QPoint pos, bool dark) {
    // Worst case for glass: a bright desktop behind dark controls, and vice versa.
    return compositeColorOver(pixels.pixelColor(pos), dark ? Qt::white : Qt::black);
}

void checkPanel(const QImage& pixels, bool dark) {
    const QColor bg = overDesktop(pixels, QPoint(pixels.width() / 2, 4), dark);
    QCOMPARE(relativeLuminance(bg) < 0.35, dark);
}

void checkButton(const QImage& pixels, const QAbstractButton& button, bool dark) {
    const QPoint c = button.geometry().center();
    const QColor bg = overDesktop(pixels, QPoint(button.x() + 5, c.y()), dark);
    if (!button.isChecked()) QCOMPARE(relativeLuminance(bg) < 0.35, dark);
    int visible = 0;
    for (int y = -9; y <= 9; ++y) {
        for (int x = -9; x <= 9; ++x) {
            const auto color = overDesktop(pixels, c + QPoint(x, y), dark);
            if (contrastRatio(color, bg) >= 3.0) ++visible;
        }
    }
    QVERIFY2(visible >= 10, qPrintable(button.accessibleName()));
}

void checkPopup(QComboBox& combo, bool dark) {
    combo.showPopup();
    auto* view = combo.view();
    auto* popup = view->window();
    QVERIFY(popup->isVisible());
    const auto pixels = render(*popup);
    checkPanel(pixels, dark);
    const auto row = view->visualRect(view->currentIndex());
    QVERIFY(row.isValid());
    const QPoint swatch = view->viewport()->mapTo(popup, QPoint(row.right() - 8, row.center().y()));
    const auto tokens = resolveWidgetSurfaceTokens(&combo);
    const auto selected = overDesktop(pixels, swatch, dark);
    QVERIFY(contrastRatio(selected, tokens.selectedBg) < 1.1);
    QVERIFY(contrastRatio(selected, tokens.selectedFg) >= 4.5);
    combo.hidePopup();
}

void checkChoices(QWidget& bar, bool dark) {
    const auto pixels = render(bar);
    for (QComboBox* combo : bar.findChildren<QComboBox*>()) {
        QStyleOptionComboBox option;
        option.initFrom(combo);
        const QRect field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                            QStyle::SC_ComboBoxEditField, combo);
        for (int i = 0; i < combo->count(); ++i) {
            const auto text = combo->itemText(i);
            QVERIFY2(field.width() >= combo->fontMetrics().horizontalAdvance(text), qPrintable(text));
        }
        const auto fill = overDesktop(pixels, combo->pos() + QPoint(5, combo->height() / 2), dark);
        QCOMPARE(relativeLuminance(fill) < 0.35, dark);
        checkPopup(*combo, dark);
    }
}

class WorkflowHudThemeTest final : public QObject {
    Q_OBJECT

private slots:
    void longShot_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("dark") << true;
        QTest::newRow("light") << false;
    }

    void longShot() {
        QFETCH(bool, dark);
        SettingsData settings;
        settings.theme_mode = dark ? 1 : 0;
        settings.long_shot_init_action = 0;
        applyTheme(*qApp, settings);
        swooframe::fakes::FakeLongShotStitcher stitcher;
        LongShotPreviewHud bar({0, 0, 849, 691}, settings, &stitcher);
        ImageBuffer frame(849, 691);
        frame.fillRgba(35, 44, 54);
        QVERIFY(bar.startSession(frame, false));
        bar.show();
        const auto pixels = render(bar);
        checkPanel(pixels, dark);
        auto* size = bar.findChild<QLabel*>("longShotSize");
        QVERIFY(size);
        QCOMPARE(size->text(), QStringLiteral("849 x 691"));
        checkChoices(bar, dark);
        for (auto* button : bar.findChildren<QPushButton*>()) {
            if (button->isEnabled() && button->isVisible()) checkButton(pixels, *button, dark);
        }
        auto* crop = bar.findChild<QPushButton*>("longShotCrop");
        auto* panel = bar.findChild<QWidget*>("longShotCropPanel");
        QVERIFY(crop && panel);
        checkPanel(render(*bar.thumbnailWidget()), dark);
        crop->click();
        QVERIFY(panel->isVisible());
        checkPanel(render(*panel), dark);
        settings.theme_mode = dark ? 0 : 1;
        applyTheme(*qApp, settings);
        checkPanel(render(*panel), !dark);
        checkButton(render(bar), *crop, !dark);
        panel->hide();
        StitchUpdate warning;
        warning.status = StitchStatus::OverlapMismatchWarning;
        bar.applyStitchUpdate(warning);
        QVERIFY(bar.mismatchBanner()->isVisible());
        const auto warningPixels = render(bar);
        const auto location = bar.mismatchBanner()->pos() + QPoint(8, bar.mismatchBanner()->height() / 2);
        const auto background = overDesktop(warningPixels, location, !dark);
        QVERIFY(contrastRatio(background, resolveWidgetSurfaceTokens(&bar).dangerFg) >= 4.5);
        bar.cancelSession();
    }

    void recorder_data() { longShot_data(); }

    void recorder() {
        QFETCH(bool, dark);
        SettingsData settings;
        settings.theme_mode = dark ? 1 : 0;
        settings.record_format = "mp4";
        applyTheme(*qApp, settings);
        swooframe::fakes::FakeScreenRecorder recorder;
        RecorderHudWindow bar({0, 0, 849, 691}, settings, &recorder);
        bar.show();
        bar.systemAudioButton()->setChecked(true);
        auto* more = bar.findChild<QToolButton*>();
        QVERIFY(more && more->menu());
        const auto pixels = render(bar);
        checkPanel(pixels, dark);
        checkChoices(bar, dark);
        checkButton(pixels, *bar.systemAudioButton(), dark);
        checkButton(pixels, *bar.microphoneButton(), dark);
        checkButton(pixels, *bar.startPauseButton(), dark);
        checkButton(pixels, *more, dark);
        more->menu()->popup(QPoint(0, 0));
        checkPanel(render(*more->menu()), dark);
        more->menu()->hide();
        auto* progress = bar.findChild<QProgressBar*>("recordEncodeProgress");
        QVERIFY(progress);
        progress->setValue(60);
        progress->show();
        bar.adjustSize();
        const auto encoding = render(bar);
        for (int x : {6, progress->width() - 6}) {
            const QPoint point = progress->pos() + QPoint(x, progress->height() / 2);
            const auto bg = overDesktop(encoding, point, dark);
            QVERIFY(contrastRatio(bg, resolveWidgetSurfaceTokens(&bar).textPrimary) >= 4.5);
        }
        progress->hide();
        QVERIFY(bar.beginCountdown(10));
        checkButton(render(bar), *bar.startPauseButton(), dark);
        const auto overlay = render(*bar.regionOverlay());
        const auto badge = overDesktop(overlay, overlay.rect().center() + QPoint(0, 19), dark);
        QCOMPARE(relativeLuminance(badge) < 0.35, dark);
        bar.startPauseButton()->click();
        QCOMPARE(bar.recorderState(), RecorderState::Idle);
        settings.theme_mode = dark ? 0 : 1;
        settings.theme_color = "#ff20776d";
        applyTheme(*qApp, settings);
        const auto flipped = render(bar);
        checkPanel(flipped, !dark);
        checkButton(flipped, *bar.systemAudioButton(), !dark);
        checkButton(flipped, *bar.microphoneButton(), !dark);
        checkButton(flipped, *more, !dark);
        QVERIFY(bar.startRecordingNow());
        auto* pause = bar.findChild<QPushButton*>("PixRecordPauseButton");
        QVERIFY(pause && pause->isEnabled());
        checkButton(render(bar), *bar.startPauseButton(), !dark);
        checkButton(render(bar), *pause, !dark);
        QVERIFY(bar.togglePauseResume());
        QCOMPARE(pause->accessibleName(), QStringLiteral("继续"));
        checkButton(render(bar), *pause, !dark);
        QVERIFY(flipped.pixelColor(flipped.width() / 2, 4).alpha() < 255);
        settings.glass_effect = "solid";
        applyTheme(*qApp, settings);
        const auto solid = render(bar);
        QCOMPARE(solid.pixelColor(solid.width() / 2, 4).alpha(), 255);
        bar.cancelRecording();
    }
};

}  // namespace

QTEST_MAIN(WorkflowHudThemeTest)
#include "test_ui_workflow_hud_theme.moc"
