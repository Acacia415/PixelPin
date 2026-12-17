#include <gtest/gtest.h>

#include <chrono>
#include <mutex>
#include <thread>

#include <QFile>
#include <QImageReader>
#include <QTemporaryDir>

#include "input_cam_compositor.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "mf_support.hpp"
#include "recorder_internal.hpp"
#include "wasapi_audio_mixer.hpp"

namespace swooframe::core::recorder {
namespace {

using namespace std::chrono_literals;

std::filesystem::path pathIn(const QTemporaryDir& parent, const QString& fileName) {
    return std::filesystem::path(parent.filePath(fileName).toStdWString());
}

QByteArray readFile(const std::filesystem::path& path) {
    QFile file(qtPath(path));
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

ImageBuffer coloredFrame(int width, int height, int phase = 0) {
    ImageBuffer result(width, height);
    uint32_t seed = 0xe9f84a6du;
    for (int y = 0; y < height; ++y) {
        auto* pixel = result.rowPtr(y);
        for (int x = 0; x < width; ++x, pixel += 4) {
            seed = seed * 1664525u + 1013904223u;
            pixel[0] = x < width / 2 ? uint8_t(180 + phase) : uint8_t(seed >> 24);
            pixel[1] = x < width / 2 ? uint8_t(45 + phase) : uint8_t(seed >> 16);
            pixel[2] = x < width / 2 ? uint8_t(70 + phase) : uint8_t(seed >> 8);
            pixel[3] = 255;
        }
    }
    return result;
}

RecordConfig recording(const QTemporaryDir& directory, RecordingFormat format, const QString& name) {
    RecordConfig config;
    config.region = {-60, 210, 161, 99};
    config.outputPath = pathIn(directory, name);
    config.format = format;
    config.fps = 30;
    config.showKeyBubbles = false;
    config.showMouseRipples = false;
    return config;
}

bool waitForFrames(const IScreenRecorder& recorder, int64_t count) {
    const auto deadline = std::chrono::steady_clock::now() + 2500ms;
    do {
        if (recorder.stats().encodedFrames >= count) return true;
        if (recorder.stats().state == RecorderState::Error) break;
        std::this_thread::sleep_for(8ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

uint32_t little(const QByteArray& bytes, qsizetype pos, int count) {
    uint32_t value = 0;
    for (int i = 0; i < count; ++i) value |= uint32_t(uint8_t(bytes[pos + i])) << (8 * i);
    return value;
}

TEST(RecorderTest, OverlaySnapshotsLiveSettingsAtTheStartOfEachRecording) {
    auto store = std::make_shared<fakes::FakeSettingsStore>();
    auto current = store->defaults();
    current.record_simplify_mouse_animation = true;
    current.record_keyboard_max_continue_char = 3;
    ASSERT_TRUE(store->stage(current).ok);
    const auto first = recordingOverlaySettings(store);
    current.record_simplify_mouse_animation = false;
    current.record_keyboard_max_continue_char = 28;
    ASSERT_TRUE(store->stage(current).ok);
    const auto second = recordingOverlaySettings(store);
    EXPECT_TRUE(first.simplifyMouse);
    EXPECT_EQ(first.maxContinuedChars, 3);
    EXPECT_FALSE(second.simplifyMouse);
    EXPECT_EQ(second.maxContinuedChars, 28);
    EXPECT_EQ(store->saveCount(), 0);
}

TEST(RecorderTest, PauseExcludesWallTimeAndCanRestartWithAnotherFormat) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    std::mutex mutex;
    std::vector<RecorderState> notifications;
    auto recorder = makeRecorder([](const PixelRect& region) { return coloredFrame(region.width, region.height); });
    auto config = recording(temp, RecordingFormat::Webp, QStringLiteral("录屏.webp"));
    ASSERT_TRUE(recorder->start(config, [&](const RecordStats& stats) {
        const std::scoped_lock lock(mutex);
        notifications.push_back(stats.state);
    })) << recorder->stats().errorMessage;
    EXPECT_FALSE(recorder->start(config));
    ASSERT_TRUE(waitForFrames(*recorder, 3)) << recorder->stats().errorMessage;
    ASSERT_TRUE(recorder->pause());
    const auto paused = recorder->stats();
    std::this_thread::sleep_for(170ms);
    EXPECT_EQ(recorder->stats().state, RecorderState::Paused);
    EXPECT_EQ(recorder->stats().elapsedMs, paused.elapsedMs);
    EXPECT_EQ(recorder->stats().encodedFrames, paused.encodedFrames);
    ASSERT_TRUE(recorder->resume());
    ASSERT_TRUE(waitForFrames(*recorder, paused.encodedFrames + 3)) << recorder->stats().errorMessage;
    const auto stopped = recorder->stop();
    ASSERT_EQ(stopped.state, RecorderState::Idle) << stopped.errorMessage;
    EXPECT_LT(stopped.elapsedMs, paused.elapsedMs + 250);
    EXPECT_EQ(stopped.outputBytes, std::filesystem::file_size(config.outputPath));
    EXPECT_EQ(recorder->stop().outputBytes, stopped.outputBytes);
    const auto clip = readFile(config.outputPath);
    uint32_t playTime = 0;
    for (qsizetype i = 12; i + 24 <= clip.size();) {
        if (clip.mid(i, 4) == "ANMF") playTime += little(clip, i + 20, 3);
        const auto size = little(clip, i + 4, 4);
        i += 8 + size + (size & 1);
    }
    EXPECT_NEAR(double(playTime), double(stopped.elapsedMs), 35);
    {
        const std::scoped_lock lock(mutex);
        EXPECT_NE(std::find(notifications.begin(), notifications.end(), RecorderState::Paused), notifications.end());
        EXPECT_NE(std::find(notifications.begin(), notifications.end(), RecorderState::Encoding), notifications.end());
        ASSERT_FALSE(notifications.empty());
        EXPECT_EQ(notifications.back(), RecorderState::Idle);
    }

    config.format = RecordingFormat::Gif;
    config.outputPath = pathIn(temp, QStringLiteral("next.gif"));
    ASSERT_TRUE(recorder->start(config));
    ASSERT_TRUE(waitForFrames(*recorder, 2));
    const auto gif = recorder->stop();
    ASSERT_EQ(gif.state, RecorderState::Idle) << gif.errorMessage;
    EXPECT_TRUE(readFile(config.outputPath).startsWith("GIF89a"));
}

TEST(RecorderTest, DeferredRecordingCanExportAgainAfterCancellationAndChangeFormat) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    int phase = 0;
    auto recorder = makeRecorder([&](const PixelRect& region) {
        return coloredFrame(region.width, region.height, (++phase / 3) % 30);
    });
    auto config = recording(temp, RecordingFormat::Mp4H264, QStringLiteral("unused.mp4"));
    config.deferExport = true;
    ASSERT_TRUE(recorder->start(config)) << recorder->stats().errorMessage;
    ASSERT_TRUE(waitForFrames(*recorder, 7));
    const auto stopped = recorder->stop();
    ASSERT_EQ(stopped.state, RecorderState::Idle) << stopped.errorMessage;
    EXPECT_FALSE(std::filesystem::exists(config.outputPath));

    RecordExportRequest request{pathIn(temp, QStringLiteral("record.gif")), RecordingFormat::Gif, true};
    QFile existing(qtPath(request.outputPath));
    ASSERT_TRUE(existing.open(QIODevice::WriteOnly));
    ASSERT_EQ(existing.write("keep", 4), 4);
    existing.close();
    std::stop_source cancellation;
    const auto cancelled = recorder->exportRecording(request, cancellation.get_token(), [&](int percent) {
        if (percent >= 58) cancellation.request_stop();
    });
    ASSERT_TRUE(cancelled.cancelled) << cancelled.errorMessage;
    EXPECT_TRUE(cancelled.outputPath.empty());
    EXPECT_EQ(readFile(request.outputPath), "keep");

    request.replaceExisting = false;
    std::vector<int> percents;
    const auto gif = recorder->exportRecording(request, {}, [&](int percent) { percents.push_back(percent); });
    ASSERT_TRUE(gif.errorMessage.empty()) << gif.errorMessage;
    EXPECT_EQ(gif.outputPath, pathIn(temp, QStringLiteral("record_1.gif")));
    EXPECT_EQ(readFile(request.outputPath), "keep");
    EXPECT_TRUE(readFile(gif.outputPath).startsWith("GIF89a"));
    EXPECT_EQ(gif.outputBytes, std::filesystem::file_size(gif.outputPath));
    ASSERT_FALSE(percents.empty());
    EXPECT_TRUE(std::ranges::is_sorted(percents));
    EXPECT_EQ(percents.back(), 100);

    request = {pathIn(temp, QStringLiteral("same clip.webp")), RecordingFormat::Webp, false};
    const auto webp = recorder->exportRecording(request);
    ASSERT_TRUE(webp.errorMessage.empty()) << webp.errorMessage;
    const auto data = readFile(webp.outputPath);
    ASSERT_GT(data.size(), 12);
    EXPECT_EQ(data.mid(8, 4), "WEBP");
    EXPECT_EQ(webp.outputBytes, std::filesystem::file_size(webp.outputPath));

    recorder->discard();
    EXPECT_TRUE(recorder->exportRecording(request).outputPath.empty());
}

TEST(RecorderTest, MissingSelectedAudioDevicesKeepTheVideoExportable) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    auto recorder = makeRecorder([](const PixelRect& region) { return coloredFrame(region.width, region.height); });
    auto config = recording(temp, RecordingFormat::Mp4H264, QStringLiteral("nonexistent-audio.mp4"));
    config.deferExport = true;
    config.captureSystemAudio = config.captureMicrophone = true;
    config.systemAudioDevice = u"swooframe-test-missing-render-device";
    config.microphoneDevice = u"swooframe-test-missing-capture-device";
    ASSERT_TRUE(recorder->start(config)) << recorder->stats().errorMessage;
    const auto missing = uint8_t(RecordingAudioSource::System) | uint8_t(RecordingAudioSource::Microphone);
    ASSERT_TRUE(waitForFrames(*recorder, 3));
    EXPECT_EQ(recorder->stats().unavailableAudio, missing);
    EXPECT_EQ(recorder->stop().unavailableAudio, missing);

    const auto output = recorder->exportRecording({config.outputPath, config.format, false});
    ASSERT_TRUE(output.errorMessage.empty()) << output.errorMessage;
    ASSERT_GT(output.outputBytes, uint64_t(100));
    EXPECT_EQ(readFile(output.outputPath).mid(4, 4), "ftyp");
}

TEST(RecorderTest, InvalidBoundsAndFailedCapturePreserveAnExistingOutput) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    auto config = recording(temp, RecordingFormat::Webp, QStringLiteral("existing.webp"));
    QFile existing(qtPath(config.outputPath));
    ASSERT_TRUE(existing.open(QIODevice::WriteOnly));
    ASSERT_EQ(existing.write("keep", 4), 4);
    existing.close();

    auto recorder = makeRecorder([](const PixelRect&) { return ImageBuffer{}; });
    auto invalid = config;
    invalid.region.x = INT32_MAX;
    EXPECT_FALSE(recorder->start(invalid));
    EXPECT_EQ(recorder->stats().state, RecorderState::Error);
    invalid = config;
    invalid.outputPath.clear();
    EXPECT_FALSE(recorder->start(invalid));

    ASSERT_TRUE(recorder->start(config));
    std::this_thread::sleep_for(50ms);
    const auto stopped = recorder->stop();
    EXPECT_EQ(stopped.state, RecorderState::Error);
    EXPECT_NE(stopped.errorMessage.find("No screen frames"), std::string::npos);
    EXPECT_EQ(stopped.outputBytes, 0u);
    EXPECT_EQ(readFile(config.outputPath), QByteArray("keep"));
}

TEST(RecorderTest, GifReusesGlobalPaletteAndDecodesWithVariableFrameTiming) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const auto config = recording(temp, RecordingFormat::Gif, QStringLiteral("adaptive.gif"));
    auto encoder = animatedEncoder(config);
    encoder->video(coloredFrame(161, 99), 0, 400'000);
    encoder->video(coloredFrame(161, 99, 42), 400'000, 870'000);
    encoder->finish();
    EXPECT_EQ(encoder->bytes(), std::filesystem::file_size(config.outputPath));

    const auto bytes = readFile(config.outputPath);
    ASSERT_GT(bytes.size(), 800);
    const auto image = bytes.indexOf('\x2c', 13 + 768 + 19);
    ASSERT_GE(image, 0);
    EXPECT_EQ(uint8_t(bytes[image + 9]) & 0x80, 0);
    QImageReader reader(qtPath(config.outputPath));
    ASSERT_EQ(reader.imageCount(), 2);
    const auto first = reader.read();
    ASSERT_FALSE(first.isNull()) << reader.errorString().toStdString();
    EXPECT_EQ(first.size(), QSize(161, 99));
    EXPECT_EQ(reader.nextImageDelay(), 40);
    const auto second = reader.read();
    ASSERT_FALSE(second.isNull()) << reader.errorString().toStdString();
    EXPECT_EQ(reader.nextImageDelay(), 90);
    EXPECT_NEAR(first.pixelColor(6, 6).red(), 180, 5);
    EXPECT_NEAR(second.pixelColor(6, 6).red(), 222, 5);
}

TEST(RecorderTest, WebpHasBoundedRiffChunksAndPreservesFrameDurations) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const auto config = recording(temp, RecordingFormat::Webp, QStringLiteral("animated.webp"));
    auto encoder = animatedEncoder(config);
    encoder->video(coloredFrame(161, 99), 0, 330'000);
    encoder->video(coloredFrame(161, 99, 12), 330'000, 650'000);
    encoder->finish();
    const auto bytes = readFile(config.outputPath);
    ASSERT_GT(bytes.size(), 12);
    ASSERT_TRUE(bytes.startsWith("RIFF"));
    EXPECT_EQ(bytes.mid(8, 4), QByteArray("WEBP"));
    EXPECT_EQ(little(bytes, 4, 4), bytes.size() - 8);
    std::vector<uint32_t> delays;
    for (qsizetype i = 12; i < bytes.size();) {
        ASSERT_LE(i + 8, bytes.size());
        const auto size = little(bytes, i + 4, 4);
        ASSERT_LE(i + 8 + size, bytes.size());
        if (bytes.mid(i, 4) == "ANMF") {
            ASSERT_GT(size, 24u);
            EXPECT_EQ(bytes.mid(i + 24, 4), QByteArray("VP8L"));
            delays.push_back(little(bytes, i + 20, 3));
        }
        i += 8 + size + (size & 1);
    }
    EXPECT_EQ(delays, (std::vector<uint32_t>{33, 65}));
}

struct PcmProbe : Encoder {
    void video(const ImageBuffer&, Tick, Tick) override {}
    void finish(std::stop_token, const IScreenRecorder::ProgressCallback&) override {}
    uint64_t bytes() const override { return pcm.size() * sizeof(int16_t); }
    void audio(std::span<const int16_t> samples, int64_t offset) override {
        EXPECT_EQ(offset * audioChannels, pcm.size());
        pcm.insert(pcm.end(), samples.begin(), samples.end());
    }
    std::vector<int16_t> pcm;
};

TEST(RecorderTest, MixClipsOverlappingPcmAndFillsGapsOnTheActiveTimeline) {
    TimedPcm audio;
    const std::array<int16_t, 8> speakers{20'000, -20'000, 20'000, -20'000, 20'000, -20'000, 20'000, -20'000};
    const std::array<int16_t, 6> microphone{15'000, -15'000, 15'000, -15'000, 15'000, -15'000};
    audio.add(speakers, 1, 2, 5);
    audio.add(microphone, 3, 3, 6);
    audio.trim(1250);
    PcmProbe result;
    audio.writeUntil(1500, result);
    EXPECT_EQ(result.pcm, (std::vector<int16_t>{0, 0, 0, 0, 20'000, -20'000, 32767, -32768, 32767, -32768,
                                               15'000, -15'000, 0, 0}));
}

TEST(RecorderTest, CompositorUsesPhysicalCursorAndMirrorsCircularCamera) {
    RecordConfig config;
    config.region = {-100, 200, 180, 120};
    config.showKeyBubbles = false;
    config.enableCameraPip = true;
    config.cameraPipBounds = {110, 20, 50, 50};
    InputCamCompositor compositor(config, {});
    ImageBuffer frame(180, 120);
    frame.fillRgba(0, 0, 0);
    QImage camera(64, 64, QImage::Format_RGB32);
    for (int y = 0; y < camera.height(); ++y)
        for (int x = 0; x < camera.width(); ++x) camera.setPixel(x, y, x < 32 ? qRgb(255, 0, 0) : qRgb(0, 0, 255));
    compositor.observe({PixelPoint{-78, 228}, 1, {}}, 0);
    compositor.paint(frame, camera, 1'000'000);
    const QImage result(frame.data(), frame.width(), frame.height(), frame.stride(), QImage::Format_RGBA8888);
    EXPECT_GT(result.pixelColor(22, 28).red(), 240);
    EXPECT_GT(result.pixelColor(124, 45).blue(), 240);
    EXPECT_GT(result.pixelColor(147, 45).red(), 240);
    EXPECT_EQ(result.pixelColor(111, 21), QColor(Qt::black));
}

TEST(RecorderTest, KeyBubblesExpireOnRecordingTime) {
    RecordConfig config;
    config.region = {0, 0, 200, 100};
    config.showMouseRipples = false;
    config.keyKeepSeconds = 1;
    InputCamCompositor compositor(config, {});
    ImageBuffer frame(200, 100);
    frame.fillRgba(230, 230, 230);
    const auto clean = frame;
    compositor.observe({{}, 0, {{QStringLiteral("Ctrl+C"), false}}}, 0);
    compositor.paint(frame, {}, ticksPerSecond / 2);
    EXPECT_FALSE(std::ranges::equal(frame.bytes(), clean.bytes()));
    frame = clean;
    compositor.observe({}, ticksPerSecond + 1);
    compositor.paint(frame, {}, ticksPerSecond + 1);
    EXPECT_TRUE(std::ranges::equal(frame.bytes(), clean.bytes()));
}

TEST(RecorderTest, MediaFoundationProducesH264AndAacWithEvenPaddedDimensions) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const auto config = recording(temp, RecordingFormat::Mp4H264, QStringLiteral("录屏.mp4"));
    std::string failure;
    std::thread worker([&] {
        try {
            const ComApartment apartment;
            const MediaFoundation media;
            auto encoder = mp4Encoder(config, true);
            std::vector<int16_t> pcm(audioRate / config.fps * audioChannels, 4200);
            for (int frame = 0; frame < 6; ++frame) {
                const Tick begin = frame * ticksPerSecond / config.fps;
                const Tick end = (frame + 1) * ticksPerSecond / config.fps;
                encoder->video(coloredFrame(161, 99, frame), begin, end - begin);
                encoder->audio(pcm, frame * audioRate / config.fps);
            }
            encoder->finish();
            EXPECT_GT(encoder->bytes(), 0u);

            ComPtr<IMFSourceReader> reader;
            requireHr(MFCreateSourceReaderFromURL(config.outputPath.c_str(), nullptr, reader.GetAddressOf()),
                      "Could not read exported MP4");
            const DWORD video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
            const DWORD audio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
            for (const auto& [stream, expected] : {std::pair{video, MFVideoFormat_H264}, std::pair{audio, MFAudioFormat_AAC}}) {
                ComPtr<IMFMediaType> type;
                requireHr(reader->GetNativeMediaType(stream, 0, type.GetAddressOf()), "Could not inspect the encoded track");
                GUID subtype{};
                requireHr(type->GetGUID(MF_MT_SUBTYPE, &subtype), "Could not inspect the track codec");
                EXPECT_TRUE(subtype == expected);
                if (stream == video) {
                    UINT32 width = 0, height = 0;
                    requireHr(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height), "Frame size is missing");
                    EXPECT_EQ(width, 162u);
                    EXPECT_EQ(height, 100u);
                    requireHr(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12), "Could not set decoded video format");
                    requireHr(reader->SetCurrentMediaType(video, nullptr, type.Get()), "Could not decode exported H.264");
                }
                ComPtr<IMFSample> sample;
                DWORD flags = 0;
                requireHr(reader->ReadSample(stream, 0, nullptr, &flags, nullptr, sample.GetAddressOf()),
                          "Could not read an encoded sample");
                EXPECT_TRUE(sample.Get()) << flags;
            }
        } catch (const std::exception& e) {
            failure = e.what();
        }
    });
    worker.join();
    EXPECT_TRUE(failure.empty()) << failure;
}

}  // namespace
}  // namespace swooframe::core::recorder
