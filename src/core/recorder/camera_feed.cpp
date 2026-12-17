#include "camera_feed.hpp"
#include "input_cam_compositor.hpp"
#include "mf_support.hpp"

#include <chrono>

namespace swooframe::core::recorder {

using namespace contracts;

CameraFeed::~CameraFeed() { setEnabled(false); }

void CameraFeed::setEnabled(bool enabled) {
    const std::scoped_lock lock(lifecycle_);
    if (enabled) {
        if (worker_.joinable()) return;
        publish(CameraPreviewState::Opening);
        try { worker_ = std::jthread([this](std::stop_token stop) { readFrames(stop); }); }
        catch (...) { publish(CameraPreviewState::Unavailable); }
    } else {
        if (worker_.joinable()) {
            worker_.request_stop();
            worker_.join();
        }
        publish(CameraPreviewState::Disabled);
    }
}

RecorderCameraPreview CameraFeed::latest() const {
    const std::scoped_lock lock(frames_);
    return preview_;
}

void CameraFeed::publish(CameraPreviewState state, std::shared_ptr<const ImageBuffer> image) {
    const std::scoped_lock lock(frames_);
    preview_ = {state, std::move(image)};
}

void CameraFeed::readFrames(std::stop_token stop) {
    using namespace std::chrono_literals;
    try {
        if (!qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION")) {
            const ComApartment apartment;
            const MediaFoundation media;
            MfCamera camera(true);
            qint64 previous = 0;
            const auto deadline = std::chrono::steady_clock::now() + 4s;
            while (!stop.stop_requested() && camera.isAvailable()) {
                const auto frame = camera.latest();
                if (!frame.isNull() && previous != frame.cacheKey()) {
                    previous = frame.cacheKey();
                    const auto rgba = frame.convertToFormat(QImage::Format_RGBA8888);
                    auto image = ImageBuffer::fromRaw(rgba.constBits(), rgba.width(), rgba.height(), int(rgba.bytesPerLine()));
                    publish(CameraPreviewState::Live, std::make_shared<const ImageBuffer>(std::move(image)));
                } else if (!previous && std::chrono::steady_clock::now() > deadline) {
                    break;
                }
                std::this_thread::sleep_for(25ms);
            }
        }
    } catch (...) {
        // Recording continues when camera initialization or frame delivery fails.
    }
    if (!stop.stop_requested()) publish(CameraPreviewState::Unavailable);
}

}  // namespace swooframe::core::recorder
