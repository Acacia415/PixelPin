#include "ocr_internal.hpp"

#include <QLineF>
#include <opencv2/geometry/2d.hpp>
#include <opencv2/imgproc.hpp>

namespace swooframe::core::ocr {
namespace {

std::array<cv::Point2f, 4> corners(const cv::RotatedRect& rect) {
    std::array<cv::Point2f, 4> points;
    rect.points(points.data());
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
    if (points[0].y >= points[1].y) std::swap(points[0], points[1]);
    if (points[2].y >= points[3].y) std::swap(points[2], points[3]);
    return {points[0], points[2], points[3], points[1]};
}

double confidence(const cv::Mat& probabilities, const std::array<cv::Point2f, 4>& points) {
    const auto roi = cv::boundingRect(std::vector(points.begin(), points.end())) &
        cv::Rect({0, 0}, probabilities.size());
    if (roi.empty()) return 0;
    cv::Mat mask(roi.size(), CV_8UC1, cv::Scalar(0));
    std::array<cv::Point, 4> polygon;
    std::transform(points.begin(), points.end(), polygon.begin(), [&roi](const auto& point) {
        return cv::Point(int(point.x - roi.x), int(point.y - roi.y));
    });
    cv::fillConvexPoly(mask, polygon.data(), static_cast<int>(polygon.size()), cv::Scalar(1));
    return cv::mean(probabilities(roi), mask)[0];
}

cv::RotatedRect expandedRect(const cv::RotatedRect& rect) {
    const auto delta = 1.6 * rect.size.area() / (2 * (rect.size.width + rect.size.height));
    const auto vertices = corners(rect);
    std::array<cv::Point2d, 4> points, normals;
    for (std::size_t i = 0; i < points.size(); ++i)
        points[i] = cv::Point2d(int(vertices[i].x), int(vertices[i].y));
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto edge = points[(i + 1) % points.size()] - points[i];
        const double length = cv::norm(edge);
        if (!(length > 0)) return {};
        normals[i] = cv::Point2d(edge.y / length, -edge.x / length);
    }
    // Offset the integer contour with rounded joins before fitting the final text box.
    const double tolerance = std::min(0.25, delta * 0.25);
    const double angleStep = 2 * std::acos(1 - tolerance / delta);
    if (!(angleStep > 0)) return {};
    std::vector<cv::Point> outline;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto prev = normals[(i + points.size() - 1) % points.size()];
        const auto next = normals[i];
        const double angle = std::atan2(prev.cross(next), prev.dot(next));
        const auto count = std::max(1, qRound(angle / angleStep));
        for (int j = 0; j < count; ++j) {
            const double a = j * angleStep;
            const cv::Point2d rotated(prev.x * std::cos(a) - prev.y * std::sin(a),
                                      prev.x * std::sin(a) + prev.y * std::cos(a));
            const auto point = points[i] + delta * rotated;
            outline.emplace_back(qRound(point.x), qRound(point.y));
        }
        const auto point = points[i] + delta * next;
        outline.emplace_back(qRound(point.x), qRound(point.y));
    }
    return cv::minAreaRect(outline);
}

}  // namespace

std::vector<Quad> textRegions(std::span<const float> probabilities, int width, int height,
                              QSize original, std::stop_token stop) {
    if (width <= 0 || height <= 0 || int64_t(width) * height > 5000000 || stop.stop_requested() ||
        probabilities.size() != static_cast<std::size_t>(width) * height) return {};
    const cv::Mat scores(height, width, CV_32FC1, const_cast<float*>(probabilities.data()));
    cv::Mat mask;
    cv::compare(scores, 0.3f, mask, cv::CMP_GT);
    cv::dilate(mask, mask, cv::Mat(2, 2, CV_8UC1, cv::Scalar(1)));
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(mask, contours, cv::RETR_LIST, cv::CHAIN_APPROX_SIMPLE);
    std::vector<Quad> regions;
    for (const auto& contour : std::span(contours).first(std::min<std::size_t>(contours.size(), 1000))) {
        if (stop.stop_requested()) return {};
        auto rect = cv::minAreaRect(contour);
        if (std::min(rect.size.width, rect.size.height) < 3 || confidence(scores, corners(rect)) < 0.5)
            continue;
        rect = expandedRect(rect);
        if (std::min(rect.size.width, rect.size.height) < 5) continue;
        const auto points = corners(rect);
        Quad quad;
        for (std::size_t i = 0; i < quad.size(); ++i) {
            quad[i] = {std::clamp(std::nearbyint(points[i].x * original.width() / double(width)),
                                  0.0, double(original.width() - 1)),
                       std::clamp(std::nearbyint(points[i].y * original.height() / double(height)),
                                  0.0, double(original.height() - 1))};
        }
        if (QLineF(quad[0], quad[1]).length() > 3 && QLineF(quad[0], quad[3]).length() > 3)
            regions.push_back(quad);
    }
    return regions;
}

}  // namespace swooframe::core::ocr
