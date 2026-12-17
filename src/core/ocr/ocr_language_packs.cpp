#include "ocr_language_packs.hpp"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include "../config/settings_internal.hpp"

namespace swooframe::core::ocr {
namespace {

struct Language { const char* tag; const char* name; const char* aliases; };
constexpr Language languages[]{
    {"zh-Hans-CN", "简体中文", "zh-cn,zh-hans,zh-chs,zh"},
    {"zh-Hant-TW", "繁体中文", "zh-tw,zh-hk,zh-hant,zh-cht"},
    {"en-US", "English", "en,en-gb,en-au,en-ca"},
    {"ja-JP", "日本語", "ja"}, {"ko-KR", "한국어", "ko"}, {"fr-FR", "Français", "fr,fr-ca"},
    {"de-DE", "Deutsch", "de"}, {"es-ES", "Español", "es,es-mx"}, {"ru-RU", "Русский", "ru"},
    {"pt-BR", "Português", "pt,pt-pt"}, {"it-IT", "Italiano", "it"}, {"vi-VN", "Tiếng Việt", "vi"},
    {"th-TH", "ไทย", "th"}, {"ar-SA", "العربية", "ar"}, {"nl-NL", "Nederlands", "nl"}, {"pl-PL", "Polski", "pl"},
};

bool validLanguageTag(const QString& tag) {
    static const QRegularExpression language(QStringLiteral("^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*$"));
    return tag.size() <= 64 && language.match(tag).hasMatch();
}

QString canonicalChild(const QDir& root, const QFileInfo& entry) {
    const auto path = entry.canonicalFilePath();
    if (path.isEmpty()) return {};
    const auto relative = root.relativeFilePath(path);
    if (relative == QStringLiteral("..") || relative.startsWith(QStringLiteral("../")) || QDir::isAbsolutePath(relative)) return {};
    return path;
}

QString allowedWeights(const QDir& root, const QFileInfo& entry) {
    if (!entry.isFile() || entry.suffix().compare(QStringLiteral("onnx"), Qt::CaseInsensitive) != 0
        || entry.size() <= 0 || entry.size() > 128 * 1024 * 1024) return {};
    return canonicalChild(root, entry);
}

QJsonObject readManifest(const QDir& root, const QFileInfo& info) {
    const auto path = canonicalChild(root, info);
    if (path.isEmpty() || !info.isFile() || info.size() > 16384) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.read(16385)).object();
}

}  // namespace

std::string canonicalOcrTag(std::string_view tag) {
    const auto key = QString::fromUtf8(tag).trimmed().toLower();
    for (const auto& entry : languages) {
        if (key.compare(QLatin1StringView(entry.tag), Qt::CaseInsensitive) == 0 ||
            QString::fromLatin1(entry.aliases).split(u',').contains(key)) return entry.tag;
    }
    return key.toStdString();
}

std::vector<LocalOcrPack> discoverLocalOcrPacks() {
    const auto policy = config::resolveStoragePolicy();
    const auto permitted = config::permittedPath(policy, policy.dataDirectory / "ocr_models", true);
    const auto canonical = QFileInfo(config::fileName(permitted)).canonicalFilePath();
    if (permitted.empty() || canonical.isEmpty() || !QFileInfo(canonical).isDir()) return {};
    const QDir root(canonical);
    std::vector<LocalOcrPack> packs;
    QSet<QString> seen;
    for (const auto& entry : root.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
                                              QDir::Name | QDir::IgnoreCase)) {
        auto tag = entry.completeBaseName();
        QString display, weights;
        if (entry.isDir()) {
            const auto folder = canonicalChild(root, entry);
            if (folder.isEmpty()) continue;
            tag = entry.fileName();
            const auto manifest = readManifest(root, QFileInfo(QDir(folder).filePath(QStringLiteral("manifest.json"))));
            tag = manifest.value("tag").toString(tag);
            display = manifest.value("name").toString().trimmed().left(128);
            for (const auto& candidate : QDir(folder).entryInfoList(QDir::Files, QDir::Name | QDir::IgnoreCase)) {
                weights = allowedWeights(root, candidate);
                if (!weights.isEmpty()) break;
            }
        } else {
            weights = allowedWeights(root, entry);
        }
        if (weights.isEmpty() || !validLanguageTag(tag) || seen.contains(tag.toLower())) continue;
        const auto path = config::permittedPath(policy, config::nativePath(weights), true);
        if (path.empty()) continue;
        seen.insert(tag.toLower());
        if (display.isEmpty()) {
            const auto canonicalTag = canonicalOcrTag(tag.toStdString());
            const auto spec = std::ranges::find_if(languages, [&](const auto& language) { return canonicalTag == language.tag; });
            display = spec == std::end(languages) ? tag : QString::fromUtf8(spec->name);
        }
        packs.push_back({tag.toStdString(), display.toStdString(), path});
    }
    return packs;
}

std::vector<contracts::OcrLanguageComponent> makeOcrCatalog(bool bundledReady, bool localReady,
    std::span<const contracts::OcrLanguageComponent> windowsLanguages) {
    using namespace contracts;
    std::vector<OcrLanguageComponent> result;
    const auto packs = localReady ? discoverLocalOcrPacks() : std::vector<LocalOcrPack>{};
    for (const auto& entry : languages) {
        const bool builtIn = std::string_view(entry.tag) == "zh-Hans-CN" || std::string_view(entry.tag) == "en-US";
        const auto local = std::ranges::find_if(packs, [&](const auto& pack) { return canonicalOcrTag(pack.tag) == entry.tag; });
        if (builtIn && bundledReady) result.push_back({entry.tag, entry.name, OcrLanguageSource::Bundled});
        else if (local != packs.end()) result.push_back({local->tag, local->displayName, OcrLanguageSource::LocalModel});
        else {
            const auto windows = std::ranges::find_if(windowsLanguages, [&](const auto& component) {
                return canonicalOcrTag(component.tag) == entry.tag;
            });
            if (windows != windowsLanguages.end()) result.push_back(*windows);
            else result.push_back({entry.tag, entry.name, OcrLanguageSource::Unavailable});
        }
    }
    for (const auto& pack : packs) {
        const auto tag = canonicalOcrTag(pack.tag);
        if (std::ranges::any_of(result, [&](const auto& entry) { return canonicalOcrTag(entry.tag) == tag; })) continue;
        result.push_back({pack.tag, pack.displayName, OcrLanguageSource::LocalModel});
    }
    for (const auto& component : windowsLanguages) {
        const auto tag = canonicalOcrTag(component.tag);
        if (std::ranges::none_of(result, [&](const auto& entry) { return canonicalOcrTag(entry.tag) == tag; }))
            result.push_back(component);
    }
    return result;
}

}  // namespace swooframe::core::ocr
