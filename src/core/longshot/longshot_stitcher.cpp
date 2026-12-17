#include "longshot_internal.hpp"

#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>

#include "swooframe/contracts/core_factories.hpp"

namespace swooframe::core::longshot {
namespace {

constexpr int64_t safePixelCount = 200000000;
constexpr std::size_t undoBudget = 64u * 1024 * 1024;

int chooseSeam(int middle, int usableFirst, int usableLast, int first, int last) {
    usableFirst = std::max(usableFirst, first);
    usableLast = std::min(usableLast, last);
    return usableFirst <= usableLast ? std::clamp(middle, usableFirst, usableLast) :
                                       std::clamp(middle, first, last);
}

struct TrimState {
    Edges accepted;
    Edges candidate;

    void observe(Edges observed, const GrayFrame& view) {
        const auto scale = double(view.crossPixels) / view.lanes;
        const Edges next{static_cast<int>(std::lround(observed.first * scale)),
                         static_cast<int>(std::lround(observed.last * scale))};
        const auto tolerance = std::max(2, static_cast<int>(std::lround(scale * 2)));
        const auto confirm = [tolerance](int prior, int latest, int current) {
            return prior && latest && std::abs(prior - latest) <= tolerance ? std::min(prior, latest) : current;
        };
        accepted = {confirm(candidate.first, next.first, accepted.first),
                    confirm(candidate.last, next.last, accepted.last)};
        candidate = next;
    }
};

struct Placement {
    Edge edge = Edge::Back;
    int remove = 0;
    int readFrom = 0;
    int added = 0;
    double viewport = 0;
    int expansion = 0;
    StitchStatus status = StitchStatus::RolledBackOverlap;
};

struct Analysis {
    Axis axis;
    GrayFrame previous;
    GrayFrame current;
    Match match;
};

struct UndoStep {
    Edge edge;
    int inserted;
    double viewport;
    int expansion;
    TrimState trim;
    Canvas::Segments removed;
    GrayFrame reference;
    std::size_t bytes;
};

ImageBuffer firstPreview(const ImageBuffer& image) {
    if (image.empty()) return {};
    constexpr int limit = 512;
    const auto longest = std::max(image.width(), image.height());
    if (longest <= limit) return image;
    const double scale = double(limit) / longest;
    ImageBuffer result(std::max(1, static_cast<int>(std::lround(image.width() * scale))),
                       std::max(1, static_cast<int>(std::lround(image.height() * scale))));
    for (int y = 0; y < result.height(); ++y) {
        const auto* from = image.rowPtr(static_cast<int>((2LL * y + 1) * image.height() / (2LL * result.height())));
        for (int x = 0; x < result.width(); ++x) {
            const auto column = (2LL * x + 1) * image.width() / (2LL * result.width());
            std::memcpy(result.rowPtr(y) + std::size_t(x) * 4, from + std::size_t(column) * 4, 4);
        }
    }
    return result;
}

bool validSize(const ImageBuffer& frame, const LongShotConfig& config) {
    if (frame.width() <= 0 || frame.height() <= 0 || frame.stride() < int64_t(frame.width()) * 4) return false;
    const auto& region = config.captureRegion;
    return !region.isValid() || (region.width == frame.width() && region.height == frame.height());
}

class LongShotStitcher final : public ILongShotStitcher {
public:
    void startSession(const LongShotConfig& config) override {
        const std::scoped_lock lock(mutex_);
        clear();
        config_ = config;
        started_ = true;
        SettingsData loaded;
        if (!config.autoCropOnReverse || config.direction == LongShotDirection::Auto) {
            const auto settings = createSettingsStore();
            loaded = settings->load().ok ? settings->current() : settings->defaults();
        }
        autoCrop_ = config.autoCropOnReverse.value_or(loaded.long_shot_auto_crop);
        preferred_ = config.direction == LongShotDirection::Horizontal ||
            (config.direction == LongShotDirection::Auto && loaded.long_shot_init_action == 2)
            ? Axis::Horizontal : Axis::Vertical;
    }

    StitchUpdate pushAutoFrame(const ImageBuffer& frame, std::stop_token stop) override {
        const std::scoped_lock lock(mutex_);
        return push(frame, stop);
    }

    StitchUpdate captureManualFrame(const ImageBuffer& frame) override { return pushAutoFrame(frame, {}); }

    StitchUpdate undoLastFrame() override {
        const std::scoped_lock lock(mutex_);
        if (completed_) return update(StitchStatus::Completed);
        if (undo_.empty()) return update(StitchStatus::Idle);
        auto& step = undo_.back();
        canvas_.replace(step.edge, step.inserted, step.removed);
        previous_ = std::move(step.reference);
        viewport_ = step.viewport;
        expansion_ = step.expansion;
        trim_ = step.trim;
        undoBytes_ -= step.bytes;
        undo_.pop_back();
        --frames_;
        refreshPreview();
        return update(StitchStatus::RolledBackOverlap);
    }

    ImageBuffer finishSession() override {
        const std::scoped_lock lock(mutex_);
        if (frames_ == 0) return {};
        auto image = axis_ ? canvas_.render(*axis_, trim_.accepted, false) : first_;
        completed_ = true;
        return image;
    }

    void reset() override {
        const std::scoped_lock lock(mutex_);
        clear();
    }

    void setAutoCropOnReverse(bool enabled) override { autoCrop_.store(enabled, std::memory_order_relaxed); }

private:
    void clear() {
        canvas_.clear();
        first_ = {};
        previous_ = {};
        preview_ = {};
        axis_.reset();
        undo_.clear();
        undoBytes_ = 0;
        frames_ = 0;
        expansion_ = 0;
        viewport_ = 0;
        trim_ = {};
        started_ = false;
        completed_ = false;
    }

    bool withinLimit(int64_t length, int cross) const {
        return length <= INT32_MAX &&
               (config_.maxOutputHeightPx <= 0 || length <= config_.maxOutputHeightPx) &&
               length * cross <= safePixelCount;
    }

    StitchUpdate update(StitchStatus status, int shift = 0, float confidence = 1.0f, std::string warning = {}) const {
        const auto axis = axis_.value_or(preferred_);
        const bool horizontal = axis == Axis::Horizontal;
        const int along = axis_ ? canvas_.length() : lengthOf(first_, axis);
        const int across = axis_ ? canvas_.cross() - trim_.accepted.first - trim_.accepted.last : crossOf(first_, axis);
        const int visible = horizontal ? width_ : height_;
        const double start = along > 0 ? std::clamp(viewport_ / along, 0.0, 1.0) : 0.0;
        const double finish = along > 0 ? std::clamp((viewport_ + visible) / along, start, 1.0) : 1.0;
        return {status, preview_, frames_, horizontal ? across : along, shift, confidence, std::move(warning),
                horizontal ? along : across, start, finish,
                horizontal ? LongShotDirection::Horizontal : LongShotDirection::Vertical, previewRevision_};
    }

    StitchUpdate addFirst(const ImageBuffer& frame, std::stop_token stop) {
        if (!withinLimit(lengthOf(frame, preferred_), crossOf(frame, preferred_)))
            return update(StitchStatus::ReachedLimit, 0, 1.0f, "Long screenshot reached the output limit");
        auto image = frame;
        auto preview = firstPreview(frame);
        if (stop.stop_requested()) return update(StitchStatus::Idle);
        first_ = std::move(image);
        preview_ = std::move(preview);
        ++previewRevision_;
        width_ = frame.width();
        height_ = frame.height();
        ++frames_;
        return update(StitchStatus::Appended, lengthOf(frame, preferred_));
    }

    Analysis analyze(const ImageBuffer& frame, Axis axis, std::stop_token stop) const {
        Analysis result{axis, {}, makeGray(frame, axis, stop), {}};
        if (!axis_) result.previous = makeGray(first_, axis, stop);
        result.match = matchFrames(axis_ ? previous_ : result.previous, result.current, config_, stop);
        return result;
    }

    Analysis findMotion(const ImageBuffer& frame, std::stop_token stop) const {
        if (axis_) return analyze(frame, *axis_, stop);
        auto preferred = analyze(frame, preferred_, stop);
        if (stop.stop_requested() || config_.direction != LongShotDirection::Auto) return preferred;
        const auto other = preferred_ == Axis::Vertical ? Axis::Horizontal : Axis::Vertical;
        auto alternate = analyze(frame, other, stop);
        if (preferred.match.shift && *preferred.match.shift == 0 && alternate.match.shift &&
            *alternate.match.shift != 0 && alternate.match.confidence > 0.85f) return alternate;
        if (!preferred.match.shift || (alternate.match.shift && *alternate.match.shift != 0.0 &&
                                       alternate.match.confidence > preferred.match.confidence + 0.01f)) return alternate;
        return preferred;
    }

    Placement place(double start, int frame, int total, Edges fixed) const {
        const int begin = static_cast<int>(std::lround(start));
        const auto end = int64_t(begin) + frame;
        Placement plan;
        plan.viewport = start;
        if (begin < 0) {
            const int prepend = -begin;
            const int overlap = frame - prepend;
            const int seam = chooseSeam(prepend + overlap / 2, prepend + fixed.first, frame - fixed.last, prepend, frame);
            return {Edge::Front, seam - prepend, 0, seam, start + prepend, -1, StitchStatus::Appended};
        }

        if (end > total) {
            const int overlap = total - begin;
            const int seam = chooseSeam(overlap / 2, fixed.first, overlap - fixed.last, 0, overlap);
            return {Edge::Back, overlap - seam, seam, frame - seam, start, 1, StitchStatus::Appended};
        }

        if (autoCrop_ && expansion_ == 1 && start < viewport_ && end < total) {
            const int seam = chooseSeam(frame / 2, fixed.first, frame - fixed.last, 0, frame);
            return {Edge::Back, total - begin - seam, seam, frame - seam, start, 0, StitchStatus::RolledBackOverlap};
        }
        return plan;
    }

    void remember(const Placement& plan, Canvas::Segments removed, GrayFrame& prior) {
        std::size_t bytes = prior.samples.size();
        for (const auto& strip : removed) bytes += strip.pixels.byteCount();
        undo_.push_back({plan.edge, plan.added, viewport_, expansion_, trim_, std::move(removed), {}, bytes});
        undo_.back().reference = std::move(prior);
        undoBytes_ += bytes;
        while (undo_.size() > 20 || (undo_.size() > 1 && undoBytes_ > undoBudget)) {
            undoBytes_ -= undo_.front().bytes;
            undo_.pop_front();
        }
    }

    void refreshPreview() {
        preview_ = canvas_.render(*axis_, trim_.accepted, true);
        ++previewRevision_;
    }

    StitchUpdate push(const ImageBuffer& frame, std::stop_token stop) {
        if (stop.stop_requested() || !started_) return update(StitchStatus::Idle);
        if (completed_) return update(StitchStatus::Completed);
        if (frame.empty()) return update(StitchStatus::Idle);
        if (!validSize(frame, config_) || (frames_ && (frame.width() != width_ || frame.height() != height_)))
            return update(StitchStatus::OverlapMismatchWarning, 0, 0.0f, "Capture size changed. Return to the last matching viewport");
        if (!frames_) return addFirst(frame, stop);

        auto analysis = findMotion(frame, stop);
        if (stop.stop_requested()) return update(StitchStatus::Idle);
        const auto& match = analysis.match;
        if (!match.shift)
            return update(StitchStatus::OverlapMismatchWarning, 0, match.confidence, "Could not align this frame. Return to the last matching viewport");
        if (*match.shift == 0.0) return update(StitchStatus::DuplicateIgnored, 0, match.confidence);

        const auto direction = analysis.axis;
        const int length = lengthOf(frame, direction);
        const int cross = crossOf(frame, direction);
        const int total = axis_ ? canvas_.length() : length;
        const auto start = viewport_ + *match.shift;
        const auto begin = std::llround(start);
        if (begin < INT32_MIN || begin > INT32_MAX || !withinLimit(std::max<int64_t>(total, begin + length) -
            std::min<int64_t>(0, begin), cross))
            return update(StitchStatus::ReachedLimit, 0, match.confidence, "Long screenshot reached the output limit");
        const auto plan = place(start, length, total, match.regions.along);

        Canvas base;
        auto& target = axis_ ? canvas_ : base;
        if (!axis_) {
            auto first = Canvas::segment(extractRows(first_, direction, 0, length, 0.0, stop));
            if (stop.stop_requested()) return update(StitchStatus::Idle);
            base.replace(Edge::Back, 0, first);
        }
        auto patch = Canvas::segment(extractRows(frame, direction, plan.readFrom, plan.added, begin - start, stop));
        auto removed = Canvas::segment(target.copyEdge(plan.edge, plan.remove));
        if (stop.stop_requested()) return update(StitchStatus::Idle);

        remember(plan, std::move(removed), axis_ ? previous_ : analysis.previous);
        target.replace(plan.edge, plan.remove, patch);
        if (!axis_) {
            canvas_ = std::move(base);
            axis_ = direction;
            first_ = {};
        }
        const auto oldTrim = trim_.accepted;
        trim_.observe(match.regions.cross, analysis.current);
        previous_ = std::move(analysis.current);
        viewport_ = plan.viewport;
        if (plan.expansion) expansion_ = plan.expansion;
        ++frames_;
        if (plan.remove || plan.added || oldTrim.first != trim_.accepted.first || oldTrim.last != trim_.accepted.last)
            refreshPreview();
        return update(plan.status, static_cast<int>(std::lround(*match.shift)), match.confidence);
    }

    std::mutex mutex_;
    LongShotConfig config_;
    bool started_ = false;
    bool completed_ = false;
    std::atomic_bool autoCrop_ = false;
    uint64_t previewRevision_ = 0;
    Axis preferred_ = Axis::Vertical;
    std::optional<Axis> axis_;
    int width_ = 0, height_ = 0, frames_ = 0;
    int expansion_ = 0;
    double viewport_ = 0;
    TrimState trim_;
    ImageBuffer first_;
    GrayFrame previous_;
    Canvas canvas_;
    ImageBuffer preview_;
    std::deque<UndoStep> undo_;
    std::size_t undoBytes_ = 0;
};

}  // namespace
}  // namespace swooframe::core::longshot

namespace swooframe::core {
std::unique_ptr<contracts::ILongShotStitcher> createLongShotStitcher() {
    return std::make_unique<longshot::LongShotStitcher>();
}
}  // namespace swooframe::core
