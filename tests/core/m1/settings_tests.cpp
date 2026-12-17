#include <gtest/gtest.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#endif

#include "hkcu_integration_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe;
using Path = std::filesystem::path;

Path pathFromQt(const QString& path) {
#ifdef _WIN32
    return Path(path.toStdWString());
#else
    return Path(path.toStdString());
#endif
}

QByteArray readFile(const QString& name) {
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

class SettingsTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(dir_.isValid());
        qputenv("SWOOFRAME_DATA_DIR", dir_.path().toUtf8());
        settings_ = core::createSettingsStore();
    }

    void TearDown() override {
        if (previous_.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", previous_);
    }

    Path path(const QString& name) const { return pathFromQt(dir_.filePath(name)); }

    void writeFile(const QString& name, const QByteArray& bytes) {
        QFile file(dir_.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_EQ(file.write(bytes), bytes.size());
    }

    QByteArray contents(const QString& name) const { return readFile(dir_.filePath(name)); }

    const QByteArray previous_ = qgetenv("SWOOFRAME_DATA_DIR");
    QTemporaryDir dir_{QDir(QDir::tempPath()).filePath("swooframe-m1-XXXXXX")};
    std::unique_ptr<contracts::ISettingsStore> settings_;
};

TEST_F(SettingsTest, DefaultSnapshotMatchesAllPackagedFields) {
    ASSERT_TRUE(settings_->load().ok);
    EXPECT_EQ(settings_->current(), settings_->defaults());
    const auto saved = settings_->save(settings_->defaults());
    ASSERT_TRUE(saved.ok) << saved.errorMessage;
    EXPECT_TRUE(saved.warnings.empty());
    const auto actual = QJsonDocument::fromJson(contents("settings.json")).object();
    const auto expected = QJsonDocument::fromJson(readFile(SWOOFRAME_DEFAULTS_FILE)).object();
    ASSERT_EQ(expected.size(), 242);
    EXPECT_EQ(actual, expected);
}

TEST_F(SettingsTest, MigratesLegacyBooleanAndKeepsUnrecognizedSettings) {
    writeFile("settings.json", R"({"element_detection":true,"save_quality":123,"run_after_boot":true,
        "theme_font":"Microsoft YaHei UI","later":{"value":7},"pin_default_opacity":"invalid"})");
    const auto loaded = settings_->load();
    ASSERT_TRUE(loaded.ok);
    EXPECT_EQ(loaded.warnings.size(), 2u);
    auto data = settings_->current();
    EXPECT_EQ(data.element_detection, 2);
    EXPECT_EQ(data.save_quality, 100);
    EXPECT_TRUE(data.run_after_boot);
    EXPECT_EQ(data.pin_default_opacity, 100);
    data.save_quality = 0;
    EXPECT_TRUE(settings_->save(data).ok);
    const auto saved = QJsonDocument::fromJson(contents("settings.json")).object();
    EXPECT_EQ(saved.value("later").toObject().value("value").toInt(), 7);
    EXPECT_EQ(saved.value("save_quality").toInt(-1), 0);
    EXPECT_EQ(QDir(dir_.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);
}

TEST_F(SettingsTest, ImportRestoresDefaultsAndProtectsLocalValues) {
    auto data = settings_->defaults();
    data.theme_mode = 1;
    data.save_quality = 80;
    data.run_after_boot = true;
    data.capture_directory = path("captures").string();
    data.ai_api_key = "local-secret";
    ASSERT_TRUE(settings_->save(data).ok);
    writeFile("old.pixconf", R"({
        "Appearance.ThemeMode":{"t":10},
        "Appearance.Theme Color":{"t":10,"v":"4279312947"},
        "Appearance.ThemeFont":{"v":"Arial"},
        "Appearance.ThemeFont#s.win":{"v":"Segoe UI"},
        "Appearance.ThemeFont#s.mac":{"v":"Ignored"},
        "capture_directory":{"v":"outside"},
        "System.Run After Boot":{"v":false},
        "ai_api_key":{"v":"incoming-secret"}
    })");
    const auto result = settings_->importPixconf(path("old.pixconf"));
    ASSERT_TRUE(result.ok) << result.errorMessage;
    const auto updated = settings_->current();
    EXPECT_EQ(updated.theme_mode, 0);
    EXPECT_EQ(updated.theme_color, "#ff112233");
    EXPECT_EQ(updated.theme_font, "Segoe UI");
    EXPECT_EQ(updated.save_quality, 80);
    EXPECT_EQ(updated.capture_directory, data.capture_directory);
    EXPECT_TRUE(updated.run_after_boot);
    EXPECT_EQ(updated.ai_api_key, "local-secret");
    EXPECT_FALSE(contents("settings-before-import.json").contains("local-secret"));
    EXPECT_FALSE(contents("settings.json").isEmpty());
}

TEST_F(SettingsTest, ExportRedactsSecretAndPortableFieldsRoundTrip) {
    auto data = settings_->defaults();
    data.record_fps = 60;
    data.save_quality = 35;
    data.mark_toolbar_buttons = "mosaic,serial+geometry,eraser+spotlight";
    data.ai_api_key = "test-secret";
    data.network_proxy = R"({"type":3,"host":"example.test","port":8080,"username":"u","password":"proxy-secret"})";
    data.run_after_boot = true;
    ASSERT_TRUE(settings_->save(data).ok);
    ASSERT_TRUE(settings_->exportPixconf(path("portable.pixconf")).ok);
    const auto portable = contents("portable.pixconf");
    EXPECT_FALSE(portable.contains("test-secret"));
    EXPECT_FALSE(portable.contains("proxy-secret"));
    EXPECT_FALSE(portable.contains("System.Run After Boot"));

    ASSERT_TRUE(settings_->exportPixconf(path("local.pixconf"), {.includeSystemLocal = true}).ok);
    const auto local = contents("local.pixconf");
    EXPECT_TRUE(local.contains("example.test"));
    EXPECT_FALSE(local.contains("proxy-secret"));
    EXPECT_TRUE(local.contains("System.Run After Boot"));

    ASSERT_TRUE(settings_->save(settings_->defaults()).ok);
    ASSERT_TRUE(settings_->importPixconf(path("portable.pixconf")).ok);
    EXPECT_EQ(settings_->current().record_fps, 60);
    EXPECT_EQ(settings_->current().save_quality, 35);
    EXPECT_EQ(settings_->current().mark_toolbar_buttons, data.mark_toolbar_buttons);
    EXPECT_FALSE(settings_->current().run_after_boot);
    ASSERT_TRUE(settings_->importPixconf(path("local.pixconf"), {.applySystemLocal = true}).ok);
    EXPECT_TRUE(settings_->current().run_after_boot);
    EXPECT_EQ(settings_->current().network_proxy.find("proxy-secret"), std::string::npos);
}

TEST_F(SettingsTest, StagedAppearanceProfilePreservesToolbarLayoutAndLocalExtensions) {
    writeFile("settings.json", R"({"theme_mode":1,"glass_effect":"acrylic",
        "mark_toolbar_buttons":"text+mosaic,geometry","capture_function_buttons":"copy:0,save:1,ocr:2",
        "future_ui":{"option":7}})");
    ASSERT_TRUE(settings_->load().ok);
    const auto original = contents("settings.json");
    const auto before = settings_->current();
    ASSERT_EQ(before.glass_effect, "acrylic");
    ASSERT_EQ(before.mark_toolbar_buttons, "text+mosaic,geometry");
    ASSERT_EQ(before.capture_function_buttons, "copy:0,save:1,ocr:2");
    writeFile("appearance.pixconf", R"({
        "Appearance.ThemeMode":{"v":2},"Appearance.ToolBarIconSize":{"v":0},
        "Appearance.Theme Color":{"v":"2148606515"},"Appearance.ThemeFont#s.win":{"v":"Segoe UI"}
    })");
    ASSERT_TRUE(settings_->stageImport(path("appearance.pixconf")).ok);
    auto expected = before;
    expected.theme_mode = 2;
    expected.toolbar_icon_size = 0;
    expected.theme_color = "#80112233";
    expected.theme_font = "Segoe UI";
    EXPECT_EQ(settings_->current(), expected);
    ASSERT_TRUE(settings_->exportPixconf(path("edited.pixconf")).ok);
    EXPECT_EQ(contents("settings.json"), original);

    ASSERT_TRUE(settings_->stageImport(path("settings-before-import.json")).ok);
    EXPECT_EQ(settings_->current(), before);
    ASSERT_TRUE(settings_->commit().ok);
    EXPECT_EQ(contents("settings.json"), original);
    ASSERT_TRUE(settings_->save(settings_->defaults()).ok);
    ASSERT_TRUE(settings_->importPixconf(path("edited.pixconf")).ok);
    auto reader = core::createSettingsStore();
    ASSERT_TRUE(reader->load().ok);
    EXPECT_EQ(reader->current(), expected);
    const auto saved = QJsonDocument::fromJson(contents("settings.json")).object();
    EXPECT_EQ(saved.value("future_ui").toObject().value("option").toInt(), 7);
}

TEST_F(SettingsTest, InvalidAppearanceImportCannotPartiallyReplaceLiveEdits) {
    auto live = settings_->defaults();
    live.theme_mode = 1;
    live.glass_effect = "solid";
    live.toolbar_icon_size = 2;
    ASSERT_TRUE(settings_->stage(live).ok);
    writeFile("invalid.pixconf", R"({"Appearance.ThemeMode":{"v":0},
        "Appearance.Theme Color":{"v":"4294967296"},"glass_effect":{"v":"liquid"}})");
    EXPECT_FALSE(settings_->stageImport(path("invalid.pixconf")).ok);
    EXPECT_EQ(settings_->current(), live);
    EXPECT_FALSE(QFile::exists(dir_.filePath("settings-before-import.json")));
    EXPECT_FALSE(QFile::exists(dir_.filePath("settings.json")));
    ASSERT_TRUE(settings_->commit().ok);
    ASSERT_TRUE(settings_->load().ok);
    EXPECT_EQ(settings_->current(), live);
}

TEST_F(SettingsTest, LegacyHdrChoiceTransfersWithoutOptingIntoHostSettings) {
    writeFile("hdr.pixconf", R"({
        "Screenshot.HDRScreenshotFilter":{"v":3},
        "System.Run After Boot":{"v":true},
        "ai_api_key":{"v":"foreign-key"}
    })");
    ASSERT_TRUE(settings_->importPixconf(path("hdr.pixconf")).ok);
    EXPECT_EQ(settings_->current().capture_hdr_filter, 3);
    EXPECT_FALSE(settings_->current().run_after_boot);
    EXPECT_TRUE(settings_->current().ai_api_key.empty());
    ASSERT_TRUE(settings_->exportPixconf(path("out.pixconf")).ok);
    const auto profile = QJsonDocument::fromJson(contents("out.pixconf")).object();
    EXPECT_EQ(profile.value("Screenshot.HDRScreenshotFilter").toObject().value("v").toInt(), 3);
    writeFile("reset.pixconf", R"({"Screenshot.HDRScreenshotFilter":{"t":55}})");
    ASSERT_TRUE(settings_->importPixconf(path("reset.pixconf")).ok);
    EXPECT_EQ(settings_->current().capture_hdr_filter, 2);
}

TEST_F(SettingsTest, ProjectBackupsRestoreSavePathsAndTemplatesButKeepLocalCredentials) {
    auto data = settings_->defaults();
    data.capture_directory = path("photos").string();
    data.save_manual_template = "manual.png";
    data.save_auto_template = "auto.png";
    data.save_quick_template = "quick.png";
    data.save_quick_recording_template = "movie.mp4";
    data.capture_hdr_filter = 3;
    data.ai_api_key = "fixture-key";
    data.network_proxy = R"({"type":3,"host":"example.test","port":8080,"username":"u","password":"proxy-secret"})";
    data.run_after_boot = true;
    ASSERT_TRUE(settings_->save(data).ok);
    ASSERT_TRUE(settings_->exportPixconf(path("old.json")).ok);
    const auto profile = contents("old.json");
    EXPECT_FALSE(profile.contains("fixture-key"));
    EXPECT_FALSE(profile.contains("proxy-secret"));
    EXPECT_TRUE(profile.contains("example.test"));
    auto current = settings_->defaults();
    current.save_manual_template = "before.png";
    current.ai_api_key = "my-local-key";
    ASSERT_TRUE(settings_->save(current).ok);
    ASSERT_TRUE(settings_->importPixconf(path("old.json")).ok);
    const auto imported = settings_->current();
    EXPECT_EQ(imported.capture_directory, data.capture_directory);
    EXPECT_EQ(imported.capture_hdr_filter, 3);
    EXPECT_EQ(imported.save_manual_template, "manual.png");
    EXPECT_EQ(imported.save_auto_template, "auto.png");
    EXPECT_EQ(imported.save_quick_template, "quick.png");
    EXPECT_EQ(imported.save_quick_recording_template, "movie.mp4");
    EXPECT_FALSE(imported.run_after_boot);
    EXPECT_TRUE(imported.network_proxy.empty());
    EXPECT_EQ(imported.ai_api_key, "my-local-key");
    EXPECT_FALSE(contents("settings-before-import.json").contains("my-local-key"));
    ASSERT_TRUE(settings_->importPixconf(path("settings-before-import.json")).ok);
    EXPECT_EQ(settings_->current(), current);
}

TEST_F(SettingsTest, RestoringProjectBackupClearsNewlyImportedShortcuts) {
    writeFile("shortcuts.json", R"({"schema":"swooframe-settings","version":1,"settings":{
        "builtin_shortcut_overrides":"{\"capture.copy\":\"F7\"}"
    }})");
    ASSERT_TRUE(settings_->importPixconf(path("shortcuts.json")).ok);
    EXPECT_FALSE(settings_->shortcutPreferences().builtinOverrides.empty());
    ASSERT_TRUE(settings_->importPixconf(path("settings-before-import.json")).ok);
    EXPECT_TRUE(settings_->shortcutPreferences().builtinOverrides.empty());
}

TEST_F(SettingsTest, StagedChangesAreLiveAndExportableBeforeCommit) {
    auto initial = settings_->defaults();
    initial.ai_api_key = "local-private";
    ASSERT_TRUE(settings_->save(initial).ok);
    const auto original = contents("settings.json");
    auto edited = initial;
    edited.capture_hdr_filter = 3;
    contracts::ShortcutPreferences keys{{}, R"({"capture.copy":"F7"})"};
    ASSERT_TRUE(settings_->stage(edited, keys).ok);
    EXPECT_EQ(settings_->current(), edited);
    EXPECT_EQ(settings_->shortcutPreferences().builtinOverrides, keys.builtinOverrides);
    EXPECT_EQ(contents("settings.json"), original);
    ASSERT_TRUE(settings_->exportPixconf(path("editing.json")).ok);
    EXPECT_TRUE(contents("editing.json").contains("F7"));
    EXPECT_FALSE(contents("editing.json").contains("local-private"));
    writeFile("import.pixconf", R"({"Screenshot.HDRScreenshotFilter":{"v":2}})");
    ASSERT_TRUE(settings_->stageImport(path("import.pixconf")).ok);
    EXPECT_EQ(settings_->current().capture_hdr_filter, 2);
    EXPECT_EQ(contents("settings.json"), original);
    const auto backup = contents("settings-before-import.json");
    EXPECT_FALSE(backup.contains("local-private"));
    EXPECT_TRUE(backup.contains("F7"));
    writeFile("broken.pixconf", R"({"Screenshot.HDRScreenshotFilter":{"v":7}})");
    EXPECT_FALSE(settings_->stageImport(path("broken.pixconf")).ok);
    EXPECT_EQ(contents("settings-before-import.json"), backup);
    EXPECT_EQ(settings_->current().capture_hdr_filter, 2);
    ASSERT_TRUE(settings_->stageImport(path("settings-before-import.json")).ok);
    EXPECT_EQ(settings_->current(), edited);
    EXPECT_EQ(contents("settings.json"), original);
    ASSERT_TRUE(settings_->commit().ok);
    auto reader = core::createSettingsStore();
    ASSERT_TRUE(reader->load().ok);
    EXPECT_EQ(reader->current(), edited);
    EXPECT_EQ(reader->shortcutPreferences().builtinOverrides, keys.builtinOverrides);
}

TEST_F(SettingsTest, RevertingEditsSkipsDiskAndFailedCommitCanBeRetried) {
    auto edited = settings_->defaults();
    edited.shortcuts_disabled = true;
    ASSERT_TRUE(settings_->stage(edited).ok);
    ASSERT_TRUE(settings_->stage(settings_->defaults(), contracts::ShortcutPreferences{}).ok);
    ASSERT_TRUE(settings_->commit().ok);
    EXPECT_FALSE(QFile::exists(dir_.filePath("settings.json")));
    QDir folder(dir_.path());
    ASSERT_TRUE(folder.mkdir("settings.json"));
    ASSERT_TRUE(settings_->stage(edited).ok);
    EXPECT_FALSE(settings_->commit().ok);
    EXPECT_EQ(settings_->current(), edited);
    ASSERT_TRUE(folder.rmdir("settings.json"));
    ASSERT_TRUE(settings_->commit().ok);
    EXPECT_TRUE(QJsonDocument::fromJson(contents("settings.json")).object().value("shortcuts_disabled").toBool());
    ASSERT_TRUE(settings_->stage(settings_->defaults()).ok);
    ASSERT_TRUE(settings_->save(edited).ok);
    ASSERT_TRUE(settings_->commit().ok);
    ASSERT_TRUE(settings_->load().ok);
    EXPECT_EQ(settings_->current(), edited);
}

TEST_F(SettingsTest, InvalidImportLeavesFileAndStoreUnchanged) {
    auto data = settings_->defaults();
    data.save_quality = 80;
    ASSERT_TRUE(settings_->save(data).ok);
    const auto before = contents("settings.json");
    for (const auto* invalid : {
        R"({"Appearance.ThemeMode":{"t":1,"v":1},"Appearance.ThemeMode":{"v":2}})",
        R"({"Appearance.ThemeMode":{"v":1,"\u0076":2}})",
        R"({"Appearance.ThemeMode":{"v":999}})",
        R"({"Appearance.ThemeMode":{"v":"2"}})",
        R"({"schema":"swooframe-settings","version":2,"settings":{}})"}) {
        writeFile("invalid.pixconf", invalid);
        EXPECT_FALSE(settings_->importPixconf(path("invalid.pixconf")).ok);
        EXPECT_EQ(settings_->current(), data);
        EXPECT_EQ(contents("settings.json"), before);
        EXPECT_FALSE(QFile::exists(dir_.filePath("settings-before-import.json")));
    }
}

TEST_F(SettingsTest, ProjectJsonExportKeepsPreviousVersionCompatible) {
    writeFile("old.json", R"({"schema":"swooframe-settings","version":1,"settings":{
        "save_quality":72,"global_shortcut_actions":"","builtin_shortcut_overrides":"{\"capture.copy\":\"Ctrl+Alt+F7\"}"}})");
    const auto imported = settings_->importPixconf(path("old.json"));
    ASSERT_TRUE(imported.ok) << imported.errorMessage;
    const auto data = settings_->current();
    ASSERT_TRUE(settings_->exportPixconf(path("project.json")).ok);
    EXPECT_FALSE(settings_->exportPixconf(path("settings.json")).ok);
    const auto project = QJsonDocument::fromJson(contents("project.json")).object();
    EXPECT_EQ(project.value("schema").toString(), QStringLiteral("swooframe-settings"));
    EXPECT_EQ(project.value("settings").toObject().value("save_quality").toInt(), 72);
    EXPECT_TRUE(project.value("settings").toObject().value("builtin_shortcut_overrides").toString().contains("F7"));
    ASSERT_TRUE(settings_->save(settings_->defaults()).ok);
    ASSERT_TRUE(settings_->importPixconf(path("project.json")).ok);
    EXPECT_EQ(settings_->current(), data);
}

TEST_F(SettingsTest, InvalidCompoundSettingsAreReportedByField) {
    auto data = settings_->defaults();
    data.mark_toolbar_buttons = "geometry+geometry";
    data.capture_function_buttons = "translate:3";
    data.save_manual_template = "out/%api_key%.png";
    std::vector<std::string> warnings;
    EXPECT_EQ(settings_->validate(data, &warnings), settings_->defaults());
    EXPECT_EQ(warnings.size(), 3u);
    writeFile("old.json", R"({"schema":"swooframe-settings","version":1,
                            "settings":{"builtin_shortcut_overrides":"{\"capture.copy\":\"Ctrl+S\"}"}})");
    EXPECT_FALSE(settings_->importPixconf(path("old.json")).ok);
    writeFile("old.json", R"({"schema":"swooframe-settings","version":1,
                            "settings":{"global_shortcut_actions":"[{\"id\":\"test\",\"name\":\"Test\",\"shortcut\":\"Ctrl+1\",\"command\":\"pin\"}]"}})");
    EXPECT_FALSE(settings_->importPixconf(path("old.json")).ok);
}

TEST_F(SettingsTest, CustomShortcutsPersistAtomicallyAndRejectCollisions) {
    auto store = core::createSettingsStore();
    ASSERT_TRUE(store->load().ok);
    contracts::ShortcutPreferences valid{
        R"([{"id":"poly","name":"Polygon","shortcut":"Ctrl+F9","command":"screenshot","variant":"polygon","enabled":true,"show_in_tray":true}])",
        R"({"capture.copy":"Ctrl+Alt+F7"})"};
    ASSERT_TRUE(store->save(store->current(), valid).ok);
    const auto saved = store->shortcutPreferences();
    EXPECT_EQ(saved.globalActions, valid.globalActions);
    EXPECT_EQ(saved.builtinOverrides, valid.builtinOverrides);

    auto collision = store->current();
    collision.capture_hotkey = "Ctrl+F9";
    EXPECT_FALSE(store->save(collision).ok);
    auto invalid = valid;
    invalid.builtinOverrides = R"({"capture.copy":"Ctrl+S"})";
    EXPECT_FALSE(store->save(store->current(), invalid).ok);

    auto reopened = core::createSettingsStore();
    ASSERT_TRUE(reopened->load().ok);
    EXPECT_EQ(reopened->current().capture_hotkey, "Ctrl+1");
    EXPECT_EQ(reopened->shortcutPreferences().globalActions, valid.globalActions);
    EXPECT_EQ(reopened->shortcutPreferences().builtinOverrides, valid.builtinOverrides);
    ASSERT_TRUE(reopened->save(reopened->defaults(), contracts::ShortcutPreferences{}).ok);
    EXPECT_TRUE(reopened->shortcutPreferences().globalActions.empty());
    EXPECT_TRUE(reopened->shortcutPreferences().builtinOverrides.empty());

    auto excluded = reopened->defaults();
    excluded.shortcuts_ignore_processes = R"([{"process":"acad.exe","keep":["capture_hotkey"]}])";
    ASSERT_TRUE(reopened->save(excluded).ok);
    EXPECT_EQ(reopened->current().shortcuts_ignore_processes, excluded.shortcuts_ignore_processes);
    writeFile("settings.json", R"({"shortcuts_ignore_processes":"{not-an-array}"})");
    EXPECT_FALSE(reopened->load().warnings.empty());
    EXPECT_TRUE(reopened->current().shortcuts_ignore_processes.empty());
}

TEST_F(SettingsTest, DrivePolicyRejectsAnotherDriveAndRequiresAbsoluteOnRequest) {
    EXPECT_TRUE(settings_->isStoragePathAllowed(path("new/nested/file.json"), true));
    EXPECT_FALSE(settings_->isStoragePathAllowed("relative.json", true));
    EXPECT_FALSE(settings_->isStoragePathAllowed({}));
#ifdef _WIN32
    const auto expectedDrive = settings_->storagePolicy().enforcedDrive;
    if (!expectedDrive) GTEST_SKIP() << "Run with a drive sandbox";
    const auto other = Path((*expectedDrive == "C:" ? "D:" : "C:") + std::string("\\Windows\\win.ini"));
    EXPECT_FALSE(settings_->isStoragePathAllowed(other));
    EXPECT_FALSE(settings_->exportPixconf(other).ok);
#endif
}

TEST_F(SettingsTest, SandboxSystemIntegrationSyncsWithoutTouchingRegistry) {
    auto system = core::createSystemIntegration();
    ASSERT_TRUE(system->setAutorunEnabled(true));
    ASSERT_TRUE(system->syncInstallerAutorun());
    ASSERT_TRUE(settings_->load().ok);
    EXPECT_TRUE(settings_->current().run_after_boot);
    EXPECT_TRUE(system->setExplorerContextMenuMode(1));
    EXPECT_EQ(system->explorerContextMenuMode(), 1);
    EXPECT_TRUE(system->setExplorerContextMenuMode(2));
    EXPECT_FALSE(system->setExplorerContextMenuMode(3));
    EXPECT_EQ(system->explorerContextMenuMode(), 2);
    EXPECT_TRUE(system->setExplorerContextMenuMode(0));
    EXPECT_EQ(system->explorerContextMenuMode(), 0);
    EXPECT_FALSE(system->requestRestartAsAdmin());
}

#ifdef _WIN32
TEST_F(SettingsTest, WindowsRegistryCommandsUseNativeSeparatorsAndPassShellEvaluation) {
    auto expectShellEvaluates = [](const std::wstring& command, const std::wstring& expectedApp,
                                   const std::wstring& expectedParams) {
        PWSTR application = nullptr;
        PWSTR commandLine = nullptr;
        PWSTR parameters = nullptr;
        const HRESULT hr = SHEvaluateSystemCommandTemplate(command.c_str(), &application, &commandLine, &parameters);
        EXPECT_EQ(hr, S_OK);
        EXPECT_NE(application, nullptr);
        if (application) EXPECT_EQ(std::wstring(application), expectedApp);
        EXPECT_NE(parameters, nullptr);
        if (parameters) EXPECT_EQ(std::wstring(parameters), expectedParams);
        CoTaskMemFree(application);
        CoTaskMemFree(commandLine);
        CoTaskMemFree(parameters);
    };

    const auto currentExe = core::system::resolveExecutable();
    ASSERT_FALSE(currentExe.empty());
    EXPECT_EQ(currentExe.find(L'/'), std::wstring::npos);
    EXPECT_NE(currentExe.find(L'\\'), std::wstring::npos);
    EXPECT_EQ(currentExe, QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString());

    const auto currentAutorun = core::system::autorunCommand();
    const auto currentMenuCommand = core::system::explorerMenuCommand();
    const auto currentMenuIcon = core::system::explorerMenuIcon();
    EXPECT_EQ(currentAutorun, L"\"" + currentExe + L"\" --tray");
    EXPECT_EQ(currentMenuCommand, L"\"" + currentExe + L"\" --pin-file \"%1\"");
    EXPECT_EQ(currentMenuIcon, L"\"" + currentExe + L"\",0");
    EXPECT_EQ(currentAutorun.find(L'/'), std::wstring::npos);
    EXPECT_EQ(currentMenuCommand.find(L'/'), std::wstring::npos);
    EXPECT_EQ(currentMenuIcon.find(L'/'), std::wstring::npos);
    expectShellEvaluates(currentAutorun, currentExe, L"--tray");
    expectShellEvaluates(currentMenuCommand, currentExe, L"--pin-file \"%1\"");

    ASSERT_TRUE(QDir(dir_.path()).mkpath(QStringLiteral("Program Files (x86)/Swooframe")));
    const QString forwardSlashPath = dir_.filePath(QStringLiteral("Program Files (x86)/Swooframe/Swooframe.exe"));
    ASSERT_TRUE(forwardSlashPath.contains(u'/'));
    writeFile(QStringLiteral("Program Files (x86)/Swooframe/Swooframe.exe"), {});

    const Path supplied = pathFromQt(forwardSlashPath);
    const auto normalized = core::system::resolveExecutable(supplied);
    const auto expectedNormalized = QDir::toNativeSeparators(forwardSlashPath).toStdWString();
    EXPECT_EQ(normalized, expectedNormalized);
    EXPECT_EQ(normalized.find(L'/'), std::wstring::npos);

    const auto suppliedAutorun = core::system::autorunCommand(supplied);
    const auto suppliedMenuCommand = core::system::explorerMenuCommand(supplied);
    const auto suppliedMenuIcon = core::system::explorerMenuIcon(supplied);
    EXPECT_EQ(suppliedAutorun, L"\"" + expectedNormalized + L"\" --tray");
    EXPECT_EQ(suppliedMenuCommand, L"\"" + expectedNormalized + L"\" --pin-file \"%1\"");
    EXPECT_EQ(suppliedMenuIcon, L"\"" + expectedNormalized + L"\",0");
    expectShellEvaluates(suppliedAutorun, expectedNormalized, L"--tray");
    expectShellEvaluates(suppliedMenuCommand, expectedNormalized, L"--pin-file \"%1\"");

    EXPECT_TRUE(core::system::resolveExecutable(Path(L"C:\\bad\"path\\Swooframe.exe")).empty());
    EXPECT_TRUE(core::system::autorunCommand(Path(L"C:\\bad\"path\\Swooframe.exe")).empty());
}
#endif

}  // namespace
