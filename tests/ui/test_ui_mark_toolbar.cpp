#include <QComboBox>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QWheelEvent>
#include <QtTest>

#include "pixelpin/fakes/fake_capture_backend.hpp"
#include "pixelpin/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/toolbar/mark_toolbar_options.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"

namespace {

using namespace pixelpin::contracts;
using namespace pixelpin::ui;
using pixelpin::fakes::FakeCaptureBackend;

void clickCaret(AnnotationToolButton* button) {
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, button->caretHitRect().center().toPoint());
}

void dropOn(QWidget* target, const QString& format, const QByteArray& value, const QPoint& pos) {
    QVERIFY(target);
    QMimeData data;
    data.setData(format, value);
    QDragEnterEvent enter(pos, Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &enter);
    QVERIFY(enter.isAccepted());
    QDropEvent drop(pos, Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &drop);
    QVERIFY(drop.isAccepted());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

class MarkToolbarTest final : public QObject {
    Q_OBJECT

private slots:
    void inheritedColumnsShowOneButtonAndCycleEverySubtool() {
        SettingsData settings;
        settings.mark_toolbar_buttons = "mosaic,serial+geometry,eraser+spotlight";
        settings.capture_show_magnifier = false;
        FakeCaptureBackend capture;
        CaptureSession session(capture, settings);
        session.showOverlays();
        session.setSelection(PixelRect{140, 100, 250, 150});
        auto* toolbar = session.screenWindows().front()->toolbar();
        auto* mosaic = toolbar->toolButton(QStringLiteral("mosaic"));
        auto* serial = toolbar->toolButton(QStringLiteral("serial"));
        auto* geometry = toolbar->toolButton(QStringLiteral("geometry"));
        auto* eraser = toolbar->toolButton(QStringLiteral("eraser"));
        auto* spotlight = toolbar->toolButton(QStringLiteral("spotlight"));
        auto& canvas = session.canvasBridge();
        QVERIFY(mosaic->isVisible() && serial->isVisible() && eraser->isVisible());
        QVERIFY(geometry->isHidden() && spotlight->isHidden());
        QVERIFY(mosaic->x() < serial->x() && serial->x() < eraser->x());
        QVERIFY(serial->hasSubmodeCaret());

        clickCaret(serial);
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("geometry"));
        QVERIFY(geometry->isVisible() && serial->isHidden());
        clickCaret(geometry);
        QCOMPARE(canvas.uiStyle().geometryKind, AnnotationKind::Ellipse);
        clickCaret(geometry);
        QCOMPARE(canvas.uiStyle().geometryKind, AnnotationKind::Rectangle);
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("serial"));

        clickCaret(eraser);
        QVERIFY(canvas.uiStyle().eraserRectangle);
        clickCaret(eraser);
        QVERIFY(!canvas.uiStyle().eraserRectangle);
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("spotlight"));
        QCOMPARE(canvas.uiStyle().spotlightKind, AnnotationKind::MagnifierLens);
        clickCaret(spotlight);
        QCOMPARE(canvas.uiStyle().spotlightKind, AnnotationKind::Spotlight);
        clickCaret(spotlight);
        QCOMPARE(canvas.activeToolSlot(), QStringLiteral("eraser"));

        clickCaret(mosaic);
        QCOMPARE(canvas.uiStyle().coreStyle.mosaicShape, MosaicShape::Ellipse);
        clickCaret(mosaic);
        QCOMPARE(canvas.uiStyle().coreStyle.mosaicShape, MosaicShape::Brush);
        clickCaret(mosaic);
        QVERIFY(canvas.isAutoMosaicActive());
        QVERIFY(canvas.activateToolShortcut("marks.mosaic"));
        QCOMPARE(canvas.uiStyle().coreStyle.mosaicShape, MosaicShape::Rectangle);
        QVERIFY(!canvas.isAutoMosaicActive());

        QVERIFY(canvas.activateToolShortcut("marks.geometry"));
        QVERIFY(geometry->isVisible() && serial->isHidden());
        canvas.dismissMarkTool();
        QVERIFY(geometry->isVisible());
        QVERIFY(!canvas.activateToolShortcut("marks.marker"));
    }

    void emptyLegacyLayoutLeavesEveryMarkButtonHidden() {
        QWidget host;
        CaptureMainToolbar toolbar(&host);
        toolbar.setVisibleToolSlots(QString{});
        host.show();
        QVERIFY(toolbar.toolButton(QStringLiteral("geometry"))->isHidden());
        QVERIFY(toolbar.toolButton(QStringLiteral("serial"))->isHidden());
        QVERIFY(!toolbar.actionButton(QStringLiteral("copy"))->isHidden());
        QVERIFY(parseMarkToolbarSlots(QString{}).isEmpty());
    }

    void mosaicUsesSeparateManualAndAutomaticControls() {
        QWidget host;
        CaptureMainToolbar toolbar(&host);
        host.show();
        ToolbarUiStyle initial;
        initial.smartEraseAvailable = true;
        toolbar.syncAnnotationState(QStringLiteral("mosaic"), initial, false);
        auto* sub = toolbar.subBar();
        auto* automatic = sub->findChild<SubPillButton*>(QStringLiteral("automaticMosaicButton"));
        auto* mode = sub->findChild<QComboBox*>(QStringLiteral("AutoMosaicModeComboBox"));
        auto* strength = sub->findChild<QSlider*>(QStringLiteral("automaticMosaicStrength"));
        QVERIFY(automatic && mode && strength);
        QVERIFY(mode->isHidden() && strength->isHidden());

        automatic->click();
        QVERIFY(mode->isVisible() && strength->isVisible());
        QCOMPARE(mode->currentText(), QStringLiteral("像素格"));
        QCOMPARE(strength->minimum(), 2);
        QCOMPARE(strength->maximum(), 28);
        mode->setCurrentIndex(1);
        QCOMPARE(sub->uiStyle().autoMosaic.kind, AnnotationKind::GaussianBlur);
        QCOMPARE(sub->uiStyle().mosaicKind, AnnotationKind::Mosaic);
        QCOMPARE(strength->minimum(), 3);
        QCOMPARE(strength->maximum(), 50);
        strength->setValue(27);
        QCOMPARE(sub->uiStyle().autoMosaic.blurStrength, 27);
        mode->setCurrentIndex(2);
        QCOMPARE(sub->uiStyle().autoMosaic.kind, AnnotationKind::SmartErase);
        QVERIFY(strength->isHidden());
    }

    void textOptionsRestoreCustomFontSizeAndWatermarkSummary() {
        QWidget host;
        CaptureMainToolbar toolbar(&host);
        host.show();
        ToolbarUiStyle style;
        style.coreStyle.fontFamily = "Imported Legacy Font";
        style.coreStyle.fontSize = 27;
        toolbar.syncAnnotationState(QStringLiteral("text"), style, false);
        auto* sub = toolbar.subBar();
        QCOMPARE(sub->fontFamilyCombo()->currentText(), QStringLiteral("Imported Legacy Font"));
        const auto* sizes = sub->fontSizeCombo();
        QCOMPARE(sizes->currentData().toInt(), 27);
        QCOMPARE(sizes->itemData(sizes->currentIndex() - 1).toInt(), 24);
        QCOMPARE(sizes->itemData(sizes->currentIndex() + 1).toInt(), 28);

        style.watermarkMode = true;
        style.watermark.text = QStringLiteral("第一行\n第二行");
        toolbar.syncAnnotationState(QStringLiteral("text"), style, false);
        QVERIFY(!sub->fontSizeCombo()->isVisible());
        bool found = false;
        for (const auto* button : sub->findChildren<SubPillButton*>()) {
            if (button->isVisible() && button->text() == QStringLiteral("文字：第一行 ↵ 第二行")) found = true;
        }
        QVERIFY(found);
    }

    void settingsEditorSavesGroupedDraggingAndRecycleChangesImmediately() {
        SettingsData fields;
        fields.mark_toolbar_buttons = "geometry+serial,pencil";
        pixelpin::fakes::FakeSettingsStore store;
        QVERIFY(store.save(fields).ok);
        SettingsDialogShell settings(fields, &store);
        auto* opener = qobject_cast<QPushButton*>(settings.findFieldWidget("mark_toolbar_buttons"));
        QVERIFY(opener);
        opener->click();
        auto* editor = settings.findChild<MarkToolbarOptionsDialog*>();
        QVERIFY(editor && editor->isVisible());
        QCOMPARE(editor->windowModality(), Qt::NonModal);
        QCOMPARE(editor->value(), QStringLiteral("geometry+serial,pencil"));
        opener->click();
        QCOMPARE(settings.findChildren<MarkToolbarOptionsDialog*>().size(), 1);

        const auto columnName = QStringLiteral("EditItemColumn");
        auto* column = editor->findChildren<QWidget*>(columnName).at(1);
        dropOn(column, QStringLiteral("application/x-pixelpin-mark-column"), "0", QPoint(30, 20));
        QCOMPARE(store.current().mark_toolbar_buttons, std::string("pencil,geometry+serial"));

        column = editor->findChildren<QWidget*>(columnName).at(1);
        const QString slotMime = QStringLiteral("application/x-pixelpin-mark-slot");
        auto* firstChip = column->findChild<QWidget*>(QStringLiteral("activeSlot_geometry"));
        QVERIFY(firstChip);
        dropOn(column, slotMime, "pencil", firstChip->mapTo(column, QPoint(firstChip->width() / 2, 2)));
        QCOMPARE(store.current().mark_toolbar_buttons, std::string("pencil+geometry+serial"));

        auto* newColumn = editor->findChild<QWidget*>(QStringLiteral("NewEditItemColumn"));
        dropOn(newColumn, slotMime, "geometry", QPoint(28, 50));
        QCOMPARE(store.current().mark_toolbar_buttons, std::string("pencil+serial,geometry"));

        auto* recycle = editor->findChild<QWidget*>(QStringLiteral("RecycleColumn"));
        dropOn(recycle, slotMime, "serial", QPoint(2, 2));
        QCOMPARE(store.current().mark_toolbar_buttons, std::string("pencil,geometry"));
        auto* recycled = editor->findChild<QWidget*>(QStringLiteral("recycleSlot_serial"));
        QVERIFY(recycled);
        QTest::mouseClick(recycled, Qt::LeftButton);
        QCOMPARE(store.current().mark_toolbar_buttons, std::string("pencil,geometry,serial"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        auto empty = store.current();
        empty.mark_toolbar_buttons.clear();
        QVERIFY(store.save(empty).ok);
        settings.applyExternalSettings(empty);
        QVERIFY(editor->value().isEmpty());
        auto* reset = editor->findChild<QPushButton*>(QStringLiteral("BtnRestore"));
        QVERIFY(reset && reset->isEnabled());
        reset->click();
        QCOMPARE(store.current().mark_toolbar_buttons, std::string(kDefaultMarkToolbarButtons));
        auto* close = editor->findChild<QPushButton*>(QStringLiteral("BtnClose"));
        QVERIFY(close);
        close->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!settings.findChild<MarkToolbarOptionsDialog*>());
    }

    void captureFunctionsEditorAppliesLiveAndPersistsOnSettingsClose() {
        SettingsData fields;
        pixelpin::fakes::FakeSettingsStore store;
        SettingsDialogShell settings(fields, &store);
        settings.show();
        auto* opener = qobject_cast<QPushButton*>(settings.findFieldWidget("capture_function_buttons"));
        QVERIFY(opener);
        opener->click();
        auto* editor = settings.findChild<ToolbarCustomizerDialog*>();
        QVERIFY(editor && editor->isVisible());
        QCOMPARE(editor->windowModality(), Qt::NonModal);
        QVERIFY(!editor->findChild<QPushButton*>(QStringLiteral("cancelCaptureToolbarChanges")));
        opener->click();
        QCOMPARE(settings.findChildren<ToolbarCustomizerDialog*>().size(), 1);

        auto* visibility = editor->rowWidgets().front()->visibilityCombo();
        const int original = visibility->currentIndex();
        QWheelEvent wheel(QPointF(5, 5), QPointF(5, 5), QPoint(), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(visibility, &wheel);
        QCOMPARE(visibility->currentIndex(), original);
        QCOMPARE(store.saveCount(), 0);

        QVERIFY(editor->setActionVisibility(QStringLiteral("translate"), 2));
        const auto edited = editor->serializedValue().toStdString();
        QVERIFY(edited != fields.capture_function_buttons);
        QCOMPARE(store.current().capture_function_buttons, edited);
        QCOMPARE(store.saveCount(), 0);
        editor->doneButton()->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!settings.findChild<ToolbarCustomizerDialog*>());
        QCOMPARE(store.saveCount(), 0);
        QVERIFY(settings.close());
        QCOMPARE(store.saveCount(), 1);
        QCOMPARE(store.current().capture_function_buttons, edited);
    }
};

}  // namespace

QTEST_MAIN(MarkToolbarTest)
#include "test_ui_mark_toolbar.moc"
