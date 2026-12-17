#include "ui/pin/pin_drag_shake.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace swooframe::ui {

qint64 PinDragShake::now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void PinDragShake::start(qreal x, qint64 timeMs) {
    samples_.clear();
    if (timeMs >= blockedUntil_) samples_.emplace_back(timeMs, x);
}

bool PinDragShake::update(qreal x, qint64 timeMs, qreal dpr) {
    if (timeMs < blockedUntil_) return false;
    while (!samples_.empty() && timeMs - samples_.front().first > 600) samples_.pop_front();
    samples_.emplace_back(timeMs, x);
    const int minimum = std::max(1, int(30 * dpr));
    qreal previous = samples_.front().second, travel = 0;
    int direction = 0, strokes = 0;
    for (const auto& sample : samples_) {
        const qreal delta = sample.second - previous;
        previous = sample.second;
        if (delta == 0) continue;
        const int sign = delta > 0 ? 1 : -1;
        if (direction && direction != sign) {
            strokes += travel >= minimum;
            travel = 0;
        }
        direction = sign;
        travel += std::abs(delta);
    }
    if (strokes + (travel >= minimum) < 5) return false;
    samples_.clear();
    blockedUntil_ = timeMs + 1000;
    return true;
}

}  // namespace swooframe::ui
