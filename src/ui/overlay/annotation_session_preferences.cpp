#include "ui/overlay/overlay_canvas_bridge.hpp"
#include "ui/overlay/annotation_session_preferences.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

#include "pixelpin/contracts/i_settings_store.hpp"

namespace pixelpin::ui {
namespace {

using contracts::AnnotationKind;

QString statePath(const contracts::ISettingsStore* store, const char* name = "mark_state.json") {
    if (!store) return {};
    const auto path = store->storagePolicy().dataDirectory / name;
    return store->isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

QJsonObject readProfile(const QString& path) {
    if (path.isEmpty()) return {};
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly) || input.size() > 16384) return {};
    return QJsonDocument::fromJson(input.read(16385)).object();
}

void updateProfile(const QString& path, const auto& edit) {
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(250)) return;
    auto profile = readProfile(path);
    edit(profile);
    const auto bytes = QJsonDocument(profile).toJson(QJsonDocument::Compact);
    if (bytes.size() > 16384) return;
    QSaveFile output(path);
    if (output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size())
        output.commit();
}

bool colorTool(const QString& slot) {
    using namespace Qt::StringLiterals;
    return slot == "geometry"_L1 || slot == "pencil"_L1 || slot == "arrow"_L1 ||
           slot == "text"_L1 || slot == "serial"_L1 || slot == "spotlight"_L1;
}

QColor profileColor(const QJsonValue& raw) {
    const QColor color(raw.toString());
    return color.isValid() ? color : QColor(QStringLiteral("#ef4444"));
}

bool specialTool(const QString& slot, const ToolbarUiStyle& style) {
    return (slot == QStringLiteral("text") && style.watermarkMode) ||
           (slot == QStringLiteral("mosaic") && style.automaticMosaic);
}

void loadSubtools(const QJsonObject& subs, ToolbarUiStyle& style) {
    const auto shape = subs.value("geometry_shape").toString();
    if (shape == QStringLiteral("rect") || shape == QStringLiteral("ellipse")) {
        style.geometryKind = shape == QStringLiteral("ellipse") ? AnnotationKind::Ellipse : AnnotationKind::Rectangle;
    }
    style.coreStyle.filled = subs.value("geometry_filled").toBool(style.coreStyle.filled);
    const auto pencil = subs.value("pencil_mode").toString();
    if (pencil == QStringLiteral("pencil") || pencil == QStringLiteral("marker")) {
        style.pencilKind = pencil == QStringLiteral("marker") ? AnnotationKind::Highlighter : AnnotationKind::Brush;
    }
    const auto arrow = subs.value("arrow_mode").toString();
    if (arrow == QStringLiteral("arrow")) style.arrowKind = AnnotationKind::Arrow;
    else if (arrow == QStringLiteral("line")) style.arrowKind = AnnotationKind::Line;
    else if (arrow == QStringLiteral("polyline")) style.arrowKind = AnnotationKind::Polyline;
    const auto mosaic = subs.value("mosaic_mode").toString();
    if (mosaic == QStringLiteral("pixelate")) style.mosaicKind = AnnotationKind::Mosaic;
    else if (mosaic == QStringLiteral("blur")) style.mosaicKind = AnnotationKind::GaussianBlur;
    else if (mosaic == QStringLiteral("smart_erase") && style.smartEraseAvailable) style.mosaicKind = AnnotationKind::SmartErase;
    const auto spotlight = subs.value("spotlight_mode").toString();
    if (spotlight == QStringLiteral("magnifier")) style.spotlightKind = AnnotationKind::MagnifierLens;
    else if (spotlight == QStringLiteral("spotlight")) style.spotlightKind = AnnotationKind::Spotlight;
}

QJsonObject subtools(const ToolbarUiStyle& style) {
    return {
        {"geometry_shape", style.geometryKind == AnnotationKind::Ellipse ? "ellipse" : "rect"},
        {"geometry_filled", style.coreStyle.filled},
        {"pencil_mode", style.pencilKind == AnnotationKind::Highlighter ? "marker" : "pencil"},
        {"arrow_mode", style.arrowKind == AnnotationKind::Polyline ? "polyline"
                       : style.arrowKind == AnnotationKind::Line ? "line" : "arrow"},
        {"mosaic_mode", style.mosaicKind == AnnotationKind::SmartErase ? "smart_erase"
                        : style.mosaicKind == AnnotationKind::GaussianBlur ? "blur" : "pixelate"},
        {"spotlight_mode", style.spotlightKind == AnnotationKind::MagnifierLens ? "magnifier" : "spotlight"}
    };
}

}  // namespace

void resetGlobalAnnotationSerial(const contracts::ISettingsStore* store) {
    const auto path = statePath(store, "serial_state.json");
    if (path.isEmpty() || !QFile::exists(path)) return;
    QLockFile lock(path + QStringLiteral(".lock"));
    if (lock.tryLock(250)) QFile::remove(path);
}

int32_t OverlayCanvasBridge::takeSerialNumber() {
    const auto successor = [](int32_t number) { return number == INT32_MAX ? number : number + 1; };
    int32_t next = settings_.serial_start_from_zero ? 0 : 1;
    for (const auto& primitive : engine_->primitives()) {
        if (primitive.kind == AnnotationKind::SerialNumber) next = std::max(next, successor(primitive.serialNumber));
    }
    if (settings_.serial_global_counting) {
        updateProfile(statePath(markingStore_, "serial_state.json"), [&](QJsonObject& profile) {
            const auto value = profile.value("global_serial_index").toInt(-1);
            if (value >= 0 && value <= 1'000'000) next = std::max(next, value);
            profile.insert("global_serial_index", successor(next));
        });
    }
    return next;
}

void OverlayCanvasBridge::restoreMarkToolbar(bool pin) {
    pinMarkup_ = pin;
    const bool remember = pin ? settings_.mark_remember_last_tool_pin : settings_.mark_remember_last_tool_screenshot;
    if (!markingStore_) {
        if (!remember) dismissMarkTool();
        return;
    }
    const auto profile = readProfile(statePath(markingStore_));
    if (settings_.mark_remember_toolbar_selection)
        loadSubtools(profile.value("subtool_selections").toObject(), uiStyle_);
    const auto remembered = profile.value(pin ? "last_pin_tool" : "last_screenshot_tool").toString();
    const auto allowed = parseMarkToolbarSlots(QString::fromStdString(settings_.mark_toolbar_buttons));
    uiStyle_.watermarkMode = uiStyle_.automaticMosaic = false;
    uiStyle_.setQStrokeColor(profileColor(profile.value("shared_color")));
    const auto slot = remember && allowed.contains(remembered) ? remembered : QString{};
    if (activeSlot_ == slot) {
        syncMarkStrokeColor();
        emit canvasChanged();
    } else {
        selectMarkTool(slot, false);
    }
}

void OverlayCanvasBridge::syncMarkStrokeColor() {
    if (!markingStore_ || !colorTool(activeSlot_)) return;
    const auto profile = readProfile(statePath(markingStore_));
    if (settings_.mark_same_color_for_all) {
        uiStyle_.setQStrokeColor(profileColor(profile.value("shared_color")));
    } else if (activeSlot_ == QStringLiteral("text") && uiStyle_.watermarkMode) {
        uiStyle_.setQStrokeColor(uiStyle_.watermark.color);
    } else {
        uiStyle_.setQStrokeColor(profileColor(profile.value("tool_colors").toObject().value(activeSlot_)));
    }
}

void OverlayCanvasBridge::saveMarkTool() {
    if (specialTool(activeSlot_, uiStyle_) || (pinMarkup_ && !settings_.mark_remember_last_tool_pin)) return;
    updateProfile(statePath(markingStore_), [this](QJsonObject& profile) {
        profile.insert(pinMarkup_ ? "last_pin_tool" : "last_screenshot_tool",
                       activeSlot_.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(activeSlot_));
    });
}

void OverlayCanvasBridge::saveMarkStyle(const ToolbarUiStyle& before, const ToolbarUiStyle& after) {
    if (!markingStore_) return;
    const bool colorChanged = before.coreStyle.strokeColor != after.coreStyle.strokeColor &&
        !(activeSlot_ == QStringLiteral("text") && after.watermarkMode);
    const auto beforeModes = subtools(before), afterModes = subtools(after);
    const bool modesChanged = settings_.mark_remember_toolbar_selection && beforeModes != afterModes;
    const bool returnedToTool = specialTool(activeSlot_, before) && !specialTool(activeSlot_, after);
    if (!(colorChanged || modesChanged || returnedToTool)) return;
    updateProfile(statePath(markingStore_), [&](QJsonObject& profile) {
        if (colorChanged) {
            const auto color = after.qStrokeColor();
            const auto name = color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb);
            if (settings_.mark_same_color_for_all || !colorTool(activeSlot_)) {
                profile.insert("shared_color", name);
            } else {
                auto colors = profile.value("tool_colors").toObject();
                colors.insert(activeSlot_, name);
                profile.insert("tool_colors", colors);
            }
        }
        if (modesChanged) {
            auto modes = profile.value("subtool_selections").toObject();
            for (auto it = afterModes.begin(); it != afterModes.end(); ++it)
                if (beforeModes.value(it.key()) != it.value()) modes.insert(it.key(), it.value());
            profile.insert("subtool_selections", modes);
        }
        if (returnedToTool && (!pinMarkup_ || settings_.mark_remember_last_tool_pin))
            profile.insert(pinMarkup_ ? "last_pin_tool" : "last_screenshot_tool", activeSlot_);
    });
}

}  // namespace pixelpin::ui
