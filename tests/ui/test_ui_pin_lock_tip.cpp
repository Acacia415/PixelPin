#include <atomic>
#include <stdexcept>

#include <QAction>
#include <QDialog>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QWheelEvent>
#include <QtTest>

#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/foundation/ocr_worker.hpp"
#include "ui/pin/pin_window.hpp"

using namespace swooframe;

namespace {

class PinTestOcrEngine final : public contracts::IOcrEngine {
public:
    contracts::OcrResult recognize(const contracts::ImageBuffer& image, const contracts::OcrOptions& options,
                                   std::stop_token stopToken) override {
        ++calls;
        if (throws_) throw std::runtime_error("OCR test failure");
        return fake_.recognize(image, options, stopToken);
    }

    std::vector<contracts::QrCodeHit> scanQrCodes(const contracts::ImageBuffer&, std::stop_token) override { return {}; }
    std::vector<contracts::OcrLanguageComponent> languageCatalog() const override { return {}; }
    void releaseIdleResources() override {}

    std::atomic_int calls = 0;
    bool throws_ = false;

private:
    fakes::FakeOcrEngine fake_;
};

void sendMouse(QWidget& widget, QEvent::Type type, QPoint position, Qt::MouseButton button,
               Qt::MouseButtons buttons) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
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

    void topmostFeedbackAndRepeatedTaskbarPrompt() {
        QImage source(240, 160, QImage::Format_RGB32);
        source.fill(Qt::blue);
        contracts::SettingsData config{};
        config.pin_default_topmost = true;
        config.pin_show_lock_tips = false;
        fakes::FakeSettingsStore store;
        QVERIFY(store.save(config, contracts::ShortcutPreferences{{}, R"({"pin.topmost":"F7"})"}).ok);
        ui::PinWindow pin(source, config);
        pin.bindServices(nullptr, nullptr, nullptr, &store);
        pin.show();
        const auto visiblePrompt = []() -> QDialog* {
            for (auto* widget : QApplication::topLevelWidgets()) {
                if (widget->isVisible() && widget->objectName() == QStringLiteral("pinTaskbarPromptDialog")) {
                    return qobject_cast<QDialog*>(widget);
                }
            }
            return nullptr;
        };
        QTest::keyClick(&pin, Qt::Key_F7);
        QVERIFY(!pin.isAlwaysOnTop());
        QVERIFY(!visiblePrompt());
        QVERIFY(!pin.findChild<QWidget*>(QStringLiteral("pinLockTip")));

        pin.setAlwaysOnTop(true, true);
        auto* tip = pin.findChild<QWidget*>(QStringLiteral("pinLockTip"));
        QVERIFY(tip && tip->isVisible());
        QVERIFY(tip->testAttribute(Qt::WA_ShowWithoutActivating));
        auto* text = tip->findChild<QLabel*>();
        QVERIFY(text);
        QCOMPARE(text->text(), QStringLiteral("窗口置顶"));

        pin.setAlwaysOnTop(false, true);
        QPointer<QDialog> first = visiblePrompt();
        QVERIFY(first);
        QVERIFY(!first->parentWidget());
        QVERIFY(tip->isVisible());
        QCOMPARE(text->text(), QStringLiteral("取消窗口置顶"));
        QCOMPARE(tip->pos().y(), pin.globalContentRect().top() + 10);
        pin.hide();
        QVERIFY(first->isVisible());
        pin.show();
        pin.setAlwaysOnTop(true, true);
        QVERIFY(!first || !first->isVisible());
        pin.setAlwaysOnTop(false, true);
        QPointer<QDialog> second = visiblePrompt();
        QVERIFY(second && second != first);
        pin.close();
        QVERIFY(!visiblePrompt());
        QVERIFY(!tip->isVisible());

        auto otherPin = std::make_unique<ui::PinWindow>(source, config);
        otherPin->show();
        otherPin->setAlwaysOnTop(false, true);
        QPointer<QDialog> third = visiblePrompt();
        QVERIFY(third);
        const QSignalSpy finished(third, &QDialog::finished);
        QTest::keyClick(third, Qt::Key_Enter);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().at(0).toInt(), int(QDialog::Accepted));
        otherPin->setAlwaysOnTop(true);
        otherPin->setAlwaysOnTop(false, true);
        QPointer<QDialog> pending = visiblePrompt();
        QVERIFY(pending);
        otherPin.reset();
        QVERIFY(pending.isNull());
    }

    void textSelectionFeedbackAndCachedResults() {
        QImage source(240, 160, QImage::Format_RGB32);
        source.fill(Qt::blue);
        contracts::SettingsData config{};
        config.pin_default_text_selectable = false;
        config.pin_show_lock_tips = false;
        auto engine = std::make_shared<PinTestOcrEngine>();
        ui::OcrWorker worker(engine);
        ui::PinWindow pin(source, config);
        pin.bindServices(engine.get(), nullptr, nullptr, nullptr, false, {}, &worker);
        pin.show();

        pin.setTextSelectable(true);
        auto* tip = pin.findChild<QWidget*>(QStringLiteral("pinLockTip"));
        QVERIFY(tip && tip->isVisible());
        auto* text = tip->findChild<QLabel*>();
        QVERIFY(text);
        QCOMPARE(text->text(), QStringLiteral("正在识别文字..."));
        pin.setTextSelectable(false);
        QVERIFY(pin.isTextSelectable());
        QTRY_VERIFY(pin.isOcrLayerActive());
        QCOMPARE(engine->calls.load(), 1);

        pin.setTextSelectable(false);
        QVERIFY(!pin.isOcrLayerActive());
        pin.setTextSelectable(true);
        QVERIFY(pin.isOcrLayerActive());
        QCOMPARE(engine->calls.load(), 1);

        pin.setOcrResult({});
        pin.setTextSelectable(false);
        pin.setTextSelectable(true);
        QCOMPARE(text->text(), QStringLiteral("未识别到文字"));
        QVERIFY(tip->isVisible());
        QVERIFY(!pin.isTextSelectable());
        QVERIFY(!pin.isOcrLayerActive());
        QCOMPARE(engine->calls.load(), 1);

        const std::unique_ptr<QMenu> menu(pin.buildContextMenu());
        auto* recognize = [&]() -> QAction* {
            for (auto* action : menu->actions()) {
                if (action->text() == QStringLiteral("识别文字")) return action;
            }
            return nullptr;
        }();
        QVERIFY(recognize);
        recognize->trigger();
        QTRY_VERIFY(pin.isOcrLayerActive());
        QCOMPARE(engine->calls.load(), 2);
    }

    void textSelectionFollowsThumbnailAndClickThroughModes() {
        QImage source(320, 240, QImage::Format_RGB32);
        source.fill(Qt::blue);
        contracts::SettingsData config{};
        config.pin_default_text_selectable = true;
        config.pin_text_selectable_in_thumbnail = false;
        config.ocr_remove_spaces = true;
        fakes::FakeOcrEngine engine;
        ui::PinWindow pin(source, config);
        pin.bindServices(&engine);
        pin.show();
        QVERIFY(pin.isOcrLayerActive());
        pin.ocrLayer().selectAll();
        const auto selection = pin.ocrLayer().selectedText();
        QVERIFY(selection.contains(u' '));

        QSignalSpy copied(&pin, &ui::PinWindow::textCopied);
        pin.setClickThrough(true);
        QVERIFY(pin.windowFlags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(pin.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!pin.isOcrLayerActive());
        QVERIFY(!pin.copySelectedTextToClipboard());
        QVERIFY(copied.isEmpty());
        pin.setClickThrough(false);
        QVERIFY(!pin.windowFlags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(!pin.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(pin.isOcrLayerActive());
        QCOMPARE(pin.ocrLayer().selectedText(), selection);
        QVERIFY(pin.copySelectedTextToClipboard());
        QVERIFY(!copied.first().front().toString().contains(u' '));

        pin.setThumbnailCollapsed(true);
        QVERIFY(!pin.isOcrLayerActive());
        QVERIFY(!pin.ocrLayer().hasSelection());
        config.pin_text_selectable_in_thumbnail = true;
        pin.applySettings(config);
        QVERIFY(pin.isOcrLayerActive());
        pin.ocrLayer().selectAll();
        QVERIFY(pin.ocrLayer().hasSelection());
        config.pin_text_selectable_in_thumbnail = false;
        pin.applySettings(config);
        QVERIFY(!pin.isOcrLayerActive());
        QVERIFY(!pin.ocrLayer().hasSelection());
        pin.setThumbnailCollapsed(false);
        QVERIFY(pin.isOcrLayerActive());
        QVERIFY(!pin.ocrLayer().hasSelection());
    }

    void workerReportsAnExceptionAsFailure() {
        auto engine = std::make_shared<PinTestOcrEngine>();
        engine->throws_ = true;
        ui::OcrWorker worker(engine);
        std::optional<contracts::OcrResult> received;
        const auto request = worker.submit(*this, contracts::ImageBuffer(4, 4), {},
            [&](contracts::OcrResult result) { received = std::move(result); });
        QVERIFY(request);
        QTRY_VERIFY(received.has_value());
        QVERIFY(!received->ok);
        QCOMPARE(received->errorMessage, std::string("OCR test failure"));
    }

    void penetrationControlsAnchorDragAndRestoreOpacity() {
        const QRect screen(0, 0, 800, 600);
        const QSize barSize(280, 34);
        QCOMPARE(ui::placePenetrationBar({200, 100, 300, 200}, barSize, screen), QPoint(200, 62));
        QCOMPARE(ui::placePenetrationBar({200, 10, 300, 200}, barSize, screen), QPoint(200, 214));
        QCOMPARE(ui::placePenetrationBar({550, 10, 300, 590}, barSize, screen), QPoint(520, 0));

        QImage source(240, 160, QImage::Format_RGB32);
        source.fill(Qt::blue);
        contracts::SettingsData config{};
        config.pin_through_toolbar = true;
        config.pin_through_opacity = 50;
        ui::PinWindow pin(source, config);
        pin.show();
        const QRect available = pin.screen()->availableGeometry();
        pin.move(available.topLeft() + QPoint(140, 170));
        pin.setPinOpacityPercent(80, false);
        pin.setClickThrough(true);
        auto* bar = pin.penetrationBar();
        QVERIFY(bar && bar->isVisible());
        QVERIFY(bar->testAttribute(Qt::WA_ShowWithoutActivating));
        QCOMPARE(bar->opacitySlider()->value(), 50);
        QCOMPARE(bar->exitButton()->text(), QStringLiteral("退出鼠标穿透"));
        QCOMPARE(bar->pos(), ui::placePenetrationBar(pin.globalContentRect(), bar->size(), available));

        auto* handle = bar->findChild<QWidget*>(QStringLiteral("penetrationDragHandle"));
        QVERIFY(handle);
        QCOMPARE(handle->size(), QSize(56, 24));
        const QPoint start = pin.pos();
        const QPoint delta(19, 12);
        const QPoint origin(6, 6);
        sendMouse(*handle, QEvent::MouseButtonPress, origin, Qt::LeftButton, Qt::LeftButton);
        sendMouse(*handle, QEvent::MouseMove, origin + delta, Qt::NoButton, Qt::LeftButton);
        sendMouse(*handle, QEvent::MouseButtonRelease, origin, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(pin.pos(), start + delta);
        QCOMPARE(bar->pos(), ui::placePenetrationBar(pin.globalContentRect(), bar->size(), available));
        bar->opacitySlider()->setValue(35);
        QCOMPARE(pin.pinOpacityPercent(), 35);
        bar->exitButton()->click();
        QVERIFY(!bar->isVisible());
        QVERIFY(!pin.isClickThrough());
        QCOMPARE(pin.pinOpacityPercent(), 80);
    }
};

QTEST_MAIN(PinLockTipTest)
#include "test_ui_pin_lock_tip.moc"
