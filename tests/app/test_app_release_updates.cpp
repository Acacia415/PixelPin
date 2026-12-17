#include <atomic>

#include <QAbstractButton>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "swooframe/fakes/fake_settings_store.hpp"
#include "app_controller.hpp"
#include "release_updates.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

namespace {

using namespace swooframe;

class UpdateFixture final : public contracts::IUpdateCoordinator {
public:
    std::atomic_int checks{0}, downloads{0}, staged{0};
    std::atomic_bool prerelease{false}, pauseDownload{false}, canceled{false};

    contracts::ReleaseInfo checkForUpdates(const std::string& version, bool includePrerelease,
                                          std::stop_token) override {
        ++checks;
        prerelease = includePrerelease;
        return {true, version, "2.1.0", {}, {}, std::string(64, 'a'), 3};
    }

    bool downloadAndVerify(const contracts::ReleaseInfo&, const std::filesystem::path& file,
                           ProgressCallback progress, std::stop_token stop) override {
        if (stop.stop_requested()) return false;
        ++downloads;
        if (pauseDownload) {
            progress({1, 3, false, {}});
            while (!stop.stop_requested() && pauseDownload) QThread::msleep(5);
            canceled = stop.stop_requested();
            if (canceled) return false;
        }
        QFile output(QString::fromStdU16String(file.u16string()));
        if (!QDir().mkpath(QFileInfo(output).absolutePath()) || !output.open(QIODevice::WriteOnly)) return false;
        if (output.write("QA!") != 3) return false;
        output.close();
        if (progress) progress({3, 3, true, "verified"});
        return true;
    }

    bool stageTransactionalUpdate(const std::filesystem::path&) override {
        ++staged;
        return true;
    }

    bool rollbackPendingTransactionIfBroken() override { return true; }
};

ui::ReleaseUpdateProgressDialog* offerDialog() {
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (widget->objectName() == QStringLiteral("releaseOffer") && widget->isVisible())
            return qobject_cast<ui::ReleaseUpdateProgressDialog*>(widget);
    }
    return nullptr;
}


}  // namespace

class AppReleaseUpdatesTest final : public QObject {
    Q_OBJECT

private slots:
    void installerCommitIsRequiredAndConsumedOnce() {
        QTemporaryDir dir;
        fakes::FakeSettingsStore store;
        UpdateFixture fixture;
        app::ReleaseUpdates updates(fixture, store, "2.1.0", true, [] { return true; }, {});
        QSignalSpy status(&updates, &app::ReleaseUpdates::statusChanged);
        const auto pending = dir.filePath(".swooframe-update");
        const auto failed = dir.filePath(".swooframe-update-failed");
        const auto receipt = dir.filePath(".swooframe-update-complete");
        QVERIFY(QDir().mkdir(pending));
        updates.awaitInstallerCommit(dir.path());
        QFile marker(receipt);
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write("2.0.0");
        marker.close();
        QTest::qWait(400);
        QCOMPARE(status.size(), 0);
        QVERIFY(QDir().rmdir(pending));
        QTest::qWait(400);
        QCOMPARE(status.size(), 0);
        QVERIFY(QFile(failed).open(QIODevice::WriteOnly));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write("2.1.0");
        marker.close();
        QTest::qWait(400);
        QCOMPARE(status.size(), 0);
        QVERIFY(QFile::remove(failed));
        QTRY_COMPARE(status.size(), 1);
        QVERIFY(status.first().at(0).toString().contains("v2.1.0"));
        QVERIFY(!QFileInfo::exists(receipt));
        for (auto* widget : QApplication::topLevelWidgets())
            if (widget->objectName() == "releaseNotice") widget->close();
        QTest::qWait(400);
        QCOMPARE(status.size(), 1);
    }

    void settingsInheritsTheLocalManifestWithoutDownloadingAnInstaller() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        QVERIFY(qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8()));
        QFile manifest(data.filePath(QStringLiteral("release_manifest.json")));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QVERIFY(manifest.write(R"({"channels":{"0":"3.1.0","1":"3.2.0-beta.1"}})") > 0);
        manifest.close();

        auto services = app::ServiceRegistry::createDefault(true);
        auto backend = std::make_unique<UpdateFixture>();
        auto* fixture = backend.get();
        services.updater = std::move(backend);
        app::AppController controller(std::move(services));
        QVERIFY(controller.initializeTray(true, false));
        auto* settings = controller.openSettingsCenter();
        QVERIFY(settings && settings->checkUpdateButton());
        settings->checkUpdateButton()->click();
        QCOMPARE(settings->checkUpdateButton()->text(), QStringLiteral("发现新版本"));
        auto* status = settings->findChild<QLabel*>(QStringLiteral("updateStatusLabel"));
        QVERIFY(status);
        QCOMPARE(status->text(), QStringLiteral("发现新版本 v3.1.0（正式版，纯本地清单检测）"));
        QCOMPARE(fixture->checks.load(), 0);
        QCOMPARE(fixture->downloads.load(), 0);
        QVERIFY(!offerDialog());

        QFile state(data.filePath(QStringLiteral("local_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(state.write(R"({"SkipUpgradeVersion":"3.1.0"})") > 0);
        state.close();
        settings->checkUpdateButton()->click();
        QCOMPARE(settings->checkUpdateButton()->text(), QStringLiteral("检查更新"));
        QVERIFY(status->text().startsWith(QStringLiteral("当前已是最新版本")));
        QCOMPARE(fixture->checks.load(), 0);
        QVERIFY(!offerDialog());
    }

    void configurationButtonOpensTheReleaseOffer() {
        auto services = app::ServiceRegistry::createDefault(true);
        auto backend = std::make_unique<UpdateFixture>();
        auto* fixture = backend.get();
        services.updater = std::move(backend);
        app::AppController controller(std::move(services));
        QVERIFY(controller.initializeTray(true, false));
        auto* settings = controller.openSettingsCenter();
        QVERIFY(settings && settings->checkUpdateButton());
        settings->checkUpdateButton()->click();
        QTRY_VERIFY(offerDialog());
        QCOMPARE(fixture->checks.load(), 1);
        QCOMPARE(fixture->downloads.load(), 0);
        QVERIFY(offerDialog()->findChild<QPushButton*>("releaseAccept"));
        offerDialog()->close();
    }

    void popupModeAsksBeforeDownloadingAndPersistsTheSkippedVersion() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8());
        QFile state(data.filePath(QStringLiteral("local_state.json")));
        QVERIFY(state.open(QIODevice::WriteOnly));
        QVERIFY(state.write(R"({"unrelated":true})") > 0);
        state.close();

        fakes::FakeSettingsStore store;
        UpdateFixture fixture;
        app::ReleaseUpdates dialog(fixture, store, QStringLiteral("2.0.0"), true, [] { return true; }, {});
        dialog.configure(2, 1, true);
        dialog.checkAutomatically();
        QTRY_VERIFY(offerDialog());
        QCOMPARE(fixture.checks.load(), 1);
        QVERIFY(fixture.prerelease.load());
        QCOMPARE(fixture.downloads.load(), 0);
        auto* later = offerDialog()->findChild<QPushButton*>("releaseLater");
        QVERIFY(later);
        later->click();
        QTRY_VERIFY(!offerDialog());
        QVERIFY(state.open(QIODevice::ReadOnly));
        const auto persisted = QJsonDocument::fromJson(state.readAll()).object();
        QCOMPARE(persisted.value("SkipUpgradeVersion").toString(), QStringLiteral("2.1.0"));
        QVERIFY(persisted.value("unrelated").toBool());
    }

    void closingGlassProgressCancelsTheActualDownload() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8());
        fakes::FakeSettingsStore store;
        UpdateFixture fixture;
        fixture.pauseDownload = true;
        app::ReleaseUpdates updates(fixture, store, "2.0.0", true, [] { return true; }, {});
        updates.checkManually();
        QTRY_VERIFY(offerDialog());
        offerDialog()->findChild<QPushButton*>("releaseAccept")->click();
        QTRY_COMPARE(fixture.downloads.load(), 1);
        ui::ReleaseUpdateProgressDialog* transfer = nullptr;
        for (auto* window : QApplication::topLevelWidgets()) {
            if (window->objectName() == "releaseUpdateProgressDialog" && window->isVisible())
                transfer = qobject_cast<ui::ReleaseUpdateProgressDialog*>(window);
        }
        QVERIFY(transfer);
        QTRY_COMPARE(transfer->progressBar()->value(), 33);
        QTest::keyClick(transfer, Qt::Key_Escape);
        QTRY_VERIFY(fixture.canceled.load());
        QCOMPARE(fixture.staged.load(), 0);
    }

    void automaticDownloadWaitsForTheUserBeforeStagingOrInstalling() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8());
        fakes::FakeSettingsStore store;
        UpdateFixture fixture;
        QString launched;
        bool canPrompt = false;
        app::ReleaseUpdates updates(fixture, store, QStringLiteral("2.0.0"), true, [&] { return canPrompt; },
            [&](const QString& package, const contracts::ReleaseInfo& info) {
                launched = package;
                return info.latestVersion == "2.1.0";
            });
        updates.configure(1, 0, true);
        updates.checkAutomatically();
        QTRY_COMPARE(fixture.downloads.load(), 1);
        QVERIFY(!offerDialog());
        QVERIFY(launched.isEmpty());
        QCOMPARE(fixture.staged.load(), 0);

        canPrompt = true;
        QTRY_VERIFY_WITH_TIMEOUT(offerDialog(), 5000);
        auto* accept = offerDialog()->findChild<QPushButton*>("releaseAccept");
        QVERIFY(accept);
        QCOMPARE(accept->text(), QStringLiteral("安装并重启"));
        accept->click();
        QTRY_VERIFY(!launched.isEmpty());
        QVERIFY(QFileInfo::exists(launched));
        QCOMPARE(fixture.staged.load(), 1);
    }
};

QTEST_MAIN(AppReleaseUpdatesTest)
#include "test_app_release_updates.moc"
