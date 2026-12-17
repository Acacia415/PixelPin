#include "ui/pin/pin_shadow.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QCache>
#include <QEasingCurve>
#include <QGraphicsBlurEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QPainter>
#include <QPainterPath>

namespace swooframe::ui {
namespace {

double boundedRadius(double width, double height, double radius) {
    return std::isfinite(radius) ? std::max(0.0, std::min({radius, width / 2, height / 2})) : 0.0;
}

struct ShadowTile {
    int width, height, padding;
    double spread;
    QRgb color;
    double corner, outerX, outerY;

    bool operator==(const ShadowTile&) const = default;
};

size_t qHash(const ShadowTile& key, size_t seed = 0) noexcept {
    return qHashMulti(seed, key.width, key.height, key.padding, key.spread,
                      key.color, key.corner, key.outerX, key.outerY);
}

QImage blurredTile(const ShadowTile& key) {
    QImage mask(key.width + 2 * key.padding, key.height + 2 * key.padding, QImage::Format_ARGB32_Premultiplied);
    mask.fill(Qt::transparent);
    const QRectF content(key.padding, key.padding, key.width, key.height);
    const auto color = QColor::fromRgba(key.color);
    QPainterPath outer;
    outer.addRoundedRect(content.adjusted(-key.spread, -key.spread, key.spread, key.spread), key.outerX, key.outerY);
    {
        QPainter painter(&mask);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillPath(outer, QColor(0, 0, 0, color.alpha()));
    }

    QImage tile(mask.size(), mask.format());
    tile.fill(Qt::transparent);
    {
        QGraphicsScene scene;
        auto* item = scene.addPixmap(QPixmap::fromImage(mask));
        auto* blur = new QGraphicsBlurEffect;
        blur->setBlurHints(QGraphicsBlurEffect::PerformanceHint);
        blur->setBlurRadius(key.padding / 2.5);
        item->setGraphicsEffect(blur);
        QPainter painter(&tile);
        const QRectF rect(mask.rect());
        scene.render(&painter, rect, rect, Qt::IgnoreAspectRatio);
    }

    QPainter painter(&tile);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(tile.rect(), color);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    if (key.corner > 0.0) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillPath(pinOutline(content, key.corner), Qt::transparent);
    } else {
        painter.fillRect(content, Qt::transparent);
    }
    painter.end();
    return tile;
}

QImage cachedTile(const ShadowTile& key) {
    static QCache<ShadowTile, QImage> tiles(48);
    if (const auto* tile = tiles.object(key)) return *tile;
    const auto tile = blurredTile(key);
    tiles.insert(key, new QImage(tile));
    return tile;
}

}  // namespace

QPainterPath pinOutline(const QRectF& rect, double radius) {
    QPainterPath path;
    const auto corner = boundedRadius(rect.width(), rect.height(), radius);
    path.addRoundedRect(rect, corner, corner);
    return path;
}

QColor pinEntranceShadowColor(const QColor& target, bool enabled, int frame) {
    if (frame < 0 || frame >= kPinShadowEntranceFrames) return enabled ? target : QColor(Qt::transparent);
    const QEasingCurve curve(QEasingCurve::OutBounce);
    const auto progress = curve.valueForProgress(double(frame) / kPinShadowEntranceFrames);
    const auto blend = [progress](int channel) { return int(255 + (channel - 255) * progress + 0.5); };
    return QColor(blend(target.red()), blend(target.green()), blend(target.blue()), blend(enabled ? 255 : 0));
}

void paintPinOuterShadow(QPainter& painter, const QSize& size, double dpr, const QColor& color, double radius) {
    if (color.alpha() == 0) return;
    dpr = std::max(1.0, dpr);
    const auto pixelWidth = int(std::nearbyint(size.width() * dpr));
    const auto pixelHeight = int(std::nearbyint(size.height() * dpr));
    const auto padding = int(std::ceil(kPinShadowMargin * dpr));
    const auto contentWidth = pixelWidth - 2 * padding;
    const auto contentHeight = pixelHeight - 2 * padding;
    if (contentWidth <= 0 || contentHeight <= 0) return;

    const auto corner = boundedRadius(contentWidth, contentHeight, radius * dpr);
    const auto spread = 2.0 * dpr;
    const auto outerX = corner * (1 + 2 * spread / contentWidth);
    const auto outerY = corner * (1 + 2 * spread / contentHeight);
    const auto tileSide = 2 * int(std::ceil(std::max({double(padding), outerX, outerY}))) + 1;
    // Keep the source image outside the effect. The eight edge slices reuse the same small tile.
    const auto tile = cachedTile({std::min(tileSide, contentWidth), std::min(tileSide, contentHeight), padding,
                                  spread, color.rgba(), corner, outerX, outerY});
    const std::array sourceX{0, tile.width() / 2, tile.width() / 2 + 1, tile.width()};
    const std::array sourceY{0, tile.height() / 2, tile.height() / 2 + 1, tile.height()};
    const std::array targetX{0, sourceX[1], pixelWidth - tile.width() + sourceX[2], pixelWidth};
    const std::array targetY{0, sourceY[1], pixelHeight - tile.height() + sourceY[2], pixelHeight};

    painter.save();
    painter.scale(1 / dpr, 1 / dpr);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            if (x == 1 && y == 1) continue;
            const QRectF target(targetX[x], targetY[y], targetX[x + 1] - targetX[x], targetY[y + 1] - targetY[y]);
            const QRectF source(sourceX[x], sourceY[y], sourceX[x + 1] - sourceX[x], sourceY[y + 1] - sourceY[y]);
            painter.drawImage(target, tile, source);
        }
    }
    painter.restore();
}

}  // namespace swooframe::ui
