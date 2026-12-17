#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include <QPainter>
#include <QPixmapCache>

#include "ui/overlay/overlay_frame_painter.hpp"

namespace swooframe::ui {
namespace {

using contracts::PixelPoint;

bool nearSelectionBorder(contracts::PixelPoint pt, int32_t w, int32_t h, int32_t tol) noexcept {
    return pt.x <= tol || pt.y <= tol || pt.x >= (w - 1 - tol) || pt.y >= (h - 1 - tol);
}

constexpr std::array<int, 6> pencilAngles{0, 45, 30, 15, 10, 5};

QCursor pencilCursor(int mode, qreal width, const QColor& color) {
    mode = mode & 3 ? mode & 3 : 3;
    width = std::clamp(width, 1.0, 999.0);
    const int span = qRound(width + 22.0);
    const auto key = QStringLiteral("swooframe-pencil-%1-%2-%3")
        .arg(mode).arg(width, 0, 'f', 2).arg(color.rgba());
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap)) {
        pixmap = QPixmap(span, span);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal middle = span * 0.5;
        const QColor contrast = color.lightnessF() > 0.75 ? QColor(30, 30, 30, 128) : QColor(255, 255, 255, 128);
        if (mode & 2) {
            painter.setBrush(color);
            painter.setPen(QPen(contrast, 1));
            painter.drawEllipse(QPointF(middle, middle), width / 2, width / 2);
        }
        if (mode & 1) {
            painter.setBrush(Qt::NoBrush);
            for (const auto& [lineWidth, ink] : {std::pair{5, contrast}, std::pair{3, color}}) {
                painter.setPen(QPen(ink, lineWidth, Qt::SolidLine, Qt::FlatCap, Qt::BevelJoin));
                painter.drawLine(QPointF(middle, 0), QPointF(middle, 6));
                painter.drawLine(QPointF(0, middle), QPointF(6, middle));
                painter.drawLine(QPointF(middle, span - 6), QPointF(middle, span));
                painter.drawLine(QPointF(span - 6, middle), QPointF(span, middle));
            }
        }
        painter.end();
        QPixmapCache::insert(key, pixmap);
    }
    return QCursor(pixmap);
}

PixelPoint snapPoint(PixelPoint anchor, PixelPoint point, int degrees) {
    if (!degrees || point == anchor) return point;
    const double dx = double(point.x) - anchor.x, dy = double(point.y) - anchor.y;
    const double length = std::hypot(dx, dy), step = degrees * std::numbers::pi_v<double> / 180.0;
    const double snapped = std::round(std::atan2(dy, dx) / step) * step;
    return {qRound(anchor.x + std::cos(snapped) * length), qRound(anchor.y + std::sin(snapped) * length)};
}

}  // namespace

int OverlayCanvasBridge::pencilWidth() const noexcept {
    if (uiStyle_.pencilKind == contracts::AnnotationKind::Highlighter) {
        constexpr std::array inkWidths{2, 4, 7};
        constexpr std::array markerWidths{12, 18, 26};
        const int size = std::clamp(uiStyle_.sizeIndex, 0, 2);
        return std::clamp(markerWidths[size] + uiStyle_.coreStyle.strokeWidth - inkWidths[size], 1, 999);
    }
    return std::clamp(uiStyle_.coreStyle.strokeWidth, 1, std::max(1, settings_.max_pencil_width));
}

QCursor OverlayCanvasBridge::markToolCursor(double logicalScale) const {
    if (activeSlot_ == QStringLiteral("text"))
        return uiStyle_.watermarkMode ? QCursor(Qt::PointingHandCursor) : QCursor(Qt::IBeamCursor);
    if (activeSlot_ == QStringLiteral("eraser") && !pinMarkup_) return QCursor(Qt::PointingHandCursor);
    if (activeSlot_ == QStringLiteral("pencil") && (pinMarkup_ || uiStyle_.pencilKind == contracts::AnnotationKind::Brush)) {
        return pencilCursor(settings_.pencil_cursor_type, pencilWidth() * logicalScale, uiStyle_.qStrokeColor());
    }
    return pinMarkup_ ? QCursor(Qt::CrossCursor) : buildCaptureCrossCursor(1.0 / std::max(0.25, logicalScale));
}

bool OverlayCanvasBridge::strokeUsesLine(bool shift) const noexcept {
    if (pinMarkup_ || uiStyle_.pencilKind != contracts::AnnotationKind::Highlighter) return shift;
    return (settings_.highlighter_default_mode == 1) != shift;
}

void OverlayCanvasBridge::addStrokePoint(PixelPoint point, const contracts::PixelRect& selection, bool shift) {
    if (draftPoints_.empty()) draftPoints_.push_back(point);
    const bool line = strokeUsesLine(shift);
    const bool highlighter = uiStyle_.pencilKind == contracts::AnnotationKind::Highlighter;
    const int angle = highlighter ? (pinMarkup_ && settings_.highlighter_default_mode != 1 ? 0 : 45)
                                 : pencilAngles[std::clamp(settings_.pencil_shift_mode, 0, 5)];
    const auto aligned = [&](PixelPoint anchor) {
        auto next = snapPoint(anchor, point, angle);
        if (settings_.mark_limit_to_selection) {
            const auto bounds = selectionInDocument(selection);
            next.x = std::clamp(next.x, bounds.x, bounds.right() - 1);
            next.y = std::clamp(next.y, bounds.y, bounds.bottom() - 1);
        }
        return next;
    };
    if (pinMarkup_) {
        if (draftPoints_.back() != point) draftPoints_.push_back(point);
        pinStrokeEnd_ = line ? std::optional(aligned(draftPoints_.front())) : std::nullopt;
        return;
    }
    if (line && !strokeLinePrefix_) strokeLinePrefix_ = draftPoints_.size();
    if (!line) strokeLinePrefix_.reset();
    if (strokeLinePrefix_) {
        draftPoints_.resize(*strokeLinePrefix_);
        point = aligned(draftPoints_.back());
    }
    if (draftPoints_.back() != point) draftPoints_.push_back(point);
}

std::vector<contracts::PixelPoint> OverlayCanvasBridge::strokePoints() const {
    if (pinStrokeEnd_ && !draftPoints_.empty()) return {draftPoints_.front(), *pinStrokeEnd_};
    return draftPoints_;
}

std::optional<uint64_t> OverlayCanvasBridge::probeStrokeOrEdgeContinuation(
    contracts::PixelPoint canvasPt,
    contracts::AnnotationKind kind,
    const contracts::PixelRect& selection) const {
    if (kind != contracts::AnnotationKind::Brush && kind != contracts::AnnotationKind::Highlighter) {
        return std::nullopt;
    }
    if (const auto ep = engine_->probeEndpointContinuation(canvasPt, kind, 8); ep.has_value()) {
        return ep;
    }
    const auto items = engine_->primitives();
    if (!items.empty() && items.back().kind == kind && !items.back().points.empty()) {
        const auto lastEnd = items.back().points.back();
        const auto bounds = selectionInDocument(selection);
        if (nearSelectionBorder({lastEnd.x - bounds.x, lastEnd.y - bounds.y}, bounds.width, bounds.height, 6)
            && nearSelectionBorder({canvasPt.x - bounds.x, canvasPt.y - bounds.y}, bounds.width, bounds.height, 8)
            && std::hypot(canvasPt.x - lastEnd.x, canvasPt.y - lastEnd.y) <= 28.0) {
            return items.back().id;
        }
    }
    return std::nullopt;
}

}  // namespace swooframe::ui
