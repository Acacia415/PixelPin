#include <QApplication>
#include <QCryptographicHash>
#include <QCursor>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QFile>
#include <QMimeData>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QUrl>
#include <QWheelEvent>
#include <QWindow>
#include <QtTest>

#include "swooframe/contracts/settings_data.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/desktop/floating_ball_widget.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/modern_color_picker.hpp"
#include "ui/foundation/screenshot_sound.hpp"
#include "ui/foundation/theme_manager.hpp"

class FoundationAndDesktopTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        swooframe::ui::ensureFoundationIconsInitialized();
    }

    void shutterWaveformMatchesPythonV1_0_10() {
        const auto& wav = swooframe::ui::shutterSoundWav();
        QCOMPARE(wav.size(), 6658);
        const auto sha = QCryptographicHash::hash(wav, QCryptographicHash::Sha256).toHex();
        QCOMPARE(sha, QByteArrayLiteral("28182ea61e5c400a98472791c87dbf710a803140d23283e55c82f27ae001c051"));
    }

    void testThemeTokensAndPaletteApplication() {
        const auto lightTokens = swooframe::ui::deriveAccentTokens(QColor(QStringLiteral("#ff3388ff")), false);
        const auto darkTokens = swooframe::ui::deriveAccentTokens(QColor(QStringLiteral("#ff3388ff")), true);
        QCOMPARE(lightTokens.accent, QStringLiteral("#3388ff"));
        QCOMPARE(darkTokens.accent, QStringLiteral("#3388ff"));
        QVERIFY(lightTokens.hoverBg != darkTokens.hoverBg);

        QVERIFY(!swooframe::ui::resolveEffectiveDarkMode(0, 1));
        QVERIFY(swooframe::ui::resolveEffectiveDarkMode(1, 0));
        QVERIFY(swooframe::ui::resolveEffectiveDarkMode(2, 1));
        QVERIFY(!swooframe::ui::resolveEffectiveDarkMode(2, 0));

        auto* app = qobject_cast<QApplication*>(QApplication::instance());
        QVERIFY(app != nullptr);

        swooframe::contracts::SettingsData cfg{};
        cfg.theme_mode = 0;
        cfg.toolbar_icon_size = 2;
        swooframe::ui::applyTheme(*app, cfg);
        QCOMPARE(app->property("effectiveDarkMode").toBool(), false);
        QCOMPARE(app->property("toolbarIconSizeScale").toDouble(), 1.2);
        QCOMPARE(app->palette().color(QPalette::Window), QColor(QStringLiteral("#eef3f9")));

        cfg.theme_mode = 1;
        swooframe::ui::applyTheme(*app, cfg);
        QCOMPARE(app->property("effectiveDarkMode").toBool(), true);
        QCOMPARE(app->palette().color(QPalette::Window), QColor(QStringLiteral("#1b2533")));

        QVERIFY(!swooframe::ui::officialBrandPixmap().isNull());
        QVERIFY(swooframe::ui::buildTrayIcon(QStringLiteral("hide")).isNull());
        const QIcon autoDarkTray = swooframe::ui::buildTrayIcon(
            QStringLiteral("auto"), QColor(Qt::white), QColor(QStringLiteral("#3388ff")), true, 1);
        QVERIFY(!autoDarkTray.isNull());
        QVERIFY(!autoDarkTray.pixmap(64, 64).isNull());
    }

    void testGlassRenderingAndOffscreenSafety() {
        QImage surface(180, 90, QImage::Format_ARGB32_Premultiplied);
        surface.fill(Qt::transparent);
        {
            QPainter painter(&surface);
            swooframe::ui::paintGlass(painter, QRectF(4, 4, 172, 82), QStringLiteral("liquid"), 12.0, true, false);
        }
        QVERIFY(surface.pixelColor(90, 45).alpha() > 0);

        QImage backdrop(200, 120, QImage::Format_RGBA8888);
        backdrop.fill(QColor(40, 120, 210, 255));
        QImage panelImg(120, 48, QImage::Format_ARGB32_Premultiplied);
        panelImg.fill(Qt::transparent);
        {
            QPainter painter(&panelImg);
            swooframe::ui::paintFrostedOverlayPanel(
                painter, backdrop, QRect(20, 20, 120, 48), QRectF(0, 0, 120, 48), QStringLiteral("liquid"), 9.0, false);
        }
        QVERIFY(panelImg.pixelColor(60, 24).alpha() > 100);

        swooframe::ui::GlassDialog dlg(nullptr, QStringLiteral("liquid"));
        dlg.resize(220, 140);
        dlg.show();
        QVERIFY(!dlg.isNativeBackdropEnabled());
        QVERIFY(!dlg.grab().isNull());
        dlg.setGlassEffect(QStringLiteral("solid"));
        QVERIFY(!dlg.grab().isNull());
    }

    void testModernColorPickerModesSlidersAndScreenPick() {
        QPoint lastSampledPoint(-1, -1);
        swooframe::ui::ModernColorPickerDialog picker(
            QColor(51, 136, 255, 204),
            nullptr,
            QStringLiteral("liquid"),
            [&](const QPoint& pt) {
                lastSampledPoint = pt;
                return QColor(20, 180, 90);
            });

        QCOMPARE(picker.hueSlider()->sizeHint(), QSize(150, 13));
        QVERIFY(picker.confirmButton()->isDefault());
        QVERIFY(!picker.pickButton()->isDefault());
        QVERIFY(!picker.cancelButton()->isDefault());
        QCOMPARE(picker.opacitySpin()->value(), 80);

        // Opaque white-blended opacity handle color (never leaks checkerboard)
        QCOMPARE(picker.opacitySlider()->handleFillColor().alpha(), 255);

        // Wheel step +/- 0.01 on opacity slider
        QWheelEvent wheelUp(
            QPointF(40, 6), QPointF(40, 6), QPoint(0, 0), QPoint(0, 120),
            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(picker.opacitySlider(), &wheelUp);
        QCOMPARE(picker.opacitySpin()->value(), 81);

        // Switch between Hex, RGB, and HSV ([360, 100, 100])
        picker.setColorFormatMode(swooframe::ui::ColorFormatMode::Rgb);
        QCOMPARE(picker.channelSpins()[0]->maximum(), 255);
        picker.channelSpins()[0]->setValue(255);
        picker.channelSpins()[1]->setValue(64);
        picker.channelSpins()[2]->setValue(32);
        QCOMPARE(picker.currentColor().red(), 255);
        QCOMPARE(picker.currentColor().green(), 64);

        picker.setColorFormatMode(swooframe::ui::ColorFormatMode::Hsv);
        QCOMPARE(picker.channelSpins()[0]->maximum(), 360);
        QCOMPARE(picker.channelSpins()[1]->maximum(), 100);
        QCOMPARE(picker.channelSpins()[2]->maximum(), 100);

        // Screen pick helper window (5x5, offset -2,-2) and cancel restore
        const QColor beforePick = picker.currentColor();
        picker.startScreenPick();
        QVERIFY(picker.isPickingScreenColor());
        QCOMPARE(picker.pickHelperWindow()->size(), QSize(5, 5));
        QCOMPARE(picker.currentColor().green(), 180);

        QMouseEvent moveEv(
            QEvent::MouseMove, QPointF(300, 200), QPointF(300, 200),
            Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&picker, &moveEv);
        QCOMPARE(lastSampledPoint, QPoint(300, 200));
        QCOMPARE(picker.pickHelperWindow()->position(), QPoint(298, 198));

        picker.finishScreenPick(true);
        QVERIFY(!picker.isPickingScreenColor());
        QCOMPARE(picker.currentColor().rgb(), beforePick.rgb());
    }

    void testFloatingBallShapedBrandDrawerDockAndDropPin() {
        swooframe::ui::FloatingBallWidget ball;
        ball.setIdleOpacityPercent(60);
        ball.setActionKeys({QStringLiteral("screenshot"), QStringLiteral("pin")}, true);
        ball.move(400, 300);
        ball.show();

        QCOMPARE(ball.size(), QSize(104, 104));
        QVERIFY(std::abs(ball.paintOpacity() - 0.60) < 1e-3);

        // Check the kingfisher's raised wing, lower body and detached orange pixel.
        QImage rendered(ball.size(), QImage::Format_ARGB32_Premultiplied);
        rendered.fill(Qt::transparent);
        ball.render(&rendered);
        QCOMPARE(rendered.pixelColor(2, 2).alpha(), 0);
        QVERIFY(rendered.pixelColor(46, 47).alpha() > 0);
        QVERIFY(rendered.pixelColor(51, 57).alpha() > 0);
        const auto pixel = rendered.pixelColor(66, 64);
        QVERIFY(pixel.alpha() > 0 && pixel.red() > pixel.blue());

        // Hover expands drawer; clicking pin button triggers actionRequested("pin")
        ball.expandDrawer();
        QVERIFY(ball.drawer() != nullptr);
        QVERIFY(ball.drawer()->isVisible());
        QCOMPARE(ball.drawer()->buttons().size(), std::size_t(3));

        QSignalSpy actionSpy(&ball, &swooframe::ui::FloatingBallWidget::actionRequested);
        ball.drawer()->buttons()[1]->click();
        QCOMPARE(actionSpy.count(), 1);
        QCOMPARE(actionSpy.takeFirst().at(0).toString(), QStringLiteral("pin"));

        // Edge docking within <=32px threshold & restore
        const QRect workArea(0, 0, 1280, 720);
        ball.move(1280 - 28 - 48 - 10, 260);
        ball.dockToWorkArea(workArea);
        QVERIFY(ball.isDocked());
        QCOMPARE(ball.pos().x(), workArea.right() - 52);
        ball.resetDocking(true);
        QVERIFY(!ball.isDocked());

        // Drag-and-drop local image file to pin
        QTemporaryDir tempDir(QDir::tempPath() + QStringLiteral("/swooframe_drop_XXXXXX"));
        QVERIFY(tempDir.isValid());
        const QString imgPath = tempDir.filePath(QStringLiteral("sample_pin.png"));
        QImage sampleImg(24, 24, QImage::Format_RGBA8888);
        sampleImg.fill(QColor(51, 136, 255));
        QVERIFY(sampleImg.save(imgPath));

        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(imgPath)});
        QCOMPARE(swooframe::ui::FloatingBallWidget::extractSupportedImageFiles(&mime).size(), 1);

        QVERIFY(ball.windowHandle() != nullptr);
        QSignalSpy dropFileSpy(&ball, &swooframe::ui::FloatingBallWidget::filesDroppedForPin);
        QDragEnterEvent enterEv(QPoint(52, 52), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(ball.windowHandle(), &enterEv);
        QVERIFY(enterEv.isAccepted());
        QDropEvent dropEv(QPointF(52, 52), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(ball.windowHandle(), &dropEv);
        QCOMPARE(dropFileSpy.count(), 1);
        QCOMPARE(dropFileSpy.takeFirst().at(0).toStringList().front(), QFileInfo(imgPath).absoluteFilePath());
    }

    void desktopMenusAndTodayHideInheritTheLegacyStateFile() {
        using namespace swooframe;
        const QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restoreEnv = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8());
        fakes::FakeSettingsStore store;

        const auto area = QApplication::primaryScreen()->availableGeometry();
        const QPoint fixedPosition = area.topLeft() + QPoint(66, 80);
        const QPoint ballPosition = area.topLeft() + QPoint(145, 120);
        const QString path = data.filePath(QStringLiteral("desktop_state.json"));
        QFile state(path);
        QVERIFY(state.open(QIODevice::WriteOnly));
        const QJsonObject legacy{
            {"0", QJsonArray{ballPosition.x(), ballPosition.y()}},
            {"1", QJsonArray{fixedPosition.x(), fixedPosition.y()}},
            {"hidden_until_ms", QDateTime::currentMSecsSinceEpoch() + 90'000},
            {"future_option", true},
        };
        QVERIFY(state.write(QJsonDocument(legacy).toJson()) > 0);
        state.close();
        const auto read = [&] {
            QFile input(path);
            if (!input.open(QIODevice::ReadOnly)) return QJsonObject{};
            return QJsonDocument::fromJson(input.readAll()).object();
        };
        const auto menuAction = [](QMenu* menu, const QString& key) -> QAction* {
            if (!menu) return nullptr;
            for (auto* action : menu->actions()) if (action->text() == key) return action;
            return nullptr;
        };

        contracts::SettingsData settings;
        settings.desktop_toolbar_mode = 1;
        {
            ui::DesktopEntryController controller(settings, nullptr, &store);
            auto* toolbar = controller.fixedToolbar();
            QCOMPARE(toolbar->pos(), fixedPosition);
            QVERIFY(controller.hasHiddenReason(QStringLiteral("today")));
            QVERIFY(!toolbar->isVisible());
            QVERIFY(controller.restoreTools());
            QVERIFY(toolbar->isVisible());
            QVERIFY(!read().contains("hidden_until_ms"));

            toolbar->contextMenuRequested(toolbar->mapToGlobal(QPoint(20, 22)));
            auto* menu = toolbar->findChild<QMenu*>(QStringLiteral("desktopToolsMenu"));
            QVERIFY(menu);
            QSignalSpy configuration(&controller, &ui::DesktopEntryController::configurationRequested);
            auto* configure = menuAction(menu, QStringLiteral("设置"));
            QVERIFY(configure);
            configure->trigger();
            QCOMPARE(configuration.count(), 1);
            menu->close();

            const QPoint moved = area.topLeft() + QPoint(100, 110);
            toolbar->move(moved);
            toolbar->positionChanged(moved);
            QCOMPARE(read().value("1").toArray(), (QJsonArray{moved.x(), moved.y()}));
            toolbar->move(area.topLeft() - QPoint(20000, 20000));
            QApplication::primaryScreen()->availableGeometryChanged(area);
            QTRY_COMPARE(toolbar->pos(), area.topLeft());
            QCOMPARE(read().value("1").toArray(), (QJsonArray{area.x(), area.y()}));
            toolbar->closeRequested(toolbar->mapToGlobal(QPoint(20, 22)));
            const auto menus = toolbar->findChildren<QMenu*>(QStringLiteral("desktopToolsMenu"));
            QVERIFY(!menus.isEmpty());
            auto* snooze = menuAction(menus.constLast(), QStringLiteral("今日不再显示"));
            QVERIFY(snooze);
            snooze->trigger();
            QVERIFY(!toolbar->isVisible());
            QVERIFY(read().value("hidden_until_ms").toInteger() > QDateTime::currentMSecsSinceEpoch());
            QVERIFY(read().value("future_option").toBool());
        }

        settings.desktop_toolbar_mode = 0;
        ui::DesktopEntryController restored(settings, nullptr, &store);
        QCOMPARE(restored.floatingBall()->pos(), ballPosition);
        QVERIFY(!restored.floatingBall()->isVisible());
        QVERIFY(restored.restoreTools());
        QVERIFY(restored.floatingBall()->isVisible());
        QVERIFY(read().value("future_option").toBool());

        auto* ball = restored.floatingBall();
        ball->closeRequested(ball->mapToGlobal(QPoint(20, 22)));
        auto* closeMenu = ball->findChild<QMenu*>(QStringLiteral("desktopToolsMenu"));
        auto* disable = menuAction(closeMenu, QStringLiteral("永久关闭"));
        QVERIFY(disable);
        disable->trigger();
        auto* confirm = ball->findChild<ui::GlassDialog*>(QStringLiteral("desktopCloseConfirmation"));
        QVERIFY(confirm && confirm->isVisible());
        QSignalSpy changed(&restored, &ui::DesktopEntryController::settingsUpdated);
        confirm->accept();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().value<contracts::SettingsData>().desktop_toolbar_mode, 2);
    }

    void floatingToolsStayOpenAcrossMoreAndResetWhenCaptureHidesThem() {
        swooframe::contracts::SettingsData settings;
        settings.desktop_toolbar_mode = 0;
        settings.desktop_hide_screenshot = true;
        swooframe::ui::DesktopEntryController controller(settings);
        auto* ball = controller.floatingBall();
        auto* drawer = ball->drawer();
        auto* panel = controller.morePanel();
        const QRect area = ball->screen()->availableGeometry();
        const QPoint pointer = QCursor::pos();
        ball->move(pointer.x() > area.center().x() ? area.left() + 24 : area.right() - 128,
                   pointer.y() > area.center().y() ? area.top() + 24 : area.bottom() - 128);
        QApplication::processEvents();
        const auto enter = [](QWidget* widget) {
            const auto local = widget->rect().center();
            const auto global = widget->mapToGlobal(local);
            QEnterEvent event(local, local, global);
            QApplication::sendEvent(widget, &event);
        };
        const auto leave = [](QWidget* widget) {
            QEvent event(QEvent::Leave);
            QApplication::sendEvent(widget, &event);
        };
        enter(ball);
        QVERIFY(drawer->isExpanded());
        enter(drawer);
        leave(ball);
        enter(drawer->moreButton());
        QVERIFY(panel->isVisible());
        leave(drawer->moreButton());
        leave(drawer);
        enter(panel);
        QTest::qWait(120);
        QVERIFY(panel->isVisible());
        QVERIFY(drawer->isExpanded());

        leave(panel);
        QTRY_VERIFY(!panel->isVisible());
        QTRY_VERIFY(!drawer->isExpanded());
        QTRY_VERIFY(!drawer->isVisible());

        enter(ball);
        enter(drawer);
        enter(drawer->moreButton());
        QVERIFY(panel->isVisible());
        leave(panel);
        controller.setCaptureActive(true);
        QVERIFY(!drawer->isVisible());
        QVERIFY(!drawer->isExpanded());
        QCOMPARE(drawer->expansionProgress(), 0.0);
        QVERIFY(!panel->isVisible());
        controller.setCaptureActive(false);
        enter(ball);
        QVERIFY(drawer->isExpanded());
        enter(drawer->moreButton());
        drawer->moreButton()->click();
        QVERIFY(!panel->isVisible());
        QVERIFY(!drawer->isExpanded());
        settings.desktop_toolbar_mode = 1;
        controller.applySettings(settings);
        auto* fixed = controller.fixedToolbar();
        enter(fixed->moreButton());
        QVERIFY(panel->isVisible());
        fixed->moreButton()->click();
        QVERIFY(!panel->isVisible());
        QVERIFY(fixed->isVisible());
    }

    void testFixedToolbarAndMultiReasonAutoHideGuard() {
        swooframe::contracts::SettingsData cfg{};
        cfg.desktop_toolbar_mode = 1;
        cfg.desktop_hide_fullscreen = true;
        cfg.desktop_hide_screenshot = true;
        cfg.desktop_hide_processes = "game.exe;vlc.exe";

        swooframe::ui::DesktopEntryController controller(cfg);
        QVERIFY(controller.isEffectivelyVisible());
        QVERIFY(controller.fixedToolbar()->isVisible());
        QVERIFY(!controller.floatingBall()->isVisible());

        // More panel layout & history entry toggle
        controller.setHistoryEntryEnabled(true);
        QVERIFY(controller.morePanel()->effectiveKeys().contains(QStringLiteral("history_center")));

        // Multi-reason auto-hide: fullscreen + process + screenshot
        controller.evaluateEnvironmentState(true, QStringLiteral("C:/Games/Bin/Game.exe"));
        QVERIFY(!controller.isEffectivelyVisible());
        QVERIFY(!controller.fixedToolbar()->isVisible());
        QVERIFY(controller.hasHiddenReason(QStringLiteral("fullscreen")));
        QVERIFY(controller.hasHiddenReason(QStringLiteral("process")));

        controller.setCaptureActive(true);
        controller.evaluateEnvironmentState(false, QStringLiteral("explorer.exe"));
        // Still hidden because capture is active!
        QVERIFY(!controller.isEffectivelyVisible());
        QVERIFY(controller.hasHiddenReason(QStringLiteral("screenshot")));

        controller.setCaptureActive(false);
        QVERIFY(controller.isEffectivelyVisible());
        QVERIFY(controller.fixedToolbar()->isVisible());

        // Switch mode 1 -> 0 -> 2
        cfg.desktop_toolbar_mode = 0;
        controller.applySettings(cfg);
        QVERIFY(controller.floatingBall()->isVisible());
        QVERIFY(!controller.fixedToolbar()->isVisible());

        cfg.desktop_toolbar_mode = 2;
        controller.applySettings(cfg);
        QVERIFY(!controller.floatingBall()->isVisible());
        QVERIFY(!controller.fixedToolbar()->isVisible());
    }
};

QTEST_MAIN(FoundationAndDesktopTest)
#include "test_ui_foundation_and_desktop.moc"
