#include <QKeyEvent>
#include <QMouseEvent>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::fakes::FakeCaptureBackend;
using swooframe::ui::CaptureSession;

class CaptureToolbarPlacementTest final : public QObject {
    Q_OBJECT

private slots:
    void automaticPositionUsesLegacyMarginsAndAvoidsInformation() {
        FakeCaptureBackend capture;
        const PixelRect screen{0, 0, 800, 800};
        capture.setDisplays({{"synthetic", "synthetic", screen, screen, 1.0, true}});
        CaptureSession session(capture, SettingsData{});
        session.showOverlays();
        auto* overlay = session.screenWindows().front().get();
        auto* toolbar = overlay->toolbar();

        session.setSelection(PixelRect{175, 180, 300, 230});
        QVERIFY(toolbar->isVisible());
        QCOMPARE(toolbar->pos(), QPoint(8, 422));

        session.setSelection(PixelRect{13, 707, 390, 89});
        QCOMPARE(toolbar->pos(), QPoint(8, 750));
        QVERIFY(!QRectF(toolbar->geometry()).intersects(overlay->currentInfoPillRect()));

        session.setMeasurementOptions({QStringLiteral("px"), false, false});
        session.setSelection(screen);
        QCOMPARE(toolbar->x() + toolbar->width(), 792);
        const QRect topPosition(QPoint(toolbar->x(), 8), toolbar->size());
        const bool topWouldCoverInfo = topPosition.intersects(overlay->currentInfoPillRect().toAlignedRect());
        QCOMPARE(toolbar->y(), topWouldCoverInfo ? 792 - toolbar->height() : 8);
        QVERIFY(!QRectF(toolbar->geometry()).intersects(overlay->currentInfoPillRect()));
    }

    void crossScreenOwnerAndGripFollowLegacyInteraction() {
        FakeCaptureBackend capture;
        auto displays = capture.enumerateDisplays();
        displays[0].physical = displays[0].logical = {0, 0, 900, 700};
        displays[1].physical = {-960, 0, 960, 600};
        displays[1].logical = {-768, 0, 768, 480};
        capture.setDisplays(std::move(displays));
        CaptureSession session(capture, SettingsData{});
        session.showOverlays();
        auto* primary = session.screenWindows()[0]->toolbar();
        auto* left = session.screenWindows()[1]->toolbar();
        session.beginDrag({210, 100}, true);
        session.endDrag({-125, 300});
        const auto selection = session.selection();
        QVERIFY(left->isVisible());
        QVERIFY(!primary->isVisible());
        QCOMPARE(left->x() + left->width(), 760);
        QCOMPARE(left->y(), 253);

        session.moveCursor({210, 110});
        QVERIFY(left->isVisible());
        QVERIFY(!primary->isVisible());

        const auto start = left->pos();
        const QPointF global(1000, 900);
        const auto mouse = [&](QEvent::Type type, QPointF where, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent event(type, QPointF(8, 14), where, button, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(left->gripWidget(), &event);
        };
        mouse(QEvent::MouseButtonPress, global, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, global + QPointF(-30, -400), Qt::NoButton, Qt::LeftButton | Qt::RightButton);
        QCOMPARE(left->pos(), start);
        mouse(QEvent::MouseMove, global + QPointF(-30, -400), Qt::NoButton, Qt::LeftButton);
        const QPoint manual = start + QPoint(-30, -400);
        QCOMPARE(left->pos(), manual);
        QCOMPARE(session.selection(), selection);

        QKeyEvent toggle(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QVERIFY(session.handleKeyPress(&toggle));
        QVERIFY(left->isHidden());
        QVERIFY(session.handleKeyPress(&toggle));
        QVERIFY(left->isVisible());
        mouse(QEvent::MouseMove, global + QPointF(10, 10), Qt::NoButton, Qt::LeftButton);
        QCOMPARE(left->pos(), manual);

        mouse(QEvent::MouseButtonDblClick, global, Qt::LeftButton, Qt::LeftButton);
        QVERIFY(!left->isVisible());
        QVERIFY(primary->isVisible());
        QCOMPARE(session.selection(), selection);
    }
};

}  // namespace

QTEST_MAIN(CaptureToolbarPlacementTest)
#include "test_ui_capture_toolbar_placement.moc"
