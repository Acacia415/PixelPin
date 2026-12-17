#include "wasapi_audio_mixer.hpp"
#include "mf_support.hpp"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <array>

#include <QScopeGuard>

#include <functiondiscoverykeys_devpkey.h>

namespace swooframe::core::recorder {
namespace {

struct Endpoint {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    ~Endpoint() { if (capture) client->Stop(); }

    void open(IMMDeviceEnumerator& devices, EDataFlow flow, const std::u16string& id) {
        const bool loopback = flow == eRender;
        ComPtr<IMMDevice> device;
        const HRESULT selected = id.empty() ? devices.GetDefaultAudioEndpoint(flow, eMultimedia, device.GetAddressOf())
            : devices.GetDevice(QString::fromStdU16String(id).toStdWString().c_str(), device.GetAddressOf());
        if (FAILED(selected) ||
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
        const bool started = SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, ticksPerSecond / 10, 0, &format, nullptr)) &&
                             SUCCEEDED(client->GetService(IID_PPV_ARGS(capture.GetAddressOf()))) && SUCCEEDED(client->Start());
        if (!started) capture.Reset();
    }
};

}  // namespace

bool drainAudioPackets(IAudioCaptureClient& capture, TimedPcm* pcm, Tick wallStart, Tick recordingStart) {
    const auto first = audioFrames(recordingStart);
    for (int i = 0; i < 64; ++i) {
        UINT32 pending = 0;
        if (FAILED(capture.GetNextPacketSize(&pending))) return false;
        if (!pending) break;
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        UINT64 timestamp = 0;
        const auto result = capture.GetBuffer(&data, &frames, &flags, nullptr, &timestamp);
        if (result == AUDCLNT_S_BUFFER_EMPTY) break;
        if (FAILED(result)) return false;
        try {
            if (pcm && data && frames && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                const auto offset = !timestamp || (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)
                    ? audioFrames(clockTicks() - wallStart) - frames
                    : audioFrames(static_cast<Tick>(timestamp) - wallStart);
                // Keep the packet tail until the pause/stop boundary is known.
                pcm->add({reinterpret_cast<const int16_t*>(data), std::size_t(frames) * audioChannels},
                         first + offset, first, INT64_MAX);
            }
        } catch (...) {
            capture.ReleaseBuffer(frames);
            throw;
        }
        if (FAILED(capture.ReleaseBuffer(frames))) return false;
        if (!frames) break;
    }
    return true;
}

std::vector<RecordingAudioDevice> listAudioDevices(RecordingAudioSource source) {
    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return {};
    const auto releaseApartment = qScopeGuard([apartment] { if (SUCCEEDED(apartment)) CoUninitialize(); });
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> collection;
    const auto flow = source == RecordingAudioSource::System ? eRender : eCapture;
    UINT count = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
        FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, collection.GetAddressOf())) ||
        FAILED(collection->GetCount(&count))) return {};

    std::vector<RecordingAudioDevice> result;
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> endpoint;
        ComPtr<IPropertyStore> properties;
        LPWSTR id = nullptr;
        PROPVARIANT value{};
        const auto releaseValues = qScopeGuard([&] {
            PropVariantClear(&value);
            CoTaskMemFree(id);
        });
        if (FAILED(collection->Item(index, endpoint.GetAddressOf())) ||
            FAILED(endpoint->GetId(&id)) || !id ||
            FAILED(endpoint->OpenPropertyStore(STGM_READ, properties.GetAddressOf())) ||
            FAILED(properties->GetValue(PKEY_Device_FriendlyName, &value)) || value.vt != VT_LPWSTR ||
            !value.pwszVal || !*value.pwszVal) continue;
        result.push_back({QString::fromWCharArray(id).toStdU16String(),
                          QString::fromWCharArray(value.pwszVal).toStdString()});
    }
    return result;
}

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

WasapiMixer::WasapiMixer(bool speakers, bool microphone, const std::u16string& systemDevice,
                         const std::u16string& microphoneDevice) {
    if (!speakers && !microphone) return;
    endpoints_ = std::make_unique<Endpoints>();
    ComPtr<IMMDeviceEnumerator> devices;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(devices.GetAddressOf())))) {
        if (speakers) endpoints_->loopback.open(*devices.Get(), eRender, systemDevice);
        if (microphone) endpoints_->microphone.open(*devices.Get(), eCapture, microphoneDevice);
    }
    if (speakers && !endpoints_->loopback.capture) unavailable_ |= uint8_t(RecordingAudioSource::System);
    if (microphone && !endpoints_->microphone.capture) unavailable_ |= uint8_t(RecordingAudioSource::Microphone);
    withAudio_ = endpoints_->loopback.capture || endpoints_->microphone.capture;
}

WasapiMixer::~WasapiMixer() = default;

void WasapiMixer::poll(TimedPcm* pcm, Tick wallStart, Tick recordingStart) {
    if (!available()) return;
    const auto read = [&](Endpoint& endpoint, RecordingAudioSource source) {
        if (!endpoint.capture || drainAudioPackets(*endpoint.capture.Get(), pcm, wallStart, recordingStart)) return;
        unavailable_ |= uint8_t(source);
        endpoint.client->Stop();
        endpoint.capture.Reset();
    };
    read(endpoints_->loopback, RecordingAudioSource::System);
    read(endpoints_->microphone, RecordingAudioSource::Microphone);
}

}  // namespace swooframe::core::recorder
