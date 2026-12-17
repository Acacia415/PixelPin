#pragma once

#include <deque>
#include <limits>
#include <utility>

#include <QtGlobal>

namespace swooframe::ui {

class PinDragShake {
public:
    void start(qreal x, qint64 timeMs);
    bool update(qreal x, qint64 timeMs, qreal dpr);
    static qint64 now();

private:
    std::deque<std::pair<qint64, qreal>> samples_;
    qint64 blockedUntil_ = std::numeric_limits<qint64>::min();
};

}  // namespace swooframe::ui
