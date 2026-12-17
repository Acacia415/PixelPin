#include "ui/pin/pin_window.hpp"
#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"

#include <algorithm>
#include <QPainter>
#include <QPainterPath>

#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {

void PinWindow::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    const QRectF cr(contentRect());
    QColor shadow = thumbnail_.collapsed ? QColor(150, 150, 150) : QColor(100, 100, 100);
    if (viewport_.clickThrough) {
        shadow = QColor(QString::fromStdString(settings_.pin_through_shadow_color));
    } else if (isActiveWindow()) {
        shadow = viewport_.locked
            ? QColor(QString::fromStdString(settings_.pin_lock_color)) : palette().color(QPalette::Highlight);
    }
    paintPinOuterShadow(p, size(), dpr_, pinEntranceShadowColor(shadow, settings_.pin_show_shadow, shadowFrame_),
                        viewport_.borderRadius);

    p.save();
    if (viewport_.borderRadius > 0.0) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setClipPath(pinOutline(cr, viewport_.borderRadius));
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, viewport_.zoom != 1.0);
    if (liveMirror_ && liveMirror_->hasNativeSource()) {
        const auto source = liveMirror_->sourceState();
        if (source != PinSourceState::Active) {
            const QString message = source == PinSourceState::Minimized
                ? QStringLiteral("源窗口已最小化\n实时更新已暂停，恢复源窗口后继续。")
                : QStringLiteral("源窗口已关闭\n此窗口贴图已失效，请新建窗口贴图。");
            p.fillRect(cr, QColor(24, 27, 34, 240));
            p.setPen(QColor("#f8fafc"));
            p.setFont(labelFont(10.0, true));
            p.drawText(cr.adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap,
                       message + QStringLiteral("\n源窗口：") + liveMirror_->sourceTitle());
        } else if (liveMirror_->usesNativeCompositor()) {
            p.save();
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(cr, QColor(0, 0, 0, 1));
            p.restore();
        } else {
            p.drawImage(cr, transformedImage_, visibleSourceRect());
        }
    } else {
        p.drawImage(cr, transformedImage_, visibleSourceRect());
    }
    markup_->paintMarkup(p, cr, visibleSourceRect(), transformedImage_);
    if (isOcrLayerActive()) ocrLayer_.paintOverlay(p, cr, visibleSourceRect(), true);
    const bool showLiveLabel = liveMirror_ && !liveMirror_->hasNativeSource();
    if (showLiveLabel) {
        const QString cap = QStringLiteral("LIVE · 动态窗口");
        const QRectF banner(cr.left(), cr.top(), cr.width(), 22.0);
        p.fillRect(banner, QColor(15, 23, 42, 155));
        p.setFont(labelFont(8.5, true));
        p.setPen(Qt::white);
        p.drawText(banner.adjusted(8.0, 0.0, -8.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, cap);
    }
    if (mouse_.roiSelection && mouse_.moved) {
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF roi = mouse_.roiSelection->normalized().intersected(cr);
        const QColor accent = palette().color(QPalette::Highlight);
        QColor fill = accent;
        fill.setAlpha(45);
        p.fillRect(roi, fill);
        p.setPen(QPen(accent, 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(roi);
    }
    if (PinMultiSelection::instance().contains(*this)) {
        p.setRenderHint(QPainter::Antialiasing);
        const qreal span = std::min({28.0, std::max(6.0, cr.width() * 0.4), std::max(6.0, cr.height() * 0.4)});
        const QColor accent(QString::fromStdString(settings_.theme_color));
        p.setPen(Qt::NoPen);
        p.setBrush(accent.isValid() ? accent : palette().color(QPalette::Highlight));
        p.drawPolygon(QPolygonF{cr.topRight(), cr.topRight() - QPointF(span, 0), cr.topRight() + QPointF(0, span)});
    }
    p.restore();
}

}  // namespace swooframe::ui
