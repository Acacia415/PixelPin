#include <QCheckBox>
#include <QDialog>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

#include "pixelpin/fakes/fake_capture_backend.hpp"
#include "pixelpin/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

using namespace pixelpin::ui;

class CaptureInteractionTest final : public QObject {
    Q_OBJECT

private slots:
    void keyboardCloseCanBeRejectedAndCanRememberTheOptOut() {
        pixelpin::fakes::FakeCaptureBackend capture;
        pixelpin::fakes::FakeSettingsStore store;
        auto settings = store.current();
        settings.capture_confirm_close_by_key = true;
        QVERIFY(store.save(settings).ok);
        CaptureSession session(capture, settings);
        session.bindServices(nullptr, &store);
        session.showOverlays();
        const pixelpin::contracts::PixelRect selection{140, 100, 250, 150};
        session.setSelection(selection);
        auto* primary = session.screenWindows().front().get();
        QSignalSpy cancelled(&session, &CaptureSession::cancelled);
        QSignalSpy settingChanged(&session, &CaptureSession::confirmCloseChanged);
        QTest::keyClick(primary, Qt::Key_Escape);
        QVERIFY(session.isModalOpen());
        QVERIFY(session.isActive());
        auto* dialog = primary->findChild<QDialog*>(QStringLiteral("closeConfirmDialog"));
        QVERIFY(dialog && dialog->isVisible());
        auto* decline = dialog->findChild<QPushButton*>(QStringLiteral("cancelCaptureClose"));
        QVERIFY(decline);
        decline->click();
        QVERIFY(!session.isModalOpen());
        QCOMPARE(cancelled.count(), 0);
        QCOMPARE(session.selection(), std::optional(selection));
        QVERIFY(store.current().capture_confirm_close_by_key);
        QTest::qWait(210);

        QTest::keyClick(primary, Qt::Key_Escape);
        QVERIFY(session.isModalOpen());
        dialog = primary->findChild<QDialog*>(QStringLiteral("closeConfirmDialog"));
        QVERIFY(dialog && dialog->isVisible());
        auto* optOut = dialog->findChild<QCheckBox*>(QStringLiteral("noCaptureCloseConfirmation"));
        QVERIFY(optOut);
        optOut->setChecked(true);
        QTest::keyClick(dialog, Qt::Key_Return);
        QCOMPARE(cancelled.count(), 1);
        QCOMPARE(settingChanged.count(), 1);
        QVERIFY(!session.isActive());
        QVERIFY(!store.current().capture_confirm_close_by_key);

        CaptureSession following(capture, store.current());
        QVERIFY(following.start());
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QVERIFY(following.handleKeyPress(&escape));
        QVERIFY(!following.isActive());
    }

    void shortcutTipsFollowTheCaptureStageAndCursorMonitor() {
        pixelpin::fakes::FakeCaptureBackend capture;
        auto displays = capture.enumerateDisplays();
        displays[1].physical = {-600, 0, 600, 400};
        displays[1].logical = {-480, 0, 480, 320};
        capture.setDisplays(std::move(displays));
        pixelpin::contracts::SettingsData settings;
        settings.capture_switch_animation = false;
        settings.capture_show_magnifier = false;
        CaptureSession session(capture, settings);
        session.showOverlays();
        const auto& windows = session.screenWindows();
        auto* primary = windows[0]->findChild<QWidget*>(QStringLiteral("shortcutTipsWidget"));
        auto* secondary = windows[1]->findChild<QWidget*>(QStringLiteral("shortcutTipsWidget"));
        QVERIFY(primary && secondary);
        session.moveCursor({300, 38});
        QVERIFY(primary->isVisible());
        QCOMPARE(primary->geometry().bottom(), 349);
        QVERIFY(!secondary->isVisible());
        QVERIFY(primary->testAttribute(Qt::WA_TransparentForMouseEvents));
        const int searchHeight = primary->height();

        session.moveCursor({20, 349});
        QCOMPARE(primary->geometry().top(), 10);
        session.moveCursor({310, 75});
        QVERIFY(session.setPolygonMode(true));
        QCOMPARE(primary->height(), 8 * 2 + 5 * 22);
        QVERIFY(primary->height() < searchHeight);

        QVERIFY(session.setPolygonMode(false));
        session.setSelection(pixelpin::contracts::PixelRect{32, 60, 100, 48});
        QVERIFY(primary->isVisible());
        QVERIFY(!primary->geometry().intersects(QRect(32, 60, 100, 48)));
        session.canvasBridge().setActiveToolSlot(QStringLiteral("pencil"));
        QCOMPARE(primary->height(), 8 * 2 + 5 * 22);
        session.moveCursor({-160, 75});
        QVERIFY(!primary->isVisible());
        QVERIFY(secondary->isVisible());
    }
};

QTEST_MAIN(CaptureInteractionTest)
#include "test_ui_capture_interaction.moc"
