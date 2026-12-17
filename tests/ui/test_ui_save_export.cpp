#include <atomic>
#include <thread>

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#ifdef _WIN32
#include <windows.h>
#endif

#include "swooframe/fakes/fake_image_codec.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "ui/foundation/native_save_dialog.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

using namespace swooframe::ui;

namespace {

class DelayedSaveCodec final : public swooframe::contracts::IImageCodec {
public:
    std::vector<uint8_t> encode(const swooframe::contracts::ImageBuffer& buffer,
                                swooframe::contracts::EncodedImageFormat format, int quality, bool writeExif) const override {
        encodedOnUiThread = QThread::currentThread() == qApp->thread();
        if (calls++ == 0) QThread::msleep(250);
        return fake_.encode(buffer, format, quality, writeExif);
    }

    std::optional<swooframe::contracts::ImageBuffer> decode(std::span<const uint8_t> bytes) const override {
        return fake_.decode(bytes);
    }

    mutable std::atomic<int> calls = 0;
    mutable std::atomic<bool> encodedOnUiThread = false;

private:
    swooframe::fakes::FakeImageCodec fake_;
};

}  // namespace

class SaveExportTest final : public QObject {
    Q_OBJECT

private slots:
    void settingsPreviewValidatesTheWholeTemplateAndPreservesTheLastValidValue() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-preview-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto nativePath = [&](const QString& name) { return QDir::toNativeSeparators(dir.filePath(name)); };
        const auto oldFolder = qgetenv("SWOOFRAME_TEST_SAVE_FOLDER");
        QVERIFY(qputenv("SWOOFRAME_TEST_SAVE_FOLDER", dir.path().toUtf8()));
        const auto restoreEnv = qScopeGuard([oldFolder]() {
            if (oldFolder.isNull()) qunsetenv("SWOOFRAME_TEST_SAVE_FOLDER");
            else qputenv("SWOOFRAME_TEST_SAVE_FOLDER", oldFolder);
        });
        swooframe::contracts::SettingsData fields;
        fields.capture_directory = dir.path().toStdString();
        fields.save_manual_template = "manual.png";
        fields.save_quick_template = "quick.png";
        fields.save_quick_recording_enabled = true;
        swooframe::fakes::FakeSettingsStore store;
        QVERIFY(store.save(fields).ok);
        SettingsDialogShell dialog(fields, &store);
        auto* manual = dialog.fieldControl<QLineEdit>("save_manual_template");
        auto* quick = dialog.fieldControl<QLineEdit>("save_quick_template");
        auto* recording = dialog.fieldControl<QLineEdit>("save_quick_recording_template");
        auto* manualPreview = dialog.findChild<QLineEdit*>(QStringLiteral("save_manual_template_preview"));
        auto* quickPreview = dialog.findChild<QLineEdit*>(QStringLiteral("save_quick_template_preview"));
        auto* recordingPreview = dialog.findChild<QLineEdit*>(QStringLiteral("save_quick_recording_template_preview"));
        auto* open = dialog.findChild<QPushButton*>(QStringLiteral("save_quick_template_open_folder"));
        QVERIFY(manual && quick && recording && manualPreview && quickPreview && recordingPreview && open);

        QCOMPARE(manualPreview->text(), QStringLiteral("manual.png"));
        QCOMPARE(manualPreview->toolTip(), nativePath(QStringLiteral("manual.png")));
        manual->setText(QStringLiteral("CON.png"));
        QCOMPARE(manualPreview->text(), QStringLiteral("文件名含有 Windows 不支持的字符或保留名称"));
        manual->setText(QStringLiteral("subdir/manual.png"));
        QCOMPARE(manualPreview->text(), QStringLiteral("文件名含有 Windows 不支持的字符或保留名称"));
        emit manual->editingFinished();
        QCOMPARE(store.current().save_manual_template, std::string("manual.png"));
        QVERIFY(!manualPreview->styleSheet().isEmpty());

        quick->setText(QStringLiteral("%SWOOFRAME_SAVE_PREVIEW_MISSING%.png"));
        QCOMPARE(quickPreview->text(), QStringLiteral("未找到变量：SWOOFRAME_SAVE_PREVIEW_MISSING"));
        QVERIFY(!open->isEnabled());
        quick->setText(QStringLiteral("missing/image.tif"));
        QCOMPARE(quickPreview->text(), nativePath(QStringLiteral("missing/image.tif")));
        QVERIFY(quickPreview->styleSheet().isEmpty());
        QVERIFY(!open->isEnabled());
        quick->setText(QStringLiteral("%SWOOFRAME_TEST_SAVE_FOLDER&%/image.tif"));
        QCOMPARE(quickPreview->text(), nativePath(QStringLiteral("image.tif")));
        QVERIFY(open->isEnabled());
        emit quick->editingFinished();
        QCOMPARE(store.current().save_quick_template, std::string("%SWOOFRAME_TEST_SAVE_FOLDER&%/image.tif"));

        recording->setText(QStringLiteral("video"));
        QCOMPARE(recordingPreview->text(), nativePath(QStringLiteral("video.mp4")));

        dialog.show();
        QVERIFY(!dialog.close());
        QVERIFY(dialog.isVisible());
        QCOMPARE(store.current().save_manual_template, std::string("manual.png"));
        manual->setText(QStringLiteral("repaired.png"));
        QVERIFY(dialog.close());
        QCOMPARE(store.current().save_manual_template, std::string("repaired.png"));
        QCOMPARE(store.current().save_quick_recording_template, std::string("video"));
    }

    void savedFilenameUsesTheSharedLegacySyntaxAndSourceContext() {
        const QDateTime timestamp(QDate(2026, 12, 11), QTime(20, 30, 40), Qt::UTC);
        const swooframe::SaveFilenameContext variables{QStringLiteral("A/B? C"), QStringLiteral("paint.exe"), QSize(84, 63)};
        QCOMPARE(swooframe::expandSaveTemplate(QStringLiteral("%process!%_%title#3%_%width%x%height%_$HH-mm$"),
                                             QStringLiteral("png"), variables, timestamp),
                 QStringLiteral("paint_A-B_84x63_20-30.png"));
        QCOMPARE(swooframe::expandSaveTemplate(QStringLiteral("$$-%%-%timestampS%"), QStringLiteral("webp"), variables, timestamp),
                 QStringLiteral("$-%-%1.webp").arg(timestamp.toSecsSinceEpoch()));
        QVERIFY(swooframe::expandSaveTemplate(QStringLiteral("%API_KEY%"), QStringLiteral("png"), variables).isEmpty());
        QVERIFY(!swooframe::isValidSaveFilename(QStringLiteral("CON.png")));

        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-template-XXXXXX")));
        QVERIFY(dir.isValid());
        swooframe::contracts::SettingsData cfg;
        cfg.save_manual_template = "%process!%_%width%x%height%.bmp";
        swooframe::contracts::ImageBuffer image(84, 63);
        image.fillRgba(1, 2, 3, 255);
        OverlaySaveDialog dialog(image, cfg, dir.path(), nullptr, {}, nullptr, variables);
        QCOMPARE(dialog.selectedFormat(), QStringLiteral("bmp"));
        QCOMPARE(QFileInfo(dialog.targetFilePath()).fileName(), QStringLiteral("paint_84x63.bmp"));
    }

    void nativeClassicSaveCancelLeavesNoOutput() {
#ifndef _WIN32
        QSKIP("Windows native dialog required");
#else
        if (!hasNativeSaveDialog()) QSKIP("Windows Qt platform required");
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-classic-XXXXXX")));
        QVERIFY(dir.isValid());
        struct Search {
            HWND owner = nullptr;
            std::atomic<bool> found = false;
            std::atomic<bool> matched = false;
        };
        QWidget owner;
        owner.setWindowTitle(QStringLiteral("Swooframe classic save test owner"));
        Search search{reinterpret_cast<HWND>(owner.winId())};
        const auto guiThread = GetCurrentThreadId();
        const auto dismiss = [&search, guiThread](std::stop_token stop) {
            while (!stop.stop_requested() && !search.found) {
                EnumThreadWindows(guiThread, [](HWND window, LPARAM context) -> BOOL {
                    auto& expected = *reinterpret_cast<Search*>(context);
                    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) != expected.owner) return TRUE;
                    wchar_t name[64]{};
                    GetClassNameW(window, name, 64);
                    if (std::wstring_view(name) != L"#32770") return TRUE;
                    wchar_t title[96]{};
                    GetWindowTextW(window, title, 96);
                    expected.matched = std::wstring_view(title) == L"保存图像";
                    expected.found = PostMessageW(window, WM_CLOSE, 0, 0) != 0;
                    return !expected.found;
                }, reinterpret_cast<LPARAM>(&search));
                QThread::msleep(10);
            }
        };
        std::jthread closer(dismiss);
        swooframe::contracts::SettingsData settings;
        settings.save_dialog_style = 0;
        swooframe::contracts::ImageBuffer image(48, 28);
        image.fillRgba(13, 77, 99, 255);
        OverlaySaveDialog dialog(image, settings, dir.path());
        QSignalSpy finished(&dialog, &QDialog::finished);
        dialog.openForSettings(&owner);
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(search.found && search.matched);
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Rejected));
        QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
#endif
    }

    void usesEstablishedDirectoryPreferencesAndUpdatesActionsAfterSuccess() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-preferences-XXXXXX")));
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("tagged")));
        const QString tagged = QDir::toNativeSeparators(dir.filePath(QStringLiteral("tagged")));
        const bool hadRoot = qEnvironmentVariableIsSet("SWOOFRAME_DATA_DIR");
        const auto previousRoot = qgetenv("SWOOFRAME_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadRoot) qputenv("SWOOFRAME_DATA_DIR", previousRoot);
            else qunsetenv("SWOOFRAME_DATA_DIR");
        });
        qputenv("SWOOFRAME_DATA_DIR", dir.path().toUtf8());
        QSettings preferences(dir.filePath(QStringLiteral("save-dialog.ini")), QSettings::IniFormat);
        preferences.setValue(QStringLiteral("last_folder"), dir.path());
        preferences.setValue(QStringLiteral("lock_aspect"), true);
        preferences.setValue(QStringLiteral("directory_tags"), QVariantMap{{tagged, QStringLiteral("收藏目录")}});
        preferences.sync();
        swooframe::fakes::FakeSettingsStore store;
        auto cfg = store.current();
        cfg.save_after_actions = 3;
        QVERIFY(store.save(cfg).ok);
        swooframe::contracts::ImageBuffer image(48, 29);
        image.fillRgba(42, 51, 89, 255);
        OverlaySaveDialog dialog(image, cfg, tagged, &store);
        dialog.openForSettings();
        QCOMPARE(QDir::fromNativeSeparators(dialog.directoryEdit()->text()), QDir::fromNativeSeparators(dir.path()));
        auto* lock = dialog.findChild<QCheckBox*>(QStringLiteral("saveLockAspect"));
        QVERIFY(lock && lock->isChecked());
        auto* tags = dialog.findChild<QPushButton*>(QStringLiteral("saveDirectoryTags"));
        QVERIFY(tags);
        tags->click();
        auto* menu = dialog.findChild<QMenu*>();
        QVERIFY(menu);
        QCOMPARE(menu->actions().first()->text(), QStringLiteral("收藏目录"));
        menu->actions().first()->trigger();
        menu->close();
        QCOMPARE(dialog.directoryEdit()->text(), tagged);
        dialog.formatCombo()->setCurrentIndex(dialog.formatCombo()->findData(QStringLiteral("bmp")));
        dialog.filenameEdit()->setText(QStringLiteral("saved"));
        QTRY_VERIFY(dialog.saveButton()->isEnabled());
        QVERIFY(dialog.saveToTargetPath());
        QTRY_VERIFY(!dialog.savedFilePath().isEmpty());
        QCOMPARE(store.current().save_format, std::string("bmp"));
        const auto* mime = QApplication::clipboard()->mimeData();
        QVERIFY(mime && mime->hasUrls() && mime->hasText());
        QCOMPARE(mime->urls().first().toLocalFile(), dialog.savedFilePath());
        QCOMPARE(mime->text(), QDir::toNativeSeparators(dialog.savedFilePath()));
        preferences.sync();
        QCOMPARE(QDir::fromNativeSeparators(preferences.value(QStringLiteral("last_folder")).toString()),
                 QDir::fromNativeSeparators(tagged));
        dialog.accept();
    }

    void pinIsRestoredAfterCancelAndStaysClosedIfClosedDuringSave() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-save-owner-XXXXXX")));
        QVERIFY(dir.isValid());
        swooframe::contracts::SettingsData settings;
        settings.capture_directory = dir.path().toStdString();
        QImage source(72, 45, QImage::Format_RGBA8888);
        source.fill(Qt::red);
        PinWindow pin(source, settings);
        QPointer<OverlaySaveDialog> dialog;
        connect(&pin, &PinWindow::saveDialogOpened, &pin, [&dialog](QWidget* widget) {
            dialog = qobject_cast<OverlaySaveDialog*>(widget);
        });
        pin.show();
        QVERIFY(pin.openExportSaveDialog());
        QVERIFY(dialog && dialog->isVisible());
        QVERIFY(!pin.isVisible());
        dialog->reject();
        QVERIFY(pin.isVisible());
        QTRY_VERIFY(!dialog);
        QVERIFY(pin.openExportSaveDialog());
        QVERIFY(dialog && !pin.isVisible());
        QVERIFY(pin.close());
        dialog->reject();
        QVERIFY(!pin.isVisible());
        QTRY_VERIFY(!dialog);
    }

    void pinMarkupToolbarHasLegacyPlacementSaveAndDoneActions() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-markup-save-XXXXXX")));
        QVERIFY(dir.isValid());
        swooframe::contracts::SettingsData settings;
        settings.capture_directory = dir.path().toStdString();
        QImage source(360, 100, QImage::Format_RGBA8888);
        source.fill(Qt::red);
        PinWindow pin(source, settings);
        const auto available = QApplication::primaryScreen()->availableGeometry();
        pin.move(available.topLeft() + QPoint(240, 80));
        pin.show();
        pin.setMarkupToolbarVisible(true);
        QPointer<QWidget> bar;
        for (auto* candidate : QApplication::topLevelWidgets()) {
            if (candidate->objectName() == QStringLiteral("pinMarkupFloatingBar") && candidate->isVisible()) {
                bar = candidate;
                break;
            }
        }
        QVERIFY(bar);
        QVERIFY(bar->testAttribute(Qt::WA_ShowWithoutActivating));
        QCOMPARE(bar->size(), QSize(415, 42));
        auto* tools = bar->findChild<CaptureMainToolbar*>();
        QVERIFY(tools && !tools->gripWidget());
        QCOMPARE(bar->geometry().right(), pin.globalContentRect().right());
        QCOMPARE(bar->y(), pin.globalContentRect().bottom() + 7);
        tools->toolButton(QStringLiteral("geometry"))->click();
        QVERIFY(tools->subBar()->isVisible());
        QCOMPARE(tools->subBar()->colorSwatches().size(), std::size_t(6));
        QCOMPARE(tools->subBar()->colorSwatches().front()->swatchColor(), QColor(QStringLiteral("#ef4444")));
        QCOMPARE(tools->subBar()->colorSwatches().back()->swatchColor(), QColor(Qt::white));
        QCOMPARE(bar->height(), 82);

        pin.move(pin.x(), available.bottom() - pin.height() - 4);
        QCOMPARE(bar->geometry().bottom(), pin.globalContentRect().top() - 7);

        QPointer<OverlaySaveDialog> dialog;
        connect(&pin, &PinWindow::saveDialogOpened, &pin, [&dialog](QWidget* widget) {
            dialog = qobject_cast<OverlaySaveDialog*>(widget);
        });
        auto* save = tools->actionButton(QStringLiteral("save"));
        QVERIFY(save && save->isVisible());
        save->click();
        QVERIFY(dialog && dialog->isVisible());
        QVERIFY(!pin.isVisible() && !bar->isVisible());
        dialog->reject();
        QVERIFY(pin.isVisible() && bar->isVisible());

        auto* done = tools->actionButton(QStringLiteral("done"));
        QVERIFY(done && done->isVisible());
        done->click();
        QVERIFY(pin.isVisible());
        QVERIFY(!pin.isMarkupToolbarVisible());
        QVERIFY(bar && bar->isHidden());
        QTRY_VERIFY(!bar);
    }

    void editedDimensionsReplaceInFlightEncodingAndDoNotRepeatWorkOnSave() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-worker-XXXXXX")));
        QVERIFY(dir.isValid());
        swooframe::contracts::ImageBuffer image(80, 35);
        image.fillRgba(42, 51, 89, 155);
        const auto codec = std::make_shared<DelayedSaveCodec>();
        OverlaySaveDialog dialog(image, {}, dir.path(), nullptr, codec);
        dialog.openForSettings();
        dialog.filenameEdit()->setText(QStringLiteral("latest"));
        QTRY_COMPARE(codec->calls.load(), 1);
        QVERIFY(!codec->encodedOnUiThread.load());
        QVERIFY(!dialog.saveButton()->isEnabled());
        auto* width = dialog.findChild<QSpinBox*>(QStringLiteral("saveWidth"));
        QVERIFY(width);
        width->setValue(63);
        QTRY_VERIFY(dialog.saveButton()->isEnabled());
        QCOMPARE(codec->calls.load(), 2);
        QVERIFY(dialog.saveToTargetPath());
        QTRY_VERIFY(!dialog.savedFilePath().isEmpty());
        QCOMPARE(codec->calls.load(), 2);
        QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("savedFileDone"))->isVisible());
        QFile file(dialog.savedFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        const auto output = codec->decode({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())});
        QVERIFY(output);
        dialog.findChild<QPushButton*>(QStringLiteral("savedFileDone"))->click();
        QVERIFY(!dialog.isVisible());
        QCOMPARE(output->width(), 63);
        QCOMPARE(output->height(), 35);
    }

    void unexpectedOutputFileSurvivesAWriteWithoutOverwriteConsent() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-conflict-XXXXXX")));
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("expected.png"));
        QVERIFY(writePreparedSaveExport(path, QByteArrayLiteral("first file"), false).isEmpty());
        QVERIFY(!writePreparedSaveExport(path, QByteArrayLiteral("unexpected overwrite"), false).isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArrayLiteral("first file"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("expected.png")});
    }

    void pdfPaginationUsesMatchingPreviewAndPageContent() {
        swooframe::contracts::ImageBuffer image(96, 430);
        image.fillRgba(20, 126, 211, 255);
        const QImage view(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
        SavePdfOptions options;
        options.paginated = true;
        const auto plan = planSavePdf(view, options);
        QVERIFY(plan);
        QVERIFY(plan->canPaginate);
        QVERIFY(plan->pageCount > 1);
        QCOMPARE(plan->slice(plan->pageCount - 1).bottom(), image.height() - 1);
        QCOMPARE(plan->target(0, true).top(), plan->content.top());
        const auto preview = renderSavePdfPreview(view, *plan);
        QVERIFY(!preview.isNull());
        QCOMPARE(preview.pixelColor(preview.width() / 2, preview.height() / 2), QColor(20, 126, 211));

        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("save-pdf-XXXXXX")));
        QVERIFY(dir.isValid());
        OverlaySaveDialog dialog(image, {}, dir.path());
        dialog.openForSettings();
        dialog.filenameEdit()->setText(QStringLiteral("pages"));
        dialog.formatCombo()->setCurrentIndex(dialog.formatCombo()->findData(QStringLiteral("pdf")));
        auto* pages = dialog.findChild<QComboBox*>(QStringLiteral("savePdfPagination"));
        auto* pagePreview = dialog.findChild<QSpinBox*>(QStringLiteral("savePdfPreviewPage"));
        QVERIFY(pages && pagePreview);
        QTRY_VERIFY(pages->isVisible());
        pages->setCurrentIndex(1);
        QTRY_VERIFY(pagePreview->isVisible());
        QCOMPARE(pagePreview->maximum(), plan->pageCount);
        pagePreview->setValue(plan->pageCount);
        QTRY_VERIFY(dialog.saveButton()->isEnabled());
        QVERIFY(dialog.saveToTargetPath());
        QTRY_VERIFY(!dialog.savedFilePath().isEmpty());
        QFile pdf(dir.filePath(QStringLiteral("pages.pdf")));
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        const auto bytes = pdf.readAll();
        QVERIFY(bytes.startsWith("%PDF-"));
        QVERIFY(bytes.contains("/Count " + QByteArray::number(plan->pageCount)));
    }
};

QTEST_MAIN(SaveExportTest)
#include "test_ui_save_export.moc"
