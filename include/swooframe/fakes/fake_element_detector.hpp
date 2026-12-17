#pragma once

#include <stop_token>
#include <utility>
#include <vector>

#include "swooframe/contracts/i_element_detector.hpp"

namespace swooframe::fakes {

class FakeElementDetector final : public contracts::IElementDetector {
public:
    FakeElementDetector() {
        presetHits_.push_back(contracts::ElementHit{
            {100, 80, 120, 36}, "Capture Button", "QPushButton", "Button", 0x1001, 2});
        presetHits_.push_back(contracts::ElementHit{
            {60, 50, 320, 180}, "Main Toolbar", "QWidget", "Pane", 0x1001, 1});
        presetHits_.push_back(contracts::ElementHit{
            {20, 20, 560, 320}, "Sample Application", "MainWindow", "Window", 0x1001, 0});
    }

    void setPresetHierarchy(std::vector<contracts::ElementHit> hierarchy) {
        presetHits_ = std::move(hierarchy);
    }

    void warmUpSnapshot(contracts::ElementDetectionLevel level) override {
        warmedUp_ = (level != contracts::ElementDetectionLevel::Disabled);
        cachedLevel_ = level;
    }

    void clearSnapshot() override { warmedUp_ = false; }

    [[nodiscard]] contracts::ElementHitStack probeAt(
        contracts::PixelPoint screenPoint,
        contracts::ElementDetectionLevel level = contracts::ElementDetectionLevel::UiAutomationSubControls,
        std::stop_token stopToken = {}) const override {
        contracts::ElementHitStack out;
        if (stopToken.stop_requested() || level == contracts::ElementDetectionLevel::Disabled) {
            return out;
        }
        for (const auto& item : presetHits_) {
            if (!item.bounds.contains(screenPoint)) {
                continue;
            }
            if (level == contracts::ElementDetectionLevel::TopLevelWindowsOnly && item.depth > 0) {
                continue;
            }
            out.hierarchy.push_back(item);
        }
        return out;
    }

    [[nodiscard]] bool isWarmedUp() const noexcept { return warmedUp_; }
    [[nodiscard]] contracts::ElementDetectionLevel cachedLevel() const noexcept { return cachedLevel_; }

private:
    std::vector<contracts::ElementHit> presetHits_;
    bool warmedUp_ = false;
    contracts::ElementDetectionLevel cachedLevel_ = contracts::ElementDetectionLevel::UiAutomationSubControls;
};

}  // namespace swooframe::fakes
