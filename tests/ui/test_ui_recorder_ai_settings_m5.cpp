#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>
#include <QListWidget>
#include <QRadioButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QWheelEvent>

#include "swooframe/fakes/fake_ai_toolbox.hpp"
#include "swooframe/fakes/fake_screen_recorder.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "swooframe/fakes/fake_translator_service.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/workflows/recorder_hud_window.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"

Q_DECLARE_METATYPE(swooframe::contracts::RecorderState)
Q_DECLARE_METATYPE(swooframe::contracts::RecordStats)

namespace {

swooframe::contracts::ImageBuffer makeSampleImageBuffer(int w, int h) {
    swooframe::contracts::ImageBuffer buf(w, h);
    for (int y = 0; y < h; ++y) {
        uint8_t* row = buf.rowPtr(y);
        for (int x = 0; x < w; ++x) {
            row[x * 4 + 0] = static_cast<uint8_t>((x * 5) % 255);
            row[x * 4 + 1] = static_cast<uint8_t>((y * 7) % 255);
            row[x * 4 + 2] = 190;
            row[x * 4 + 3] = 255;
        }
    }
    return buf;
}

QString readUtf8TextFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll());
}

}  // namespace

class RecorderAiSettingsM5SuiteTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(assets);
        qRegisterMetaType<swooframe::contracts::RecorderState>();
        qRegisterMetaType<swooframe::contracts::RecordStats>();
    }

    void testRecorderHudCountdownAudioCameraPipPauseResumeAndSave() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        swooframe::fakes::FakeScreenRecorder fakeRecorder;
        swooframe::fakes::FakeSettingsStore fakeStore;
        swooframe::contracts::SettingsData cfg{};
        cfg.capture_directory = tempDir.path().toStdString();
        cfg.record_fps = 30;

        swooframe::ui::RecorderHudWindow hud({50, 40, 320, 220}, cfg, &fakeRecorder, &fakeStore);
        const QString outMp4 = tempDir.filePath(QStringLiteral("m5_demo_record.mp4"));
        hud.setOutputFilePath(outMp4);

        // Toggle circular camera PiP preview on region overlay
        hud.cameraPipButton()->setChecked(true);
        QVERIFY(hud.regionOverlay() != nullptr);
        auto* camera = hud.findChild<swooframe::ui::RecorderCameraOverlay*>();
        QVERIFY(camera);
        QVERIFY(camera->hasFrame());
        hud.regionOverlay()->show();
        QVERIFY(!hud.regionOverlay()->grab().isNull());

        // The countdown transitions into Recording on its own.
        QVERIFY(hud.beginCountdown(1));
        QCOMPARE(hud.recorderState(), swooframe::contracts::RecorderState::Countdown);
        QCOMPARE(hud.countdownRemaining(), 1);
        QVERIFY(!hud.grab().isNull());
        QTRY_COMPARE(hud.recorderState(), swooframe::contracts::RecorderState::Recording);
        QVERIFY(hud.findChild<QPushButton*>(QStringLiteral("PixRecordPauseButton"))->isEnabled());

        // Pause and Resume
        QVERIFY(hud.togglePauseResume());
        QCOMPARE(hud.recorderState(), swooframe::contracts::RecorderState::Paused);
        QVERIFY(hud.togglePauseResume());
        QCOMPARE(hud.recorderState(), swooframe::contracts::RecorderState::Recording);
        QVERIFY(hud.lastStats().encodedFrames >= 60);

        // Finalize recording and verify media file written in D: sandbox temp dir
        QSignalSpy saveSpy(&hud, &swooframe::ui::RecorderHudWindow::recordingSaved);
        QVERIFY(hud.stopAndFinalize());
        QTRY_COMPARE(saveSpy.count(), 1);
        QCOMPARE(hud.recorderState(), swooframe::contracts::RecorderState::Idle);
        QFileInfo outInfo(outMp4);
        QVERIFY(outInfo.exists());
        QVERIFY(outInfo.size() > 0);
    }

    void testRecordingEscapeAndManualSaveRetryKeepTheStoppedClip() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        swooframe::fakes::FakeScreenRecorder recorder;
        swooframe::contracts::SettingsData cfg;
        cfg.capture_directory = temp.path().toStdString();
        cfg.record_exit_after_encode = false;
        cfg.save_quick_recording_template = "record_%width%.mp4";
        swooframe::ui::RecorderHudWindow hud({50, 40, 320, 220}, cfg, &recorder);
        using swooframe::contracts::RecorderState;
        QSignalSpy cancelled(&hud, &swooframe::ui::RecorderHudWindow::cancelled);
        QVERIFY(hud.beginCountdown(3));
        QTest::keyClick(&hud, Qt::Key_Escape);
        QCOMPARE(hud.recorderState(), RecorderState::Idle);
        QCOMPARE(cancelled.count(), 0);
        QVERIFY(hud.isVisible());

        int attempts = 0;
        QString suggested;
        const auto destination = temp.filePath(QStringLiteral("recovered.webp"));
        hud.setSavePathPicker([&](QWidget*, const QString& path, const QString&) {
            suggested = path;
            return ++attempts == 1 ? QString{} : destination;
        });
        QVERIFY(hud.beginCountdown(0));
        QVERIFY(hud.stopAndFinalize());
        QCOMPARE(attempts, 1);
        QCOMPARE(QFileInfo(suggested).fileName(), QStringLiteral("record_320.mp4"));
        QCOMPARE(hud.recorderState(), RecorderState::Idle);
        QVERIFY(hud.stopSaveButton()->isEnabled());
        QVERIFY(!QFileInfo::exists(destination));

        QSignalSpy saved(&hud, &swooframe::ui::RecorderHudWindow::recordingSaved);
        QVERIFY(hud.exportManual());
        QTRY_COMPARE(saved.count(), 1);
        QCOMPARE(saved.first().at(0).toString(), destination);
        QVERIFY(!saved.first().at(2).toBool());
        QVERIFY(QFileInfo::exists(destination));
        QVERIFY(hud.isVisible());
        QTest::keyClick(&hud, Qt::Key_Escape);
        QCOMPARE(cancelled.count(), 1);
        QVERIFY(hud.isSessionClosed());
    }

    void testQuickRecordingResolvesTemplateAndAddsNumericSuffix() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        swooframe::fakes::FakeScreenRecorder recorder;
        swooframe::contracts::SettingsData cfg;
        cfg.capture_directory = temp.path().toStdString();
        cfg.save_quick_recording_enabled = true;
        cfg.save_quick_recording_conflict = 1;
        cfg.save_quick_recording_template = "video_%height%.gif";
        const auto original = temp.filePath(QStringLiteral("video_220.webp"));
        QFile existing(original);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write("prior"), 5);
        existing.close();
        cfg.record_format = "webp";
        swooframe::ui::RecorderHudWindow hud({50, 40, 320, 220}, cfg, &recorder);
        QVERIFY(hud.beginCountdown(0));
        QSignalSpy saved(&hud, &swooframe::ui::RecorderHudWindow::recordingSaved);
        QVERIFY(hud.stopAndFinalize());
        QTRY_COMPARE(saved.count(), 1);
        QCOMPARE(QFileInfo(saved.first().at(0).toString()).fileName(), QStringLiteral("video_220_1.webp"));
        QVERIFY(saved.first().at(2).toBool());
        QVERIFY(hud.isSessionClosed());
        QVERIFY(existing.open(QIODevice::ReadOnly));
        QCOMPARE(existing.readAll(), QByteArray("prior"));
    }

    void testAiToolboxTableXlsxDocumentMarkdownAndFormulaSvgLatex() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        swooframe::fakes::FakeSettingsStore fakeStore;
        swooframe::contracts::SettingsData cfg{};

        swooframe::ui::TableMarkdownDialog dlg(
            makeSampleImageBuffer(280, 160),
            swooframe::ui::AiRecognitionMode::Table,
            cfg,
            std::make_shared<swooframe::fakes::FakeAiToolboxService>(),
            &fakeStore);
        dlg.show();
        QVERIFY(!dlg.grab().isNull());

        // 1. Table recognition grid edit + XLSX / CSV export
        QTRY_COMPARE(dlg.tableWidget()->rowCount(), 2);
        QCOMPARE(dlg.tableWidget()->columnCount(), 2);
        dlg.tableWidget()->item(1, 1)->setText(QStringLiteral("Native Qt6"));
        QVERIFY(dlg.copyPrimaryContent().contains(QStringLiteral("Native Qt6")));

        const QString xlsxPath = tempDir.filePath(QStringLiteral("table_out.xlsx"));
        const QString csvPath = tempDir.filePath(QStringLiteral("table_out.csv"));
        QVERIFY(dlg.exportTableToXlsx(xlsxPath));
        QVERIFY(dlg.exportTableToCsv(csvPath));

        QFile xlsxFile(xlsxPath);
        QVERIFY(xlsxFile.open(QIODevice::ReadOnly));
        const QByteArray xlsxBytes = xlsxFile.readAll();
        QVERIFY(xlsxBytes.startsWith("PK\x03\x04"));
        QVERIFY(readUtf8TextFile(csvPath).contains(QStringLiteral("Native Qt6")));

        // 2. Document recognition Markdown editor/preview toggle + .docx / .md export
        dlg.setRecognitionMode(swooframe::ui::AiRecognitionMode::Document);
        QTRY_VERIFY(dlg.markdownEditor()->toPlainText().contains(QStringLiteral("Swooframe Document")));
        dlg.setMarkdownPreviewVisible(true);
        QVERIFY(dlg.isMarkdownPreviewVisible());
        QVERIFY(!dlg.grab().isNull());

        const QString docxPath = tempDir.filePath(QStringLiteral("doc_out.docx"));
        QVERIFY(dlg.exportDocumentToFile(docxPath, swooframe::contracts::DocumentExportFormat::Docx));
        QVERIFY(QFileInfo::exists(docxPath));

        // 3. Formula recognition SVG card + LaTeX / MathML copy + .svg export
        dlg.setRecognitionMode(swooframe::ui::AiRecognitionMode::Formula);
        QTRY_COMPARE(dlg.latexEditor()->toPlainText(), QStringLiteral("E = mc^2"));
        QVERIFY(!dlg.formulaCard()->grab().isNull());
        QVERIFY(dlg.copyFormulaMathMl().contains(QStringLiteral("<math>")));

        const QString svgPath = tempDir.filePath(QStringLiteral("formula_out.svg"));
        QVERIFY(dlg.exportFormulaToSvg(svgPath));
        QVERIFY(readUtf8TextFile(svgPath).contains(QStringLiteral("<svg")));
    }

    void testSettingsCenterAllFieldsConnectivitySystemIntegrationAndUpdateDialog() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        swooframe::fakes::FakeSettingsStore fakeStore;
        swooframe::fakes::FakeTranslatorService fakeTranslator;
        swooframe::fakes::FakeSystemIntegration fakeSys;
        swooframe::fakes::FakeUpdateCoordinator fakeUpdater;
        swooframe::contracts::SettingsData cfg{};

        swooframe::ui::SettingsDialogShell shell(cfg, &fakeStore, &fakeTranslator, &fakeSys, &fakeUpdater);
        shell.show();

        const QStringList pages{QStringLiteral("系统"), QStringLiteral("外观"), QStringLiteral("截图"),
            QStringLiteral("标注"), QStringLiteral("贴图"), QStringLiteral("保存"),
            QStringLiteral("快捷键/动作"), QStringLiteral("鼠标"), QStringLiteral("导出/导入")};
        QCOMPARE(shell.pageCount(), pages.size());
        QCOMPARE(shell.currentPageIndex(), 0);
        QCOMPARE(shell.findChild<QWidget*>(QStringLiteral("settingsSidebar"))->width(), 153);
        QVERIFY(shell.boundFieldCount() >= std::size_t(160));
        for (int i = 0; i < shell.pageCount(); ++i) {
            QCOMPARE(shell.navigationList()->item(i)->text(), pages[i]);
            QVERIFY(!shell.navigationList()->item(i)->icon().isNull());
            auto* page = qobject_cast<QScrollArea*>(shell.pagesStack()->widget(i));
            QVERIFY(page && page->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
            QVERIFY(!page->findChildren<swooframe::ui::GlassCard*>().isEmpty());
            shell.setCurrentPageIndex(i);
            QCOMPARE(shell.currentPageIndex(), i);
            QVERIFY(!shell.grab().isNull());
        }

        // Settings persist, and AI presets update both the endpoint and model.
        auto* opacitySpin = shell.fieldControl<QSpinBox>("pin_default_opacity");
        auto* hotkeyEdit = shell.fieldControl<QLineEdit>("capture_hotkey");
        auto* presetCombo = shell.fieldControl<QComboBox>("ai_api_preset");
        QVERIFY(opacitySpin && hotkeyEdit && presetCombo);

        opacitySpin->setValue(75);
        hotkeyEdit->setText(QStringLiteral("Ctrl+Shift+A"));
        const int dsIdx = presetCombo->findData(QStringLiteral("deepseek"));
        QVERIFY(dsIdx >= 0);
        presetCombo->setCurrentIndex(dsIdx);

        QCOMPARE(shell.currentSettings().pin_default_opacity, 75);
        QCOMPARE(shell.currentSettings().capture_hotkey, std::string("Ctrl+Shift+A"));
        QCOMPARE(shell.currentSettings().ai_api_base_url, std::string("https://api.deepseek.com/v1"));
        QCOMPARE(fakeStore.saveCount(), 0);
        QCOMPARE(fakeStore.current().pin_default_opacity, 75);

        const QString pixconfPath = tempDir.filePath(QStringLiteral("backup.pixconf"));
        QVERIFY(shell.exportPixconfFile(pixconfPath, false));
        QVERIFY(readUtf8TextFile(pixconfPath).contains(QStringLiteral("Ctrl+Shift+A")));

        // Restore all defaults resets fields back to SettingsData{}
        shell.restoreAllDefaults();
        QCOMPARE(shell.currentSettings().pin_default_opacity, 100);
        QCOMPARE(shell.currentSettings().capture_hotkey, std::string("Ctrl+1"));

        // 3. The footer shows the translated sample or the provider's error.
        shell.probeConnectivityButton()->click();
        QCOMPARE(shell.connectivityStatusLabel()->parentWidget(), &shell);
        QCOMPARE(shell.connectivityStatusLabel()->text(),
                 QStringLiteral("连接成功 · 5 ms · Connected to fake provider (%1)")
                     .arg(QString::fromStdString(shell.currentSettings().translate_target_lang)));
        fakeTranslator.setSimulateConnectivityOk(false);
        shell.probeConnectivityButton()->click();
        QCOMPARE(shell.connectivityStatusLabel()->text(), QStringLiteral("Simulated connectivity error"));

        // 4. Windows system integration: autorun, Explorer context menu, and restart-as-admin
        auto* autorunCb = shell.fieldControl<QCheckBox>("run_after_boot");
        auto* ctxCombo = shell.fieldControl<QComboBox>("explorer_context_menu_mode");
        QVERIFY(autorunCb && ctxCombo);
        autorunCb->setChecked(true);
        QVERIFY(fakeSys.isAutorunEnabled());
        ctxCombo->setCurrentIndex(ctxCombo->findData(2));
        QCOMPARE(fakeSys.explorerContextMenuMode(), 2);

        shell.restartAdminButton()->click();
        QVERIFY(fakeSys.restartRequested());

        // 5. Update check & transactional update progress dialog with SHA-256 verification
        shell.checkUpdateButton()->click();
        QVERIFY(shell.updateStatusLabel()->text().contains(QStringLiteral("最新版本")));

        swooframe::contracts::ReleaseInfo offer;
        offer.updateAvailable = true;
        offer.currentVersion = "2.0.0";
        offer.latestVersion = "2.1.0";
        offer.releaseNotes = "Native ThinLTO optimization & HDR capture improvements";
        offer.assetSizeBytes = 1024;

        auto* updDlg = shell.openUpdateProgressDialog(offer);
        QVERIFY(updDlg != nullptr);
        QVERIFY(!updDlg->grab().isNull());
        const QString stagedExe = tempDir.filePath(QStringLiteral("Swooframe-Setup-2.1.0-x64.exe"));
        QVERIFY(updDlg->runDownloadAndStage(stagedExe));
        QCOMPARE(updDlg->progressBar()->value(), 100);
        QVERIFY(updDlg->isSha256Verified());
        QVERIFY(updDlg->isStagedForInstall());
        QVERIFY(updDlg->sha256Badge()->text().contains(QStringLiteral("SHA-256 校验通过")));
        updDlg->close();
    }

    void testSettingsAppearanceAndTrayControlMatchPython() {
        const auto scrollOn = [](QWidget* widget) {
            QWheelEvent wheel(QPointF(5, 5), widget->mapToGlobal(QPoint(5, 5)), {}, QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
            QApplication::sendEvent(widget, &wheel);
        };
        swooframe::contracts::SettingsData cfg;
        cfg.glass_effect = "acrylic";
        swooframe::ui::SettingsDialogShell shell(cfg);
        shell.setCurrentPageIndex(1);
        shell.show();
        auto* tray = shell.findFieldWidget("tray_icon_mode");
        QVERIFY(tray);
        const auto options = tray->findChildren<QRadioButton*>();
        QCOMPARE(options.size(), 4);
        QCOMPARE(options[0]->text(), QStringLiteral("自动"));
        QCOMPARE(options[1]->text(), QStringLiteral("彩色"));
        QCOMPARE(options[2]->text(), QStringLiteral("纯色"));
        QCOMPARE(options[3]->text(), QStringLiteral("隐藏"));
        QVERIFY(options[1]->isChecked());
        QVERIFY(!shell.findFieldWidget("tray_icon_color")->isEnabled());
        scrollOn(options[1]);
        QCOMPARE(shell.currentSettings().tray_icon_mode, std::string("src"));
        options[2]->click();
        QCOMPARE(shell.currentSettings().tray_icon_mode, std::string("color"));
        QVERIFY(shell.findFieldWidget("tray_icon_color")->isEnabled());

        auto* material = shell.fieldControl<QComboBox>("glass_effect");
        QCOMPARE(material->count(), 2);
        material->setFocus();
        scrollOn(material);
        QCOMPARE(material->currentData().toString(), QStringLiteral("liquid"));
        QCOMPARE(shell.currentSettings().glass_effect, std::string("acrylic"));
        material->setCurrentIndex(material->findData(QStringLiteral("solid")));
        QCOMPARE(shell.glassEffect(), QStringLiteral("solid"));
        auto* theme = shell.fieldControl<QComboBox>("theme_mode");
        theme->setCurrentIndex(theme->findData(1));
        QVERIFY(shell.property("effectiveDarkMode").toBool());
        auto* sidebar = shell.findChild<QWidget*>(QStringLiteral("settingsSidebar"));
        QVERIFY(sidebar && sidebar->styleSheet().contains(QStringLiteral("#17202d")));
        for (auto* card : shell.findChildren<swooframe::ui::GlassCard*>()) QCOMPARE(card->glassEffect(), QStringLiteral("solid"));

        cfg.theme_mode = 0;
        cfg.glass_effect = "liquid";
        shell.applyExternalSettings(cfg);
        QVERIFY(!shell.property("effectiveDarkMode").toBool());
        QVERIFY(sidebar->styleSheet().contains(QStringLiteral("rgba(255,255,255,138)")));
        QCOMPARE(shell.glassEffect(), QStringLiteral("liquid"));
        QVERIFY(options[1]->isChecked());
        QCOMPARE(shell.currentSettings().tray_icon_mode, std::string("src"));

        shell.setCurrentPageIndex(5);
        auto* templateEdit = shell.fieldControl<QLineEdit>("save_manual_template");
        auto* preview = shell.findChild<QLineEdit*>(QStringLiteral("save_manual_template_preview"));
        QVERIFY(templateEdit && preview && preview->isReadOnly());
        QVERIFY(preview->text().endsWith(QStringLiteral(".png")));
        templateEdit->setText(QStringLiteral("capture.webp"));
        QCOMPARE(preview->text(), QStringLiteral("capture.webp"));
        auto* format = templateEdit->findChild<QComboBox*>(QStringLiteral("imageFormatPicker"));
        QVERIFY(format);
        QCOMPARE(format->currentText(), QStringLiteral(".webp"));
        format->setCurrentIndex(format->findText(QStringLiteral(".tiff")));
        QCOMPARE(templateEdit->text(), QStringLiteral("capture.tiff"));
        QCOMPARE(preview->text(), QStringLiteral("capture.tiff"));
        QCOMPARE(shell.currentSettings().save_manual_template, std::string("capture.tiff"));
        auto* flags = shell.fieldControl<QComboBox>("save_after_actions");
        QVERIFY(flags);
        const int saveCount = shell.currentSettings().save_after_actions;
        scrollOn(flags);
        QCOMPARE(shell.currentSettings().save_after_actions, saveCount);
    }

    void testPackagingScriptsAndNsisAutorunRollbackInvariants() {
        const QDir repoRoot(QDir(QString::fromUtf8(QT_TESTCASE_SOURCEDIR)).filePath(QStringLiteral("../..")));
        const QString nsiText = readUtf8TextFile(repoRoot.filePath(QStringLiteral("packaging/installer.nsi")));
        const QString nshText = readUtf8TextFile(repoRoot.filePath(QStringLiteral("packaging/update_transaction.nsh")));
        const QString stagePs1 = readUtf8TextFile(repoRoot.filePath(QStringLiteral("packaging/stage-release.ps1")));

        QVERIFY(!nsiText.isEmpty());
        QVERIFY(!nshText.isEmpty());
        QVERIFY(!stagePs1.isEmpty());

        // Official kingfisher icon, bidirectional autorun sync, and upgrade autorun auto-detection
        QVERIFY(nsiText.contains(QStringLiteral("assets\\icons\\swooframe.ico")));
        QVERIFY(nsiText.contains(QStringLiteral("SecAutorun")));
        QVERIFY(nsiText.contains(QStringLiteral("--internal-sync-installer-autorun 1")));
        QVERIFY(nsiText.contains(QStringLiteral("--internal-sync-installer-autorun 0")));
        QVERIFY(nsiText.contains(QStringLiteral("CheckSettingsFileAutorun")));

        // Atomic update backup, startup health probe, and rollback preserving user settings.json
        QVERIFY(nshText.contains(QStringLiteral("PrepareAppUpdate")));
        QVERIFY(nshText.contains(QStringLiteral("RestoreAppUpdate")));
        QVERIFY(nshText.contains(QStringLiteral("CheckUpdatedStartup")));
        QVERIFY(nshText.contains(QStringLiteral("--update-health")));

        // Minimal windeployqt trimming and SHA-256 manifest generation
        QVERIFY(stagePs1.contains(QStringLiteral("--no-translations")));
        QVERIFY(stagePs1.contains(QStringLiteral("--no-opengl-sw")));
        QVERIFY(stagePs1.contains(QStringLiteral("SHA256SUMS.txt")));
    }
};

QTEST_MAIN(RecorderAiSettingsM5SuiteTest)
#include "test_ui_recorder_ai_settings_m5.moc"
