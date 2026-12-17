#pragma once

#include <deque>

#include "recorder_internal.hpp"

struct IAudioCaptureClient;

namespace swooframe::core::recorder {

class TimedPcm {
public:
    void add(std::span<const int16_t> pcm, int64_t startFrame, int64_t first, int64_t last);
    void trim(Tick end);
    void writeUntil(Tick end, Encoder& encoder);

private:
    std::deque<int32_t> mixed_;
    int64_t writtenFrames_ = 0;
};

std::vector<RecordingAudioDevice> listAudioDevices(RecordingAudioSource source);
bool drainAudioPackets(IAudioCaptureClient& capture, TimedPcm* pcm, Tick wallStart, Tick recordingStart);

class WasapiMixer {
public:
    WasapiMixer(bool speakers, bool microphone, const std::u16string& systemDevice = {},
                const std::u16string& microphoneDevice = {});
    ~WasapiMixer();
    bool available() const { return withAudio_; }
    uint8_t unavailableAudio() const { return unavailable_; }
    void collect(Tick wallStart, Tick recordingStart) { poll(&pcm_, wallStart, recordingStart); }
    void discard() { poll(nullptr, 0, 0); }
    void trim(Tick end) { pcm_.trim(end); }
    void writeUntil(Tick end, Encoder& encoder) { if (available()) pcm_.writeUntil(end, encoder); }

private:
    void poll(TimedPcm* pcm, Tick wallStart, Tick recordingStart);
    bool withAudio_ = false;
    uint8_t unavailable_ = 0;
    class Endpoints;
    std::unique_ptr<Endpoints> endpoints_;
    TimedPcm pcm_;
};

}  // namespace swooframe::core::recorder
