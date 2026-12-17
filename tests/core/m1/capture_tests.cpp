#include <gtest/gtest.h>

#include <QGuiApplication>
#include <QScreen>

#include "../../../src/core/capture/capture_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createCaptureBackend;
using swooframe::core::createImageCodec;
using swooframe::core::capture::Display;
using swooframe::core::capture::HdrPixelTransform;

TEST(CaptureTest, FirstPointerUpdateCannotSeedAnEmptyDesktop) {
    using namespace swooframe::core::capture;
    EXPECT_EQ(desktopUpdate(false, 0), DesktopUpdate::Wait);
    EXPECT_EQ(desktopUpdate(false, 137), DesktopUpdate::Copy);
    EXPECT_EQ(desktopUpdate(true, 0), DesktopUpdate::Reuse);
    EXPECT_EQ(desktopUpdate(true, 138), DesktopUpdate::Copy);
    for (const auto bytes : {4u, 8u}) {
        const auto row = 2 * bytes;
        const auto pitch = row + 8;
        std::vector<uint8_t> raw(pitch * 2, 0);
        raw[row] = 0xff;
        EXPECT_FALSE(hasSurfaceData(raw.data(), row, pitch, 2));
        raw[pitch + row - 1] = 0xff;
        EXPECT_TRUE(hasSurfaceData(raw.data(), row, pitch, 2));
        EXPECT_FALSE(hasSurfaceData(raw.data(), row, row - 1, 2));
    }
}

TEST(CaptureTest, AutoChoosesPerOutputAtWindowsBuildBoundaries) {
    using swooframe::core::capture::shouldUseDxgi;
    using enum CaptureBackendKind;
    for (const int build : {0, 18363, 19040, 19041, 19045, 20347, 20348, 22000}) {
        SCOPED_TRACE(build);
        EXPECT_EQ(shouldUseDxgi(Auto, build, false), build >= 20348);
        EXPECT_EQ(shouldUseDxgi(Auto, build, true), build >= 19041);
        EXPECT_FALSE(shouldUseDxgi(GdiFallback, build, true));
        EXPECT_TRUE(shouldUseDxgi(DxgiDuplication, build, false));
    }
}

TEST(CaptureTest, WindowsAdvancedColorAndDxgiMustAgreeForHdr) {
    Display display;
    display.setAdvancedColor(false, 3000);
    display.setDxgiColor(true, 500);
    EXPECT_FALSE(display.wideColor);
    EXPECT_FALSE(display.geometry.isHdrActive);
    EXPECT_FLOAT_EQ(display.geometry.sdrWhiteLevelNits, 80);
    EXPECT_FLOAT_EQ(display.peakNits, 1000);
    display.setAdvancedColor(true, 0);
    EXPECT_TRUE(display.geometry.isHdrActive);
    EXPECT_FLOAT_EQ(display.geometry.sdrWhiteLevelNits, 240);
    display.setDxgiColor(false, 1200);
    EXPECT_TRUE(display.wideColor);
    EXPECT_FALSE(display.geometry.isHdrActive);
    EXPECT_FLOAT_EQ(display.peakNits, 1200);
    display.setAdvancedColor(true, 2697);
    display.setDxgiColor(true, 1400);
    EXPECT_TRUE(display.geometry.isHdrActive);
    EXPECT_FLOAT_EQ(display.geometry.sdrWhiteLevelNits, 216);
}

TEST(CaptureTest, CrossScreenNegativeCoordinatesPreserveTransparentGaps) {
    ScreenFrame left;
    left.display = {"left", "", {-3, 0, 3, 2}, {-3, 0, 2, 1}, 1.5};
    left.image = ImageBuffer(3, 2);
    left.image.fillRgba(20, 30, 40, 255);
    ScreenFrame right;
    right.display = {"right", "", {0, 1, 2, 2}, {0, 1, 2, 2}, 1};
    right.image = ImageBuffer(2, 2);
    right.image.fillRgba(50, 60, 70, 255);
    const CaptureSnapshot snapshot{{left, right}, {-3, 0, 5, 3}};
    const auto capture = createCaptureBackend();
    const auto image = capture->composeSelection(snapshot, {-2, 0, 3, 3});
    ASSERT_FALSE(image.empty());
    EXPECT_EQ(image.width(), 3);
    EXPECT_EQ(image.rowPtr(0)[0], 20);
    EXPECT_EQ(image.rowPtr(0)[11], 0);
    EXPECT_EQ(image.rowPtr(1)[8], 50);
    EXPECT_EQ(image.rowPtr(2)[3], 0);
    EXPECT_EQ(left.display.localToPhysical({0, 0}), (PixelPoint{-3, 0}));
    EXPECT_DOUBLE_EQ(left.display.physicalToLocal({0, 2}).x, 2.0);
}

TEST(CaptureTest, QtLayoutUsesNativeDeviceNamesThenUniquePhysicalOrigins) {
    std::array<Display, 2> displays{};
    displays[0].geometry = {"DISPLAY1", "primary", {0, 0, 2560, 1440}, {}, 1.0, true};
    displays[1].geometry = {"DISPLAY2", "portrait", {-1440, -80, 1440, 2560}, {}};
    const std::array<DisplayGeometry, 2> screens{{
        {"EDID portrait", {}, {}, {-1440, -80, 960, 1707}, 1.5},
        {"display1", {}, {}, {0, 0, 2048, 1152}, 1.25}
    }};
    ASSERT_TRUE(swooframe::core::capture::applyScreenLayout(displays, screens));
    const auto& primary = displays[0].geometry;
    const auto& portrait = displays[1].geometry;
    EXPECT_EQ(primary.logical, screens[1].logical);
    EXPECT_EQ(primary.dpr, 1.25);
    EXPECT_EQ(primary.label, "primary");
    EXPECT_EQ(portrait.logical, screens[0].logical);
    EXPECT_EQ(portrait.dpr, 1.5);
    EXPECT_EQ(portrait.name, "DISPLAY2");
    EXPECT_EQ(portrait.localToPhysical({480, 853.5}), (PixelPoint{-720, 1200}));
    EXPECT_EQ(portrait.localToPhysical({960, 1707}), (PixelPoint{0, 2480}));
}

TEST(CaptureTest, RejectsAmbiguousDuplicateAndStaleDisplayMappings) {
    using swooframe::core::capture::applyScreenLayout;
    using swooframe::core::capture::sameLayout;
    std::array<Display, 2> displays{};
    displays[0].geometry = {"DISPLAY1", {}, {0, 0, 1920, 1080}, {0, 0, 1920, 1080}};
    displays[1].geometry = {"DISPLAY2", {}, {1920, 0, 1920, 1080}, {1920, 0, 1920, 1080}};
    auto changed = displays;
    std::swap(changed[0], changed[1]);
    EXPECT_TRUE(sameLayout(displays, changed));
    changed[0].geometry.dpr = 1.25;
    EXPECT_FALSE(sameLayout(displays, changed));
    changed = displays;
    changed[0].geometry.physical.x = -1920;
    EXPECT_FALSE(sameLayout(displays, changed));
    EXPECT_FALSE(sameLayout(displays, std::span(changed).first(1)));
    std::array screens{displays[0].geometry, displays[0].geometry};
    EXPECT_FALSE(applyScreenLayout(displays, screens));
    EXPECT_FALSE(applyScreenLayout(displays, std::span(screens).first(1)));
    screens[1] = displays[1].geometry;
    screens[1].name = "EDID";
    screens[1].logical.width -= 3;
    EXPECT_FALSE(applyScreenLayout(displays, screens));
    screens[1].logical.width++;
    EXPECT_TRUE(applyScreenLayout(displays, screens));
    displays[0].geometry.physical = displays[1].geometry.physical;
    EXPECT_FALSE(applyScreenLayout(displays, screens));
}

TEST(CaptureTest, MalformedFrameCannotReadPastItsImage) {
    ScreenFrame frame;
    frame.display.physical = {0, 0, 10, 10};
    frame.image = ImageBuffer(1, 1);
    frame.image.fillRgba(1, 2, 3, 4);
    const auto capture = createCaptureBackend();
    const CaptureSnapshot snapshot{{frame}, frame.display.physical};
    const auto img = capture->composeSelection(snapshot, {0, 0, 2, 2});
    ASSERT_FALSE(img.empty());
    EXPECT_EQ(img.rowPtr(0)[3], 4);
    EXPECT_EQ(img.rowPtr(0)[7], 0);
    EXPECT_TRUE(capture->composeSelection(snapshot, {INT32_MAX, 0, 2, 2}).empty());
    EXPECT_TRUE(capture->composeSelection(snapshot, {0, 0, 30000, 30000}).empty());
}

TEST(CaptureTest, HdrFloatWhitePointAndNonfinitePixels) {
    Display display;
    display.geometry.isHdrActive = true;
    display.geometry.sdrWhiteLevelNits = 240;
    const HdrPixelTransform standard(display, HdrToneMapFilter::SdrWhiteClamp);
    const HdrPixelTransform aces(display, HdrToneMapFilter::AcesFilmic);
    const uint16_t white[]{0x4200, 0x4200, 0x4200, 0x3c00};
    uint8_t channels[4]{};
    standard.scRgb(white, channels);
    EXPECT_EQ(channels[0], 255);
    aces.scRgb(white, channels);
    EXPECT_NEAR(channels[0], 232, 1);
    const uint16_t invalid[]{0x7c00, 0xffff, 0xbc00, 0x3c00};
    standard.scRgb(invalid, channels);
    EXPECT_EQ(channels[0], 255);
    EXPECT_EQ(channels[1], 0);
    EXPECT_EQ(channels[2], 0);
    const uint16_t mixed[]{0xfc00, 0x3e00, 0x7c00, 0x3c00};
    standard.scRgb(mixed, channels);
    EXPECT_EQ(channels[0], 0);
    EXPECT_EQ(channels[1], 188);
    EXPECT_EQ(channels[2], 255);
    aces.scRgb(invalid, channels);
    EXPECT_EQ(channels[0], 255);
    EXPECT_EQ(channels[1], 0);
    EXPECT_EQ(channels[2], 0);
}

TEST(CaptureTest, MatchesScRgbHighlightRolloffAndTiesToEvenAtByteBoundaries) {
    Display display;
    display.setAdvancedColor(true, 3000);
    const HdrPixelTransform standard(display, HdrToneMapFilter::SdrWhiteClamp);
    const HdrPixelTransform aces(display, HdrToneMapFilter::AcesFilmic);
    using Rgb = std::array<uint8_t, 3>;
    const auto convert = [](const HdrPixelTransform& transform, std::array<uint16_t, 3> half) {
        Rgb rgb{};
        transform.scRgb(half.data(), rgb.data());
        return rgb;
    };
    // Fixed float16 bit patterns and RGB bytes from the Python scRGB converter.
    EXPECT_EQ(convert(standard, {18014, 17506, 18405}), (Rgb{232, 196, 255}));
    EXPECT_EQ(convert(standard, {0x7c00, 0x4400, 0x3c00}), (Rgb{0, 0, 0}));
    EXPECT_EQ(convert(standard, {0x7e00, 0x4400, 0x3c00}), (Rgb{0, 255, 156}));
    EXPECT_EQ(convert(aces, {19068, 0x3800, 0x3400}), (Rgb{252, 136, 88}));
    display.setAdvancedColor(true, 2700);
    display.setDxgiColor(true, 1500);
    const HdrPixelTransform highPeak(display, HdrToneMapFilter::SdrWhiteClamp);
    EXPECT_EQ(convert(highPeak, {17757, 0x3800, 0x3400}), (Rgb{255, 105, 75}));
}

TEST(CaptureTest, ExtendedFormatsRoundTripPaddedRgbaIncludingTransparency) {
    ImageBuffer input(45, 27, 208);
    input.fillRgba(24, 98, 213, 137);
    auto* transparent = input.rowPtr(9) + 4 * 8;
    const std::array<uint8_t, 4> pixel{44, 70, 105, 0};
    std::copy(pixel.begin(), pixel.end(), transparent);
    const auto codec = createImageCodec();
    for (const auto format : {EncodedImageFormat::Webp, EncodedImageFormat::Tiff, EncodedImageFormat::Avif}) {
        SCOPED_TRACE(static_cast<int>(format));
        const auto encoded = codec->encode(input, format, 100);
        ASSERT_GT(encoded.size(), 12u);
        if (format == EncodedImageFormat::Webp) EXPECT_EQ(std::memcmp(encoded.data() + 8, "WEBP", 4), 0);
        if (format == EncodedImageFormat::Tiff) EXPECT_EQ(std::memcmp(encoded.data(), "II", 2), 0);
        if (format == EncodedImageFormat::Avif) EXPECT_EQ(std::memcmp(encoded.data() + 4, "ftypavif", 8), 0);
        const auto decoded = codec->decode(encoded);
        ASSERT_TRUE(decoded);
        ASSERT_EQ(decoded->width(), input.width());
        ASSERT_EQ(decoded->height(), input.height());
        for (int row = 0; row < input.height(); ++row)
            EXPECT_EQ(std::memcmp(decoded->rowPtr(row), input.rowPtr(row), input.width() * 4), 0) << "row " << row;
    }
}

TEST(CaptureTest, ExifIsOptInAndUsesOnlySupportedFormats) {
    const auto codec = createImageCodec();
    ImageBuffer image(37, 29);
    image.fillRgba(16, 41, 90, 255);
    constexpr std::string_view software = "Swooframe " SWOOFRAME_VERSION;
    const auto hasSoftware = [&](std::vector<uint8_t> data) {
        return std::search(data.begin(), data.end(), software.begin(), software.end()) != data.end();
    };
    for (const auto format : {EncodedImageFormat::Png, EncodedImageFormat::Jpeg, EncodedImageFormat::Webp,
                              EncodedImageFormat::Avif, EncodedImageFormat::Tiff, EncodedImageFormat::Bmp}) {
        SCOPED_TRACE(static_cast<int>(format));
        EXPECT_FALSE(hasSoftware(codec->encode(image, format, 100)));
        const auto encoded = codec->encode(image, format, 100, true);
        ASSERT_FALSE(encoded.empty());
        const bool supported = format != EncodedImageFormat::Tiff && format != EncodedImageFormat::Bmp;
        EXPECT_EQ(hasSoftware(encoded), supported);
        const auto decoded = codec->decode(encoded);
        ASSERT_TRUE(decoded);
        EXPECT_EQ(decoded->width(), image.width());
        EXPECT_EQ(decoded->height(), image.height());
    }
}

TEST(CaptureTest, PngPreservesAlphaAndJpegDecodesOpaque) {
    ImageBuffer input(16, 16, 96);
    input.fillRgba(28, 110, 202, 140);
    const auto codec = createImageCodec();
    const auto png = codec->encode(input);
    ASSERT_GE(png.size(), 4u);
    EXPECT_EQ(png[0], 0x89);
    ASSERT_EQ(png[1], 'P');
    const auto pngImage = codec->decode(png);
    ASSERT_TRUE(pngImage);
    EXPECT_EQ(pngImage->width(), input.width());
    EXPECT_EQ(pngImage->height(), input.height());
    EXPECT_EQ(std::memcmp(pngImage->rowPtr(10), input.rowPtr(10), 64), 0);

    input.fillRgba(28, 110, 202, 255);
    const auto jpeg = codec->encode(input, EncodedImageFormat::Jpeg, 95);
    ASSERT_GE(jpeg.size(), 4u);
    EXPECT_EQ(jpeg[0], 0xff);
    EXPECT_EQ(jpeg[1], 0xd8);
    const auto jpegImage = codec->decode(jpeg);
    ASSERT_TRUE(jpegImage);
    EXPECT_EQ(jpegImage->height(), input.height());
    const auto* row = jpegImage->rowPtr(0);
    EXPECT_NEAR(row[0], 28, 3);
    EXPECT_NEAR(row[1], 110, 3);
    EXPECT_NEAR(row[2], 202, 3);
    EXPECT_EQ(row[3], 255);
    EXPECT_FALSE(codec->decode(std::array<uint8_t, 4>{1, 2, 3, 4}));
}

#ifdef _WIN32
TEST(CaptureTest, NativeDesktopProbeReportsActualBackend) {
    const auto capture = createCaptureBackend();
    const auto displays = capture->enumerateDisplays();
    const auto gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (gui && !gui->screens().isEmpty()) {
        ASSERT_EQ(displays.size(), gui->screens().size());
        const auto* primary = gui->primaryScreen();
        ASSERT_TRUE(primary);
        const auto rect = primary->geometry();
        EXPECT_EQ(displays.front().logical, (PixelRect{rect.x(), rect.y(), rect.width(), rect.height()}));
        EXPECT_EQ(displays.front().dpr, primary->devicePixelRatio());
        std::cout << "primary " << rect.width() << "x" << rect.height() << " DPR " << displays.front().dpr << '\n';
    }
    if (displays.empty()) GTEST_SKIP() << "Windows session has no attached display";
    EXPECT_TRUE(displays.front().isPrimary);
    const auto snap = capture->captureAllDisplays(CaptureBackendKind::Auto);
    if (snap.empty()) GTEST_SKIP() << "Windows session has no capturable desktop";
    ASSERT_EQ(snap.frames.size(), displays.size());
    for (const auto& frame : snap.frames) {
        EXPECT_EQ(frame.image.width(), frame.display.physical.width);
        EXPECT_EQ(frame.image.height(), frame.display.physical.height);
        EXPECT_GT(frame.display.dpr, 0.0);
        std::cout << frame.display.name
                  << (frame.usedBackend == CaptureBackendKind::DxgiDuplication ? " DXGI" : " GDI")
                  << (frame.wasHdrToneMapped ? " HDR" : "") << '\n';
    }
    const auto fallback = capture->captureAllDisplays(CaptureBackendKind::GdiFallback);
    ASSERT_FALSE(fallback.empty());
    for (const auto& frame : fallback.frames) EXPECT_EQ(frame.usedBackend, CaptureBackendKind::GdiFallback);
}
#endif

}  // namespace
