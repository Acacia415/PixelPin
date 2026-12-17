#pragma once

#include <cstdint>
#include <optional>

#include <QElapsedTimer>
#include <QPointF>
#include <QRectF>
#include <Qt>
#include "ui/pin/pin_drag_shake.hpp"

namespace swooframe::ui {

enum class PinCloseSource { Direct, Key, Mouse };

struct PinMouseState {
    QElapsedTimer confirmCooldown;
    PinDragShake dragShake;
    QPointF pressGlobal;
    std::optional<QRectF> roiSelection;
    QRectF resizeStart, resizeCrop;
    Qt::Edges resizeEdges;
    QPoint dragOffset;
    QPointF roiPanLastLocal;
    bool draggingWindow = false, panningThumbnailRoi = false, contentDragPending = false;
    int64_t click = 0;
    Qt::MouseButton button = Qt::NoButton;
    bool moved = false;
    bool lockDragPending = false;
    bool suppressContextMenu = false;
    double savedZoom = 1.0;
    int savedOpacity = 100;
};

int64_t pinClickBinding(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, bool doubleClick = false);
int64_t pinDragBinding(Qt::MouseButton button, Qt::KeyboardModifiers modifiers);
int64_t pinWheelBinding(Qt::KeyboardModifiers modifiers);
Qt::Edges pinResizeEdges(const QPointF& point, const QRectF& content, int margin);
Qt::CursorShape pinResizeCursor(Qt::Edges edges);
std::optional<QPointF> pinScaleAnchor(int mode, const QRectF& content, const QPointF& mouse);

}  // namespace swooframe::ui
