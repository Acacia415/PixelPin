#include "input_cam_compositor.hpp"
#include "mf_support.hpp"

#include <atomic>
#include <mutex>

namespace swooframe::core::recorder {
namespace {

struct CameraFrames {
    std::mutex mutex;
    QImage image;
    int width = 0, height = 0;
    LONG stride = 0;
    bool pending = false;
    bool failed = false;
};

QImage copyRows(const BYTE* top, LONG stride, const CameraFrames& frames) {
    QImage image(frames.width, frames.height, QImage::Format_RGB32);
    if (image.isNull()) return {};
    for (int y = 0; y < frames.height; ++y)
        std::memcpy(image.scanLine(y), top + static_cast<std::ptrdiff_t>(y) * stride, std::size_t(frames.width) * 4);
    return image;
}

QImage readImage(IMFSample& sample, const CameraFrames& frames) {
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample.GetBufferByIndex(0, buffer.GetAddressOf()))) return {};
    ComPtr<IMF2DBuffer> buffer2d;
    if (SUCCEEDED(buffer.As(&buffer2d))) {
        BYTE* top = nullptr;
        LONG pitch = 0;
        if (FAILED(buffer2d->Lock2D(&top, &pitch))) return {};
        auto image = copyRows(top, pitch, frames);
        buffer2d->Unlock2D();
        return image;
    }

    MediaBufferLock bytes(*buffer.Get());
    const auto pitch = std::abs(frames.stride);
    if (pitch < frames.width * 4 || std::size_t(pitch) * frames.height > bytes.size) return {};
    const auto* top = frames.stride < 0 ? bytes.data + std::size_t(frames.height - 1) * pitch : bytes.data;
    return copyRows(top, frames.stride, frames);
}

class CameraCallback final : public IMFSourceReaderCallback {
public:
    explicit CameraCallback(std::shared_ptr<CameraFrames> frames) : frames_(std::move(frames)) {}

    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IMFSourceReaderCallback)) return E_NOINTERFACE;
        *object = static_cast<IMFSourceReaderCallback*>(this);
        AddRef();
        return S_OK;
    }

    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override {
        const auto remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }

    STDMETHODIMP OnReadSample(HRESULT result, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override {
        QImage image;
        bool failed = FAILED(result) || (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED));
        if (!failed && sample) {
            try { image = readImage(*sample, *frames_); }
            catch (...) { failed = true; }
        }
        const std::scoped_lock lock(frames_->mutex);
        if (!image.isNull()) frames_->image = std::move(image);
        frames_->pending = false;
        frames_->failed = failed;
        return S_OK;
    }

    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }
    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }

private:
    std::atomic<ULONG> references_{1};
    std::shared_ptr<CameraFrames> frames_;
};

struct CameraDevices {
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    ~CameraDevices() {
        for (UINT32 i = 0; i < count; ++i) devices[i]->Release();
        CoTaskMemFree(devices);
    }
};

constexpr DWORD cameraStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

}  // namespace

class MfCamera::Reader {
public:
    ~Reader() {
        reader_.Reset();
        if (source_) source_->Shutdown();
    }

    bool open() {
        ComPtr<IMFAttributes> deviceType;
        CameraDevices devices;
        if (FAILED(MFCreateAttributes(deviceType.GetAddressOf(), 1)) ||
            FAILED(deviceType->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) ||
            FAILED(MFEnumDeviceSources(deviceType.Get(), &devices.devices, &devices.count)) || !devices.count)
            return false;
        if (FAILED(devices.devices[0]->ActivateObject(IID_PPV_ARGS(source_.GetAddressOf())))) return false;

        ComPtr<IMFSourceReaderCallback> callback;
        callback.Attach(new CameraCallback(frames_));
        ComPtr<IMFAttributes> attributes;
        if (FAILED(MFCreateAttributes(attributes.GetAddressOf(), 2)) ||
            FAILED(attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get())) ||
            FAILED(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE)) ||
            FAILED(MFCreateSourceReaderFromMediaSource(source_.Get(), attributes.Get(), reader_.GetAddressOf())))
            return false;
        if (FAILED(reader_->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE)) ||
            FAILED(reader_->SetStreamSelection(cameraStream, TRUE))) return false;

        selectResolution();
        ComPtr<IMFMediaType> type;
        if (FAILED(MFCreateMediaType(type.GetAddressOf())) ||
            FAILED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
            FAILED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32)) ||
            FAILED(reader_->SetCurrentMediaType(cameraStream, nullptr, type.Get()))) return false;

        type.Reset();
        UINT32 width = 0, height = 0, stride = 0;
        if (FAILED(reader_->GetCurrentMediaType(cameraStream, type.GetAddressOf())) ||
            FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)) ||
            !width || !height || width > 8192 || height > 8192) return false;
        frames_->width = static_cast<int>(width);
        frames_->height = static_cast<int>(height);
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))) frames_->stride = static_cast<LONG>(stride);
        else if (FAILED(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, width, &frames_->stride)))
            frames_->stride = static_cast<LONG>(width * 4);
        return true;
    }

    bool available() const {
        const std::scoped_lock lock(frames_->mutex);
        return !frames_->failed;
    }

    QImage latest() {
        QImage image;
        bool request = false;
        {
            const std::scoped_lock lock(frames_->mutex);
            if (frames_->failed) return {};
            image = frames_->image;
            request = !frames_->pending;
            frames_->pending = true;
        }
        if (request && FAILED(reader_->ReadSample(cameraStream, 0, nullptr, nullptr, nullptr, nullptr))) {
            const std::scoped_lock lock(frames_->mutex);
            frames_->failed = true;
        }
        return image;
    }

private:
    void selectResolution() {
        constexpr int64_t desiredPixels = 640 * 480;
        int64_t best = INT64_MAX;
        ComPtr<IMFMediaType> selected;
        for (DWORD index = 0;; ++index) {
            ComPtr<IMFMediaType> type;
            if (FAILED(reader_->GetNativeMediaType(cameraStream, index, type.GetAddressOf()))) break;
            UINT32 width, height;
            if (FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height))) continue;
            if (!width || !height || width > 8192 || height > 8192) continue;
            const auto score = std::abs(int64_t(width) * height - desiredPixels);
            if (score < best) {
                best = score;
                selected = std::move(type);
            }
            if (score == 0) break;
        }
        if (selected) reader_->SetCurrentMediaType(cameraStream, nullptr, selected.Get());
    }

    std::shared_ptr<CameraFrames> frames_ = std::make_shared<CameraFrames>();
    ComPtr<IMFMediaSource> source_;
    ComPtr<IMFSourceReader> reader_;
};

MfCamera::MfCamera(bool enabled) {
    if (!enabled) return;
    auto reader = std::make_unique<Reader>();
    if (reader->open()) reader_ = std::move(reader);
}

MfCamera::~MfCamera() = default;

QImage MfCamera::latest() { return reader_ ? reader_->latest() : QImage{}; }

bool MfCamera::isAvailable() const { return reader_ && reader_->available(); }

}  // namespace swooframe::core::recorder
