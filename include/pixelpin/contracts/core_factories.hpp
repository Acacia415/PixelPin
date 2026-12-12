#pragma once

#include <memory>

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"
#include "pixelpin/contracts/i_annotation_engine.hpp"
#include "pixelpin/contracts/i_capture_backend.hpp"
#include "pixelpin/contracts/i_element_detector.hpp"
#include "pixelpin/contracts/i_global_input.hpp"
#include "pixelpin/contracts/i_longshot_stitcher.hpp"
#include "pixelpin/contracts/i_ocr_engine.hpp"
#include "pixelpin/contracts/i_screen_recorder.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/i_translator_service.hpp"
#include "pixelpin/contracts/image_buffer.hpp"

namespace pixelpin::core {

// Factory entry points implemented by each src/core/<module> library when merged.
// ServiceRegistry binds these automatically via PIXELPIN_HAS_CORE_<MODULE> macros.

// pixelpin_core_config (src/core/config)
[[nodiscard]] std::unique_ptr<contracts::ISettingsStore> createSettingsStore();

// pixelpin_core_capture (src/core/capture)
[[nodiscard]] std::unique_ptr<contracts::ICaptureBackend> createCaptureBackend();
[[nodiscard]] std::unique_ptr<contracts::IImageCodec> createImageCodec();

// pixelpin_core_detector (src/core/detector)
[[nodiscard]] std::unique_ptr<contracts::IElementDetector> createElementDetector();

// pixelpin_core_input (src/core/input)
[[nodiscard]] std::unique_ptr<contracts::IGlobalInputManager> createGlobalInputManager();

// pixelpin_core_annotations (src/core/annotations)
[[nodiscard]] std::unique_ptr<contracts::IAnnotationEngine> createAnnotationEngine();

// pixelpin_core_ocr (src/core/ocr)
[[nodiscard]] std::unique_ptr<contracts::IOcrEngine> createOcrEngine();

// pixelpin_core_translate (src/core/translate)
[[nodiscard]] std::unique_ptr<contracts::ITranslatorService> createTranslatorService();

// pixelpin_core_longshot (src/core/longshot)
[[nodiscard]] std::unique_ptr<contracts::ILongShotStitcher> createLongShotStitcher();

// pixelpin_core_recorder (src/core/recorder)
// Applications pass their live settings store. Standalone callers may use the
// original no-argument factories to read persisted settings for each request.
[[nodiscard]] std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder();
[[nodiscard]] std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder(
    std::shared_ptr<const contracts::ISettingsStore> settings);

// pixelpin_core_aitoolbox (src/core/aitoolbox)
[[nodiscard]] std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService();
[[nodiscard]] std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService(
    std::shared_ptr<const contracts::ISettingsStore> settings);

// pixelpin_core_system (src/core/system)
[[nodiscard]] std::unique_ptr<contracts::IPinArchiveStore> createPinArchiveStore();
[[nodiscard]] std::unique_ptr<contracts::ISystemIntegration> createSystemIntegration();
[[nodiscard]] std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator();
[[nodiscard]] std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator(
    std::shared_ptr<const contracts::ISettingsStore> settings);

}  // namespace pixelpin::core
