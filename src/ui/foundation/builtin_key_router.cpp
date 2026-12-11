#include "ui/foundation/builtin_key_router.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>

#include "pixelpin/contracts/i_settings_store.hpp"

namespace pixelpin::ui {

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
    if (mod.testFlag(Qt::ShiftModifier) && !(mod & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        constexpr std::string_view shifted = ")!@#$%^&*(";
        if (key >= 0 && key <= 127) {
            const auto digit = shifted.find(char(key));
            if (digit != std::string_view::npos) key = Qt::Key_0 + int(digit);
        }
    }
    return QKeySequence(QKeyCombination(mod, Qt::Key(key))).toString(QKeySequence::PortableText);
}

std::string_view matchBuiltinKey(const QKeyEvent& event, contracts::ShortcutWindow window,
                                 const contracts::ISettingsStore* store, bool mixKeypad) {
    const auto chord = builtinKeyText(event, mixKeypad);
    if (chord.isEmpty()) return {};
    const auto overrides = store ? QJsonDocument::fromJson(QByteArray::fromStdString(store->shortcutPreferences().builtinOverrides)).object() :
                                   QJsonObject{};
    for (const auto& spec : contracts::builtinShortcuts) {
        if (!(spec.routedWindows & window)) continue;
        const auto binding = overrides.value(QLatin1StringView(spec.id)).toString(QString::fromLatin1(spec.defaultKey));
        if (binding == chord) return spec.id;
    }
    return {};
}

}  // namespace pixelpin::ui
