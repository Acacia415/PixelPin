#include "ui/overlay/overlay_canvas_bridge.hpp"
#include "ui/overlay/annotation_session_preferences.hpp"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {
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

void loadTextStyle(const QJsonObject& object, contracts::AnnotationStyle& style) {
    const auto family = object.value("text_font_family").toString().trimmed();
    style.fontFamily = family.isEmpty() || family.size() > 128 ? "Microsoft YaHei UI" : family.toStdString();
    const auto size = object.value("text_custom_size").toInt();
    style.fontSize = size <= 0 ? 20 : std::clamp(size, 8, 144);
    style.textBold = object.value("text_bold").toBool(true);
    style.textItalic = object.value("text_italic").toBool(false);
    style.featheredOutline = object.value("text_outline").toBool(true);
    style.textBackground = object.value("text_background").toBool(false);
    const auto color = [&](const char* key, contracts::RgbaColor fallback) {
        const QColor value(object.value(key).toString());
        if (!value.isValid()) return fallback;
        return contracts::RgbaColor{uint8_t(value.red()), uint8_t(value.green()), uint8_t(value.blue()), uint8_t(value.alpha())};
    };
    style.outlineColor = color("text_outline_color", {255, 255, 255, 255});
    style.textBackgroundColor = color("text_background_color", {24, 24, 27, 153});
}

QJsonObject textStyle(const contracts::AnnotationStyle& style) {
    const auto name = [](contracts::RgbaColor color) {
        return QColor(color.r, color.g, color.b, color.a).name(color.a == 255 ? QColor::HexRgb : QColor::HexArgb);
    };
    return {
        {"text_font_family", QString::fromStdString(style.fontFamily)},
        {"text_custom_size", style.fontSize},
        {"text_bold", style.textBold},
        {"text_italic", style.textItalic},
        {"text_outline", style.featheredOutline},
        {"text_outline_color", name(style.outlineColor)},
        {"text_background", style.textBackground},
        {"text_background_color", name(style.textBackgroundColor)}
    };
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
    style.manualIndependentTiles = mosaic == QStringLiteral("independent_tiles");
    if (mosaic == QStringLiteral("pixelate") || style.manualIndependentTiles) style.mosaicKind = AnnotationKind::Mosaic;
    else if (mosaic == QStringLiteral("blur")) style.mosaicKind = AnnotationKind::GaussianBlur;
    else if (mosaic == QStringLiteral("smart_erase") && style.smartEraseAvailable) style.mosaicKind = AnnotationKind::SmartErase;
    style.eraserRectangle = subs.value("eraser_mode").toString() == QStringLiteral("rect");
    style.eraserCornerRadius = qRound(std::clamp(subs.value("eraser_rect_round_radius").toDouble(style.eraserCornerRadius), 0.0, 500.0));
    const auto drawMode = subs.value("mosaic_draw_mode").toString();
    style.automaticMosaic = drawMode == QStringLiteral("auto");
    style.coreStyle.mosaicShape = drawMode == QStringLiteral("ellipse") ? contracts::MosaicShape::Ellipse
        : drawMode == QStringLiteral("brush") ? contracts::MosaicShape::Brush : contracts::MosaicShape::Rectangle;
    const auto spotlight = subs.value("spotlight_mode").toString();
    if (spotlight == QStringLiteral("magnifier")) style.spotlightKind = AnnotationKind::MagnifierLens;
    else if (spotlight == QStringLiteral("spotlight")) style.spotlightKind = AnnotationKind::Spotlight;
    auto& lens = style.coreStyle.lens;
    lens.rectangular = subs.value("spotlight_shape").toString() == QStringLiteral("rect");
    lens.magnification = std::clamp(subs.value("spotlight_magnification").toDouble(2.0), 1.0, 4.0);
    lens.shadow = subs.value("spotlight_shadow").toBool(true);
    lens.eraseMarks = subs.value("spotlight_erase_mark").toBool(false);
    lens.cornerRadius = std::clamp(subs.value("spotlight_round_radius").toDouble(), 0.0, 500.0);
}

QJsonObject subtools(const ToolbarUiStyle& style) {
    return {
        {"geometry_shape", style.geometryKind == AnnotationKind::Ellipse ? "ellipse" : "rect"},
        {"geometry_filled", style.coreStyle.filled},
        {"pencil_mode", style.pencilKind == AnnotationKind::Highlighter ? "marker" : "pencil"},
        {"arrow_mode", style.arrowKind == AnnotationKind::Polyline ? "polyline"
                       : style.arrowKind == AnnotationKind::Line ? "line" : "arrow"},
        {"mosaic_mode", style.manualIndependentTiles ? "independent_tiles" : style.mosaicKind == AnnotationKind::SmartErase ? "smart_erase"
                        : style.mosaicKind == AnnotationKind::GaussianBlur ? "blur" : "pixelate"},
        {"mosaic_draw_mode", style.automaticMosaic ? "auto" : style.coreStyle.mosaicShape == contracts::MosaicShape::Brush ? "brush"
                             : style.coreStyle.mosaicShape == contracts::MosaicShape::Ellipse ? "ellipse" : "rect"},
        {"eraser_mode", style.eraserRectangle ? "rect" : "brush"},
        {"eraser_rect_round_radius", style.eraserCornerRadius},
        {"spotlight_mode", style.spotlightKind == AnnotationKind::MagnifierLens ? "magnifier" : "spotlight"},
        {"spotlight_shape", style.coreStyle.lens.rectangular ? "rect" : "ellipse"},
        {"spotlight_magnification", style.coreStyle.lens.magnification},
        {"spotlight_shadow", style.coreStyle.lens.shadow},
        {"spotlight_erase_mark", style.coreStyle.lens.eraseMarks},
        {"spotlight_round_radius", style.coreStyle.lens.cornerRadius}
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
    loadTextStyle(profile.value("text_style").toObject(), uiStyle_.coreStyle);
    uiStyle_.eraserCornerRadius = qRound(std::clamp(profile.value("eraser_rect_round_radius").toDouble(), 0.0, 500.0));
    uiStyle_.watermarkMode = uiStyle_.automaticMosaic = false;
    if (settings_.mark_remember_toolbar_selection)
        loadSubtools(profile.value("subtool_selections").toObject(), uiStyle_);
    uiStyle_.manualPixelateStrength = std::clamp(profile.value("MarkBar.Mosaic.MosaicStrength").toInt(5), 2, 28);
    uiStyle_.manualTileSize = std::clamp(profile.value("MarkBar.Mosaic.TileSize").toInt(12), 2, 28);
    uiStyle_.manualBlurStrength = std::clamp(profile.value("MarkBar.Mosaic.BlurStrength").toInt(10), 3, 50);
    uiStyle_.selectManualMosaic(uiStyle_.mosaicKind, uiStyle_.manualIndependentTiles);
    const auto remembered = profile.value(pin ? "last_pin_tool" : "last_screenshot_tool").toString();
    const auto allowed = parseMarkToolbarSlots(QString::fromStdString(settings_.mark_toolbar_buttons));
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

void OverlayCanvasBridge::rememberEraserRadius(int radius) {
    const auto previous = uiStyle_;
    uiStyle_.eraserCornerRadius = std::clamp(radius, 0, 500);
    updateProfile(statePath(markingStore_), [&](QJsonObject& profile) {
        profile.insert("eraser_rect_round_radius", uiStyle_.eraserCornerRadius);
    });
    saveMarkStyle(previous, uiStyle_);
}

void OverlayCanvasBridge::saveMarkStyle(const ToolbarUiStyle& before, const ToolbarUiStyle& after) {
    if (!markingStore_) return;
    const bool colorChanged = before.coreStyle.strokeColor != after.coreStyle.strokeColor &&
        !(activeSlot_ == QStringLiteral("text") && after.watermarkMode);
    const auto beforeModes = subtools(before), afterModes = subtools(after);
    const bool modesChanged = settings_.mark_remember_toolbar_selection && beforeModes != afterModes;
    const bool returnedToTool = specialTool(activeSlot_, before) && !specialTool(activeSlot_, after);
    const auto beforeText = textStyle(before.coreStyle), afterText = textStyle(after.coreStyle);
    const bool textChanged = activeSlot_ == QStringLiteral("text") && !after.watermarkMode && beforeText != afterText;
    const bool pixelateChanged = before.manualPixelateStrength != after.manualPixelateStrength;
    const bool tileSizeChanged = before.manualTileSize != after.manualTileSize;
    const bool blurChanged = before.manualBlurStrength != after.manualBlurStrength;
    if (!(colorChanged || modesChanged || returnedToTool || textChanged || pixelateChanged || tileSizeChanged || blurChanged)) return;
    updateProfile(statePath(markingStore_), [&](QJsonObject& profile) {
        if (pixelateChanged) profile.insert("MarkBar.Mosaic.MosaicStrength", after.manualPixelateStrength);
        if (tileSizeChanged) profile.insert("MarkBar.Mosaic.TileSize", after.manualTileSize);
        if (blurChanged) profile.insert("MarkBar.Mosaic.BlurStrength", after.manualBlurStrength);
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
        if (textChanged) {
            auto text = profile.value("text_style").toObject();
            for (auto it = afterText.begin(); it != afterText.end(); ++it)
                if (beforeText.value(it.key()) != it.value()) text.insert(it.key(), it.value());
            profile.insert("text_style", text);
        }
        if (returnedToTool && (!pinMarkup_ || settings_.mark_remember_last_tool_pin))
            profile.insert(pinMarkup_ ? "last_pin_tool" : "last_screenshot_tool", activeSlot_);
    });
}

}  // namespace swooframe::ui
