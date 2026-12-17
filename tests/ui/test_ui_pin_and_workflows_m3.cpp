#include <algorithm>
#include <cstring>

#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QTextCursor>
#include <QWheelEvent>
#include <QtTest>

#include "swooframe/fakes/fake_annotation_engine.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/workflows/history_center_dialog.hpp"
#include "ui/workflows/ocr_split_window.hpp"

Q_DECLARE_METATYPE(swooframe::contracts::PinArchiveItem)

namespace {

QImage makeAsymmetricTestImage(int w, int h) {
    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            img.setPixelColor(x, y, QColor((x * 7) % 255, (y * 11) % 255, 160, 255));
        }
    }
    img.setPixelColor(2, 2, QColor(255, 0, 0, 255));
    return img;
}

swooframe::contracts::ImageBuffer makeTestBuffer(int w, int h) {
    const QImage img = makeAsymmetricTestImage(w, h);
    swooframe::contracts::ImageBuffer buf(w, h);
    for (int y = 0; y < h; ++y) {
        std::memcpy(buf.rowPtr(y), img.constScanLine(y), static_cast<std::size_t>(w) * 4);
    }
    return buf;
}

swooframe::contracts::OcrResult selectFirstWordFixture(swooframe::contracts::OcrResult result) {
    for (auto& line : result.lines) {
        const auto split = line.text.find(' ');
        if (split == std::string::npos) continue;
        const auto& b = line.bounds;
        const int width = b.width * int(split) / int(line.text.size());
        line.words = {{line.text.substr(0, split), {b.x, b.y, width, b.height}},
                      {line.text.substr(split + 1), {b.x + width, b.y, b.width - width, b.height}}};
    }
    return result;
}

}  // namespace

class PinAndWorkflowsM3SuiteTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        qRegisterMetaType<swooframe::contracts::PinArchiveItem>();
    }

    void testPinViewportZoomOpacityRotateFlipAndClickThrough() {
        swooframe::contracts::SettingsData cfg{};
        cfg.pin_through_opacity = 50;
        cfg.pin_through_toolbar = true;

        swooframe::ui::PinWindow pin(makeAsymmetricTestImage(240, 160), cfg);
        pin.show();
        QVERIFY(!pin.grab().isNull());
        QCOMPARE(pin.transformedImage().size(), QSize(240, 160));
        QCOMPARE(pin.pinOpacityPercent(), 100);

        // Wheel zoom up & Ctrl+Wheel opacity step down
        QWheelEvent zoomEv(QPointF(80, 60), pin.mapToGlobal(QPointF(80, 60)), QPoint(), QPoint(0, 120),
                           Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&pin, &zoomEv);
        QVERIFY(pin.zoom() > 1.05);

        QWheelEvent opEv(QPointF(80, 60), pin.mapToGlobal(QPointF(80, 60)), QPoint(), QPoint(0, -120),
                         Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&pin, &opEv);
        QCOMPARE(pin.pinOpacityPercent(), 95);

        // Rotate 90° clockwise swaps dimensions (240x160 -> 160x240), horizontal & vertical flips
        pin.rotateBy90(true);
        QCOMPARE(pin.rotationDegrees(), 90);
        QCOMPARE(pin.transformedImage().size(), QSize(160, 240));
        pin.toggleFlipHorizontal();
        QVERIFY(pin.isFlippedHorizontal());
        pin.toggleFlipVertical();
        QVERIFY(pin.isFlippedVertical());

        pin.resetViewportTransform();
        QCOMPARE(pin.rotationDegrees(), 0);
        QCOMPARE(pin.zoom(), 1.0);
        QCOMPARE(pin.pinOpacityPercent(), 100);
        QVERIFY(!pin.isFlippedHorizontal());

        // Click-through clamps opacity to 50%, opens PinPenetrationBar, and exit button restores 100%
        pin.setClickThrough(true);
        QVERIFY(pin.isClickThrough());
        QCOMPARE(pin.pinOpacityPercent(), 50);
        QVERIFY(pin.penetrationBar() != nullptr);
        QVERIFY(pin.penetrationBar()->isVisible());

        pin.penetrationBar()->opacitySlider()->setValue(35);
        QCOMPARE(pin.pinOpacityPercent(), 35);
        pin.penetrationBar()->exitButton()->click();
        QVERIFY(!pin.isClickThrough());
        QCOMPARE(pin.pinOpacityPercent(), 100);

        // Lock blocks arrow-key movement; unlock allows it
        const QPoint lockedStart = pin.pos();
        pin.setLocked(true);
        QKeyEvent moveLeft(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
        QCoreApplication::sendEvent(&pin, &moveLeft);
        QCOMPARE(pin.pos(), lockedStart);
        pin.setLocked(false);
        QCoreApplication::sendEvent(&pin, &moveLeft);
        QCOMPARE(pin.pos(), QPoint(lockedStart.x() - 1, lockedStart.y()));

        // Context menu exposes full Swooframe actions
        QMenu* menu = pin.buildContextMenu();
        QVERIFY(menu != nullptr);
        QVERIFY(menu->actions().size() >= 10);
        delete menu;
    }

    void testPinMouseBindingsUseConfiguredGesturesAndAnchors() {
        swooframe::contracts::SettingsData cfg{};
        cfg.pin_mouse_scale = Qt::ShiftModifier | 0x40;
        cfg.pin_mouse_scale_fine = Qt::AltModifier | 0x40;
        cfg.pin_mouse_opacity = Qt::ControlModifier | 0x40;
        cfg.pin_mouse_copy = Qt::ShiftModifier | 0x400;
        cfg.pin_mouse_close = 0x800;
        cfg.pin_lock_type = 2;
        cfg.pin_confirmation_flags = 0;
        cfg.pin_wheel_scale_mode = 3;

        swooframe::ui::PinWindow pin(makeAsymmetricTestImage(240, 160), cfg);
        pin.show();
        const QPoint position = pin.contentRect().center();
        const QPoint originalTopLeft = pin.geometry().topLeft();
        const auto wheel = [&](Qt::KeyboardModifiers modifiers, int delta) {
            QWheelEvent event(position, pin.mapToGlobal(position), {}, QPoint(0, delta),
                              Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(&pin, &event);
        };
        wheel(Qt::NoModifier, 120);
        QCOMPARE(pin.zoom(), 1.0);
        wheel(Qt::ShiftModifier, 240);
        wheel(Qt::AltModifier, -120);
        const double zoom = 1.0 + (2 * cfg.pin_wheel_step - cfg.pin_wheel_fine_step) / 100.0;
        QVERIFY(qAbs(pin.zoom() - zoom) < 1e-6);
        QCOMPARE(pin.geometry().topLeft(), originalTopLeft);
        wheel(Qt::ControlModifier, -120);
        QCOMPARE(pin.pinOpacityPercent(), 100 - cfg.pin_wheel_opacity_step);

        pin.rotateBy90();
        QTest::mouseClick(&pin, Qt::MiddleButton, Qt::NoModifier, position);
        QCOMPARE(pin.zoom(), 1.0);
        QCOMPARE(pin.pinOpacityPercent(), 100);
        QCOMPARE(pin.rotationDegrees(), 90);
        QTest::mouseClick(&pin, Qt::MiddleButton, Qt::NoModifier, position);
        QVERIFY(qAbs(pin.zoom() - zoom) < 1e-6);
        QCOMPARE(pin.pinOpacityPercent(), 100 - cfg.pin_wheel_opacity_step);

        QSignalSpy copied(&pin, &swooframe::ui::PinWindow::imageCopied);
        QTest::mouseClick(&pin, Qt::BackButton, Qt::NoModifier, position);
        QCOMPARE(copied.size(), 0);
        QTest::mouseClick(&pin, Qt::BackButton, Qt::ShiftModifier, position);
        QCOMPARE(copied.size(), 1);

        QTest::mouseDClick(&pin, Qt::LeftButton, Qt::NoModifier, position);
        QVERIFY(!pin.isClosed());
        pin.setLocked(true);
        QTest::mouseDClick(&pin, Qt::BackButton, Qt::NoModifier, position);
        QVERIFY(!pin.isClosed());
        pin.setLocked(false);
        QTest::mouseDClick(&pin, Qt::BackButton, Qt::NoModifier, position);
        QVERIFY(pin.isClosed());
    }

    void testPinInlineMarkupThumbnailCollapseAndLiveWindowMirror() {
        swooframe::fakes::FakeAnnotationEngine fakeAnnot;
        swooframe::contracts::SettingsData cfg{};
        cfg.pin_hide_original_window = true;

        swooframe::ui::PinWindow pin(makeAsymmetricTestImage(220, 150), cfg);
        pin.bindServices(nullptr, &fakeAnnot, nullptr, nullptr);
        pin.show();

        // Zoom pin to 1.5x, open markup bar, and draw a rectangle in zoomed local coordinates
        pin.setZoom(1.5);
        pin.setMarkupToolbarVisible(true);
        QVERIFY(pin.isMarkupToolbarVisible());
        pin.markup().canvas().setActiveToolSlot(QStringLiteral("geometry"));

        const QPoint p1 = pin.mapSourceToLocal(QPointF(20.0, 20.0)).toPoint();
        const QPoint p2 = pin.mapSourceToLocal(QPointF(100.0, 80.0)).toPoint();
        QTest::mousePress(&pin, Qt::LeftButton, Qt::NoModifier, p1);
        QTest::mouseMove(&pin, p2);
        QTest::mouseRelease(&pin, Qt::LeftButton, Qt::NoModifier, p2);

        QCOMPARE(fakeAnnot.primitives().size(), std::size_t(1));
        QVERIFY(std::abs(fakeAnnot.primitives()[0].bounds.x - 20) <= 2);
        QVERIFY(std::abs(fakeAnnot.primitives()[0].bounds.width - 81) <= 3);

        // Exported image composites markup while forceOriginal returns unannotated image
        const QImage annotatedExport = pin.exportImage(false);
        const QImage cleanExport = pin.exportImage(true);
        QCOMPARE(annotatedExport.size(), QSize(220, 150));
        QVERIFY(annotatedExport != cleanExport);
        auto* pinMenu = pin.buildContextMenu();
        const auto menuActions = pinMenu->actions();
        const auto hide = std::ranges::find_if(menuActions, [](const auto* action) {
            return action->text() == QStringLiteral("隐藏标注");
        });
        QVERIFY(hide != menuActions.end());
        (*hide)->trigger();
        QCOMPARE(pin.exportImage(false), cleanExport);
        QTest::keyClick(&pin, Qt::Key_6, Qt::ShiftModifier);
        QVERIFY(!pin.markup().annotationsHidden());
        QCOMPARE(pin.markup().canvas().uiStyle().pencilKind, swooframe::contracts::AnnotationKind::Highlighter);
        delete pinMenu;

        // Collapse to thumbnail tag (60x60 content) and expand back to 1.5x zoom
        pin.setThumbnailCollapsed(true);
        QVERIFY(pin.isThumbnailCollapsed());
        QCOMPARE(pin.contentRect().size(), QSize(60, 60));
        pin.setThumbnailCollapsed(false);
        QVERIFY(!pin.isThumbnailCollapsed());
        QCOMPARE(pin.zoom(), 1.5);

        // Dynamic live window mirror refreshes frames & hides/restores original window
        bool originalWindowVisible = true;
        int tickSeed = 10;
        swooframe::ui::PinLiveWindowMirror mirror(&pin, [&tickSeed]() {
            swooframe::contracts::ImageBuffer frame(180, 110);
            tickSeed += 40;
            for (int y = 0; y < 110; ++y) {
                uint8_t* row = frame.rowPtr(y);
                for (int x = 0; x < 180; ++x) {
                    row[x * 4 + 0] = static_cast<uint8_t>(tickSeed % 255);
                    row[x * 4 + 1] = 120;
                    row[x * 4 + 2] = 200;
                    row[x * 4 + 3] = 255;
                }
            }
            return frame;
        });
        mirror.setOriginalWindowHook([&originalWindowVisible](bool vis) { originalWindowVisible = vis; }, true);
        QVERIFY(mirror.start(25));
        QVERIFY(pin.isLiveWindowPin());
        QVERIFY(!originalWindowVisible);
        QVERIFY(mirror.captureTick());
        QVERIFY(mirror.frameCount() >= 2);
        QCOMPARE(pin.transformedImage().size(), QSize(180, 110));

        QVERIFY(mirror.freezeToStaticImage());
        QVERIFY(!pin.isLiveWindowPin());
        QVERIFY(originalWindowVisible);
    }

    void testPinDirectOcrTextDragSelectionAndQrBadge() {
        swooframe::fakes::FakeOcrEngine fakeOcr;
        fakeOcr.setCannedText("Swooframe Direct", "https://swooframe.local/doc");
        fakeOcr.setCannedQrPayload("https://swooframe.local/qr-pin");

        swooframe::contracts::SettingsData cfg{};
        cfg.pin_default_text_selectable = true;

        swooframe::ui::PinWindow pin(makeAsymmetricTestImage(260, 160), cfg);
        pin.bindServices(&fakeOcr, nullptr, nullptr, nullptr);
        pin.show();
        pin.ocrLayer().setOcrResult(selectFirstWordFixture(pin.ocrLayer().rawResult()));

        QVERIFY(pin.isOcrLayerActive());
        QVERIFY(pin.ocrLayer().cells().size() >= 15);

        // Drag directly across the first 8 characters ("Swooframe") on the PinWindow surface
        const QPoint startLocal = pin.mapSourceToLocal(pin.ocrLayer().cells()[0].sourceBounds.center()).toPoint();
        const QPoint endLocal = pin.mapSourceToLocal(pin.ocrLayer().cells()[7].sourceBounds.center()).toPoint();
        QTest::mousePress(&pin, Qt::LeftButton, Qt::NoModifier, startLocal);
        QTest::mouseMove(&pin, endLocal);
        QTest::mouseRelease(&pin, Qt::LeftButton, Qt::NoModifier, endLocal);

        QVERIFY(pin.ocrLayer().hasSelection());
        QCOMPARE(pin.ocrLayer().selectedText(), QStringLiteral("Swooframe"));

        QSignalSpy copySpy(&pin, &swooframe::ui::PinWindow::textCopied);
        QKeyEvent ctrlC(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
        QCoreApplication::sendEvent(&pin, &ctrlC);
        QCOMPARE(copySpy.count(), 1);
        QCOMPARE(copySpy.first().at(0).toString(), QStringLiteral("Swooframe"));

        // Click QR code floating badge ("码")
        const auto badges = pin.ocrLayer().computeReferenceBadges(
            QRectF(pin.contentRect()), pin.visibleSourceRect(), true, false);
        QVERIFY(!badges.empty());
        QSignalSpy qrSpy(&pin, &swooframe::ui::PinWindow::qrReferenceClicked);
        QTest::mouseClick(&pin, Qt::LeftButton, Qt::NoModifier, badges.front().widgetBadgeRect.center().toPoint());
        QCOMPARE(qrSpy.count(), 1);
        QCOMPARE(qrSpy.first().at(0).toString(), QStringLiteral("https://swooframe.local/qr-pin"));
        QVERIFY(qrSpy.first().at(1).toBool());
    }

    void testOcrSplitWindowBidirectionalHighlightFindAndParagraphToggle() {
        swooframe::fakes::FakeOcrEngine fakeOcr;
        fakeOcr.setCannedText("Alpha Beta", "Gamma Alpha");
        fakeOcr.setCannedQrPayload("https://swooframe.local/split-qr");

        swooframe::contracts::SettingsData cfg{};
        cfg.ocr_layout = 2;  // Preserve line breaks initially
        cfg.ocr_language = "en-US";

        const auto image = makeTestBuffer(300, 180);
        swooframe::ui::OcrSplitWindow ocrWin(image, cfg, &fakeOcr, selectFirstWordFixture(fakeOcr.recognize(image)));
        ocrWin.show();
        QCOMPARE(ocrWin.languageCombo()->currentData().toString(), QStringLiteral("en-US"));
        QVERIFY(ocrWin.languageCombo()->findData(QStringLiteral("zh-Hans-CN")) >= 0);
        QCOMPARE(ocrWin.languageCombo()->findData(QStringLiteral("ja-JP")), -1);
        QVERIFY(!ocrWin.grab().isNull());
        QCOMPARE(ocrWin.editor()->toPlainText(), QStringLiteral("Alpha Beta\nGamma Alpha"));

        // 1. Left image drag selection -> highlights corresponding span [0, 5) in right editor
        auto* pane = ocrWin.imagePane();
        const QPoint imgStart = pane->mapFromSource(pane->textLayer().cells()[0].sourceBounds.center()).toPoint();
        const QPoint imgEnd = pane->mapFromSource(pane->textLayer().cells()[4].sourceBounds.center()).toPoint();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, imgStart);
        QTest::mouseMove(pane, imgEnd);
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, imgEnd);

        QCOMPARE(pane->selectedText(), QStringLiteral("Alpha"));
        QCOMPARE(ocrWin.linkedEditorHighlightSpan(), std::make_pair(0, 5));

        // 2. Right editor selection ("Gamma", offsets 11..16) -> highlights 5 cells on left image pane
        QTextCursor cur = ocrWin.editor()->textCursor();
        cur.setPosition(11);
        cur.setPosition(16, QTextCursor::KeepAnchor);
        ocrWin.editor()->setTextCursor(cur);
        QCOMPARE(pane->textLayer().highlightIndices().size(), std::size_t(5));

        // 3. Ctrl+F Find bar locates both "Alpha" occurrences and Esc closes find bar
        QKeyEvent ctrlF(QEvent::KeyPress, Qt::Key_F, Qt::ControlModifier);
        QCoreApplication::sendEvent(&ocrWin, &ctrlF);
        QVERIFY(!ocrWin.findBar()->isHidden());
        ocrWin.findInput()->setText(QStringLiteral("Alpha"));
        QCOMPARE(ocrWin.findCountLabel()->text(), QStringLiteral("1/2"));
        QCOMPARE(ocrWin.findMatches(QStringLiteral("Alpha"), false), 2);
        QCOMPARE(ocrWin.findCountLabel()->text(), QStringLiteral("2/2"));

        QKeyEvent escEv(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(&ocrWin, &escEv);
        QVERIFY(ocrWin.findBar()->isHidden());

        // 4. Paragraph merge toggle & space removal
        ocrWin.setParagraphLayoutMode(1);  // Merge lines with space
        QCOMPARE(ocrWin.editor()->toPlainText(), QStringLiteral("Alpha Beta Gamma Alpha"));
        ocrWin.setRemoveSpaces(true);
        QCOMPARE(ocrWin.editor()->toPlainText(), QStringLiteral("AlphaBetaGammaAlpha"));
    }

    void testHistoryCenterPinGroupsArchiveAndRestore() {
        swooframe::fakes::FakePinArchiveStore fakeArchive;
        swooframe::contracts::ImageBuffer frame(100, 80);
        frame.fillRgba(15, 35, 55);
        QVERIFY(fakeArchive.recordScreenshot(frame, {0, 0, 100, 80}, {20, 30, 30, 20}, {}, 100));
        QVERIFY(fakeArchive.recordScreenshot(frame, {-50, -30, 100, 80}, {-40, -20, 50, 40}, {-50, -30}, 100));

        swooframe::ui::HistoryCenterDialog center(&fakeArchive);
        center.show();
        QVERIFY(!center.grab().isNull());

        // Create and activate "design" pin group
        QSignalSpy grpSpy(&center, &swooframe::ui::HistoryCenterDialog::activeGroupChanged);
        QVERIFY(center.createPinGroup(QStringLiteral("design"), QStringLiteral("设计评审组")));
        QVERIFY(center.activatePinGroup(QStringLiteral("design")));
        QCOMPARE(center.activeGroupId(), QStringLiteral("design"));
        QCOMPARE(grpSpy.count(), 1);

        // Closing a PinWindow bound to fakeArchive auto-saves its snapshot into "design" group
        {
            swooframe::ui::PinWindow pin(makeAsymmetricTestImage(190, 130));
            pin.bindServices(nullptr, nullptr, &fakeArchive, nullptr);
            pin.setGroupId(QStringLiteral("design"));
            pin.setPinTitle(QStringLiteral("首页视觉稿 #1"));
            pin.setZoom(1.25);
            pin.show();
            pin.requestClose(false);
        }

        center.refresh();
        QCOMPARE(center.gridWidget()->count(), 1);

        // Search filter & restore archived PinWindow
        center.searchEdit()->setText(QStringLiteral("视觉稿"));
        QCOMPARE(center.gridWidget()->count(), 1);
        center.gridWidget()->setCurrentRow(0);

        QSignalSpy restorePinSpy(&center, &swooframe::ui::HistoryCenterDialog::pinRestoreRequested);
        center.restoreButton()->click();
        QCOMPARE(restorePinSpy.count(), 1);

        const auto restoredItem = restorePinSpy.first().at(0).value<swooframe::contracts::PinArchiveItem>();
        auto restoredPin = swooframe::ui::PinWindow::fromArchiveItem(restoredItem);
        QCOMPARE(restoredPin->pinTitle(), QStringLiteral("首页视觉稿 #1"));
        QCOMPARE(restoredPin->groupId(), QStringLiteral("design"));
        QCOMPARE(restoredPin->transformedImage().size(), QSize(190, 130));

        center.searchEdit()->clear();
        center.kindCombo()->setCurrentIndex(1);
        QCOMPARE(center.gridWidget()->count(), 2);
        center.gridWidget()->setCurrentRow(0);
        QTRY_VERIFY(!center.gridWidget()->currentItem()->icon().isNull());

        QSignalSpy screenshotSpy(&center, &swooframe::ui::HistoryCenterDialog::screenshotPinRequested);
        center.restoreButton()->click();
        QCOMPARE(screenshotSpy.count(), 1);
        const auto screenshot = screenshotSpy.first().at(0).value<swooframe::contracts::ImageBuffer>();
        QCOMPARE(screenshot.width(), 50);
        QCOMPARE(screenshot.height(), 40);
        QCOMPARE(screenshot.data()[0], 15);

        // Default group cannot be deleted; custom group can be deleted
        QVERIFY(!center.deletePinGroup(QStringLiteral("default")));
        QVERIFY(center.deletePinGroup(QStringLiteral("design")));
        QCOMPARE(center.activeGroupId(), QStringLiteral("default"));
    }
};

QTEST_MAIN(PinAndWorkflowsM3SuiteTest)
#include "test_ui_pin_and_workflows_m3.moc"
