#include <algorithm>

#include <QKeyEvent>
#include <QSignalSpy>
#include <QtTest>

#include "pixelpin/fakes/fake_capture_backend.hpp"
#include "pixelpin/fakes/fake_element_detector.hpp"
#include "ui/overlay/capture_session.hpp"

using namespace pixelpin;

class CaptureHoverTest final : public QObject {
    Q_OBJECT

private slots:
    void captureUsesTheDeliveredFrame_data() {
        QTest::addColumn<int>("input");
        QTest::newRow("select") << 0;
        QTest::newRow("mouse-action") << 1;
        QTest::newRow("enter") << 2;
        QTest::newRow("save-shortcut") << 3;
    }

    void captureUsesTheDeliveredFrame() {
        QFETCH(int, input);
        constexpr contracts::PixelPoint cursor{20, 80};
        constexpr contracts::PixelRect first{-183, 31, 231, 151};
        constexpr contracts::PixelRect target{-119, 52, 194, 135};
        fakes::FakeCaptureBackend capture;
        fakes::FakeElementDetector detector;
        detector.setPresetHierarchy({{first, "First", "", "", 0, 0},
                                     {target, "Target", "", "", 0, 0}});
        contracts::SettingsData config{};
        config.element_detection = 2;
        config.save_dialog_style = 1;
        config.capture_switch_animation = false;
        ui::CaptureSession session(capture, config, &detector);
        QVERIFY(session.start());
        session.moveCursor(cursor);
        QCOMPARE(session.displaySelection().value(), first);

        // Deliver a real interpolated frame with either Qt platform plugin.
        auto* transition = session.findChild<ui::HoverTransitionController*>();
        QVERIFY(transition);
        connect(transition, &ui::HoverTransitionController::changed, this, [transition] {
            if (transition->isRunning()) transition->stop();
        });
        QSignalSpy frames(transition, &ui::HoverTransitionController::changed);
        transition->setTarget(target, true);
        QVERIFY(frames.wait(1000));
        const auto expected = transition->pixelRect().value();
        QVERIFY(expected != first && expected != target);
        const QRectF visual = transition->visualRect().value();
        QVERIFY(visual != QRectF(visual.toRect()));
        QCOMPARE(session.displaySelectionFrame(), visual);
        QCOMPARE(session.selectionFrameDpr(visual, 1.0), 1.25);
        const auto originalPixels = capture.composeSelection(session.snapshot(), expected);

        QSignalSpy completed(&session, &ui::CaptureSession::completed);
        if (input == 0) {
            session.beginDrag(cursor);
            session.endDrag(cursor);
            QCOMPARE(session.selection().value(), expected);
            QCOMPARE(session.displaySelectionFrame(), visual);
            QVERIFY(session.nudgeSelection(1, 0, ui::SelectionNudgeMode::Move));
            QCOMPARE(session.displaySelectionFrame(), QRectF(visual.toRect().translated(1, 0)));
        } else if (input == 1) {
            session.triggerConfiguredClickAction(cursor, 1);
        } else if (input == 2) {
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QVERIFY(session.handleKeyPress(&enter));
        } else {
            QSignalSpy saveOpened(&session, &ui::CaptureSession::saveDialogOpened);
            QKeyEvent save(QEvent::KeyPress, Qt::Key_S, Qt::ControlModifier);
            QVERIFY(session.handleKeyPress(&save));
            QCOMPARE(saveOpened.count(), 1);
            QCOMPARE(session.selection().value(), expected);
            QCOMPARE(session.displaySelectionFrame(), visual);
        }
        if (input == 1 || input == 2) {
            QCOMPARE(completed.count(), 1);
            QCOMPARE(qvariant_cast<contracts::PixelRect>(completed.first()[0]), expected);
            const auto output = qvariant_cast<contracts::ImageBuffer>(completed.first()[1]);
            QVERIFY(std::ranges::equal(output.bytes(), originalPixels.bytes()));
        }
    }
};

QTEST_MAIN(CaptureHoverTest)
#include "test_ui_capture_hover.moc"
