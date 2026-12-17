#pragma once

#include <array>
#include <deque>

#include <QImage>
#include <QPointF>

#include "recorder_internal.hpp"

namespace swooframe::core::recorder {

struct KeyPress {
    QString label;
    bool plain = false;
};

struct OverlayInput {
    std::optional<PixelPoint> cursor;
    unsigned buttons = 0;
    std::vector<KeyPress> keys;
};

class InputPoller {
public:
    OverlayInput poll(bool keys, bool mouse);

private:
    std::array<bool, 256> down_{};
};

class InputCamCompositor {
public:
    InputCamCompositor(RecordConfig config, OverlaySettings settings);
    void observe(const OverlayInput& input, Tick now, bool acceptPresses = true);
    void paint(ImageBuffer& frame, const QImage& camera, Tick now);
    void setVisuals(const RecordingVisuals& visuals);

private:
    struct Bubble { QString label; Tick last; bool plain; };
    struct Ripple { QPointF point; Tick start; int button; };
    RecordConfig config_;
    OverlaySettings settings_;
    std::deque<Bubble> bubbles_;
    std::deque<Ripple> ripples_;
    std::optional<QPointF> cursor_;
    std::optional<QPointF> smooth_;
    unsigned buttons_ = 0;
};

class MfCamera {
public:
    explicit MfCamera(bool enabled);
    ~MfCamera();
    QImage latest();
    [[nodiscard]] bool isAvailable() const;

private:
    class Reader;
    std::unique_ptr<Reader> reader_;
};

}  // namespace swooframe::core::recorder
