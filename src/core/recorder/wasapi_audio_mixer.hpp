#pragma once

#include <deque>

#include "recorder_internal.hpp"

namespace pixelpin::core::recorder {

class TimedPcm {
public:
    void add(std::span<const int16_t> pcm, int64_t startFrame, int64_t first, int64_t last);
    void trim(Tick end);
    void writeUntil(Tick end, Encoder& encoder);

private:
    std::deque<int32_t> mixed_;
    int64_t writtenFrames_ = 0;
};

class WasapiMixer {
public:
    WasapiMixer(bool speakers, bool microphone);
    ~WasapiMixer();
    bool available() const;
    void collect(Tick wallStart, Tick recordingStart, Tick recordingEnd);
    void discard();
    void trim(Tick end) { pcm_.trim(end); }
    void writeUntil(Tick end, Encoder& encoder) { if (available()) pcm_.writeUntil(end, encoder); }

private:
    class Endpoints;
    std::unique_ptr<Endpoints> endpoints_;
    TimedPcm pcm_;
};

}  // namespace pixelpin::core::recorder
