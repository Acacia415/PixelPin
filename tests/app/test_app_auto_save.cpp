#include <atomic>
#include <chrono>
#include <thread>

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QWindow>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QtTest>

#include "app/app_auto_save_ledger.hpp"
#include "app/app_controller.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "swooframe/fakes/fake_translator_service.hpp"
#ifdef _WIN32
#include <windows.h>
#endif

#include "ui/foundation/native_save_dialog.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"

using namespace swooframe::app;

namespace {

class ScrollPreviewSource final : public QWidget {
public:
    ScrollPreviewSource() : QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
        resize(220, 160);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void setOffset(int offset) {
        offset_ = offset;
        repaint();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        for (int y = 0; y < height(); ++y) {
            const auto documentRow = y + offset_;
            for (int x = 0; x < width(); x += 8) {
                const auto hash = uint32_t(documentRow * 67 + x * 313) * 2654435761u;
                const QColor color(25 + ((hash >> 22) & 127), 30 + ((hash >> 14) & 127), 32 + ((hash >> 6) & 127));
                painter.fillRect(x, y, 8, 1, color);
            }
        }
    }

private:
    int offset_ = 0;
};

bool writeDatedFile(const QString& path, const QByteArray& bytes, const QDateTime& timestamp) {
    QFile file(path);
    return file.open(QIODevice::ReadWrite | QIODevice::Truncate) && file.write(bytes) == bytes.size() &&
           file.flush() && file.setFileTime(timestamp, QFileDevice::FileModificationTime);
}

}  // namespace

class AutoSaveTest final : public QObject {
    Q_OBJECT

private slots:
    void quitWaitsForTheQueuedCaptureFile() {
        using namespace swooframe::contracts;
        class PausedCodec final : public IImageCodec {
        public:
            explicit PausedCodec(std::shared_ptr<const IImageCodec> codec) : codec_(std::move(codec)) {}
            mutable QSemaphore started, continueEncoding;
            std::vector<uint8_t> encode(const ImageBuffer& image, EncodedImageFormat format, int quality,
                                        bool writeExif) const override {
                started.release();
                if (!continueEncoding.tryAcquire(1, 3000)) return {};
                return codec_->encode(image, format, quality, writeExif);
            }
            std::optional<ImageBuffer> decode(std::span<const uint8_t> bytes) const override {
                return codec_->decode(bytes);
            }
        private:
            std::shared_ptr<const IImageCodec> codec_;
        };
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([oldRoot] {
            if (oldRoot.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", oldRoot);
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        auto services = ServiceRegistry::createDefault(false);
        QVERIFY(services.imageCodec);
        auto pending = std::make_shared<PausedCodec>(services.imageCodec);
        services.imageCodec = pending;
        AppController controller(std::move(services));
        const auto unblock = qScopeGuard([pending] { pending->continueEncoding.release(); });
        auto settings = controller.currentSettings();
        settings.capture_directory = dir.path().toStdString();
        settings.save_quick_template = "before-quit.png";
        controller.applyUpdatedSettings(settings);

        ImageBuffer image(32, 24);
        image.fillRgba(29, 78, 154);
        QSignalSpy quit(&controller, &AppController::quitRequested);
        QVERIFY(controller.dispatchSelectionAction({}, image, QStringLiteral("quick_save")));
        QVERIFY(pending->started.tryAcquire(1, 2000));
        controller.requestQuit();
        QCoreApplication::processEvents();
        QVERIFY(quit.isEmpty());
        QVERIFY(!controller.triggerCapture());
        QVERIFY(!controller.dispatchSelectionAction({}, image, QStringLiteral("quick_save")));
        pending->continueEncoding.release();
        QTRY_COMPARE(quit.count(), 1);
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("before-quit.png"))));
    }

    void translatingAnEditedImageKeepsOriginalPixelsInThePin() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("translated-pin-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("SWOOFRAME_DATA_DIR", oldRoot);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        auto services = ServiceRegistry::createDefault(false);
        services.translator = std::make_unique<swooframe::fakes::FakeTranslatorService>();
        AppController app(std::move(services));
        auto settings = app.currentSettings();
        settings.translate_provider = "youdao_image";
        settings.pin_default_text_selectable = false;
        app.applyUpdatedSettings(settings);
        swooframe::contracts::ImageBuffer image(260, 88);
        image.fillRgba(31, 53, 72, 255);
        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("translate")));
        QCOMPARE(app.openPinCount(), std::size_t(1));
        const auto archived = [&]() { return app.services().pinArchive->loadGroupPins("default", false); };
        const auto hasDisplay = [&]() {
            const auto records = archived();
            return records.size() == 1 && !records.front().displayImage.empty();
        };
        QTRY_VERIFY(hasDisplay());
        const auto record = archived().front();
        QVERIFY(std::ranges::equal(record.image.bytes(), image.bytes()));
        QVERIFY(!std::ranges::equal(record.displayImage.bytes(), image.bytes()));
    }

    void transparentClipboardCopyPublishesBothMimeTypesAndDiscardsStaleFiles() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("capture-clipboard-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("SWOOFRAME_DATA_DIR", oldRoot);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        AppController app(ServiceRegistry::createDefault(false));
        auto settings = app.currentSettings();
        settings.capture_directory = dir.path().toStdString();
        settings.clipboard_image_file_format = 4;
        settings.save_manual_template = "clipboard_%width%.jpg";
        app.applyUpdatedSettings(settings);
        auto* clipboard = QApplication::clipboard();
        clipboard->setText(QStringLiteral("before"));
        swooframe::contracts::ImageBuffer image(41, 28);
        image.fillRgba(23, 91, 227, 180);
        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("copy")));
        QTRY_VERIFY(clipboard->mimeData()->hasImage() && clipboard->mimeData()->hasUrls());
        const auto* mime = clipboard->mimeData();
        const QString folder = dir.filePath(QStringLiteral("clipboard"));
        const QString path = mime->urls().first().toLocalFile();
        QCOMPARE(QDir::cleanPath(QFileInfo(path).absolutePath()), QDir::cleanPath(folder));
        QCOMPARE(QFileInfo(path).fileName(), QStringLiteral("clipboard_41.png"));
        QCOMPARE(qvariant_cast<QImage>(mime->imageData()).pixelColor(0, 0), QColor(23, 91, 227, 180));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(mime->data(QStringLiteral("image/png")), file.readAll());
        file.close();

        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("copy")));
        clipboard->setText(QStringLiteral("new clipboard owner"));
        QSignalSpy quick(&app, &AppController::quickSaveCompleted);
        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("quick_save")));
        QTRY_COMPARE(quick.count(), 1);
        QTRY_COMPARE(QDir(folder).entryList(QDir::Files), QStringList{QStringLiteral("clipboard_41.png")});
        QCOMPARE(clipboard->text(), QStringLiteral("new clipboard owner"));
    }

    void copyUsesTheDpiOfTheSelectedMonitor() {
        auto services = ServiceRegistry::createDefault(false);
        services.capture = std::make_unique<swooframe::fakes::FakeCaptureBackend>();
        AppController app(std::move(services));
        auto settings = app.currentSettings();
        settings.capture_zoom_out_on_copy = 100;
        settings.clipboard_image_file_format = -1;
        app.applyUpdatedSettings(settings);
        QVERIFY(app.startCaptureSession({}, false));
        swooframe::contracts::ImageBuffer image(100, 50);
        image.fillRgba(10, 20, 30, 255);
        QVERIFY(app.dispatchSelectionAction({-200, 50, 100, 50}, image, QStringLiteral("copy")));
        QCOMPARE(QApplication::clipboard()->image().size(), QSize(80, 40));
        QVERIFY(!QApplication::clipboard()->mimeData()->hasUrls());
    }

    void actionFlagsRouteAutomaticFilesAndLeaveQuickSaveStateIndependent() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("capture-autosave-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("SWOOFRAME_DATA_DIR", oldRoot);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        AppController app(ServiceRegistry::createDefault(false));
        auto settings = app.currentSettings();
        settings.capture_directory = dir.path().toStdString();
        settings.save_auto_types = 2;
        settings.save_auto_enabled = true;
        settings.save_auto_conflict = 1;
        settings.save_auto_template = "automatic_%width%.png";
        settings.save_quick_template = "quick_%width%.png";
        app.applyUpdatedSettings(settings);
        QSignalSpy quick(&app, &AppController::quickSaveCompleted);
        const QString autoDir = dir.filePath(QStringLiteral("SwooframeAutoSave"));
        QVERIFY(QDir().mkpath(autoDir));
        const QString priorFile = QDir(autoDir).filePath(QStringLiteral("automatic_32.png"));
        QVERIFY(writeDatedFile(priorFile, QByteArrayLiteral("keep prior file"), QDateTime::currentDateTime()));

        swooframe::contracts::ImageBuffer image(32, 24);
        image.fillRgba(29, 56, 124, 255);
        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("copy")));
        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("quick_save")));
        QTRY_COMPARE(quick.count(), 1);
        QCOMPARE(QFileInfo(app.lastQuickSavedPath()).fileName(), QStringLiteral("quick_32.png"));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("autosave-files.json"))));

        settings.save_auto_types = 1;
        app.applyUpdatedSettings(settings);
        QVERIFY(app.dispatchSelectionAction({}, image, QStringLiteral("copy")));
        const QString output = QDir(autoDir).filePath(QStringLiteral("automatic_32_1.png"));
        const QString ledgerPath = dir.filePath(QStringLiteral("autosave-files.json"));
        QTRY_VERIFY(QFileInfo::exists(ledgerPath));
        QCOMPARE(QImage(output).size(), QSize(32, 24));
        QCOMPARE(quick.count(), 1);
        QCOMPARE(QFileInfo(app.lastQuickSavedPath()).fileName(), QStringLiteral("quick_32.png"));
        QFile prior(priorFile);
        QVERIFY(prior.open(QIODevice::ReadOnly));
        QCOMPARE(prior.readAll(), QByteArrayLiteral("keep prior file"));
        AutoSaveLedger ledger(*app.services().settings);
        QVERIFY(ledger.load());
        QVERIFY(ledger.owns(output));
        QVERIFY(!ledger.owns(priorFile));
    }

    void longshotSeedAndEditRouteCreateAnAnnotatedPinAndAutosave() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("longshot-routing-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (oldRoot.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", oldRoot);
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        AppController app(ServiceRegistry::createDefault(false));
        auto settings = app.currentSettings();
        settings.capture_directory = dir.path().toStdString();
        settings.save_auto_enabled = true;
        settings.save_auto_types = 32;
        settings.save_auto_template = "longshot_%height%.png";
        settings.long_shot_init_action = 0;
        settings.capture_pin_copy = false;
        app.applyUpdatedSettings(settings);

        swooframe::contracts::ImageBuffer initial(134, 112);
        initial.fillRgba(79, 100, 64);
        QVERIFY(app.dispatchSelectionAction({50, 60, 134, 112}, initial, QStringLiteral("long_shot")));
        auto* hud = app.activeLongShotHud();
        QVERIFY(hud);
        QCOMPARE(hud->frameCount(), 1);
        QVERIFY(hud->finishAndCommit(QStringLiteral("longshot_edit")));
        QVERIFY(!app.activeLongShotHud());
        QCOMPARE(app.openPinCount(), std::size_t(1));
        const auto widgets = QApplication::topLevelWidgets();
        QVERIFY(std::ranges::any_of(widgets, [](QWidget* widget) {
            const auto* pin = qobject_cast<swooframe::ui::PinWindow*>(widget);
            return pin && pin->isMarkupToolbarVisible() && pin->exportImageBuffer().width() == 134;
        }));
        const auto output = dir.filePath(QStringLiteral("SwooframeAutoSave/longshot_112.png"));
        QTRY_VERIFY(QFileInfo::exists(output));
        QCOMPARE(QImage(output).size(), QSize(134, 112));
        QCOMPARE(QImage(output).pixelColor(0, 0), QColor(79, 100, 64));
    }

    void windowsLongshotCapturesOnlyTheSyntheticViewport() {
        if (QApplication::platformName() != QStringLiteral("windows")) QSKIP("Requires the Windows Qt platform");
        auto services = ServiceRegistry::createDefault(false);
        if (services.usingFakeCapture) QSKIP("Requires the native capture backend");
        const auto screens = services.capture->enumerateDisplays();
        const auto display = std::ranges::find_if(screens, &swooframe::contracts::DisplayGeometry::isPrimary);
        QVERIFY(display != screens.end());
        ScrollPreviewSource source;
        const QRect workArea = QApplication::primaryScreen()->availableGeometry();
        source.move(workArea.center() - QPoint(200, 150));
        source.show();
        source.raise();
        QVERIFY(QTest::qWaitForWindowExposed(&source));
        const QPoint origin = source.mapToGlobal(QPoint(12, 12));
        const auto local = [&](int x, int y) {
            return display->localToPhysical({double(x - display->logical.x), double(y - display->logical.y)});
        };
        const auto topLeft = local(origin.x(), origin.y());
        const auto end = local(origin.x() + 192, origin.y() + 128);
        const swooframe::contracts::PixelRect region{topLeft.x, topLeft.y, end.x - topLeft.x, end.y - topLeft.y};
        const auto seed = services.capture->captureRegion(region);
        QVERIFY(!seed.empty());
        QCOMPARE(seed.width(), region.width);
        QCOMPARE(seed.height(), region.height);
        swooframe::contracts::SettingsData settings;
        settings.long_shot_init_action = 3;
        swooframe::ui::LongShotPreviewHud hud(region, settings, services.longShot.get(), services.capture.get());
        QVERIFY(hud.startSession(seed));
        source.setOffset(36);
        QTest::qWait(100);
        hud.manualCaptureButton()->click();
        QTRY_COMPARE(hud.frameCount(), 2);
        const int expected = local(origin.x(), origin.y() + 36).y - topLeft.y;
        QVERIFY(std::abs(hud.totalHeightPx() - region.height - expected) <= 2);
        QSignalSpy result(&hud, &swooframe::ui::LongShotPreviewHud::finishedWithImage);
        QVERIFY(hud.finishAndCommit());
        QTRY_COMPARE(result.count(), 1);
        const auto stitched = result.first().at(0).value<swooframe::contracts::ImageBuffer>();
        QCOMPARE(stitched.width(), region.width);
        QVERIFY(std::memcmp(stitched.rowPtr(6), seed.rowPtr(6), region.width * 4) == 0);
    }

    void windowsRecordingSaveDialogCancelsWithoutWriting() {
#ifdef _WIN32
        if (!swooframe::ui::hasNativeSaveDialog()) QSKIP("Requires the Windows Qt platform");
        const QTemporaryDir temp;
        QVERIFY(temp.isValid());
        std::atomic_bool found = false;
        std::jthread closer([&](std::stop_token stop) {
            while (!stop.stop_requested() && !found.load()) {
                EnumWindows([](HWND hwnd, LPARAM data) -> BOOL {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(hwnd, &pid);
                    if (pid != GetCurrentProcessId()) return TRUE;
                    wchar_t caption[32]{};
                    if (!GetWindowTextW(hwnd, caption, 32) || std::wstring_view(caption) != L"保存录制") return TRUE;
                    auto& observed = *reinterpret_cast<std::atomic_bool*>(data);
                    observed = PostMessageW(hwnd, WM_COMMAND, IDCANCEL, 0) != FALSE;
                    return FALSE;
                }, reinterpret_cast<LPARAM>(&found));
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
        });
        QWidget owner;
        owner.show();
        const QString proposal = temp.filePath(QStringLiteral("test.webp"));
        const auto selected = swooframe::ui::pickNativeRecordingPath(&owner, proposal, QStringLiteral("webp"));
        QVERIFY(found.load());
        QVERIFY(selected.isEmpty());
        QVERIFY(!QFileInfo::exists(proposal));
#else
        QSKIP("Requires the Windows Qt platform");
#endif
    }

    void cleanupUsesRecordedSizeTimeAndDigestAndKeepsModifiedFiles() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("autosave-ledger-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("SWOOFRAME_DATA_DIR", oldRoot);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());

        const QString old = dir.filePath(QStringLiteral("expired.png"));
        const QString changed = dir.filePath(QStringLiteral("edited.png"));
        const QString current = dir.filePath(QStringLiteral("recent.png"));
        const auto past = QDateTime::currentDateTimeUtc().addDays(-40);
        QVERIFY(writeDatedFile(old, QByteArrayLiteral("old"), past));
        QVERIFY(writeDatedFile(changed, QByteArrayLiteral("one"), past));
        QVERIFY(writeDatedFile(current, QByteArrayLiteral("new"), QDateTime::currentDateTimeUtc()));

        swooframe::fakes::FakeSettingsStore store;
        AutoSaveLedger first(store);
        QVERIFY(first.load());
        first.record(old);
        first.record(changed);
        first.record(current);
        QVERIFY(first.save());
        QFile json(dir.filePath(QStringLiteral("autosave-files.json")));
        QVERIFY(json.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(json.readAll()).object();
        json.close();
        QCOMPARE(saved.value(QStringLiteral("version")).toInt(), 1);
        QCOMPARE(saved.value(QStringLiteral("files")).toObject().size(), 3);
        QVERIFY(writeDatedFile(changed, QByteArrayLiteral("two"), past));

        AutoSaveLedger reused(store);
        QVERIFY(reused.load());
        QVERIFY(reused.owns(old));
        QVERIFY(!reused.owns(changed));
        reused.removeExpiredFiles(7);
        QVERIFY(!QFileInfo::exists(old));
        QVERIFY(QFileInfo::exists(changed));
        QVERIFY(reused.owns(current));
        QVERIFY(reused.save());
    }
};

QTEST_MAIN(AutoSaveTest)
#include "test_app_auto_save.moc"
