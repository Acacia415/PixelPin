#include "settings_internal.hpp"
#include "swooframe/contracts/builtin_shortcuts.hpp"

#include "swooframe/contracts/global_shortcuts.hpp"
#include "../input/hotkey_chord.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequence>
#include <QSet>

namespace swooframe::core::config {
namespace {

std::optional<QString> canonicalKey(QString text) {
    text = text.trimmed();
    if (text.isEmpty() || text == "Ctrl" || text == "Alt" || text == "Shift" || text == "Meta") return text;
    const auto parsed = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (parsed.count() != 1 || parsed[0].key() == Qt::Key_unknown) return {};
    const auto result = parsed.toString(QKeySequence::PortableText);
    if (result.isEmpty()) return {};
    return result;
}

}  // namespace

// Older profiles may have assigned a newly introduced default to another action.
void preserveShortcutOverrides(SettingsData& data, QJsonObject& extras, const QJsonObject& fields) {
    QSet<unsigned> claimed;
    const auto reserve = [&](const QString& key) {
        if (const auto chord = input::parseHotkey(key)) claimed.insert(chord->modifiers << 8 | chord->key);
    };
    const auto actions = QJsonDocument::fromJson(extras.value("global_shortcut_actions").toString().toUtf8()).array();
    for (const auto& action : actions)
        if (action.toObject().value("enabled").toBool(true)) reserve(action.toObject().value("shortcut").toString());
    for (const auto& spec : contracts::globalShortcuts)
        if (fields.contains(spec.field)) reserve(QString::fromStdString(data.*spec.key));
    const SettingsData defaults;
    for (const auto& spec : contracts::globalShortcuts) {
        if (fields.contains(spec.field) || data.*spec.key != defaults.*spec.key) continue;
        const auto chord = input::parseHotkey(QString::fromStdString(data.*spec.key));
        if (chord && claimed.contains(chord->modifiers << 8 | chord->key)) (data.*spec.key).clear();
    }

    auto overrides = QJsonDocument::fromJson(extras.value("builtin_shortcut_overrides").toString().toUtf8()).object();
    if (overrides.isEmpty()) return;
    bool changed = false;
    for (const auto& spec : contracts::builtinShortcuts) {
        if (!overrides.contains(spec.id)) continue;
        const auto key = canonicalKey(overrides.value(spec.id).toString());
        if (!key || key->isEmpty()) continue;
        for (const auto& other : contracts::builtinShortcuts) {
            if ((spec.windows & other.windows) && !overrides.contains(other.id) && *key == QLatin1StringView(other.defaultKey)) {
                overrides.insert(other.id, QString{});
                changed = true;
            }
        }
    }
    if (changed) extras.insert("builtin_shortcut_overrides", QString::fromUtf8(QJsonDocument(overrides).toJson(QJsonDocument::Compact)));
}

bool validBuiltinShortcuts(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    const auto doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject()) return false;
    const auto overrides = doc.object();
    QSet<QString> used[9];
    qsizetype recognized = 0;
    for (const auto& binding : contracts::builtinShortcuts) {
        auto key = QString::fromLatin1(binding.defaultKey);
        const auto id = QLatin1StringView(binding.id);
        if (overrides.contains(id)) {
            ++recognized;
            const auto value = overrides.value(id);
            if (!value.isString()) return false;
            const auto parsed = canonicalKey(value.toString());
            if (!parsed) return false;
            key = *parsed;
        }
        if (key.isEmpty()) continue;
        for (std::size_t window = 0; window < std::size(used); ++window) {
            if (!(binding.windows & (1u << window))) continue;
            if (used[window].contains(key)) return false;
            used[window].insert(key);
        }
    }
    return recognized == overrides.size();
}

}  // namespace swooframe::core::config
