#include "ui/pin/pin_window.hpp"

#include <algorithm>

#include <QApplication>
#include <QCursor>
#include <QScreen>
#include <QWindow>

namespace swooframe::ui {
namespace {

const contracts::DisplayGeometry* displayForSource(
    const contracts::PixelRect& rect, std::span<const contracts::DisplayGeometry> displays) {
    const contracts::DisplayGeometry* best = nullptr;
    qint64 bestArea = 0;
    for (const auto& display : displays) {
        const auto overlap = rect.intersection(display.physical);
        if (!overlap || !display.logical.isValid()) continue;
        const qint64 area = qint64(overlap->width) * overlap->height;
        if (area > bestArea) {
            bestArea = area;
            best = &display;
        }
    }
    return best;
}

QPoint clampCentered(const QSize& size, const QRect& available, const QPoint& center) {
    const int x = center.x() - size.width() / 2;
    const int y = center.y() - size.height() / 2;
    return {std::clamp(x, available.left(), available.left() + std::max(0, available.width() - size.width())),
            std::clamp(y, available.top(), available.top() + std::max(0, available.height() - size.height()))};
}

double fitZoom(const QSize& pixels, double dpr, const QRect& available) {
    constexpr double maxScreenFraction = 0.8;
    return std::min({1.0, available.width() * maxScreenFraction * dpr / std::max(1, pixels.width()),
                           available.height() * maxScreenFraction * dpr / std::max(1, pixels.height())});
}

}  // namespace

void PinWindow::positionAtStart(std::optional<contracts::PixelRect> origin,
                                std::span<const contracts::DisplayGeometry> displays) {
    const QPoint cursor = QCursor::pos();
    auto* primary = QApplication::primaryScreen();
    auto* target = settings_.pin_position == 2 ? primary : QApplication::screenAt(cursor);
    QPointF logical;
    const bool hasSource = origin && origin->isValid();
    const bool atSource = hasSource && settings_.pin_position == 0;
    if (atSource) {
        if (const auto* mapping = displayForSource(*origin, displays)) {
            const auto local = mapping->physicalToLocal({origin->x, origin->y});
            logical = QPointF(mapping->logical.x + local.x, mapping->logical.y + local.y);
            const QRect bounds(mapping->logical.x, mapping->logical.y, mapping->logical.width, mapping->logical.height);
            const auto screens = QApplication::screens();
            const auto screen = std::ranges::find_if(screens, [&](QScreen* item) { return item->geometry() == bounds; });
            target = screen != screens.end() ? *screen : QApplication::screenAt(logical.toPoint());
        } else {
            const QPoint probe(origin->x, origin->y);
            target = QApplication::screenAt(probe);
            if (const auto* screen = target ? target : primary) {
                const QPoint topLeft = screen->geometry().topLeft();
                logical = QPointF(topLeft) + QPointF(probe - topLeft) / std::max(0.1, screen->devicePixelRatio());
            } else {
                logical = probe;
            }
        }
    }
    if (!target) target = primary;
    if (target) {
        dpr_ = std::max(0.1, target->devicePixelRatio());
        winId();
        windowHandle()->setScreen(target);
    }
    const QRect available = target ? target->availableGeometry() : QRect(0, 0, 1280, 800);
    if (!hasSource) {
        viewport_.zoom = clampZoom(settings_.pin_auto_shrink ? fitZoom(transformedImage_.size(), dpr_, available) : 1.0);
    }
    const QSize imageSize(std::max(1, qRound(transformedImage_.width() * viewport_.zoom / dpr_)),
                          std::max(1, qRound(transformedImage_.height() * viewport_.zoom / dpr_)));
    resize(imageSize + QSize(2 * kShadowMargin, 2 * kShadowMargin));
    if (atSource) {
        move(logical.toPoint() - QPoint(kShadowMargin, kShadowMargin));
    } else if (settings_.pin_position == 1) {
        QRect frame(QPoint{}, size());
        frame.moveCenter(cursor);
        move(frame.topLeft());
    } else {
        move(clampCentered(size(), available, available.center()));
    }
    if (!windowHandle()) return;
    connect(windowHandle(), &QWindow::screenChanged, this, [this](QScreen* screen) {
        if (!screen) return;
        const double nextDpr = std::max(0.1, screen->devicePixelRatio());
        if (qFuzzyCompare(dpr_, nextDpr)) return;
        dpr_ = nextDpr;
        setZoom(viewport_.zoom);
        if (mouse_.draggingWindow) mouse_.dragOffset = QCursor::pos() - pos();
    });
}

void PinWindow::ensureDisplayed() {
    const QRect windowContent = globalContentRect();
    auto* screen = QApplication::screenAt(windowContent.center());
    if (!screen) screen = this->screen();
    if (!screen) screen = QApplication::primaryScreen();
    if (!screen) return;
    const QRect intersection = screen->availableGeometry().intersected(windowContent);
    if (intersection.width() >= std::min(33, windowContent.width()) &&
        intersection.height() >= std::min(33, windowContent.height())) return;
    if (QApplication::primaryScreen()) screen = QApplication::primaryScreen();
    const QRect available = screen->availableGeometry();
    if (!thumbnail_.collapsed) {
        dpr_ = std::max(0.1, screen->devicePixelRatio());
        setZoom(fitZoom(transformedImage_.size(), dpr_, available));
    }
    move(clampCentered(size(), available, available.center()));
}

void PinWindow::fitToCurrentScreen() {
    if (thumbnail_.collapsed) setThumbnailCollapsed(false);
    const auto* current = screen() ? screen() : QApplication::primaryScreen();
    if (!current) return;
    const QRect available = current->availableGeometry();
    dpr_ = std::max(0.1, current->devicePixelRatio());
    setZoom(fitZoom(transformedImage_.size(), dpr_, available));
    move(clampCentered(size(), available, globalContentRect().center()));
}

}  // namespace swooframe::ui
