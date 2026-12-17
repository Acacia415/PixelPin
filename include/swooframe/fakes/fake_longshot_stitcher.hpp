#pragma once

#include <algorithm>
#include <cstring>
#include <stop_token>
#include <vector>

#include "swooframe/contracts/i_longshot_stitcher.hpp"

namespace swooframe::fakes {

class FakeLongShotStitcher final : public contracts::ILongShotStitcher {
public:
    void startSession(const contracts::LongShotConfig& config) override {
        config_ = config;
        frames_.clear();
    }

    [[nodiscard]] contracts::StitchUpdate pushAutoFrame(
        const contracts::ImageBuffer& frame, std::stop_token stopToken = {}) override {
        if (stopToken.stop_requested() || frame.empty()) return makeUpdate(contracts::StitchStatus::Idle, 0);
        return append(frame);
    }

    [[nodiscard]] contracts::StitchUpdate captureManualFrame(const contracts::ImageBuffer& frame) override {
        return pushAutoFrame(frame);
    }

    [[nodiscard]] contracts::StitchUpdate undoLastFrame() override {
        if (frames_.size() > 1) {
            frames_.pop_back();
            ++revision_;
            return makeUpdate(contracts::StitchStatus::RolledBackOverlap, 0);
        }
        return makeUpdate(contracts::StitchStatus::Idle, 0);
    }

    [[nodiscard]] contracts::ImageBuffer finishSession() override { return compose(); }
    void reset() override { frames_.clear(); }
    void setAutoCropOnReverse(bool enabled) override { config_.autoCropOnReverse = enabled; }

private:
    bool horizontal() const { return config_.direction == contracts::LongShotDirection::Horizontal; }
    int length(const contracts::ImageBuffer& frame) const { return horizontal() ? frame.width() : frame.height(); }
    int step(const contracts::ImageBuffer& frame) const { return std::max(1, length(frame) / 2); }

    contracts::StitchUpdate append(const contracts::ImageBuffer& frame) {
        if (!frames_.empty() && (frame.width() != frames_.front().width() || frame.height() != frames_.front().height()))
            return makeUpdate(contracts::StitchStatus::OverlapMismatchWarning, 0);
        const int shift = frames_.empty() ? length(frame) : step(frame);
        if (config_.maxOutputHeightPx > 0 && totalLength() + shift > config_.maxOutputHeightPx)
            return makeUpdate(contracts::StitchStatus::ReachedLimit, 0);
        frames_.push_back(frame);
        ++revision_;
        return makeUpdate(contracts::StitchStatus::Appended, shift);
    }

    int totalLength() const {
        if (frames_.empty()) return 0;
        return length(frames_.front()) + static_cast<int>(frames_.size() - 1) * step(frames_.front());
    }

    contracts::ImageBuffer compose() const {
        if (frames_.empty()) return {};
        const bool across = horizontal();
        const int total = totalLength();
        contracts::ImageBuffer out(across ? total : frames_.front().width(), across ? frames_.front().height() : total);
        int offset = 0;
        for (const auto& frame : frames_) {
            const int count = offset == 0 ? length(frame) : step(frame);
            const int from = length(frame) - count;
            if (across) {
                for (int y = 0; y < frame.height(); ++y)
                    std::memcpy(out.rowPtr(y) + offset * 4, frame.rowPtr(y) + from * 4, count * 4);
            } else {
                for (int y = 0; y < count; ++y)
                    std::memcpy(out.rowPtr(offset + y), frame.rowPtr(from + y), frame.width() * 4);
            }
            offset += count;
        }
        return out;
    }

    contracts::StitchUpdate makeUpdate(contracts::StitchStatus status, int shift) const {
        auto image = compose();
        const int total = totalLength();
        const double start = total ? 1.0 - double(length(frames_.front())) / total : 0.0;
        const int width = image.width(), height = image.height();
        return {status, std::move(image), static_cast<int>(frames_.size()), height, shift, 0.98f, {},
                width, start, 1.0, horizontal() ? contracts::LongShotDirection::Horizontal :
                                                contracts::LongShotDirection::Vertical, revision_};
    }

    contracts::LongShotConfig config_{};
    uint64_t revision_ = 0;
    std::vector<contracts::ImageBuffer> frames_;
};

}  // namespace swooframe::fakes
