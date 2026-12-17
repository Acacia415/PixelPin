#pragma once

#include <memory>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_annotation_engine.hpp"
#include "swooframe/contracts/i_capture_backend.hpp"
#include "swooframe/contracts/i_element_detector.hpp"
#include "swooframe/contracts/i_global_input.hpp"
#include "swooframe/contracts/i_longshot_stitcher.hpp"
#include "swooframe/contracts/i_ocr_engine.hpp"
#include "swooframe/contracts/i_screen_recorder.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/i_translator_service.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::app {

struct ServiceRegistry {
    std::shared_ptr<contracts::ISettingsStore> settings;
    std::shared_ptr<const contracts::IImageCodec> imageCodec;
    std::unique_ptr<contracts::ICaptureBackend> capture;
    std::unique_ptr<contracts::IElementDetector> elementDetector;
    std::unique_ptr<contracts::IGlobalInputManager> globalInput;
    std::unique_ptr<contracts::IAnnotationEngine> annotations;
    std::shared_ptr<contracts::IOcrEngine> ocr;
    std::unique_ptr<contracts::ITranslatorService> translator;
    std::unique_ptr<contracts::ILongShotStitcher> longShot;
    std::unique_ptr<contracts::IScreenRecorder> recorder;
    std::shared_ptr<contracts::IAiToolboxService> aiToolbox;
    std::unique_ptr<contracts::IPinArchiveStore> pinArchive;
    std::unique_ptr<contracts::ISystemIntegration> systemIntegration;
    std::unique_ptr<contracts::IUpdateCoordinator> updater;

    bool usingFakeConfig = true;
    bool usingFakeCapture = true;
    bool usingFakeOcr = true;

    [[nodiscard]] bool allInitialized() const noexcept;
    [[nodiscard]] bool anyFakeBound() const noexcept;
    [[nodiscard]] static ServiceRegistry createDefault(bool forceFakes = false);
};

}  // namespace swooframe::app
