#pragma once

#include <filesystem>
#include <fstream>
#include <utility>

#include "pixelpin/contracts/i_screen_recorder.hpp"

namespace pixelpin::fakes {

class FakeScreenRecorder final : public contracts::IScreenRecorder {
public:
    bool start(const contracts::RecordConfig& config, StatsCallback onStats = {}) override {
        if (!config.region.isValid() || config.fps <= 0) {
            stats_.state = contracts::RecorderState::Error;
            stats_.errorMessage = "Invalid recording region or FPS";
            return false;
        }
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
            if (!config_.outputPath.empty()) {
                std::filesystem::create_directories(config_.outputPath.parent_path());
                std::ofstream ofs(config_.outputPath, std::ios::binary);
                if (ofs) {
                    const char stub[] = "PIXELPIN_FAKE_MEDIA";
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

private:
    void notify() const {
        if (statsCb_) {
            statsCb_(stats_);
        }
    }

    contracts::RecordConfig config_{};
    contracts::RecordStats stats_{};
    StatsCallback statsCb_;
};

}  // namespace pixelpin::fakes
