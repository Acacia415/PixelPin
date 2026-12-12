#include "settings_internal.hpp"
#include "pixelpin/contracts/builtin_shortcuts.hpp"

#include <QJsonDocument>
#include <QKeySequence>
#include <QSet>

namespace pixelpin::core::config {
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

bool validBuiltinShortcuts(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    const auto doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject()) return false;
    const auto overrides = doc.object();
    QSet<QString> used[4];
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
            if (binding.fixed) {
                if (*parsed != "Esc") return false;
            } else if (*parsed == "Esc" || parsed->endsWith("+Esc")) {
                return false;
            }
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

}  // namespace pixelpin::core::config
