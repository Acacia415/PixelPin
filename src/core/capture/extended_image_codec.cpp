#include "extended_image_codec.hpp"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace swooframe::core {
namespace {

using namespace contracts;

constexpr int64_t pixelLimit = 200000000;

bool isWebp(std::span<const uint8_t> bytes) {
    return bytes.size() >= 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
           std::memcmp(bytes.data() + 8, "WEBP", 4) == 0;
}

bool isTiff(std::span<const uint8_t> bytes) {
    return bytes.size() >= 8 &&
        (std::memcmp(bytes.data(), "II\x2a\0", 4) == 0 || std::memcmp(bytes.data(), "MM\0\x2a", 4) == 0 ||
         std::memcmp(bytes.data(), "II\x2b\0", 4) == 0 || std::memcmp(bytes.data(), "MM\0\x2b", 4) == 0);
}

}  // namespace

std::vector<uint8_t> encodeExtendedRaster(const ImageBuffer& image, EncodedImageFormat format, int quality,
                                          QByteArrayView exif) {
    if (static_cast<int64_t>(image.width()) * image.height() > pixelLimit) return {};
    try {
        const cv::Mat rgba(image.height(), image.width(), CV_8UC4, const_cast<uint8_t*>(image.data()), image.stride());
        cv::Mat bgra;
        cv::cvtColor(rgba, bgra, cv::COLOR_RGBA2BGRA);
        std::vector<uint8_t> encoded;
        if (format == EncodedImageFormat::Tiff) {
            if (!cv::imencode(".tiff", bgra, encoded, {cv::IMWRITE_TIFF_COMPRESSION, cv::IMWRITE_TIFF_COMPRESSION_LZW,
                      cv::IMWRITE_TIFF_RESUNIT, 2, cv::IMWRITE_TIFF_XDPI, 300, cv::IMWRITE_TIFF_YDPI, 300})) return {};
        } else {
            const auto mode = quality >= 100 ? cv::IMWRITE_WEBP_LOSSLESS_PRESERVE_COLOR : cv::IMWRITE_WEBP_LOSSLESS_OFF;
            const std::vector<int> params{cv::IMWRITE_WEBP_QUALITY, std::clamp(quality, 1, 100),
                                          cv::IMWRITE_WEBP_LOSSLESS_MODE, mode};
            if (exif.empty()) {
                if (!cv::imencode(".webp", bgra, encoded, params)) return {};
            } else {
                const cv::Mat metadata(1, static_cast<int>(exif.size()), CV_8UC1, const_cast<char*>(exif.data()));
                if (!cv::imencodeWithMetadata(".webp", bgra, {cv::IMAGE_METADATA_EXIF}, std::vector<cv::Mat>{metadata},
                                              encoded, params)) return {};
            }
        }
        return encoded;
    } catch (const cv::Exception&) {
        return {};
    }
}

std::optional<ImageBuffer> decodeExtendedRaster(std::span<const uint8_t> bytes) {
    if (!isWebp(bytes) && !isTiff(bytes)) return {};
    try {
        const cv::Mat buffer(1, static_cast<int>(bytes.size()), CV_8UC1, const_cast<uint8_t*>(bytes.data()));
        const cv::Mat decoded = cv::imdecode(buffer, cv::IMREAD_UNCHANGED | cv::IMREAD_IGNORE_ORIENTATION);
        if (decoded.empty() || static_cast<int64_t>(decoded.cols) * decoded.rows > pixelLimit) return {};
        cv::Mat normalized = decoded;
        if (decoded.depth() != CV_8U) {
            const double scale = decoded.depth() == CV_16U ? 1.0 / 257.0 : 255.0;
            decoded.convertTo(normalized, CV_8U, scale);
        }
        cv::Mat rgba;
        const int channels = normalized.channels();
        if (channels == 4) cv::cvtColor(normalized, rgba, cv::COLOR_BGRA2RGBA);
        else if (channels == 3) cv::cvtColor(normalized, rgba, cv::COLOR_BGR2RGBA);
        else if (channels == 1) cv::cvtColor(normalized, rgba, cv::COLOR_GRAY2RGBA);
        else return {};
        return ImageBuffer::fromRaw(rgba.data, rgba.cols, rgba.rows, static_cast<int>(rgba.step));
    } catch (const cv::Exception&) {
        return {};
    }
}

}  // namespace swooframe::core
