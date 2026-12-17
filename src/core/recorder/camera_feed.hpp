#pragma once

#include <mutex>
#include <thread>

#include "swooframe/contracts/i_screen_recorder.hpp"

namespace swooframe::core::recorder {

class CameraFeed final {
public:
    ~CameraFeed();
    void setEnabled(bool enabled);
    [[nodiscard]] contracts::RecorderCameraPreview latest() const;

private:
    void readFrames(std::stop_token stop);
    void publish(contracts::CameraPreviewState state, std::shared_ptr<const contracts::ImageBuffer> image = {});

    std::mutex lifecycle_;
    mutable std::mutex frames_;
    contracts::RecorderCameraPreview preview_;
    std::jthread worker_;
};

}  // namespace swooframe::core::recorder
