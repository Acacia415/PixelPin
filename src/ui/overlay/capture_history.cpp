#include "capture_history.hpp"

#include <algorithm>

#include "overlay_screen_widget.hpp"

namespace swooframe::ui {
namespace {

using namespace contracts;

std::optional<PixelRect> toDesktop(PixelRect relative, PixelRect desktop) {
    const int64_t x = int64_t(relative.x) + desktop.x;
    const int64_t y = int64_t(relative.y) + desktop.y;
    if (!relative.isValid() || x < INT32_MIN || y < INT32_MIN ||
        x + relative.width > INT32_MAX || y + relative.height > INT32_MAX) return {};
    return PixelRect{int32_t(x), int32_t(y), relative.width, relative.height};
}

std::size_t bestScreen(const std::vector<ScreenFrame>& frames, PixelRect rect) {
    std::size_t best = 0;
    int64_t bestArea = -1;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto frame = frames[i].display.physical;
        if (frame == rect) return i;
        const auto overlap = frame.intersection(rect);
        const auto area = overlap ? int64_t(overlap->width) * overlap->height : 0;
        if (area > bestArea) {
            best = i;
            bestArea = area;
        }
    }
    return best;
}

}  // namespace

void CaptureSession::bindArchiveStore(contracts::IPinArchiveStore* store) {
    history_ = store ? std::make_unique<CaptureHistory>() : nullptr;
    if (history_) history_->store = store;
}

void CaptureSession::loadCaptureHistory() {
    if (settings_.capture_history_areas_limit <= 0) lastSelection_.reset();
    if (!history_) return;
    auto& state = *history_;
    state.areas.clear();
    state.areaCursor = 0;
    state.imageCursor = 0;
    state.replacedScreen.reset();
    state.liveImage = {};
    const int limit = settings_.capture_history_areas_limit;
    if (limit > 0) {
        const auto entries = state.store->recentCaptureAreas();
        const auto count = std::min(entries.size(), std::size_t(limit));
        for (auto it = entries.end() - count; it != entries.end(); ++it) {
            if (const auto area = it->intersection(snapshot_.virtualBounds)) state.areas.push_back(*area);
        }
        if (!state.areas.empty()) lastSelection_ = state.areas.back();
        else if (lastSelection_) {
            lastSelection_ = lastSelection_->intersection(snapshot_.virtualBounds);
            if (lastSelection_) state.areas.push_back(*lastSelection_);
        }
    }
    state.screenshots = state.store->listScreenshots(settings_.capture_history_screenshots_limit);
}

bool CaptureSession::hasCaptureAreaHistory() const noexcept {
    return settings_.capture_history_areas_limit > 0 &&
           (lastSelection_.has_value() || (history_ && !history_->areas.empty()));
}

void CaptureSession::recordCaptureHistory(contracts::PixelRect selection) const {
    if (!history_ || snapshot_.frames.empty()) return;
    const auto& state = *history_;
    const auto settings = settingsStore_ ? settingsStore_->current() : settings_;
    state.store->recordCaptureArea(selection, settings.capture_history_areas_limit);
    if (settings.capture_history_screenshots_limit <= 0) return;
    const auto screen = bestScreen(snapshot_.frames, selection);
    const auto& frame = snapshot_.frames[screen];
    const auto& live = state.replacedScreen == screen ? state.liveImage : frame.image;
    const auto desktop = snapshot_.virtualBounds;
    state.store->recordScreenshot(live, frame.display.physical, selection, {desktop.x, desktop.y},
                                  settings.capture_history_screenshots_limit);
}

void CaptureSession::applyHistorySelection(const contracts::PixelRect& target) {
    lockedAspectRatio_.reset();
    polygonClip_ = {};
    polygonVertices_.clear();
    hoverRawRect_.reset();
    hoverStack_ = {};
    clickCandidate_.reset();
    hoverClickPending_ = false;
    hoverTransition_.stop(true);
    if (selection_ == target) {
        refreshAllOverlays(true);
    } else {
        setSelection(target);
    }
}

bool CaptureSession::stepHistoryArea(int direction) {
    if (!history_ || !active_ || dragging_ || isModalOpen() || canvasBridge_.hasInlineTextEditor()
        || canvasBridge_.isAnnotationDragging()) return false;
    auto& state = *history_;
    const int count = int(state.areas.size());
    const int cursor = std::clamp(state.areaCursor + direction, -count, 0);
    if (cursor == state.areaCursor) return false;
    state.areaCursor = cursor;
    if (cursor == 0) return false;
    applyHistorySelection(state.areas[count + cursor]);
    return true;
}

bool CaptureSession::stepHistoryImage(int direction) {
    if (!history_ || !active_ || dragging_ || isModalOpen() || canvasBridge_.hasInlineTextEditor()
        || canvasBridge_.isAnnotationDragging() || windows_.empty()) return false;
    auto& state = *history_;
    const int count = int(state.screenshots.size());
    const int cursor = state.imageCursor + direction;
    if (cursor > 0 || cursor < -count) return false;
    const auto desktop = snapshot_.virtualBounds;
    auto& frames = snapshot_.frames;
    ImageBuffer restored;
    std::size_t screen = 0;
    PixelRect selection;
    if (cursor < 0) {
        const auto& entry = state.screenshots[count + cursor];
        const auto historicalFrame = toDesktop(entry.frameBounds, desktop);
        if (!historicalFrame) return false;
        screen = bestScreen(frames, *historicalFrame);
        restored = state.store->readScreenshotFrame(entry);
        if (restored.empty()) return false;
        const auto target = frames[screen].display.physical;
        if (restored.width() != target.width || restored.height() != target.height) {
            const QImage view(restored.data(), restored.width(), restored.height(), restored.stride(), QImage::Format_RGBA8888);
            const auto resized = view.scaled(target.width, target.height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            restored = ImageBuffer::fromRaw(resized.constBits(), resized.width(), resized.height(), resized.bytesPerLine());
            if (restored.empty()) return false;
        }
        const auto physical = toDesktop(entry.selection, desktop);
        const PixelRect fallback{desktop.x, desktop.y, std::min(entry.selection.width, desktop.width),
                                std::min(entry.selection.height, desktop.height)};
        selection = physical ? physical->intersection(desktop).value_or(fallback) : fallback;
    }

    if (state.replacedScreen) {
        const auto previousScreen = *state.replacedScreen;
        frames[previousScreen].image = std::move(state.liveImage);
        if (cursor == 0 || previousScreen != screen) windows_[previousScreen]->updateFrame(frames[previousScreen]);
        state.replacedScreen.reset();
    }
    if (cursor < 0) {
        state.replacedScreen = screen;
        state.liveImage = std::move(frames[screen].image);
        frames[screen].image = std::move(restored);
        windows_[screen]->updateFrame(frames[screen]);
    }
    state.imageCursor = cursor;
    cachedCleanRect_.reset();
    translateLayer_.clear();
    if (cursor < 0) applyHistorySelection(selection);
    else refreshAllOverlays(true);
    return true;
}

}  // namespace swooframe::ui
