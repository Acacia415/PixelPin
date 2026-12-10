#include "ocr_internal.hpp"

#include <limits>
#include <stdexcept>

#include <QPainter>
#include <QPolygonF>
#include <QTransform>
#include <QtMath>

namespace pixelpin::core::ocr {
namespace {

struct Token {
    std::string_view text;
    float confidence;
    int first, last;
};

QImage withoutAlpha(const QImage& source) {
    if (!source.hasAlphaChannel()) return source.convertToFormat(QImage::Format_RGB32);
    QImage rgb(source.size(), QImage::Format_RGB32);
    if (rgb.isNull()) return {};
    rgb.fill(Qt::white);
    QPainter painter(&rgb);
    painter.drawImage(0, 0, source);
    painter.end();
    return rgb;
}

std::vector<float> toChw(const QImage& source, int width, int paddedWidth, int height, std::stop_token stop) {
    const auto scaled = source.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (scaled.isNull()) throw std::runtime_error("Cannot allocate OCR image");
    const auto image = withoutAlpha(scaled);
    if (image.isNull()) throw std::runtime_error("Cannot allocate OCR image");
    const auto plane = static_cast<std::size_t>(paddedWidth) * height;
    std::vector<float> tensor(plane * 3);
    for (int y = 0; y < height; ++y) {
        if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            const auto i = static_cast<std::size_t>(y) * paddedWidth + x;
            const auto px = row[x];
            tensor[i] = qBlue(px) * (2.0f / 255.0f) - 1.0f;
            tensor[plane + i] = qGreen(px) * (2.0f / 255.0f) - 1.0f;
            tensor[2 * plane + i] = qRed(px) * (2.0f / 255.0f) - 1.0f;
        }
    }
    return tensor;
}

double length(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

QImage flattenRegion(const QImage& source, const Quad& corners) {
    const double w = std::max(length(corners[0], corners[1]), length(corners[3], corners[2]));
    const double h = std::max(length(corners[0], corners[3]), length(corners[1], corners[2]));
    if (w < 2 || h < 2) return {};
    const int width = std::clamp(qRound(w), 2, 2048);
    const int height = std::clamp(qRound(h), 2, 1024);
    const QPolygonF from{corners[0], corners[1], corners[2], corners[3]};
    const QPolygonF to{{0, 0}, {qreal(width), 0}, {qreal(width), qreal(height)}, {0, qreal(height)}};
    QTransform mapping;
    if (!QTransform::quadToQuad(from, to, mapping)) return {};
    QImage image(width, height, QImage::Format_RGB32);
    if (image.isNull()) return {};
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setTransform(mapping);
    painter.drawImage(0, 0, source);
    painter.end();
    return image;
}

std::array<PixelPoint, 4> toPixels(const Quad& quad) {
    std::array<PixelPoint, 4> polygon{};
    for (std::size_t i = 0; i < quad.size(); ++i) polygon[i] = {qRound(quad[i].x()), qRound(quad[i].y())};
    return polygon;
}

Quad slice(const Quad& q, double start, double end) {
    const auto lerp = [](QPointF a, QPointF b, double t) { return a + (b - a) * t; };
    return {lerp(q[0], q[1], start), lerp(q[0], q[1], end), lerp(q[3], q[2], end), lerp(q[3], q[2], start)};
}

bool latinPart(std::string_view text) {
    if (text.size() != 1) return false;
    const auto c = text.front();
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '\'';
}

std::vector<Token> decodeCtc(const FloatTensor& tensor, const std::vector<std::string>& alphabet, std::stop_token stop) {
    if (tensor.shape.size() != 3 || tensor.shape[0] != 1 || tensor.shape[1] < 1 ||
        tensor.shape[2] != static_cast<int64_t>(alphabet.size()))
        throw std::runtime_error("Unexpected OCR recognition output shape");
    const int steps = static_cast<int>(tensor.shape[1]);
    const int classes = static_cast<int>(tensor.shape[2]);
    std::vector<Token> tokens;
    int last = 0;
    for (int t = 0; t < steps; ++t) {
        if (stop.stop_requested()) return {};
        const auto* start = tensor.values.data() + static_cast<std::size_t>(t) * classes;
        const auto* best = std::max_element(start, start + classes);
        const int index = static_cast<int>(best - start);
        const float probability = std::isfinite(*best) ? std::clamp(*best, 0.0f, 1.0f) : 0.0f;
        if (!index) {
            last = 0;
            continue;
        }
        if (last != index) tokens.push_back({alphabet[index], probability, t, t});
        else {
            tokens.back().last = t;
            tokens.back().confidence = std::max(tokens.back().confidence, probability);
        }
        last = index;
    }
    return tokens;
}

void appendWords(OcrLine& line, std::span<const Token> tokens, const Quad& quad, double usableSteps, QSize size) {
    for (std::size_t i = 0; i < tokens.size();) {
        if (tokens[i].text == " ") { ++i; continue; }
        std::size_t end = i + 1;
        if (latinPart(tokens[i].text))
            while (end < tokens.size() && latinPart(tokens[end].text)) ++end;
        // CTC activations date the characters along the rectified line.
        const auto first = (i == 0 ? 0.0 : (tokens[i - 1].last + tokens[i].first + 1) * 0.5);
        const auto last = (end == tokens.size() ? usableSteps : (tokens[end - 1].last + tokens[end].first + 1) * 0.5);
        const auto a = std::clamp(first / usableSteps, 0.0, 1.0);
        const auto b = std::clamp(last / usableSteps, a, 1.0);
        OcrWord word;
        float sum = 0;
        for (auto j = i; j < end; ++j) {
            word.text += tokens[j].text;
            sum += tokens[j].confidence;
        }
        word.confidence = sum / static_cast<float>(end - i);
        word.polygon = toPixels(slice(quad, a, b));
        word.bounds = boundsFor(word.polygon, size.width(), size.height());
        line.words.push_back(std::move(word));
        i = end;
    }
}

std::optional<OcrLine> recognizeRegion(const QImage& source, Quad quad, const Models& models, std::stop_token stop) {
    auto crop = flattenRegion(source, quad);
    if (crop.isNull()) return {};
    const int orientationWidth = std::clamp(qCeil(48.0 * crop.width() / crop.height()), 1, 192);
    auto orientationInput = toChw(crop, orientationWidth, 192, 48, stop);
    const auto orientation = models.run(Model::Orientation, orientationInput, 48, 192, stop);
    if (orientation.values.size() == 2 && orientation.values[1] >= 0.90f) {
        crop = crop.transformed(QTransform().rotate(180));
        std::rotate(quad.begin(), quad.begin() + 2, quad.end());
    }
    const int width = std::clamp(qCeil(48.0 * crop.width() / crop.height()), 4, 2048);
    const int padded = std::max(320, ((width + 7) / 8) * 8);
    auto input = toChw(crop, width, padded, 48, stop);
    const auto predictions = models.run(Model::Recognition, input, 48, padded, stop);
    const auto tokens = decodeCtc(predictions, models.symbols(), stop);
    if (tokens.empty()) return {};
    OcrLine line;
    float confidence = 0;
    for (const auto& token : tokens) {
        line.text += token.text;
        confidence += token.confidence;
    }
    line.confidence = confidence / static_cast<float>(tokens.size());
    if (line.confidence < 0.5f) return {};
    line.polygon = toPixels(quad);
    line.bounds = boundsFor(line.polygon, source.width(), source.height());
    const auto steps = std::max<double>(tokens.back().last + 1, double(predictions.shape[1]) * width / padded);
    appendWords(line, tokens, quad, steps, source.size());
    return line;
}

}  // namespace

std::vector<OcrLine> recognizeLines(const ImageBuffer& image, const Models& models, std::stop_token stop) {
    const QImage rgba(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    constexpr double maxSide = 2000;
    const double shorter = std::min(rgba.width(), rgba.height());
    const double longer = std::max(rgba.width(), rgba.height());
    const auto scale = std::min(std::max(1.0, 736 / shorter), maxSide / longer);
    const auto width = std::max(32, qRound(rgba.width() * scale / 32) * 32);
    const auto height = std::max(32, qRound(rgba.height() * scale / 32) * 32);
    auto input = toChw(rgba, width, width, height, stop);
    const auto detections = models.run(Model::Detection, input, height, width, stop);
    if (detections.shape.size() != 4 || detections.shape[0] != 1 || detections.shape[1] != 1 ||
        detections.shape[2] <= 0 || detections.shape[2] > height || detections.shape[3] <= 0 || detections.shape[3] > width)
        throw std::runtime_error("Unexpected OCR detection output shape");

    const auto boxes = textRegions(detections.values, static_cast<int>(detections.shape[3]),
                                   static_cast<int>(detections.shape[2]), rgba.size(), stop);
    std::vector<OcrLine> lines;
    for (const auto& quad : boxes) {
        if (stop.stop_requested()) return {};
        if (auto line = recognizeRegion(rgba, quad, models, stop)) lines.push_back(std::move(*line));
    }
    return lines;
}

}  // namespace pixelpin::core::ocr
