#include <gtest/gtest.h>

#include <array>

#include "mf_support.hpp"
#include "wasapi_audio_mixer.hpp"

#include <audioclient.h>

namespace swooframe::core::recorder {
namespace {

struct PacketSource final : IAudioCaptureClient {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE GetNextPacketSize(UINT32* size) override {
        *size = packetsLeft ? 4 : 0;
        return nextStatus;
    }
    HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** data, UINT32* frames, DWORD* flags, UINT64*, UINT64* time) override {
        *data = reinterpret_cast<BYTE*>(samples.data());
        *frames = 4;
        *flags = packetFlags;
        *time = timestamp;
        return readStatus;
    }
    HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32 frames) override {
        EXPECT_EQ(frames, 4u);
        --packetsLeft;
        ++releases;
        return releaseStatus;
    }

    HRESULT nextStatus = S_OK;
    HRESULT readStatus = S_OK;
    HRESULT releaseStatus = S_OK;
    int packetsLeft = 1;
    int releases = 0;
    UINT64 timestamp = 0;
    DWORD packetFlags = 0;
    std::array<int16_t, 8> samples{10, -10, 20, -20, 30, -30, 40, -40};
};

struct PcmDestination final : Encoder {
    void video(const ImageBuffer&, Tick, Tick) override {}
    void finish(std::stop_token, const IScreenRecorder::ProgressCallback&) override {}
    uint64_t bytes() const override { return samples.size() * sizeof(int16_t); }
    void audio(std::span<const int16_t> block, int64_t offset) override {
        ASSERT_EQ(samples.size(), offset * audioChannels);
        samples.insert(samples.end(), block.begin(), block.end());
    }
    std::vector<int16_t> samples;
};

TEST(RecorderAudioTest, PauseTrimsPacketTailsAndResumeClipsSamplesFromTheGap) {
    TimedPcm pcm;
    PacketSource source;
    source.timestamp = 100000 + audioTicks(1);
    ASSERT_TRUE(drainAudioPackets(source, &pcm, 100000, 0));
    pcm.trim(audioTicks(3));
    source.packetsLeft = 1;
    ASSERT_TRUE(drainAudioPackets(source, nullptr, 0, 0));
    source.timestamp = 200000 - audioTicks(1);
    source.packetsLeft = 1;
    ASSERT_TRUE(drainAudioPackets(source, &pcm, 200000, audioTicks(3)));
    PcmDestination output;
    pcm.writeUntil(audioTicks(7), output);
    EXPECT_EQ(source.releases, 3);
    EXPECT_EQ(output.samples, (std::vector<int16_t>{0, 0, 10, -10, 20, -20, 20, -20,
                                                   30, -30, 40, -40, 0, 0}));
}

TEST(RecorderAudioTest, MissingOrInvalidTimestampsUseThePacketEndClock) {
    for (const DWORD flags : {DWORD{0}, DWORD{AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR}}) {
        TimedPcm pcm;
        PacketSource source;
        source.packetFlags = flags;
        source.timestamp = flags ? 1 : 0;
        const auto start = clockTicks() - audioTicks(48);
        ASSERT_TRUE(drainAudioPackets(source, &pcm, start, 0));
        PcmDestination output;
        pcm.writeUntil(clockTicks() - start + audioTicks(1), output);
        EXPECT_NE(std::search(output.samples.begin(), output.samples.end(),
                              source.samples.begin(), source.samples.end()), output.samples.end());
    }
}

TEST(RecorderAudioTest, SilentPacketsAreReleasedAndOnePollHasABoundedPacketCount) {
    PacketSource source;
    source.packetsLeft = 65;
    source.packetFlags = AUDCLNT_BUFFERFLAGS_SILENT;
    source.timestamp = 1000;
    TimedPcm pcm;
    ASSERT_TRUE(drainAudioPackets(source, &pcm, 1000, 0));
    EXPECT_EQ(source.releases, 64);
    EXPECT_EQ(source.packetsLeft, 1);
    PcmDestination output;
    pcm.writeUntil(audioTicks(4), output);
    EXPECT_EQ(output.samples, std::vector<int16_t>(8));
}

TEST(RecorderAudioTest, DeviceLossIsReportedAtEveryWasapiReadStage) {
    TimedPcm pcm;
    PacketSource source;
    source.nextStatus = AUDCLNT_E_DEVICE_INVALIDATED;
    EXPECT_FALSE(drainAudioPackets(source, &pcm, 0, 0));
    source.nextStatus = S_OK;
    source.readStatus = AUDCLNT_E_DEVICE_INVALIDATED;
    EXPECT_FALSE(drainAudioPackets(source, &pcm, 0, 0));
    source.readStatus = AUDCLNT_S_BUFFER_EMPTY;
    EXPECT_TRUE(drainAudioPackets(source, &pcm, 0, 0));
    EXPECT_EQ(source.releases, 0);
    source.readStatus = S_OK;
    source.releaseStatus = AUDCLNT_E_DEVICE_INVALIDATED;
    EXPECT_FALSE(drainAudioPackets(source, nullptr, 0, 0));
    EXPECT_EQ(source.releases, 1);
}

}  // namespace
}  // namespace swooframe::core::recorder
