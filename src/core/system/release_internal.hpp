#pragma once

#include <array>
#include <memory>

#include <QByteArray>
#include <QJsonObject>
#include <QUrl>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::core::updates {

using namespace contracts;
constexpr uint64_t maximumInstallerBytes = 512 * 1024 * 1024;
constexpr uint64_t maximumReleaseBytes = 2 * 1024 * 1024;
constexpr auto transactionSchema = "swooframe-native-update-v1";

struct UpdatePaths {
    QString dataRoot;
    QString installation;
    QString runtimeVersion;
    QString repository;
};

enum class ReleaseChannel { Stable, All, Preview, Development };

struct FetchRequest {
    QUrl url;
    uint64_t cap;
    bool metadata;
};

using Receive = std::function<bool(QByteArrayView)>;
using Fetch = std::function<bool(const FetchRequest&, std::stop_token, const Receive&)>;

bool isVersion(const QString& version);
bool newerVersion(const QString& candidate, const QString& current);
bool sameVersion(const QString& candidate, const QString& current);
QUrl releaseEndpoint(const QString& repo, ReleaseChannel channel);
QUrl installerUrl(const QString& repo, const QString& tag);
QByteArray sha256Hex(QByteArray value);
ReleaseInfo selectRelease(QByteArrayView json, const QString& repo, const std::string& current, ReleaseChannel channel);
bool trustedUrl(const QUrl& url, const QString& repo, bool metadata);
bool fetchRelease(const FetchRequest& request, const QString& repo, std::stop_token stop, const Receive& receive);

QString pathString(const std::filesystem::path& path);
std::filesystem::path nativePath(const QString& path);
bool permittedPath(const QString& path);
QString stagingDirectory(const UpdatePaths& paths);
bool stageVerifiedPackage(const UpdatePaths& paths, const QString& source, const ReleaseInfo& verification);
bool inspectTransaction(const UpdatePaths& paths, bool healthLaunch);
std::unique_ptr<IUpdateCoordinator> makeCoordinator(UpdatePaths paths, Fetch fetch = {},
                                                    std::shared_ptr<const ISettingsStore> settings = {});

}  // namespace swooframe::core::updates
