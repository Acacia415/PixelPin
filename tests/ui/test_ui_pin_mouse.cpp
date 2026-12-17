#include <QApplication>
#include <QCheckBox>
#include <QCursor>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QScopeGuard>
#include <QScreen>
#include <QTemporaryDir>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QtTest>

#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/pin/pin_image_identity.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"
#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_window.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

using swooframe::contracts::SettingsData;
using swooframe::ui::PinWindow;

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
    void windowsRoiMirrorsAnOccludedWindowAndTracksSourceState() {
#ifndef _WIN32
        QSKIP("Requires Win32 window composition");
#else
        if (QApplication::platformName() != QStringLiteral("windows")) QSKIP("Requires the Windows Qt platform plugin");
        const QRect available = QApplication::primaryScreen()->availableGeometry();
        auto source = std::make_unique<QWidget>(nullptr, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        source->setWindowTitle(QStringLiteral("Swooframe ROI fixture"));
        source->setGeometry(available.x() + 160, available.y() + 100, 240, 180);
        source->setAutoFillBackground(true);
        const QColor green(42, 165, 79);
        QPalette palette = source->palette();
        palette.setColor(QPalette::Window, green);
        source->setPalette(palette);
        source->show();
        source->raise();
        QVERIFY(QTest::qWaitForWindowExposed(source.get()));

        const HWND sourceHandle = reinterpret_cast<HWND>(source->winId());
        POINT physical{35, 42};
        QVERIFY(ClientToScreen(sourceHandle, &physical));
        const swooframe::contracts::PixelRect selection{physical.x, physical.y, 112, 82};
        auto target = swooframe::ui::PinNativeWindowSource::detect(selection);
        QVERIFY(target);
        QCOMPARE(target->screenSelection(), selection);

        QImage fallback(112, 82, QImage::Format_RGB32);
        fallback.fill(Qt::red);
        PinWindow pin(fallback);
        pin.move(source->pos() + QPoint(260, 20));
        swooframe::ui::PinLiveWindowMirror mirror(&pin, std::move(target));
        QVERIFY(mirror.start());
        pin.show();
        pin.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&pin));
        QVERIFY(mirror.usesNativeCompositor());
        QWidget cover(nullptr, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        cover.setGeometry(source->geometry());
        cover.setAutoFillBackground(true);
        QPalette coverPalette = cover.palette();
        coverPalette.setColor(QPalette::Window, Qt::black);
        cover.setPalette(coverPalette);
        cover.show();
        cover.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&cover));
        const auto pinCenter = [&]() {
            const QPoint logical = pin.contentRect().center();
            POINT p{qRound(logical.x() * pin.devicePixelRatioF()), qRound(logical.y() * pin.devicePixelRatioF())};
            ClientToScreen(reinterpret_cast<HWND>(pin.winId()), &p);
            const auto dc = GetDC(nullptr);
            const auto rgb = GetPixel(dc, p.x, p.y);
            ReleaseDC(nullptr, dc);
            return QColor(GetRValue(rgb), GetGValue(rgb), GetBValue(rgb));
        };
        const auto nearly = [](const QColor& a, const QColor& b) {
            return qAbs(a.red() - b.red()) < 30 && qAbs(a.green() - b.green()) < 30 &&
                   qAbs(a.blue() - b.blue()) < 30;
        };
        QTRY_VERIFY2_WITH_TIMEOUT(nearly(pinCenter(), green), qPrintable(pinCenter().name()), 2000);
        const QColor purple(131, 52, 194);
        palette.setColor(QPalette::Window, purple);
        source->setPalette(palette);
        source->update();
        QTRY_VERIFY2_WITH_TIMEOUT(nearly(pinCenter(), purple), qPrintable(pinCenter().name()), 2000);

        source->showMinimized();
        QTRY_COMPARE_WITH_TIMEOUT(mirror.sourceState(), swooframe::ui::PinSourceState::Minimized, 2000);
        source->showNormal();
        QTRY_COMPARE_WITH_TIMEOUT(mirror.sourceState(), swooframe::ui::PinSourceState::Active, 2000);
        source.reset();
        QTRY_COMPARE_WITH_TIMEOUT(mirror.sourceState(), swooframe::ui::PinSourceState::Closed, 2000);
        QVERIFY(!mirror.usesNativeCompositor());
        pin.close();
#endif
    }

    void windowsRoiRestoresTheSourceWindowAndFreezesTheCurrentImage() {
#ifndef _WIN32
        QSKIP("Requires Win32 window composition");
#else
        if (QApplication::platformName() != QStringLiteral("windows")) QSKIP("Requires the Windows Qt platform plugin");
        const QRect available = QApplication::primaryScreen()->availableGeometry();
        QWidget source(nullptr, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        source.setWindowTitle(QStringLiteral("Swooframe hidden-source fixture"));
        source.setGeometry(available.x() + 200, available.y() + 110, 190, 130);
        source.setAutoFillBackground(true);
        QPalette palette = source.palette();
        const QColor blue(29, 118, 211);
        palette.setColor(QPalette::Window, blue);
        source.setPalette(palette);
        source.show();
        source.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&source));
        const HWND handle = reinterpret_cast<HWND>(source.winId());
        RECT original{};
        QVERIFY(GetWindowRect(handle, &original));
        const auto originalStyle = GetWindowLongPtrW(handle, GWL_EXSTYLE);
        const swooframe::contracts::PixelRect selection{original.left + 16, original.top + 18, 108, 81};
        auto target = swooframe::ui::PinNativeWindowSource::detect(selection);
        QVERIFY(target);

        QImage fallback(108, 81, QImage::Format_RGB32);
        fallback.fill(Qt::red);
        SettingsData settings;
        settings.pin_hide_original_window = true;
        PinWindow pin(fallback, settings);
        swooframe::ui::PinLiveWindowMirror mirror(&pin, std::move(target));
        QVERIFY(mirror.start());
        RECT beforeFreeze{};
        QVERIFY(GetWindowRect(handle, &beforeFreeze));
        QVERIFY(beforeFreeze.left != original.left || beforeFreeze.top != original.top);
        QVERIFY(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TOOLWINDOW);
        pin.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pin));

        // Export and freeze read the source window rather than the initial capture.
        const QImage snapshot = pin.exportImage();
        QCOMPARE(snapshot.size(), QSize(108, 81));
        QCOMPARE(snapshot.pixelColor(52, 45), blue);
        QVERIFY(mirror.freezeToStaticImage());
        QVERIFY(!pin.isLiveWindowPin());
        QCOMPARE(pin.exportImage().pixelColor(52, 45), blue);
        RECT restored{};
        QVERIFY(GetWindowRect(handle, &restored));
        QVERIFY(EqualRect(&original, &restored));
        QCOMPARE(GetWindowLongPtrW(handle, GWL_EXSTYLE), originalStyle);
#endif
    }

    void placementUsesTheCaptureMonitorMappingAndCanRestoreVisibility() {
        const auto* screen = QApplication::primaryScreen();
        const QRect logical = screen->geometry();
        swooframe::contracts::DisplayGeometry display{};
        display.physical = {-1700, -100, logical.width() * 2, logical.height() * 2};
        display.logical = {logical.x(), logical.y(), logical.width(), logical.height()};
        display.dpr = 2;
        const swooframe::contracts::PixelRect selection{display.physical.x + 174, display.physical.y + 118, 240, 160};
        SettingsData cfg{};
        PinWindow source(sampleImage(), cfg, selection, nullptr, std::span(&display, 1));
        QCOMPARE(source.globalContentRect().topLeft(), logical.topLeft() + QPoint(87, 59));

        const QRect available = screen->availableGeometry();
        cfg.pin_position = 2;
        PinWindow centered(sampleImage(), cfg, selection);
        QVERIFY((centered.geometry().center() - available.center()).manhattanLength() <= 2);

        cfg.pin_position = 1;
        const QPoint cursor = QCursor::pos();
        PinWindow underCursor(sampleImage(), cfg, selection);
        QCOMPARE(underCursor.geometry().center(), cursor);
        underCursor.move(available.bottomRight() + QPoint(120, 120));
        underCursor.ensureDisplayed();
        QVERIFY(available.contains(underCursor.globalContentRect().center()));

        cfg.pin_position = 3;
        QImage large(available.width() * 2, available.height() * 2, QImage::Format_RGB32);
        large.fill(Qt::black);
        PinWindow fitted(large, cfg);
        QVERIFY(fitted.zoom() < 1.0);
        QVERIFY(fitted.contentRect().width() <= qRound(available.width() * 0.8));
        QVERIFY(fitted.contentRect().height() <= qRound(available.height() * 0.8));
    }

    void shakeRequiresFiveStrokesWithinTheWindowAndHonorsTheCooldown() {
        swooframe::ui::PinDragShake shake;
        shake.start(0, 100);
        for (int i = 1; i < 5; ++i) QVERIFY(!shake.update(i % 2 ? 68 : 0, 100 + 40 * i, 2.0));
        QVERIFY(shake.update(68, 300, 2.0));
        shake.start(0, 420);
        for (int i = 1; i <= 5; ++i) QVERIFY(!shake.update(i % 2 ? 68 : 0, 420 + 40 * i, 2.0));
        shake.start(0, 1400);
        for (int i = 1; i <= 7; ++i) QVERIFY(!shake.update(i % 2 ? 68 : 0, 1400 + 190 * i, 2.0));
    }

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

    void contentDragWritesTheExportedPngAndRespectsOcrSelection() {
        QTemporaryDir sandbox(QDir::temp().filePath(QStringLiteral("pin-content-drag-XXXXXX")));
        QVERIFY(sandbox.isValid());
        const bool hadDataDir = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadDataDir) qputenv("SWOOFRAME_DATA_DIR", previous);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", sandbox.path().toUtf8());

        swooframe::fakes::FakeSettingsStore settings;
        swooframe::fakes::FakeOcrEngine ocr;
        ocr.setCannedText("Swooframe", "test");
        const QImage base = sampleImage();
        PinWindow pin(base);
        pin.bindServices(&ocr, nullptr, nullptr, &settings);
        pin.show();
        const QByteArray digest = swooframe::ui::pinImageDigest(base).toHex();
        QCOMPARE(digest, QByteArray("42a47ef4b6b30bf5e1ed46fc6f909975c4c4064598b17e7b319f26cdd7296e6a"));
        const auto tag = QString::fromLatin1(digest.left(12));
        const QString exportPath = sandbox.filePath(QStringLiteral("drag-export/Swooframe_drag_%1.png").arg(tag));
        const QPoint from = pin.contentRect().center();
        const QPoint to = from + QPoint(40, 0);
        pin.ocrLayer().selectAll();
        QVERIFY(!pin.ocrLayer().selectedText().isEmpty());
        dragPin(pin, Qt::LeftButton, Qt::ControlModifier, from, to);
        QVERIFY(!QFileInfo::exists(exportPath));

        pin.ocrLayer().clearSelection();
        dragPin(pin, Qt::LeftButton, Qt::ControlModifier, from, to);
        QImage exported(exportPath);
        QVERIFY(!exported.isNull());
        QCOMPARE(exported.convertToFormat(QImage::Format_RGBA8888), pin.exportImage().convertToFormat(QImage::Format_RGBA8888));
    }

    void multiplePinsMoveAndZoomTogetherAndCloseAfterConfirmation() {
        SettingsData cfg{};
        cfg.pin_confirmation_flags = 4;
        PinWindow first(sampleImage(), cfg), second(sampleImage(), cfg), unrelated(sampleImage(), cfg);
        first.move(100, 100);
        second.move(400, 100);
        unrelated.move(700, 100);
        first.show();
        second.show();
        unrelated.show();

        QTest::mouseClick(&first, Qt::LeftButton, Qt::NoModifier, first.contentRect().center());
        QTest::mouseClick(&second, Qt::LeftButton, Qt::ControlModifier, second.contentRect().center());
        const auto& selection = swooframe::ui::PinMultiSelection::instance();
        QVERIFY(selection.contains(first));
        QVERIFY(selection.contains(second));
        QVERIFY(!selection.contains(unrelated));

        const auto firstPosition = first.pos();
        const auto secondPosition = second.pos();
        const auto unrelatedPosition = unrelated.pos();
        const QPoint center = second.contentRect().center();
        const QPoint shift(42, 27);
        dragPin(second, Qt::LeftButton, Qt::NoModifier, center, center + shift);
        QCOMPARE(first.pos(), firstPosition + shift);
        QCOMPARE(second.pos(), secondPosition + shift);
        QCOMPARE(unrelated.pos(), unrelatedPosition);
        wheelAt(second, second.contentRect().center());
        QCOMPARE(first.zoom(), second.zoom());
        QVERIFY(first.zoom() > 1.0);
        QCOMPARE(unrelated.zoom(), 1.0);

        QTest::mouseClick(&second, Qt::LeftButton, Qt::NoModifier, second.contentRect().center());
        QVERIFY(!selection.contains(first));
        QTest::mouseDClick(&second, Qt::LeftButton, Qt::NoModifier, second.contentRect().center());
        auto* confirmation = second.findChild<QDialog*>(QStringLiteral("pinConfirmDialog"));
        QVERIFY(confirmation);
        QVERIFY(confirmation->isVisible());
        QVERIFY(!first.isClosed());
        QVERIFY(!second.isClosed());
        confirmation->accept();
        QTRY_VERIFY(first.isClosed() && second.isClosed());
        QVERIFY(!unrelated.isClosed());
    }

    void singlePinClosePromptOnlyClearsItsOwnSettingBit() {
        swooframe::fakes::FakeSettingsStore settings;
        auto cfg = settings.current();
        cfg.pin_confirmation_flags = 15;
        QVERIFY(settings.save(cfg).ok);
        PinWindow pin(sampleImage(), cfg);
        pin.bindServices(nullptr, nullptr, nullptr, &settings);
        pin.show();

        QTest::mouseDClick(&pin, Qt::LeftButton, Qt::NoModifier, pin.contentRect().center());
        auto* dialog = pin.findChild<QDialog*>(QStringLiteral("pinConfirmDialog"));
        QVERIFY(dialog);
        QVERIFY(!pin.isClosed());
        auto* skip = dialog->findChild<QCheckBox*>();
        QVERIFY(skip);
        skip->setChecked(true);
        dialog->accept();
        QTRY_VERIFY(pin.isClosed());
        QCOMPARE(settings.current().pin_confirmation_flags, 11);
    }

    void titleTracksPinPositionAndSupportsInlineCommitAndCancel() {
        SettingsData cfg;
        PinWindow pin(sampleImage(), cfg);
        pin.show();
        pin.setPinTitle(QStringLiteral("Before"));
        auto* title = pin.findChild<QLineEdit*>(QStringLiteral("pinTitleBar"));
        QVERIFY(title && title->isVisible() && title->isReadOnly());
        QCOMPARE(title->geometry().top(), pin.geometry().bottom() - 7);
        cfg.pin_title_position = 1;
        pin.applySettings(cfg);
        QCOMPARE(title->geometry().bottom(), pin.geometry().top() + 7);
        const auto displayWidth = title->width();
        QTest::mouseDClick(title, Qt::LeftButton);
        QVERIFY(!title->isReadOnly());
        QVERIFY(title->width() >= displayWidth);
        QTest::keyClicks(title, "Discarded");
        QTest::keyClick(title, Qt::Key_Escape);
        QCOMPARE(pin.pinTitle(), QStringLiteral("Before"));
        QTest::mouseDClick(title, Qt::LeftButton);
        QTest::keyClicks(title, "Committed");
        QTest::keyClick(title, Qt::Key_Return);
        QCOMPARE(pin.pinTitle(), QStringLiteral("Committed"));
        QVERIFY(title->isReadOnly());
        pin.hide();
        QVERIFY(!title->isVisible());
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
