#include "ocr_internal.hpp"

#include <memory>

#include <QString>

#include "third_party/quirc/quirc.h"

namespace swooframe::core::ocr {

PixelRect boundsFor(const std::array<PixelPoint, 4>& points, int width, int height) {
    if (width < 1 || height < 1) return {};
    const auto [left, right] = std::minmax_element(points.begin(), points.end(),
        [](PixelPoint a, PixelPoint b) { return a.x < b.x; });
    const auto [top, bottom] = std::minmax_element(points.begin(), points.end(),
        [](PixelPoint a, PixelPoint b) { return a.y < b.y; });
    const int x = std::clamp(left->x, 0, width - 1);
    const int y = std::clamp(top->y, 0, height - 1);
    return {x, y, std::clamp(right->x, x + 1, width) - x, std::clamp(bottom->y, y + 1, height) - y};
}

std::vector<QrCodeHit> findQrCodes(const ImageBuffer& image, std::stop_token stop) {
    if (image.width() < 8 || image.height() < 8 || stop.stop_requested()) return {};
    using Decoder = std::unique_ptr<quirc, decltype(&quirc_destroy)>;
    Decoder decoder(quirc_new(), &quirc_destroy);
    constexpr int border = 12;
    const QSize size = QSize(image.width(), image.height()).boundedTo(QSize(3200, 3200));
    QSize target(image.width(), image.height());
    if (size != target) target.scale(size, Qt::KeepAspectRatio);
    if (!decoder || target.width() < 8 || target.height() < 8 ||
        quirc_resize(decoder.get(), target.width() + 2 * border, target.height() + 2 * border) < 0)
        return {};

    std::vector<QrCodeHit> hits;
    for (bool inverted : {false, true}) {
        int width = 0, height = 0;
        auto* grayscale = quirc_begin(decoder.get(), &width, &height);
        std::fill_n(grayscale, static_cast<std::size_t>(width) * height, uint8_t(255));
        for (int y = 0; y < target.height(); ++y) {
            if (stop.stop_requested()) return {};
            const auto* row = image.rowPtr(int(int64_t(y) * image.height() / target.height()));
            auto* out = grayscale + (y + border) * width + border;
            for (int x = 0; x < target.width(); ++x) {
                const auto* pixel = row + (int64_t(x) * image.width() / target.width()) * 4;
                const int value = (77 * pixel[0] + 150 * pixel[1] + 29 * pixel[2]) >> 8;
                const int gray = (pixel[3] * (inverted ? 255 - value : value) + (255 - pixel[3]) * 255) / 255;
                out[x] = static_cast<uint8_t>(gray);
            }
        }
        quirc_end(decoder.get());
        if (stop.stop_requested()) return {};
        for (int i = 0; i < quirc_count(decoder.get()); ++i) {
            if (stop.stop_requested()) return {};
            quirc_code code{};
            quirc_data data{};
            quirc_extract(decoder.get(), i, &code);
            if (quirc_decode(&code, &data) != QUIRC_SUCCESS) {
                quirc_flip(&code);
                if (quirc_decode(&code, &data) != QUIRC_SUCCESS) continue;
            }
            if (!data.payload_len) continue;

            QrCodeHit hit;
            const QByteArrayView payload(reinterpret_cast<const char*>(data.payload), data.payload_len);
            if (data.eci == QUIRC_ECI_ISO_8859_1) hit.payload = QString::fromLatin1(payload).toStdString();
            else hit.payload.assign(payload.data(), static_cast<std::size_t>(payload.size()));
            for (std::size_t j = 0; j < hit.corners.size(); ++j) {
                const auto& corner = code.corners[j];
                hit.corners[j] = {std::clamp(qRound(double(corner.x - border) * image.width() / target.width()), 0, image.width()),
                                  std::clamp(qRound(double(corner.y - border) * image.height() / target.height()), 0, image.height())};
            }
            hit.bounds = boundsFor(hit.corners, image.width(), image.height());
            hits.push_back(std::move(hit));
        }
        if (!hits.empty()) break;
    }
    std::sort(hits.begin(), hits.end(), [](const QrCodeHit& a, const QrCodeHit& b) {
        return std::tie(a.bounds.y, a.bounds.x) < std::tie(b.bounds.y, b.bounds.x);
    });
    return hits;
}

}  // namespace swooframe::core::ocr
