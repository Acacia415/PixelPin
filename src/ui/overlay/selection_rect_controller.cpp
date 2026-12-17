#include "ui/overlay/selection_rect_controller.hpp"

#include <algorithm>
#include <cmath>

#include <QRect>

namespace swooframe::ui {

namespace {

bool hasHorizontal(SelectionHandle h) noexcept {
    return h == SelectionHandle::West || h == SelectionHandle::East
        || h == SelectionHandle::NorthWest || h == SelectionHandle::NorthEast
        || h == SelectionHandle::SouthWest || h == SelectionHandle::SouthEast;
}

bool hasVertical(SelectionHandle h) noexcept {
    return h == SelectionHandle::North || h == SelectionHandle::South
        || h == SelectionHandle::NorthWest || h == SelectionHandle::NorthEast
        || h == SelectionHandle::SouthWest || h == SelectionHandle::SouthEast;
}

bool isEast(SelectionHandle h) noexcept {
    return h == SelectionHandle::East || h == SelectionHandle::NorthEast || h == SelectionHandle::SouthEast;
}
bool isWest(SelectionHandle h) noexcept {
    return h == SelectionHandle::West || h == SelectionHandle::NorthWest || h == SelectionHandle::SouthWest;
}
bool isSouth(SelectionHandle h) noexcept {
    return h == SelectionHandle::South || h == SelectionHandle::SouthEast || h == SelectionHandle::SouthWest;
}
bool isNorth(SelectionHandle h) noexcept {
    return h == SelectionHandle::North || h == SelectionHandle::NorthEast || h == SelectionHandle::NorthWest;
}

}  // namespace

Qt::CursorShape cursorShapeForHandle(SelectionHandle handle) noexcept {
    switch (handle) {
        case SelectionHandle::NorthWest:
        case SelectionHandle::SouthEast: return Qt::SizeFDiagCursor;
        case SelectionHandle::NorthEast:
        case SelectionHandle::SouthWest: return Qt::SizeBDiagCursor;
        case SelectionHandle::North:
        case SelectionHandle::South: return Qt::SizeVerCursor;
        case SelectionHandle::West:
        case SelectionHandle::East: return Qt::SizeHorCursor;
        case SelectionHandle::BodyMove: return Qt::SizeAllCursor;
        default: return Qt::CrossCursor;
    }
}

bool staysInHoverPreselection(contracts::PixelPoint start, contracts::PixelPoint point) noexcept {
    const int32_t dx = point.x - start.x;
    const int32_t dy = point.y - start.y;
    return (dx == 0 || dy == 0) || (std::hypot(static_cast<double>(dx), static_cast<double>(dy)) < 3.0);
}

contracts::PixelRect fitRectToBounds(const contracts::PixelRect& rect, const contracts::PixelRect& bounds) noexcept {
    if (!bounds.isValid()) return rect;
    const int32_t w = std::max(1, std::min(rect.width, bounds.width));
    const int32_t h = std::max(1, std::min(rect.height, bounds.height));
    return contracts::PixelRect{
        std::clamp(rect.x, bounds.x, bounds.right() - w),
        std::clamp(rect.y, bounds.y, bounds.bottom() - h), w, h};
}

SelectionHandle hitTestSelectionHandle(
    const contracts::PixelRect& rect, contracts::PixelPoint point, int32_t radiusPx) noexcept {
    if (!rect.isValid()) return SelectionHandle::None;
    const int32_t r = std::max<int32_t>(1, radiusPx);
    const int32_t rightEdge = rect.right() - 1;
    const int32_t bottomEdge = rect.bottom() - 1;
    if (point.x < rect.x - r || point.x > rightEdge + r || point.y < rect.y - r || point.y > bottomEdge + r) {
        return SelectionHandle::None;
    }
    const int32_t distW = std::abs(point.x - rect.x);
    const int32_t distE = std::abs(point.x - rightEdge);
    const int32_t distN = std::abs(point.y - rect.y);
    const int32_t distS = std::abs(point.y - bottomEdge);
    const int hDir = (std::min(distW, distE) <= r) ? (distW <= distE ? -1 : 1) : 0;
    const int vDir = (std::min(distN, distS) <= r) ? (distN <= distS ? -1 : 1) : 0;
    if (vDir < 0 && hDir < 0) return SelectionHandle::NorthWest;
    if (vDir < 0 && hDir > 0) return SelectionHandle::NorthEast;
    if (vDir > 0 && hDir < 0) return SelectionHandle::SouthWest;
    if (vDir > 0 && hDir > 0) return SelectionHandle::SouthEast;
    if (vDir < 0) return SelectionHandle::North;
    if (vDir > 0) return SelectionHandle::South;
    if (hDir < 0) return SelectionHandle::West;
    if (hDir > 0) return SelectionHandle::East;
    return SelectionHandle::None;
}

contracts::PixelRect computeMoveRect(
    const contracts::PixelRect& rect, int32_t dx, int32_t dy,
    const contracts::PixelRect& bounds, bool axisLock) noexcept {
    if (axisLock) {
        if (std::abs(dx) <= std::abs(dy)) dx = 0;
        else dy = 0;
    }
    return contracts::PixelRect{
        std::clamp(rect.x + dx, bounds.x, bounds.right() - rect.width),
        std::clamp(rect.y + dy, bounds.y, bounds.bottom() - rect.height),
        rect.width, rect.height};
}

contracts::PixelRect computeResizeRect(
    const contracts::PixelRect& rect, SelectionHandle handle, int32_t dx, int32_t dy,
    const contracts::PixelRect& bounds, std::optional<double> aspectRatio, bool symmetric) noexcept {
    int32_t left = rect.x, top = rect.y, right = rect.right() - 1, bottom = rect.bottom() - 1;
    const bool hasRatio = aspectRatio.has_value() && *aspectRatio > 0.0;
    const bool hasH = hasHorizontal(handle), hasV = hasVertical(handle);

    if (symmetric) {
        const double cx = left + (rect.width - 1) / 2.0;
        const double cy = top + (rect.height - 1) / 2.0;
        const double maxHalfX = std::max(0.0, std::min(cx - bounds.x, (bounds.right() - 1) - cx));
        const double maxHalfY = std::max(0.0, std::min(cy - bounds.y, (bounds.bottom() - 1) - cy));
        if (!hasRatio) {
            if (hasH) {
                const double hx = std::min(std::abs((isEast(handle) ? (right + dx) : (left + dx)) - cx), maxHalfX);
                left = static_cast<int32_t>(std::lround(cx - hx));
                right = static_cast<int32_t>(std::lround(cx + hx));
            }
            if (hasV) {
                const double hy = std::min(std::abs((isSouth(handle) ? (bottom + dy) : (top + dy)) - cy), maxHalfY);
                top = static_cast<int32_t>(std::lround(cy - hy));
                bottom = static_cast<int32_t>(std::lround(cy + hy));
            }
            return contracts::PixelRect::fromDrag({left, top}, {right, bottom});
        }
        const double ratio = *aspectRatio;
        const int32_t maxW = std::max<int32_t>(1, static_cast<int32_t>(std::lround(2.0 * maxHalfX + 1.0)));
        const int32_t maxH = std::max<int32_t>(1, static_cast<int32_t>(std::lround(2.0 * maxHalfY + 1.0)));
        double targetW = rect.width, targetH = rect.height;
        if (hasH && hasV) {
            const double rawW = 2.0 * std::abs((isEast(handle) ? (right + dx) : (left + dx)) - cx) + 1.0;
            const double rawH = 2.0 * std::abs((isSouth(handle) ? (bottom + dy) : (top + dy)) - cy) + 1.0;
            if (std::abs(dx) <= std::abs(dy) * ratio) { targetH = rawH; targetW = targetH * ratio; }
            else { targetW = rawW; targetH = targetW / ratio; }
        } else if (hasH) {
            targetW = 2.0 * std::abs((isEast(handle) ? (right + dx) : (left + dx)) - cx) + 1.0;
            targetH = targetW / ratio;
        } else {
            targetH = 2.0 * std::abs((isSouth(handle) ? (bottom + dy) : (top + dy)) - cy) + 1.0;
            targetW = targetH * ratio;
        }
        const double scale = std::min({1.0, maxW / std::max(1.0, targetW), maxH / std::max(1.0, targetH)});
        const int32_t w = std::clamp(static_cast<int32_t>(std::lround(targetW * scale)), 1, maxW);
        const int32_t h = std::clamp(static_cast<int32_t>(std::lround(targetH * scale)), 1, maxH);
        return contracts::PixelRect{
            std::clamp(static_cast<int32_t>(std::lround(cx - (w - 1) / 2.0)), bounds.x, bounds.right() - w),
            std::clamp(static_cast<int32_t>(std::lround(cy - (h - 1) / 2.0)), bounds.y, bounds.bottom() - h), w, h};
    }

    if (!hasRatio) {
        if (isWest(handle)) left = std::clamp(left + dx, bounds.x, bounds.right() - 1);
        if (isEast(handle)) right = std::clamp(right + dx, bounds.x, bounds.right() - 1);
        if (isNorth(handle)) top = std::clamp(top + dy, bounds.y, bounds.bottom() - 1);
        if (isSouth(handle)) bottom = std::clamp(bottom + dy, bounds.y, bounds.bottom() - 1);
        return contracts::PixelRect::fromDrag({left, top}, {right, bottom});
    }

    const double ratio = *aspectRatio;
    const int32_t ax = isEast(handle) ? left : right;
    const int32_t ay = isSouth(handle) ? top : bottom;
    const int32_t mx = isEast(handle) ? (right + dx) : (left + dx);
    const int32_t my = isSouth(handle) ? (bottom + dy) : (top + dy);
    const int32_t sx = (mx != ax) ? (mx > ax ? 1 : -1) : (isEast(handle) ? 1 : -1);
    const int32_t sy = (my != ay) ? (my > ay ? 1 : -1) : (isSouth(handle) ? 1 : -1);
    const int32_t maxW = (sx > 0) ? (bounds.right() - ax) : (ax - bounds.x + 1);
    const int32_t maxH = (sy > 0) ? (bounds.bottom() - ay) : (ay - bounds.y + 1);
    double targetW = std::abs(mx - ax) + 1.0, targetH = std::abs(my - ay) + 1.0;
    if (hasH && !hasV) targetH = targetW / ratio;
    else if (hasV && !hasH) targetW = targetH * ratio;
    else if (std::abs(dx) <= std::abs(dy) * ratio) targetW = targetH * ratio;
    else targetH = targetW / ratio;
    const double scale = std::min({1.0, maxW / std::max(1.0, targetW), maxH / std::max(1.0, targetH)});
    const int32_t w = std::clamp(static_cast<int32_t>(std::lround(targetW * scale)), 1, std::max(1, maxW));
    const int32_t h = std::clamp(static_cast<int32_t>(std::lround(targetH * scale)), 1, std::max(1, maxH));
    return contracts::PixelRect::fromDrag({ax, ay}, {ax + sx * (w - 1), ay + sy * (h - 1)});
}

contracts::PixelRect computeDragRect(
    contracts::PixelPoint start, contracts::PixelPoint point, const contracts::PixelRect& bounds,
    std::optional<double> aspectRatio, bool symmetric) noexcept {
    const int32_t sx0 = std::clamp(start.x, bounds.x, bounds.right() - 1);
    const int32_t sy0 = std::clamp(start.y, bounds.y, bounds.bottom() - 1);
    if (!symmetric && (!aspectRatio.has_value() || *aspectRatio <= 0.0)) {
        return contracts::PixelRect::fromDrag(
            {sx0, sy0},
            {std::clamp(point.x, bounds.x, bounds.right() - 1), std::clamp(point.y, bounds.y, bounds.bottom() - 1)});
    }
    return computeResizeRect(
        contracts::PixelRect{sx0, sy0, 1, 1}, SelectionHandle::SouthEast,
        point.x - sx0, point.y - sy0, bounds, aspectRatio, symmetric);
}

contracts::PixelRect computeWheelResizeRect(
    const contracts::PixelRect& rect, int delta, const contracts::PixelRect& bounds) noexcept {
    if (delta == 0) return rect;
    if (delta > 0) {
        const contracts::PixelRect cand{rect.x - 1, rect.y - 1, rect.width + 2, rect.height + 2};
        return (cand.x < bounds.x || cand.y < bounds.y || cand.right() > bounds.right() || cand.bottom() > bounds.bottom()) ? rect : cand;
    }
    return (rect.width - 2 < 5 || rect.height - 2 < 5)
        ? rect : contracts::PixelRect{rect.x + 1, rect.y + 1, rect.width - 2, rect.height - 2};
}

contracts::PixelRect computeNudgeRect(
    const contracts::PixelRect& rect, int32_t dx, int32_t dy,
    SelectionNudgeMode mode, const contracts::PixelRect& bounds) noexcept {
    if (mode == SelectionNudgeMode::Move) return computeMoveRect(rect, dx, dy, bounds);
    const SelectionHandle h = (dx < 0) ? SelectionHandle::West
        : (dx > 0) ? SelectionHandle::East
        : (dy < 0) ? SelectionHandle::North : SelectionHandle::South;
    if (mode == SelectionNudgeMode::Shrink) {
        if ((dx != 0 && rect.width <= 1) || (dy != 0 && rect.height <= 1)) return rect;
        dx = -dx; dy = -dy;
    }
    return computeResizeRect(rect, h, dx, dy, bounds);
}

std::optional<std::pair<contracts::PixelRect, SelectionHandle>> computeOutsideExpandTarget(
    const contracts::PixelRect& rect, contracts::PixelPoint point, const contracts::PixelRect& bounds) noexcept {
    const int32_t px = std::clamp(point.x, bounds.x, bounds.right() - 1);
    const int32_t py = std::clamp(point.y, bounds.y, bounds.bottom() - 1);
    if (rect.contains({px, py})) return std::nullopt;
    const int32_t tx = (px >= rect.x + rect.width / 2) ? (px + 1) : px;
    const int32_t ty = (py >= rect.y + rect.height / 2) ? (py + 1) : py;
    int32_t nl = rect.x, nr = rect.right(), nt = rect.y, nb = rect.bottom();
    int hDir = 0, vDir = 0;
    if (ty < rect.y) { vDir = -1; nt = ty; } else if (ty > rect.bottom()) { vDir = 1; nb = ty; }
    if (tx < rect.x) { hDir = -1; nl = tx; } else if (tx > rect.right()) { hDir = 1; nr = tx; }
    SelectionHandle handle = SelectionHandle::None;
    if (vDir < 0 && hDir < 0) handle = SelectionHandle::NorthWest;
    else if (vDir < 0 && hDir > 0) handle = SelectionHandle::NorthEast;
    else if (vDir > 0 && hDir < 0) handle = SelectionHandle::SouthWest;
    else if (vDir > 0 && hDir > 0) handle = SelectionHandle::SouthEast;
    else if (vDir < 0) handle = SelectionHandle::North;
    else if (vDir > 0) handle = SelectionHandle::South;
    else if (hDir < 0) handle = SelectionHandle::West;
    else if (hDir > 0) handle = SelectionHandle::East;
    if (handle == SelectionHandle::None) return std::nullopt;
    const auto clipped = contracts::PixelRect{nl, nt, nr - nl, nb - nt}.intersection(bounds);
    return clipped.has_value() ? std::optional(std::make_pair(*clipped, handle)) : std::nullopt;
}

HoverTransitionController::HoverTransitionController(QObject* parent) : QObject(parent) {
    timer_ = new QTimer(this);
    timer_->setInterval(17);
    connect(timer_, &QTimer::timeout, this, &HoverTransitionController::advance);
}

std::optional<contracts::PixelRect> HoverTransitionController::pixelRect() const noexcept {
    if (!current_.has_value()) return std::nullopt;
    const QRect r = current_->toRect();
    return r.isEmpty() ? std::nullopt : std::optional<contracts::PixelRect>({r.x(), r.y(), r.width(), r.height()});
}

void HoverTransitionController::stop(bool clear) {
    timer_->stop();
    running_ = false;
    origin_.reset();
    segmentPhase_ = 0.0;
    if (clear) { current_.reset(); target_.reset(); }
}

void HoverTransitionController::setTarget(const contracts::PixelRect& rect, bool animate) {
    const QRectF next(rect.x, rect.y, rect.width, rect.height);
    if (!animate || !current_.has_value()) {
        stop(false); current_ = next; target_ = next; emit changed(); return;
    }
    if (target_.has_value() && *target_ == next && (running_ || *current_ == next)) return;
    if (running_) {
        const double phase = std::clamp((clock_.elapsed() / 1000.0) / kDurationSec, 0.0, 1.0);
        if (phase >= 1.0) { stop(false); current_ = next; target_ = next; emit changed(); return; }
        origin_ = current_;
        segmentPhase_ = phase;
    } else if (*current_ != next) {
        clock_.restart(); running_ = true; segmentPhase_ = 0.0; origin_ = current_; timer_->start();
    }
    target_ = next;
}

void HoverTransitionController::advance() {
    if (!running_ || !origin_.has_value() || !target_.has_value()) return;
    const double phase = std::clamp((clock_.elapsed() / 1000.0) / kDurationSec, 0.0, 1.0);
    const double progress = std::clamp((phase - segmentPhase_) / std::max(1e-6, 1.0 - segmentPhase_), 0.0, 1.0);
    const double eased = 1.0 - (1.0 - progress) * (1.0 - progress);
    current_ = QRectF(
        origin_->x() + (target_->x() - origin_->x()) * eased,
        origin_->y() + (target_->y() - origin_->y()) * eased,
        origin_->width() + (target_->width() - origin_->width()) * eased,
        origin_->height() + (target_->height() - origin_->height()) * eased);
    if (phase >= 1.0) { current_ = target_; stop(false); }
    emit changed();
}

std::optional<contracts::PixelRect> HoverTransitionController::freeze() { stop(false); return pixelRect(); }

}  // namespace swooframe::ui
