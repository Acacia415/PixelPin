#include "capture_qr_layer.hpp"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QFontMetricsF>
#include <QPainter>

#include "capture_session.hpp"
#include "overlay_screen_widget.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace swooframe::ui {
namespace {

QFont cardFont() {
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(12);
    return font;
}

QString singleLine(const std::string& payload) {
    return QString::fromStdString(payload).trimmed().replace(QStringLiteral("\r\n"), QStringLiteral(" ")).replace(u'\n', u' ');
}

QRectF cardRect(QPointF center, const QString& text, QRectF bounds) {
    const auto measure = text.size() > 56 ? text.left(55) + u'…' : text;
    const QFontMetricsF metrics(cardFont());
    const qreal width = std::min(std::max(96.0, metrics.horizontalAdvance(measure) + 28.0), std::max(120.0, bounds.width() - 16.0));
    const qreal x = std::max(bounds.left() + 8.0, std::min(center.x() - width / 2, bounds.right() - width - 8.0));
    const qreal height = 30.0;
    const qreal y = center.y() + 18.0 + height > bounds.bottom() - 8.0
        ? std::max(bounds.top() + 8.0, center.y() - height - 18.0) : center.y() + 18.0;
    return {x, y, width, height};
}

}  // namespace

void CaptureQrLayer::reset(int mode) {
    mode_ = static_cast<Mode>(std::clamp(mode, 0, 3));
    enabled_ = mode_ == Mode::Automatic || mode_ == Mode::DirectContent;
    hits_.clear();
    imageKey_ = 0;
    hovered_.reset();
}

void CaptureQrLayer::refresh(const CaptureSession& session) {
    if (!engine_ || !session.isActive() || !session.selection() || mode_ == Mode::Disabled) {
        hits_.clear();
        imageKey_ = 0;
        hovered_.reset();
        return;
    }
    if (session.isDragging() || session.canvasBridge().isAnnotationDragging() || (mode_ == Mode::Manual && !enabled_)) return;
    const auto& image = session.cleanSelectionImage();
    if (imageKey_ == image.cacheKey()) return;
    imageKey_ = image.cacheKey();
    hovered_.reset();
    hits_ = engine_->scanQrCodes(contracts::ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine()));
}

bool CaptureQrLayer::toggle(const CaptureSession& session) {
    if (!engine_ || !session.isActive() || !session.selection() || mode_ == Mode::Disabled) return false;
    enabled_ = !enabled_;
    hovered_.reset();
    return true;
}

bool CaptureQrLayer::buttonVisible(const CaptureSession& session) const {
    return engine_ && session.selection() && (mode_ == Mode::Manual || (mode_ != Mode::Disabled && !hits_.empty()));
}

std::vector<CaptureQrLayer::Item> CaptureQrLayer::layout(const OverlayScreenWidget& screen) const {
    const auto* session = screen.session();
    if (!enabled_ || !session || !session->isActive() || session->isDragging()
        || session->canvasBridge().isAnnotationDragging() || !session->selection()) return {};
    const auto selection = *session->selection();
    const auto& display = screen.displayGeometry();
    const bool direct = mode_ == Mode::DirectContent;
    const QRectF bounds(screen.rect());
    std::vector<Item> items;
    for (std::size_t index = 0; index < hits_.size(); ++index) {
        const auto& hit = hits_[index];
        const auto local = hit.bounds.intersection({0, 0, selection.width, selection.height});
        if (!local) continue;
        const contracts::PixelPoint centroid{selection.x + local->x + local->width / 2, selection.y + local->y + local->height / 2};
        if (!display.physical.contains(centroid)) continue;
        const auto logical = display.physicalToLocal(centroid);
        const QPointF center(logical.x, logical.y);
        const auto text = singleLine(hit.payload);
        items.push_back({index, direct ? QRectF{} : QRectF(center.x() - 14, center.y() - 14, 28, 28),
                         direct || hovered_ == index ? cardRect(center, text, bounds) : QRectF{}, text});
    }
    return items;
}

std::optional<std::size_t> CaptureQrLayer::hitAt(const OverlayScreenWidget& screen, const QPointF& point) const {
    const auto items = layout(screen);
    for (auto it = items.rbegin(); it != items.rend(); ++it)
        if (it->marker.contains(point) || it->card.contains(point)) return it->index;
    return {};
}

bool CaptureQrLayer::hover(const OverlayScreenWidget& screen, const QPointF& point) {
    const auto current = hitAt(screen, point);
    if (current == hovered_) return false;
    hovered_ = current;
    return true;
}

bool CaptureQrLayer::clearHover() {
    return std::exchange(hovered_, std::nullopt).has_value();
}

QString CaptureQrLayer::copyAt(const OverlayScreenWidget& screen, const QPointF& point) const {
    const auto index = hitAt(screen, point);
    if (!index) return {};
    const auto text = QString::fromStdString(hits_[*index].payload);
    if (!text.isEmpty()) QApplication::clipboard()->setText(text);
    return text;
}

void CaptureQrLayer::paint(QPainter& painter, const OverlayScreenWidget& screen) const {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const auto& item : layout(screen)) {
        if (!item.marker.isEmpty()) {
            painter.setPen(QPen(Qt::white, 1.8));
            painter.setBrush(QColor(22, 119, 255, hovered_ == item.index ? 232 : 210));
            painter.drawRoundedRect(item.marker, 8, 8);
            painter.save();
            painter.translate(item.marker.topLeft() + QPointF(5.0, 5.0));
            paintCaptureActionVectorIcon(painter, QStringLiteral("qrcode"), Qt::white);
            painter.restore();
        }
        if (!item.card.isEmpty()) {
            painter.setPen(QPen(QColor(22, 119, 255, 210), 1.3));
            painter.setBrush(QColor(28, 32, 38, 236));
            painter.drawRoundedRect(item.card, 7, 7);
            painter.setFont(cardFont());
            painter.setPen(Qt::white);
            const auto fitted = QFontMetricsF(painter.font()).elidedText(item.text, Qt::ElideRight, std::max(24.0, item.card.width() - 20));
            painter.drawText(item.card.adjusted(10, 0, -10, 0), Qt::AlignCenter, fitted);
        }
    }
    painter.restore();
}

}  // namespace swooframe::ui
