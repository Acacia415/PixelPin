#include "settings_internal.hpp"

#include <QJsonDocument>
#include <QKeySequence>
#include <QSet>

namespace pixelpin::core::config {
namespace {

enum Window : unsigned { captureWindow = 1, pinWindow = 2, editorWindow = 4, longShotWindow = 8 };

struct Shortcut {
    QLatin1StringView id;
    QLatin1StringView key;
    unsigned windows;
};

constexpr Shortcut shortcuts[] = {
    {QLatin1StringView("capture.close"), QLatin1StringView("Esc"), captureWindow},
    {QLatin1StringView("capture.copy"), QLatin1StringView("Ctrl+C"), captureWindow},
    {QLatin1StringView("capture.confirm"), QLatin1StringView("Return"), captureWindow},
    {QLatin1StringView("capture.save"), QLatin1StringView("Ctrl+S"), captureWindow},
    {QLatin1StringView("capture.pin"), QLatin1StringView("Ctrl+T"), captureWindow},
    {QLatin1StringView("capture.translate"), QLatin1StringView("Ctrl+Shift+T"), captureWindow},
    {QLatin1StringView("capture.full"), QLatin1StringView("Ctrl+A"), captureWindow},
    {QLatin1StringView("capture.polygon"), QLatin1StringView("G"), captureWindow},
    {QLatin1StringView("capture.polygon_undo"), QLatin1StringView("Backspace"), captureWindow},
    {QLatin1StringView("capture.history_area_prev"), QLatin1StringView("R"), captureWindow},
    {QLatin1StringView("capture.history_area_next"), QLatin1StringView("Shift+R"), captureWindow},
    {QLatin1StringView("capture.history_image_prev"), QLatin1StringView("PgUp"), captureWindow},
    {QLatin1StringView("capture.history_image_next"), QLatin1StringView("PgDown"), captureWindow},
    {QLatin1StringView("capture.color"), QLatin1StringView("C"), captureWindow},
    {QLatin1StringView("capture.coords"), QLatin1StringView("P"), captureWindow},
    {QLatin1StringView("capture.toggle_toolbar"), QLatin1StringView("Space"), captureWindow},
    {QLatin1StringView("capture.long"), QLatin1StringView("L"), captureWindow},
    {QLatin1StringView("capture.record"), QLatin1StringView("V"), captureWindow},
    {QLatin1StringView("capture.window_pin"), QLatin1StringView("W"), captureWindow},
    {QLatin1StringView("capture.auxiliary"), QLatin1StringView("Alt"), captureWindow},
    {QLatin1StringView("capture.color_format"), QLatin1StringView("Shift"), captureWindow},
    {QLatin1StringView("capture.cursor"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.qrcode"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.record_pause"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.detect_mode"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.mode_next"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.mode_prev"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.quick_save"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.print"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.ocr_copy"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.coords_copy"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.document"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.table"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.formula"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.scroll_up"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.scroll_down"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.refresh"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("pin.close"), QLatin1StringView("Esc"), pinWindow},
    {QLatin1StringView("pin.copy"), QLatin1StringView("Ctrl+C"), pinWindow},
    {QLatin1StringView("pin.save"), QLatin1StringView("Ctrl+S"), pinWindow},
    {QLatin1StringView("pin.replace"), QLatin1StringView("Ctrl+V"), pinWindow},
    {QLatin1StringView("pin.penetration"), QLatin1StringView("Ctrl+T"), pinWindow},
    {QLatin1StringView("pin.lock"), QLatin1StringView("Ctrl+L"), pinWindow},
    {QLatin1StringView("pin.destroy"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.topmost"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.mark_bar"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.shadow"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.settings"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.plain_text"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.html_text"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.thumbnail"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.title"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.hide_marks"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.new_group"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.hide_others"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.switch_pin"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.text_selection"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.text_plain"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("pin.select_all_text"), QLatin1StringView(""), pinWindow},
    {QLatin1StringView("marks.undo"), QLatin1StringView("Ctrl+Z"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.redo"), QLatin1StringView("Ctrl+Y"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.clear"), QLatin1StringView("Ctrl+Shift+Z"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.watermark"), QLatin1StringView("Shift+J"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.mosaic_auto"), QLatin1StringView("Shift+S"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.geometry"), QLatin1StringView("Shift+1"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.line"), QLatin1StringView("Shift+2"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.arrow"), QLatin1StringView("Shift+3"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.serial"), QLatin1StringView("Shift+4"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.pencil"), QLatin1StringView("Shift+5"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.marker"), QLatin1StringView("Shift+6"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.mosaic"), QLatin1StringView("Shift+7"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.text"), QLatin1StringView("Shift+8"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.eraser"), QLatin1StringView("Shift+9"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.spotlight"), QLatin1StringView("Shift+0"), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.secondary"), QLatin1StringView(""), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("marks.magnifier"), QLatin1StringView(""), captureWindow | pinWindow | editorWindow},
    {QLatin1StringView("long.close"), QLatin1StringView("Esc"), longShotWindow},
    {QLatin1StringView("long.copy"), QLatin1StringView("Ctrl+C"), longShotWindow},
    {QLatin1StringView("long.confirm"), QLatin1StringView("Return"), longShotWindow},
    {QLatin1StringView("long.pin"), QLatin1StringView("Ctrl+T"), longShotWindow},
    {QLatin1StringView("long.save"), QLatin1StringView("Ctrl+S"), longShotWindow},
    {QLatin1StringView("long.quick_save"), QLatin1StringView(""), longShotWindow},
    {QLatin1StringView("long.auto_scroll"), QLatin1StringView(""), longShotWindow},
    {QLatin1StringView("long.crop_start"), QLatin1StringView(""), longShotWindow},
    {QLatin1StringView("long.crop_end"), QLatin1StringView(""), longShotWindow},
    {QLatin1StringView("long.start_stop"), QLatin1StringView(""), longShotWindow},
    {QLatin1StringView("long.ocr_copy"), QLatin1StringView(""), longShotWindow},
    {QLatin1StringView("editor.close"), QLatin1StringView("Esc"), editorWindow},
    {QLatin1StringView("editor.copy"), QLatin1StringView("Ctrl+C"), editorWindow},
    {QLatin1StringView("editor.save"), QLatin1StringView("Ctrl+S"), editorWindow},
    {QLatin1StringView("capture.move_up"), QLatin1StringView("Up"), captureWindow},
    {QLatin1StringView("capture.shrink_up"), QLatin1StringView("Shift+Up"), captureWindow},
    {QLatin1StringView("capture.expand_up"), QLatin1StringView("Ctrl+Up"), captureWindow},
    {QLatin1StringView("pin.move_up"), QLatin1StringView("Up"), pinWindow},
    {QLatin1StringView("capture.cursor_up"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.move_down"), QLatin1StringView("Down"), captureWindow},
    {QLatin1StringView("capture.shrink_down"), QLatin1StringView("Shift+Down"), captureWindow},
    {QLatin1StringView("capture.expand_down"), QLatin1StringView("Ctrl+Down"), captureWindow},
    {QLatin1StringView("pin.move_down"), QLatin1StringView("Down"), pinWindow},
    {QLatin1StringView("capture.cursor_down"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.move_left"), QLatin1StringView("Left"), captureWindow},
    {QLatin1StringView("capture.shrink_left"), QLatin1StringView("Shift+Left"), captureWindow},
    {QLatin1StringView("capture.expand_left"), QLatin1StringView("Ctrl+Left"), captureWindow},
    {QLatin1StringView("pin.move_left"), QLatin1StringView("Left"), pinWindow},
    {QLatin1StringView("capture.cursor_left"), QLatin1StringView(""), captureWindow},
    {QLatin1StringView("capture.move_right"), QLatin1StringView("Right"), captureWindow},
    {QLatin1StringView("capture.shrink_right"), QLatin1StringView("Shift+Right"), captureWindow},
    {QLatin1StringView("capture.expand_right"), QLatin1StringView("Ctrl+Right"), captureWindow},
    {QLatin1StringView("pin.move_right"), QLatin1StringView("Right"), pinWindow},
    {QLatin1StringView("capture.cursor_right"), QLatin1StringView(""), captureWindow},
};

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
    for (const auto& binding : shortcuts) {
        auto key = binding.key.toString();
        if (overrides.contains(binding.id)) {
            ++recognized;
            const auto value = overrides.value(binding.id);
            if (!value.isString()) return false;
            const auto parsed = canonicalKey(value.toString());
            if (!parsed) return false;
            if (binding.key == "Esc") {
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
