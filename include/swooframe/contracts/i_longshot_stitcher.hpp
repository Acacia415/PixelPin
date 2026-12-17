#pragma once

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

enum class StitchStatus : uint8_t {
    Idle = 0,
    Appended = 1,
    DuplicateIgnored = 2,
    OverlapMismatchWarning = 3,
    RolledBackOverlap = 4,
    ReachedLimit = 5,
    Completed = 6
};

enum class LongShotDirection { Auto, Vertical, Horizontal };

struct LongShotConfig {
    PixelRect captureRegion{};
    bool autoScroll = true;
    bool stripFixedHeadersFooters = true;
    bool stripFixedSidebars = true;
    int32_t maxOutputHeightPx = 32000;
    LongShotDirection direction = LongShotDirection::Auto;
    std::optional<bool> autoCropOnReverse{};
};

struct StitchUpdate {
    StitchStatus status = StitchStatus::Idle;
    ImageBuffer previewImage;
    int32_t frameCount = 0;
    int32_t totalHeightPx = 0;
    int32_t lastShiftPx = 0;
    float matchConfidence = 1.0f;
    std::string warningMessage;
    int32_t totalWidthPx = 0;
    double viewportStart = 0.0;
    double viewportEnd = 1.0;
    LongShotDirection direction = LongShotDirection::Auto;
    uint64_t previewRevision = 0;
};

class ILongShotStitcher {
public:
    virtual ~ILongShotStitcher() = default;

    virtual void startSession(const LongShotConfig& config) = 0;

    [[nodiscard]] virtual StitchUpdate pushAutoFrame(
        const ImageBuffer& frame, std::stop_token stopToken = {}) = 0;

    [[nodiscard]] virtual StitchUpdate captureManualFrame(const ImageBuffer& frame) = 0;
    [[nodiscard]] virtual StitchUpdate undoLastFrame() = 0;
    [[nodiscard]] virtual ImageBuffer finishSession() = 0;
    virtual void reset() = 0;
    virtual void setAutoCropOnReverse(bool enabled) = 0;
};

}  // namespace swooframe::contracts
