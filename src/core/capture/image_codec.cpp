#include "swooframe/contracts/core_factories.hpp"
#include "image_export_exif.hpp"

#ifdef SWOOFRAME_WITH_EXTENDED_RASTER
#include "extended_image_codec.hpp"
#endif
#ifdef SWOOFRAME_WITH_AVIF
#include "avif_codec.hpp"
#endif

#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>

namespace swooframe::core {
namespace {

using namespace contracts;

class ImageCodec final : public IImageCodec {
public:
    std::vector<uint8_t> encode(const ImageBuffer& image, EncodedImageFormat format, int quality, bool writeExif) const override {
        if (image.empty()) return {};
        const bool supportsExif = format == EncodedImageFormat::Png || format == EncodedImageFormat::Jpeg ||
                                  format == EncodedImageFormat::Webp || format == EncodedImageFormat::Avif;
        const QByteArray exif = writeExif && supportsExif ? imageExifPayload(image.width(), image.height()) : QByteArray{};
#ifdef SWOOFRAME_WITH_EXTENDED_RASTER
        if (format == EncodedImageFormat::Tiff || format == EncodedImageFormat::Webp)
            return encodeExtendedRaster(image, format, quality, exif);
#endif
#ifdef SWOOFRAME_WITH_AVIF
        if (format == EncodedImageFormat::Avif) return encodeAvif(image, quality, exif);
#endif
        QByteArray name;
        switch (format) {
        case EncodedImageFormat::Png: name = "png"; break;
        case EncodedImageFormat::Jpeg: name = "jpeg"; break;
        case EncodedImageFormat::Webp: name = "webp"; break;
        case EncodedImageFormat::Bmp: name = "bmp"; break;
        case EncodedImageFormat::Tiff: name = "tiff"; break;
        case EncodedImageFormat::Avif: name = "avif"; break;
        default: return {};
        }
        QByteArray encoded;
        QBuffer buffer(&encoded);
        if (!buffer.open(QIODevice::WriteOnly)) return {};
        QImageWriter writer(&buffer, name);
        if (format == EncodedImageFormat::Jpeg || format == EncodedImageFormat::Webp || format == EncodedImageFormat::Avif)
            writer.setQuality(std::clamp(quality, 0, 100));
        const QImage source(image.rowPtr(0), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
        if (!writer.write(source) || !attachExifToQtImage(encoded, format, exif)) return {};
        const auto* bytes = reinterpret_cast<const uint8_t*>(encoded.constData());
        return {bytes, bytes + encoded.size()};
    }

    std::optional<ImageBuffer> decode(std::span<const uint8_t> bytes) const override {
        if (bytes.empty() || bytes.size() > 800000000) return {};
#ifdef SWOOFRAME_WITH_AVIF
        if (isAvif(bytes)) return decodeAvif(bytes);
#endif
        QByteArray data = QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        QBuffer buffer(&data);
        if (!buffer.open(QIODevice::ReadOnly)) return {};
        QImageReader reader(&buffer);
        reader.setDecideFormatFromContent(true);
        reader.setAutoTransform(true);
        const auto size = reader.size();
        if (size.isValid() && static_cast<int64_t>(size.width()) * size.height() > 200000000) return {};
        const auto image = reader.read().convertToFormat(QImage::Format_RGBA8888);
#ifdef SWOOFRAME_WITH_EXTENDED_RASTER
        if (image.isNull()) return decodeExtendedRaster(bytes);
#endif
        if (image.isNull() || static_cast<int64_t>(image.width()) * image.height() > 200000000) return {};
        return ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    }
};

}  // namespace

std::unique_ptr<contracts::IImageCodec> createImageCodec() {
    return std::make_unique<ImageCodec>();
}

}  // namespace swooframe::core
