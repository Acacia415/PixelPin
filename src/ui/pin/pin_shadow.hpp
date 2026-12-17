#pragma once

class QColor;
class QPainter;
class QPainterPath;
class QRectF;
class QSize;

namespace swooframe::ui {

inline constexpr int kPinShadowMargin = 15;
inline constexpr int kPinShadowFrameIntervalMs = 33;
inline constexpr int kPinShadowEntranceFrames = 30;

QPainterPath pinOutline(const QRectF& rect, double radius);
QColor pinEntranceShadowColor(const QColor& target, bool enabled, int frame);
void paintPinOuterShadow(QPainter& painter, const QSize& size, double dpr, const QColor& color, double radius);

}  // namespace swooframe::ui
