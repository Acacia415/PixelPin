#include "service_registry.hpp"

#include "swooframe/contracts/core_factories.hpp"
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

namespace swooframe::app {

bool ServiceRegistry::allInitialized() const noexcept {
    return settings && imageCodec && capture && elementDetector && globalInput &&
           annotations && ocr && translator && longShot && recorder && aiToolbox &&
           pinArchive && systemIntegration && updater;
}

bool ServiceRegistry::anyFakeBound() const noexcept {
    return dynamic_cast<const fakes::FakeSettingsStore*>(settings.get()) != nullptr ||
           dynamic_cast<const fakes::FakeImageCodec*>(imageCodec.get()) != nullptr ||
           dynamic_cast<const fakes::FakeCaptureBackend*>(capture.get()) != nullptr ||
           dynamic_cast<const fakes::FakeElementDetector*>(elementDetector.get()) != nullptr ||
           dynamic_cast<const fakes::FakeGlobalInputManager*>(globalInput.get()) != nullptr ||
           dynamic_cast<const fakes::FakeAnnotationEngine*>(annotations.get()) != nullptr ||
           dynamic_cast<const fakes::FakeOcrEngine*>(ocr.get()) != nullptr ||
           dynamic_cast<const fakes::FakeTranslatorService*>(translator.get()) != nullptr ||
           dynamic_cast<const fakes::FakeLongShotStitcher*>(longShot.get()) != nullptr ||
           dynamic_cast<const fakes::FakeScreenRecorder*>(recorder.get()) != nullptr ||
           dynamic_cast<const fakes::FakeAiToolboxService*>(aiToolbox.get()) != nullptr ||
           dynamic_cast<const fakes::FakePinArchiveStore*>(pinArchive.get()) != nullptr ||
           dynamic_cast<const fakes::FakeSystemIntegration*>(systemIntegration.get()) != nullptr ||
           dynamic_cast<const fakes::FakeUpdateCoordinator*>(updater.get()) != nullptr;
}

ServiceRegistry ServiceRegistry::createDefault(bool forceFakes) {
    ServiceRegistry reg;

    if (!forceFakes) {
#if defined(SWOOFRAME_HAS_CORE_CONFIG)
        reg.settings = core::createSettingsStore();
        reg.usingFakeConfig = false;
#endif
#if defined(SWOOFRAME_HAS_CORE_CAPTURE)
        reg.capture = core::createCaptureBackend();
        reg.imageCodec = core::createImageCodec();
        reg.usingFakeCapture = false;
#endif
#if defined(SWOOFRAME_HAS_CORE_DETECTOR)
        reg.elementDetector = core::createElementDetector();
#endif
#if defined(SWOOFRAME_HAS_CORE_INPUT)
        reg.globalInput = core::createGlobalInputManager();
#endif
#if defined(SWOOFRAME_HAS_CORE_ANNOTATIONS)
        reg.annotations = core::createAnnotationEngine();
#endif
#if defined(SWOOFRAME_HAS_CORE_OCR)
        reg.ocr = core::createOcrEngine();
        reg.usingFakeOcr = false;
#endif
#if defined(SWOOFRAME_HAS_CORE_TRANSLATE)
        reg.translator = core::createTranslatorService();
#endif
#if defined(SWOOFRAME_HAS_CORE_LONGSHOT)
        reg.longShot = core::createLongShotStitcher();
#endif
#if defined(SWOOFRAME_HAS_CORE_RECORDER)
        reg.recorder = core::createScreenRecorder(reg.settings);
#endif
#if defined(SWOOFRAME_HAS_CORE_AITOOLBOX)
        reg.aiToolbox = core::createAiToolboxService(reg.settings);
#endif
#if defined(SWOOFRAME_HAS_CORE_SYSTEM)
        reg.pinArchive = core::createPinArchiveStore();
        reg.systemIntegration = core::createSystemIntegration();
        reg.updater = core::createUpdateCoordinator(reg.settings);
#endif
    }

    if (!reg.settings) {
        reg.settings = std::make_unique<fakes::FakeSettingsStore>();
        reg.usingFakeConfig = true;
    }
    if (!reg.imageCodec) {
        reg.imageCodec = std::make_unique<fakes::FakeImageCodec>();
    }
    if (!reg.capture) {
        reg.capture = std::make_unique<fakes::FakeCaptureBackend>();
        reg.usingFakeCapture = true;
    }
    if (!reg.elementDetector) {
        reg.elementDetector = std::make_unique<fakes::FakeElementDetector>();
    }
    if (!reg.globalInput) {
        reg.globalInput = std::make_unique<fakes::FakeGlobalInputManager>();
    }
    if (!reg.annotations) {
        reg.annotations = std::make_unique<fakes::FakeAnnotationEngine>();
    }
    if (!reg.ocr) {
        reg.ocr = std::make_unique<fakes::FakeOcrEngine>();
        reg.usingFakeOcr = true;
    }
    if (!reg.translator) {
        reg.translator = std::make_unique<fakes::FakeTranslatorService>();
    }
    if (!reg.longShot) {
        reg.longShot = std::make_unique<fakes::FakeLongShotStitcher>();
    }
    if (!reg.recorder) {
        reg.recorder = std::make_unique<fakes::FakeScreenRecorder>();
    }
    if (!reg.aiToolbox) {
        reg.aiToolbox = std::make_shared<fakes::FakeAiToolboxService>();
    }
    if (!reg.pinArchive) {
        reg.pinArchive = std::make_unique<fakes::FakePinArchiveStore>();
    }
    if (!reg.systemIntegration) {
        reg.systemIntegration = std::make_unique<fakes::FakeSystemIntegration>();
    }
    if (!reg.updater) {
        reg.updater = std::make_unique<fakes::FakeUpdateCoordinator>();
    }

    return reg;
}

}  // namespace swooframe::app
