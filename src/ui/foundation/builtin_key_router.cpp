#include "ui/foundation/builtin_key_router.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {

QString builtinKeyText(const QKeyEvent& event, bool mixKeypad) {
    auto mod = event.modifiers();
    if (mixKeypad) mod &= ~Qt::KeypadModifier;
    int key = event.key();
    if (key == Qt::Key_Enter && mixKeypad) key = Qt::Key_Return;
    switch (key) {
    case Qt::Key_Shift: return QStringLiteral("Shift");
    case Qt::Key_Control: return QStringLiteral("Ctrl");
    case Qt::Key_Alt: return QStringLiteral("Alt");
    case Qt::Key_Meta: return QStringLiteral("Meta");
    default: break;
    }
    if (key == Qt::Key_Backtab) {
        key = Qt::Key_Tab;
        mod |= Qt::ShiftModifier;
    }
    if (mod.testFlag(Qt::ShiftModifier) && key >= 0 && key <= 127) {
        constexpr std::string_view shifted = ")!@#$%^&*(_+{}|:\"<>?~";
        constexpr std::string_view plain = "0123456789-=[]\\;',./`";
        const auto position = shifted.find(char(key));
        if (position != std::string_view::npos) key = plain[position];
    }
    return QKeySequence(QKeyCombination(mod, Qt::Key(key))).toString(QKeySequence::PortableText);
}

QString builtinShortcutText(std::string_view id, const contracts::ISettingsStore* store) {
    for (const auto& spec : contracts::builtinShortcuts) {
        if (id != spec.id) continue;
        const auto value = QString::fromLatin1(spec.defaultKey);
        if (!store) return value;
        const auto overrides = QJsonDocument::fromJson(QByteArray::fromStdString(store->shortcutPreferences().builtinOverrides));
        return overrides.object().value(QLatin1StringView(spec.id)).toString(value);
    }
    return {};
}

std::string_view matchBuiltinKey(const QKeyEvent& event, contracts::ShortcutWindow window,
                                 const contracts::ISettingsStore* store, bool mixKeypad) {
    const auto chord = builtinKeyText(event, mixKeypad);
    if (chord.isEmpty()) return {};
    const auto overrides = store ? QJsonDocument::fromJson(QByteArray::fromStdString(store->shortcutPreferences().builtinOverrides)).object() :
                                   QJsonObject{};
    for (const auto& spec : contracts::builtinShortcuts) {
        if (!(spec.routedWindows & window)) continue;
        auto binding = overrides.value(QLatin1StringView(spec.id)).toString(QString::fromLatin1(spec.defaultKey));
        if (mixKeypad && binding.contains(QStringLiteral("Num+"))) {
            binding.remove(QStringLiteral("Num+"));
            binding.replace(QStringLiteral("Enter"), QStringLiteral("Return"));
        }
        if (binding == chord) return spec.id;
    }
    return {};
}

}  // namespace swooframe::ui
