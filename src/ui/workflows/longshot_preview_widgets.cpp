#include "ui/workflows/longshot_preview_hud.hpp"

#include <algorithm>

#include <QPainter>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

LongShotGuideOverlay::LongShotGuideOverlay(const QRect& targetLogicalRect, const QColor& accent)
    : QWidget(nullptr, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint |
                       Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus),
      accent_(accent.isValid() ? accent : QColor(QStringLiteral("#3388ff"))) {
    setObjectName(QStringLiteral("longShotGuideOverlay"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setGeometry(targetLogicalRect.adjusted(-4, -4, 4, 4));
}

void LongShotGuideOverlay::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(accent_, 2.0, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(rect()).adjusted(2, 2, -2, -2));
}

LongShotThumbnailWidget::LongShotThumbnailWidget(QWidget* owner)
    : WorkflowPanel(owner, Qt::Tool | Qt::WindowDoesNotAcceptFocus) {
    setObjectName(QStringLiteral("longShotThumbnailWidget"));
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFixedSize(180, 320);
}

void LongShotThumbnailWidget::setPreviewData(const QImage& image, std::pair<double, double> viewportRange,
                                           bool mismatchWarning, bool horizontal, std::pair<double, double> crops) {
    if (preview_.cacheKey() == image.cacheKey() && viewportRange_ == viewportRange && mismatch_ == mismatchWarning &&
        horizontal_ == horizontal && crops_ == crops) return;
    preview_ = image;
    viewportRange_ = viewportRange;
    mismatch_ = mismatchWarning;
    horizontal_ = horizontal;
    crops_ = crops;
    ++updateCount_;
    update();
}

QRectF LongShotThumbnailWidget::slice(const QRect& bounds, double start, double end) const {
    start = std::clamp(start, 0.0, 1.0);
    end = std::clamp(end, start, 1.0);
    if (horizontal_) {
        return {bounds.x() + bounds.width() * start, qreal(bounds.y()),
                std::max(2.0, bounds.width() * (end - start)), qreal(bounds.height())};
    }
    return {qreal(bounds.x()), bounds.y() + bounds.height() * start,
            qreal(bounds.width()), std::max(2.0, bounds.height() * (end - start))};
}

void LongShotThumbnailWidget::paintEvent(QPaintEvent* event) {
    WorkflowPanel::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto inside = rect().adjusted(8, 8, -8, -8);
    if (preview_.isNull()) {
        painter.setPen(resolveWidgetSurfaceTokens(this).textSecondary);
        painter.drawText(inside, Qt::AlignCenter, QStringLiteral("滚动窗口以拼接"));
        return;
    }
    auto imageSize = preview_.size().scaled(inside.size(), Qt::KeepAspectRatio);
    imageSize = imageSize.expandedTo({1, 1});
    const QRect bounds(inside.x() + (inside.width() - imageSize.width()) / 2,
                       inside.y() + (inside.height() - imageSize.height()) / 2,
                       imageSize.width(), imageSize.height());
    painter.drawImage(bounds, preview_);
    const QColor shade(0, 0, 0, 140);
    if (crops_.first > 0.0) painter.fillRect(slice(bounds, 0.0, crops_.first), shade);
    if (crops_.second > 0.0) painter.fillRect(slice(bounds, 1.0 - crops_.second, 1.0), shade);
    painter.setPen(QPen(QColor(mismatch_ ? QStringLiteral("#ef4444") : QStringLiteral("#22c55e")), 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(slice(bounds, viewportRange_.first, viewportRange_.second));
}

}  // namespace swooframe::ui
