#pragma once

#include <atomic>
#include <filesystem>
#include <fstream>
#include <utility>

#include "swooframe/contracts/i_screen_recorder.hpp"

namespace swooframe::fakes {

class FakeScreenRecorder final : public contracts::IScreenRecorder {
public:
    bool start(const contracts::RecordConfig& config, StatsCallback onStats = {}) override {
        if (!config.region.isValid() || config.fps <= 0) {
            stats_.state = contracts::RecorderState::Error;
            stats_.errorMessage = "Invalid recording region or FPS";
            return false;
        }
        readyToExport_ = false;
        config_ = config;
        statsCb_ = std::move(onStats);
        stats_ = {};
        stats_.state = contracts::RecorderState::Recording;
        stats_.effectiveFps = static_cast<double>(config.fps);
        stats_.encodedFrames = config.fps;
        stats_.elapsedMs = 1000;
        notify();
        return true;
    }

    bool pause() override {
        if (stats_.state != contracts::RecorderState::Recording) {
            return false;
        }
        stats_.state = contracts::RecorderState::Paused;
        notify();
        return true;
    }

    bool resume() override {
        if (stats_.state != contracts::RecorderState::Paused) {
            return false;
        }
        stats_.state = contracts::RecorderState::Recording;
        stats_.encodedFrames += config_.fps;
        stats_.elapsedMs += 1000;
        notify();
        return true;
    }

    contracts::RecordStats stop() override {
        if (stats_.state == contracts::RecorderState::Recording ||
            stats_.state == contracts::RecorderState::Paused) {
            readyToExport_ = config_.deferExport && stats_.encodedFrames > 0;
            if (!config_.deferExport && !config_.outputPath.empty()) {
                std::filesystem::create_directories(config_.outputPath.parent_path());
                std::ofstream ofs(config_.outputPath, std::ios::binary);
                if (ofs) {
                    const char stub[] = "SWOOFRAME_FAKE_MEDIA";
                    ofs.write(stub, sizeof(stub) - 1);
                    stats_.outputBytes = sizeof(stub) - 1;
                }
            }
        }
        stats_.state = contracts::RecorderState::Idle;
        notify();
        return stats_;
    }

    [[nodiscard]] contracts::RecordStats stats() const override { return stats_; }
    [[nodiscard]] const contracts::RecordConfig& recordingConfig() const noexcept { return config_; }

    [[nodiscard]] std::vector<contracts::RecordingAudioDevice> audioDevices(
        contracts::RecordingAudioSource source) const override {
        return source == contracts::RecordingAudioSource::System
            ? std::vector<contracts::RecordingAudioDevice>{{u"fake-speakers", "Test Speakers"}}
            : std::vector<contracts::RecordingAudioDevice>{{u"fake-mic", "Test Microphone"}};
    }

    void setCameraPreviewEnabled(bool enabled) override { cameraEnabled_ = enabled; }

    contracts::RecorderCameraPreview cameraPreview() const override {
        if (!cameraEnabled_) return {};
        static const auto image = [] {
            auto frame = std::make_shared<contracts::ImageBuffer>(48, 32);
            frame->fillRgba(65, 124, 211);
            return frame;
        }();
        return {contracts::CameraPreviewState::Live, image};
    }

    void setRecordingVisuals(const contracts::RecordingVisuals& visuals) override {
        config_.enableCameraPip = visuals.cameraEnabled;
        config_.cameraBorder = visuals.cameraBorder;
        config_.mirrorCamera = visuals.mirrorCamera;
        config_.cameraPipBounds = visuals.cameraBounds;
        config_.showKeyBubbles = visuals.showKeyBubbles;
        config_.showMouseRipples = visuals.showMouseRipples;
    }

    void discard() override {
        readyToExport_ = false;
        stats_ = {};
        statsCb_ = {};
    }

    contracts::RecordExportResult exportRecording(const contracts::RecordExportRequest& request,
                                                  std::stop_token stop = {}, ProgressCallback progress = {}) override {
        if (stop.stop_requested()) return {.cancelled = true};
        if (!readyToExport_)
            return {.errorMessage = "No recording"};
        std::error_code error;
        const auto parent = request.outputPath.parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, error);
        if (error) return {.errorMessage = error.message()};
        auto target = request.outputPath;
        for (int suffix = 1; !request.replaceExisting && std::filesystem::exists(target); ++suffix) {
            target = parent / (request.outputPath.stem().string() + "_" + std::to_string(suffix) +
                               request.outputPath.extension().string());
        }
        if (stop.stop_requested()) return {.cancelled = true};
        std::ofstream output(target, std::ios::binary);
        constexpr char bytes[] = "SWOOFRAME_FAKE_MEDIA";
        if (!output.write(bytes, sizeof(bytes) - 1) || !output.flush()) return {.errorMessage = "Could not write recording"};
        if (progress) progress(100);
        return {target, sizeof(bytes) - 1, {}, false};
    }

private:
    void notify() const {
        if (statsCb_) {
            statsCb_(stats_);
        }
    }

    contracts::RecordConfig config_{};
    contracts::RecordStats stats_{};
    StatsCallback statsCb_;
    std::atomic_bool readyToExport_ = false;
    bool cameraEnabled_ = false;
};

}  // namespace swooframe::fakes
