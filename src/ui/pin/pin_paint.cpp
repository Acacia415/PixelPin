#include "ui/pin/pin_window.hpp"
#include "ui/pin/pin_multi_selection.hpp"

#include <algorithm>
#include <QPainter>
#include <QPainterPath>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

void PinWindow::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, viewport_.zoom < 2.0);
    const QRectF cr(contentRect());
    const double rad = thumbnail_.collapsed ? 10.0 : viewport_.borderRadius;

    if (settings_.pin_show_shadow) {
        QColor shadowBase(0, 0, 0, static_cast<int>(38 * viewport_.shadowEntrance));
        if (viewport_.clickThrough) {
            QColor tc(QString::fromStdString(settings_.pin_through_shadow_color));
            if (tc.isValid()) { shadowBase = tc; shadowBase.setAlpha(46); }
        }
        for (int i = 4; i >= 1; --i) {
            const qreal sp = i * 2.4 * viewport_.shadowEntrance;
            QColor lc = shadowBase; lc.setAlpha(shadowBase.alpha() / i);
            p.setPen(Qt::NoPen); p.setBrush(lc);
            p.drawRoundedRect(cr.adjusted(-sp, -sp + 1.5, sp, sp + 2.5), rad + sp * 0.5, rad + sp * 0.5);
        }
    }

    QPainterPath clip;
    clip.addRoundedRect(cr, rad, rad);
    p.save();
    p.setClipPath(clip);
    p.drawImage(cr, transformedImage_, visibleSourceRect());
    markup_->paintMarkup(p, cr, visibleSourceRect(), transformedImage_);
    if (isOcrLayerActive()) ocrLayer_.paintOverlay(p, cr, visibleSourceRect(), true);
    if (!pinTitle_.isEmpty() || isLiveWindowPin()) {
        const QString cap = isLiveWindowPin()
            ? (pinTitle_.isEmpty() ? QStringLiteral("LIVE · 动态窗口") : (QStringLiteral("LIVE · ") + pinTitle_))
            : pinTitle_;
        const QRectF banner(cr.left(), cr.top(), cr.width(), 22.0);
        p.fillRect(banner, QColor(15, 23, 42, 155));
        p.setFont(labelFont(8.5, true));
        p.setPen(Qt::white);
        p.drawText(banner.adjusted(8.0, 0.0, -8.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, cap);
    }
    if (mouse_.roiSelection && mouse_.moved) {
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
        const qreal span = std::min({28.0, std::max(6.0, cr.width() * 0.4), std::max(6.0, cr.height() * 0.4)});
        const QColor accent(QString::fromStdString(settings_.theme_color));
        p.setPen(Qt::NoPen);
        p.setBrush(accent.isValid() ? accent : palette().color(QPalette::Highlight));
        p.drawPolygon(QPolygonF{cr.topRight(), cr.topRight() - QPointF(span, 0), cr.topRight() + QPointF(0, span)});
    }
    p.restore();

    QColor borderCol(15, 23, 42, 50);
    qreal borderW = 1.0;
    if (viewport_.locked) {
        QColor lc(QString::fromStdString(settings_.pin_lock_color));
        borderCol = lc.isValid() ? lc : QColor(255, 152, 0);
        borderW = 1.8;
    } else if (thumbnail_.collapsed) {
        borderCol = QColor(22, 119, 255, 175);
        borderW = 1.6;
    }
    p.setPen(QPen(borderCol, borderW));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(cr, rad, rad);
}

}  // namespace pixelpin::ui
