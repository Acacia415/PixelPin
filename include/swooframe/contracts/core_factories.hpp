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

namespace swooframe::core {

// Factory entry points implemented by each src/core/<module> library when merged.
// ServiceRegistry binds these automatically via SWOOFRAME_HAS_CORE_<MODULE> macros.

// swooframe_core_config (src/core/config)
[[nodiscard]] std::unique_ptr<contracts::ISettingsStore> createSettingsStore();

// swooframe_core_capture (src/core/capture)
[[nodiscard]] std::unique_ptr<contracts::ICaptureBackend> createCaptureBackend();
[[nodiscard]] std::unique_ptr<contracts::IImageCodec> createImageCodec();

// swooframe_core_detector (src/core/detector)
[[nodiscard]] std::unique_ptr<contracts::IElementDetector> createElementDetector();

// swooframe_core_input (src/core/input)
[[nodiscard]] std::unique_ptr<contracts::IGlobalInputManager> createGlobalInputManager();

// swooframe_core_annotations (src/core/annotations)
[[nodiscard]] std::unique_ptr<contracts::IAnnotationEngine> createAnnotationEngine();

// swooframe_core_ocr (src/core/ocr)
[[nodiscard]] std::unique_ptr<contracts::IOcrEngine> createOcrEngine();

// swooframe_core_translate (src/core/translate)
[[nodiscard]] std::unique_ptr<contracts::ITranslatorService> createTranslatorService();

// swooframe_core_longshot (src/core/longshot)
[[nodiscard]] std::unique_ptr<contracts::ILongShotStitcher> createLongShotStitcher();

// swooframe_core_recorder (src/core/recorder)
// Applications pass their live settings store. Standalone callers may use the
// original no-argument factories to read persisted settings for each request.
[[nodiscard]] std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder();
[[nodiscard]] std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder(
    std::shared_ptr<const contracts::ISettingsStore> settings);

// swooframe_core_aitoolbox (src/core/aitoolbox)
[[nodiscard]] std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService();
[[nodiscard]] std::unique_ptr<contracts::IAiToolboxService> createAiToolboxService(
    std::shared_ptr<const contracts::ISettingsStore> settings);

// swooframe_core_system (src/core/system)
[[nodiscard]] std::unique_ptr<contracts::IPinArchiveStore> createPinArchiveStore();
[[nodiscard]] std::unique_ptr<contracts::ISystemIntegration> createSystemIntegration();
[[nodiscard]] std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator();
[[nodiscard]] std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator(
    std::shared_ptr<const contracts::ISettingsStore> settings);

}  // namespace swooframe::core
