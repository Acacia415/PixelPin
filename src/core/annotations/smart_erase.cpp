#include "annotation_internal.hpp"

#ifdef SWOOFRAME_WITH_OPENCV
#include <algorithm>
#include <array>
#include <cmath>

#include <QPainter>

#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>
#endif

namespace swooframe::core::annotations {

#ifdef SWOOFRAME_WITH_OPENCV
namespace {

cv::Mat rectangleMask(const QPainterPath& path, const QRect& roi) {
    QImage drawn(roi.size(), QImage::Format_RGB32);
    drawn.fill(Qt::black);
    QPainter painter(&drawn);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(-roi.topLeft());
    painter.fillPath(path, Qt::white);
    painter.end();
    const auto gray = drawn.convertToFormat(QImage::Format_Grayscale8);
    const cv::Mat values(gray.height(), gray.width(), CV_8UC1, const_cast<uchar*>(gray.constBits()), gray.bytesPerLine());
    cv::Mat binary;
    cv::compare(values, 0, binary, cv::CMP_GT);
    return binary;
}

cv::Scalar medianColor(const cv::Mat& bgr, const cv::Mat& ring, int samples) {
    std::array<std::array<int, 256>, 3> histogram{};
    for (int y = 0; y < bgr.rows; ++y) {
        const auto* pixels = bgr.ptr<cv::Vec3b>(y);
        const auto* selected = ring.empty() ? nullptr : ring.ptr<uchar>(y);
        for (int x = 0; x < bgr.cols; ++x) {
            if (selected && !selected[x]) continue;
            for (int channel = 0; channel < 3; ++channel) ++histogram[channel][pixels[x][channel]];
        }
    }
    cv::Scalar color;
    for (int channel = 0; channel < 3; ++channel) {
        int lower = -1, higher = -1, count = 0;
        for (int value = 0; value < 256; ++value) {
            count += histogram[channel][value];
            if (lower < 0 && count > (samples - 1) / 2) lower = value;
            if (count > samples / 2) { higher = value; break; }
        }
        color[channel] = std::nearbyint((lower + higher) * 0.5);
    }
    return color;
}

cv::Mat repairedPixels(const cv::Mat& bgr, const cv::Mat& mask) {
    const auto kernel = [](int size) { return cv::getStructuringElement(cv::MORPH_ELLIPSE, {size, size}); };
    cv::Mat ring, spread;
    cv::dilate(mask, spread, kernel(11));
    cv::subtract(spread, mask, ring);
    int samples = cv::countNonZero(ring);
    if (samples == 0) {
        cv::bitwise_not(mask, ring);
        samples = cv::countNonZero(ring);
    }
    if (samples == 0) {
        ring.release();
        samples = bgr.rows * bgr.cols;
    }

    cv::Scalar mean, deviation;
    cv::meanStdDev(bgr, mean, deviation, ring);
    const auto maximum = std::max({deviation[0], deviation[1], deviation[2]});
    cv::Mat repaired;
    if (maximum <= 3.5 && samples >= 8) {
        repaired = bgr.clone();
        repaired.setTo(medianColor(bgr, ring, samples), mask);
    } else if (maximum <= 16.0) {
        cv::inpaint(bgr, mask, repaired, 5.0, cv::INPAINT_NS);
        cv::Mat smooth, inner;
        cv::bilateralFilter(repaired, smooth, 5, 18, 18);
        cv::erode(mask, inner, kernel(3));
        smooth.copyTo(repaired, inner);
    } else {
        cv::inpaint(bgr, mask, repaired, 6.0, cv::INPAINT_TELEA);
    }
    return repaired;
}

QImage repairedImage(const QImage& source, const cv::Mat& mask) {
    const cv::Mat rgba(source.height(), source.width(), CV_8UC4, const_cast<uchar*>(source.constBits()), source.bytesPerLine());
    cv::Mat bgr, dilated;
    cv::cvtColor(rgba, bgr, cv::COLOR_RGBA2BGR);
    cv::dilate(mask, dilated, cv::getStructuringElement(cv::MORPH_ELLIPSE, {5, 5}));
    const auto repaired = repairedPixels(bgr, dilated);
    cv::Mat opacity;
    dilated.convertTo(opacity, CV_32F, 1.0 / 255.0);
    cv::GaussianBlur(opacity, opacity, {3, 3}, 0.8);
    auto output = source.copy();
    for (int y = 0; y < output.height(); ++y) {
        auto* line = output.scanLine(y);
        const auto* original = source.constScanLine(y);
        const auto* restored = repaired.ptr<cv::Vec3b>(y);
        const auto* amount = opacity.ptr<float>(y);
        const auto* active = mask.ptr<uchar>(y);
        for (int x = 0; x < output.width(); ++x) {
            const float a = active[x] ? 1.0f : amount[x];
            if (a <= 0) continue;
            for (int c = 0; c < 3; ++c)
                line[4 * x + c] = uchar(std::clamp(std::nearbyint((1 - a) * original[4 * x + c] + a * restored[x][2 - c]),
                                                  0.0f, 255.0f));
        }
    }
    return output;
}

}  // namespace
#endif

bool drawSmartErase(QImage& canvas, const QImage& clean, const QPainterPath& mask, const QPainterPath& clip) {
#ifdef SWOOFRAME_WITH_OPENCV
    const QRect visible = mask.boundingRect().toAlignedRect().intersected(clean.rect());
    if (visible.isEmpty()) return true;
    const int padding = std::clamp(int(std::nearbyint(std::max(visible.width(), visible.height()) * 0.45)), 14, 48);
    const auto roi = visible.adjusted(-padding, -padding, padding, padding).intersected(clean.rect());
    if (roi.width() < 2 || roi.height() < 2) return true;
    try {
        const auto binary = rectangleMask(mask, roi);
        if (cv::countNonZero(binary) == 0) return true;
        const auto repair = repairedImage(clean.copy(roi), binary);
        QPainter painter(&canvas);
        painter.setClipPath(clip);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(roi.topLeft(), repair);
        return true;
    } catch (const cv::Exception&) {
        return false;
    }
#else
    (void)canvas;
    (void)clean;
    (void)mask;
    (void)clip;
    return false;
#endif
}

}  // namespace swooframe::core::annotations
