#include "ui/workflows/longshot_frame_worker.hpp"

#include <algorithm>
#include <utility>

#include "swooframe/fakes/fake_longshot_stitcher.hpp"

namespace swooframe::ui {

LongShotFrameWorker::LongShotFrameWorker(contracts::ILongShotStitcher* stitcher)
    : fallback_(stitcher ? nullptr : std::make_unique<fakes::FakeLongShotStitcher>()),
      stitcher_(stitcher ? stitcher : fallback_.get()) {
    pool_.setMaxThreadCount(1);
}

LongShotFrameWorker::~LongShotFrameWorker() {
    discard();
}

void LongShotFrameWorker::discard() {
    ++generation_;
    stop_.request_stop();
    pending_ = {};
    pool_.waitForDone();
    busy_ = false;
    stop_ = std::stop_source{};
}

void LongShotFrameWorker::start(const contracts::LongShotConfig& config) {
    discard();
    stitcher_->startSession(config);
}

void LongShotFrameWorker::cancel() {
    discard();
    stitcher_->reset();
}

void LongShotFrameWorker::setAutoCrop(bool enabled) {
    stitcher_->setAutoCropOnReverse(enabled);
}

contracts::StitchUpdate LongShotFrameWorker::push(const contracts::ImageBuffer& frame, bool manual) {
    if (frame.empty()) return {};
    return manual ? stitcher_->captureManualFrame(frame) : stitcher_->pushAutoFrame(frame);
}

contracts::StitchUpdate LongShotFrameWorker::sample(bool manual, UpdateReceiver receive) {
    return submit([this, manual](std::stop_token stop) {
        const auto frame = supplier_ ? supplier_() : contracts::ImageBuffer{};
        if (frame.empty() || stop.stop_requested()) return contracts::StitchUpdate{};
        return manual && !asynchronous_ ? stitcher_->captureManualFrame(frame) : stitcher_->pushAutoFrame(frame, stop);
    }, std::move(receive), manual);
}

contracts::StitchUpdate LongShotFrameWorker::undo(UpdateReceiver receive) {
    return submit([this](std::stop_token stop) {
        return stop.stop_requested() ? contracts::StitchUpdate{} : stitcher_->undoLastFrame();
    }, std::move(receive), true);
}

contracts::StitchUpdate LongShotFrameWorker::submit(Task task, UpdateReceiver receive, bool explicitRequest) {
    if (!asynchronous_) {
        auto update = task(stop_.get_token());
        receive(update);
        return update;
    }
    if (busy_) {
        if (explicitRequest) {
            pending_ = [this, task = std::move(task), receive = std::move(receive)]() mutable {
                submit(std::move(task), std::move(receive), true);
            };
        }
        return {};
    }

    busy_ = true;
    pool_.start([this, generation = generation_, stop = stop_.get_token(),
                 task = std::move(task), receive = std::move(receive)]() {
        auto update = task(stop);
        QMetaObject::invokeMethod(this,
            [this, generation, receive, update = std::move(update)]() mutable {
                if (generation != generation_) return;
                busy_ = false;
                auto next = std::exchange(pending_, {});
                receive(update);
                if (next && generation == generation_) next();
            }, Qt::QueuedConnection);
    });
    return {};
}

void LongShotFrameWorker::finish(bool horizontal, int cropStart, int cropEnd, ImageReceiver receive) {
    auto render = [this, horizontal, cropStart, cropEnd]() {
        auto image = stitcher_->finishSession();
        if (image.empty() || (!cropStart && !cropEnd)) return image;
        const int length = horizontal ? image.width() : image.height();
        const int limit = std::max(0, length / 2 - 1);
        const int first = std::clamp(cropStart, 0, limit);
        const int last = std::clamp(cropEnd, 0, limit);
        return image.crop(horizontal ? contracts::PixelRect{first, 0, length - first - last, image.height()}
                                     : contracts::PixelRect{0, first, image.width(), length - first - last});
    };
    if (!asynchronous_) {
        receive(render());
        return;
    }
    pending_ = {};
    busy_ = true;
    const auto generation = ++generation_;
    stop_.request_stop();
    pool_.start([this, generation, render = std::move(render), receive = std::move(receive)]() {
        auto output = render();
        QMetaObject::invokeMethod(this, [this, generation, receive, output = std::move(output)]() mutable {
            if (generation != generation_) return;
            busy_ = false;
            stop_ = std::stop_source{};
            receive(std::move(output));
        }, Qt::QueuedConnection);
    });
}

}  // namespace swooframe::ui
