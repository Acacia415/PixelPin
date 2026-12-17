#include <QClipboard>
#include <QMimeData>
#include <QMovie>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/foundation/builtin_key_router.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

using namespace swooframe;

class ShortcutRoutingTest final : public QObject {
    Q_OBJECT
private slots:
    void shiftedSymbolsAndKeypadAreStable() {
        QKeyEvent at(QEvent::KeyPress, Qt::Key_At, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(ui::builtinKeyText(at, true), QStringLiteral("Ctrl+Shift+2"));
        QKeyEvent tab(QEvent::KeyPress, Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(ui::builtinKeyText(tab, true), QStringLiteral("Ctrl+Shift+Tab"));
        QKeyEvent plus(QEvent::KeyPress, Qt::Key_Plus, Qt::ShiftModifier);
        QCOMPARE(ui::builtinKeyText(plus, false), QStringLiteral("Shift+="));
        QKeyEvent digit(QEvent::KeyPress, Qt::Key_1, Qt::KeypadModifier);
        QCOMPARE(ui::builtinKeyText(digit, false), QStringLiteral("Num+1"));
        QCOMPARE(ui::builtinKeyText(digit, true), QStringLiteral("1"));
    }

    void captureTipsMovementAndClearedShortcuts() {
        fakes::FakeCaptureBackend capture;
        fakes::FakeSettingsStore store;
        QVERIFY(store.save({}, contracts::ShortcutPreferences{{}, R"({"capture.close":"","capture.copy":"Ctrl+F8","capture.record":""})"}).ok);
        ui::CaptureSession session(capture, store.current());
        session.bindServices(nullptr, &store);
        QVERIFY(session.start());
        auto* window = session.screenWindows().front().get();
        auto* copy = window->findChild<QAbstractButton*>("capture_copy");
        QVERIFY(copy && copy->toolTip().contains("Ctrl+F8"));
        QVERIFY(!copy->toolTip().contains("Ctrl+C"));
        const auto start = session.snapshot().frames.at(0).display.physical;
        session.moveCursor({start.x + 12, start.y + 10});
        QTest::keyClick(window, Qt::Key_D);
        QCOMPARE(session.cursorPosition().x, start.x + 13);
        const bool tips = session.settings().capture_shortcut_tips;
        QTest::keyClick(window, Qt::Key_F1);
        QCOMPARE(session.settings().capture_shortcut_tips, !tips);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(session.isActive());
        QTest::keyClick(window, Qt::Key_G);
        QVERIFY(!session.isDrawingPolygon());
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QVERIFY(!session.isActive());
    }

    void pinKeysChangeImageAndRespectClearing() {
        fakes::FakeSettingsStore store;
        QVERIFY(store.save({}, contracts::ShortcutPreferences{{}, R"({"pin.lock":"F7","image.right":"","image.flip_h":"F9"})"}).ok);
        QImage image(80, 40, QImage::Format_RGBA8888);
        image.fill(QColor(23, 80, 133));
        ui::PinWindow pin(image);
        pin.bindServices(nullptr, nullptr, nullptr, &store, false);
        QTest::keyClick(&pin, Qt::Key_L);
        QVERIFY(!pin.isLocked());
        QTest::keyClick(&pin, Qt::Key_F7);
        QVERIFY(pin.isLocked());
        QTest::keyClick(&pin, Qt::Key_F7);
        QTest::keyClick(&pin, Qt::Key_1);
        QCOMPARE(pin.viewportState().rotationDeg, 0);
        QTest::keyClick(&pin, Qt::Key_2);
        QVERIFY(pin.viewportState().rotationDeg != 0);
        QTest::keyClick(&pin, Qt::Key_F9);
        QVERIFY(pin.isFlippedHorizontal());
        QTest::keyClick(&pin, Qt::Key_6);
        QCOMPARE(pin.exportImage(false).pixelColor(0, 0), QColor(232, 175, 122));
        QTest::keyClick(&pin, Qt::Key_0);
        QCOMPARE(pin.exportImage(false).pixelColor(0, 0), QColor(23, 80, 133));
    }

    void textShortcutsUseTheOriginalClipboardContent() {
        QMimeData text;
        text.setText("Sample 123");
        text.setHtml("<b>Sample 123</b>");
        ui::PinShortcutSource source;
        ui::PinWindow pin(ui::resolvePinMime(&text, 2, {}, &source));
        pin.setShortcutSource(std::move(source));
        QTest::keyClick(&pin, Qt::Key_A, Qt::ControlModifier);
        QVERIFY(pin.ocrLayer().hasSelection());
        QTest::keyClick(&pin, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(QApplication::clipboard()->text(), text.text());
        QTest::keyClick(&pin, Qt::Key_C, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(QApplication::clipboard()->mimeData()->html(), text.html());
        const auto plain = pin.exportImage(false);
        QTest::keyClick(&pin, Qt::Key_F);
        QVERIFY(pin.exportImage(false) != plain);
        QTest::keyClick(&pin, Qt::Key_F);
        QCOMPARE(pin.exportImage(false), plain);
    }

    void animationKeysPrecedeGeneralPinKeys() {
        QTemporaryDir dir;
        QFile file(dir.filePath("two.gif"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromHex("47494638396101000100800000000000ffffff"
            "21f90400640000002c0000000001000100000202440100"
            "21f90400640000002c00000000010001000002024c01003b"));
        file.close();
        ui::PinShortcutSource source;
        source.animationPath = file.fileName();
        ui::PinWindow pin(QImage(file.fileName()));
        pin.setShortcutSource(std::move(source));
        auto* movie = pin.findChild<QMovie*>();
        QVERIFY(movie);
        const auto start = pin.pos();
        QTest::keyClick(&pin, Qt::Key_Right);
        QCOMPARE(movie->currentFrameNumber(), 1);
        QCOMPARE(pin.pos(), start);
        QTest::keyClick(&pin, Qt::Key_Up);
        QCOMPARE(movie->speed(), 125);
        QTest::keyClick(&pin, Qt::Key_R);
        QCOMPARE(movie->speed(), 100);
        QVERIFY(!pin.isThumbnailCollapsed());
        QTest::keyClick(&pin, Qt::Key_Space);
        QCOMPARE(movie->state(), QMovie::Running);
        QVERIFY(!pin.isMarkupToolbarVisible());
    }
};

QTEST_MAIN(ShortcutRoutingTest)
#include "test_ui_shortcuts.moc"
