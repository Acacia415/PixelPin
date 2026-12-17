#include <cstdlib>
#include <filesystem>
#include <stop_token>
#include <vector>

#include <gtest/gtest.h>

#include "swooframe/fakes/fake_ai_toolbox.hpp"
#include "swooframe/fakes/fake_annotation_engine.hpp"
#include "swooframe/fakes/fake_capture_backend.hpp"
#include "swooframe/fakes/fake_element_detector.hpp"
#include "swooframe/fakes/fake_global_input.hpp"
#include "swooframe/fakes/fake_image_codec.hpp"
#include "swooframe/fakes/fake_longshot_stitcher.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_screen_recorder.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "swooframe/fakes/fake_translator_service.hpp"

namespace {

using namespace swooframe::contracts;
using namespace swooframe::fakes;

TEST(ContractsGeometryTest, NegativeCoordsAndMixedDpiMapping) {
    const auto dragRect = PixelRect::fromDrag({-10, 20}, {-1, 10});
    EXPECT_EQ(dragRect, (PixelRect{-10, 10, 10, 11}));
    EXPECT_TRUE(dragRect.contains({-10, 10}));
    EXPECT_TRUE(dragRect.contains({-1, 20}));
    EXPECT_FALSE(dragRect.contains({0, 20}));

    DisplayGeometry hiDpi{"\\\\.\\DISPLAY2", "Left", {-2560, 0, 2560, 1440}, {-1707, 0, 1707, 960}, 1.5, false, true};
    const auto localPt = hiDpi.physicalToLocal({-1280, 720});
    EXPECT_NEAR(localPt.x, 853.5, 0.01);
    EXPECT_NEAR(localPt.y, 480.0, 0.01);
    const auto roundtrip = hiDpi.localToPhysical(localPt);
    EXPECT_NEAR(roundtrip.x, -1280, 1);
    EXPECT_EQ(roundtrip.y, 720);
}

TEST(ContractsImageTest, BufferCropAndFakeCodecRoundtrip) {
    ImageBuffer buf(32, 24);
    buf.fillRgba(12, 34, 56, 255);
    const auto sub = buf.crop({8, 4, 10, 6});
    ASSERT_TRUE(sub.isValid());
    EXPECT_EQ(sub.width(), 10);
    EXPECT_EQ(sub.height(), 6);
    EXPECT_EQ(sub.rowPtr(0)[0], 12);
    EXPECT_EQ(sub.rowPtr(0)[1], 34);
    EXPECT_EQ(sub.rowPtr(0)[2], 56);

    FakeImageCodec codec;
    const auto encoded = codec.encode(sub, EncodedImageFormat::Png, 95);
    ASSERT_FALSE(encoded.empty());
    const auto decoded = codec.decode(encoded);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->width(), 10);
    EXPECT_EQ(decoded->height(), 6);
    EXPECT_EQ(decoded->rowPtr(5)[3], 255);
}

TEST(ContractsSettingsTest, DefaultsAndDrivePolicyValidation) {
    FakeSettingsStore store;
    const auto def = store.defaults();
    EXPECT_EQ(def.capture_hotkey, "Ctrl+1");
    EXPECT_EQ(def.pin_hotkey, "Ctrl+2");
    EXPECT_EQ(def.record_fps, 24);
    EXPECT_EQ(def.pin_mouse_scale_fine, 134217792);

    SettingsData invalid = def;
    invalid.save_quality = 250;
    invalid.record_fps = 0;
    std::vector<std::string> clamped;
    const auto fixed = store.validate(invalid, &clamped);
    EXPECT_EQ(fixed.save_quality, 100);
    EXPECT_EQ(fixed.record_fps, 1);
    EXPECT_EQ(clamped.size(), 2u);
}

TEST(ContractsCaptureAndDetectorTest, CrossDisplaySelectionAndElementStack) {
    FakeCaptureBackend capture;
    const auto snap = capture.captureAllDisplays();
    ASSERT_EQ(snap.frames.size(), 2u);
    EXPECT_EQ(snap.virtualBounds.x, -400);
    EXPECT_EQ(snap.virtualBounds.width, 1040);

    const auto crossSelection = capture.composeSelection(snap, {-50, 10, 100, 80});
    ASSERT_TRUE(crossSelection.isValid());
    EXPECT_EQ(crossSelection.width(), 100);
    EXPECT_EQ(crossSelection.height(), 80);

    FakeElementDetector detector;
    detector.warmUpSnapshot(ElementDetectionLevel::UiAutomationSubControls);
    EXPECT_TRUE(detector.isWarmedUp());
    const auto stack = detector.probeAt({110, 90}, ElementDetectionLevel::UiAutomationSubControls);
    ASSERT_EQ(stack.hierarchy.size(), 3u);
    EXPECT_EQ(stack.active()->role, "Button");
}

TEST(ContractsInputAndAnnotationTest, HotkeySimulationUndoRedoAndDoubleClickGuard) {
    FakeGlobalInputManager input;
    int triggered = 0;
    input.setHotkeyCallback([&](GlobalActionId id) {
        if (id == GlobalActionId::Capture) {
            ++triggered;
        }
    });
    const HotkeyBinding binding{GlobalActionId::Capture, "F1", true};
    EXPECT_TRUE(input.registerHotkeys({&binding, 1}).empty());
    input.simulateHotkey(GlobalActionId::Capture);
    EXPECT_EQ(triggered, 1);

    FakeAnnotationEngine engine;
    AnnotationPrimitive rect;
    rect.kind = AnnotationKind::Rectangle;
    rect.bounds = {10, 10, 40, 30};
    const uint64_t id = engine.addPrimitive(rect);
    EXPECT_GT(id, 0u);
    EXPECT_TRUE(engine.canUndo());
    EXPECT_EQ(engine.hitTest({10, 10}).handle, HandleRole::TopLeft);
    EXPECT_EQ(engine.hitTest({25, 25}).handle, HandleRole::Body);

    AnnotationPrimitive tinyDot;
    tinyDot.kind = AnnotationKind::Brush;
    tinyDot.bounds = {20, 20, 1, 1};
    tinyDot.points = {{20, 20}};
    engine.addPrimitive(tinyDot);
    EXPECT_EQ(engine.primitives().size(), 2u);
    EXPECT_TRUE(engine.discardTransientSinglePointStroke(3));
    EXPECT_EQ(engine.primitives().size(), 1u);

    ImageBuffer base(64, 64);
    base.fillRgba(0, 0, 0, 255);
    const auto rendered = engine.rasterize(base);
    EXPECT_EQ(rendered.rowPtr(10)[10 * 4 + 0], rect.style.strokeColor.r);

    EXPECT_TRUE(engine.undo());
    EXPECT_TRUE(engine.primitives().empty());
    EXPECT_TRUE(engine.redo());
    EXPECT_EQ(engine.primitives().size(), 1u);
}

TEST(ContractsOcrTranslateLongShotRecorderTest, EndToEndFakeWorkflows) {
    ImageBuffer sample(160, 80);
    sample.fillRgba(240, 240, 240, 255);

    FakeOcrEngine ocr;
    const auto ocrRes = ocr.recognize(sample);
    ASSERT_TRUE(ocrRes.ok);
    EXPECT_EQ(ocrRes.lines.size(), 2u);
    EXPECT_EQ(ocrRes.qrCodes.size(), 1u);

    FakeTranslatorService translator;
    TranslateRequest req;
    req.image = sample;
    req.precomputedOcr = ocrRes.paragraphs;
    int streamEvents = 0;
    const auto first = translator.translate(req, [&](const TranslatedBlock&) { ++streamEvents; });
    ASSERT_TRUE(first.ok);
    EXPECT_FALSE(first.fromCache);
    EXPECT_GE(streamEvents, 2);
    const auto second = translator.translate(req);
    EXPECT_TRUE(second.fromCache);
    EXPECT_TRUE(translator.verifyConnectivity(req).ok);

    FakeLongShotStitcher stitcher;
    LongShotConfig lsCfg{};
    lsCfg.captureRegion = {0, 0, 160, 80};
    stitcher.startSession(lsCfg);
    EXPECT_EQ(stitcher.pushAutoFrame(sample).status, StitchStatus::Appended);
    const auto upd2 = stitcher.captureManualFrame(sample);
    EXPECT_EQ(upd2.frameCount, 2);
    EXPECT_EQ(upd2.totalHeightPx, 120);
    EXPECT_EQ(stitcher.undoLastFrame().frameCount, 1);
    EXPECT_EQ(stitcher.finishSession().height(), 80);

    FakeScreenRecorder recorder;
    const char* tmpEnv = std::getenv("TEMP");
    const auto outMp4 = (tmpEnv ? std::filesystem::path(tmpEnv) : std::filesystem::temp_directory_path()) / "pp_fake_rec.mp4";
    RecordConfig recCfg{};
    recCfg.region = {0, 0, 320, 240};
    recCfg.outputPath = outMp4;
    ASSERT_TRUE(recorder.start(recCfg));
    EXPECT_TRUE(recorder.pause());
    EXPECT_TRUE(recorder.resume());
    const auto recStats = recorder.stop();
    EXPECT_EQ(recStats.state, RecorderState::Idle);
    EXPECT_GT(recStats.outputBytes, 0u);
    std::filesystem::remove(outMp4);
}

TEST(ContractsAiToolboxAndSystemTest, AiRecognitionPinArchiveAndSystemHooks) {
    ImageBuffer img(120, 60);
    img.fillRgba(255, 255, 255, 255);

    FakeAiToolboxService ai;
    EXPECT_TRUE(ai.recognizeTable(img).ok);
    EXPECT_TRUE(ai.recognizeDocument(img).ok);
    EXPECT_EQ(ai.recognizeFormula(img).latex, "E = mc^2");

    FakePinArchiveStore archive;
    PinArchiveItem item;
    item.title = "Test Pin";
    item.screenBounds = {10, 10, 120, 60};
    item.image = img;
    const auto id = archive.savePin(item);
    EXPECT_FALSE(id.empty());
    EXPECT_EQ(archive.loadGroupPins("default").size(), 1u);
    archive.recordCaptureArea({0, 0, 100, 100});
    EXPECT_EQ(archive.recentCaptureAreas().size(), 1u);

    FakeSystemIntegration sys;
    EXPECT_TRUE(sys.setAutorunEnabled(true));
    EXPECT_TRUE(sys.isAutorunEnabled());
    EXPECT_TRUE(sys.syncInstallerAutorun());

    FakeUpdateCoordinator updater;
    EXPECT_FALSE(updater.checkForUpdates("2.0.0").updateAvailable);
    EXPECT_TRUE(updater.rollbackPendingTransactionIfBroken());
}

}  // namespace
