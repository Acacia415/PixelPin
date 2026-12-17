#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

enum class RecordingFormat : uint8_t {
    Mp4H264 = 0,
    Gif = 1,
    Webp = 2
};

enum class RecorderState : uint8_t {
    Idle = 0,
    Countdown = 1,
    Recording = 2,
    Paused = 3,
    Encoding = 4,
    Error = 5
};

enum class RecordingAudioSource : uint8_t { System = 1, Microphone = 2 };

struct RecordingAudioDevice {
    std::u16string id;
    std::string label;
};

enum class CameraBorder : uint8_t { Accent, White, None };
enum class CameraPreviewState : uint8_t { Disabled, Opening, Live, Unavailable };

struct RecorderCameraPreview {
    CameraPreviewState state = CameraPreviewState::Disabled;
    std::shared_ptr<const ImageBuffer> image;
};

struct RecordingVisuals {
    bool showKeyBubbles = true;
    bool showMouseRipples = true;
    bool cameraEnabled = false;
    bool mirrorCamera = false;
    PixelRect cameraBounds;
    CameraBorder cameraBorder = CameraBorder::Accent;
};

struct RecordConfig {
    PixelRect region;
    std::filesystem::path outputPath;
    RecordingFormat format = RecordingFormat::Mp4H264;
    int32_t fps = 24;
    bool captureSystemAudio = false;
    bool captureMicrophone = false;
    bool enableCameraPip = false;
    bool mirrorCamera = true;
    PixelRect cameraPipBounds;
    bool showKeyBubbles = true;
    bool showMouseRipples = true;
    bool smoothMouseTrack = true;
    int32_t maxKeyHistory = 3;
    int32_t keyKeepSeconds = 2;
    bool deferExport = false;
    CameraBorder cameraBorder = CameraBorder::Accent;
    std::u16string systemAudioDevice{};
    std::u16string microphoneDevice{};
};

struct RecordStats {
    RecorderState state = RecorderState::Idle;
    int64_t elapsedMs = 0;
    int64_t encodedFrames = 0;
    int64_t droppedFrames = 0;
    uint64_t outputBytes = 0;
    double effectiveFps = 0.0;
    std::string errorMessage;
    uint8_t unavailableAudio = 0;
};

struct RecordExportRequest {
    std::filesystem::path outputPath;
    RecordingFormat format = RecordingFormat::Mp4H264;
    bool replaceExisting = false;
};

struct RecordExportResult {
    std::filesystem::path outputPath{};
    uint64_t outputBytes = 0;
    std::string errorMessage{};
    bool cancelled = false;
};

class IScreenRecorder {
public:
    using StatsCallback = std::function<void(const RecordStats&)>;
    using ProgressCallback = std::function<void(int)>;

    virtual ~IScreenRecorder() = default;

    virtual bool start(const RecordConfig& config, StatsCallback onStats = {}) = 0;
    virtual bool pause() = 0;
    virtual bool resume() = 0;
    virtual RecordStats stop() = 0;
    [[nodiscard]] virtual RecordStats stats() const = 0;
    virtual void discard() = 0;
    virtual void setCameraPreviewEnabled(bool enabled) = 0;
    [[nodiscard]] virtual RecorderCameraPreview cameraPreview() const = 0;
    virtual void setRecordingVisuals(const RecordingVisuals& visuals) = 0;
    [[nodiscard]] virtual std::vector<RecordingAudioDevice> audioDevices(RecordingAudioSource source) const = 0;
    virtual RecordExportResult exportRecording(const RecordExportRequest& request,
                                               std::stop_token stop = {}, ProgressCallback progress = {}) = 0;
};

}  // namespace swooframe::contracts
