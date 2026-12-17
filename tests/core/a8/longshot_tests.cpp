#include <gtest/gtest.h>

#include <QDir>
#include <QTemporaryDir>

#include "../../../src/core/longshot/longshot_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createLongShotStitcher;
using swooframe::core::longshot::Axis;

struct Bars {
    int header = 0;
    int footer = 0;
    int rail = 0;
    int sidebar = 0;
    bool scrollbar = false;
};

std::array<uint8_t, 4> pattern(int along, int cross, uint32_t seed = 3) {
    // Spatially rich bands plus nonrepeating row and column detail.
    auto hash = uint32_t(along / 3) * 2654435761u ^ uint32_t(cross / 2) * 2246822519u ^ (seed * 9137u);
    hash ^= hash >> 15;
    hash *= 3266489917u;
    hash ^= hash >> 16;
    const int stripe = ((along / 16) * 59 + cross * 5) % 151;
    return {uint8_t(20 + stripe + (hash & 63)), uint8_t(30 + stripe + ((hash >> 6) & 63)),
            uint8_t(25 + stripe + ((hash >> 12) & 63)), uint8_t(190 + (hash & 63))};
}

ImageBuffer viewport(Axis axis, int offset, int length = 132, int cross = 106, Bars fixed = {}, uint32_t seed = 3) {
    const bool vertical = axis == Axis::Vertical;
    const int width = vertical ? cross : length;
    const int height = vertical ? length : cross;
    ImageBuffer frame(width, height, width * 4 + 16);
    for (int y = 0; y < height; ++y) {
        auto* row = frame.rowPtr(y);
        for (int x = 0; x < width; ++x, row += 4) {
            const int along = vertical ? y : x;
            const int across = vertical ? x : y;
            auto value = pattern(along + offset, across, seed);
            if (along < fixed.header) value = {45, 55, 72, 255};
            if (along >= length - fixed.footer) value = {232, 167, 59, 255};
            if (across < fixed.sidebar) value = {uint8_t(20 + along % 71), 45, 89, 255};
            if (across >= cross - fixed.rail) {
                const int thumb = 4 + (offset / 2) % std::max(1, length - 11);
                const auto shade = uint8_t(fixed.scrollbar && along >= thumb && along < thumb + 7 ? 80 : 228);
                value = {shade, shade, shade, 255};
            }
            std::memcpy(row, value.data(), 4);
        }
    }
    return frame;
}

std::array<uint8_t, 4> pixel(const ImageBuffer& image, int x, int y) {
    const auto* p = image.rowPtr(y) + x * 4;
    return {p[0], p[1], p[2], p[3]};
}

void equalRaster(const ImageBuffer& actual, const ImageBuffer& expected) {
    ASSERT_EQ(actual.width(), expected.width());
    ASSERT_EQ(actual.height(), expected.height());
    const auto count = static_cast<std::size_t>(actual.width()) * 4;
    for (int y = 0; y < actual.height(); ++y) {
        ASSERT_EQ(std::memcmp(actual.rowPtr(y), expected.rowPtr(y), count), 0) << "at row " << y;
    }
}

class LongShotTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(temp_.isValid());
        qputenv("SWOOFRAME_DATA_DIR", temp_.path().toUtf8());
    }

    void TearDown() override {
        if (former_.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", former_);
    }

private:
    const QByteArray former_ = qgetenv("SWOOFRAME_DATA_DIR");
    const QTemporaryDir temp_{QDir::temp().filePath("swooframe-a8-XXXXXX")};
};

TEST_F(LongShotTest, VerticalUsesActualShiftAndKeepsOnlyTheOuterHeaderAndFooter) {
    constexpr int height = 132, width = 106, delta = 38;
    const Bars bars{.header = 17, .footer = 15};
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.captureRegion = {-380, -60, width, height}});
    EXPECT_EQ(stitcher->pushAutoFrame(viewport(Axis::Vertical, 0, height, width, bars)).status, StitchStatus::Appended);
    for (int i = 1; i <= 3; ++i) {
        const auto update = stitcher->pushAutoFrame(viewport(Axis::Vertical, delta * i, height, width, bars));
        ASSERT_EQ(update.status, StitchStatus::Appended) << update.warningMessage;
        EXPECT_EQ(update.lastShiftPx, delta);
        EXPECT_EQ(update.frameCount, i + 1);
        EXPECT_EQ(update.totalHeightPx, height + delta * i);
        EXPECT_GT(update.matchConfidence, 0.9f);
    }
    const auto image = stitcher->finishSession();
    ASSERT_EQ(image.width(), width);
    ASSERT_EQ(image.height(), height + delta * 3);
    EXPECT_EQ(pixel(image, 23, 5), (std::array<uint8_t, 4>{45, 55, 72, 255}));
    EXPECT_EQ(pixel(image, 23, image.height() - 5), (std::array<uint8_t, 4>{232, 167, 59, 255}));
    for (int y = bars.header; y < image.height() - bars.footer; ++y) {
        ASSERT_EQ(pixel(image, 23, y), pattern(y, 23)) << y;
    }
    EXPECT_EQ(stitcher->captureManualFrame(viewport(Axis::Vertical, 160)).status, StitchStatus::Completed);
}

TEST_F(LongShotTest, HorizontalMotionIsDetectedAndMatchesThePhysicalColumns) {
    constexpr int length = 128, cross = 96, step = 42;
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.captureRegion = {-1200, 20, length, cross}});
    const Bars fixed{.header = 13, .footer = 11, .rail = 8, .sidebar = 12, .scrollbar = true};
    ASSERT_EQ(stitcher->captureManualFrame(viewport(Axis::Horizontal, 10, length, cross, fixed)).status,
              StitchStatus::Appended);
    const auto next = stitcher->captureManualFrame(viewport(Axis::Horizontal, 10 + step, length, cross, fixed));
    ASSERT_EQ(next.status, StitchStatus::Appended) << next.warningMessage;
    EXPECT_EQ(next.lastShiftPx, step);
    EXPECT_EQ(next.previewImage.width(), length + step);
    EXPECT_EQ(next.previewImage.height(), cross);
    const auto confirmed = stitcher->captureManualFrame(viewport(Axis::Horizontal, 10 + 2 * step, length, cross, fixed));
    ASSERT_EQ(confirmed.status, StitchStatus::Appended) << confirmed.warningMessage;
    EXPECT_EQ(confirmed.previewImage.width(), length + 2 * step);
    EXPECT_EQ(confirmed.totalHeightPx, cross - fixed.sidebar - fixed.rail);
    const auto image = stitcher->finishSession();
    ASSERT_EQ(image.height(), cross - fixed.sidebar - fixed.rail);
    for (int x = fixed.header; x < image.width() - fixed.footer; ++x)
        ASSERT_EQ(pixel(image, x, 7), pattern(x + 10, fixed.sidebar + 7)) << x;
}

TEST_F(LongShotTest, ExplicitDirectionAndPreviewTrackTheRealViewport) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.direction = LongShotDirection::Horizontal, .autoCropOnReverse = false});
    const auto first = stitcher->pushAutoFrame(viewport(Axis::Horizontal, 0));
    ASSERT_EQ(first.status, StitchStatus::Appended);
    EXPECT_EQ(first.direction, LongShotDirection::Horizontal);
    EXPECT_EQ(first.totalWidthPx, 132);
    EXPECT_EQ(first.totalHeightPx, 106);
    EXPECT_DOUBLE_EQ(first.viewportStart, 0.0);
    EXPECT_DOUBLE_EQ(first.viewportEnd, 1.0);
    const auto grown = stitcher->pushAutoFrame(viewport(Axis::Horizontal, 42));
    ASSERT_EQ(grown.status, StitchStatus::Appended);
    EXPECT_EQ(grown.totalWidthPx, 174);
    EXPECT_NEAR(grown.viewportStart, 42.0 / 174.0, 0.002);
    EXPECT_DOUBLE_EQ(grown.viewportEnd, 1.0);
    EXPECT_GT(grown.previewRevision, first.previewRevision);

    const auto returned = stitcher->pushAutoFrame(viewport(Axis::Horizontal, 12));
    ASSERT_EQ(returned.status, StitchStatus::RolledBackOverlap);
    EXPECT_EQ(returned.totalWidthPx, 174);
    EXPECT_NEAR(returned.viewportStart, 12.0 / 174.0, 0.002);
    EXPECT_NEAR(returned.viewportEnd, 144.0 / 174.0, 0.002);
    EXPECT_EQ(returned.previewRevision, grown.previewRevision);
    const auto stationary = stitcher->pushAutoFrame(viewport(Axis::Horizontal, 12));
    EXPECT_EQ(stationary.status, StitchStatus::DuplicateIgnored);
    EXPECT_EQ(stationary.previewRevision, grown.previewRevision);

    stitcher->setAutoCropOnReverse(true);
    const auto cropped = stitcher->pushAutoFrame(viewport(Axis::Horizontal, 0));
    EXPECT_EQ(cropped.totalWidthPx, 132);
    EXPECT_GT(cropped.previewRevision, grown.previewRevision);
    equalRaster(stitcher->finishSession(), viewport(Axis::Horizontal, 0));
}

TEST_F(LongShotTest, FixedSidebarsRequireConfirmationAndUndoRestoresTheirCrop) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.captureRegion = {}, .autoScroll = false});
    constexpr int width = 106;
    const Bars fixed{.rail = 8, .sidebar = 12, .scrollbar = true};
    ASSERT_EQ(stitcher->captureManualFrame(viewport(Axis::Vertical, 0, 132, width, fixed)).status,
              StitchStatus::Appended);
    const auto second = stitcher->pushAutoFrame(viewport(Axis::Vertical, 32, 132, width, fixed));
    ASSERT_EQ(second.status, StitchStatus::Appended);
    EXPECT_EQ(second.previewImage.width(), width);
    const auto third = stitcher->captureManualFrame(viewport(Axis::Vertical, 64, 132, width, fixed));
    ASSERT_EQ(third.status, StitchStatus::Appended);
    EXPECT_EQ(third.previewImage.width(), width - fixed.sidebar - fixed.rail);
    const auto undo = stitcher->undoLastFrame();
    EXPECT_EQ(undo.status, StitchStatus::RolledBackOverlap);
    EXPECT_EQ(undo.frameCount, 2);
    equalRaster(undo.previewImage, second.previewImage);
    equalRaster(stitcher->captureManualFrame(viewport(Axis::Vertical, 64, 132, width, fixed)).previewImage,
                third.previewImage);
}

TEST_F(LongShotTest, SolidAndDisabledSidebarsKeepTheirOriginalWidth) {
    for (const bool strip : {true, false}) {
        auto stitcher = createLongShotStitcher();
        stitcher->startSession({.captureRegion = {}, .stripFixedSidebars = strip});
        const Bars fixed{.rail = 8, .sidebar = strip ? 0 : 12, .scrollbar = !strip};
        for (int offset : {0, 34, 68}) {
            const auto update = stitcher->pushAutoFrame(viewport(Axis::Vertical, offset, 132, 106, fixed));
            ASSERT_EQ(update.status, StitchStatus::Appended) << update.warningMessage;
        }
        EXPECT_EQ(stitcher->finishSession().width(), 106);
    }
}

TEST_F(LongShotTest, ReverseScrollCanPrependOrRepositionWithoutDuplicatingRows) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({});
    ASSERT_EQ(stitcher->captureManualFrame(viewport(Axis::Vertical, 92)).status, StitchStatus::Appended);
    const auto head = stitcher->captureManualFrame(viewport(Axis::Vertical, 48));
    ASSERT_EQ(head.status, StitchStatus::Appended);
    EXPECT_EQ(head.lastShiftPx, -44);
    EXPECT_EQ(head.totalHeightPx, 176);
    const auto revisit = stitcher->captureManualFrame(viewport(Axis::Vertical, 75));
    ASSERT_EQ(revisit.status, StitchStatus::RolledBackOverlap);
    EXPECT_EQ(revisit.lastShiftPx, 27);
    equalRaster(revisit.previewImage, head.previewImage);
    const auto undo = stitcher->undoLastFrame();
    EXPECT_EQ(undo.frameCount, 2);
    const auto grown = stitcher->captureManualFrame(viewport(Axis::Vertical, 16));
    ASSERT_EQ(grown.status, StitchStatus::Appended);
    EXPECT_EQ(grown.lastShiftPx, -32);
    const auto output = stitcher->finishSession();
    equalRaster(output, viewport(Axis::Vertical, 16, 208));
}

TEST_F(LongShotTest, ReverseAutoCropRestoresPixelsAndViewportOnUndo) {
    const auto settings = swooframe::core::createSettingsStore();
    auto config = settings->defaults();
    config.long_shot_auto_crop = true;
    ASSERT_TRUE(settings->save(config).ok);
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({});
    ASSERT_EQ(stitcher->captureManualFrame(viewport(Axis::Vertical, 0)).status, StitchStatus::Appended);
    ASSERT_EQ(stitcher->captureManualFrame(viewport(Axis::Vertical, 42)).status, StitchStatus::Appended);
    const auto forward = stitcher->captureManualFrame(viewport(Axis::Vertical, 84));
    ASSERT_EQ(forward.totalHeightPx, 216);
    const auto cropped = stitcher->captureManualFrame(viewport(Axis::Vertical, 52));
    ASSERT_EQ(cropped.status, StitchStatus::RolledBackOverlap);
    EXPECT_EQ(cropped.totalHeightPx, 184);
    equalRaster(cropped.previewImage, viewport(Axis::Vertical, 0, 184));
    const auto undo = stitcher->undoLastFrame();
    EXPECT_EQ(undo.totalHeightPx, 216);
    equalRaster(undo.previewImage, forward.previewImage);
    const auto moved = stitcher->captureManualFrame(viewport(Axis::Vertical, 96));
    EXPECT_EQ(moved.lastShiftPx, 12);
    EXPECT_EQ(moved.totalHeightPx, 228);
}

TEST_F(LongShotTest, FailureDuplicateCancellationAndLimitPreserveLastAcceptedViewport) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.captureRegion = {}, .maxOutputHeightPx = 188});
    const auto first = viewport(Axis::Vertical, 0);
    const auto started = stitcher->pushAutoFrame(first);
    auto duplicate = first;
    duplicate.rowPtr(5)[0] ^= 255;
    EXPECT_EQ(stitcher->pushAutoFrame(duplicate).status, StitchStatus::DuplicateIgnored);
    const auto failed = stitcher->pushAutoFrame(viewport(Axis::Vertical, 0, 132, 106, {}, 97));
    ASSERT_EQ(failed.status, StitchStatus::OverlapMismatchWarning);
    EXPECT_FALSE(failed.warningMessage.empty());
    equalRaster(failed.previewImage, started.previewImage);
    std::stop_source stop;
    stop.request_stop();
    EXPECT_EQ(stitcher->pushAutoFrame(viewport(Axis::Vertical, 37), stop.get_token()).status, StitchStatus::Idle);
    const auto recovered = stitcher->captureManualFrame(viewport(Axis::Vertical, 36));
    ASSERT_EQ(recovered.status, StitchStatus::Appended);
    EXPECT_EQ(recovered.lastShiftPx, 36);
    const auto limited = stitcher->pushAutoFrame(viewport(Axis::Vertical, 65));
    ASSERT_EQ(limited.status, StitchStatus::ReachedLimit);
    EXPECT_EQ(limited.frameCount, 2);
    equalRaster(limited.previewImage, recovered.previewImage);
    const auto withinLimit = stitcher->pushAutoFrame(viewport(Axis::Vertical, 55));
    ASSERT_EQ(withinLimit.status, StitchStatus::Appended);
    EXPECT_EQ(withinLimit.lastShiftPx, 19);
    EXPECT_EQ(withinLimit.totalHeightPx, 187);
}

TEST_F(LongShotTest, PreviewStaysBoundedAndFinishKeepsNativeResolution) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({});
    for (int offset : {0, 300, 570}) {
        const auto next = stitcher->pushAutoFrame(viewport(Axis::Vertical, offset, 520, 540));
        ASSERT_EQ(next.status, StitchStatus::Appended) << next.warningMessage;
        EXPECT_LE(next.previewImage.width(), 512);
        EXPECT_LE(next.previewImage.height(), 512);
        EXPECT_EQ(next.totalHeightPx, 520 + offset);
    }
    const auto final = stitcher->finishSession();
    EXPECT_EQ(final.width(), 540);
    EXPECT_EQ(final.height(), 1090);
    EXPECT_EQ(pixel(final, 113, 800), pattern(800, 113));
    stitcher->reset();
    EXPECT_TRUE(stitcher->finishSession().empty());
    EXPECT_EQ(stitcher->pushAutoFrame(viewport(Axis::Vertical, 0)).status, StitchStatus::Idle);
}

TEST(LongShotMatcherTest, FractionalDisplacementSurvivesBothScrollDirections) {
    using swooframe::core::longshot::GrayFrame;
    using swooframe::core::longshot::matchFrames;
    const auto surface = [](double offset) {
        GrayFrame output{144, 52, 52, std::vector<uint8_t>(144 * 52)};
        for (int y = 0; y < output.length; ++y) {
            const double v = y + offset;
            for (int x = 0; x < output.lanes; ++x) {
                const auto gray = 125 + 38 * std::sin(v * .39 + x * .143) + 37 * std::sin(v * .93 + x * .07) +
                                  23 * std::cos(v * .057 + x * .81);
                output.samples[y * output.lanes + x] = static_cast<uint8_t>(std::lround(gray));
            }
        }
        return output;
    };
    const auto old = surface(0.0);
    const auto newFrame = surface(31.5);
    const LongShotConfig config{.captureRegion = {}, .stripFixedHeadersFooters = false, .stripFixedSidebars = false};
    const auto forward = matchFrames(old, newFrame, config, {});
    ASSERT_TRUE(forward.shift);
    EXPECT_NEAR(*forward.shift, 31.5, 0.01);
    const auto backward = matchFrames(newFrame, old, config, {});
    ASSERT_TRUE(backward.shift);
    EXPECT_NEAR(*backward.shift, -31.5, 0.01);
}

TEST_F(LongShotTest, RepeatedSmallScrollsKeepOnePageAndAnUndoWindow) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.captureRegion = {}, .stripFixedHeadersFooters = false, .stripFixedSidebars = false});
    for (int offset = 0; offset <= 27; ++offset) {
        const auto update = stitcher->pushAutoFrame(viewport(Axis::Vertical, offset));
        ASSERT_EQ(update.status, StitchStatus::Appended) << offset << ' ' << update.warningMessage;
        EXPECT_EQ(update.totalHeightPx, 132 + offset);
    }
    for (int i = 1; i <= 20; ++i) {
        const auto step = stitcher->undoLastFrame();
        ASSERT_EQ(step.status, StitchStatus::RolledBackOverlap);
        EXPECT_EQ(step.totalHeightPx, 159 - i);
    }
    EXPECT_EQ(stitcher->undoLastFrame().status, StitchStatus::Idle);
    equalRaster(stitcher->finishSession(), viewport(Axis::Vertical, 0, 139));
}

TEST_F(LongShotTest, FirstFrameRespectsTheConfiguredLengthLimit) {
    const auto stitcher = createLongShotStitcher();
    stitcher->startSession({.captureRegion = {}, .maxOutputHeightPx = 120});
    const auto update = stitcher->captureManualFrame(viewport(Axis::Vertical, 0));
    EXPECT_EQ(update.status, StitchStatus::ReachedLimit);
    EXPECT_EQ(update.frameCount, 0);
    EXPECT_TRUE(update.previewImage.empty());
    EXPECT_TRUE(stitcher->finishSession().empty());
}

}  // namespace
