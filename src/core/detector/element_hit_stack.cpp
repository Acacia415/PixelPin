#include "detector_internal.hpp"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "pixelpin/contracts/core_factories.hpp"

namespace pixelpin::core::detector {

ElementHitStack makeHitStack(const ElementHit& window, std::span<const ElementHit> children, PixelPoint point) {
    if (!window.bounds.contains(point)) return {};
    ElementHitStack stack{{window}};
    // Clip each child by its accepted parent. Controls sharing a rectangle form one selection level.
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        const auto clipped = stack.hierarchy.back().bounds.intersection(it->bounds);
        if (!clipped || !clipped->contains(point) || *clipped == stack.hierarchy.back().bounds) continue;
        auto hit = *it;
        hit.bounds = *clipped;
        hit.nativeWindowId = window.nativeWindowId;
        hit.depth = static_cast<int32_t>(stack.hierarchy.size());
        stack.hierarchy.push_back(std::move(hit));
    }
    std::reverse(stack.hierarchy.begin(), stack.hierarchy.end());
    return stack;
}

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Request {
    uint64_t generation;
    Window window;
    PixelPoint point;
    ElementHitStack result;
    bool done = false;
    bool obsolete = false;
};

class ElementDetector final : public IElementDetector {
public:
    void warmUpSnapshot(ElementDetectionLevel level) override {
        std::scoped_lock lock(mutex_);
        invalidate();
        if (level == ElementDetectionLevel::Disabled) return;
        windows_ = listWindows();
        hasSnapshot_ = true;
        if (level == ElementDetectionLevel::UiAutomationSubControls) startWorker();
    }

    void clearSnapshot() override {
        const std::scoped_lock lock(mutex_);
        invalidate();
    }

    ElementHitStack probeAt(PixelPoint point, ElementDetectionLevel level, std::stop_token stop) const override {
        if (level == ElementDetectionLevel::Disabled || stop.stop_requested()) return {};
        std::unique_lock lock(mutex_);
        if (!hasSnapshot_) {
            windows_ = listWindows();
            hasSnapshot_ = true;
        }
        const auto candidate = std::find_if(windows_.begin(), windows_.end(), [&](const Window& window) {
            return window.hit.bounds.contains(point) && windowExists(window);
        });
        if (candidate == windows_.end() || stop.stop_requested()) return {};
        const Window window = *candidate;
        const ElementHitStack fallback{{window.hit}};
        if (level == ElementDetectionLevel::TopLevelWindowsOnly) return fallback;

        const auto id = window.hit.nativeWindowId;
        const auto now = Clock::now();
        if (cacheId_ == id && now < cacheExpiry_) {
            if (cacheSlow_ || point == cachePoint_) return cache_;
            if (cache_.hierarchy.size() > 1 && cache_.active()->bounds.contains(point)) return cache_;
        }
        startWorker();
        auto request = active_;
        if (!request || request->generation != generation_ || request->window.hit.nativeWindowId != id ||
            request->point != point) {
            if (pending_ && pending_->generation == generation_ && pending_->point == point &&
                pending_->window.hit.nativeWindowId == id) {
                request = pending_;
            } else {
                if (pending_) pending_->obsolete = true;
                request = std::make_shared<Request>(Request{generation_, window, point, {}});
                pending_ = request;
                signal_.notify_all();
            }
        }
        signal_.wait_until(lock, stop, now + 45ms, [&] {
            return request->done || request->obsolete || request->generation != generation_;
        });
        if (stop.stop_requested() || request->generation != generation_) return {};
        return request->done ? request->result : fallback;
    }

private:
    void invalidate() {
        ++generation_;
        pending_.reset();
        windows_.clear();
        hasSnapshot_ = false;
        cache_ = {};
        cacheId_ = 0;
        signal_.notify_all();
    }

    void startWorker() const {
        if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { work(stop); });
    }

    void work(std::stop_token stop) const {
        AutomationTree tree;
        while (!stop.stop_requested()) {
            std::unique_lock lock(mutex_);
            if (!signal_.wait(lock, stop, [&] { return pending_ != nullptr; })) break;
            auto request = std::move(pending_);
            active_ = request;
            lock.unlock();
            const auto started = Clock::now();
            const auto children = tree.probe(request->window, request->point, stop);
            const auto finished = Clock::now();
            auto stack = makeHitStack(request->window.hit, children, request->point);
            lock.lock();
            active_.reset();
            if (request->generation == generation_ && !stop.stop_requested()) {
                request->result = stack;
                request->done = true;
                cacheSlow_ = stack.hierarchy.size() <= 1 && finished - started > 120ms;
                cacheId_ = request->window.hit.nativeWindowId;
                cachePoint_ = request->point;
                cacheExpiry_ = finished + (cacheSlow_ ? 1000ms : 250ms);
                cache_ = std::move(stack);
            }
            signal_.notify_all();
        }
    }

    mutable std::mutex mutex_;
    mutable std::condition_variable_any signal_;
    uint64_t generation_ = 0;
    mutable bool hasSnapshot_ = false;
    mutable std::vector<Window> windows_;
    mutable std::shared_ptr<Request> pending_, active_;
    mutable ElementHitStack cache_;
    mutable uint64_t cacheId_ = 0;
    mutable PixelPoint cachePoint_{};
    mutable bool cacheSlow_ = false;
    mutable Clock::time_point cacheExpiry_{};
    mutable std::jthread worker_;  // Joined before its queue, condition variable, and snapshot are destroyed.
};

}  // namespace
}  // namespace pixelpin::core::detector

namespace pixelpin::core {

std::unique_ptr<contracts::IElementDetector> createElementDetector() {
    return std::make_unique<detector::ElementDetector>();
}

}  // namespace pixelpin::core
