#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

#include "release_internal.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"

namespace swooframe::core::updates {
namespace {

const QString repository = QStringLiteral("Acacia415/Swooframe");
const QString transactionId = QStringLiteral("a427481e-782e-4a0f-a56f-18dae60bcabc");

QByteArray digest(const QByteArray& body) { return QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex(); }

QJsonObject release(const QString& tag, const QByteArray& body, bool prerelease = false) {
    const auto url = installerUrl(repository, tag);
    const QJsonObject asset{{"name", url.fileName()}, {"browser_download_url", url.toString(QUrl::FullyEncoded)},
                           {"size", body.size()}, {"digest", QString::fromLatin1("sha256:" + digest(body))}};
    return {{"tag_name", tag}, {"draft", false}, {"prerelease", prerelease}, {"body", "release notes"},
            {"assets", QJsonArray{asset}}};
}

QByteArray json(const QJsonObject& object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QJsonObject objectAt(const QString& path) { return QJsonDocument::fromJson(read(path)).object(); }

bool feed(QByteArrayView bytes, const Receive& receive, std::stop_token stop) {
    for (qsizetype pos = 0; pos < bytes.size(); pos += 5)
        if (stop.stop_requested() || !receive(bytes.sliced(pos, std::min<qsizetype>(5, bytes.size() - pos)))) return false;
    return true;
}

class ReleaseTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(root.isValid());
        paths = {root.filePath(QStringLiteral("data")), root.filePath(QStringLiteral("app")),
                 QStringLiteral("2.0.0"), repository};
        ASSERT_TRUE(QDir().mkpath(paths.installation));
        download = root.filePath(QStringLiteral("download/update.exe"));
    }

    QTemporaryDir root;
    UpdatePaths paths;
    QString download;
};

TEST_F(ReleaseTest, SelectsNativeHashedInstallerAndComparesNumericPrereleaseIdentifiers) {
    ASSERT_TRUE(newerVersion(QStringLiteral("2.4.1-beta.10"), QStringLiteral("2.4.1-beta.9")));
    EXPECT_TRUE(newerVersion(QStringLiteral("2.4.1"), QStringLiteral("v2.4.1-rc.1")));
    EXPECT_FALSE(newerVersion(QStringLiteral("2.4.1+build.9"), QStringLiteral("2.4.1+build.2")));

    const QByteArray bytes("installer");
    const auto latest = release(QStringLiteral("v2.2.0"), bytes);
    const auto stable = selectRelease(json(latest), repository, "2.0.0", ReleaseChannel::Stable);
    ASSERT_TRUE(stable.updateAvailable);
    EXPECT_EQ(stable.latestVersion, "2.2.0");
    EXPECT_EQ(stable.expectedSha256, digest(bytes).toStdString());
    EXPECT_EQ(stable.assetSizeBytes, 9u);

    auto asset = latest.value("assets").toArray().at(0).toObject();
    auto bogus = latest;
    asset.insert("name", "Swooframe-Setup-2.2.0-arm64.exe");
    bogus.insert("assets", QJsonArray{asset});
    EXPECT_FALSE(selectRelease(json(bogus), repository, "2.0.0", ReleaseChannel::Stable).updateAvailable);
    EXPECT_TRUE(installerUrl(repository, QStringLiteral("v1.0.10")).isEmpty());
    asset = latest.value("assets").toArray().at(0).toObject();
    asset.insert("digest", QJsonValue::Null);
    bogus.insert("assets", QJsonArray{asset});
    EXPECT_FALSE(selectRelease(json(bogus), repository, "2.0.0", ReleaseChannel::Stable).updateAvailable);

    const auto channels = QJsonArray{release(QStringLiteral("v2.3.0-dev.1"), bytes, true),
        release(QStringLiteral("v2.2.1-beta.9"), bytes, true), release(QStringLiteral("v2.2.1-beta.10"), bytes, true), latest};
    const auto manifest = QJsonDocument(channels).toJson(QJsonDocument::Compact);
    EXPECT_EQ(selectRelease(manifest, repository, "2.0.0", ReleaseChannel::Preview).latestVersion, "2.2.1-beta.10");
    EXPECT_EQ(selectRelease(manifest, repository, "2.0.0", ReleaseChannel::Development).latestVersion, "2.3.0-dev.1");
    EXPECT_FALSE(selectRelease(json(latest), repository, "2.2.0", ReleaseChannel::Stable).updateAvailable);
}

TEST_F(ReleaseTest, RestrictsGithubRedirectHostsSchemeAndCredentials) {
    EXPECT_TRUE(trustedUrl(releaseEndpoint(repository, ReleaseChannel::Stable), repository, true));
    EXPECT_TRUE(trustedUrl(installerUrl(repository, QStringLiteral("v2.1.0")), repository, false));
    EXPECT_TRUE(trustedUrl(QUrl("https://release-assets.githubusercontent.com/asset?signature=example"), repository, false));
    EXPECT_FALSE(trustedUrl(QUrl("https://api.github.com/repos/other/Swooframe/releases/latest"), repository, true));
    EXPECT_FALSE(trustedUrl(QUrl("https://github.com/other/Swooframe/releases/download/v2.1.0/setup.exe"), repository, false));
    EXPECT_FALSE(trustedUrl(QUrl("https://release-assets.githubusercontent.com.example.org/x"), repository, false));
    EXPECT_FALSE(trustedUrl(QUrl("http://objects.githubusercontent.com/x"), repository, false));
    EXPECT_FALSE(trustedUrl(QUrl("https://account@objects.githubusercontent.com/x"), repository, false));
}

TEST_F(ReleaseTest, PreviewAndDevelopmentFollowTheLiveChannelWithoutSaving) {
    const auto store = std::make_shared<fakes::FakeSettingsStore>();
    const auto releases = QJsonArray{release(QStringLiteral("v2.3.0-dev.1"), "dev", true),
                                     release(QStringLiteral("v2.2.1-beta.10"), "beta", true)};
    auto coordinator = makeCoordinator(paths, [&](const FetchRequest& request, std::stop_token stop, const Receive& receive) {
        EXPECT_TRUE(request.metadata);
        return feed(QJsonDocument(releases).toJson(QJsonDocument::Compact), receive, stop);
    }, store);
    auto settings = store->defaults();
    settings.upgrade_type = 1;
    ASSERT_TRUE(store->stage(settings).ok);
    EXPECT_EQ(coordinator->checkForUpdates("2.0.0", true).latestVersion, "2.2.1-beta.10");
    settings.upgrade_type = 2;
    ASSERT_TRUE(store->stage(settings).ok);
    EXPECT_EQ(coordinator->checkForUpdates("2.0.0", true).latestVersion, "2.3.0-dev.1");
    EXPECT_EQ(store->saveCount(), 0);
}

TEST_F(ReleaseTest, AtomicDownloadPreservesExistingFileOnCancellationAndHashMismatch) {
    const QByteArray good("signed installer fixture");
    auto payload = good;
    auto coordinator = makeCoordinator(paths, [&](const FetchRequest& request, std::stop_token stop, const Receive& receive) {
        if (request.metadata) {
            EXPECT_EQ(request.url, releaseEndpoint(repository, ReleaseChannel::Stable));
            return feed(json(release(QStringLiteral("v2.1.0"), good)), receive, stop);
        }
        EXPECT_EQ(request.cap, static_cast<uint64_t>(good.size()));
        return feed(payload, receive, stop);
    });
    const auto info = coordinator->checkForUpdates("2.0.0");
    ASSERT_TRUE(info.updateAvailable);
    std::vector<UpdateProgress> events;
    const auto record = [&](const UpdateProgress& progress) { events.push_back(progress); };
    ASSERT_TRUE(coordinator->downloadAndVerify(info, nativePath(download), record));
    ASSERT_FALSE(events.empty());
    EXPECT_TRUE(events.back().sha256Verified);
    EXPECT_EQ(read(download), good);

    payload[5] = '!';
    events.clear();
    EXPECT_FALSE(coordinator->downloadAndVerify(info, nativePath(download), record));
    ASSERT_FALSE(events.empty());
    EXPECT_FALSE(events.back().sha256Verified);
    EXPECT_EQ(read(download), good);

    payload = good;
    std::stop_source stop;
    EXPECT_FALSE(coordinator->downloadAndVerify(info, nativePath(download), [&](const UpdateProgress& progress) {
        if (progress.downloadedBytes) stop.request_stop();
    }, stop.get_token()));
    EXPECT_EQ(read(download), good);
    EXPECT_EQ(QDir(QFileInfo(download).absolutePath()).entryList(QDir::Files | QDir::Hidden).size(), 1);
}

TEST_F(ReleaseTest, RechecksDownloadWhileStagingAndKeepsExistingPlanOnTampering) {
    const QByteArray payload("installer fixture payload");
    auto coordinator = makeCoordinator(paths, [&](const FetchRequest&, std::stop_token stop, const Receive& receive) {
        return feed(payload, receive, stop);
    });
    const auto info = selectRelease(json(release(QStringLiteral("v2.1.0"), payload)), repository, "2.0.0", ReleaseChannel::Stable);
    ASSERT_TRUE(coordinator->downloadAndVerify(info, nativePath(download)));
    const auto unknown = root.filePath(QStringLiteral("unverified.exe"));
    ASSERT_TRUE(write(unknown, payload));
    EXPECT_FALSE(coordinator->stageTransactionalUpdate(nativePath(unknown)));
    ASSERT_TRUE(coordinator->stageTransactionalUpdate(nativePath(download)));
    const QDir staging(stagingDirectory(paths));
    const auto planPath = staging.filePath(QStringLiteral("pending.json"));
    const auto plan = objectAt(planPath);
    EXPECT_EQ(plan.value("state").toString(), QStringLiteral("staged"));
    EXPECT_EQ(plan.value("targetVersion").toString(), QStringLiteral("2.1.0"));
    EXPECT_EQ(plan.value("installDirectory").toString(), paths.installation);
    const auto package = staging.filePath(plan.value("installer").toString());
    EXPECT_EQ(read(package), payload);
    ASSERT_TRUE(coordinator->stageTransactionalUpdate(nativePath(download)));
    EXPECT_EQ(objectAt(planPath), plan);

    auto tampered = payload;
    tampered[0] = '!';
    ASSERT_TRUE(write(download, tampered));
    EXPECT_FALSE(coordinator->stageTransactionalUpdate(nativePath(download)));
    EXPECT_EQ(objectAt(planPath), plan);
    EXPECT_EQ(read(package), payload);
}

QJsonObject installedPlan(qint64 deadline) {
    return {{"schema", transactionSchema}, {"transactionId", transactionId}, {"state", "awaiting-health"},
            {"previousVersion", "2.0.0"}, {"targetVersion", "2.1.0"}, {"healthDeadlineUtcMs", deadline}};
}

TEST_F(ReleaseTest, RecordsHealthOnlyAfterTheRequestedVersionStartsItsEventLoop) {
    const QDir transaction(QDir(paths.installation).filePath(QStringLiteral(".swooframe-update")));
    ASSERT_TRUE(QDir().mkpath(transaction.path()));
    const auto journal = transaction.filePath(QStringLiteral("transaction.json"));
    const auto marker = transaction.filePath(QStringLiteral("healthy"));
    ASSERT_TRUE(write(journal, json(installedPlan(QDateTime::currentMSecsSinceEpoch() + 60'000))));
    auto updated = paths;
    updated.runtimeVersion = QStringLiteral("2.1.0");
    ASSERT_TRUE(inspectTransaction(updated, false));
    QCoreApplication::processEvents();
    EXPECT_FALSE(QFileInfo::exists(marker));
    ASSERT_TRUE(inspectTransaction(updated, true));
    EXPECT_FALSE(QFileInfo::exists(marker));
    QCoreApplication::processEvents();
    EXPECT_EQ(read(marker), QByteArray("2.1.0"));
    const auto proof = objectAt(transaction.filePath(QStringLiteral("healthy.json")));
    EXPECT_EQ(proof.value("transactionId").toString(), transactionId);
    EXPECT_EQ(proof.value("version").toString(), QStringLiteral("2.1.0"));
    EXPECT_FALSE(QFileInfo::exists(transaction.filePath(QStringLiteral("rollback-request.json"))));
}

TEST_F(ReleaseTest, CurrentNsisSupervisorReceivesPlainVersionWithoutJournal) {
    const QDir transaction(QDir(paths.installation).filePath(QStringLiteral(".swooframe-update")));
    ASSERT_TRUE(QDir().mkpath(transaction.path()));
    const auto marker = transaction.filePath(QStringLiteral("healthy"));
    const auto previous = transaction.filePath(QStringLiteral("Swooframe.exe"));
    ASSERT_TRUE(inspectTransaction(paths, true));
    QCoreApplication::processEvents();
    EXPECT_FALSE(QFileInfo::exists(marker));
    ASSERT_TRUE(write(previous, "previous application"));
    ASSERT_TRUE(inspectTransaction(paths, false));
    QCoreApplication::processEvents();
    EXPECT_FALSE(QFileInfo::exists(marker));
    ASSERT_TRUE(inspectTransaction(paths, true));
    EXPECT_FALSE(QFileInfo::exists(marker));
    QCoreApplication::processEvents();
    EXPECT_EQ(read(marker), QByteArray("2.0.0"));
    EXPECT_EQ(read(previous), QByteArray("previous application"));
}

TEST_F(ReleaseTest, ExpiredBootCreatesRollbackPlanAndLeavesBackupAndUserDataIntact) {
    const QDir transaction(QDir(paths.installation).filePath(QStringLiteral(".swooframe-update")));
    ASSERT_TRUE(QDir().mkpath(transaction.filePath(QStringLiteral("runtime_snapshot"))));
    ASSERT_TRUE(QDir().mkpath(paths.dataRoot));
    const auto backup = transaction.filePath(QStringLiteral("Swooframe.exe"));
    const auto userData = QDir(paths.dataRoot).filePath(QStringLiteral("settings.json"));
    ASSERT_TRUE(write(backup, "previous binary"));
    ASSERT_TRUE(write(userData, "user preferences"));
    const auto journal = transaction.filePath(QStringLiteral("transaction.json"));
    ASSERT_TRUE(write(journal, json(installedPlan(QDateTime::currentMSecsSinceEpoch() - 10'000))));
    const auto coordinator = makeCoordinator(paths);
    ASSERT_TRUE(coordinator->rollbackPendingTransactionIfBroken());
    const auto request = objectAt(transaction.filePath(QStringLiteral("rollback-request.json")));
    EXPECT_EQ(request.value("state").toString(), QStringLiteral("rollback-required"));
    EXPECT_EQ(request.value("transactionId").toString(), transactionId);
    EXPECT_EQ(request.value("reason").toString(), QStringLiteral("startup-deadline-expired"));
    EXPECT_EQ(request.value("backupRuntimeDirectory").toString(), QStringLiteral("runtime_snapshot"));
    EXPECT_EQ(read(backup), QByteArray("previous binary"));
    EXPECT_EQ(read(userData), QByteArray("user preferences"));
    EXPECT_FALSE(QFileInfo::exists(transaction.filePath(QStringLiteral("healthy"))));
}

}  // namespace
}  // namespace swooframe::core::updates
