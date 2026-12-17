#include "avif_codec.hpp"

#include <algorithm>
#include <memory>

#include <avif/avif.h>

namespace swooframe::core {
namespace {

struct AvifData {
    avifRWData bytes = AVIF_DATA_EMPTY;
    ~AvifData() { avifRWDataFree(&bytes); }
};

}  // namespace

std::vector<uint8_t> encodeAvif(const contracts::ImageBuffer& image, int quality, QByteArrayView exif) {
    const std::unique_ptr<avifImage, decltype(&avifImageDestroy)> frame(
        avifImageCreate(image.width(), image.height(), 8, AVIF_PIXEL_FORMAT_YUV444), avifImageDestroy);
    const std::unique_ptr<avifEncoder, decltype(&avifEncoderDestroy)> encoder(avifEncoderCreate(), avifEncoderDestroy);
    if (!frame || !encoder) return {};
    frame->colorPrimaries = AVIF_COLOR_PRIMARIES_BT709;
    frame->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_SRGB;
    frame->matrixCoefficients = AVIF_MATRIX_COEFFICIENTS_IDENTITY;
    frame->yuvRange = AVIF_RANGE_FULL;
    if (!exif.empty() && avifImageSetMetadataExif(frame.get(), reinterpret_cast<const uint8_t*>(exif.data()), exif.size())
                         != AVIF_RESULT_OK) return {};
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, frame.get());
    rgb.format = AVIF_RGB_FORMAT_RGBA;
    rgb.pixels = const_cast<uint8_t*>(image.data());
    rgb.rowBytes = image.stride();
    if (avifImageRGBToYUV(frame.get(), &rgb) != AVIF_RESULT_OK) return {};
    encoder->maxThreads = 2;
    encoder->speed = 8;
    encoder->quality = std::clamp(quality, AVIF_QUALITY_WORST, AVIF_QUALITY_BEST);
    encoder->qualityAlpha = AVIF_QUALITY_LOSSLESS;
    AvifData output;
    if (avifEncoderWrite(encoder.get(), frame.get(), &output.bytes) != AVIF_RESULT_OK) return {};
    return {output.bytes.data, output.bytes.data + output.bytes.size};
}

bool isAvif(std::span<const uint8_t> bytes) {
    const avifROData view{bytes.data(), bytes.size()};
    return avifPeekCompatibleFileType(&view);
}

std::optional<contracts::ImageBuffer> decodeAvif(std::span<const uint8_t> bytes) {
    const std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(), avifDecoderDestroy);
    const std::unique_ptr<avifImage, decltype(&avifImageDestroy)> frame(avifImageCreateEmpty(), avifImageDestroy);
    if (!decoder || !frame) return {};
    decoder->maxThreads = 2;
    decoder->imageSizeLimit = 200000000;
    if (avifDecoderReadMemory(decoder.get(), frame.get(), bytes.data(), bytes.size()) != AVIF_RESULT_OK) return {};
    contracts::ImageBuffer image(frame->width, frame->height);
    if (image.empty()) return {};
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, frame.get());
    rgb.format = AVIF_RGB_FORMAT_RGBA;
    rgb.depth = 8;
    rgb.pixels = image.data();
    rgb.rowBytes = image.stride();
    if (avifImageYUVToRGB(frame.get(), &rgb) != AVIF_RESULT_OK) return {};
    return image;
}

}  // namespace swooframe::core
