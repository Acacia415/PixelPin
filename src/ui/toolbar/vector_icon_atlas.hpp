#pragma once

#include <optional>
#include <utility>
#include <vector>

#include <QColor>
#include <QPixmap>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>

#include "pixelpin/contracts/annotation_types.hpp"
#include "pixelpin/contracts/geometry.hpp"
#include "ui/foundation/watermark.hpp"

class QPainter;
class QAbstractButton;

namespace pixelpin::ui {

inline constexpr const char* kToolbarAccentBlueHex = "#1677ff";
inline constexpr const char* kDefaultCaptureFunctionButtons =
    "translate:0,long_shot:0,record:0,pin:0,save:0,cancel:0,copy:0,"
    "ocr:1,ocr_doc:1,ocr_table:1,quick_save:1,latex_ocr:1,win_pin:1,print:2,image_edit:2";
inline constexpr const char* kDefaultMarkToolbarButtons =
    "geometry,pencil,arrow,text,serial,mosaic,eraser,spotlight";

struct AutomaticMosaicStyle {
    contracts::AnnotationKind kind = contracts::AnnotationKind::Mosaic;
    bool syncSameText = true;
    int pixelateStrength = 14, blurStrength = 18;
    bool operator==(const AutomaticMosaicStyle&) const = default;
};

inline bool hasIndependentTiles(const contracts::AnnotationPrimitive& item) {
    return item.kind == contracts::AnnotationKind::Mosaic && item.style.mosaicShape != contracts::MosaicShape::Inferred
        && item.style.fillColor.a == 255;
}

struct ToolbarUiStyle {
    contracts::AnnotationKind geometryKind = contracts::AnnotationKind::Rectangle;
    contracts::AnnotationKind pencilKind = contracts::AnnotationKind::Brush;
    contracts::AnnotationKind arrowKind = contracts::AnnotationKind::Arrow;
    contracts::AnnotationKind mosaicKind = contracts::AnnotationKind::Mosaic;
    contracts::AnnotationKind spotlightKind = contracts::AnnotationKind::MagnifierLens;
    contracts::AnnotationStyle coreStyle{.strokeColor = {239, 68, 68, 255}, .strokeWidth = 4, .fontSize = 20, .effectStrength = 5,
                                         .lens = {.magnification = 2.0}, .mosaicShape = contracts::MosaicShape::Rectangle};
    AutomaticMosaicStyle autoMosaic;
    int manualPixelateStrength = 5, manualBlurStrength = 10, manualTileSize = 12;
    bool manualIndependentTiles = false;
    WatermarkPreferences watermark;
    bool watermarkMode = false;
    bool eraserRectangle = false;
    int eraserCornerRadius = 0;
    bool automaticMosaic = false, smartEraseAvailable = false;
    int sizeIndex = 1;  // 0 -> 2px, 1 -> 4px, 2 -> 7px

    [[nodiscard]] contracts::AnnotationKind activeKindForSlot(const QString& slot) const;
    [[nodiscard]] contracts::AnnotationStyle styleFor(contracts::AnnotationKind kind) const {
        auto style = coreStyle;
        // Apply the opaque tint to the actual mask only. Other tools share coreStyle.
        if (kind == contracts::AnnotationKind::Mosaic) {
            style.fillColor = manualIndependentTiles ? contracts::RgbaColor{43, 54, 65, 255}
                                                     : contracts::RgbaColor{0, 0, 0, 0};
        }
        return style;
    }
    void selectManualMosaic(contracts::AnnotationKind kind, bool tiles = false) {
        mosaicKind = kind;
        manualIndependentTiles = tiles && kind == contracts::AnnotationKind::Mosaic;
        coreStyle.effectStrength = manualIndependentTiles ? manualTileSize :
            kind == contracts::AnnotationKind::GaussianBlur ? manualBlurStrength : manualPixelateStrength;
    }
    void setManualStrength(int value) {
        if (manualIndependentTiles) manualTileSize = value;
        else if (mosaicKind == contracts::AnnotationKind::GaussianBlur) manualBlurStrength = value;
        else if (mosaicKind == contracts::AnnotationKind::Mosaic) manualPixelateStrength = value;
        coreStyle.effectStrength = value;
    }
    [[nodiscard]] QColor qStrokeColor() const noexcept {
        return QColor(coreStyle.strokeColor.r, coreStyle.strokeColor.g, coreStyle.strokeColor.b, coreStyle.strokeColor.a);
    }
    void setQStrokeColor(const QColor& c) noexcept;
    bool operator==(const ToolbarUiStyle&) const = default;
};

struct CaptureFunctionSpec {
    QString action;
    QString label;
    QString shortcutHint;
    int defaultVisibility = 0;  // 0 = main bar, 1 = more menu, 2 = hidden
};

struct PartitionedFunctionButtons {
    QStringList alwaysShow;
    QStringList inMoreMenu;
    QStringList hidden;
};

[[nodiscard]] const std::vector<CaptureFunctionSpec>& captureFunctionSpecs();
[[nodiscard]] CaptureFunctionSpec findCaptureFunctionSpec(const QString& action);

[[nodiscard]] std::vector<std::pair<QString, int>> parseCaptureFunctionButtons(const QString& raw);
[[nodiscard]] QString formatCaptureFunctionButtons(const std::vector<std::pair<QString, int>>& entries);
[[nodiscard]] PartitionedFunctionButtons partitionCaptureFunctionButtons(const QString& raw);

[[nodiscard]] std::vector<QStringList> parseMarkToolbarColumns(const QString& raw);
[[nodiscard]] QStringList parseMarkToolbarSlots(const QString& raw);

[[nodiscard]] QPoint computeFloatingToolbarPosition(
    const contracts::PixelRect& primary,
    const QSize& toolbarSize,
    const contracts::PixelRect& limit,
    const std::optional<contracts::PixelRect>& secondary = std::nullopt,
    int gap = 12) noexcept;

void paintCaptureActionVectorIcon(
    QPainter& painter,
    const QString& action,
    const QColor& fg,
    bool inMainBar = true,
    const QColor& cardBackground = Qt::white);

void paintAnnotationToolVectorIcon(
    QPainter& painter,
    const QString& slot,
    const ToolbarUiStyle& style,
    const QColor& fg);

[[nodiscard]] QPixmap renderCaptureActionPixmap(const QString& action, int size = 20, bool transparent = true);
void setCaptureButtonIcon(QAbstractButton& button, const QString& action, const QString& label);
[[nodiscard]] QPixmap renderAnnotationToolPixmap(
    const QString& slot, const ToolbarUiStyle& style = {}, bool active = false, int size = 20);

}  // namespace pixelpin::ui
