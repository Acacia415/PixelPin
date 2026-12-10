#pragma once

#include <functional>

#include <QObject>
#include <QPointer>
#include <QTimer>

#include "pixelpin/contracts/geometry.hpp"
#include "pixelpin/contracts/i_capture_backend.hpp"
#include "pixelpin/contracts/image_buffer.hpp"

namespace pixelpin::ui {

class PinWindow;

class PinLiveWindowMirror final : public QObject {
    Q_OBJECT

public:
    using FrameSupplier = std::function<contracts::ImageBuffer()>;
    using OriginalWindowVisibilityHook = std::function<void(bool visible)>;

    explicit PinLiveWindowMirror(
        PinWindow* targetPin,
        contracts::ICaptureBackend* captureBackend,
        const contracts::PixelRect& sourceRegion,
        QObject* parent = nullptr);

    explicit PinLiveWindowMirror(
        PinWindow* targetPin,
        FrameSupplier customSupplier,
        QObject* parent = nullptr);

    ~PinLiveWindowMirror() override;

    void setOriginalWindowHook(OriginalWindowVisibilityHook hook, bool hideOriginalWhileActive);
    void setSourceRegion(const contracts::PixelRect& region) noexcept { sourceRegion_ = region; }
    [[nodiscard]] const contracts::PixelRect& sourceRegion() const noexcept { return sourceRegion_; }

    bool start(int fps = 15);
    void stop();
    void setPaused(bool paused);
    bool captureTick();
    bool freezeToStaticImage();

    [[nodiscard]] bool isActive() const noexcept { return active_; }
    [[nodiscard]] bool isPaused() const noexcept { return paused_; }
    [[nodiscard]] bool isFrozenStatic() const noexcept { return frozenStatic_; }
    [[nodiscard]] int frameCount() const noexcept { return frameCount_; }

signals:
    void frameRefreshed(int frameCount);
    void frozenToStaticImage();

private:
    void restoreOriginalWindowIfHidden();

    QPointer<PinWindow> pin_;
    contracts::ICaptureBackend* captureBackend_ = nullptr;
    contracts::PixelRect sourceRegion_{};
    FrameSupplier customSupplier_;
    OriginalWindowVisibilityHook windowHook_;
    QTimer timer_;
    int fps_ = 15;
    int frameCount_ = 0;
    bool active_ = false;
    bool paused_ = false;
    bool frozenStatic_ = false;
    bool originalHidden_ = false;
};

}  // namespace pixelpin::ui
