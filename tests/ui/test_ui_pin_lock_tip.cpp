#include <QLabel>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QtTest>

#include "pixelpin/fakes/fake_settings_store.hpp"
#include "ui/pin/pin_window.hpp"

using namespace pixelpin;

namespace {

void sendMouse(ui::PinWindow& pin, QEvent::Type type, QPoint position, Qt::MouseButton button,
               Qt::MouseButtons buttons) {
    QMouseEvent event(type, position, pin.mapToGlobal(position), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(&pin, &event);
}

}  // namespace

class PinLockTipTest final : public QObject {
    Q_OBJECT

private slots:
    void movementShortcutsRespectTheIndividualLockFlag() {
        QImage source(240, 160, QImage::Format_RGB32);
        source.fill(QColor("#579acf"));
        fakes::FakeSettingsStore store;
        auto config = store.current();
        config.pin_lock_type = 15;
        QVERIFY(store.save(config, contracts::ShortcutPreferences{{}, R"({"pin.thumbnail":"F8"})"}).ok);
        ui::PinWindow pin(source, config);
        pin.bindServices(nullptr, nullptr, nullptr, &store);
        pin.show();
        pin.setLocked(true);
        const auto start = pin.pos();
        QTest::keyClick(&pin, Qt::Key_Right);
        QTest::keyClick(&pin, Qt::Key_F8);
        QCOMPARE(pin.pos(), start);
        QVERIFY(!pin.isThumbnailCollapsed());

        config.pin_lock_type = 14;
        QVERIFY(store.save(config).ok);
        pin.applySettings(config);
        QTest::keyClick(&pin, Qt::Key_Right);
        QCOMPARE(pin.pos(), start + QPoint(1, 0));
        QTest::keyClick(&pin, Qt::Key_F8);
        QVERIFY(pin.isThumbnailCollapsed());
        QTest::keyClick(&pin, Qt::Key_Escape);
        QVERIFY(!pin.isClosed());
        QVERIFY(pin.isLocked());
    }

    void legacyLockFeedbackAndDragThreshold() {
        QImage source(240, 160, QImage::Format_RGB32);
        source.fill(QColor("#579acf"));
        contracts::SettingsData config{};
        config.pin_lock_type = 15;
        config.pin_show_lock_tips = true;
        ui::PinWindow pin(source, config);
        pin.show();
        const QPoint originalPosition = pin.pos();
        const QPoint origin = pin.contentRect().center();

        pin.setLocked(true);
        auto* tip = pin.findChild<QWidget*>(QStringLiteral("pinLockTip"));
        QVERIFY(tip && tip->isVisible());
        const auto* text = tip->findChild<QLabel*>();
        QVERIFY(text);
        QCOMPARE(text->text(), QStringLiteral("已锁定，右键点击解锁"));
        QVERIFY(tip->isWindow());
        QVERIFY(tip->windowFlags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(tip->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QCOMPARE(tip->pos().y(), pin.globalContentRect().top() + 10);
        QCOMPARE(tip->grab().toImage().pixelColor(20, 2).alpha(), 218);
        tip->hide();

        sendMouse(pin, QEvent::MouseButtonPress, origin, Qt::LeftButton, Qt::LeftButton);
        sendMouse(pin, QEvent::MouseMove, origin + QPoint(48, 0), Qt::NoButton, Qt::LeftButton);
        QVERIFY(!tip->isVisible());
        sendMouse(pin, QEvent::MouseMove, origin + QPoint(48, 1), Qt::NoButton, Qt::LeftButton);
        QVERIFY(tip->isVisible());
        tip->hide();
        sendMouse(pin, QEvent::MouseMove, origin + QPoint(70, 0), Qt::NoButton, Qt::LeftButton);
        QVERIFY(!tip->isVisible());
        sendMouse(pin, QEvent::MouseButtonRelease, origin + QPoint(70, 0), Qt::LeftButton, Qt::NoButton);
        QCOMPARE(pin.pos(), originalPosition);

        QWheelEvent wheel(origin, pin.mapToGlobal(origin), {}, {0, -120}, Qt::NoButton,
                          Qt::ControlModifier, Qt::NoScrollPhase, false);
        const auto opacity = pin.pinOpacityPercent();
        QApplication::sendEvent(&pin, &wheel);
        QCOMPARE(pin.pinOpacityPercent(), opacity);
        QVERIFY(!tip->isVisible());

        pin.requestClose();
        QVERIFY(!pin.isClosed());
        QVERIFY(!tip->isVisible());
        QTest::keyClick(&pin, Qt::Key_Escape);
        QVERIFY(!pin.isClosed());
        QVERIFY(tip->isVisible());
        config.pin_show_lock_tips = false;
        pin.applySettings(config);
        QVERIFY(!tip->isVisible());
        QTest::keyClick(&pin, Qt::Key_Escape);
        QVERIFY(!tip->isVisible());

        config.pin_show_lock_tips = true;
        pin.applySettings(config);
        pin.setLocked(false);
        QCOMPARE(text->text(), QStringLiteral("已解锁"));
        QVERIFY(tip->isVisible());
        pin.hide();
        QVERIFY(!tip->isVisible());
    }
};

QTEST_MAIN(PinLockTipTest)
#include "test_ui_pin_lock_tip.moc"
