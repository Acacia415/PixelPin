#pragma once

#include <cstdint>
#include <optional>
#include <utility>

#include <QElapsedTimer>
#include <QObject>
#include <QRectF>
#include <QTimer>

#include "swooframe/contracts/geometry.hpp"
#include "ui/overlay/overlay_frame_painter.hpp"

namespace swooframe::ui {

enum class SelectionHandle : uint8_t {
    None = 0,
    NorthWest,
    North,
    NorthEast,
    East,
    SouthEast,
    South,
    SouthWest,
    West,
    BodyMove
};

enum class SelectionNudgeMode : uint8_t {
    Move = 0,
    Expand = 1,
    Shrink = 2
};

[[nodiscard]] Qt::CursorShape cursorShapeForHandle(SelectionHandle handle) noexcept;

[[nodiscard]] bool staysInHoverPreselection(contracts::PixelPoint start, contracts::PixelPoint point) noexcept;

[[nodiscard]] contracts::PixelRect fitRectToBounds(
    const contracts::PixelRect& rect, const contracts::PixelRect& bounds) noexcept;

[[nodiscard]] SelectionHandle hitTestSelectionHandle(
    const contracts::PixelRect& rect, contracts::PixelPoint point, int32_t radiusPx) noexcept;

[[nodiscard]] contracts::PixelRect computeMoveRect(
    const contracts::PixelRect& rect,
    int32_t dx,
    int32_t dy,
    const contracts::PixelRect& bounds,
    bool axisLock = false) noexcept;

[[nodiscard]] contracts::PixelRect computeResizeRect(
    const contracts::PixelRect& rect,
    SelectionHandle handle,
    int32_t dx,
    int32_t dy,
    const contracts::PixelRect& bounds,
    std::optional<double> aspectRatio = std::nullopt,
    bool symmetric = false) noexcept;

[[nodiscard]] contracts::PixelRect computeDragRect(
    contracts::PixelPoint start,
    contracts::PixelPoint point,
    const contracts::PixelRect& bounds,
    std::optional<double> aspectRatio = std::nullopt,
    bool symmetric = false) noexcept;

[[nodiscard]] contracts::PixelRect computeWheelResizeRect(
    const contracts::PixelRect& rect, int delta, const contracts::PixelRect& bounds) noexcept;

[[nodiscard]] contracts::PixelRect computeNudgeRect(
    const contracts::PixelRect& rect,
    int32_t dx,
    int32_t dy,
    SelectionNudgeMode mode,
    const contracts::PixelRect& bounds) noexcept;

[[nodiscard]] std::optional<std::pair<contracts::PixelRect, SelectionHandle>> computeOutsideExpandTarget(
    const contracts::PixelRect& rect,
    contracts::PixelPoint point,
    const contracts::PixelRect& bounds) noexcept;

class HoverTransitionController final : public QObject {
    Q_OBJECT

public:
    explicit HoverTransitionController(QObject* parent = nullptr);

    [[nodiscard]] bool isRunning() const noexcept { return running_; }
    [[nodiscard]] std::optional<QRectF> visualRect() const noexcept { return current_; }
    [[nodiscard]] std::optional<contracts::PixelRect> pixelRect() const noexcept;

    void setTarget(const contracts::PixelRect& rect, bool animate = true);
    void stop(bool clear = false);
    [[nodiscard]] std::optional<contracts::PixelRect> freeze();

signals:
    void changed();

private:
    void advance();

    static constexpr double kDurationSec = 0.120;
    std::optional<QRectF> current_;
    std::optional<QRectF> target_;
    std::optional<QRectF> origin_;
    QElapsedTimer clock_;
    QTimer* timer_ = nullptr;
    double segmentPhase_ = 0.0;
    bool running_ = false;
};

}  // namespace swooframe::ui
