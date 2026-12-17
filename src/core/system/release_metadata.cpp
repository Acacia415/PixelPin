#include "release_internal.hpp"

#include <compare>
#include <optional>

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace swooframe::core::updates {
namespace {

struct Version {
    std::array<quint64, 3> numbers;
    QStringList prerelease;
};

bool digits(QStringView text) {
    return std::ranges::all_of(text, [](QChar c) { return c >= u'0' && c <= u'9'; });
}

std::optional<Version> parseVersion(const QString& text) {
    static const QRegularExpression syntax(QStringLiteral(
        R"(\A[vV]?(0|[1-9]\d{0,17})\.(0|[1-9]\d{0,17})\.(0|[1-9]\d{0,17})(?:-([A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*))?(?:\+[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*)?\z)"));
    if (text.size() > 128) return std::nullopt;
    const auto match = syntax.match(text);
    if (!match.hasMatch()) return std::nullopt;
    auto pre = match.captured(4).split(u'.', Qt::SkipEmptyParts);
    for (const auto& piece : pre) {
        if (piece.size() > 1 && piece.startsWith(u'0') && digits(piece)) return std::nullopt;
    }
    return Version{{match.captured(1).toULongLong(), match.captured(2).toULongLong(), match.captured(3).toULongLong()}, std::move(pre)};
}

std::strong_ordering compare(const Version& a, const Version& b) {
    if (const auto numeric = a.numbers <=> b.numbers; numeric != 0) return numeric;
    if (a.prerelease.isEmpty() != b.prerelease.isEmpty()) return a.prerelease.isEmpty() ?
        std::strong_ordering::greater : std::strong_ordering::less;
    for (qsizetype i = 0; i < std::min(a.prerelease.size(), b.prerelease.size()); ++i) {
        const auto& x = a.prerelease.at(i);
        const auto& y = b.prerelease.at(i);
        if (x == y) continue;
        const bool xNumeric = digits(x), yNumeric = digits(y);
        if (xNumeric != yNumeric) return xNumeric ? std::strong_ordering::less : std::strong_ordering::greater;
        if (xNumeric && x.size() != y.size()) return x.size() <=> y.size();
        return x < y ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    return a.prerelease.size() <=> b.prerelease.size();
}

bool matchesChannel(const Version& version, bool preview, ReleaseChannel channel) {
    if (preview != !version.prerelease.isEmpty()) return false;
    if (channel == ReleaseChannel::Stable) return !preview;
    if (channel == ReleaseChannel::All) return true;
    if (!preview) return false;
    const auto first = version.prerelease.front().toLower();
    const bool development = first.startsWith("dev") || first.startsWith("nightly") || first.startsWith("alpha");
    return development == (channel == ReleaseChannel::Development);
}

}  // namespace

bool isVersion(const QString& version) { return parseVersion(version).has_value(); }

bool newerVersion(const QString& candidate, const QString& current) {
    const auto a = parseVersion(candidate), b = parseVersion(current);
    return a && b && compare(*a, *b) > 0;
}

bool sameVersion(const QString& candidate, const QString& current) {
    const auto a = parseVersion(candidate), b = parseVersion(current);
    return a && b && compare(*a, *b) == 0;
}

QUrl releaseEndpoint(const QString& repo, ReleaseChannel channel) {
    return QUrl(QStringLiteral("https://api.github.com/repos/") + repo +
                (channel == ReleaseChannel::Stable ? QStringLiteral("/releases/latest") : QStringLiteral("/releases?per_page=20")));
}

QUrl installerUrl(const QString& repo, const QString& tag) {
    const auto version = parseVersion(tag);
    if (!version || version->numbers.front() < 2 || !tag.startsWith(u'v') || tag.contains(u'+')) return {};
    return QUrl(QStringLiteral("https://github.com/%1/releases/download/%2/Swooframe-Setup-%3-x64.exe")
                .arg(repo, tag, tag.sliced(1)), QUrl::StrictMode);
}

QByteArray sha256Hex(QByteArray value) {
    if (value.startsWith("sha256:")) value.remove(0, 7);
    if (value.size() != 64 || !std::ranges::all_of(value, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    })) return {};
    return value.toLower();
}

ReleaseInfo selectRelease(QByteArrayView json, const QString& repo, const std::string& current, ReleaseChannel channel) {
    ReleaseInfo best;
    best.currentVersion = current;
    const auto installed = parseVersion(QString::fromStdString(current).trimmed());
    if (!installed || static_cast<uint64_t>(json.size()) > maximumReleaseBytes) return best;
    const auto decoded = QJsonDocument::fromJson(json.toByteArray());
    const auto releases = channel == ReleaseChannel::Stable ? QJsonArray{decoded.object()} : decoded.array();
    auto highest = *installed;

    for (const auto& item : releases) {
        const auto release = item.toObject();
        const auto tag = release.value("tag_name").toString();
        const auto version = parseVersion(tag);
        if (!version || release.value("draft").toBool() || compare(*version, highest) <= 0 ||
            !matchesChannel(*version, release.value("prerelease").toBool(), channel)) continue;
        const auto expectedUrl = installerUrl(repo, tag);
        if (expectedUrl.isEmpty()) continue;
        const auto assets = release.value("assets").toArray();
        for (const auto& entry : assets) {
            const auto asset = entry.toObject();
            if (asset.value("name").toString() != expectedUrl.fileName() ||
                asset.value("browser_download_url").toString() != expectedUrl.toString(QUrl::FullyEncoded)) continue;
            const auto size = asset.value("size").toInteger();
            const auto digest = asset.value("digest").toString().toLatin1();
            const auto hash = digest.startsWith("sha256:") ? sha256Hex(digest) : QByteArray{};
            if (size <= 0 || static_cast<uint64_t>(size) > maximumInstallerBytes || hash.isEmpty()) continue;
            highest = *version;
            best.updateAvailable = true;
            best.latestVersion = tag.sliced(1).toStdString();
            best.releaseNotes = release.value("body").toString().toStdString();
            best.assetUrl = expectedUrl.toString(QUrl::FullyEncoded).toStdString();
            best.expectedSha256 = hash.toStdString();
            best.assetSizeBytes = static_cast<uint64_t>(size);
            break;
        }
    }
    return best;
}

}  // namespace swooframe::core::updates
