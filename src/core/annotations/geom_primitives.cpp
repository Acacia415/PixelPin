#include "annotation_internal.hpp"

#include <array>

#include <QGuiApplication>
#include <QPainter>
#include <QPolygonF>
#include <QtMath>

namespace swooframe::core::annotations {
namespace {

QPointF unitVector(QPointF v) {
    const auto length = std::hypot(v.x(), v.y());
    return length > 0 ? v / length : QPointF{1, 0};
}

QPainterPath headShape(QPointF tip, QPointF direction, qreal length, qreal halfWidth) {
    const QPointF normal{-direction.y(), direction.x()};
    const auto base = tip - direction * length;
    QPainterPath path;
    path.addPolygon(QPolygonF{tip, base + normal * halfWidth, tip - direction * (length * 0.78),
                             base - normal * halfWidth});
    path.closeSubpath();
    return path;
}

QFont arrowNoteFont(const AnnotationPrimitive& arrow) {
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(std::max(13, qRound(penWidth(arrow)) * 3 + 6));
    font.setWeight(QFont::DemiBold);
    return font;
}

void drawArrow(QPainter& painter, const QPainterPath& path, qreal width, const QColor& stroke) {
    const auto head = arrowHead(path, width);
    if (head.isEmpty()) {
        painter.drawPath(path);
        return;
    }
    const auto length = path.length();
    const auto cut = path.percentAtLength(length - 0.72 * std::min(length * 0.75, std::max(12.0, width * 3.8)));
    const auto start = path.pointAtPercent(0);
    const auto end = path.pointAtPercent(cut);
    QPainterPath shaft(start);
    shaft.quadTo(path.pointAtPercent(cut * 0.5) * 2 - (start + end) * 0.5, end);
    painter.drawPath(shaft);
    painter.fillPath(head, stroke);
}

}  // namespace

bool pathKind(AnnotationKind kind) {
    return kind == AnnotationKind::Line || kind == AnnotationKind::Arrow || kind == AnnotationKind::Polyline;
}

bool boxKind(AnnotationKind kind) {
    return kind == AnnotationKind::Rectangle || kind == AnnotationKind::Ellipse ||
           kind == AnnotationKind::SerialNumber || kind == AnnotationKind::FeatheredText ||
           kind == AnnotationKind::EraserRectangle || effectKind(kind);
}

QPainterPath boxPath(const AnnotationPrimitive& item) {
    QPainterPath path;
    if (!item.bounds.isValid()) return path;
    const auto rect = box(item.bounds);
    if (item.kind == AnnotationKind::Ellipse || item.kind == AnnotationKind::SerialNumber) {
        path.addEllipse(rect);
    } else {
        const auto radius = std::clamp(qreal(item.style.cornerRadius), 0.0, std::min(rect.width(), rect.height()) / 2);
        if (radius > 0) path.addRoundedRect(rect, radius, radius);
        else path.addRect(rect);
    }
    return path;
}

QPainterPath strokeOutline(const QPainterPath& path, qreal width) {
    if (path.isEmpty() || width <= 0) return {};
    QPainterPathStroker stroker;
    stroker.setWidth(width);
    stroker.setCapStyle(Qt::RoundCap);
    stroker.setJoinStyle(Qt::RoundJoin);
    return stroker.createStroke(path);
}

std::pair<QPointF, QPointF> endpoints(const AnnotationPrimitive& item) {
    if (!item.points.empty()) return {pixel(item.points.front()), pixel(item.points.back())};
    const auto rect = box(item.bounds);
    return {rect.topLeft() + QPointF(.5, .5),
            rect.bottomRight() - QPointF(item.bounds.width > 0 ? .5 : -.5, item.bounds.height > 0 ? .5 : -.5)};
}

QPainterPath linePath(const AnnotationPrimitive& item) {
    const auto [start, end] = endpoints(item);
    QPainterPath path(start);
    if (item.kind == AnnotationKind::Arrow && item.curveControl && start != end) {
        const auto mid = pixel(*item.curveControl);
        path.quadTo(mid * 2 - (start + end) * 0.5, end);
    } else if (item.kind == AnnotationKind::Polyline && item.points.size() > 1) {
        for (std::size_t i = 1; i < item.points.size(); ++i) path.lineTo(pixel(item.points[i]));
    } else {
        path.lineTo(start == end ? end + QPointF(0.01, 0) : end);
    }
    if (path.isEmpty()) path.lineTo(start + QPointF(0.01, 0));
    return path;
}

QPainterPath arrowHead(const QPainterPath& path, qreal width) {
    const auto length = path.length();
    if (length < 2.0) return {};
    const auto tip = path.pointAtPercent(1);
    const auto toward = path.pointAtPercent(path.percentAtLength(length - std::min(length / 2, 1.0)));
    return headShape(tip, unitVector(tip - toward),
                     std::min(length * 0.75, std::max(12.0, width * 3.8)), std::max(4.8, width * 1.55));
}

QPainterPath serialLeader(const AnnotationPrimitive& item) {
    if (!item.leaderTarget || !item.bounds.isValid()) return {};
    const auto badge = box(item.bounds);
    const auto radius = std::min(badge.width(), badge.height()) * 0.5;
    const auto from = badge.center();
    const auto to = pixel(*item.leaderTarget);
    const auto d = to - from;
    const auto distance = std::hypot(d.x(), d.y());
    if (distance <= radius + 1.0) return {};
    const auto direction = unitVector(d);
    const QPointF normal{-direction.y(), direction.x()};
    if (distance <= radius * 2) {
        const auto base = from + direction * (radius * 0.72);
        const auto half = std::min(radius * 0.62, std::max(3.2, radius * 0.44));
        QPainterPath shape;
        shape.addPolygon(QPolygonF{to, base + normal * half, base - normal * half});
        shape.closeSubpath();
        return shape;
    }

    constexpr std::array<double, 3> scales{0.5, 0.4, 0.3};
    const auto width = std::max(1.5, radius * scales[std::clamp(item.style.serialArrowSizeLevel, 0, 2)]);
    const auto start = std::min(radius + width * 1.5, distance - 2);
    const auto headLength = std::min((distance - start) * 0.82, std::max(6.5, width * 3.5));
    QPainterPath shaft(from + direction * start);
    shaft.lineTo(to - direction * (headLength * 0.72));
    auto shape = strokeOutline(shaft, width);
    shape.setFillRule(Qt::WindingFill);
    shape.addPath(headShape(to, direction, headLength, std::max(3.0, width * 1.55)));
    return shape;
}

QRectF arrowCommentBounds(const AnnotationPrimitive& item) {
    if (item.text.empty() || !qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return {};
    const auto text = QString::fromStdString(item.text).trimmed();
    if (text.isEmpty()) return {};
    const QFontMetricsF metrics(arrowNoteFont(item));
    const auto lines = text.split(u'\n');
    qreal width = 0;
    for (const auto& line : lines) width = std::max(width, metrics.horizontalAdvance(line));
    width += 8;
    const auto height = lines.size() * metrics.height() + 4;
    const auto [start, end] = endpoints(item);
    const auto delta = start - end;
    const auto axis = std::hypot(delta.x(), delta.y()) > 1.0
        ? unitVector(delta) : QPointF(-1, 0);
    const auto anchor = start + QPointF(axis.x() * (width / 2 + 8), axis.y() * (height / 2 + 6));
    return {anchor.x() - width / 2, anchor.y() - height / 2, width, height};
}

void drawSerialLabel(QPainter& painter, const AnnotationPrimitive& item, const QColor& background) {
    const auto bounds = box(item.bounds);
    const bool light = background.lightnessF() > 0.82;
    const QColor custom = color(item.style.outlineColor);
    const QColor ring = item.style.serialCustomForeground ? custom
        : light ? QColor(QStringLiteral("#27272a")) : QColor(Qt::white);
    const QColor foreground = item.style.serialCustomForeground ? custom
        : light ? QColor(QStringLiteral("#18181b")) : QColor(Qt::white);
    painter.fillPath(serialLeader(item), background);
    painter.setPen(QPen(ring, 1.5));
    painter.setBrush(background);
    painter.drawEllipse(bounds);
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return;
    constexpr std::array<double, 3> scales{1.5, 1.0, 0.7};
    const auto limit = std::max(4.0, std::min(bounds.width(), bounds.height())) *
                       scales[std::clamp(item.style.serialTextSizeLevel, 0, 2)];
    const auto caption = QString::number(item.serialNumber);
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setWeight(QFont::DemiBold);
    int low = 1, high = 200, best = 1;
    while (low <= high) {
        const auto pixels = low + (high - low) / 2;
        font.setPixelSize(pixels);
        const auto textBounds = QFontMetrics(font).boundingRect(caption);
        if (textBounds.width() > limit || textBounds.height() > limit) high = pixels - 1;
        else { best = pixels; low = pixels + 1; }
    }
    font.setPixelSize(std::max(8, best));
    painter.setFont(font);
    painter.setPen(foreground);
    painter.drawText(bounds, Qt::AlignCenter, caption);
}

void drawGeometry(QPainter& painter, const AnnotationPrimitive& item) {
    const QColor stroke = color(item.style.strokeColor);
    const QColor fill = color(item.style.fillColor);
    const QPen pen(stroke, penWidth(item), Qt::SolidLine,
                   item.style.roundLineCap ? Qt::RoundCap : Qt::SquareCap,
                   item.style.roundLineJoin ? Qt::RoundJoin : Qt::MiterJoin);

    if (pathKind(item.kind)) {
        painter.setPen(pen);
        const auto path = linePath(item);
        if (item.kind == AnnotationKind::Arrow) {
            drawArrow(painter, path, pen.widthF(), stroke);
            const auto comment = arrowCommentBounds(item);
            if (!comment.isEmpty()) {
                const auto font = arrowNoteFont(item);
                const QFontMetricsF metrics(font);
                QPainterPath letters;
                letters.setFillRule(Qt::WindingFill);
                auto baseline = comment.top() + 2 + metrics.ascent();
                for (const auto& line : QString::fromStdString(item.text).trimmed().split(u'\n')) {
                    const auto x = comment.center().x() - metrics.horizontalAdvance(line) / 2;
                    letters.addText(QPointF(x, baseline), font, line);
                    baseline += metrics.height();
                }
                painter.fillPath(letters, stroke);
            }
        } else {
            painter.drawPath(path);
        }
    } else if (item.kind == AnnotationKind::SerialNumber) {
        const auto badge = boxPath(item);
        if (badge.isEmpty()) return;
        const auto background = item.style.filled && fill.alpha() ? fill : stroke;
        if (item.style.serialTextSizeLevel >= 0) {
            drawSerialLabel(painter, item, background);
            return;
        }
        painter.fillPath(serialLeader(item), background);
        painter.fillPath(badge, background);
        if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return;
        auto font = annotationFont(item);
        font.setBold(true);
        const auto bounds = box(item.bounds);
        const auto text = QString::number(item.serialNumber);
        const auto limit = std::clamp(qRound(bounds.height() * 0.75), 1, font.pixelSize());
        font.setPixelSize(limit);
        const auto advance = QFontMetricsF(font).horizontalAdvance(text);
        if (advance > bounds.width() * 0.9)
            font.setPixelSize(std::max(1, qFloor(limit * bounds.width() * 0.9 / advance)));
        painter.setFont(font);
        painter.setPen(color(item.style.outlineColor));
        painter.drawText(bounds, Qt::AlignCenter, text);
    } else if (item.kind == AnnotationKind::Rectangle || item.kind == AnnotationKind::Ellipse) {
        painter.setPen(pen);
        if (item.style.filled) painter.setBrush(fill.alpha() ? fill : stroke);
        painter.drawPath(boxPath(item));
    }
}

}  // namespace swooframe::core::annotations
