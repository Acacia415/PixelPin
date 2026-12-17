#pragma once

#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

#include "swooframe/contracts/geometry.hpp"

namespace swooframe::contracts {

enum class ElementDetectionLevel : uint8_t {
    Disabled = 0,
    TopLevelWindowsOnly = 1,
    UiAutomationSubControls = 2
};

struct ElementHit {
    PixelRect bounds;
    std::string title;
    std::string className;
    std::string role;
    uint64_t nativeWindowId = 0;
    int32_t depth = 0;
    bool operator==(const ElementHit&) const = default;
};

// Ordered from deepest child control (index 0) up to top-level window for mouse-wheel level switching.
struct ElementHitStack {
    std::vector<ElementHit> hierarchy;
    std::size_t activeIndex = 0;

    [[nodiscard]] bool empty() const noexcept { return hierarchy.empty(); }

    [[nodiscard]] const ElementHit* active() const noexcept {
        if (hierarchy.empty()) {
            return nullptr;
        }
        const std::size_t idx = (activeIndex < hierarchy.size()) ? activeIndex : (hierarchy.size() - 1);
        return &hierarchy[idx];
    }
};

class IElementDetector {
public:
    virtual ~IElementDetector() = default;

    virtual void warmUpSnapshot(
        ElementDetectionLevel level = ElementDetectionLevel::UiAutomationSubControls) = 0;
    virtual void clearSnapshot() = 0;

    [[nodiscard]] virtual ElementHitStack probeAt(
        PixelPoint screenPoint,
        ElementDetectionLevel level = ElementDetectionLevel::UiAutomationSubControls,
        std::stop_token stopToken = {}) const = 0;
};

}  // namespace swooframe::contracts
