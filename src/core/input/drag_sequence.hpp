#pragma once

#include <optional>

#include "swooframe/contracts/i_global_input.hpp"

namespace swooframe::core::input {

constexpr uint64_t shiftModifier = 0x02000000;
constexpr uint64_t controlModifier = 0x04000000;
constexpr uint64_t altModifier = 0x08000000;
constexpr uint64_t winModifier = 0x10000000;
constexpr uint64_t modifierMask = shiftModifier | controlModifier | altModifier | winModifier;

class DragSequence {
public:
    void press(contracts::GlobalActionId action, uint64_t chord, contracts::PixelPoint point) {
        event_ = {action, contracts::MouseGesturePhase::Started, point, point, chord, (chord & winModifier) != 0};
        started_ = false;
        cancelled_ = false;
    }

    std::optional<contracts::MouseGestureEvent> move(contracts::PixelPoint point) {
        using contracts::MouseGesturePhase;
        if (cancelled_ || event_.currentPoint == point) return {};
        if (!started_) {
            const double dx = static_cast<double>(point.x) - event_.startPoint.x;
            const double dy = static_cast<double>(point.y) - event_.startPoint.y;
            if (dx * dx + dy * dy < 36.0) return {};
        }
        event_.phase = started_ ? MouseGesturePhase::Dragging : MouseGesturePhase::Started;
        event_.currentPoint = point;
        started_ = true;
        return event_;
    }

    std::optional<contracts::MouseGestureEvent> release(contracts::PixelPoint point) const {
        if (!started_ || cancelled_) return {};
        auto event = event_;
        event.phase = contracts::MouseGesturePhase::Completed;
        event.currentPoint = point;
        return event;
    }

    std::optional<contracts::MouseGestureEvent> cancel() {
        const bool emitEvent = started_ && !cancelled_;
        cancelled_ = true;
        if (!emitEvent) return {};
        auto event = event_;
        event.phase = contracts::MouseGesturePhase::Cancelled;
        return event;
    }

    bool shouldReplayClick() const { return !started_ && !cancelled_; }

private:
    contracts::MouseGestureEvent event_;
    bool started_ = false;
    bool cancelled_ = false;
};

}  // namespace swooframe::core::input
