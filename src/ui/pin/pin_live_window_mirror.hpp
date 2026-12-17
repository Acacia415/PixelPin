#pragma once

#include <functional>
#include <memory>

#include <QObject>
#include <QPointer>
#include <QTimer>

#include "swooframe/contracts/image_buffer.hpp"
#include "ui/pin/pin_native_window_source.hpp"

namespace swooframe::ui {

class PinWindow;

class PinLiveWindowMirror final : public QObject {
    Q_OBJECT

public:
    using FrameSupplier = std::function<contracts::ImageBuffer()>;
    using OriginalWindowVisibilityHook = std::function<void(bool visible)>;

    explicit PinLiveWindowMirror(PinWindow* targetPin, std::unique_ptr<PinNativeWindowSource> source,
                                 QObject* parent = nullptr);
    explicit PinLiveWindowMirror(PinWindow* targetPin, FrameSupplier supplier, QObject* parent = nullptr);
    ~PinLiveWindowMirror() override;

    void setOriginalWindowHook(OriginalWindowVisibilityHook hook, bool hideOriginalWhileActive);
    bool start(int fps = 15);
    void stop();
    void setPaused(bool paused);
    bool captureTick();
    bool freezeToStaticImage();

    [[nodiscard]] bool isActive() const noexcept { return active_; }
    [[nodiscard]] bool isPaused() const noexcept { return paused_; }
    [[nodiscard]] bool isFrozenStatic() const noexcept { return frozenStatic_; }
    [[nodiscard]] int frameCount() const noexcept { return frameCount_; }
    [[nodiscard]] bool hasNativeSource() const noexcept { return bool(source_); }
    [[nodiscard]] bool usesNativeCompositor() const noexcept { return nativeReady_ && !paused_; }
    [[nodiscard]] PinSourceState sourceState() const noexcept { return sourceState_; }
    [[nodiscard]] QString sourceTitle() const;
    [[nodiscard]] QImage captureSource() const;

signals:
    void frameRefreshed(int frameCount);
    void frozenToStaticImage();

protected:
    bool eventFilter(QObject* receiver, QEvent* event) override;

private:
    bool syncNative();

    QPointer<PinWindow> pin_;
    std::unique_ptr<PinNativeWindowSource> source_;
    FrameSupplier supplier_;
    OriginalWindowVisibilityHook windowHook_;
    QTimer timer_;
    PinSourceState sourceState_ = PinSourceState::Active;
    int frameCount_ = 0;
    bool active_ = false, paused_ = false, frozenStatic_ = false;
    bool originalHidden_ = false, nativeReady_ = false;
};

}  // namespace swooframe::ui
