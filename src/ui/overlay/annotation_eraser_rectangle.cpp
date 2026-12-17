#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QPainter>

#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

namespace swooframe::ui {
namespace {

using namespace contracts;

constexpr std::array resizeRoles{HandleRole::TopLeft, HandleRole::TopRight, HandleRole::BottomRight, HandleRole::BottomLeft};

std::array<QPointF, 4> eraserHandles(const PixelRect& rect, qreal inset) {
    return {{{rect.x + inset, rect.y + inset}, {rect.right() - inset, rect.y + inset},
             {rect.right() - inset, rect.bottom() - inset}, {rect.x + inset, rect.bottom() - inset}}};
}

qreal eraserInset(const AnnotationPrimitive& item, bool dragging) {
    const auto minimum = dragging ? 0.0 : 12.0;
    return std::min(std::max<qreal>(minimum, item.style.cornerRadius),
                    std::min(item.bounds.width, item.bounds.height) / 2.0);
}

bool nearHandle(QPointF handle, PixelPoint point) {
    return std::hypot(handle.x() - point.x, handle.y() - point.y) <= 9.0;
}

}  // namespace

bool OverlayCanvasBridge::beginEraserRectangleEdit(PixelPoint point, bool alt) {
    if (!settings_.eraser_re_editing || settings_.mark_secondary_editing == 2) return false;
    const bool drawingRect = activeSlot_ == QStringLiteral("eraser") && uiStyle_.eraserRectangle;
    if (!drawingRect && !activeSlot_.isEmpty() && !alt) return false;
    if (focusedId_) {
        const auto* item = engine_->findById(*focusedId_);
        if (item && item->kind == AnnotationKind::EraserRectangle) {
            const auto& box = item->bounds;
            if (std::min(box.width, box.height) >= 24 &&
                std::ranges::any_of(eraserHandles(box, eraserInset(*item, false)), [&](QPointF handle) {
                    return nearHandle(handle, point);
                })) {
                beginPrimitiveDrag(*item, HandleRole::CornerRadius, point);
                return true;
            }
            const auto corners = eraserHandles(box, 0);
            for (std::size_t i = 0; i < corners.size(); ++i) {
                if (nearHandle(corners[i], point)) {
                    beginPrimitiveDrag(*item, resizeRoles[i], point);
                    return true;
                }
            }
            if (box.contains(point)) {
                beginPrimitiveDrag(*item, HandleRole::Body, point);
                return true;
            }
        }
    }
    if (drawingRect) {
        const auto hit = engine_->hitTest(point, 0, AnnotationKind::EraserRectangle);
        if (const auto* item = hit.hit() ? engine_->findById(hit.primitiveId) : nullptr) {
            beginPrimitiveDrag(*item, HandleRole::Body, point);
            return true;
        }
    }
    return false;
}

void OverlayCanvasBridge::updateEraserRectangleEdit(PixelPoint point, const PixelRect& selection) {
    auto item = editOriginalPrimitive_;
    auto& rect = item.bounds;
    if (activeEditHandle_ == HandleRole::CornerRadius) {
        if (point != startCanvasPt_) {
            item.style.cornerRadius = std::max(0, std::min({
                point.x - rect.x, rect.right() - point.x, point.y - rect.y, rect.bottom() - point.y}));
        }
    } else if (activeEditHandle_ == HandleRole::Body) {
        rect.x += point.x - startCanvasPt_.x;
        rect.y += point.y - startCanvasPt_.y;
        if (settings_.mark_limit_to_selection) {
            const auto bounds = selectionInDocument(selection);
            rect.x = std::clamp(rect.x, bounds.x, std::max(bounds.x, bounds.right() - rect.width));
            rect.y = std::clamp(rect.y, bounds.y, std::max(bounds.y, bounds.bottom() - rect.height));
        }
    } else {
        const bool right = activeEditHandle_ == HandleRole::TopLeft || activeEditHandle_ == HandleRole::BottomLeft;
        const bool bottom = activeEditHandle_ == HandleRole::TopLeft || activeEditHandle_ == HandleRole::TopRight;
        rect = PixelRect::fromDrag({right ? rect.right() - 1 : rect.x, bottom ? rect.bottom() - 1 : rect.y}, point);
    }
    draftPreview_ = std::move(item);
}

void OverlayCanvasBridge::paintEraserGuides(QPainter& painter, PixelPoint origin) const {
    const auto* item = draftPreview_ && draftPreview_->kind == AnnotationKind::EraserRectangle ? &*draftPreview_ : nullptr;
    if (!item && focusedId_ && settings_.eraser_re_editing) item = engine_->findById(*focusedId_);
    if (!item || item->kind != AnnotationKind::EraserRectangle) return;
    if (item->id && !canEditAnnotation(*item)) return;
    const auto& rect = item->bounds;
    const auto radius = std::clamp<double>(item->style.cornerRadius, 0.0, std::min(rect.width, rect.height) / 2.0);
    const QColor requested(QString::fromStdString(settings_.theme_color));
    const auto accent = requested.isValid() ? requested : QColor(QStringLiteral("#3388ff"));
    painter.save();
    painter.translate(origin.x, origin.y);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(accent, 1.4, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(rect.x, rect.y, rect.width, rect.height), radius, radius);
    if (item->id) {
        painter.setPen(QPen(accent, 1.4));
        painter.setBrush(Qt::white);
        for (const auto& point : eraserHandles(rect, 0)) painter.drawRect(QRectF(point - QPointF(3.5, 3.5), QSizeF(7, 7)));
        if (std::min(rect.width, rect.height) >= 24) {
            const bool draggingRadius = dragging_ && secondaryEditing_ && activeEditHandle_ == HandleRole::CornerRadius;
            for (const auto& point : eraserHandles(rect, eraserInset(*item, draggingRadius))) {
                painter.setPen(QPen(accent, 1.4));
                painter.setBrush(Qt::white);
                painter.drawEllipse(point, 4, 4);
                painter.setPen(Qt::NoPen);
                painter.setBrush(accent);
                painter.drawEllipse(point, 1.2, 1.2);
            }
        }
    }
    painter.restore();
}

void OverlayScreenWidget::repaintAnnotationBackdrop(
    QPainter& painter, const contracts::PixelRect& selection, const QPainterPath& polygon, bool dimOutside) const {
    const auto& display = frame_.display.physical;
    const QRectF target(display.x, display.y, display.width, display.height);
    if (dimOutside) {
        painter.drawPixmap(target, dimmedPixmap_, QRectF(dimmedPixmap_.rect()));
        painter.save();
        if (polygon.isEmpty()) painter.setClipRect(QRectF(selection.x, selection.y, selection.width, selection.height),
                                                   Qt::IntersectClip);
        else painter.setClipPath(polygon, Qt::IntersectClip);
    }
    painter.drawPixmap(target, brightPixmap_, QRectF(brightPixmap_.rect()));
    if (session_) {
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        session_->translateLayer().paintInPlaceBlocks(painter, selection);
    }
    if (dimOutside) painter.restore();
}

}  // namespace swooframe::ui
