#pragma once

#include <cstdint>
#include <optional>

#include <QPointF>
#include <QRectF>
#include <Qt>

namespace pixelpin::ui {

struct PinMouseState {
    QPointF pressGlobal;
    int64_t click = 0;
    Qt::MouseButton button = Qt::NoButton;
    bool moved = false;
    bool suppressContextMenu = false;
    double savedZoom = 1.0;
    int savedOpacity = 100;
};

int64_t pinClickBinding(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, bool doubleClick = false);
int64_t pinDragBinding(Qt::MouseButton button, Qt::KeyboardModifiers modifiers);
int64_t pinWheelBinding(Qt::KeyboardModifiers modifiers);
std::optional<QPointF> pinScaleAnchor(int mode, const QRectF& content, const QPointF& mouse);

}  // namespace pixelpin::ui
