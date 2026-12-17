#include <QAbstractItemView>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QWheelEvent>
#include <QtTest>

#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/settings/settings_widgets.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"
#include "ui/toolbar/mark_toolbar_options.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"

namespace {

using namespace swooframe::contracts;
using namespace swooframe::ui;
using swooframe::fakes::FakeCaptureBackend;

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
    void numberWheelScrollsPageAndOnlyTypingOrButtonsEdit() {
        SettingsDialogShell dialog({});
        dialog.setCurrentPageIndex(2);
        dialog.show();
        auto* spin = dialog.fieldControl<QSpinBox>("magnifier_power");
        QVERIFY(spin);
        auto* pages = dialog.findChild<QStackedWidget*>(QStringLiteral("settingsPagesStack"));
        auto* area = qobject_cast<QScrollArea*>(pages->currentWidget());
        QVERIFY(area && area->isAncestorOf(spin));
        QCoreApplication::processEvents();
        auto* scroll = area->verticalScrollBar();
        QVERIFY(scroll->maximum() > 0);
        spin->setFocus();
        spin->setValue(11);
        for (auto* number : pages->findChildren<QSpinBox*>()) {
            const int before = number->value();
            for (auto* receiver : {static_cast<QWidget*>(number), static_cast<QWidget*>(number->findChild<QLineEdit*>())}) {
                QVERIFY(receiver);
                scroll->setValue(0);
                QWheelEvent wheel(QPointF(5, 5), receiver->mapToGlobal(QPoint(5, 5)), QPoint(), QPoint(0, -120),
                                  Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(receiver, &wheel);
                QCOMPARE(number->value(), before);
                if (number == spin) QVERIFY(scroll->value() > 0);
            }
        }
        QTest::keyClick(spin, Qt::Key_Down);
        QCOMPARE(spin->value(), 11);
        spin->selectAll();
        QTest::keyClicks(spin, "13");
        QCOMPARE(spin->value(), 13);
        QTest::mouseClick(spin, Qt::LeftButton, Qt::NoModifier, QPoint(spin->width()-9, 6));
        QCOMPARE(spin->value(), 14);
        QTest::mouseClick(spin, Qt::LeftButton, Qt::NoModifier, QPoint(spin->width()-9, spin->height()-6));
        QCOMPARE(spin->value(), 13);
    }

    void multipleChoicesKeepAllLabelsWhenNarrow() {
        SettingsFlagsCombo combo({{QStringLiteral("截图"), 1}, {QStringLiteral("复制选定文本"), 2},
                                  {QStringLiteral("复制所有文本"), 4}, {QStringLiteral("附加选项"), 8}}, 15);
        combo.setFixedWidth(159);
        combo.show();
        QCoreApplication::processEvents();
        QCOMPARE(combo.accessibleDescription(), QStringLiteral("截图;复制选定文本;复制所有文本;附加选项"));
        QVERIFY(combo.height() >= combo.fontMetrics().height() * 2);
        QCOMPARE(combo.value(), 15);
        combo.setValue(1);
        QCOMPARE(combo.accessibleDescription(), QStringLiteral("截图"));
        QCOMPARE(combo.value(), 1);
        combo.showPopup();
        // Windows animates the opening popup before showing its list.
        QTRY_VERIFY(combo.view()->isVisible());
        const auto checks = combo.view()->findChildren<QCheckBox*>();
        QCOMPARE(checks.size(), 4);
        const auto selected = std::find_if(checks.cbegin(), checks.cend(), [](auto* item) {
            return item->text() == QStringLiteral("复制选定文本");
        });
        QVERIFY(selected != checks.cend());
        QTest::mouseClick(*selected, Qt::LeftButton, Qt::NoModifier, QPoint(8, (*selected)->height()/2));
        QCOMPARE(combo.value(), 3);
        QCOMPARE(combo.accessibleDescription(), QStringLiteral("截图;复制选定文本"));
        QTest::keyClick(combo.view(), Qt::Key_Escape);
        QTRY_VERIFY(!combo.view()->isVisible());
    }

    void textFontListHasNoBlankRowsAndFitsLongNames() {
        AnnotationSubBar bar;
        ToolbarUiStyle style;
        style.coreStyle.fontFamily = "   ";
        bar.syncState(QStringLiteral("text"), style);
        auto* combo = bar.findChild<QComboBox*>(QStringLiteral("textAnnotationFontCombo"));
        QVERIFY(combo);
        const int count = combo->count();
        style.coreStyle.fontFamily = QStringLiteral("\u200b").toStdString();
        bar.syncState(QStringLiteral("text"), style);
        QCOMPARE(combo->count(), count);
        for (int i = 0; i < combo->count(); ++i) {
            QVERIFY(!combo->itemText(i).trimmed().isEmpty());
            QCOMPARE(combo->itemData(i, Qt::ToolTipRole).toString(), combo->itemText(i));
        }
        style.coreStyle.fontFamily = "A fixture with a particularly long installed font family name";
        bar.syncState(QStringLiteral("text"), style);
        bar.setIconScale(1.0);
        bar.show();
        combo->showPopup();
        QTRY_VERIFY(combo->view()->isVisible());
        QCOMPARE(combo->currentText().toStdString(), style.coreStyle.fontFamily);
        QVERIFY(combo->toolTip().contains(combo->currentText()));
        const auto* view = combo->view();
        QVERIFY(view->viewport()->width() >= view->fontMetrics().horizontalAdvance(combo->currentText()));
        combo->hidePopup();
    }

    void moreActionsUseTheSameTransparentButtonAsTheMainRow() {
        CaptureSecondaryBar bar;
        CaptureActionButton button(QStringLiteral("copy"), QStringLiteral("Copy"), {}, &bar);
        bar.setButtons({&button});
        QVERIFY(!button.isInMainBar());
        auto render = [&] {
            QImage image(button.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            button.render(&image, {}, {}, QWidget::DrawChildren);
            return image;
        };
        const auto more = render();
        button.setInMainBar(true);
        QCOMPARE(more, render());
        QCOMPARE(more.pixelColor(6, 6).alpha(), 0);
    }

    void glassSettingsKeepTheControlsTranslucentAndSolidModeSelectable() {
        SettingsData settings;
        settings.glass_effect = "liquid";
        SettingsDialogShell dialog(settings);
        auto* pages = dialog.findChild<QStackedWidget*>(QStringLiteral("settingsPagesStack"));
        QVERIFY(pages && pages->currentWidget());
        const QString frostedQss = pages->currentWidget()->styleSheet();
        QVERIFY(frostedQss.contains(QStringLiteral("qlineargradient")));
        QVERIFY(frostedQss.contains(QStringLiteral("QComboBox")));
        QVERIFY(frostedQss.contains(QStringLiteral("QPushButton")));
        QVERIFY(pages->styleSheet().isEmpty());
        settings.glass_effect = "solid";
        dialog.applyExternalSettings(settings);
        QVERIFY(!pages->currentWidget()->styleSheet().contains(QStringLiteral("qlineargradient")));
        QVERIFY(pages->styleSheet().isEmpty());
    }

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
        auto* manual = sub->findChild<QSlider*>(QStringLiteral("manualMosaicStrength"));
        QVERIFY(automatic && mode && strength && manual);
        QVERIFY(mode->isHidden() && strength->isHidden());
        QVERIFY(manual->isVisible());
        QCOMPARE(manual->minimum(), 2);
        QCOMPARE(manual->maximum(), 28);
        QCOMPARE(manual->value(), 5);
        manual->setValue(17);
        QCOMPARE(sub->uiStyle().coreStyle.effectStrength, 17);
        QCOMPARE(sub->uiStyle().autoMosaic, initial.autoMosaic);
        auto* blur = sub->findChild<SubPillButton*>(QStringLiteral("manualBlurButton"));
        auto* pixelate = sub->findChild<SubPillButton*>(QStringLiteral("manualPixelateButton"));
        auto* tiles = sub->findChild<SubPillButton*>(QStringLiteral("manualIndependentTilesButton"));
        QVERIFY(blur && pixelate && tiles);
        QVERIFY(tiles->isVisible());
        tiles->click();
        QCOMPARE(manual->value(), 12);
        QCOMPARE(manual->minimum(), 2);
        QCOMPARE(manual->maximum(), 28);
        manual->setValue(21);
        QCOMPARE(sub->uiStyle().manualTileSize, 21);
        QCOMPARE(sub->uiStyle().manualPixelateStrength, 17);
        QCOMPARE(sub->uiStyle().autoMosaic, initial.autoMosaic);
        blur->click();
        QCOMPARE(manual->minimum(), 3);
        QCOMPARE(manual->maximum(), 50);
        QCOMPARE(manual->value(), 10);
        manual->setValue(36);
        tiles->click();
        QCOMPARE(manual->value(), 21);
        pixelate->click();
        QCOMPARE(manual->value(), 17);
        blur->click();
        QCOMPARE(manual->value(), 36);
        pixelate->click();

        automatic->click();
        QVERIFY(tiles->isHidden());
        QVERIFY(manual->isHidden());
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
        swooframe::fakes::FakeSettingsStore store;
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
        dropOn(column, QStringLiteral("application/x-swooframe-mark-column"), "0", QPoint(30, 20));
        QCOMPARE(store.current().mark_toolbar_buttons, std::string("pencil,geometry+serial"));

        column = editor->findChildren<QWidget*>(columnName).at(1);
        const QString slotMime = QStringLiteral("application/x-swooframe-mark-slot");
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
        swooframe::fakes::FakeSettingsStore store;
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
