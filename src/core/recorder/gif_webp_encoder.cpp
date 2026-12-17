#include "animation_internal.hpp"

#include <stdexcept>

#include <QDataStream>
#include <QSaveFile>
#include <QTemporaryFile>

namespace swooframe::core::recorder {
namespace {

void write(QIODevice& device, const QByteArray& bytes) {
    if (device.write(bytes) != bytes.size()) throw std::runtime_error("Could not write recording output");
}

void commit(QSaveFile& file) {
    if (!file.commit()) throw std::runtime_error("Could not publish recording output");
}

QByteArray chunk(const char* tag, const QByteArray& payload) {
    QByteArray result(tag, 4);
    appendLittle(result, static_cast<uint32_t>(payload.size()), 4);
    result.append(payload);
    if (payload.size() & 1) result.append('\0');
    return result;
}

class WebpEncoder final : public Encoder {
public:
    explicit WebpEncoder(const RecordConfig& config) : output_(qtPath(config.outputPath)) {
        if (!output_.open(QIODevice::WriteOnly)) throw std::runtime_error("Could not open WebP output");
        write(output_, QByteArray("RIFF\0\0\0\0WEBP", 12));
        QByteArray canvas("\x02\0\0\0", 4);
        appendLittle(canvas, config.region.width - 1, 3);
        appendLittle(canvas, config.region.height - 1, 3);
        write(output_, chunk("VP8X", canvas));
        write(output_, chunk("ANIM", QByteArray("\0\0\0\xff\0\0", 6)));
    }

    void video(const ImageBuffer& frame, Tick start, Tick duration) override {
        QByteArray image = chunk("VP8L", webpPixels(frame));
        auto millis = std::max<Tick>(1, (start + duration + 5000) / 10000 - (start + 5000) / 10000);
        while (millis > 0) {
            const auto delay = std::min<Tick>(millis, 0xff'ffff);
            QByteArray payload(6, '\0');
            appendLittle(payload, frame.width() - 1, 3);
            appendLittle(payload, frame.height() - 1, 3);
            appendLittle(payload, static_cast<uint32_t>(delay), 3);
            payload.append('\x02');
            payload.append(image);
            if (output_.pos() + payload.size() > 0xffff'fff0LL)
                throw std::runtime_error("WebP recording exceeds the RIFF container size limit");
            write(output_, chunk("ANMF", payload));
            millis -= delay;
        }
        size_ = static_cast<uint64_t>(output_.pos());
    }

    void finish(std::stop_token stop, const IScreenRecorder::ProgressCallback&) override {
        if (stop.stop_requested()) return;
        if (!output_.seek(4)) throw std::runtime_error("Could not update WebP file size");
        QByteArray length;
        appendLittle(length, static_cast<uint32_t>(size_ - 8), 4);
        write(output_, length);
        commit(output_);
    }

    uint64_t bytes() const override { return size_; }

private:
    QSaveFile output_;
    uint64_t size_ = 0;
};

QByteArray gifImageData(const ImageBuffer& frame, const GifPalette& palette) {
    constexpr int clear = 256, end = 257, dictionaryLimit = 4096;
    constexpr unsigned tableSize = 2 * dictionaryLimit;
    QByteArray stream;
    BitWriter bits(stream);
    std::array<int, tableSize> keys;
    std::array<uint16_t, tableSize> codes;
    keys.fill(-1);
    int next = end + 1, width = 9, prefix = -1;
    bits.put(clear, width);
    for (int y = 0; y < frame.height(); ++y) {
        const auto* pixel = frame.rowPtr(y);
        for (int x = 0; x < frame.width(); ++x, pixel += 4) {
            const int symbol = palette.index(pixel);
            if (prefix < 0) {
                prefix = symbol;
                continue;
            }
            const int key = (prefix << 8) | symbol;
            auto slot = (static_cast<uint32_t>(key) * 0x9e37'79b9u) >> 19;
            while (keys[slot] >= 0 && keys[slot] != key) slot = (slot + 1) & (tableSize - 1);
            if (keys[slot] == key) {
                prefix = codes[slot];
                continue;
            }
            bits.put(prefix, width);
            if (next == dictionaryLimit) {
                bits.put(clear, width);
                keys.fill(-1);
                next = end + 1;
                width = 9;
            } else {
                keys[slot] = key;
                codes[slot] = static_cast<uint16_t>(next++);
                if (next > (1 << width)) ++width;
            }
            prefix = symbol;
        }
    }
    bits.put(prefix, width);
    if (width < 12 && next == (1 << width)) ++width;
    bits.put(end, width);
    bits.finish();

    QByteArray result(1, '\x08');
    for (qsizetype i = 0; i < stream.size(); i += 255) {
        const auto length = std::min<qsizetype>(255, stream.size() - i);
        result.append(static_cast<char>(length));
        result.append(stream.constData() + i, length);
    }
    result.append('\0');
    return result;
}

class GifEncoder final : public Encoder {
public:
    explicit GifEncoder(const RecordConfig& config)
        : output_(qtPath(config.outputPath)), spool_(qtPath(config.outputPath) + QStringLiteral(".XXXXXX.frames")),
          width_(config.region.width), height_(config.region.height) {
        if (!spool_.open()) throw std::runtime_error("Could not create temporary GIF frame storage");
    }

    void video(const ImageBuffer& frame, Tick start, Tick duration) override {
        palette_.sample(frame);
        const auto stride = std::size_t(width_) * 4;
        QByteArray packed;
        if (stride != static_cast<std::size_t>(frame.stride())) {
            packed.resize(static_cast<qsizetype>(stride * height_));
            for (int y = 0; y < height_; ++y)
                std::memcpy(packed.data() + std::size_t(y) * stride, frame.rowPtr(y), stride);
        }
        const auto* bits = packed.isEmpty() ? frame.data() : reinterpret_cast<const uint8_t*>(packed.constData());
        auto compressed = qCompress(bits, static_cast<qsizetype>(stride * height_), 1);
        if (compressed.isEmpty()) throw std::runtime_error("Could not store a GIF frame");
        const auto delay = std::max<Tick>(1, (start + duration + 50000) / 100000 - (start + 50000) / 100000);
        QDataStream stream(&spool_);
        stream << qint64(delay) << quint32(compressed.size());
        if (stream.status() != QDataStream::Ok) throw std::runtime_error("Could not store GIF frame timing");
        write(spool_, compressed);
        estimate_ += uint64_t(width_) * height_ * 28 / 100;
    }

    void finish(std::stop_token stop, const IScreenRecorder::ProgressCallback& progress) override {
        if (stop.stop_requested()) return;
        if (!spool_.seek(0) || !output_.open(QIODevice::WriteOnly)) throw std::runtime_error("Could not open GIF output");
        palette_.build();
        QByteArray header("GIF89a");
        appendLittle(header, width_, 2);
        appendLittle(header, height_, 2);
        header.append("\xf7\0\0", 3);
        header.append(palette_.colors());
        header.append("\x21\xff\x0bNETSCAPE2.0\x03\x01\0\0\0", 19);
        write(output_, header);
        QDataStream stream(&spool_);
        ImageBuffer frame(width_, height_);
        while (!spool_.atEnd()) {
            if (stop.stop_requested()) return;
            qint64 delay;
            quint32 size;
            stream >> delay >> size;
            if (stream.status() != QDataStream::Ok || size > spool_.size() - spool_.pos())
                throw std::runtime_error("Could not read a saved GIF frame");
            const auto rgba = qUncompress(spool_.read(size));
            if (static_cast<std::size_t>(rgba.size()) != frame.byteCount())
                throw std::runtime_error("Could not restore a saved GIF frame");
            std::memcpy(frame.data(), rgba.constData(), frame.byteCount());
            const auto image = gifImageData(frame, palette_);
            while (delay > 0) {
                const auto part = std::min<qint64>(delay, 0xffff);
                writeFrame(image, static_cast<uint32_t>(part));
                delay -= part;
            }
            if (progress) progress(static_cast<int>(spool_.pos() * 100 / spool_.size()));
        }
        if (stop.stop_requested()) return;
        write(output_, QByteArray(1, '\x3b'));
        const auto size = output_.pos();
        commit(output_);
        estimate_ = static_cast<uint64_t>(size);
    }

    uint64_t bytes() const override { return estimate_; }

private:
    void writeFrame(const QByteArray& image, uint32_t delay) {
        QByteArray header("\x21\xf9\x04\x04", 4);
        appendLittle(header, delay, 2);
        header.append("\0\0\x2c\0\0\0\0", 7);
        appendLittle(header, width_, 2);
        appendLittle(header, height_, 2);
        header.append('\0');
        write(output_, header);
        write(output_, image);
    }

    QSaveFile output_;
    QTemporaryFile spool_;
    GifPalette palette_;
    int width_, height_;
    uint64_t estimate_ = 0;
};

}  // namespace

std::unique_ptr<Encoder> animatedEncoder(const RecordConfig& config) {
    if (config.format == RecordingFormat::Webp) return std::make_unique<WebpEncoder>(config);
    return std::make_unique<GifEncoder>(config);
}

}  // namespace swooframe::core::recorder
