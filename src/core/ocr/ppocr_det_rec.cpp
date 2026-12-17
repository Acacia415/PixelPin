#include "ocr_internal.hpp"

#include <limits>
#include <numbers>
#include <stdexcept>

#include <QPainter>
#include <QPolygonF>
#include <QTransform>
#include <QtMath>

#ifdef SWOOFRAME_WITH_OPENCV_OCR
#include <opencv2/geometry/2d.hpp>
#include <opencv2/imgproc.hpp>
#endif

namespace swooframe::core::ocr {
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

QImage resizeRaster(const QImage& source, QSize size) {
#ifdef SWOOFRAME_WITH_OPENCV_OCR
    const auto rgb = withoutAlpha(source);
    QImage image(size, QImage::Format_RGB32);
    if (rgb.isNull() || image.isNull()) return {};
    const cv::Mat input(rgb.height(), rgb.width(), CV_8UC4, const_cast<uchar*>(rgb.constBits()), rgb.bytesPerLine());
    cv::Mat output(image.height(), image.width(), CV_8UC4, image.bits(), image.bytesPerLine());
    cv::resize(input, output, output.size());
    return image;
#else
    return withoutAlpha(source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
#endif
}

std::vector<float> toChw(const QImage& source, int width, int paddedWidth, int height, std::stop_token stop) {
    const auto image = resizeRaster(source, {width, height});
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

QSize regionSize(const Quad& corners) {
    const double w = std::max(length(corners[0], corners[1]), length(corners[3], corners[2]));
    const double h = std::max(length(corners[0], corners[3]), length(corners[1], corners[2]));
    return {std::clamp(int(w), 2, 2048), std::clamp(int(h), 2, 1024)};
}

QImage flattenRegion(const QImage& source, const Quad& corners) {
    const auto size = regionSize(corners);
    QImage image(size, QImage::Format_RGB32);
    if (image.isNull()) return {};
    const QPolygonF from{corners[0], corners[1], corners[2], corners[3]};
    const QPolygonF to{{0, 0}, {qreal(size.width()), 0}, {qreal(size.width()), qreal(size.height())},
                       {0, qreal(size.height())}};
    QTransform mapping;
    if (!QTransform::quadToQuad(from, to, mapping)) return {};
#ifdef SWOOFRAME_WITH_OPENCV_OCR
    const auto rgb = withoutAlpha(source);
    if (rgb.isNull()) return {};
    const cv::Matx33d transform(mapping.m11(), mapping.m21(), mapping.m31(), mapping.m12(), mapping.m22(),
                               mapping.m32(), mapping.m13(), mapping.m23(), mapping.m33());
    const cv::Mat input(rgb.height(), rgb.width(), CV_8UC4, const_cast<uchar*>(rgb.constBits()), rgb.bytesPerLine());
    cv::Mat output(image.height(), image.width(), CV_8UC4, image.bits(), image.bytesPerLine());
    cv::warpPerspective(input, output, transform, output.size(), cv::INTER_CUBIC, cv::BORDER_REPLICATE);
#else
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setTransform(mapping);
    painter.drawImage(0, 0, source);
    painter.end();
#endif
    return image;
}

std::array<PixelPoint, 4> toPixels(const Quad& quad) {
    std::array<PixelPoint, 4> polygon{};
    for (std::size_t i = 0; i < quad.size(); ++i) polygon[i] = {qRound(quad[i].x()), qRound(quad[i].y())};
    return polygon;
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

void appendCharacters(OcrLine& line, std::span<const Token> tokens, const Quad& quad,
                      double usableSteps, QSize cropSize, QSize size, bool vertical = false) {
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
    const auto columnWidth = cropSize.width() / usableSteps;
    const auto halfWidth = columnWidth * (runs ? meanStep / runs : usableSteps / characters.size()) * 0.5;
    std::erase_if(characters, [](const Character& character) { return character.firstChar.isSpace(); });
    for (auto& character : characters) {
        const auto center = (character.token->first + 0.5) * columnWidth;
        character.left = std::clamp(int(center - halfWidth), 0, cropSize.width());
        character.right = std::clamp(int(center + halfWidth), int(character.left), cropSize.width());
    }
    for (std::size_t i = 1; i < characters.size(); ++i) {
        auto& previous = characters[i - 1];
        auto& current = characters[i];
        if (previous.right > current.left) {
            const auto middle = (previous.right + current.left) * 0.5;
            previous.right = current.left = middle;
        }
    }
    const double width = std::max(1, int(length(quad[0], quad[1])));
    const double height = std::max(1, int(length(quad[0], quad[3])));
#ifdef SWOOFRAME_WITH_OPENCV_OCR
    // Fit the transform in coordinates relative to the detected region, as RapidOCR does.
    const double x = std::min({quad[0].x(), quad[1].x(), quad[2].x(), quad[3].x()});
    const double y = std::min({quad[0].y(), quad[1].y(), quad[2].y(), quad[3].y()});
    std::array<cv::Point2f, 4> source;
    for (std::size_t i = 0; i < source.size(); ++i)
        source[i] = {float(quad[i].x() - x), float(quad[i].y() - y)};
    const std::array<cv::Point2f, 4> target{{{0, 0}, {float(width), 0},
                                            {float(width), float(height)}, {0, float(height)}}};
    cv::Matx33d inverse;
    if (!cv::invert(cv::getPerspectiveTransform(source.data(), target.data()), inverse)) return;
    const auto project = [&](QPointF point) -> QPointF {
        const auto mapped = inverse * cv::Vec3d(point.x(), point.y(), 1);
        return {mapped[0] / mapped[2] + x, mapped[1] / mapped[2] + y};
    };
#else
    QTransform mapping;
    if (!QTransform::quadToQuad(QPolygonF{{0, 0}, {width, 0}, {width, height}, {0, height}},
                                QPolygonF{quad[0], quad[1], quad[2], quad[3]}, mapping)) return;
    const auto project = [&](QPointF point) { return mapping.map(point); };
#endif
    for (const auto& character : characters) {
        const double l = character.left, r = character.right;
        const double bottom = cropSize.height();
        std::array<QPointF, 4> corners{{{l, 0}, {r, 0}, {r, bottom}, {l, bottom}}};
        for (auto& corner : corners) {
            if (vertical) {
                const double angle = -std::numbers::pi / 2;
                corner = {corner.x() * std::cos(angle) + corner.y() * std::sin(angle) + width,
                          corner.y() * std::cos(angle) - corner.x() * std::sin(angle)};
            }
            corner = project(corner);
        }
        if (std::ranges::any_of(corners, [](QPointF p) { return !qIsFinite(p.x()) || !qIsFinite(p.y()); }))
            continue;
        std::array<PixelPoint, 4> polygon{};
        for (std::size_t i = 0; i < polygon.size(); ++i)
            polygon[i] = {int(std::clamp(corners[i].x(), 0.0, double(size.width()))),
                          int(std::clamp(corners[i].y(), 0.0, double(size.height())))};
        const auto bounds = boundsFor(polygon, size.width(), size.height());
        line.words.push_back({std::string(character.token->text), bounds, polygon, character.token->confidence});
    }
}

std::optional<OcrLine> recognizeRegion(const QImage& source, Quad quad, double maxRatio,
                                       const Models& models, std::stop_token stop) {
    const auto lineQuad = quad;
    auto crop = flattenRegion(source, quad);
    if (crop.isNull()) return {};
    const bool vertical = crop.height() >= crop.width() * 1.5;
    if (vertical) {
        crop = crop.transformed(QTransform().rotate(-90));
        std::rotate(quad.begin(), quad.begin() + 1, quad.end());
    }
    const int orientationWidth = std::clamp(qCeil(48.0 * crop.width() / crop.height()), 1, 192);
    auto orientationInput = toChw(crop, orientationWidth, 192, 48, stop);
    const auto orientation = models.run(Model::Orientation, orientationInput, 48, 192, stop);
    const bool upsideDown = orientation.values.size() == 2 && orientation.values[1] >= 0.90f;
    if (upsideDown) {
        crop = crop.transformed(QTransform().rotate(180));
        std::rotate(quad.begin(), quad.begin() + 2, quad.end());
    }
    const auto ratio = std::min(double(crop.width()) / crop.height(), maxRatio);
    const int padded = std::clamp(int(48 * maxRatio), 320, 2048);
    const int width = std::clamp(qCeil(48 * ratio), 1, padded);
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
    line.polygon = toPixels(lineQuad);
    line.bounds = boundsFor(line.polygon, source.width(), source.height());
    const auto steps = double(predictions.shape[1]) * ratio / maxRatio;
#ifdef SWOOFRAME_WITH_OPENCV_OCR
    appendCharacters(line, tokens, upsideDown ? quad : lineQuad, steps, crop.size(),
                     source.size(), vertical && !upsideDown);
#else
    appendCharacters(line, tokens, quad, steps, crop.size(), source.size());
#endif
    return line;
}

}  // namespace

std::vector<OcrLine> recognizeLines(const ImageBuffer& image, const Models& models, std::stop_token stop) {
    const QImage source(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    auto raster = withoutAlpha(source);
    if (raster.isNull()) throw std::runtime_error("Cannot allocate OCR image");
    constexpr double maxSide = 2000;
    const auto multipleOf32 = [](double side) {
        return std::max(32, int(std::nearbyint(std::floor(side) / 32)) * 32);
    };
    const double inputScale = std::min(1.0, maxSide / std::max(raster.width(), raster.height()));
    if (inputScale < 1.0) {
        raster = resizeRaster(raster, {multipleOf32(raster.width() * inputScale),
                                      multipleOf32(raster.height() * inputScale)});
        if (raster.isNull()) throw std::runtime_error("Cannot allocate OCR image");
    }
    const QSize content = raster.size();
    int padding = 0;
    // RapidOCR pads short and very wide inputs with black above and below the image.
    if (raster.height() <= 30 || raster.width() > 8LL * raster.height()) {
        const int targetHeight = 2 * std::max(30, raster.width() / 8);
        padding = std::abs(targetHeight - raster.height()) / 2;
        QImage padded(raster.width(), raster.height() + 2 * padding, QImage::Format_RGB32);
        if (padded.isNull()) throw std::runtime_error("Cannot allocate OCR image");
        padded.fill(Qt::black);
        {
            QPainter painter(&padded);
            painter.drawImage(0, padding, raster);
        }
        raster = std::move(padded);
    }
    const double shorter = std::min(raster.width(), raster.height());
    const double longer = std::max(raster.width(), raster.height());
    // Bound the detector tensor on extreme aspect ratios before allocating it.
    const auto scale = std::min(std::max(1.0, 736 / shorter), 6000.0 / longer);
    const auto width = multipleOf32(raster.width() * scale);
    const auto height = multipleOf32(raster.height() * scale);
    auto input = toChw(raster, width, width, height, stop);
    const auto detections = models.run(Model::Detection, input, height, width, stop);
    if (detections.shape.size() != 4 || detections.shape[0] != 1 || detections.shape[1] != 1 ||
        detections.shape[2] <= 0 || detections.shape[2] > height || detections.shape[3] <= 0 || detections.shape[3] > width)
        throw std::runtime_error("Unexpected OCR detection output shape");

    auto boxes = textRegions(detections.values, static_cast<int>(detections.shape[3]),
                             static_cast<int>(detections.shape[2]), raster.size(), stop);
    std::stable_sort(boxes.begin(), boxes.end(), [](const Quad& a, const Quad& b) { return a[0].y() < b[0].y(); });
    const double rowThreshold = 10.0 * raster.height() / detections.shape[2];
    for (auto first = boxes.begin(); first != boxes.end();) {
        auto end = std::next(first);
        while (end != boxes.end() && (*end)[0].y() - (*std::prev(end))[0].y() < rowThreshold) ++end;
        std::stable_sort(first, end, [](const Quad& a, const Quad& b) { return a[0].x() < b[0].x(); });
        first = end;
    }
    std::vector<std::pair<double, std::size_t>> order;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto size = regionSize(boxes[i]);
        const auto ratio = size.height() >= size.width() * 1.5 ? double(size.height()) / size.width()
                                                               : double(size.width()) / size.height();
        order.emplace_back(ratio, i);
    }
    std::sort(order.begin(), order.end());
    // Match the recognition width of each group without keeping all rectified crops in memory.
    std::vector<double> maxRatios(boxes.size());
    for (std::size_t begin = 0; begin < order.size();) {
        const auto end = std::min(order.size(), begin + 6);
        const auto maxRatio = std::clamp(order[end - 1].first, 320.0 / 48, 2048.0 / 48);
        for (; begin < end; ++begin) maxRatios[order[begin].second] = maxRatio;
    }
    std::vector<OcrLine> lines;
    const double xScale = double(image.width()) / content.width();
    const double yScale = double(image.height()) / content.height();
    const auto restoreCoordinates = [&](auto& item) {
        for (auto& point : item.polygon) {
            point.x = std::clamp(qRound(point.x * xScale), 0, image.width());
            point.y = std::clamp(qRound((point.y - padding) * yScale), 0, image.height());
        }
        item.bounds = boundsFor(item.polygon, image.width(), image.height());
    };
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        if (stop.stop_requested()) return {};
        if (auto line = recognizeRegion(raster, boxes[i], maxRatios[i], models, stop)) {
            if (padding || content != source.size()) {
                restoreCoordinates(*line);
                for (auto& character : line->words) restoreCoordinates(character);
            }
            lines.push_back(std::move(*line));
        }
    }
    return lines;
}

}  // namespace swooframe::core::ocr
