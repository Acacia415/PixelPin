#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "swooframe/contracts/geometry.hpp"

namespace swooframe::contracts {

enum class AnnotationKind : uint8_t {
    Rectangle = 0,
    Ellipse = 1,
    Line = 2,
    Arrow = 3,
    Polyline = 4,
    SerialNumber = 5,
    Brush = 6,
    Highlighter = 7,
    Mosaic = 8,
    GaussianBlur = 9,
    Spotlight = 10,
    MagnifierLens = 11,
    FeatheredText = 12,
    SmartErase = 13,
    Watermark = 14,
    EraserRectangle = 15
};

struct RgbaColor {
    uint8_t r = 255;
    uint8_t g = 59;
    uint8_t b = 48;
    uint8_t a = 255;
    bool operator==(const RgbaColor&) const = default;
};

struct AnnotationLensStyle {
    double magnification = 0;
    double cornerRadius = 0;
    bool rectangular = false, shadow = true, eraseMarks = false;
    bool operator==(const AnnotationLensStyle&) const = default;
};

enum class MosaicShape : uint8_t { Inferred, Rectangle, Ellipse, Brush };

struct AnnotationStyle {
    RgbaColor strokeColor{255, 59, 48, 255};
    RgbaColor fillColor{0, 0, 0, 0};
    RgbaColor outlineColor{255, 255, 255, 255};
    int32_t strokeWidth = 3;
    int32_t fontSize = 16;
    int32_t cornerRadius = 0;
    int32_t effectStrength = 12;  // mosaic block px / blur sigma / zoom factor x10
    bool filled = false;
    bool featheredOutline = true;
    std::string fontFamily = "Microsoft YaHei UI";
    int32_t serialTextSizeLevel = -1;
    int32_t serialArrowSizeLevel = 1;
    bool serialCustomForeground = false;
    bool smoothBrush = true;
    bool roundLineCap = true;
    bool roundLineJoin = true;
    bool textBold = true, textItalic = false, textBackground = false;
    RgbaColor textBackgroundColor{24, 24, 27, 153};
    AnnotationLensStyle lens;
    MosaicShape mosaicShape = MosaicShape::Inferred;
    // Manual mosaic only. Generate opaque tiles without sampling the image.
    bool independentMosaic = false;
    bool operator==(const AnnotationStyle&) const = default;
};

struct AnnotationWatermarkPlacement {
    int32_t position = 0, gap = 20;
    double angle = 315.0;
    int64_t createdAtEpochMs = 0;
    bool operator==(const AnnotationWatermarkPlacement&) const = default;
};

struct AnnotationPrimitive {
    uint64_t id = 0;
    AnnotationKind kind = AnnotationKind::Rectangle;
    AnnotationStyle style;
    PixelRect bounds;
    std::vector<PixelPoint> points;
    std::optional<PixelPoint> curveControl;
    std::optional<PixelPoint> leaderTarget;
    int32_t serialNumber = 1;
    std::string text;
    bool visible = true;
    std::vector<PixelRect> mosaicRegions{};
    AnnotationWatermarkPlacement watermark{};
    int32_t textWrapMode = 4, textWrapWidth = -1;
    // Set only on a render copy while the mosaic item has focus.
    bool mosaicUsesScene = false;
    bool operator==(const AnnotationPrimitive&) const = default;
};

enum class HandleRole : uint8_t {
    None = 0,
    Body = 1,
    TopLeft = 2,
    Top = 3,
    TopRight = 4,
    Right = 5,
    BottomRight = 6,
    Bottom = 7,
    BottomLeft = 8,
    Left = 9,
    StartVertex = 10,
    EndVertex = 11,
    CurveControl = 12,
    PolylineVertex = 13,
    SerialArrowTip = 14,
    CornerRadius = 15
};

struct HitTestResult {
    uint64_t primitiveId = 0;
    HandleRole handle = HandleRole::None;
    int32_t vertexIndex = -1;
    bool canContinueFromEndpoint = false;

    [[nodiscard]] constexpr bool hit() const noexcept {
        return primitiveId != 0 && handle != HandleRole::None;
    }
};

}  // namespace swooframe::contracts
