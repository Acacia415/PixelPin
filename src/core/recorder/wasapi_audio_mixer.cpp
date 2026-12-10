#include "wasapi_audio_mixer.hpp"
#include "mf_support.hpp"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <array>

namespace pixelpin::core::recorder {
namespace {

struct Endpoint {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    bool started = false;

    ~Endpoint() { if (started) client->Stop(); }

    void open(IMMDeviceEnumerator& devices, EDataFlow flow) {
        const bool loopback = flow == eRender;
        ComPtr<IMMDevice> device;
        if (FAILED(devices.GetDefaultAudioEndpoint(flow, eConsole, device.GetAddressOf())) ||
            FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(client.GetAddressOf())))) return;

        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = audioChannels;
        format.nSamplesPerSec = audioRate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = audioChannels * 2;
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (loopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        started = SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, ticksPerSecond / 4, 0, &format, nullptr)) &&
                  SUCCEEDED(client->GetService(IID_PPV_ARGS(capture.GetAddressOf()))) && SUCCEEDED(client->Start());
        if (!started) capture.Reset();
    }

    void poll(TimedPcm* pcm, Tick origin, Tick recordingStart, Tick recordingEnd) {
        if (!capture) return;
        UINT32 pending = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&pending)) && pending) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 timestamp = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, &timestamp)) || !frames) break;
            const bool usable = pcm && data && !(flags & AUDCLNT_BUFFERFLAGS_SILENT);
            try {
                if (usable) {
                    const Tick end = clockTicks();
                    const Tick time = flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR ? end - audioTicks(frames) :
                                      static_cast<Tick>(timestamp);
                    pcm->add({reinterpret_cast<const int16_t*>(data), std::size_t(frames) * audioChannels},
                             audioFrames(time - origin), audioFrames(recordingStart), audioFrames(recordingEnd));
                }
            } catch (...) {
                capture->ReleaseBuffer(frames);
                throw;
            }
            if (FAILED(capture->ReleaseBuffer(frames))) break;
        }
    }
};

}  // namespace

void TimedPcm::add(std::span<const int16_t> pcm, int64_t startFrame, int64_t first, int64_t last) {
    const auto begin = std::max({startFrame, first, writtenFrames_});
    const auto end = std::min({startFrame + static_cast<int64_t>(pcm.size() / audioChannels),
                               last, writtenFrames_ + 2 * audioRate});
    if (end <= begin) return;

    const auto offset = static_cast<std::size_t>(begin - writtenFrames_) * audioChannels;
    const auto count = static_cast<std::size_t>(end - begin) * audioChannels;
    const auto source = static_cast<std::size_t>(begin - startFrame) * audioChannels;
    if (mixed_.size() < offset + count) mixed_.resize(offset + count);
    for (std::size_t i = 0; i < count; ++i) mixed_[offset + i] += pcm[source + i];
}

void TimedPcm::trim(Tick end) {
    const auto remaining = static_cast<std::size_t>(std::max<int64_t>(0, audioFrames(end) - writtenFrames_)) * audioChannels;
    if (remaining < mixed_.size()) mixed_.resize(remaining);
}

void TimedPcm::writeUntil(Tick end, Encoder& encoder) {
    std::array<int16_t, 1024 * audioChannels> block{};
    const auto last = audioFrames(end);
    while (writtenFrames_ < last) {
        const auto frames = std::min<int64_t>(block.size() / audioChannels, last - writtenFrames_);
        const auto samples = static_cast<std::size_t>(frames) * audioChannels;
        const auto present = std::min(samples, mixed_.size());
        for (std::size_t i = 0; i < present; ++i) {
            block[i] = static_cast<int16_t>(std::clamp(mixed_.front(), -32768, 32767));
            mixed_.pop_front();
        }
        std::fill(block.begin() + present, block.begin() + samples, 0);
        encoder.audio(std::span(block).first(samples), writtenFrames_);
        writtenFrames_ += frames;
    }
}

class WasapiMixer::Endpoints {
public:
    Endpoint loopback;
    Endpoint microphone;
};

WasapiMixer::WasapiMixer(bool speakers, bool microphone) {
    if (!speakers && !microphone) return;
    endpoints_ = std::make_unique<Endpoints>();
    ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(devices.GetAddressOf()))))
        return;
    if (speakers) endpoints_->loopback.open(*devices.Get(), eRender);
    if (microphone) endpoints_->microphone.open(*devices.Get(), eCapture);
}

WasapiMixer::~WasapiMixer() = default;

bool WasapiMixer::available() const {
    return endpoints_ && (endpoints_->loopback.started || endpoints_->microphone.started);
}

void WasapiMixer::collect(Tick wallStart, Tick recordingStart, Tick recordingEnd) {
    if (!available()) return;
    const auto offset = wallStart - recordingStart;
    // Retain the end of the packet until the encoder reaches that section of the timeline.
    endpoints_->loopback.poll(&pcm_, offset, recordingStart, recordingEnd);
    endpoints_->microphone.poll(&pcm_, offset, recordingStart, recordingEnd);
}

void WasapiMixer::discard() {
    if (!available()) return;
    endpoints_->loopback.poll(nullptr, 0, 0, 0);
    endpoints_->microphone.poll(nullptr, 0, 0, 0);
}

}  // namespace pixelpin::core::recorder
