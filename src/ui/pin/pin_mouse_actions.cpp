#include "pin_mouse_actions.hpp"
#include "pin_window.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QWheelEvent>

namespace pixelpin::ui {
namespace {

struct MouseButtonBindings {
    Qt::MouseButton button;
    int click, doubleClick, drag;
};

constexpr MouseButtonBindings buttonBindings[]{
    {Qt::LeftButton, 0x1, 0x2, 0x80}, {Qt::RightButton, 0x4, 0x8, 0x100},
    {Qt::MiddleButton, 0x10, 0x20, 0x200}, {Qt::BackButton, 0x400, 0x800, 0x1000},
    {Qt::ForwardButton, 0x2000, 0x4000, 0x8000},
};

int64_t modifiersOf(Qt::KeyboardModifiers modifiers) {
    return modifiers.toInt() & int(Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
}

}  // namespace

int64_t pinClickBinding(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, bool doubleClick) {
    const auto binding = std::ranges::find(buttonBindings, button, &MouseButtonBindings::button);
    if (binding == std::end(buttonBindings)) return 0;
    return modifiersOf(modifiers) | (doubleClick ? binding->doubleClick : binding->click);
}

int64_t pinDragBinding(Qt::MouseButton button, Qt::KeyboardModifiers modifiers) {
    const auto binding = std::ranges::find(buttonBindings, button, &MouseButtonBindings::button);
    return binding == std::end(buttonBindings) ? 0 : modifiersOf(modifiers) | binding->drag;
}

int64_t pinWheelBinding(Qt::KeyboardModifiers modifiers) { return modifiersOf(modifiers) | 0x40; }

std::optional<QPointF> pinScaleAnchor(int mode, const QRectF& content, const QPointF& mouse) {
    switch (mode) {
    case 0: return std::nullopt;
    case 1: return QPointF(std::clamp(mouse.x(), content.left(), content.right()),
                           std::clamp(mouse.y(), content.top(), content.bottom()));
    case 2: return content.center();
    case 4: return content.topRight();
    case 5: return content.bottomLeft();
    case 6: return content.bottomRight();
    default: return content.topLeft();
    }
}

void PinWindow::openContextMenuAt(const QPoint& global) {
    auto* menu = buildContextMenu(this);
    menu->exec(global);
    menu->deleteLater();
}

void PinWindow::contextMenuEvent(QContextMenuEvent* event) {
    if (event->reason() == QContextMenuEvent::Mouse) {
        if (std::exchange(mouse_.suppressContextMenu, false)) {
            event->accept();
            return;
        }
        if (pinClickBinding(Qt::RightButton, event->modifiers()) != settings_.pin_mouse_menu) {
            event->ignore();
            return;
        }
    }
    openContextMenuAt(event->globalPos());
    event->accept();
}

void PinWindow::requestMouseClose(bool destroy) {
    if (viewport_.locked && (settings_.pin_lock_type & 2)) {
        toast_->showToast(QStringLiteral("贴图已锁定，请先按 Ctrl+L 解锁"));
        return;
    }
    recordHistoryOnClose_ = !destroy;
    close();
}

void PinWindow::resetMouseView(const QPointF& position) {
    if (viewport_.locked && (settings_.pin_lock_type & 1)) {
        toast_->showToast(QStringLiteral("贴图已锁定位置"));
        return;
    }
    auto anchor = pinScaleAnchor(settings_.pin_mid_button_scale_mode, QRectF(contentRect()), position);
    if (!anchor) return;
    if (thumbnail_.collapsed) {
        setThumbnailCollapsed(false);
        anchor = pinScaleAnchor(settings_.pin_mid_button_scale_mode, QRectF(contentRect()), position);
    }
    if (std::abs(viewport_.zoom - 1.0) < 1e-6 && viewport_.opacityPercent == 100) {
        setZoom(mouse_.savedZoom, anchor);
        setPinOpacityPercent(mouse_.savedOpacity, false);
    } else {
        mouse_.savedZoom = viewport_.zoom;
        mouse_.savedOpacity = viewport_.opacityPercent;
        setZoom(1.0, anchor);
        setPinOpacityPercent(100, false);
    }
}

bool PinWindow::dispatchMouseClick(int64_t code, QMouseEvent& event) {
    if (!code) return false;
    const auto copy = [this]() {
        if (!copySelectedTextToClipboard()) copyImageToClipboard();
    };
    if (code == settings_.pin_mouse_close) requestMouseClose(false);
    else if (code == settings_.pin_mouse_destroy) requestMouseClose(true);
    else if (code == settings_.pin_mouse_roi) {
        if (viewport_.locked && (settings_.pin_lock_type & 1)) toast_->showToast(QStringLiteral("贴图已锁定位置"));
        else setThumbnailCollapsed(!thumbnail_.collapsed, event.globalPosition());
    } else if (code == settings_.pin_mouse_copy) copy();
    else if (code == settings_.pin_mouse_reset) resetMouseView(event.position());
    else if (code == settings_.pin_mouse_copy_and_close) {
        copy();
        requestMouseClose(false);
    } else if (code == settings_.pin_mouse_copy_text) {
        if (!copySelectedTextToClipboard()) copyAllTextToClipboard();
    } else if (code == settings_.pin_mouse_menu) openContextMenuAt(event.globalPosition().toPoint());
    else if (code == settings_.pin_mouse_mark_bar) setMarkupToolbarVisible(!markup_->isToolbarVisible());
    else return false;
    return true;
}

void PinWindow::wheelEvent(QWheelEvent* event) {
    const auto angle = event->angleDelta();
    const auto pixel = event->pixelDelta();
    const int ticks = std::abs(angle.y()) >= std::abs(angle.x()) ? angle.y() : angle.x();
    const int pixels = std::abs(pixel.y()) >= std::abs(pixel.x()) ? pixel.y() : pixel.x();
    const double steps = ticks ? ticks / 120.0 : pixels / 40.0;
    if (steps == 0.0) return;
    if (event->modifiers() == Qt::NoModifier && markup_->handleWheel(qRound(120 * steps))) {
        event->accept();
        return;
    }

    const auto code = pinWheelBinding(event->modifiers());
    if (code == settings_.pin_mouse_opacity) {
        const int change = qRound(steps * settings_.pin_wheel_opacity_step);
        setPinOpacityPercent(viewport_.opacityPercent + change, true);
        event->accept();
        return;
    }
    const bool coarse = code == settings_.pin_mouse_scale;
    const bool fine = code == settings_.pin_mouse_scale_fine;
    if (!coarse && !fine) {
        event->ignore();
        return;
    }
    const auto anchor = pinScaleAnchor(settings_.pin_wheel_scale_mode, QRectF(contentRect()), event->position());
    if (!anchor) {
        event->accept();
        return;
    }
    if (viewport_.locked && (settings_.pin_lock_type & 1)) {
        toast_->showToast(QStringLiteral("贴图已锁定缩放"));
        event->accept();
        return;
    }
    if (thumbnail_.collapsed) {
        if (settings_.pin_wheel_zoom_in_thumbnail) {
            thumbnail_.sourceCropRect = zoomThumbnailSourceCrop(thumbnail_.sourceCropRect, qRound(120 * steps), transformedImage_.size());
            update();
        }
    } else {
        setZoom(computeNextWheelZoom(viewport_.zoom, qRound(120 * steps), settings_.pin_wheel_step,
                                     settings_.pin_wheel_fine_step, !coarse), *anchor);
    }
    event->accept();
}

}  // namespace pixelpin::ui
