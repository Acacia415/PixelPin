#include <QCheckBox>
#include <QDialog>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QPainter>
#include <QSignalSpy>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_element_detector.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/annotation_session_preferences.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

using namespace swooframe::ui;

class CaptureInteractionTest final : public QObject {
    Q_OBJECT

private slots:
    void keyboardCloseCanBeRejectedAndCanRememberTheOptOut() {
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeSettingsStore store;
        auto settings = store.current();
        settings.capture_confirm_close_by_key = true;
        QVERIFY(store.save(settings).ok);
        CaptureSession session(capture, settings);
        session.bindServices(nullptr, &store);
        session.showOverlays();
        const swooframe::contracts::PixelRect selection{140, 100, 250, 150};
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

    void pythonMarkPreferencesRestoreIndependentToolsAndPreserveOtherState() {
        const QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto resetEnvironment = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", directory.path().toUtf8());
        QFile state(directory.filePath(QStringLiteral("mark_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly));
        QVERIFY(state.write(R"({
          "shared_color":"#f59e0b", "tool_colors":{"geometry":"#00bb77","pencil":"#116d9e"},
          "last_screenshot_tool":"geometry", "last_pin_tool":"arrow",
          "subtool_selections":{"geometry_shape":"ellipse","arrow_mode":"polyline","spotlight_shape":"rect"},
          "text_style":{"text_font_family":"Legacy Font"}
        })") > 0);
        state.close();

        swooframe::fakes::FakeSettingsStore store;
        auto settings = store.current();
        settings.mark_same_color_for_all = false;
        settings.mark_remember_last_tool_screenshot = true;
        settings.mark_remember_last_tool_pin = true;
        settings.mark_remember_toolbar_selection = true;
        swooframe::fakes::FakeCaptureBackend capture;
        CaptureSession captureSession(capture, settings);
        captureSession.bindServices(nullptr, &store);
        QVERIFY(captureSession.start());
        auto& canvas = captureSession.canvasBridge();
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("geometry"));
        QCOMPARE(canvas.uiStyle().geometryKind, swooframe::contracts::AnnotationKind::Ellipse);
        QCOMPARE(canvas.uiStyle().qStrokeColor(), QColor(QStringLiteral("#00bb77")));
        canvas.setActiveToolSlot(QStringLiteral("pencil"));
        QCOMPARE(canvas.uiStyle().qStrokeColor(), QColor(QStringLiteral("#116d9e")));
        auto style = canvas.uiStyle();
        style.setQStrokeColor(QColor(QStringLiteral("#aa4455")));
        style.pencilKind = swooframe::contracts::AnnotationKind::Highlighter;
        canvas.setUiStyle(style);

        swooframe::ui::OverlayCanvasBridge pin(nullptr, settings);
        pin.bindMarkingServices(nullptr, &store);
        pin.restoreMarkToolbar(true);
        QCOMPARE(pin.activeToolSlot(), QStringLiteral("arrow"));
        QCOMPARE(pin.uiStyle().arrowKind, swooframe::contracts::AnnotationKind::Polyline);
        pin.dismissMarkTool();
        pin.restoreMarkToolbar(true);
        QCOMPARE(pin.activeToolSlot(), QStringLiteral("arrow"));

        QVERIFY(state.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(state.readAll()).object();
        QCOMPARE(saved.value("last_screenshot_tool").toString(), QStringLiteral("pencil"));
        QCOMPARE(saved.value("last_pin_tool").toString(), QStringLiteral("arrow"));
        QCOMPARE(saved.value("tool_colors").toObject().value("pencil").toString(), QStringLiteral("#aa4455"));
        QCOMPARE(saved.value("subtool_selections").toObject().value("pencil_mode").toString(), QStringLiteral("marker"));
        QCOMPARE(saved.value("subtool_selections").toObject().value("spotlight_shape").toString(), QStringLiteral("rect"));
        QCOMPARE(saved.value("text_style").toObject().value("text_font_family").toString(), QStringLiteral("Legacy Font"));
    }

    void serialSequenceCrossesSurfacesAndTheDrawingCommitsOnlyOnce() {
        const QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restoreEnvironment = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", directory.path().toUtf8());
        QFile state(directory.filePath(QStringLiteral("serial_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly));
        QCOMPARE(state.write("{\"global_serial_index\":23}"), qint64(26));
        state.close();

        swooframe::fakes::FakeSettingsStore store;
        auto settings = store.current();
        settings.serial_global_counting = true;
        settings.serial_outline_color_mode = "color";
        settings.serial_outline_color = "#ff202040";
        settings.serial_text_size_level = 0;
        const swooframe::contracts::PixelRect selection{0, 0, 220, 180};
        OverlayCanvasBridge screenshot(nullptr, settings);
        screenshot.bindMarkingServices(nullptr, &store);
        screenshot.restoreMarkToolbar(false);
        screenshot.setActiveToolSlot(QStringLiteral("serial"));
        QVERIFY(screenshot.beginPointerInteraction({45, 55}, selection, false, false));
        screenshot.updatePointerInteraction({100, 75}, selection, false);
        QVERIFY(screenshot.engine().primitives().empty());
        QVERIFY(screenshot.endPointerInteraction({120, 80}, selection, false));
        const auto first = screenshot.engine().primitives().front();
        QCOMPARE(first.serialNumber, 23);
        QCOMPARE(first.style.serialTextSizeLevel, 0);
        QVERIFY(first.style.serialCustomForeground);
        QCOMPARE(first.style.outlineColor, (swooframe::contracts::RgbaColor{32, 32, 64, 255}));
        QCOMPARE(first.leaderTarget, (std::optional(swooframe::contracts::PixelPoint{120, 80})));
        QVERIFY(screenshot.undo());
        QVERIFY(screenshot.engine().primitives().empty());

        OverlayCanvasBridge pin(nullptr, settings);
        pin.bindMarkingServices(nullptr, &store);
        pin.restoreMarkToolbar(true);
        pin.setActiveToolSlot(QStringLiteral("serial"));
        QVERIFY(pin.beginPointerInteraction({60, 50}, selection, false, false));
        QVERIFY(pin.endPointerInteraction({60, 50}, selection, false));
        QCOMPARE(pin.engine().primitives().front().serialNumber, 24);
        resetGlobalAnnotationSerial(&store);
        QVERIFY(!state.exists());
    }

    void pencilHonorsLineAnglesSmoothingWidthAndCursorSettings() {
        using namespace swooframe::contracts;
        SettingsData settings;
        settings.pencil_shift_mode = 1;
        settings.pencil_smooth_handwriting = false;
        settings.max_pencil_width = 3;
        settings.pencil_cursor_type = 2;
        OverlayCanvasBridge canvas(nullptr, settings);
        canvas.setActiveToolSlot(QStringLiteral("pencil"));
        const auto cursor = canvas.markToolCursor(1.0);
        QCOMPARE(cursor.pixmap().size(), QSize(25, 25));
        QVERIFY(cursor.pixmap().toImage().pixelColor(12, 12).alpha() > 0);
        QCOMPARE(cursor.pixmap().toImage().pixelColor(12, 1).alpha(), 0);

        const PixelRect area{0, 0, 200, 150};
        QVERIFY(canvas.beginPointerInteraction({20, 20}, area, false, false));
        canvas.updatePointerInteraction({30, 24}, area, false);
        canvas.updatePointerInteraction({48, 44}, area, true);
        canvas.updatePointerInteraction({56, 45}, area, true);
        QVERIFY(canvas.endPointerInteraction({58, 46}, area, true));
        const auto first = canvas.engine().primitives().front();
        QCOMPARE(first.style.strokeWidth, 3);
        QVERIFY(!first.style.smoothBrush);
        QCOMPARE(first.points.size(), std::size_t(3));
        QCOMPARE(first.points[1], (PixelPoint{30, 24}));
        QCOMPARE(first.points[2].x - 30, first.points[2].y - 24);
    }

    void captureHighlighterStartsAtTheConfiguredAngleAndShiftTogglesIt() {
        using namespace swooframe::contracts;
        SettingsData settings;
        settings.highlighter_default_mode = 1;
        OverlayCanvasBridge canvas(nullptr, settings);
        canvas.setActiveToolSlot(QStringLiteral("pencil"));
        auto style = canvas.uiStyle();
        style.pencilKind = AnnotationKind::Highlighter;
        canvas.setUiStyle(style);
        const PixelRect area{0, 0, 240, 180};
        QVERIFY(canvas.beginPointerInteraction({20, 20}, area, false, false));
        canvas.updatePointerInteraction({60, 30}, area, false);
        canvas.updatePointerInteraction({76, 48}, area, true);
        QVERIFY(canvas.endPointerInteraction({86, 70}, area, true));
        const auto stroke = canvas.engine().primitives().front();
        QCOMPARE(stroke.style.strokeWidth, 18);
        QCOMPARE(stroke.points.size(), std::size_t(4));
        QCOMPARE(stroke.points[1].y, 20);
        QCOMPARE(stroke.points[2], (PixelPoint{76, 48}));
        QCOMPARE(stroke.points[3], (PixelPoint{86, 70}));
    }

    void configuredMouseActionsUseTheLegacyValuesAndSelectionBoundary() {
        swooframe::fakes::FakeCaptureBackend capture;
        CaptureSession session(capture);
        const swooframe::contracts::PixelRect selection{60, 70, 200, 150};
        QSignalSpy completed(&session, &CaptureSession::completed);
        QSignalSpy cancelled(&session, &CaptureSession::cancelled);
        for (const auto& [code, action] : {std::pair{1, "copy"}, std::pair{2, "pin"}, std::pair{5, "ocr"}, std::pair{7, "quick_save"}}) {
            QVERIFY(session.start());
            session.setSelection(selection);
            completed.clear();
            session.triggerConfiguredClickAction({12, 20}, code);
            QCOMPARE(completed.count(), 0);
            QVERIFY(session.isActive());
            session.triggerConfiguredClickAction({90, 90}, code);
            QCOMPARE(completed.count(), 1);
            QCOMPARE(completed.first().at(2).toString(), QString::fromLatin1(action));
            QVERIFY(!session.isActive());
        }
        QVERIFY(session.start());
        session.setSelection(selection);
        session.triggerConfiguredClickAction({90, 90}, 16);
        QVERIFY(session.isActive());
        QVERIFY(!session.activeSaveDialog());
        session.triggerConfiguredClickAction({90, 90}, 6);
        QVERIFY(session.activeSaveDialog());
        session.activeSaveDialog()->reject();
        session.triggerConfiguredClickAction({0, 0}, 9);
        QCOMPARE(cancelled.count(), 1);
        QVERIFY(!session.isActive());
    }

    void arrowCurveAndInlineCommentAreEditableWithUndoAndRespectTheSettings() {
        using namespace swooframe::contracts;
        SettingsData settings;
        OverlayCanvasBridge canvas(nullptr, settings);
        const PixelRect area{0, 0, 260, 180};
        AnnotationPrimitive arrow;
        arrow.kind = AnnotationKind::Arrow;
        arrow.bounds = {50, 80, 121, 1};
        arrow.points = {{50, 80}, {170, 80}};
        const auto id = canvas.engine().addPrimitive(arrow);
        canvas.setActiveToolSlot(QStringLiteral("arrow"));
        QVERIFY(canvas.beginPointerInteraction({110, 80}, area, false, false));
        canvas.updatePointerInteraction({110, 105}, area, false);
        QVERIFY(!canvas.engine().findById(id)->curveControl);
        QVERIFY(canvas.endPointerInteraction({110, 112}, area, false));
        QCOMPARE(canvas.engine().findById(id)->curveControl, std::optional(PixelPoint{110, 112}));
        QVERIFY(canvas.undo());
        QVERIFY(!canvas.engine().findById(id)->curveControl);
        QVERIFY(canvas.redo());
        QVERIFY(canvas.resetArrowCurveAt({110, 112}, area));
        QVERIFY(!canvas.engine().findById(id)->curveControl);

        QWidget host;
        host.resize(260, 180);
        host.show();
        QVERIFY(canvas.editAnnotationTextAt({90, 80}, area, &host));
        auto* editor = canvas.inlineTextEditor();
        QVERIFY(editor);
        editor->setPlainText(QStringLiteral("箭头备注"));
        QTest::keyClick(editor, Qt::Key_Return);
        QVERIFY(!canvas.hasInlineTextEditor());
        QCOMPARE(QString::fromStdString(canvas.engine().findById(id)->text), QStringLiteral("箭头备注"));
        QVERIFY(canvas.undo());
        QVERIFY(canvas.engine().findById(id)->text.empty());

        settings.arrow_disable_double_click_comment = settings.arrow_disable_curve_control_point = true;
        canvas.setSettings(settings);
        QVERIFY(!canvas.editAnnotationTextAt({90, 80}, area, &host));
        QVERIFY(!canvas.resetArrowCurveAt({110, 112}, area));
    }

    void quickElementMarkClipsToTheSelectionAndKeepsTheToolActive() {
        using namespace swooframe::contracts;
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeElementDetector detector;
        SettingsData settings;
        settings.element_detection = 2;
        settings.quick_mark_padding = 6;
        CaptureSession session(capture, settings, &detector);
        QVERIFY(session.start());
        session.handleRightClick({120, 100});
        QVERIFY(session.isActive());
        const PixelRect selection{115, 75, 130, 52};
        session.setSelection(selection);
        auto& canvas = session.canvasBridge();
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        session.handleRightClick({150, 95});
        const auto items = canvas.engine().primitives();
        QCOMPARE(items.size(), std::size_t(1));
        QCOMPARE(items.front().kind, AnnotationKind::Rectangle);
        QCOMPARE(items.front().bounds, (PixelRect{0, 0, 111, 47}));
        session.handleRightClick({25, 28});
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("geometry"));
        QCOMPARE(session.selection(), std::optional(selection));
        QVERIFY(canvas.undo());
        QVERIFY(canvas.engine().primitives().empty());
        session.cancel();
    }

    void quickElementMarkRemainsVisibleOutsideTheSelectionWhenAllowed() {
        using namespace swooframe::contracts;
        swooframe::fakes::FakeCaptureBackend capture;
        swooframe::fakes::FakeElementDetector detector;
        SettingsData settings;
        settings.element_detection = 2;
        settings.mark_limit_to_selection = false;
        settings.capture_show_magnifier = false;
        settings.capture_shortcut_tips = false;
        CaptureSession session(capture, settings, &detector);
        QVERIFY(session.start());
        auto* screen = session.screenWindows().front().get();
        session.setSelection(PixelRect{125, 90, 130, 64});
        auto& canvas = session.canvasBridge();
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        const auto grab = [&] { return screen->grab().toImage(); };
        const auto before = grab();
        session.handleRightClick({103, 95});
        const auto marked = canvas.engine().primitives();
        QCOMPARE(marked.size(), std::size_t(1));
        QCOMPARE(marked.front().bounds, (PixelRect{-25, -10, 120, 36}));
        const auto after = grab();
        const auto point = screen->displayGeometry().physicalToLocal({100, 101});
        const auto x = qRound(point.x * after.devicePixelRatio());
        const auto y = qRound(point.y * after.devicePixelRatio());
        QVERIFY(after.valid(x, y));
        QVERIFY(after.pixelColor(x, y) != before.pixelColor(x, y));
        session.cancel();
    }

    void cornerRoundingUsesAVisualPreviewAndOneUndo() {
        using namespace swooframe::contracts;
        SettingsData settings;
        OverlayCanvasBridge canvas(nullptr, settings);
        const PixelRect area{0, 0, 260, 180};
        canvas.setActiveToolSlot(QStringLiteral("geometry"));
        QVERIFY(canvas.beginPointerInteraction({20, 20}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({160, 110}, area, false));
        const auto id = *canvas.focusedPrimitiveId();
        auto handleColor = [&] {
            QImage image(area.width, area.height, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::black);
            QPainter painter(&image);
            canvas.paintAnnotations(painter, area, {});
            canvas.paintAnnotationGuides(painter, area);
            painter.end();
            return image.pixelColor(36, 36);
        };
        canvas.hoverAnnotationControls({200, 145}, area);
        QCOMPARE(handleColor(), QColor(Qt::black));
        canvas.hoverAnnotationControls({36, 36}, area);
        const auto accent = handleColor();
        QVERIFY(accent.blue() > 230 && accent.red() < 110 && accent.green() < 180);
        QVERIFY(canvas.isCornerHandleAt({36, 36}, area, false));
        QVERIFY(canvas.beginPointerInteraction({36, 36}, area, false, false));
        canvas.updatePointerInteraction({60, 65}, area, false);
        QCOMPARE(canvas.engine().findById(id)->style.cornerRadius, 0);
        QVERIFY(canvas.endPointerInteraction({60, 65}, area, false));
        QCOMPARE(canvas.engine().findById(id)->style.cornerRadius, 40);
        QVERIFY(canvas.undo());
        QCOMPARE(canvas.engine().findById(id)->style.cornerRadius, 0);
        QVERIFY(canvas.redo());
        QCOMPARE(canvas.engine().findById(id)->style.cornerRadius, 40);

        canvas.setActiveToolSlot({});
        QVERIFY(canvas.beginPointerInteraction({80, 20}, area, false, false));
        QVERIFY(canvas.endPointerInteraction({80, 20}, area, false));
        QVERIFY(canvas.isCornerHandleAt({60, 60}, area, false));
        settings.geometry_control_point_display = 0;
        canvas.setSettings(settings);
        QVERIFY(!canvas.isCornerHandleAt({60, 60}, area, false));
    }

    void shortcutTipsFollowTheCaptureStageAndCursorMonitor() {
        swooframe::fakes::FakeCaptureBackend capture;
        auto displays = capture.enumerateDisplays();
        displays[1].physical = {-600, 0, 600, 400};
        displays[1].logical = {-480, 0, 480, 320};
        capture.setDisplays(std::move(displays));
        swooframe::contracts::SettingsData settings;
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
        session.setSelection(swooframe::contracts::PixelRect{32, 60, 100, 48});
        QVERIFY(primary->isVisible());
        QVERIFY(!primary->geometry().intersects(QRect(32, 60, 100, 48)));
        session.canvasBridge().setActiveToolSlot(QStringLiteral("pencil"));
        QCOMPARE(primary->height(), 8 * 2 + 5 * 22);
        session.moveCursor({-160, 75});
        QVERIFY(!primary->isVisible());
        QVERIFY(secondary->isVisible());
        session.setSelection(session.snapshot().virtualBounds);
        QVERIFY(!secondary->isVisible());
    }
};

QTEST_MAIN(CaptureInteractionTest)
#include "test_ui_capture_interaction.moc"
