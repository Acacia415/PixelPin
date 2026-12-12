#include "ui/overlay/capture_session.hpp"

#include <QGuiApplication>

namespace pixelpin::ui {

std::optional<contracts::PixelRect> CaptureSession::displaySelection() const {
    return selection_ ? selection_ : hoverTransition_.pixelRect();
}

QRectF CaptureSession::displaySelectionFrame() const {
    if (const auto visual = hoverTransition_.visualRect()) return *visual;
    if (!selection_) return {};
    return {qreal(selection_->x), qreal(selection_->y), qreal(selection_->width), qreal(selection_->height)};
}

double CaptureSession::selectionFrameDpr(const QRectF& frame, double fallback) const noexcept {
    const auto center = frame.center();
    for (const auto& display : displayList_) {
        const auto& bounds = display.physical;
        if (center.x() >= bounds.x && center.x() < bounds.right() &&
            center.y() >= bounds.y && center.y() < bounds.bottom()) return display.dpr;
    }
    return fallback;
}

bool CaptureSession::confirmHoverSelection() {
    selection_ = hoverTransition_.freeze();
    if (!selection_) return false;
    hoverRawRect_.reset();
    hoverClickPending_ = false;
    return true;
}

void CaptureSession::probeHoverElement(contracts::PixelPoint point) {
    if (!detector_ || selection_ || dragging_) return;
    const auto level = (settings_.element_detection >= 2)
        ? contracts::ElementDetectionLevel::UiAutomationSubControls
        : contracts::ElementDetectionLevel::TopLevelWindowsOnly;
    hoverStack_ = detector_->probeAt(point, level);
    updateHoverFrame();
}

void CaptureSession::updateHoverFrame() {
    if (const auto* hit = hoverStack_.active()) {
        const int32_t pad = settings_.capture_detection_padding;
        const contracts::PixelRect padded{
            hit->bounds.x - pad, hit->bounds.y - pad,
            hit->bounds.width + 2 * pad, hit->bounds.height + 2 * pad};
        if (const auto clipped = padded.intersection(snapshot_.virtualBounds)) {
            hoverRawRect_ = hit->bounds;
            const bool animate = settings_.capture_switch_animation &&
                QGuiApplication::platformName() != QStringLiteral("offscreen");
            hoverTransition_.setTarget(*clipped, animate);
            return;
        }
    }
    hoverRawRect_.reset();
    hoverTransition_.stop(true);
}

}  // namespace pixelpin::ui
