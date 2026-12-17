#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <QFile>
#include <QMimeData>
#include <QLineEdit>
#include <QDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>
#ifdef _WIN32
#include <windows.h>
#endif

#include "app/app_controller.hpp"
#include "app/service_registry.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/overlay/selection_info_bar.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/workflows/image_edit_window.hpp"
#include "ui/workflows/ocr_split_window.hpp"

using swooframe::app::AppController;
using swooframe::app::ServiceRegistry;
using swooframe::ui::PinWindow;

namespace {

class ControlledOcr final : public swooframe::contracts::IOcrEngine {
public:
    swooframe::contracts::OcrResult recognize(const swooframe::contracts::ImageBuffer&,
        const swooframe::contracts::OcrOptions&, std::stop_token stop) override {
        const int request = ++started;
        std::unique_lock lock(mutex);
        if (!ready.wait(lock, stop, [&]() { return released >= request; })) {
            ++cancelled;
            return {};
        }
        swooframe::contracts::OcrResult result;
        result.ok = true;
        result.fullText = "OCR output";
        return result;
    }

    std::vector<swooframe::contracts::QrCodeHit> scanQrCodes(
        const swooframe::contracts::ImageBuffer&, std::stop_token) override { return {}; }
    std::vector<swooframe::contracts::OcrLanguageComponent> languageCatalog() const override { return {}; }
    void releaseIdleResources() override {}

    void release(int request) {
        const std::scoped_lock lock(mutex);
        released = request;
        ready.notify_all();
    }

    std::atomic<int> started = 0, cancelled = 0;

private:
    std::mutex mutex;
    std::condition_variable_any ready;
    int released = 0;
};

}  // namespace

class AppPinPayloadTest final : public QObject {
    Q_OBJECT

private slots:
    void manualCaptureSaveWritesOnlyTheChosenFile() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("capture-manual-save-XXXXXX")));
        QVERIFY(dir.isValid());
        const bool hadData = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadData) qputenv("SWOOFRAME_DATA_DIR", previous);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        auto services = ServiceRegistry::createDefault(false);
        services.capture = std::make_unique<swooframe::fakes::FakeCaptureBackend>();
        AppController controller(std::move(services));
        controller.setInteractiveUiEnabled(true);
        auto cfg = controller.currentSettings();
        cfg.shortcuts_disabled = true;
        cfg.capture_directory = dir.path().toStdString();
        cfg.save_dialog_style = 1;
        controller.applyUpdatedSettings(cfg);

        auto* capture = controller.startCaptureSession({}, false);
        QVERIFY(capture);
        capture->setSelection(swooframe::contracts::PixelRect{15, 20, 78, 62});
        auto* save = capture->openSaveDialog();
        QVERIFY(save);
        auto* width = save->findChild<QSpinBox*>(QStringLiteral("saveWidth"));
        auto* height = save->findChild<QSpinBox*>(QStringLiteral("saveHeight"));
        auto* lock = save->findChild<QCheckBox*>(QStringLiteral("saveLockAspect"));
        auto* units = save->findChild<QComboBox*>(QStringLiteral("saveSizeUnit"));
        QVERIFY(width && height && lock && units);
        lock->setChecked(true);
        width->setValue(39);
        QCOMPARE(height->value(), 31);
        units->setCurrentIndex(1);
        QCOMPARE(width->value(), 50);
        QCOMPARE(height->value(), 50);
        QCOMPARE(save->exportSize(), QSize(39, 31));
        save->filenameEdit()->setText(QStringLiteral("chosen"));
        QTRY_VERIFY(save->saveButton()->isEnabled());
        QVERIFY(save->saveToTargetPath());
        QTRY_COMPARE(QImage(dir.filePath(QStringLiteral("chosen.png"))).size(), QSize(39, 31));
        QVERIFY(controller.lastQuickSavedPath().isEmpty());
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("*.png")}, QDir::Files), QStringList{QStringLiteral("chosen.png")});
    }

    void quickSaveUsesTheConfiguredRasterFormat() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("capture-formats-XXXXXX")));
        QVERIFY(dir.isValid());
        const bool hadData = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadData) qputenv("SWOOFRAME_DATA_DIR", previous);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        AppController controller(ServiceRegistry::createDefault(false));
        auto cfg = controller.currentSettings();
        cfg.capture_directory = dir.path().toStdString();
        swooframe::contracts::ImageBuffer image(32, 24);
        image.fillRgba(24, 98, 213, 137);
        for (const auto* extension : {"webp", "tiff", "bmp", "avif"}) {
            cfg.save_quick_template = std::string("export_%width%x%height%.") + extension;
            controller.applyUpdatedSettings(cfg);
            const auto path = controller.quickSaveBuffer(image);
            QCOMPARE(QFileInfo(path).fileName(), QStringLiteral("export_32x24.%1").arg(QString::fromLatin1(extension)));
            QVERIFY(QFileInfo(path).size() > 12);
            const auto duplicate = controller.quickSaveBuffer(image);
            QCOMPARE(QFileInfo(duplicate).fileName(), QStringLiteral("export_32x24_1.%1").arg(QString::fromLatin1(extension)));
        }
    }

    void directOcrRunsOffThreadAndDoesNotOverwriteNewClipboardContents() {
        const auto engine = std::make_shared<ControlledOcr>();
        auto services = ServiceRegistry::createDefault(false);
        services.ocr = engine;
        AppController controller(std::move(services));
        swooframe::contracts::ImageBuffer image(32, 24);
        image.fillRgba(10, 30, 50, 255);
        const swooframe::contracts::PixelRect bounds{0, 0, image.width(), image.height()};
        auto* clipboard = QApplication::clipboard();
        clipboard->setText(QStringLiteral("before"));
        QVERIFY(controller.dispatchSelectionAction(bounds, image, QStringLiteral("ocr_copy")));
        QTRY_COMPARE(engine->started.load(), 1);
        QCOMPARE(clipboard->text(), QStringLiteral("before"));
        clipboard->setText(QStringLiteral("new clipboard content"));
        QTRY_COMPARE(engine->cancelled.load(), 1);
        QCOMPARE(clipboard->text(), QStringLiteral("new clipboard content"));

        QVERIFY(controller.dispatchSelectionAction(bounds, image, QStringLiteral("ocr_copy")));
        QTRY_COMPARE(engine->started.load(), 2);
        engine->release(2);
        QTRY_COMPARE(clipboard->text(), QStringLiteral("OCR output"));
    }

    void closingPinsAndRecognitionWindowsCancelsPendingOcr() {
        const auto engine = std::make_shared<ControlledOcr>();
        auto services = ServiceRegistry::createDefault(false);
        services.ocr = engine;
        AppController controller(std::move(services));
        QImage source(48, 36, QImage::Format_RGBA8888);
        source.fill(Qt::red);
        auto cfg = controller.currentSettings();
        cfg.pin_default_text_selectable = true;
        cfg.shortcuts_disabled = true;
        controller.applyUpdatedSettings(cfg, false);

        auto* pin = controller.spawnPinFromImage(source);
        QVERIFY(pin);
        QTRY_COMPARE(engine->started.load(), 1);
        pin->requestClose();
        QTRY_COMPARE(engine->cancelled.load(), 1);
        QCOMPARE(controller.openPinCount(), std::size_t(0));

        swooframe::contracts::ImageBuffer image(32, 24);
        image.fillRgba(60, 60, 80, 255);
        auto* window = controller.openOcrWindow(image);
        QVERIFY(window);
        QTRY_COMPARE(engine->started.load(), 2);
        QVERIFY(window->editor()->toPlainText().isEmpty());
        window->close();
        QTRY_COMPARE(engine->cancelled.load(), 2);
    }

    void unpinPromptsOnceAndUsesTheSavedTaskbarPreference() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-taskbar-XXXXXX")));
        QVERIFY(dir.isValid());
        const bool hadData = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadData) qputenv("SWOOFRAME_DATA_DIR", previous);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        AppController controller(ServiceRegistry::createDefault(false));
        controller.setInteractiveUiEnabled(true);
        auto cfg = controller.currentSettings();
        cfg.pin_default_text_selectable = false;
        cfg.pin_default_topmost = true;
        cfg.pin_show_taskbar_when_unpinned = true;
        cfg.shortcuts_disabled = true;
        controller.applyUpdatedSettings(cfg);

        QImage image(112, 82, QImage::Format_RGBA8888);
        image.fill(Qt::blue);
        auto* pin = controller.spawnPinFromImage(image);
        QVERIFY(pin);
        QVERIFY(pin->isAlwaysOnTop());
        pin->setAlwaysOnTop(false, true);
        QPointer<QDialog> dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog && dialog->objectName() == QStringLiteral("pinTaskbarPromptDialog"));
        QTest::keyClick(dialog, Qt::Key_Escape);
        QVERIFY(!controller.currentSettings().pin_show_taskbar_when_unpinned);
        QFile state(dir.filePath(QStringLiteral("local_state.json")));
        QVERIFY(state.open(QIODevice::ReadOnly));
        const auto persisted = QJsonDocument::fromJson(state.readAll()).object();
        QVERIFY(persisted.value(QStringLiteral("Pin.TaskbarIcon.DontAskAgain")).toBool());
        QTRY_VERIFY(dialog.isNull());

        pin->setAlwaysOnTop(true, true);
        pin->setAlwaysOnTop(false, true);
        QVERIFY(!QApplication::activeModalWidget());
#ifdef _WIN32
        if (QApplication::platformName() == QStringLiteral("windows")) {
            const HWND hwnd = reinterpret_cast<HWND>(pin->winId());
            const LONG_PTR hidden = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            QVERIFY(hidden & WS_EX_TOOLWINDOW);
            QVERIFY(!(hidden & WS_EX_TOPMOST));
            cfg = controller.currentSettings();
            cfg.pin_show_taskbar_when_unpinned = true;
            controller.applyUpdatedSettings(cfg);
            QCOMPARE(reinterpret_cast<HWND>(pin->winId()), hwnd);
            const LONG_PTR shown = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            QVERIFY(shown & WS_EX_APPWINDOW);
            QVERIFY(!(shown & WS_EX_TOOLWINDOW));
            pin->setAlwaysOnTop(true);
            QCOMPARE(reinterpret_cast<HWND>(pin->winId()), hwnd);
            QVERIFY(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST);
            QVERIFY(!(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_APPWINDOW));
        }
#endif
    }

    void pinMimeTypesFollowTheLegacyMask() {
        QMimeData mime;
        mime.setText(QStringLiteral("#336699"));
        const QImage color = swooframe::ui::resolvePinMime(&mime, 8);
        QCOMPARE(color.size(), QSize(236, 144));
        QCOMPARE(color.pixelColor(32, 32), QColor("#336699"));
        const QImage literal = swooframe::ui::resolvePinMime(&mime, 2);
        QVERIFY(!literal.isNull());
        QVERIFY(literal.size() != color.size());
        QVERIFY(swooframe::ui::resolvePinMime(&mime, 1).isNull());

        mime.setText(QStringLiteral(R"($\frac{1}{2}+\theta^2$)"));
        const auto formula = swooframe::ui::resolvePinMime(&mime, 16);
        QVERIFY(formula.width() >= 200);
        QVERIFY(formula.height() >= 78);
        QVERIFY(swooframe::ui::resolvePinMime(&mime, 8).isNull());

        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-mime-file-XXXXXX")));
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(QStringLiteral("example.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("file contents"), 13);
        file.close();
        mime.setUrls({QUrl::fromLocalFile(file.fileName())});
        const QImage fileCard = swooframe::ui::resolvePinMime(&mime, 4);
        QCOMPARE(fileCard.height(), 76);
        QVERIFY(fileCard.width() >= 240);
        QVERIFY(swooframe::ui::resolvePinMime(&mime, 1).isNull());
    }

    void repeatAndReplacementUseTheInstalledSettings() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-mime-app-XXXXXX")));
        QVERIFY(dir.isValid());
        const bool hadData = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadData) qputenv("SWOOFRAME_DATA_DIR", previous);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        AppController controller(ServiceRegistry::createDefault(false));
        controller.setInteractiveUiEnabled(true);
        auto cfg = controller.currentSettings();
        cfg.pin_default_text_selectable = false;
        cfg.pin_repeat_action = 1;
        cfg.pin_replace_action = 1;
        controller.applyUpdatedSettings(cfg);

        QImage image(80, 64, QImage::Format_RGBA8888);
        image.fill(Qt::red);
        QApplication::clipboard()->setImage(image);
        QPointer<PinWindow> source = controller.triggerPinAction();
        QVERIFY(source);
        QCOMPARE(controller.triggerPinAction(), source.data());
        QCOMPARE(controller.openPinCount(), std::size_t(1));

        cfg.pin_repeat_action = 0;
        controller.applyUpdatedSettings(cfg);
        QVERIFY(!controller.triggerPinAction());
        QCOMPARE(controller.openPinCount(), std::size_t(1));

        QMimeData incoming;
        incoming.setText(QStringLiteral("#336699"));
        const QPoint center = source->globalContentRect().center();
        const auto dropOnSource = [&]() {
            const QPoint local = source->contentRect().center();
            QDragEnterEvent enter(local, Qt::CopyAction, &incoming, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(source, &enter);
            QDropEvent drop(local, Qt::CopyAction, &incoming, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(source, &drop);
            return drop.isAccepted();
        };
        source->setLocked(true);
        QVERIFY(!dropOnSource());
        QCOMPARE(controller.openPinCount(), std::size_t(1));
        source->setLocked(false);
        QVERIFY(dropOnSource());
        QVERIFY(source.isNull() || source->isClosed());
        QCOMPARE(controller.openPinCount(), std::size_t(1));

        PinWindow* replacement = nullptr;
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* pin = qobject_cast<PinWindow*>(widget); pin && !pin->isClosed()) replacement = pin;
        }
        QVERIFY(replacement);
        QCOMPARE(replacement->exportImage(true).pixelColor(32, 32), QColor("#336699"));
        QVERIFY((replacement->globalContentRect().center() - center).manhattanLength() <= 2);
        const auto records = controller.services().pinArchive->loadGroupPins("default");
        QVERIFY(std::ranges::any_of(records, [](const auto& item) { return item.closedAtEpochNs.has_value(); }));

        cfg.pin_hide_on_shake = false;
        controller.applyUpdatedSettings(cfg);
        auto* other = controller.spawnPinFromImage(image);
        QVERIFY(other);
        QCOMPARE(controller.openPinCount(), std::size_t(2));
        const auto shake = [](PinWindow& pin) {
            const QPoint local = pin.contentRect().center();
            const QPoint start = pin.mapToGlobal(local);
            QTest::mousePress(&pin, Qt::LeftButton, Qt::NoModifier, local);
            const int stroke = qRound(45 * pin.devicePixelRatioF());
            for (int turn = 1; turn <= 5; ++turn) {
                const QPoint global = start + QPoint(turn % 2 ? stroke : 0, 0);
                const QPoint moved = pin.mapFromGlobal(global);
                QMouseEvent motion(QEvent::MouseMove, moved, global, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(&pin, &motion);
            }
            QTest::mouseRelease(&pin, Qt::LeftButton, Qt::NoModifier, pin.contentRect().center());
        };
        shake(*replacement);
        QVERIFY(other->isVisible());
        cfg.pin_hide_on_shake = true;
        controller.applyUpdatedSettings(cfg);
        shake(*replacement);
        QVERIFY(replacement->isVisible());
        QVERIFY(other->isUserHidden());
        QVERIFY(!other->isVisible());
        QTest::qWait(1050);
        shake(*replacement);
        QVERIFY(!other->isUserHidden());
        QVERIFY(other->isVisible());

        std::unique_ptr<QMenu> menu(replacement->buildContextMenu());
        const auto findAction = [](QMenu* parent, const QString& title) -> QAction* {
            for (auto* action : parent->actions()) if (action->text() == title) return action;
            return nullptr;
        };
        auto* zoom = findAction(menu.get(), QStringLiteral("缩放  100%"));
        QVERIFY(zoom && zoom->menu());
        auto* doubleSize = findAction(zoom->menu(), QStringLiteral("200%"));
        QVERIFY(doubleSize);
        doubleSize->trigger();
        QCOMPARE(replacement->zoom(), 2.0);
        auto* editor = findAction(menu.get(), QStringLiteral("图像编辑"));
        QVERIFY(editor);
        editor->trigger();
        QVERIFY(controller.lastImageEditor());
        menu.reset();
        QImage checked = replacement->exportImage(true);
        QCOMPARE(checked.pixelColor(32, 32), QColor("#336699"));

        swooframe::contracts::OcrResult result;
        result.ok = true;
        result.fullText = "Legacy pin";
        swooframe::contracts::OcrLine line;
        line.text = "Legacy pin";
        line.bounds = {4, 4, 120, 20};
        result.lines.push_back(line);
        replacement->setOcrResult(result);
        replacement->setTextSelectable(true);
        replacement->ocrLayer().selectAll();
        QApplication::clipboard()->setText(QStringLiteral("unchanged"));
        QVERIFY(replacement->copySelectedTextToClipboard());
        auto* confirmation = controller.lastOcrWindow();
        QVERIFY(confirmation);
        QVERIFY(confirmation->imagePane()->parentWidget()->isHidden());
        QCOMPARE(confirmation->editor()->toPlainText(), QStringLiteral("Legacy pin"));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("unchanged"));
        confirmation->directCopySwitch()->setChecked(true);
        QCOMPARE(confirmation->copyActiveText(), QStringLiteral("Legacy pin"));
        QCOMPARE(controller.currentSettings().ocr_confirmation, 5);

        QVERIFY(replacement->copyAllTextToClipboard());
        confirmation = controller.lastOcrWindow();
        QVERIFY(confirmation);
        QVERIFY(!confirmation->imagePane()->parentWidget()->isHidden());
        auto* closeSource = confirmation->findChild<QCheckBox*>(QStringLiteral("ocrCloseSourcePin"));
        QVERIFY(closeSource);
        closeSource->setChecked(true);
        confirmation->directCopySwitch()->setChecked(true);
        QCOMPARE(confirmation->copyActiveText(), QStringLiteral("Legacy pin"));
        QCOMPARE(controller.currentSettings().ocr_confirmation, 1);
        QTRY_COMPARE(controller.openPinCount(), std::size_t(1));
    }
};

QTEST_MAIN(AppPinPayloadTest)
#include "test_app_pin_payload.moc"
