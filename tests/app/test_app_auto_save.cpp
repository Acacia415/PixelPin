#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "app/app_auto_save_ledger.hpp"
#include "app/app_controller.hpp"
#include "pixelpin/fakes/fake_capture_backend.hpp"
#include "pixelpin/fakes/fake_settings_store.hpp"
#include "pixelpin/fakes/fake_translator_service.hpp"

using namespace pixelpin::app;

namespace {

bool writeDatedFile(const QString& path, const QByteArray& bytes, const QDateTime& timestamp) {
    QFile file(path);
    return file.open(QIODevice::ReadWrite | QIODevice::Truncate) && file.write(bytes) == bytes.size() &&
           file.flush() && file.setFileTime(timestamp, QFileDevice::FileModificationTime);
}

}  // namespace

class AutoSaveTest final : public QObject {
    Q_OBJECT

private slots:
    void translatingAnEditedImageKeepsOriginalPixelsInThePin() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("translated-pin-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("PIXELPIN_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("PIXELPIN_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("PIXELPIN_DATA_DIR", oldRoot);
            else qunsetenv("PIXELPIN_DATA_DIR");
        });
        qputenv("PIXELPIN_DATA_DIR", dir.path().toUtf8());
        auto services = ServiceRegistry::createDefault(false);
        services.translator = std::make_unique<pixelpin::fakes::FakeTranslatorService>();
        AppController app(std::move(services));
        auto settings = app.currentSettings();
        settings.translate_provider = "youdao_image";
        settings.pin_default_text_selectable = false;
        app.applyUpdatedSettings(settings);
        pixelpin::contracts::ImageBuffer image(260, 88);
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
        const auto oldRoot = qgetenv("PIXELPIN_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("PIXELPIN_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("PIXELPIN_DATA_DIR", oldRoot);
            else qunsetenv("PIXELPIN_DATA_DIR");
        });
        qputenv("PIXELPIN_DATA_DIR", dir.path().toUtf8());
        AppController app(ServiceRegistry::createDefault(false));
        auto settings = app.currentSettings();
        settings.capture_directory = dir.path().toStdString();
        settings.clipboard_image_file_format = 4;
        settings.save_manual_template = "clipboard_%width%.jpg";
        app.applyUpdatedSettings(settings);
        auto* clipboard = QApplication::clipboard();
        clipboard->setText(QStringLiteral("before"));
        pixelpin::contracts::ImageBuffer image(41, 28);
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
        services.capture = std::make_unique<pixelpin::fakes::FakeCaptureBackend>();
        AppController app(std::move(services));
        auto settings = app.currentSettings();
        settings.capture_zoom_out_on_copy = 100;
        settings.clipboard_image_file_format = -1;
        app.applyUpdatedSettings(settings);
        QVERIFY(app.startCaptureSession({}, false));
        pixelpin::contracts::ImageBuffer image(100, 50);
        image.fillRgba(10, 20, 30, 255);
        QVERIFY(app.dispatchSelectionAction({-200, 50, 100, 50}, image, QStringLiteral("copy")));
        QCOMPARE(QApplication::clipboard()->image().size(), QSize(80, 40));
        QVERIFY(!QApplication::clipboard()->mimeData()->hasUrls());
    }

    void actionFlagsRouteAutomaticFilesAndLeaveQuickSaveStateIndependent() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("capture-autosave-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("PIXELPIN_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("PIXELPIN_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("PIXELPIN_DATA_DIR", oldRoot);
            else qunsetenv("PIXELPIN_DATA_DIR");
        });
        qputenv("PIXELPIN_DATA_DIR", dir.path().toUtf8());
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
        const QString autoDir = dir.filePath(QStringLiteral("PixelPinAutoSave"));
        QVERIFY(QDir().mkpath(autoDir));
        const QString priorFile = QDir(autoDir).filePath(QStringLiteral("automatic_32.png"));
        QVERIFY(writeDatedFile(priorFile, QByteArrayLiteral("keep prior file"), QDateTime::currentDateTime()));

        pixelpin::contracts::ImageBuffer image(32, 24);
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

    void cleanupUsesRecordedSizeTimeAndDigestAndKeepsModifiedFiles() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("autosave-ledger-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto oldRoot = qgetenv("PIXELPIN_DATA_DIR");
        const bool hadRoot = qEnvironmentVariableIsSet("PIXELPIN_DATA_DIR");
        const auto restore = qScopeGuard([&]() {
            if (hadRoot) qputenv("PIXELPIN_DATA_DIR", oldRoot);
            else qunsetenv("PIXELPIN_DATA_DIR");
        });
        qputenv("PIXELPIN_DATA_DIR", dir.path().toUtf8());

        const QString old = dir.filePath(QStringLiteral("expired.png"));
        const QString changed = dir.filePath(QStringLiteral("edited.png"));
        const QString current = dir.filePath(QStringLiteral("recent.png"));
        const auto past = QDateTime::currentDateTimeUtc().addDays(-40);
        QVERIFY(writeDatedFile(old, QByteArrayLiteral("old"), past));
        QVERIFY(writeDatedFile(changed, QByteArrayLiteral("one"), past));
        QVERIFY(writeDatedFile(current, QByteArrayLiteral("new"), QDateTime::currentDateTimeUtc()));

        pixelpin::fakes::FakeSettingsStore store;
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
