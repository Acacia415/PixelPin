#include "ui/desktop/desktop_action_model.hpp"

#include <algorithm>
#include <array>
#include <set>

#include <QPainter>
#include <QPen>

#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {

QPoint FixedToolbarLayout::moreAnchor(int index) const {
    if (buttons.empty()) {
        return body.bottomRight();
    }
    const int idx = (index < 0)
        ? static_cast<int>(buttons.size()) + index
        : std::min(index, static_cast<int>(buttons.size()) - 1);
    const QRect& r = buttons[static_cast<std::size_t>(std::max(0, idx))];
    return QPoint(r.center().x(), body.y() + body.height() + 4);
}

const std::vector<DesktopActionSpec>& standardDesktopActions() {
    static const std::vector<DesktopActionSpec> kActions{
        {QStringLiteral("screenshot"), QStringLiteral("截图"), true},
        {QStringLiteral("pin"), QStringLiteral("贴图"), true},
        {QStringLiteral("delayScreenshot"), QStringLiteral("延时截图"), true},
        {QStringLiteral("ocr"), QStringLiteral("文本识别"), true},
        {QStringLiteral("longScreenshot"), QStringLiteral("长截图"), true},
        {QStringLiteral("gif"), QStringLiteral("录制屏幕"), true},
        {QStringLiteral("translate"), QStringLiteral("翻译"), true},
        {QStringLiteral("documentRecognition"), QStringLiteral("文档识别"), true},
        {QStringLiteral("tableRecognition"), QStringLiteral("表格识别"), true},
        {QStringLiteral("formulaRecognition"), QStringLiteral("公式识别"), true},
    };
    return kActions;
}

DesktopActionSpec findDesktopAction(const QString& key) {
    if (key == QStringLiteral("history_center")) {
        return {QStringLiteral("history_center"), QStringLiteral("历史记录"), true};
    }
    if (key == QStringLiteral("__more__")) {
        return {QStringLiteral("__more__"), QStringLiteral("更多"), true};
    }
    for (const auto& act : standardDesktopActions()) {
        if (act.key == key) {
            return act;
        }
    }
    return {key, key, false};
}

DesktopActionGroups parseDesktopActionGroups(
    const QString& alwaysShowCsv, const QString& moreCsv, const QString& alwaysHideCsv) {
    std::set<QString> known;
    for (const auto& act : standardDesktopActions()) {
        known.insert(act.key);
    }
    known.insert(QStringLiteral("history_center"));

    std::set<QString> used;
    auto parseOne = [&](const QString& csv) {
        QStringList out;
        for (const QString& raw : csv.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString k = raw.trimmed();
            if (known.contains(k) && !used.contains(k)) {
                out.push_back(k);
                used.insert(k);
            }
        }
        return out;
    };

    DesktopActionGroups groups;
    groups.alwaysShow = parseOne(alwaysShowCsv);
    groups.more = parseOne(moreCsv);
    groups.alwaysHide = parseOne(alwaysHideCsv);
    for (const auto& act : standardDesktopActions()) {
        if (!used.contains(act.key)) {
            groups.more.push_back(act.key);
        }
    }
    return groups;
}

QPoint constrainToWorkArea(const QPoint& point, const QSize& size, const QRect& area) noexcept {
    if (!area.isValid()) {
        return point;
    }
    const int maxX = std::max(area.left(), area.right() + 1 - size.width());
    const int maxY = std::max(area.top(), area.bottom() + 1 - size.height());
    return QPoint(std::clamp(point.x(), area.left(), maxX), std::clamp(point.y(), area.top(), maxY));
}

QPoint constrainBallToWorkArea(const QPoint& point, const QRect& area) noexcept {
    if (!area.isValid()) {
        return point;
    }
    return QPoint(
        std::clamp(point.x(), area.left() - 52, area.right() - 52),
        std::clamp(point.y(), area.top() - 52, area.bottom() - 52));
}

QPoint popupDrawerPosition(const QRect& anchor, const QSize& popupSize, const QRect& area, int gap) noexcept {
    const int x = (anchor.center().x() < area.center().x())
        ? (anchor.right() + 1 + gap)
        : (anchor.left() - gap - popupSize.width());
    return constrainToWorkArea(QPoint(x, anchor.center().y() - popupSize.height() / 2), popupSize, area);
}

std::optional<std::pair<QPoint, QString>> computeEdgeDockTarget(const QPoint& point, const QRect& area) {
    if (!area.isValid()) {
        return std::nullopt;
    }
    const QRect slot(point + QPoint(28, 28), QSize(48, 48));
    const std::array<std::pair<int, const char*>, 4> distances{{
        {area.right() - slot.right(), "right"},
        {slot.left() - area.left(), "left"},
        {area.bottom() - slot.bottom(), "bottom"},
        {slot.top() - area.top(), "top"},
    }};
    const auto best = std::min_element(
        distances.begin(), distances.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    if (best->first > 32) {
        return std::nullopt;
    }
    QPoint target(point);
    const QString edge = QString::fromLatin1(best->second);
    if (edge == QStringLiteral("left")) target.setX(area.left() - 52);
    else if (edge == QStringLiteral("right")) target.setX(area.right() - 52);
    else if (edge == QStringLiteral("top")) target.setY(area.top() - 52);
    else target.setY(area.bottom() - 52);
    return std::make_pair(target, edge);
}

FixedToolbarLayout computeFixedToolbarLayout(int buttonCount, int shadow) {
    const int count = std::max(0, buttonCount);
    const int sh = std::max(0, shadow);
    const int width = 48 + 24 + 31 * count + 4 * std::max(0, count - 1);
    const QSize size(width + 11 + 2 * sh, 59 + 2 * sh);
    const QRect body(sh, sh + 11, width, 48);
    const QRect grip(sh, sh + 11, 48, 48);
    const QRect logo = grip.adjusted(7, 7, -7, -7);
    std::vector<QRect> buttons;
    buttons.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        buttons.emplace_back(sh + 60 + 35 * i, sh + 19, 31, 31);
    }
    const QRect closeGlyph(size.width() - sh - 14, sh, 14, 14);
    return FixedToolbarLayout{
        size, body, grip, logo, std::move(buttons),
        closeGlyph, closeGlyph.adjusted(-2, -2, 2, 2), closeGlyph.adjusted(-4, -4, 4, 4)};
}

MorePanelLayout computeMorePanelLayout(int itemCount, int adjustWidth) {
    const int count = std::max(0, itemCount);
    const int adjW = std::max(0, adjustWidth);
    const int columns = std::min(4, std::max(1, count));
    const int rows = (count + 3) / 4;
    const int gridW = columns * 31 + (columns - 1) * 4;
    const int gridH = rows > 0 ? (rows * 31 + (rows - 1) * 4) : 0;
    const int contentW = std::max(gridW, adjW);
    const QSize size(contentW + 24, gridH + 48 + (count > 0 ? 1 : 0));
    std::vector<QRect> items;
    items.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        items.emplace_back(12 + (i % 4) * 35, 12 + (i / 4) * 35, 31, 31);
    }
    const QRect adjust(contentW + 12 - adjW, gridH + (count > 0 ? 5 : 4), adjW, 32);
    const std::optional<int> divY = (count > 0) ? std::optional<int>(gridH + 12) : std::nullopt;
    return MorePanelLayout{size, std::move(items), adjust, QRect(6, 6, size.width() - 12, size.height() - 12), divY};
}

QPoint computeMorePanelPosition(const QPoint& anchor, const QSize& size, const QRect& area, const QRect& avoid) noexcept {
    if (!area.isValid()) {
        return anchor;
    }
    int x = std::max(area.left(), anchor.x() - size.width() / 2);
    x = (size.width() <= area.width()) ? std::min(x, area.right() - size.width()) : area.left();
    int y = anchor.y() - 6;
    const QRect body(x + 6, y + 6, size.width() - 12, size.height() - 12);
    if (y + size.height() > area.bottom() || (avoid.isValid() && body.intersects(avoid))) {
        y = (avoid.isValid() ? (avoid.top() - 4) : anchor.y()) + 6 - size.height();
    }
    y = std::max(area.top(), y);
    y = (size.height() <= area.height()) ? std::min(y, area.bottom() - size.height()) : area.top();
    return QPoint(x, y);
}

bool processMatchesHidePatterns(const QString& processPath, const QString& semicolonPatterns) {
    QString normalized = processPath.trimmed();
    if (normalized.isEmpty()) {
        return false;
    }
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString lowerPath = normalized.toLower();
    const QString baseName = lowerPath.section(QLatin1Char('/'), -1);
    for (const QString& raw : semicolonPatterns.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        QString pat = raw.trimmed();
        if (pat.isEmpty()) {
            continue;
        }
        pat.replace(QLatin1Char('\\'), QLatin1Char('/'));
        const QString lowerPat = pat.toLower();
        if (lowerPat == lowerPath || lowerPat == baseName) {
            return true;
        }
    }
    return false;
}

void drawDesktopSymbol(QPainter& painter, const QRectF& rect, const QString& key, const QColor& color) {
    painter.save();
    painter.translate(rect.center());
    painter.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);

    if (key == QStringLiteral("screenshot")) {
        for (const auto& c : std::array<std::array<int, 4>, 4>{{{-8, -7, 1, 1}, {8, -7, -1, 1}, {-8, 7, 1, -1}, {8, 7, -1, -1}}}) {
            painter.drawLine(c[0], c[1], c[0] + c[2] * 5, c[1]);
            painter.drawLine(c[0], c[1], c[0], c[1] + c[3] * 5);
        }
    } else if (key == QStringLiteral("pin")) {
        painter.drawLine(-4, -8, 5, -8);
        painter.drawLine(-2, -8, -2, -1);
        painter.drawLine(3, -8, 3, -1);
        painter.drawLine(-5, 1, 6, 1);
        painter.drawLine(-5, 1, -2, -1);
        painter.drawLine(6, 1, 3, -1);
        painter.drawLine(0, 1, 0, 9);
    } else if (key == QStringLiteral("delayScreenshot") || key == QStringLiteral("history_center")) {
        painter.drawEllipse(QRectF(-8.0, -8.0, 16.0, 16.0));
        painter.drawLine(0, -5, 0, 0);
        painter.drawLine(0, 0, 4, 2);
    } else if (key == QStringLiteral("translate")) {
        QFont f = painter.font();
        f.setPixelSize(13);
        painter.setFont(f);
        painter.drawText(QRectF(-12.0, -12.0, 24.0, 24.0), Qt::AlignCenter, QStringLiteral("文A"));
    } else if (key == QStringLiteral("ocr")) {
        painter.drawRect(QRect(-8, -8, 16, 16));
        QFont f = painter.font();
        f.setPixelSize(12);
        painter.setFont(f);
        painter.drawText(QRectF(-8.0, -8.0, 16.0, 16.0), Qt::AlignCenter, QStringLiteral("A"));
    } else if (key == QStringLiteral("gif")) {
        painter.drawRoundedRect(QRectF(-9.0, -6.0, 12.0, 12.0), 1.0, 1.0);
        painter.drawLine(3, -3, 8, -6);
        painter.drawLine(8, -6, 8, 6);
        painter.drawLine(8, 6, 3, 3);
    } else if (key == QStringLiteral("documentRecognition") || key == QStringLiteral("longScreenshot")) {
        painter.drawRect(QRect(-7, -9, 14, 18));
        for (int y : {-4, 0, 4}) {
            painter.drawLine(-3, y, 4, y);
        }
    } else if (key == QStringLiteral("tableRecognition")) {
        painter.drawRect(QRect(-8, -7, 16, 14));
        painter.drawLine(-8, -2, 8, -2);
        painter.drawLine(-8, 3, 8, 3);
        painter.drawLine(-2, -7, -2, 7);
    } else if (key == QStringLiteral("formulaRecognition")) {
        QFont f = painter.font();
        f.setPixelSize(11);
        painter.setFont(f);
        painter.drawText(QRectF(-13.0, -11.0, 26.0, 22.0), Qt::AlignCenter, QStringLiteral("f(x)"));
    } else if (key == QStringLiteral("__more__")) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        for (int x : {-6, 0, 6}) {
            painter.drawEllipse(QRectF(x - 1.4, -1.4, 2.8, 2.8));
        }
    } else {
        const QPixmap brand = officialBrandPixmap();
        if (!brand.isNull()) {
            const qreal w = std::max(24.0, rect.width());
            const qreal h = std::max(24.0, rect.height());
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter.drawPixmap(QRectF(-w * 0.5, -h * 0.5, w, h), brand, QRectF(brand.rect()));
        } else {
            painter.setPen(QPen(QColor(QStringLiteral("#3388ff")), 4.0, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(-7, 10, -3, -10);
            painter.drawLine(-3, -10, 6, -10);
            painter.drawArc(QRectF(0.0, -10.0, 11.0, 12.0), -90 * 16, 180 * 16);
            painter.drawLine(-4, 2, 6, 2);
        }
    }
    painter.restore();
}

DesktopActionButton::DesktopActionButton(const QString& key, QWidget* parent, bool withLabel)
    : QToolButton(parent), key_(key), withLabel_(withLabel) {
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    const DesktopActionSpec spec = findDesktopAction(key_);
    setAccessibleName(spec.label);
    setToolTip(key_ == QStringLiteral("__more__") ? QStringLiteral("更多工具") : spec.label);
    setFixedSize(withLabel_ ? QSize(100, 64) : QSize(31, 31));
}

void DesktopActionButton::setVisualOpacity(qreal opacity) {
    const qreal clamped = std::clamp(opacity, 0.0, 1.0);
    if (std::abs(visualOpacity_ - clamped) > 1e-4) {
        visualOpacity_ = clamped;
        update();
    }
}

void DesktopActionButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setOpacity(visualOpacity_);

    if (property("morePanelIcon").toBool()) {
        if (isDown()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(QStringLiteral("#3388ff")));
            painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 6.0, 6.0);
        }
        const QColor c(isDown() ? QStringLiteral("#ffffff") : (underMouse() ? QStringLiteral("#3388ff") : QStringLiteral("#454545")));
        painter.translate(QRectF(rect()).center());
        painter.scale(20.0 / 24.0, 20.0 / 24.0);
        drawDesktopSymbol(painter, QRectF(-12.0, -12.0, 24.0, 24.0), key_, c);
        return;
    }

    if (underMouse() || isDown()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(isDown() ? QStringLiteral("#dbeaff") : QStringLiteral("#edf4ff")));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
    }
    const QRectF area = withLabel_ ? QRectF(0.0, 3.0, width(), 32.0) : QRectF(rect());
    const DesktopActionSpec spec = findDesktopAction(key_);
    const QColor c(spec.available ? QStringLiteral("#454545") : QStringLiteral("#999999"));
    if (property("fixedToolbarIcon").toBool()) {
        painter.save();
        painter.translate(QRectF(rect()).center());
        painter.scale(21.0 / 24.0, 21.0 / 24.0);
        drawDesktopSymbol(painter, QRectF(-12.0, -12.0, 24.0, 24.0), key_, c);
        painter.restore();
    } else {
        drawDesktopSymbol(painter, area, key_, c);
    }
    if (withLabel_) {
        painter.setPen(QColor(QStringLiteral("#202020")));
        painter.drawText(QRect(0, 36, width(), 24), Qt::AlignCenter, accessibleName());
    }
}

}  // namespace swooframe::ui
