#include "recorder_internal.hpp"
#include "mf_support.hpp"

#include <algorithm>
#include <cstring>

#include <QFileInfo>
#include <QTemporaryDir>

namespace swooframe::core::recorder {
namespace {

ComPtr<IMFMediaType> mediaType(REFGUID major, REFGUID subtype) {
    ComPtr<IMFMediaType> type;
    requireHr(MFCreateMediaType(type.GetAddressOf()), "Could not create media type");
    requireHr(type->SetGUID(MF_MT_MAJOR_TYPE, major), "Could not set media type");
    requireHr(type->SetGUID(MF_MT_SUBTYPE, subtype), "Could not set media subtype");
    return type;
}

void toNv12(const ImageBuffer& frame, uint8_t* target, int width, int height) {
    auto* uv = target + std::size_t(width) * height;
    const int lastX = frame.width() - 1;
    const int lastY = frame.height() - 1;
    for (int y = 0; y < height; y += 2) {
        const auto* first = frame.rowPtr(std::min(lastY, y));
        const auto* second = frame.rowPtr(std::min(lastY, y + 1));
        auto* luma = target + std::size_t(y) * width;
        for (int x = 0; x < width; x += 2) {
            const std::size_t left = std::size_t(std::min(lastX, x)) * 4;
            const std::size_t right = std::size_t(std::min(lastX, x + 1)) * 4;
            const uint8_t* pixels[] = {first + left, first + right, second + left, second + right};
            int red = 0, green = 0, blue = 0;
            for (int i = 0; i < 4; ++i) {
                const auto* pixel = pixels[i];
                red += pixel[0];
                green += pixel[1];
                blue += pixel[2];
                luma[x + i % 2 + (i / 2) * width] = static_cast<uint8_t>(
                    16 + ((66 * pixel[0] + 129 * pixel[1] + 25 * pixel[2] + 128) >> 8));
            }
            *uv++ = static_cast<uint8_t>(128 + ((-38 * red - 74 * green + 112 * blue + 512) >> 10));
            *uv++ = static_cast<uint8_t>(128 + ((112 * red - 94 * green - 18 * blue + 512) >> 10));
        }
    }
}

class Mp4Encoder final : public Encoder {
public:
    Mp4Encoder(const RecordConfig& config, bool withAudio)
        : destination_(config.outputPath), temporary_(qtPath(destination_.parent_path() / ".swooframe-recording-XXXXXX")),
          width_((config.region.width + 1) & ~1), height_((config.region.height + 1) & ~1),
          fps_(config.fps), withAudio_(withAudio) {
        if (!temporary_.isValid()) throw std::runtime_error("Could not create temporary MP4 directory");
        try {
            open(true);
        } catch (const std::runtime_error&) {
            open(false);
        }
    }

    void video(const ImageBuffer& frame, Tick start, Tick duration) override {
        const auto count = static_cast<DWORD>(std::size_t(width_) * height_ * 3 / 2);
        ComPtr<IMFMediaBuffer> buffer;
        requireHr(MFCreateMemoryBuffer(count, buffer.GetAddressOf()), "Could not allocate an NV12 frame");
        {
            MediaBufferLock pixels(*buffer.Get());
            toNv12(frame, pixels.data, width_, height_);
        }
        auto sample = makeSample(buffer.Get(), count, start, duration);
        const auto result = writer_->WriteSample(videoIndex_, sample.Get());
        if (FAILED(result) && hardwareAllowed_ && !written_) {
            open(false);
            requireHr(writer_->WriteSample(videoIndex_, sample.Get()), "Could not encode an H.264 frame");
        } else {
            requireHr(result, "Could not encode an H.264 frame");
        }
        written_ = true;
    }

    void audio(std::span<const int16_t> samples, int64_t firstFrame) override {
        if (!withAudio_ || samples.empty()) return;
        const auto count = static_cast<DWORD>(samples.size_bytes());
        ComPtr<IMFMediaBuffer> buffer;
        requireHr(MFCreateMemoryBuffer(count, buffer.GetAddressOf()), "Could not allocate an AAC input buffer");
        {
            MediaBufferLock pcm(*buffer.Get());
            std::memcpy(pcm.data, samples.data(), count);
        }
        const auto start = audioTicks(firstFrame);
        const auto duration = audioTicks(firstFrame + static_cast<int64_t>(samples.size() / audioChannels)) - start;
        auto sample = makeSample(buffer.Get(), count, start, duration);
        requireHr(writer_->WriteSample(audioIndex_, sample.Get()), "Could not encode an AAC sample");
    }

    void finish(std::stop_token stop, const IScreenRecorder::ProgressCallback&) override {
        if (stop.stop_requested()) return;
        requireHr(writer_->Finalize(), "Could not finalize MP4 output");
        writer_.Reset();
        if (stop.stop_requested()) return;
        if (!MoveFileExW(workingPath_.toStdWString().c_str(), destination_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            requireHr(HRESULT_FROM_WIN32(GetLastError()), "Could not publish MP4 output");
        finished_ = true;
    }

    uint64_t bytes() const override {
        const QFileInfo info(finished_ ? qtPath(destination_) : workingPath_);
        return static_cast<uint64_t>(info.size());
    }

private:
    static ComPtr<IMFSample> makeSample(IMFMediaBuffer* buffer, DWORD bytes, Tick start, Tick duration) {
        ComPtr<IMFSample> sample;
        requireHr(buffer->SetCurrentLength(bytes), "Could not set media buffer size");
        requireHr(MFCreateSample(sample.GetAddressOf()), "Could not create a media sample");
        requireHr(sample->AddBuffer(buffer), "Could not attach a media sample buffer");
        requireHr(sample->SetSampleTime(start), "Could not set sample time");
        requireHr(sample->SetSampleDuration(duration), "Could not set sample duration");
        return sample;
    }

    ComPtr<IMFMediaType> videoType(REFGUID subtype) const {
        auto type = mediaType(MFMediaType_Video, subtype);
        requireHr(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width_, height_), "Could not set frame size");
        requireHr(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, fps_, 1), "Could not set frame rate");
        requireHr(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1), "Could not set pixel ratio");
        requireHr(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive), "Could not set scan mode");
        return type;
    }

    void open(bool hardware) {
        writer_.Reset();
        workingPath_ = temporary_.filePath(hardware ? QStringLiteral("hardware.mp4") : QStringLiteral("software.mp4"));
        ComPtr<IMFAttributes> attributes;
        requireHr(MFCreateAttributes(attributes.GetAddressOf(), 1), "Could not allocate sink writer attributes");
        requireHr(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware),
                  "Could not select an H.264 encoder");
        requireHr(MFCreateSinkWriterFromURL(workingPath_.toStdWString().c_str(), nullptr, attributes.Get(),
                                          writer_.GetAddressOf()), "Could not open Media Foundation MP4 writer");
        auto output = videoType(MFVideoFormat_H264);
        const auto bitrate = std::clamp(int64_t(width_) * height_ * fps_ * 14 / 100, int64_t(250'000), int64_t(50'000'000));
        requireHr(output->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(bitrate)), "Could not set H.264 bitrate");
        requireHr(writer_->AddStream(output.Get(), &videoIndex_), "Could not create H.264 stream");
        auto input = videoType(MFVideoFormat_NV12);
        requireHr(input->SetUINT32(MF_MT_DEFAULT_STRIDE, width_), "Could not set NV12 stride");
        requireHr(writer_->SetInputMediaType(videoIndex_, input.Get(), nullptr), "H.264 encoder rejected NV12 video");
        if (withAudio_) addAudio();
        requireHr(writer_->BeginWriting(), "Could not start MP4 encoding");
        hardwareAllowed_ = hardware;
    }

    void addAudio() {
        auto aac = mediaType(MFMediaType_Audio, MFAudioFormat_AAC);
        auto pcm = mediaType(MFMediaType_Audio, MFAudioFormat_PCM);
        for (auto* type : {aac.Get(), pcm.Get()}) {
            requireHr(type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, audioChannels), "Could not set audio channels");
            requireHr(type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, audioRate), "Could not set audio rate");
            requireHr(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "Could not set audio sample size");
        }
        requireHr(aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 16'000), "Could not set AAC bitrate");
        requireHr(pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, audioChannels * 2), "Could not set PCM alignment");
        requireHr(pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, audioRate * audioChannels * 2),
                  "Could not set PCM bitrate");
        requireHr(writer_->AddStream(aac.Get(), &audioIndex_), "Could not create AAC stream");
        requireHr(writer_->SetInputMediaType(audioIndex_, pcm.Get(), nullptr), "AAC encoder rejected PCM audio");
    }

    std::filesystem::path destination_;
    QTemporaryDir temporary_;
    QString workingPath_;
    ComPtr<IMFSinkWriter> writer_;
    int width_, height_, fps_;
    bool withAudio_, hardwareAllowed_ = false, written_ = false, finished_ = false;
    DWORD videoIndex_ = 0, audioIndex_ = 0;
};

}  // namespace

std::unique_ptr<Encoder> mp4Encoder(const RecordConfig& config, bool withAudio) {
    return std::make_unique<Mp4Encoder>(config, withAudio);
}

}  // namespace swooframe::core::recorder
