#pragma once

#include <functional>
#include <memory>
#include <stop_token>

#include <QObject>
#include <QThreadPool>

#include "swooframe/contracts/i_longshot_stitcher.hpp"

namespace swooframe::ui {

class LongShotFrameWorker final : public QObject {
public:
    using FrameSupplier = std::function<contracts::ImageBuffer()>;
    using UpdateReceiver = std::function<void(const contracts::StitchUpdate&)>;
    using ImageReceiver = std::function<void(contracts::ImageBuffer)>;

    explicit LongShotFrameWorker(contracts::ILongShotStitcher* stitcher);
    ~LongShotFrameWorker() override;
    void setSupplier(FrameSupplier supplier) { supplier_ = std::move(supplier); }
    void setAsynchronous(bool enabled) noexcept { asynchronous_ = enabled; }
    void start(const contracts::LongShotConfig& config);
    void setAutoCrop(bool enabled);
    void cancel();
    [[nodiscard]] bool busy() const noexcept { return busy_; }

    contracts::StitchUpdate push(const contracts::ImageBuffer& frame, bool manual);
    contracts::StitchUpdate sample(bool manual, UpdateReceiver receive);
    contracts::StitchUpdate undo(UpdateReceiver receive);
    void finish(bool horizontal, int cropStart, int cropEnd, ImageReceiver receive);

private:
    using Task = std::function<contracts::StitchUpdate(std::stop_token)>;
    contracts::StitchUpdate submit(Task task, UpdateReceiver receive, bool explicitRequest);
    void discard();

    std::unique_ptr<contracts::ILongShotStitcher> fallback_;
    contracts::ILongShotStitcher* stitcher_;
    QThreadPool pool_;
    FrameSupplier supplier_;
    std::stop_source stop_;
    std::function<void()> pending_;
    uint64_t generation_ = 0;
    bool asynchronous_ = false;
    bool busy_ = false;
};

}  // namespace swooframe::ui
