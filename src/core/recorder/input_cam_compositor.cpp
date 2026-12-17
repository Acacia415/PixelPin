#include "input_cam_compositor.hpp"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace swooframe::core::recorder {
namespace {

constexpr Tick rippleDuration = 4'200'000;

bool pressed(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }

void paintCamera(QPainter& painter, const ImageBuffer& frame, const QImage& camera, const RecordConfig& config) {
    const auto bounds = config.cameraPipBounds;
    const auto area = std::min(frame.width(), frame.height());
    const auto size = bounds.isValid() ? std::min({bounds.width, bounds.height, area}) :
                      std::min({144, area, std::max(36, static_cast<int>(area * 0.42))});
    const int x = std::clamp(bounds.isValid() ? bounds.x : frame.width() - size - 14, 0, frame.width() - size);
    const int y = std::clamp(bounds.isValid() ? bounds.y : frame.height() - size - 14, 0, frame.height() - size);
    const QRectF target(x, y, size, size);
    const auto side = std::min(camera.width(), camera.height());
    const QRectF source((camera.width() - side) / 2, (camera.height() - side) / 2, side, side);
    QPainterPath outline;
    outline.addEllipse(target);
    painter.save();
    painter.setClipPath(outline);
    if (config.mirrorCamera) {
        painter.translate(2 * target.center().x(), 0);
        painter.scale(-1, 1);
    }
    painter.drawImage(target, camera, source);
    painter.restore();
    if (config.cameraBorder == CameraBorder::None) return;
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(255, 255, 255, 235), 2.5));
    painter.drawEllipse(target);
    if (config.cameraBorder != CameraBorder::Accent) return;
    painter.setPen(QPen(QColor(51, 136, 255), 1.2));
    painter.drawEllipse(target.adjusted(-1.5, -1.5, 1.5, 1.5));
}

}  // namespace

OverlayInput InputPoller::poll(bool keys, bool mouse) {
    OverlayInput result;
    if (mouse) {
        POINT point{};
        if (GetPhysicalCursorPos(&point)) result.cursor = PixelPoint{point.x, point.y};
        result.buttons = unsigned(pressed(VK_LBUTTON)) | unsigned(pressed(VK_RBUTTON)) << 1 |
                         unsigned(pressed(VK_MBUTTON)) << 2;
    }
    if (!keys) return result;

    const bool ctrl = pressed(VK_CONTROL), alt = pressed(VK_MENU), shift = pressed(VK_SHIFT);
    QString prefix;
    if (ctrl) prefix += QStringLiteral("Ctrl+");
    if (alt) prefix += QStringLiteral("Alt+");
    if (shift) prefix += QStringLiteral("Shift+");
    const bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
    const auto key = [&](int code, auto label, bool plain) {
        const bool down = pressed(code);
        if (down && !down_[code]) result.keys.push_back({plain ? label() : prefix + label(), plain});
        down_[code] = down;
    };
    const bool plain = !ctrl && !alt;
    for (int code = '0'; code <= '9'; ++code) key(code, [code] { return QString(QChar(code)); }, plain);
    for (int code = 'A'; code <= 'Z'; ++code) {
        key(code, [=] { return QString(QChar(code + (plain && caps == shift ? 'a' - 'A' : 0))); }, plain);
    }
    constexpr std::pair<int, const char16_t*> special[] = {
        {VK_RETURN, u"Enter"}, {VK_ESCAPE, u"Esc"}, {VK_BACK, u"Backspace"}, {VK_TAB, u"Tab"},
        {VK_SPACE, u"Space"}, {VK_DELETE, u"Delete"}, {VK_LEFT, u"←"}, {VK_UP, u"↑"},
        {VK_RIGHT, u"→"}, {VK_DOWN, u"↓"},
    };
    for (const auto& [code, label] : special) key(code, [label] { return QString::fromUtf16(label); }, false);
    return result;
}

InputCamCompositor::InputCamCompositor(RecordConfig config, OverlaySettings settings)
    : config_(std::move(config)), settings_(settings) {}

void InputCamCompositor::observe(const OverlayInput& input, Tick now, bool acceptPresses) {
    const auto ttl = Tick(config_.keyKeepSeconds) * ticksPerSecond;
    while (!bubbles_.empty() && now - bubbles_.front().last > ttl) bubbles_.pop_front();
    while (!ripples_.empty() && now - ripples_.front().start > rippleDuration) ripples_.pop_front();
    cursor_.reset();
    if (input.cursor && config_.region.contains(*input.cursor)) {
        cursor_ = QPointF(input.cursor->x - config_.region.x, input.cursor->y - config_.region.y);
        const unsigned clicked = acceptPresses ? input.buttons & ~buttons_ : 0;
        for (int i = 0; i < 3; ++i)
            if (clicked & (1u << i)) ripples_.push_back({*cursor_, now, i});
    }
    buttons_ = input.buttons;
    if (!acceptPresses) return;

    for (const auto& key : input.keys) {
        if (key.plain && !bubbles_.empty() && bubbles_.back().plain &&
            bubbles_.back().label.size() < settings_.maxContinuedChars) {
            bubbles_.back().label += key.label;
            bubbles_.back().last = now;
        } else {
            bubbles_.push_back({key.label, now, key.plain});
            if (bubbles_.size() > static_cast<std::size_t>(config_.maxKeyHistory)) bubbles_.pop_front();
        }
    }
}

void InputCamCompositor::setVisuals(const RecordingVisuals& visuals) {
    config_.showKeyBubbles = visuals.showKeyBubbles;
    config_.showMouseRipples = visuals.showMouseRipples;
    config_.enableCameraPip = visuals.cameraEnabled;
    config_.mirrorCamera = visuals.mirrorCamera;
    config_.cameraPipBounds = visuals.cameraBounds;
    config_.cameraBorder = visuals.cameraBorder;
}

void InputCamCompositor::paint(ImageBuffer& frame, const QImage& camera, Tick now) {
    if (frame.empty() || (!config_.showKeyBubbles && !config_.showMouseRipples && camera.isNull())) return;
    QImage view(frame.data(), frame.width(), frame.height(), frame.stride(), QImage::Format_RGBA8888);
    QPainter painter(&view);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    if (config_.showMouseRipples) {
        const std::array colors{QColor(255, 213, 64), QColor(90, 168, 255), QColor(122, 231, 133)};
        for (const auto& ripple : ripples_) {
            const auto progress = double(now - ripple.start) / rippleDuration;
            if (progress < 0 || progress > 1) continue;
            const auto radius = settings_.simplifyMouse ? 14 : 8 + 22 * progress;
            auto color = colors[ripple.button];
            color.setAlpha(static_cast<int>(220 * (1 - progress * (settings_.simplifyMouse ? 0.5 : 1))));
            painter.setPen(QPen(color, 2.6));
            color.setAlpha(color.alpha() / 3);
            painter.setBrush(color);
            painter.drawEllipse(ripple.point, radius, radius);
        }
        if (cursor_) {
            smooth_ = config_.smoothMouseTrack && smooth_ ? 0.35 * *smooth_ + 0.65 * *cursor_ : *cursor_;
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(255, 235, 59, 95));
            painter.drawEllipse(*smooth_, 10, 10);
            painter.setPen(QPen(QColor(31, 41, 55), 1.5));
            painter.setBrush(Qt::white);
            painter.drawEllipse(*smooth_, 4, 4);
        } else {
            smooth_.reset();
        }
    }

    if (config_.showKeyBubbles && !bubbles_.empty() && qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        painter.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 11, QFont::DemiBold));
        const QFontMetrics metrics(painter.font());
        std::vector<int> widths;
        int total = -6;
        for (const auto& bubble : bubbles_) {
            const auto width = std::clamp(metrics.horizontalAdvance(bubble.label) + 20, 32, std::max(32, frame.width() - 20));
            widths.push_back(width);
            total += width + 6;
        }
        int x = std::max(8, (frame.width() - total) / 2);
        const int height = metrics.height() + 10;
        const int y = std::max(6, frame.height() - height - 14);
        const auto ttl = Tick(config_.keyKeepSeconds) * ticksPerSecond;
        for (std::size_t i = 0; i < bubbles_.size() && x < frame.width() - 4; ++i) {
            const auto remaining = ttl - (now - bubbles_[i].last);
            if (remaining <= 0) continue;
            const QRectF rect(x, y, widths[i], height);
            painter.setOpacity(std::min(1.0, double(remaining) / 4'500'000));
            painter.setPen(QColor(255, 255, 255, 70));
            painter.setBrush(QColor(24, 26, 31, 215));
            painter.drawRoundedRect(rect, 6, 6);
            painter.setPen(Qt::white);
            painter.drawText(rect, Qt::AlignCenter, metrics.elidedText(bubbles_[i].label, Qt::ElideLeft, widths[i] - 12));
            x += widths[i] + 6;
        }
        painter.setOpacity(1);
    }
    if (config_.enableCameraPip && !camera.isNull()) paintCamera(painter, frame, camera, config_);
}

}  // namespace swooframe::core::recorder
