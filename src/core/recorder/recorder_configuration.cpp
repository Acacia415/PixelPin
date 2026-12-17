#include "recorder_internal.hpp"
#include "mf_support.hpp"

#include <stdexcept>

#include "../config/runtime_settings.hpp"

namespace swooframe::core::recorder {

OverlaySettings recordingOverlaySettings(const std::shared_ptr<const ISettingsStore>& settings) {
    const auto values = config::runtimeSettings(settings);
    return {values.record_simplify_mouse_animation, values.record_keyboard_max_continue_char};
}

QString qtPath(const std::filesystem::path& path) { return QString::fromStdWString(path.native()); }

Tick clockTicks() {
    static const auto frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return value.QuadPart;
    }();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return counter.QuadPart / frequency * ticksPerSecond + (counter.QuadPart % frequency) * ticksPerSecond / frequency;
}

std::filesystem::path validatedRecordingPath(const std::filesystem::path& requested) {
    if (requested.empty() || !requested.has_filename())
        throw std::runtime_error("A recording output path is required");
    auto target = std::filesystem::absolute(requested);
    const auto settings = createSettingsStore();
    if (!settings->isStoragePathAllowed(target, true))
        throw std::runtime_error("Recording output is outside the permitted storage drive");
    return target;
}

void validateRecordingConfig(RecordConfig& config) {
    const auto region = config.region;
    if (!region.isValid() || region.width > 16384 || region.height > 16384 ||
        int64_t(region.width) * region.height > 32LL * 1024 * 1024 ||
        int64_t(region.x) + region.width > INT32_MAX || int64_t(region.y) + region.height > INT32_MAX ||
        config.fps < 1 || config.fps > 120)
        throw std::runtime_error("Invalid recording region or FPS");
    if (config.format != RecordingFormat::Mp4H264 && config.format != RecordingFormat::Gif &&
        config.format != RecordingFormat::Webp) throw std::runtime_error("Unsupported recording format");
    if (!config.deferExport) config.outputPath = validatedRecordingPath(config.outputPath);
    config.maxKeyHistory = std::clamp(config.maxKeyHistory, 1, 10);
    config.keyKeepSeconds = std::clamp(config.keyKeepSeconds, 1, 10);
}

}  // namespace swooframe::core::recorder

namespace swooframe::core {

std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder() {
    return createScreenRecorder({});
}

std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder(
    std::shared_ptr<const contracts::ISettingsStore> settings) {
    auto backend = std::shared_ptr(createCaptureBackend());
    return recorder::makeRecorder([backend = std::move(backend)](const contracts::PixelRect& region) {
        return backend->captureRegion(region);
    }, std::move(settings));
}

}  // namespace swooframe::core
