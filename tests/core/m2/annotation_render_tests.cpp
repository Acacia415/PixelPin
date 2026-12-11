#include <gtest/gtest.h>

#include <array>

#include "pixelpin/contracts/core_factories.hpp"

namespace {

using namespace pixelpin::contracts;
using pixelpin::core::createAnnotationEngine;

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
