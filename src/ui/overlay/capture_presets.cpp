#include "ui/overlay/capture_presets.hpp"

#include <cmath>
#include <limits>
#include <utility>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStringList>
#include <QVariant>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {
namespace {

QList<CapturePreset> defaultPresets() {
    return {
        {QStringLiteral("小红书笔记"), QStringLiteral("3:4"), true, 1080, 1440, false, 0, 0, false, true},
        {QStringLiteral("短视频"), QStringLiteral("9:16"), true, 1080, 1920, false, 0, 0, false, true},
        {QStringLiteral("公众号首图"), QStringLiteral("2.35:1"), true, 900, 383, false, 0, 0, false, true},
        {QStringLiteral("B站视频封面"), {}, true, 1146, 717, false, 0, 0, false, true},
        {QStringLiteral("电商主图"), QStringLiteral("1:1"), true, 800, 800, false, 0, 0, false, true},
    };
}

QString presetPath(const contracts::ISettingsStore& store, const char* name) {
    const auto path = store.storagePolicy().dataDirectory / name;
    return store.isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

bool enabled(const QJsonValue& value) {
    switch (value.type()) {
    case QJsonValue::Bool: return value.toBool();
    case QJsonValue::Double: return value.toDouble() != 0.0;
    case QJsonValue::String: return !value.toString().isEmpty();
    case QJsonValue::Array: return !value.toArray().isEmpty();
    case QJsonValue::Object: return !value.toObject().isEmpty();
    default: return false;
    }
}

std::optional<int> integer(const QJsonValue& value, int fallback) {
    if (value.isUndefined()) return fallback;
    if (value.isBool()) return static_cast<int>(value.toBool());
    if (value.isDouble()) {
        const double number = std::trunc(value.toDouble());
        if (number >= std::numeric_limits<int>::min() && number <= std::numeric_limits<int>::max())
            return static_cast<int>(number);
    }
    if (value.isString()) {
        bool valid = false;
        const int number = value.toString().toInt(&valid);
        if (valid) return number;
    }
    return std::nullopt;
}

bool normalize(CapturePreset& preset) {
    if (!preset.sizeEnabled && !preset.positionEnabled) return false;
    if (preset.sizeEnabled && (preset.width < 1 || preset.height < 1)) return false;
    if (!preset.sizeEnabled) preset.lockRatio = false;
    preset.description = preset.description.trimmed();
    preset.title = preset.title.trimmed();
    if (preset.title.isEmpty()) preset.title = preset.defaultTitle();
    return true;
}

std::optional<CapturePreset> decode(const QJsonValue& value) {
    if (!value.isObject()) return std::nullopt;
    const auto fields = value.toObject();
    const auto width = integer(fields.value(QStringLiteral("width")), 800);
    const auto height = integer(fields.value(QStringLiteral("height")), 600);
    const auto x = integer(fields.value(QStringLiteral("x")), 0);
    const auto y = integer(fields.value(QStringLiteral("y")), 0);
    if (!width || !height || !x || !y) return std::nullopt;

    CapturePreset preset{
        fields.value(QStringLiteral("title")).toVariant().toString(),
        fields.value(QStringLiteral("description")).toVariant().toString(),
        enabled(fields.value(QStringLiteral("size_enabled"))), *width, *height,
        enabled(fields.value(QStringLiteral("position_enabled"))), *x, *y,
        enabled(fields.value(QStringLiteral("lock_ratio"))),
        enabled(fields.value(QStringLiteral("builtin")))};
    return normalize(preset) ? std::optional(preset) : std::nullopt;
}

std::optional<QList<CapturePreset>> readPresets(const QString& path) {
    if (path.isEmpty()) return std::nullopt;
    QFile file(path);
    if (!file.exists()) return defaultPresets();
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (!document.isArray() || file.error() != QFile::NoError) return std::nullopt;

    QList<CapturePreset> result;
    for (const auto& entry : document.array()) {
        if (auto preset = decode(entry)) result.append(std::move(*preset));
    }
    return result;
}

bool writePresets(const QString& path, const QList<CapturePreset>& presets) {
    QJsonArray entries;
    for (const auto& preset : presets) {
        entries.append(QJsonObject{
            {QStringLiteral("title"), preset.title}, {QStringLiteral("description"), preset.description},
            {QStringLiteral("size_enabled"), preset.sizeEnabled},
            {QStringLiteral("width"), preset.width}, {QStringLiteral("height"), preset.height},
            {QStringLiteral("position_enabled"), preset.positionEnabled},
            {QStringLiteral("x"), preset.x}, {QStringLiteral("y"), preset.y},
            {QStringLiteral("lock_ratio"), preset.lockRatio}, {QStringLiteral("builtin"), preset.builtin},
        });
    }
    const auto data = QJsonDocument(entries).toJson();
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

}  // namespace

QString CapturePreset::defaultTitle() const {
    QStringList parts;
    if (positionEnabled) parts.append(QStringLiteral("%1,%2").arg(x).arg(y));
    if (sizeEnabled) parts.append(QStringLiteral("%1x%2").arg(width).arg(height));
    return parts.join(u' ');
}

QString CapturePreset::summary() const {
    QStringList parts;
    if (positionEnabled) parts.append(QStringLiteral("(%1, %2)").arg(x).arg(y));
    if (sizeEnabled) parts.append(QStringLiteral("%1 × %2").arg(width).arg(height));
    if (!description.isEmpty()) parts.append(QStringLiteral("(%1)").arg(description));
    if (sizeEnabled && lockRatio) parts.append(QStringLiteral("锁定比例"));
    return parts.join(u' ');
}

QString CapturePreset::label() const {
    return QStringLiteral("%1   %2").arg(title, summary()).trimmed();
}

std::optional<QList<CapturePreset>> CapturePresetStore::load() const {
    return store_ ? readPresets(presetPath(*store_, "presets.json")) : std::optional(defaultPresets());
}

bool CapturePresetStore::append(CapturePreset preset) const {
    if (!normalize(preset)) return false;
    return update([&](QList<CapturePreset>& presets) {
        presets.append(std::move(preset));
        return true;
    });
}

bool CapturePresetStore::removeAt(int row, const CapturePreset& expected) const {
    return update([&](QList<CapturePreset>& presets) {
        if (row < 0 || row >= presets.size() || presets.at(row) != expected) return false;
        presets.removeAt(row);
        return true;
    });
}

bool CapturePresetStore::restoreDefaults() const {
    return update([](QList<CapturePreset>& presets) {
        presets = defaultPresets();
        return true;
    }, true);
}

bool CapturePresetStore::update(const Edit& edit, bool reset) const {
    if (!store_) return false;
    const auto path = presetPath(*store_, "presets.json");
    const auto lockPath = presetPath(*store_, "presets.json.lock");
    if (path.isEmpty() || lockPath.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QLockFile lock(lockPath);
    if (!lock.tryLock(500)) return false;
    auto presets = reset ? std::optional(QList<CapturePreset>{}) : readPresets(path);
    return presets && edit(*presets) && writePresets(path, *presets);
}

}  // namespace swooframe::ui
