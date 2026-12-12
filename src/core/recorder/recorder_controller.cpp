#include "recorder_internal.hpp"
#include "input_cam_compositor.hpp"
#include "mf_support.hpp"
#include "wasapi_audio_mixer.hpp"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "pixelpin/contracts/core_factories.hpp"

namespace pixelpin::core::recorder {

QString qtPath(const std::filesystem::path& path) { return QString::fromStdWString(path.native()); }

Tick clockTicks() {
    static const auto frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return value.QuadPart;
    }();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return counter.QuadPart / frequency * ticksPerSecond + (counter.QuadPart % frequency) * ticksPerSecond / frequency;
}

namespace {

constexpr Tick pollPeriod = ticksPerSecond / 125;
constexpr Tick statsPeriod = ticksPerSecond / 8;

struct Position {
    Tick wallStart;
    Tick segmentStart;
    Tick elapsed;
    RecorderState state;
    bool stopping;
    uint64_t revision;
};

void notify(const IScreenRecorder::StatsCallback& callback, const RecordStats& stats) {
    if (!callback) return;
    try { callback(stats); } catch (...) { /* A consumer callback cannot interrupt the recording. */ }
}

void validate(RecordConfig& config) {
    const auto region = config.region;
    if (!region.isValid() || region.width > 16384 || region.height > 16384 ||
        int64_t(region.width) * region.height > 32LL * 1024 * 1024 ||
        int64_t(region.x) + region.width > INT32_MAX || int64_t(region.y) + region.height > INT32_MAX ||
        config.fps < 1 || config.fps > 120)
        throw std::runtime_error("Invalid recording region or FPS");
    if (config.format != RecordingFormat::Mp4H264 && config.format != RecordingFormat::Gif &&
        config.format != RecordingFormat::Webp) throw std::runtime_error("Unsupported recording format");
    if (!config.deferExport && (config.outputPath.empty() || !config.outputPath.has_filename()))
        throw std::runtime_error("A recording output path is required");
    if (!config.deferExport) {
        config.outputPath = std::filesystem::absolute(config.outputPath);
        const auto settings = createSettingsStore();
        if (!settings->isStoragePathAllowed(config.outputPath, true))
            throw std::runtime_error("Recording output is outside the permitted storage drive");
    }
    config.maxKeyHistory = std::clamp(config.maxKeyHistory, 1, 10);
    config.keyKeepSeconds = std::clamp(config.keyKeepSeconds, 1, 10);
}

class Recorder final : public IScreenRecorder {
public:
    explicit Recorder(CaptureFrame capture) : capture_(std::move(capture)) {}
    ~Recorder() override {
        stop();
        if (worker_.joinable()) worker_.join();
    }

    bool start(const RecordConfig& requested, StatsCallback callback) override {
        std::unique_lock lock(mutex_);
        if (active_ || waiters_) return false;
        if (worker_.joinable()) worker_.join();

        auto config = requested;
        stats_ = {};
        try {
            validate(config);
            active_ = true;
            initialized_ = false;
            stopping_ = false;
            discarding_ = false;
            recording_.reset();
            elapsed_ = wallStart_ = segmentStart_ = 0;
            revision_ = 0;
            worker_ = std::thread([this, config = std::move(config), callback = std::move(callback)] {
                RecordStats final;
                try { final = run(config, callback); }
                catch (const std::exception& e) {
                    final = stats();
                    final.state = RecorderState::Error;
                    final.outputBytes = 0;
                    final.errorMessage = e.what();
                } catch (...) {
                    final = stats();
                    final.state = RecorderState::Error;
                    final.outputBytes = 0;
                    final.errorMessage = "Unexpected recording failure";
                }
                {
                    const std::scoped_lock lock(mutex_);
                    stats_ = final;
                    elapsed_ = final.elapsedMs * 10'000;
                }
                notify(callback, final);
                {
                    const std::scoped_lock lock(mutex_);
                    active_ = false;
                    changed_.notify_all();
                }
            });
        } catch (const std::exception& e) {
            active_ = false;
            stats_.state = RecorderState::Error;
            stats_.errorMessage = e.what();
            return false;
        }
        ++waiters_;
        changed_.wait(lock, [this] { return initialized_ || !active_; });
        --waiters_;
        return initialized_;
    }

    bool pause() override {
        const std::scoped_lock lock(mutex_);
        if (stopping_ || stats_.state != RecorderState::Recording) return false;
        elapsed_ = elapsedAt(clockTicks());
        stats_.state = RecorderState::Paused;
        ++revision_;
        changed_.notify_all();
        return true;
    }

    bool resume() override {
        const std::scoped_lock lock(mutex_);
        if (stopping_ || stats_.state != RecorderState::Paused) return false;
        segmentStart_ = elapsed_;
        wallStart_ = clockTicks();
        stats_.state = RecorderState::Recording;
        ++revision_;
        changed_.notify_all();
        return true;
    }

    RecordStats stop() override {
        std::unique_lock lock(mutex_);
        if (!active_) return stats_;
        if (!stopping_) {
            elapsed_ = elapsedAt(clockTicks());
            stopping_ = true;
            ++revision_;
            changed_.notify_all();
        }
        if (std::this_thread::get_id() != worker_.get_id()) {
            ++waiters_;
            changed_.wait(lock, [this] { return !active_; });
            --waiters_;
        }
        return viewStats();
    }

    void discard() override {
        {
            const std::scoped_lock lock(mutex_);
            discarding_ = true;
            recording_.reset();
        }
        stop();
        const std::scoped_lock lock(mutex_);
        recording_.reset();
        stats_ = {};
        elapsed_ = 0;
    }

    RecordExportResult exportRecording(const RecordExportRequest& request, std::stop_token stop,
                                       ProgressCallback progress) override {
        std::shared_ptr<RecordingSpool> recording;
        {
            const std::scoped_lock lock(mutex_);
            if (!active_) recording = recording_;
        }
        if (stop.stop_requested()) return {.cancelled = true};
        if (!recording) return {.errorMessage = "No recording is ready for export"};
        try {
            return exportSpool(*recording, request, stop, progress);
        } catch (const std::exception& error) {
            if (stop.stop_requested()) return {.cancelled = true};
            return {.errorMessage = error.what()};
        }
    }

    RecordStats stats() const override {
        const std::scoped_lock lock(mutex_);
        return viewStats();
    }

private:
    Tick elapsedAt(Tick wall) const {
        return stats_.state == RecorderState::Recording && !stopping_ ? segmentStart_ + wall - wallStart_ : elapsed_;
    }

    RecordStats viewStats() const {
        auto result = stats_;
        result.elapsedMs = elapsedAt(clockTicks()) / 10'000;
        return result;
    }

    Position position() const {
        const std::scoped_lock lock(mutex_);
        return {wallStart_, segmentStart_, elapsedAt(clockTicks()), stats_.state, stopping_, revision_};
    }

    void wait(const Position& previous, Tick period) {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, std::chrono::nanoseconds(std::max<Tick>(1, period) * 100),
                          [&] { return revision_ != previous.revision; });
    }

    void updateStats(const RecordStats& progress, const StatsCallback& callback, bool report) {
        RecordStats published;
        {
            const std::scoped_lock lock(mutex_);
            stats_.encodedFrames = progress.encodedFrames;
            stats_.droppedFrames = progress.droppedFrames;
            stats_.outputBytes = progress.outputBytes;
            stats_.effectiveFps = progress.effectiveFps;
            published = viewStats();
        }
        if (report) notify(callback, published);
    }

    RecordStats run(const RecordConfig& config, const StatsCallback& callback) {
        if (!config.deferExport) std::filesystem::create_directories(config.outputPath.parent_path());
        const ComApartment apartment;
        const bool mp4 = config.format == RecordingFormat::Mp4H264;
        std::optional<MediaFoundation> media;
        if ((mp4 && !config.deferExport) || config.enableCameraPip) media.emplace();
        WasapiMixer audio(mp4 && config.captureSystemAudio, mp4 && config.captureMicrophone);
        std::shared_ptr<RecordingSpool> recording;
        std::unique_ptr<Encoder> fileEncoder;
        if (config.deferExport) recording = createRecordingSpool(config, audio.available());
        else fileEncoder = mp4 ? mp4Encoder(config, audio.available()) : animatedEncoder(config);
        auto* encoder = recording ? &spoolEncoder(*recording) : fileEncoder.get();
        MfCamera camera(config.enableCameraPip);
        const auto settings = createSettingsStore();
        const auto loaded = settings->load().ok ? settings->current() : settings->defaults();
        const OverlaySettings overlaySettings{loaded.record_simplify_mouse_animation, loaded.record_keyboard_max_continue_char};
        InputCamCompositor compositor(config, overlaySettings);
        InputPoller input;
        RecordStats progress;

        {
            const std::scoped_lock lock(mutex_);
            wallStart_ = clockTicks();
            stats_.state = RecorderState::Recording;
            initialized_ = true;
            changed_.notify_all();
        }
        notify(callback, stats());

        ImageBuffer pending;
        Tick pendingAt = 0;
        Tick lastVideoEnd = 0;
        Tick lastReport = 0;
        uint64_t observedRevision = 0;
        int64_t nextSlot = 0;
        auto pos = position();
        while (!pos.stopping) {
            const bool transition = observedRevision != pos.revision;
            if (transition) {
                observedRevision = pos.revision;
                if (pos.state == RecorderState::Paused) {
                    audio.collect(pos.wallStart, pos.segmentStart, pos.elapsed);
                    audio.trim(pos.elapsed);
                } else {
                    audio.trim(pos.segmentStart);
                    input = {};
                }
            }
            if (pos.state == RecorderState::Paused) {
                audio.discard();
                if (transition) updateStats(progress, callback, true);
                wait(pos, audio.available() ? pollPeriod : ticksPerSecond);
                pos = position();
                continue;
            }

            const auto overlay = input.poll(config.showKeyBubbles, config.showMouseRipples);
            compositor.observe(overlay, pos.elapsed, !transition);
            audio.collect(pos.wallStart, pos.segmentStart, pos.elapsed);
            if (pos.elapsed >= nextSlot * ticksPerSecond / config.fps) {
                const auto slot = std::max(nextSlot, pos.elapsed * config.fps / ticksPerSecond);
                progress.droppedFrames += slot - nextSlot;
                nextSlot = slot + 1;
                auto frame = capture_(config.region);
                if (position().revision != pos.revision || frame.empty() || frame.width() != config.region.width ||
                    frame.height() != config.region.height) {
                    ++progress.droppedFrames;
                } else {
                    compositor.paint(frame, camera.latest(), pos.elapsed);
                    if (!pending.empty()) {
                        encoder->video(pending, pendingAt, std::max<Tick>(1, pos.elapsed - pendingAt));
                        lastVideoEnd = pos.elapsed;
                    }
                    pendingAt = progress.encodedFrames ? pos.elapsed : 0;
                    pending = std::move(frame);
                    ++progress.encodedFrames;
                }
            }

            audio.writeUntil(std::min(lastVideoEnd, pos.elapsed - 3 * pollPeriod), *encoder);
            if (config.deferExport && progress.encodedFrames >= 3600) {
                const std::scoped_lock lock(mutex_);
                if (!stopping_) {
                    elapsed_ = elapsedAt(clockTicks());
                    stopping_ = true;
                    ++revision_;
                }
            }
            const auto now = position();
            const bool report = transition || now.elapsed >= lastReport + statsPeriod;
            if (report) {
                lastReport = now.elapsed;
                progress.effectiveFps = double(progress.encodedFrames) * ticksPerSecond / std::max<Tick>(1, now.elapsed);
                progress.outputBytes = encoder->bytes();
            }
            updateStats(progress, callback, report);
            if (now.revision == pos.revision && !now.stopping)
                wait(pos, std::min(pollPeriod, nextSlot * ticksPerSecond / config.fps - now.elapsed));
            pos = position();
        }

        {
            const std::scoped_lock lock(mutex_);
            if (discarding_) return {};
            if (pending.empty()) throw std::runtime_error("No screen frames were captured");
            if (!recording) stats_.state = RecorderState::Encoding;
        }
        if (!recording) notify(callback, stats());
        const auto end = std::max(pos.elapsed, pendingAt + ticksPerSecond / config.fps);
        audio.collect(pos.wallStart, pos.segmentStart, pos.elapsed);
        encoder->video(pending, pendingAt, end - pendingAt);
        audio.writeUntil(end, *encoder);
        encoder->finish();
        progress.state = RecorderState::Idle;
        progress.elapsedMs = pos.elapsed / 10'000;
        progress.effectiveFps = double(progress.encodedFrames) * ticksPerSecond / end;
        progress.outputBytes = encoder->bytes();
        if (recording) {
            const std::scoped_lock lock(mutex_);
            if (!discarding_) recording_ = std::move(recording);
        }
        return progress;
    }

    CaptureFrame capture_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::thread worker_;
    RecordStats stats_;
    Tick elapsed_ = 0;
    Tick wallStart_ = 0;
    Tick segmentStart_ = 0;
    bool active_ = false;
    bool initialized_ = false;
    bool stopping_ = false;
    bool discarding_ = false;
    std::shared_ptr<RecordingSpool> recording_;
    unsigned waiters_ = 0;
    uint64_t revision_ = 0;
};

}  // namespace

std::unique_ptr<IScreenRecorder> makeRecorder(CaptureFrame capture) {
    return std::make_unique<Recorder>(std::move(capture));
}

}  // namespace pixelpin::core::recorder

namespace pixelpin::core {

std::unique_ptr<contracts::IScreenRecorder> createScreenRecorder() {
    auto backend = std::shared_ptr(createCaptureBackend());
    return recorder::makeRecorder([backend = std::move(backend)](const contracts::PixelRect& region) {
        return backend->captureRegion(region);
    });
}

}  // namespace pixelpin::core
