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

bool isCjk(QChar character) {
    const auto value = character.unicode();
    return (value >= 0x4e00 && value <= 0x9fff) || (value >= 0x3000 && value <= 0x303f) ||
           (value >= 0xff00 && value <= 0xffef);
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

void appendCharacters(OcrLine& line, std::span<const Token> tokens, const Quad& quad, double usableSteps, QSize size) {
    struct Character {
        const Token* token;
        QChar firstChar;
        double left = 0;
        double right = 0;
    };
    std::vector<Character> characters;
    characters.reserve(tokens.size());
    for (const auto& token : tokens) {
        const auto text = QString::fromUtf8(token.text);
        if (!text.isEmpty()) characters.push_back({&token, text.front()});
    }
    if (characters.empty()) return;

    double meanStep = 0;
    int runs = 0;
    for (std::size_t first = 0; first < characters.size();) {
        if (characters[first].firstChar.isSpace()) {
            ++first;
            continue;
        }
        auto end = first + 1;
        const bool cjk = isCjk(characters[first].firstChar);
        while (end < characters.size() && !characters[end].firstChar.isSpace() &&
               isCjk(characters[end].firstChar) == cjk &&
               characters[end].token->first - characters[end - 1].token->first <= 5) ++end;
        if (end - first > 1) {
            meanStep += double(characters[end - 1].token->first - characters[first].token->first) / (end - first - 1);
            ++runs;
        }
        first = end;
    }
    const auto halfWidth = (runs ? meanStep / runs : usableSteps / characters.size()) * 0.5;
    std::erase_if(characters, [](const Character& character) { return character.firstChar.isSpace(); });
    for (auto& character : characters) {
        const auto center = character.token->first + 0.5;
        character.left = std::clamp((center - halfWidth) / usableSteps, 0.0, 1.0);
        character.right = std::clamp((center + halfWidth) / usableSteps, character.left, 1.0);
    }
    for (std::size_t i = 1; i < characters.size(); ++i) {
        auto& previous = characters[i - 1];
        auto& current = characters[i];
        if (previous.right > current.left) {
            const auto middle = (previous.right + current.left) * 0.5;
            previous.right = current.left = middle;
        }
    }
    for (const auto& character : characters) {
        const auto polygon = toPixels(slice(quad, character.left, character.right));
        const auto bounds = boundsFor(polygon, size.width(), size.height());
        line.words.push_back({std::string(character.token->text), bounds, polygon, character.token->confidence});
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
    appendCharacters(line, tokens, quad, steps, source.size());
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

    auto boxes = textRegions(detections.values, static_cast<int>(detections.shape[3]),
                             static_cast<int>(detections.shape[2]), rgba.size(), stop);
    std::stable_sort(boxes.begin(), boxes.end(), [](const Quad& a, const Quad& b) { return a[0].y() < b[0].y(); });
    const double rowThreshold = 10.0 * rgba.height() / detections.shape[2];
    for (auto first = boxes.begin(); first != boxes.end();) {
        auto end = std::next(first);
        while (end != boxes.end() && (*end)[0].y() - (*std::prev(end))[0].y() < rowThreshold) ++end;
        std::stable_sort(first, end, [](const Quad& a, const Quad& b) { return a[0].x() < b[0].x(); });
        first = end;
    }
    std::vector<OcrLine> lines;
    for (const auto& quad : boxes) {
        if (stop.stop_requested()) return {};
        if (auto line = recognizeRegion(rgba, quad, models, stop)) lines.push_back(std::move(*line));
    }
    return lines;
}

}  // namespace pixelpin::core::ocr
