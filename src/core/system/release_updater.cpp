#include "release_internal.hpp"

#include <mutex>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>

#include "../config/runtime_settings.hpp"

namespace swooframe::core::updates {
namespace {

ReleaseChannel preferredChannel(bool prereleases, const std::shared_ptr<const ISettingsStore>& settings) {
    if (!prereleases) return ReleaseChannel::Stable;
    switch (config::runtimeSettings(settings).upgrade_type) {
    case 1: return ReleaseChannel::Preview;
    case 2: return ReleaseChannel::Development;
    }
    return ReleaseChannel::All;
}

QString absolutePath(const std::filesystem::path& path) {
    if (path.empty() || !path.has_filename()) return {};
    return QFileInfo(pathString(path)).absoluteFilePath();
}

void report(const IUpdateCoordinator::ProgressCallback& callback, const UpdateProgress& progress) {
    if (!callback) return;
    try { callback(progress); } catch (...) { /* Keep an observer failure separate from the transfer. */ }
}

class UpdateCoordinator final : public IUpdateCoordinator {
public:
    UpdateCoordinator(UpdatePaths paths, Fetch fetch, std::shared_ptr<const ISettingsStore> settings)
        : paths_(std::move(paths)), fetch_(std::move(fetch)), settings_(std::move(settings)) {}

    ReleaseInfo checkForUpdates(const std::string& current, bool includePrerelease, std::stop_token stop) override {
        ReleaseInfo unavailable;
        unavailable.currentVersion = current;
        if (stop.stop_requested() || !isVersion(QString::fromStdString(current).trimmed())) return unavailable;
        const auto channel = preferredChannel(includePrerelease, settings_);
        const FetchRequest input{releaseEndpoint(paths_.repository, channel), maximumReleaseBytes, true};
        QByteArray json;
        if (!read(input, stop, [&](QByteArrayView bytes) {
            if (stop.stop_requested() || static_cast<uint64_t>(bytes.size()) > maximumReleaseBytes - static_cast<uint64_t>(json.size())) return false;
            json.append(bytes);
            return true;
        }) || stop.stop_requested()) return unavailable;
        return selectRelease(json, paths_.repository, current, channel);
    }

    bool downloadAndVerify(const ReleaseInfo& release, const std::filesystem::path& dest, ProgressCallback progress,
                           std::stop_token stop) override {
        const auto hash = sha256Hex(QByteArray::fromStdString(release.expectedSha256));
        const auto url = installerUrl(paths_.repository, u'v' + QString::fromStdString(release.latestVersion));
        const auto output = absolutePath(dest);
        const auto failed = [&](uint64_t received, const char* message) {
            report(progress, {received, release.assetSizeBytes, false, message});
            return false;
        };
        if (stop.stop_requested()) return failed(0, "Update download cancelled");
        if (!release.updateAvailable || url.isEmpty() || !release.assetSizeBytes || release.assetSizeBytes > maximumInstallerBytes ||
            hash.isEmpty() || url.toString(QUrl::FullyEncoded) != QString::fromStdString(release.assetUrl) ||
            !newerVersion(QString::fromStdString(release.latestVersion), paths_.runtimeVersion) ||
            !permittedPath(output)) return failed(0, "Invalid update package or output path");
        if (!QDir().mkpath(QFileInfo(output).absolutePath()) || !permittedPath(output))
            return failed(0, "Cannot create update directory");
        QSaveFile file(output);
        if (!file.open(QIODevice::WriteOnly)) return failed(0, "Cannot create temporary update download");

        QCryptographicHash sha(QCryptographicHash::Sha256);
        uint64_t received = 0, lastPercent = 0;
        report(progress, {0, release.assetSizeBytes, false, "Downloading update"});
        const FetchRequest input{url, release.assetSizeBytes, false};
        const bool downloaded = read(input, stop, [&](QByteArrayView bytes) {
            const auto length = static_cast<uint64_t>(bytes.size());
            if (stop.stop_requested() || length > release.assetSizeBytes - received ||
                file.write(bytes.data(), bytes.size()) != bytes.size()) return false;
            sha.addData(bytes);
            received += length;
            const auto percent = std::min<uint64_t>(99, received * 100 / release.assetSizeBytes);
            if (percent > lastPercent) {
                lastPercent = percent;
                report(progress, {received, release.assetSizeBytes, false, "Downloading update"});
            }
            return !stop.stop_requested();
        });
        if (stop.stop_requested()) return failed(received, "Update download cancelled");
        if (!downloaded || received != release.assetSizeBytes || sha.result().toHex() != hash)
            return failed(received, "Update download or SHA-256 verification failed");
        bool published = false;
        {
            const std::scoped_lock lock(mutex_);
            if (!stop.stop_requested() && file.commit()) {
                published = true;
                if (verified_.size() >= 32) verified_.clear();
                verified_.insert(QFileInfo(output).canonicalFilePath(), release);
            }
        }
        if (!published) return failed(received, stop.stop_requested() ? "Update download cancelled" : "Cannot publish verified update");
        report(progress, {received, received, true, "Update verified"});
        return true;
    }

    bool stageTransactionalUpdate(const std::filesystem::path& package) override {
        const auto output = absolutePath(package);
        if (!permittedPath(output)) return false;
        const auto source = QFileInfo(output).canonicalFilePath();
        ReleaseInfo verification;
        {
            const std::scoped_lock lock(mutex_);
            const auto known = verified_.constFind(source);
            if (known == verified_.constEnd()) return false;
            verification = known.value();
        }
        return stageVerifiedPackage(paths_, source, verification);
    }

    bool rollbackPendingTransactionIfBroken() override {
        const bool healthLaunch = QCoreApplication::instance() &&
                                  QCoreApplication::arguments().contains(QStringLiteral("--update-health"));
        return inspectTransaction(paths_, healthLaunch);
    }

private:
    bool read(const FetchRequest& request, std::stop_token stop, const Receive& receive) const {
        if (stop.stop_requested()) return false;
        return fetch_ ? fetch_(request, stop, receive) : fetchRelease(request, paths_.repository, stop, receive);
    }

    UpdatePaths paths_;
    Fetch fetch_;
    std::shared_ptr<const ISettingsStore> settings_;
    std::mutex mutex_;
    QHash<QString, ReleaseInfo> verified_;
};

}  // namespace

QString pathString(const std::filesystem::path& path) {
#ifdef _WIN32
    return QString::fromStdWString(path.native());
#else
    return QString::fromStdString(path.native());
#endif
}

std::filesystem::path nativePath(const QString& path) {
#ifdef _WIN32
    return path.toStdWString();
#else
    return path.toStdString();
#endif
}

bool permittedPath(const QString& path) {
    return !path.isEmpty() && createSettingsStore()->isStoragePathAllowed(nativePath(path), true);
}

std::unique_ptr<IUpdateCoordinator> makeCoordinator(UpdatePaths paths, Fetch fetch,
                                                    std::shared_ptr<const ISettingsStore> settings) {
    return std::make_unique<UpdateCoordinator>(std::move(paths), std::move(fetch), std::move(settings));
}

}  // namespace swooframe::core::updates

namespace swooframe::core {

std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator() {
    return createUpdateCoordinator({});
}

std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator(
    std::shared_ptr<const contracts::ISettingsStore> settings) {
    const auto policy = settings ? settings->storagePolicy() : createSettingsStore()->storagePolicy();
    auto version = QCoreApplication::applicationVersion();
    if (version.isEmpty()) version = QStringLiteral(SWOOFRAME_NATIVE_VERSION);
    return updates::makeCoordinator({updates::pathString(policy.dataDirectory), updates::pathString(policy.executableDir),
                                     std::move(version), QStringLiteral(SWOOFRAME_RELEASE_REPOSITORY)},
                                    {}, std::move(settings));
}

}  // namespace swooframe::core
