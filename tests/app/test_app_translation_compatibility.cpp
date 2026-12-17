#include <atomic>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSemaphore>
#include <QTextBrowser>
#include <QtTest>

#include "app_controller.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/workflows/translation_window.hpp"

using namespace swooframe;

namespace {

template<class Window>
Window* firstTopLevelWindow() {
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = qobject_cast<Window*>(widget)) return window;
    }
    return nullptr;
}

class PictureTranslator final : public contracts::ITranslatorService {
public:
    contracts::TranslationOutcome translate(const contracts::TranslateRequest& request, StreamCallback stream,
                                            std::stop_token) override {
        auto image = std::make_shared<contracts::ImageBuffer>(request.image.width(), request.image.height());
        image->fillRgba(171, 205, 239);
        contracts::TranslationOutcome result;
        result.renderedImage = std::move(image);
        if (request.provider == contracts::TranslateProviderKind::BaiduImage) {
            result.blocks.push_back({0, {0, 0, 100, 40}, "Menu", "菜单", true});
            result.fullTranslatedText = "菜单";
            if (stream) stream(result.blocks.front());
        }
        return result;
    }
    contracts::ConnectivityReport verifyConnectivity(const contracts::TranslateRequest&, std::stop_token) override {
        return {};
    }
    void clearCache() override {}
};

}  // namespace

class AppTranslationCompatibilityTest final : public QObject {
    Q_OBJECT

private slots:
    void cloudPicturePreservesTheSourceAndSupportsImageOnlyReplies_data() {
        QTest::addColumn<QString>("provider");
        QTest::addColumn<bool>("windowMode");
        QTest::newRow("baidu-pin") << QStringLiteral("baidu") << false;
        QTest::newRow("baidu-window") << QStringLiteral("baidu") << true;
        QTest::newRow("youdao-image-only-pin") << QStringLiteral("youdao") << false;
        QTest::newRow("youdao-image-only-window") << QStringLiteral("youdao") << true;
    }

    void cloudPicturePreservesTheSourceAndSupportsImageOnlyReplies() {
        QFETCH(QString, provider);
        QFETCH(bool, windowMode);
        auto services = app::ServiceRegistry::createDefault(true);
        services.translator = std::make_unique<PictureTranslator>();
        app::AppController controller(std::move(services));
        auto settings = controller.currentSettings();
        settings.translate_mode = windowMode ? 1 : 2;
        settings.translate_provider = provider.toStdString();
        settings.translate_display_mode = "overlay";
        settings.pin_export_original = false;
        controller.applyUpdatedSettings(settings);

        auto* capture = controller.startCaptureSession(QStringLiteral("translate"), false);
        QVERIFY(capture);
        capture->setSelection(contracts::PixelRect{50, 45, 240, 160});
        const auto source = capture->cleanSelectionImage().copy();
        QVERIFY(!source.isNull());
        const QColor expected("#abcdef");
        if (windowMode) {
            QTRY_VERIFY(firstTopLevelWindow<ui::TranslationWindow>());
            auto* window = firstTopLevelWindow<ui::TranslationWindow>();
            auto* preview = window->findChild<QLabel*>(QStringLiteral("translationImage"));
            QVERIFY(preview);
            QTRY_COMPARE(preview->pixmap().toImage().pixelColor(0, 0), expected);
            QComboBox* mode = nullptr;
            for (auto* combo : window->findChildren<QComboBox*>()) {
                if (combo->findData(QStringLiteral("bilingual")) >= 0) mode = combo;
            }
            QVERIFY(mode);
            mode->setCurrentIndex(mode->findData(QStringLiteral("bilingual")));
            auto* text = window->findChild<QTextBrowser*>(QStringLiteral("bilingualTranslation"));
            QVERIFY(text);
            if (provider == QStringLiteral("baidu")) {
                QVERIFY(text->toPlainText().contains(QStringLiteral("菜单")));
                QVERIFY(text->toPlainText().contains(QStringLiteral("Menu")));
            } else {
                QVERIFY(text->toPlainText().isEmpty());
            }
            mode->setCurrentIndex(mode->findData(QStringLiteral("overlay")));
            QAbstractButton* pinButton = nullptr;
            for (auto* button : window->findChildren<QAbstractButton*>()) {
                if (button->accessibleName() == QStringLiteral("转为桌面贴图")) pinButton = button;
            }
            QVERIFY(pinButton && pinButton->isEnabled());
            pinButton->click();
        }
        QTRY_COMPARE(controller.openPinCount(), std::size_t(1));
        auto* pin = firstTopLevelWindow<ui::PinWindow>();
        QVERIFY(pin);
        QTRY_COMPARE(pin->exportImage(false).pixelColor(0, 0), expected);
        QCOMPARE(pin->exportImage(false).pixelColor(239, 159), expected);
        QCOMPARE(pin->exportImage(false).size(), source.size());
        if (!windowMode) QCOMPARE(pin->exportImage(true).convertToFormat(QImage::Format_RGBA8888), source);
    }

    void captureToolbarUsesTheLegacyTextWindowAndDisplayOptions() {
        app::AppController controller(app::ServiceRegistry::createDefault(true));
        controller.setInteractiveUiEnabled(true);
        auto settings = controller.currentSettings();
        settings.translate_mode = 1;
        settings.translate_provider = "local";
        settings.translate_target_lang = "en";
        settings.translate_display_mode = "bilingual";
        settings.translate_topmost = false;
        settings.ai_use_vision = true;
        controller.applyUpdatedSettings(settings);
        auto* capture = controller.startCaptureSession({}, false);
        QVERIFY(capture);
        capture->setSelection(contracts::PixelRect{40, 32, 240, 160});
        capture->dispatchToolbarAction(QStringLiteral("translate"));
        QVERIFY(!capture->isActive());

        QPointer window(firstTopLevelWindow<ui::TranslationWindow>());
        QVERIFY(window);
        QVERIFY(window->isVisible());
        QVERIFY(!(window->windowFlags() & Qt::WindowStaysOnTopHint));
        QCOMPARE(controller.openPinCount(), std::size_t(0));
        auto* bilingual = window->findChild<QTextBrowser*>(QStringLiteral("bilingualTranslation"));
        QVERIFY(bilingual);
        QTRY_VERIFY(bilingual->isVisible() && bilingual->toPlainText().contains(QStringLiteral("[en]")));

        QComboBox* mode = nullptr;
        for (auto* combo : window->findChildren<QComboBox*>()) {
            if (combo->findData(QStringLiteral("bilingual")) >= 0) mode = combo;
        }
        QVERIFY(mode);
        mode->setCurrentIndex(mode->findData(QStringLiteral("overlay")));
        QVERIFY(!bilingual->isVisible());

        settings.translate_topmost = true;
        controller.applyUpdatedSettings(settings);
        QVERIFY(window->windowFlags() & Qt::WindowStaysOnTopHint);
        window->startTranslation();
        QTRY_VERIFY(bilingual->isVisible() && bilingual->toPlainText().contains(QStringLiteral("[en]")));
        QAbstractButton* pinButton = nullptr;
        for (auto* button : window->findChildren<QAbstractButton*>()) {
            if (button->accessibleName() == QStringLiteral("转为桌面贴图")) pinButton = button;
        }
        QVERIFY(pinButton && pinButton->isEnabled());
        pinButton->click();
        QCOMPARE(controller.openPinCount(), std::size_t(1));
        const auto* result = firstTopLevelWindow<ui::PinWindow>();
        QVERIFY(result);
        QVERIFY(result->exportImage(true).width() > 960);

        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!window);
    }

    void connectivityProbeUsesTheConfiguredPictureProviderKeys() {
        class ProbeTranslator final : public contracts::ITranslatorService {
        public:
            contracts::TranslateRequest lastRequest;
            std::atomic_bool hold{false};
            QSemaphore started;
            QSemaphore finish;
            contracts::TranslationOutcome translate(const contracts::TranslateRequest&, StreamCallback,
                                                    std::stop_token) override { return {}; }
            contracts::ConnectivityReport verifyConnectivity(const contracts::TranslateRequest& request,
                                                               std::stop_token stop) override {
                lastRequest = request;
                if (hold) {
                    started.release();
                    while (!stop.stop_requested() && !finish.tryAcquire(1, 10)) {}
                }
                return {true, 200, 5, "你好，Swooframe！"};
            }
            void clearCache() override {}
        };
        auto services = app::ServiceRegistry::createDefault(true);
        auto translator = std::make_unique<ProbeTranslator>();
        auto* probe = translator.get();
        services.translator = std::move(translator);
        app::AppController controller(std::move(services));
        auto settings = controller.currentSettings();
        settings.translate_provider = "youdao";
        settings.youdao_app_key = "test-youdao-id";
        settings.youdao_app_secret = "test-youdao-secret";
        settings.baidu_app_id = "test-baidu-id";
        settings.baidu_app_secret = "test-baidu-secret";
        settings.youdao_use_custom_key = false;
        controller.applyUpdatedSettings(settings);
        auto* dialog = controller.openSettingsCenter(0, false);
        QVERIFY(dialog);
        auto* custom = dialog->fieldControl<QCheckBox>("youdao_use_custom_key");
        auto* youdao = dialog->fieldControl<QLineEdit>("youdao_app_key");
        QVERIFY(custom && youdao);
        QVERIFY(!custom->isChecked());
        QTest::keyClick(youdao, Qt::Key_X);
        QVERIFY(custom->isChecked());
        youdao->setText(QStringLiteral("test-youdao-id"));
        QTest::keyClick(youdao, Qt::Key_Return);
        QVERIFY(dialog->probeTranslationConnectivity().ok);
        QCOMPARE(dialog->connectivityStatusLabel()->text(), QStringLiteral("连接成功 · 5 ms · 你好，Swooframe！"));
        QCOMPARE(probe->lastRequest.provider, contracts::TranslateProviderKind::YoudaoImage);
        QCOMPARE(probe->lastRequest.appIdOrKey, std::string("test-youdao-id"));
        QCOMPARE(probe->lastRequest.appSecret, std::string("test-youdao-secret"));

        settings.translate_provider = "baidu";
        dialog->applyExternalSettings(settings);
        QVERIFY(dialog->probeTranslationConnectivity().ok);
        QCOMPARE(probe->lastRequest.provider, contracts::TranslateProviderKind::BaiduImage);
        QCOMPARE(probe->lastRequest.appIdOrKey, std::string("test-baidu-id"));
        QCOMPARE(probe->lastRequest.appSecret, std::string("test-baidu-secret"));

        probe->hold = true;
        auto* button = dialog->probeConnectivityButton();
        QVERIFY(button);
        button->click();
        QVERIFY(!button->isEnabled());
        QCOMPARE(dialog->connectivityStatusLabel()->text(), QStringLiteral("正在发送固定测试文本…"));
        QVERIFY(probe->started.tryAcquire(1, 2000));
        settings.translate_provider = "youdao";
        dialog->applyExternalSettings(settings);
        probe->finish.release();
        QTRY_VERIFY(button->isEnabled());
        QCOMPARE(dialog->connectivityStatusLabel()->text(), QStringLiteral("配置已更改，请重新测试。"));

        dialog->show();
        button->click();
        QVERIFY(probe->started.tryAcquire(1, 2000));
        dialog->close();
        QTRY_VERIFY(button->isEnabled());
        QVERIFY(dialog->connectivityStatusLabel()->isHidden());
    }

    void escapeDismissesOnlyTheActiveTranslatedPreview() {
        auto services = app::ServiceRegistry::createDefault(true);
        services.translator = std::make_unique<PictureTranslator>();
        app::AppController controller(std::move(services));
        auto settings = controller.currentSettings();
        settings.translate_mode = 2;
        settings.translate_provider = "baidu";
        settings.pin_export_original = false;
        settings.pin_confirmation_flags = 15;
        settings.pin_lock_type = 15;
        controller.applyUpdatedSettings(settings);
        controller.setInteractiveUiEnabled(true);
        QImage existing(148, 80, QImage::Format_RGBA8888);
        existing.fill(Qt::yellow);
        QPointer<ui::PinWindow> other = controller.spawnPinFromImage(existing);
        QVERIFY(other);
        other->activateWindow();
        auto* capture = controller.startCaptureSession({}, false);
        QVERIFY(capture);
        capture->setSelection(contracts::PixelRect{50, 45, 240, 160});
        QVERIFY(capture->commit("translate"));
        QCOMPARE(controller.openPinCount(), std::size_t(2));
        QTRY_VERIFY(qobject_cast<ui::PinWindow*>(QApplication::focusWidget()));
        QPointer<ui::PinWindow> pin = qobject_cast<ui::PinWindow*>(QApplication::focusWidget());
        QVERIFY(pin && pin != other);
        QTRY_COMPARE(pin->exportImage(false).pixelColor(0, 0), QColor("#abcdef"));
        pin->setLocked(true);
        QTest::keyClick(pin, Qt::Key_Escape);
        QVERIFY(!pin->isClosed());
        pin->setLocked(false);
        QTest::keyClick(pin, Qt::Key_Escape);
        QTRY_COMPARE(controller.openPinCount(), std::size_t(1));
        QVERIFY(other && !other->isClosed());
        QTest::keyClick(other, Qt::Key_Escape);
        auto* prompt = other->findChild<QDialog*>("pinConfirmDialog");
        QVERIFY(prompt && prompt->isVisible());
        prompt->reject();
        other->close();
    }

    void escapeWhileTranslatingCancelsWithoutReopeningThePin() {
        class SlowTranslator final : public contracts::ITranslatorService {
        public:
            std::atomic_bool running{false}, stopped{false};
            contracts::TranslationOutcome translate(const contracts::TranslateRequest&, StreamCallback stream,
                                                    std::stop_token stop) override {
                running = true;
                if (stream) stream({0, {1, 1, 140, 32}, "Hello", "你好", true});
                while (!stop.stop_requested()) QThread::msleep(5);
                stopped = true;
                return {};
            }
            contracts::ConnectivityReport verifyConnectivity(const contracts::TranslateRequest&, std::stop_token) override {
                return {};
            }
            void clearCache() override {}
        };
        auto services = app::ServiceRegistry::createDefault(true);
        auto translator = std::make_unique<SlowTranslator>();
        auto* worker = translator.get();
        services.translator = std::move(translator);
        app::AppController controller(std::move(services));
        auto settings = controller.currentSettings();
        settings.translate_mode = 2;
        settings.translate_provider = "baidu";
        controller.applyUpdatedSettings(settings);
        controller.setInteractiveUiEnabled(true);
        auto* capture = controller.startCaptureSession("translate", false);
        QVERIFY(capture);
        capture->setSelection(contracts::PixelRect{50, 45, 240, 160});
        QTRY_VERIFY(worker->running.load());
        QTRY_VERIFY(qobject_cast<ui::PinWindow*>(QApplication::focusWidget()));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QTRY_VERIFY(worker->stopped.load());
        QCOMPARE(controller.openPinCount(), std::size_t(0));
    }

    void screenshotPresetCreatesAnImagePinWithTheOriginalSource() {
        app::AppController controller(app::ServiceRegistry::createDefault(true));
        auto settings = controller.currentSettings();
        settings.translate_mode = 2;
        settings.translate_provider = "local";
        settings.translate_target_lang = "ja";
        settings.pin_export_original = false;
        settings.ai_use_vision = true;
        controller.applyUpdatedSettings(settings);

        auto* capture = controller.startCaptureSession(QStringLiteral("translate"), false);
        QVERIFY(capture);
        const contracts::PixelRect selection{60, 50, 240, 160};
        capture->setSelection(selection);
        const auto raw = capture->cleanSelectionImage().copy();
        QTRY_COMPARE(controller.openPinCount(), std::size_t(1));
        QVERIFY(!capture->isActive());
        QVERIFY(!firstTopLevelWindow<ui::TranslationWindow>());
        const auto* pin = firstTopLevelWindow<ui::PinWindow>();
        QVERIFY(pin);
        QTRY_VERIFY(pin->exportImage(false) != pin->exportImage(true));
        QCOMPARE(pin->exportImage(true).convertToFormat(QImage::Format_RGBA8888), raw);
        QCOMPARE(pin->exportImage(false).size(), raw.size());
    }
};

QTEST_MAIN(AppTranslationCompatibilityTest)
#include "test_app_translation_compatibility.moc"
