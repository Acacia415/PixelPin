#pragma once

#include <algorithm>
#include <cstring>
#include <stop_token>
#include <vector>

#include "pixelpin/contracts/i_longshot_stitcher.hpp"

namespace pixelpin::fakes {

class FakeLongShotStitcher final : public contracts::ILongShotStitcher {
public:
    void startSession(const contracts::LongShotConfig& config) override {
        config_ = config;
        frames_.clear();
    }

    [[nodiscard]] contracts::StitchUpdate pushAutoFrame(
        const contracts::ImageBuffer& frame, std::stop_token stopToken = {}) override {
        if (stopToken.stop_requested() || frame.empty()) {
            return makeUpdate(contracts::StitchStatus::Idle, 0);
        }
        return appendInternal(frame);
    }

    [[nodiscard]] contracts::StitchUpdate captureManualFrame(
        const contracts::ImageBuffer& frame) override {
        if (frame.empty()) {
            return makeUpdate(contracts::StitchStatus::Idle, 0);
        }
        return appendInternal(frame);
    }

    [[nodiscard]] contracts::StitchUpdate undoLastFrame() override {
        if (frames_.size() > 1) {
            frames_.pop_back();
            return makeUpdate(contracts::StitchStatus::RolledBackOverlap, 0);
        }
        return makeUpdate(contracts::StitchStatus::Idle, 0);
    }

    [[nodiscard]] contracts::ImageBuffer finishSession() override {
        return composeVertical();
    }

    void reset() override { frames_.clear(); }

private:
    contracts::StitchUpdate appendInternal(const contracts::ImageBuffer& frame) {
        const int32_t shift = frames_.empty() ? frame.height() : std::max<int32_t>(1, frame.height() / 2);
        const int32_t projected = currentTotalHeight() + shift;
        if (config_.maxOutputHeightPx > 0 && projected > config_.maxOutputHeightPx) {
            return makeUpdate(contracts::StitchStatus::ReachedLimit, 0);
        }
        frames_.push_back(frame);
        return makeUpdate(contracts::StitchStatus::Appended, shift);
    }

    [[nodiscard]] int32_t currentTotalHeight() const noexcept {
        if (frames_.empty()) {
            return 0;
        }
        int32_t h = frames_.front().height();
        for (std::size_t i = 1; i < frames_.size(); ++i) {
            h += std::max<int32_t>(1, frames_[i].height() / 2);
        }
        return h;
    }

    [[nodiscard]] contracts::ImageBuffer composeVertical() const {
        if (frames_.empty()) {
            return {};
        }
        const int32_t w = frames_.front().width();
        const int32_t totalH = currentTotalHeight();
        contracts::ImageBuffer out(w, totalH);
        int32_t dstY = 0;
        for (std::size_t i = 0; i < frames_.size(); ++i) {
            const auto& f = frames_[i];
            const int32_t copyW = std::min(w, f.width());
            const int32_t srcStart = (i == 0) ? 0 : (f.height() - std::max<int32_t>(1, f.height() / 2));
            for (int32_t y = srcStart; y < f.height() && dstY < totalH; ++y, ++dstY) {
                std::memcpy(out.rowPtr(dstY), f.rowPtr(y), static_cast<std::size_t>(copyW) * 4);
            }
        }
        return out;
    }

    [[nodiscard]] contracts::StitchUpdate makeUpdate(contracts::StitchStatus st, int32_t shift) const {
        auto img = composeVertical();
        return contracts::StitchUpdate{
            st, img, static_cast<int32_t>(frames_.size()), img.height(), shift, 0.98f, {}};
    }

    contracts::LongShotConfig config_{};
    std::vector<contracts::ImageBuffer> frames_;
};

}  // namespace pixelpin::fakes
