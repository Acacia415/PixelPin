#include <gtest/gtest.h>

#include <array>

#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createAnnotationEngine;

std::array<uint8_t, 4> rgba(const ImageBuffer& image, int x, int y) {
    const auto* p = image.rowPtr(y) + x * 4;
    return {p[0], p[1], p[2], p[3]};
}

ImageBuffer pattern() {
    ImageBuffer base(108, 92, 448);
    for (int y = 0; y < base.height(); ++y) {
        auto* row = base.rowPtr(y);
        for (int x = 0; x < base.width(); ++x, row += 4) {
            row[0] = static_cast<uint8_t>(20 + x * 2);
            row[1] = static_cast<uint8_t>((x + y) % 2 == 0 ? 220 : 60);
            row[2] = static_cast<uint8_t>(30 + y);
            row[3] = 255;
        }
    }
    return base;
}

TEST(AnnotationRenderTest, SmartEraseRepairsTextOnFlatBackgroundAndKeepsAlpha) {
    const auto document = createAnnotationEngine();
    if (!document->supportsSmartErase()) GTEST_SKIP() << "OpenCV smart erase is unavailable in this build";
    ImageBuffer image(120, 84);
    image.fillRgba(220, 231, 243, 255);
    for (int y = 28; y < 40; ++y) {
        for (int x = 30; x < 50; ++x) {
            auto* pixel = image.rowPtr(y) + x * 4;
            if ((x + y) % 3 != 0) pixel[0] = pixel[1] = pixel[2] = 10;
        }
    }
    image.rowPtr(30)[31 * 4 + 3] = 196;
    AnnotationPrimitive erase;
    erase.kind = AnnotationKind::SmartErase;
    erase.bounds = {27, 25, 26, 18};
    erase.mosaicRegions = {erase.bounds};
    ASSERT_NE(document->addPrimitive(erase), 0u);
    const auto result = document->rasterize(image);
    ASSERT_FALSE(result.empty());
    EXPECT_EQ(rgba(result, 37, 35), (std::array<uint8_t, 4>{220, 231, 243, 255}));
    EXPECT_EQ(rgba(result, 31, 30)[3], 196);
    EXPECT_EQ(rgba(result, 12, 35), rgba(image, 12, 35));
    EXPECT_TRUE(std::ranges::equal(document->rasterizePrimitive(image, erase).bytes(), result.bytes()));
}

TEST(AnnotationRenderTest, SmartEraseMatchesPythonAcrossSmoothAndTexturedBackdrops) {
    const auto document = createAnnotationEngine();
    if (!document->supportsSmartErase()) GTEST_SKIP() << "OpenCV smart erase is unavailable in this build";
    const std::array<PixelPoint, 7> samples{{{30,30}, {38,34}, {47,39}, {25,26}, {68,55}, {76,61}, {45,52}}};
    // Samples from Python v1.0.10 using its pinned OpenCV 5.1.0 and the two groups below.
    constexpr std::array<std::array<uint8_t, 4>, 7> gradient{{
        {72,127,152,255}, {81,136,161,255}, {93,148,173,255}, {70,125,150,255},
        {105,160,185,255}, {121,176,201,255}, {92,147,172,255},
    }};
    constexpr std::array<std::array<uint8_t, 4>, 7> texture{{
        {96,163,144,255}, {110,129,144,255}, {187,91,172,255}, {26,174,155,255},
        {147,152,147,255}, {167,99,100,255}, {12,32,9,255},
    }};
    AnnotationPrimitive erase;
    erase.kind = AnnotationKind::SmartErase;
    erase.mosaicRegions = {{27, 25, 26, 18}, {65, 52, 16, 14}};
    erase.bounds = PixelRect::unionOf(erase.mosaicRegions).value();
    for (bool textured : {false, true}) {
        ImageBuffer image(120, 84);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const bool stroke = ((y >= 28 && y < 40 && x >= 30 && x < 50) ||
                                     (y >= 54 && y < 65 && x >= 67 && x < 79)) && (x + y) % 3 != 0;
                const int n = (2 * x + y) / 3;
                const std::array<int, 3> color = textured
                    ? std::array{(8 * x + 13 * y) % 256, (12 * x + 5 * y) % 256, (9 * x + 17 * y) % 256}
                    : std::array{45 + n, 100 + n, 125 + n};
                auto* pixel = image.rowPtr(y) + x * 4;
                for (int c = 0; c < 3; ++c) pixel[c] = uint8_t(stroke ? 9 : color[c]);
                pixel[3] = 255;
            }
        }
        const auto result = document->rasterizePrimitive(image, erase);
        const auto& expected = textured ? texture : gradient;
        for (std::size_t i = 0; i < samples.size(); ++i)
            EXPECT_EQ(rgba(result, samples[i].x, samples[i].y), expected[i]) << "texture=" << textured << " sample=" << i;
    }
}

TEST(AnnotationRenderTest, RedactionCannotResampleUnderAnOpaqueLowerRectangle) {
    auto a = pattern(), b = a;
    for (int y = 18; y < 72; ++y)
        for (int x = 24; x < 88; ++x) b.rowPtr(y)[4 * x] ^= 255;
    AnnotationPrimitive cover;
    cover.bounds = {18, 12, 76, 66};
    cover.style.strokeColor = {0, 0, 0, 255};
    cover.style.fillColor = cover.style.strokeColor;
    cover.style.filled = true;
    for (const auto kind : {AnnotationKind::Mosaic, AnnotationKind::GaussianBlur}) {
        for (const auto shape : {MosaicShape::Rectangle, MosaicShape::Ellipse, MosaicShape::Brush, MosaicShape::Inferred}) {
            auto engine = createAnnotationEngine();
            const auto id = engine->addPrimitive(cover);
            ASSERT_TRUE(std::ranges::equal(engine->rasterize(a).bytes(), engine->rasterize(b).bytes()));
            AnnotationPrimitive effect;
            effect.kind = kind;
            effect.bounds = {27, 23, 50, 38};
            effect.style.effectStrength = 14;
            effect.style.mosaicShape = shape;
            if (shape == MosaicShape::Brush) effect.points = {{29, 32}, {66, 50}};
            if (shape == MosaicShape::Inferred) effect.mosaicRegions = {effect.bounds};
            ASSERT_NE(engine->addPrimitive(effect), 0u);
            const auto protectedA = engine->rasterize(a), protectedB = engine->rasterize(b);
            EXPECT_TRUE(std::ranges::equal(protectedA.bytes(), protectedB.bytes())) << int(kind) << "/" << int(shape);
            ASSERT_TRUE(engine->removePrimitive(id));
            EXPECT_FALSE(std::ranges::equal(engine->rasterize(a).bytes(), engine->rasterize(b).bytes()));
            ASSERT_TRUE(engine->undo());
            EXPECT_TRUE(std::ranges::equal(engine->rasterize(b).bytes(), protectedA.bytes()));
        }
    }
}

TEST(AnnotationRenderTest, PixelGridUsesAreaWeightsAndARepeatingTextureAtTheSamplingOrigin) {
    const auto engine = createAnnotationEngine();
    ImageBuffer input(42, 28, 192);
    input.fillRgba(0, 0, 0);
    for (int y = 0; y < 28; ++y) input.rowPtr(y)[9 * 4] = 255;
    AnnotationPrimitive item;
    item.kind = AnnotationKind::Mosaic;
    item.bounds = {7, 4, 14, 14};
    item.style.mosaicShape = MosaicShape::Rectangle;
    item.style.effectStrength = 14;
    auto local = engine->rasterizePrimitive(input, item);
    // One white-channel column in a 14 px cell. PixVision ResizeImage(..., 3) gives 18.
    EXPECT_EQ(rgba(local, 7, 4)[0], 18);
    EXPECT_EQ(rgba(local, 20, 17)[0], 18);
    EXPECT_EQ(rgba(local, 21, 17), rgba(input, 21, 17));
    item.mosaicUsesScene = true;
    auto whole = engine->rasterizePrimitive(input, item);
    EXPECT_EQ(rgba(whole, 13, 16)[0], 18);
    EXPECT_EQ(rgba(whole, 14, 16)[0], 0);

    item.mosaicUsesScene = false;
    item.bounds = {7, 4, 26, 11};
    item.style.effectStrength = 5;
    local = engine->rasterizePrimitive(input, item);
    // 26 / 5 rounds to 5 texels, each integrating 5.2 columns, painted at exactly 5 px.
    EXPECT_EQ(rgba(local, 11, 5)[0], 49);
    EXPECT_EQ(rgba(local, 12, 5)[0], 0);
    EXPECT_EQ(rgba(local, 31, 5)[0], 0);
    EXPECT_EQ(rgba(local, 32, 5)[0], 49);

    item.bounds = {9, 5, 1, 1};
    item.style.effectStrength = 28;
    EXPECT_EQ(rgba(engine->rasterizePrimitive(input, item), 9, 5)[0], 255);
}

TEST(AnnotationRenderTest, OnlyTheExplicitTileModeDisablesImageSampling) {
    const auto engine = createAnnotationEngine();
    AnnotationPrimitive item;
    item.kind = AnnotationKind::Mosaic;
    item.bounds = {3, 5, 88, 77};
    item.style.mosaicShape = MosaicShape::Rectangle;
    const auto base = pattern();
    ASSERT_FALSE(item.style.independentMosaic);
    const auto ordinary = engine->rasterizePrimitive(base, item);
    item.style.fillColor = {43, 54, 65, 255};
    EXPECT_TRUE(std::ranges::equal(ordinary.bytes(), engine->rasterizePrimitive(base, item).bytes()));
    item.style.independentMosaic = true;
    const auto tiles = engine->rasterizePrimitive(base, item);
    EXPECT_FALSE(std::ranges::equal(ordinary.bytes(), tiles.bytes()));
    item.style.fillColor = {255, 0, 128, 0};
    EXPECT_TRUE(std::ranges::equal(tiles.bytes(), engine->rasterizePrimitive(base, item).bytes()));
    item.style.mosaicShape = MosaicShape::Inferred;
    EXPECT_TRUE(std::ranges::equal(tiles.bytes(), engine->rasterizePrimitive(base, item).bytes()));
}

TEST(AnnotationRenderTest, IndependentMosaicIgnoresSourceAndUsesOnlyItsPalette) {
    auto engine = createAnnotationEngine();
    const auto base = pattern();
    ImageBuffer other(base.width(), base.height());
    other.fillRgba(255, 0, 255, 41);
    AnnotationPrimitive item;
    item.kind = AnnotationKind::Mosaic;
    item.bounds = {13, 7, 82, 73};
    item.style.independentMosaic = true;
    item.style.effectStrength = 12;
    item.style.strokeWidth = 17;
    using Color = std::array<uint8_t, 4>;
    constexpr std::array<Color, 4> palette{{{43, 54, 65, 255}, {51, 63, 74, 255},
                                            {38, 48, 59, 255}, {48, 59, 70, 255}}};
    for (auto shape : {MosaicShape::Rectangle, MosaicShape::Ellipse, MosaicShape::Brush}) {
        item.style.mosaicShape = shape;
        if (shape == MosaicShape::Brush) item.points = {{18, 18}, {48, 60}, {92, 34}};
        item.mosaicUsesScene = false;
        const auto first = engine->rasterizePrimitive(base, item);
        item.mosaicUsesScene = true;
        const auto second = engine->rasterizePrimitive(other, item);
        const auto layer = engine->rasterizeBackdropEffect(item, {}, {0, 0, base.width(), base.height()});
        ASSERT_TRUE(layer && !layer->pixels.empty());
        int covered = 0;
        for (int y = 0; y < base.height(); ++y) {
            for (int x = 0; x < base.width(); ++x) {
                const auto pixel = rgba(first, x, y);
                const auto& area = layer->bounds;
                const Color overlay = area.contains({x, y}) ? rgba(layer->pixels, x - area.x, y - area.y) : Color{};
                if (overlay[3] == 0) {
                    ASSERT_EQ(pixel, rgba(base, x, y));
                    ASSERT_EQ(rgba(second, x, y), rgba(other, x, y));
                    continue;
                }
                ASSERT_EQ(overlay, pixel);
                ASSERT_EQ(pixel, rgba(second, x, y));
                ASSERT_NE(std::ranges::find(palette, pixel), palette.end());
                ++covered;
            }
        }
        EXPECT_GT(covered, 500);
        if (shape == MosaicShape::Rectangle) EXPECT_EQ(covered, 82 * 73);
    }
}

TEST(AnnotationRenderTest, IndependentMosaicKeepsItsTileOriginWhenCroppedOrMoved) {
    auto engine = createAnnotationEngine();
    const auto base = pattern();
    AnnotationPrimitive item;
    item.kind = AnnotationKind::Mosaic;
    item.style.mosaicShape = MosaicShape::Rectangle;
    item.style.independentMosaic = true;
    item.bounds = {7, 11, 75, 68};
    for (int pitch : {2, 12, 28}) {
        item.style.effectStrength = pitch;
        const auto original = engine->rasterizePrimitive(base, item);
        auto shifted = item;
        shifted.bounds.x -= 20;
        shifted.bounds.y -= 15;
        const auto moved = engine->rasterizePrimitive(base, shifted);
        for (int y = 0; y < shifted.bounds.bottom(); ++y) {
            for (int x = 0; x < shifted.bounds.right(); ++x) {
                const auto value = rgba(moved, x, y);
                ASSERT_EQ(value, rgba(original, x + 20, y + 15));
                ASSERT_EQ(value, rgba(original, 7 + (x + 13) / pitch * pitch, 11 + (y + 4) / pitch * pitch));
            }
        }
    }
}

TEST(AnnotationRenderTest, SamplingAboveMovedIndependentTilesNeverExposesTheCoveredSource) {
    const auto base = pattern();
    auto changed = base;
    // The edited pixels stay under the tiles at both positions, including after undo.
    for (int y = 26; y < 60; ++y)
        for (int x = 32; x < 75; ++x) changed.rowPtr(y)[x * 4] ^= 255;
    AnnotationPrimitive tiles;
    tiles.kind = AnnotationKind::Mosaic;
    tiles.style.mosaicShape = MosaicShape::Rectangle;
    tiles.style.independentMosaic = true;
    tiles.style.effectStrength = 12;
    tiles.bounds = {11, 8, 72, 60};

    for (const bool scene : {false, true}) {
        auto engine = createAnnotationEngine();
        const auto id = engine->addPrimitive(tiles);
        ASSERT_NE(id, 0u);
        auto overlay = tiles;
        overlay.style.independentMosaic = false;
        overlay.style.effectStrength = 5;
        overlay.mosaicUsesScene = scene;
        overlay.bounds = {18, 12, 78, 64};
        ASSERT_NE(engine->addPrimitive(overlay), 0u);
        const auto check = [&](const AnnotationPrimitive& mask) {
            const auto lower = engine->rasterizePrimitive(base, mask);
            const auto expected = engine->rasterizePrimitive(lower, overlay);
            EXPECT_FALSE(std::ranges::equal(lower.bytes(), expected.bytes()));
            EXPECT_TRUE(std::ranges::equal(engine->rasterize(base).bytes(), expected.bytes()));
            EXPECT_TRUE(std::ranges::equal(engine->rasterize(changed).bytes(), expected.bytes()));
        };
        check(tiles);
        auto moved = tiles;
        moved.bounds = {28, 21, 72, 60};
        ASSERT_TRUE(engine->updatePrimitive(id, moved));
        check(moved);
        ASSERT_TRUE(engine->undo());
        check(tiles);
        ASSERT_TRUE(engine->redo());
        check(moved);
    }
}

TEST(AnnotationRenderTest, GroupsPrivacyMasksWithSingleUndoAndPreservesTheGap) {
    auto document = createAnnotationEngine();
    const auto input = pattern();
    AnnotationPrimitive mask;
    mask.kind = AnnotationKind::Mosaic;
    mask.style.effectStrength = 12;
    mask.mosaicRegions = {{10, 11, 25, 22}, {60, 44, 25, 23}};
    mask.bounds = PixelRect::unionOf(mask.mosaicRegions).value();
    const auto id = document->addPrimitive(mask);
    ASSERT_NE(id, 0u);
    const auto composed = document->rasterize(input);
    EXPECT_NE(rgba(composed, 21, 22), rgba(input, 21, 22));
    EXPECT_NE(rgba(composed, 67, 52), rgba(input, 67, 52));
    EXPECT_EQ(rgba(composed, 55, 42), rgba(input, 55, 42));
    EXPECT_FALSE(document->hitTest({21, 22}).hit());
    ASSERT_TRUE(document->undo());
    EXPECT_TRUE(std::ranges::equal(document->rasterize(input).bytes(), input.bytes()));
    ASSERT_TRUE(document->redo());
    EXPECT_TRUE(std::ranges::equal(document->rasterize(input).bytes(), composed.bytes()));
}

class PrimitiveRasterTest : public testing::TestWithParam<AnnotationKind> {};

TEST_P(PrimitiveRasterTest, DrawsIntoTheBaseWithoutEditingIt) {
    auto document = createAnnotationEngine();
    const auto input = pattern();
    const auto unchanged = input;
    AnnotationPrimitive item;
    item.kind = GetParam();
    item.bounds = {27, 19, 54, 47};
    if (item.kind == AnnotationKind::Arrow || item.kind == AnnotationKind::Polyline ||
        item.kind == AnnotationKind::Line || item.kind == AnnotationKind::Brush ||
        item.kind == AnnotationKind::Highlighter) item.points = {{27, 25}, {72, 43}, {75, 60}};
    item.style.strokeColor = {230, 30, 15, 255};
    item.style.fontFamily = "Arial";
    item.style.effectStrength = item.kind == AnnotationKind::MagnifierLens ? 25 : 8;
    item.text = "M2";
    if (item.kind == AnnotationKind::SerialNumber) item.leaderTarget = PixelPoint{91, 55};
    document->addPrimitive(item);
    const auto rendered = document->rasterize(input);
    ASSERT_FALSE(rendered.empty());
    EXPECT_EQ(rendered.stride(), input.stride());
    EXPECT_TRUE(std::ranges::equal(unchanged.bytes(), input.bytes()));
    EXPECT_FALSE(std::ranges::equal(rendered.bytes(), input.bytes()));
    if (item.kind != AnnotationKind::Spotlight) EXPECT_EQ(rgba(rendered, 4, 4), rgba(input, 4, 4));
}

std::string primitiveName(const testing::TestParamInfo<AnnotationKind>& info) {
    constexpr std::array names{"Rectangle", "Ellipse", "Line", "Arrow", "Polyline", "SerialNumber", "Brush",
        "Highlighter", "Mosaic", "GaussianBlur", "Spotlight", "MagnifierLens", "FeatheredText"};
    return names.at(static_cast<std::size_t>(info.param));
}

INSTANTIATE_TEST_SUITE_P(AllThirteenKinds, PrimitiveRasterTest,
    testing::Values(AnnotationKind::Rectangle, AnnotationKind::Ellipse, AnnotationKind::Line,
        AnnotationKind::Arrow, AnnotationKind::Polyline, AnnotationKind::SerialNumber, AnnotationKind::Brush,
        AnnotationKind::Highlighter, AnnotationKind::Mosaic, AnnotationKind::GaussianBlur,
        AnnotationKind::Spotlight, AnnotationKind::MagnifierLens, AnnotationKind::FeatheredText), primitiveName);

TEST(AnnotationRenderTest, EffectsRespectTheRegionAndSampleCanvasPixels) {
    const auto input = pattern();
    auto document = createAnnotationEngine();
    AnnotationPrimitive item;
    item.kind = AnnotationKind::Mosaic;
    item.bounds = {24, 24, 48, 48};
    item.style.effectStrength = 8;
    document->addPrimitive(item);
    auto rendered = document->rasterize(input);
    EXPECT_EQ(rgba(rendered, 33, 33), rgba(rendered, 34, 34));
    EXPECT_NE(rgba(rendered, 33, 33), rgba(input, 33, 33));
    EXPECT_EQ(rgba(rendered, 22, 23), rgba(input, 22, 23));

    document->clear();
    item.kind = AnnotationKind::GaussianBlur;
    item.bounds = {8, 8, 72, 72};
    item.style.effectStrength = 4;
    document->addPrimitive(item);
    rendered = document->rasterize(input);
    EXPECT_NEAR(rgba(rendered, 41, 41)[1], 140, 4);
    EXPECT_EQ(rgba(rendered, 5, 5), rgba(input, 5, 5));

    document->clear();
    item.kind = AnnotationKind::Spotlight;
    item.style.strokeWidth = 0;
    document->addPrimitive(item);
    rendered = document->rasterize(input);
    EXPECT_EQ(rgba(rendered, 50, 50), rgba(input, 50, 50));
    EXPECT_LT(rgba(rendered, 3, 3)[0], rgba(input, 3, 3)[0]);

    document->clear();
    item.kind = AnnotationKind::MagnifierLens;
    item.bounds = {20, 20, 60, 60};
    item.style.effectStrength = 20;
    document->addPrimitive(item);
    rendered = document->rasterize(input);
    EXPECT_NEAR(rgba(rendered, 26, 38)[0], rgba(input, 38, 44)[0], 3);
}

TEST(AnnotationRenderTest, FeatherAddsSoftHaloWithoutMovingTheText) {
    ImageBuffer input(108, 92);
    input.fillRgba(0, 0, 0);
    auto document = createAnnotationEngine();
    AnnotationPrimitive text;
    text.kind = AnnotationKind::FeatheredText;
    text.bounds = {12, 12, 65, 70};
    text.style.fontFamily = "Arial";
    text.style.fontSize = 22;
    text.style.strokeColor = {210, 30, 30, 255};
    text.style.outlineColor = {255, 255, 255, 255};
    text.style.featheredOutline = false;
    text.text = "AB\nCD";
    const auto id = document->addPrimitive(text);
    const auto plain = document->rasterize(input);
    text.style.featheredOutline = true;
    ASSERT_TRUE(document->updatePrimitive(id, text));
    const auto feathered = document->rasterize(input);
    int glow = 0;
    int ink = 0;
    bool secondLine = false;
    for (int y = 0; y < input.height(); ++y) {
        for (int x = 0; x < input.width(); ++x) {
            const auto a = rgba(plain, x, y);
            const auto b = rgba(feathered, x, y);
            if (a[0] == 0 && b[0] == b[1] && b[1] > 0 && b[1] < 255) ++glow;
            if (a[0] == 210 && a[1] == 30) {
                ++ink;
                EXPECT_EQ(a, b);
                if (y > 40) secondLine = true;
            }
        }
    }
    EXPECT_GT(glow, 50);
    EXPECT_GT(ink, 30);
    EXPECT_TRUE(secondLine);
}

TEST(AnnotationRenderTest, HiddenItemsAndHandlesNeverAppearInOutput) {
    const auto input = pattern();
    auto document = createAnnotationEngine();
    AnnotationPrimitive item;
    item.bounds = {24, 20, 24, 24};
    item.visible = false;
    document->addPrimitive(item);
    EXPECT_FALSE(document->hitTest({24, 20}).hit());
    EXPECT_TRUE(std::ranges::equal(document->rasterize(input).bytes(), input.bytes()));
    item.visible = true;
    const auto id = document->addPrimitive(item);
    EXPECT_EQ(document->hitTest({24, 20}).primitiveId, id);
    const auto withOutline = document->rasterize(input);
    EXPECT_EQ(rgba(withOutline, 21, 17), rgba(input, 21, 17));
}

}  // namespace
