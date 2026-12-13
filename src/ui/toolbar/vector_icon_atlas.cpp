#include "ui/toolbar/vector_icon_atlas.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <set>

#include <QAbstractButton>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace pixelpin::ui {

contracts::AnnotationKind ToolbarUiStyle::activeKindForSlot(const QString& slot) const {
    if (slot == QStringLiteral("geometry")) return geometryKind;
    if (slot == QStringLiteral("pencil")) return pencilKind;
    if (slot == QStringLiteral("arrow")) return arrowKind;
    if (slot == QStringLiteral("text")) return contracts::AnnotationKind::FeatheredText;
    if (slot == QStringLiteral("serial")) return contracts::AnnotationKind::SerialNumber;
    if (slot == QStringLiteral("mosaic")) return mosaicKind;
    if (slot == QStringLiteral("spotlight")) return spotlightKind;
    if (slot == QStringLiteral("eraser") && eraserRectangle) return contracts::AnnotationKind::EraserRectangle;
    return contracts::AnnotationKind::Rectangle;
}

void ToolbarUiStyle::setQStrokeColor(const QColor& c) noexcept {
    if (!c.isValid()) return;
    coreStyle.strokeColor = {
        static_cast<uint8_t>(c.red()),
        static_cast<uint8_t>(c.green()),
        static_cast<uint8_t>(c.blue()),
        static_cast<uint8_t>(c.alpha())};
}

const std::vector<CaptureFunctionSpec>& captureFunctionSpecs() {
    static const std::vector<CaptureFunctionSpec> kSpecs{
        {QStringLiteral("translate"), QStringLiteral("截图翻译"), QStringLiteral("Ctrl+Shift+T"), 0},
        {QStringLiteral("long_shot"), QStringLiteral("长截图"), QStringLiteral("L"), 0},
        {QStringLiteral("record"), QStringLiteral("录制屏幕"), QStringLiteral("V"), 0},
        {QStringLiteral("pin"), QStringLiteral("贴图"), QStringLiteral("Ctrl+T"), 0},
        {QStringLiteral("save"), QStringLiteral("保存图片"), QStringLiteral("Ctrl+S"), 0},
        {QStringLiteral("cancel"), QStringLiteral("关闭截图"), QStringLiteral("Esc"), 0},
        {QStringLiteral("copy"), QStringLiteral("复制并关闭"), QStringLiteral("Enter / Ctrl+C"), 0},
        {QStringLiteral("ocr"), QStringLiteral("文字识别"), QString{}, 1},
        {QStringLiteral("ocr_doc"), QStringLiteral("文档识别"), QString{}, 1},
        {QStringLiteral("ocr_table"), QStringLiteral("表格识别"), QString{}, 1},
        {QStringLiteral("quick_save"), QStringLiteral("快速保存"), QString{}, 1},
        {QStringLiteral("latex_ocr"), QStringLiteral("公式识别"), QString{}, 1},
        {QStringLiteral("win_pin"), QStringLiteral("窗口贴图"), QStringLiteral("W"), 1},
        {QStringLiteral("print"), QStringLiteral("打印"), QString{}, 2},
        {QStringLiteral("image_edit"), QStringLiteral("图像编辑"), QString{}, 2},
    };
    return kSpecs;
}

CaptureFunctionSpec findCaptureFunctionSpec(const QString& action) {
    for (const auto& s : captureFunctionSpecs()) {
        if (s.action == action) return s;
    }
    return {action, action, QString{}, 1};
}

std::vector<std::pair<QString, int>> parseCaptureFunctionButtons(const QString& raw) {
    std::set<QString> known;
    for (const auto& s : captureFunctionSpecs()) known.insert(s.action);

    std::set<QString> seen;
    std::vector<std::pair<QString, int>> ordered;
    for (const QString& token : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString piece = token.trimmed();
        const int colon = piece.indexOf(QLatin1Char(':'));
        if (colon <= 0) continue;
        const QString act = piece.left(colon).trimmed();
        bool ok = false;
        const int vis = piece.mid(colon + 1).trimmed().toInt(&ok);
        if (!ok || vis < 0 || vis > 2 || !known.contains(act) || seen.contains(act)) continue;
        seen.insert(act);
        ordered.emplace_back(act, vis);
    }
    for (const auto& s : captureFunctionSpecs()) {
        if (!seen.contains(s.action)) {
            ordered.emplace_back(s.action, s.defaultVisibility);
        }
    }
    return ordered;
}

QString formatCaptureFunctionButtons(const std::vector<std::pair<QString, int>>& entries) {
    std::set<QString> known;
    for (const auto& s : captureFunctionSpecs()) known.insert(s.action);

    std::set<QString> seen;
    QStringList parts;
    for (const auto& [act, vis] : entries) {
        if (known.contains(act) && !seen.contains(act) && vis >= 0 && vis <= 2) {
            seen.insert(act);
            parts.push_back(QStringLiteral("%1:%2").arg(act).arg(vis));
        }
    }
    for (const auto& s : captureFunctionSpecs()) {
        if (!seen.contains(s.action)) {
            parts.push_back(QStringLiteral("%1:%2").arg(s.action).arg(s.defaultVisibility));
        }
    }
    return parts.join(QLatin1Char(','));
}

PartitionedFunctionButtons partitionCaptureFunctionButtons(const QString& raw) {
    PartitionedFunctionButtons out;
    for (const auto& [act, vis] : parseCaptureFunctionButtons(raw)) {
        if (vis == 0) out.alwaysShow.push_back(act);
        else if (vis == 1) out.inMoreMenu.push_back(act);
        else out.hidden.push_back(act);
    }
    return out;
}

std::vector<QStringList> parseMarkToolbarColumns(const QString& raw) {
    static const QStringList kValid{
        QStringLiteral("geometry"), QStringLiteral("pencil"), QStringLiteral("arrow"), QStringLiteral("text"),
        QStringLiteral("serial"), QStringLiteral("mosaic"), QStringLiteral("eraser"), QStringLiteral("spotlight")};
    const QString effective = std::ranges::any_of(raw, [](QChar c) { return c.unicode() < 32; })
        ? QString::fromLatin1(kDefaultMarkToolbarButtons) : raw;
    std::vector<QStringList> columns;
    QStringList seen;
    for (const auto& piece : effective.split(u',')) {
        QStringList column;
        for (const auto& token : piece.split(u'+')) {
            const auto slot = token.trimmed();
            if (!kValid.contains(slot) || seen.contains(slot)) continue;
            column.push_back(slot);
            seen.push_back(slot);
        }
        if (!column.isEmpty()) columns.push_back(std::move(column));
    }
    return columns;
}

QStringList parseMarkToolbarSlots(const QString& raw) {
    QStringList visible;
    for (const auto& column : parseMarkToolbarColumns(raw)) visible.append(column);
    return visible;
}

QPoint computeFloatingToolbarPosition(
    const contracts::PixelRect& primary, const QSize& toolbarSize,
    const contracts::PixelRect& limit, const std::optional<contracts::PixelRect>& secondary, int gap) noexcept {
    const int w = toolbarSize.width(), h = toolbarSize.height();
    const int x = std::max(limit.x, std::min(primary.right() - w, limit.right() - w));
    const int below = primary.bottom() + gap;
    const int above = primary.y - gap - h;
    const int preferred = (below + h <= limit.bottom()) ? below : above;

    std::vector<int> rawCandidates{preferred, above, below};
    if (secondary.has_value()) {
        rawCandidates.push_back(secondary->y - gap - h);
        rawCandidates.push_back(secondary->bottom() + gap);
    }
    rawCandidates.push_back(limit.bottom() - h);
    rawCandidates.push_back(limit.y);

    std::vector<QPoint> positions;
    for (int cy : rawCandidates) {
        const int clampedY = std::clamp(cy, limit.y, std::max(limit.y, limit.bottom() - h));
        const QPoint pt(x, clampedY);
        if (std::find(positions.begin(), positions.end(), pt) != positions.end()) continue;
        positions.push_back(pt);
        if (!secondary.has_value() || !contracts::PixelRect{x, clampedY, w, h}.intersection(*secondary).has_value()) {
            return pt;
        }
    }
    if (positions.empty()) return QPoint(limit.x, limit.y);

    int bestOverlap = std::numeric_limits<int>::max();
    QPoint best = positions.front();
    for (const QPoint& pt : positions) {
        const auto ov = contracts::PixelRect{pt.x(), pt.y(), w, h}.intersection(*secondary);
        const int area = ov.has_value() ? (ov->width * ov->height) : 0;
        if (area < bestOverlap) {
            bestOverlap = area;
            best = pt;
        }
    }
    return best;
}

void paintCaptureActionVectorIcon(
    QPainter& painter, const QString& action, const QColor& fg, bool inMainBar, const QColor& cardBackground) {
    painter.save();
    painter.setPen(QPen(fg, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);

    if (action == QStringLiteral("pin")) {
        painter.translate(9.0, 9.0); painter.rotate(40.0); painter.translate(-9.0, -9.0);
        QPainterPath p(QPointF(5.0, 2.0));
        for (const auto& [x, y] : std::array<std::pair<qreal, qreal>, 6>{{{13, 2}, {12, 7}, {15, 11}, {3, 11}, {6, 7}, {5, 2}}}) p.lineTo(x, y);
        painter.drawPath(p);
        painter.drawLine(QPointF(9.0, 11.0), QPointF(9.0, 17.0));
    } else if (action == QStringLiteral("save")) {
        painter.drawLine(QPointF(9.0, 1.5), QPointF(9.0, 12.0));
        painter.drawLine(QPointF(5.0, 8.0), QPointF(9.0, 12.0));
        painter.drawLine(QPointF(9.0, 12.0), QPointF(13.0, 8.0));
        QPainterPath p(QPointF(2.0, 11.0)); p.lineTo(2.0, 16.0); p.lineTo(16.0, 16.0); p.lineTo(16.0, 11.0);
        painter.drawPath(p);
    } else if (action == QStringLiteral("cancel")) {
        painter.drawLine(QPointF(4.0, 4.0), QPointF(14.0, 14.0));
        painter.drawLine(QPointF(14.0, 4.0), QPointF(4.0, 14.0));
    } else if (action == QStringLiteral("copy")) {
        if (inMainBar) {
            QPainterPath back(QPointF(6.0, 6.0));
            back.lineTo(6.0, 3.0); back.quadTo(6.0, 2.0, 7.0, 2.0); back.lineTo(15.0, 2.0);
            back.quadTo(16.0, 2.0, 16.0, 3.0); back.lineTo(16.0, 11.0); back.quadTo(16.0, 12.0, 15.0, 12.0);
            back.lineTo(12.0, 12.0);
            painter.drawPath(back);
        } else {
            painter.drawRoundedRect(QRectF(6.0, 2.0, 10.0, 10.0), 1.0, 1.0);
            painter.setBrush(cardBackground);
        }
        painter.drawRoundedRect(QRectF(2.0, 6.0, 10.0, 10.0), 1.0, 1.0);
    } else if (action == QStringLiteral("translate")) {
        painter.drawLine(QPointF(5.5, 2.0), QPointF(5.5, 3.6));
        painter.drawLine(QPointF(1.8, 3.8), QPointF(9.4, 3.8));
        painter.drawLine(QPointF(7.8, 3.8), QPointF(2.4, 9.8));
        painter.drawLine(QPointF(3.3, 5.2), QPointF(8.6, 9.8));
        painter.drawLine(QPointF(13.0, 8.2), QPointF(9.8, 16.0));
        painter.drawLine(QPointF(13.0, 8.2), QPointF(16.2, 16.0));
        painter.drawLine(QPointF(10.8, 13.6), QPointF(15.2, 13.6));
    } else if (action == QStringLiteral("long_shot")) {
        painter.drawRoundedRect(QRectF(3.5, 1.8, 11.0, 14.4), 1.5, 1.5);
        painter.drawLine(QPointF(6.0, 5.2), QPointF(12.0, 5.2));
        painter.drawLine(QPointF(9.0, 7.6), QPointF(9.0, 13.6));
        painter.drawLine(QPointF(6.6, 11.2), QPointF(9.0, 13.6));
        painter.drawLine(QPointF(11.4, 11.2), QPointF(9.0, 13.6));
    } else if (action == QStringLiteral("record")) {
        painter.drawRoundedRect(QRectF(2.0, 4.5, 9.8, 9.0), 1.5, 1.5);
        QPainterPath p(QPointF(11.8, 7.2)); p.lineTo(16.2, 4.8); p.lineTo(16.2, 13.2); p.lineTo(11.8, 10.8); p.closeSubpath();
        painter.drawPath(p);
    } else if (action == QStringLiteral("record_start")) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#dc2626")));
        painter.drawEllipse(QRectF(3, 3, 12, 12));
    } else if (action == QStringLiteral("pause")) {
        for (const qreal x : {6, 12}) painter.drawLine(QPointF(x, 4), QPointF(x, 14));
    } else if (action == QStringLiteral("keyboard")) {
        painter.drawRoundedRect(QRectF(1.5, 4, 15, 10), 2, 2);
        for (int y : {7, 10})
            for (int x : {5, 9, 13}) painter.drawPoint(QPointF(x, y));
    } else if (action == QStringLiteral("speaker")) {
        painter.drawPolygon(QPolygonF{{2, 6}, {5, 6}, {9, 3}, {9, 15}, {5, 12}, {2, 12}});
        painter.drawArc(QRectF(7, 4, 9, 10), -60 * 16, 120 * 16);
    } else if (action == QStringLiteral("mic")) {
        painter.drawRoundedRect(QRectF(6, 2, 6, 10), 3, 3);
        painter.drawArc(QRectF(3, 4, 12, 11), 180 * 16, 180 * 16);
        painter.drawLine(QPointF(9, 15), QPointF(9, 17));
    } else if (action == QStringLiteral("refresh")) {
        painter.drawArc(QRectF(3.5, 3.5, 11, 11), 5 * 16, 300 * 16);
        painter.drawPolyline(QPolygonF{{14.5, 10}, {14.5, 5}, {10, 5}});
    } else if (action == QStringLiteral("camera")) {
        painter.drawRoundedRect(QRectF(2, 5, 14, 10), 2, 2);
        painter.drawEllipse(QRectF(6, 7, 6, 6));
        painter.drawLine(QPointF(6, 3), QPointF(10, 3));
    } else if (action == QStringLiteral("crop")) {
        painter.drawPolyline(QPolygonF{{5, 2}, {5, 13}, {16, 13}});
        painter.drawPolyline(QPolygonF{{2, 5}, {13, 5}, {13, 16}});
    } else if (action == QStringLiteral("play")) {
        painter.drawPolygon(QPolygonF{{5, 3}, {14, 9}, {5, 15}});
    } else if (action == QStringLiteral("stop")) {
        painter.drawRoundedRect(QRectF(4, 4, 10, 10), 1, 1);
    } else if (action == QStringLiteral("undo") || action == QStringLiteral("redo")) {
        if (action == QStringLiteral("redo")) { painter.translate(18.0, 0.0); painter.scale(-1.0, 1.0); }
        painter.drawLine(QPointF(7.5, 4.2), QPointF(3.8, 7.5));
        painter.drawLine(QPointF(3.8, 7.5), QPointF(7.5, 10.8));
        QPainterPath p(QPointF(4.2, 7.5)); p.lineTo(10.8, 7.5); p.arcTo(QRectF(7.2, 7.5, 7.2, 7.0), 90.0, -180.0); p.lineTo(5.5, 14.5);
        painter.drawPath(p);
    } else if (action == QStringLiteral("qrcode")) {
        painter.drawRect(QRectF(2.5, 2.5, 5.2, 5.2));
        painter.drawRect(QRectF(10.3, 2.5, 5.2, 5.2));
        painter.drawRect(QRectF(2.5, 10.3, 5.2, 5.2));
        painter.setPen(Qt::NoPen); painter.setBrush(fg);
        painter.drawRect(QRectF(10.3, 10.3, 2.4, 2.4));
        painter.drawRect(QRectF(13.1, 13.1, 2.4, 2.4));
    } else if (action == QStringLiteral("ocr")) {
        for (const auto& c : std::array<std::array<qreal, 4>, 4>{{{2.5, 2.5, 3.2, 3.2}, {15.5, 2.5, -3.2, 3.2}, {2.5, 15.5, 3.2, -3.2}, {15.5, 15.5, -3.2, -3.2}}}) {
            painter.drawLine(QPointF(c[0], c[1]), QPointF(c[0] + c[2], c[1]));
            painter.drawLine(QPointF(c[0], c[1]), QPointF(c[0], c[1] + c[3]));
        }
        painter.drawLine(QPointF(9.0, 5.2), QPointF(6.0, 12.8));
        painter.drawLine(QPointF(9.0, 5.2), QPointF(12.0, 12.8));
        painter.drawLine(QPointF(7.1, 10.6), QPointF(10.9, 10.6));
    } else if (action == QStringLiteral("quick_save")) {
        QPainterPath p(QPointF(10.2, 2.0)); p.lineTo(5.2, 9.2); p.lineTo(9.0, 9.2); p.lineTo(7.8, 15.8); p.lineTo(12.8, 8.6); p.lineTo(9.0, 8.6); p.closeSubpath();
        painter.drawPath(p);
    } else if (action == QStringLiteral("win_pin")) {
        painter.drawRoundedRect(QRectF(2.2, 3.0, 13.6, 12.0), 1.5, 1.5);
        painter.drawLine(QPointF(2.2, 6.4), QPointF(15.8, 6.4));
        painter.drawRect(QRectF(8.2, 8.2, 5.4, 4.6));
    } else if (action == QStringLiteral("ocr_doc")) {
        painter.drawRoundedRect(QRectF(3.5, 2.0, 11.0, 14.0), 1.4, 1.4);
        painter.drawLine(QPointF(6.0, 6.0), QPointF(12.0, 6.0));
        painter.drawLine(QPointF(6.0, 9.2), QPointF(12.0, 9.2));
        painter.drawLine(QPointF(6.0, 12.4), QPointF(10.2, 12.4));
    } else if (action == QStringLiteral("ocr_table")) {
        painter.drawRoundedRect(QRectF(2.4, 3.0, 13.2, 12.0), 1.2, 1.2);
        painter.drawLine(QPointF(2.4, 7.0), QPointF(15.6, 7.0));
        painter.drawLine(QPointF(2.4, 11.0), QPointF(15.6, 11.0));
        painter.drawLine(QPointF(7.2, 3.0), QPointF(7.2, 15.0));
    } else if (action == QStringLiteral("latex_ocr")) {
        QPainterPath p(QPointF(13.5, 3.2)); p.lineTo(4.8, 3.2); p.lineTo(9.4, 9.0); p.lineTo(4.8, 14.8); p.lineTo(13.5, 14.8);
        painter.drawPath(p);
    } else if (action == QStringLiteral("print")) {
        painter.drawRect(QRectF(5.0, 2.2, 8.0, 4.0));
        painter.drawRoundedRect(QRectF(2.4, 6.2, 13.2, 6.2), 1.4, 1.4);
        painter.drawRect(QRectF(5.0, 10.6, 8.0, 5.0));
    } else if (action == QStringLiteral("image_edit")) {
        painter.drawRoundedRect(QRectF(2.8, 2.5, 12.4, 13.0), 1.4, 1.4);
        painter.drawLine(QPointF(2.8, 6.8), QPointF(15.2, 6.8));
        painter.drawLine(QPointF(2.8, 11.2), QPointF(15.2, 11.2));
        painter.drawLine(QPointF(6.2, 9.0), QPointF(11.8, 9.0));
    } else if (action == QStringLiteral("more")) {
        painter.setPen(Qt::NoPen); painter.setBrush(fg);
        for (qreal cx : {4.5, 9.0, 13.5}) painter.drawEllipse(QPointF(cx, 9.0), 1.4, 1.4);
    } else {
        painter.setPen(QPen(QColor(QStringLiteral("#16a34a")), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath p(QPointF(3.2, 9.4)); p.lineTo(7.4, 13.6); p.lineTo(14.8, 5.2);
        painter.drawPath(p);
    }
    painter.restore();
}

QPixmap renderCaptureActionPixmap(const QString& action, int size, bool transparent, const QColor& fg) {
    const int s = std::max(transparent ? 12 : 16, size);
    QPixmap pix(s, s);
    pix.fill(transparent ? Qt::transparent : Qt::white);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (transparent) p.scale(s / 18.0, s / 18.0);
    else p.translate(4.5, 4.0);
    const QColor ink = fg.isValid()
        ? fg
        : (transparent ? resolveWidgetSurfaceTokens().iconPrimary : QColor(QStringLiteral("#242424")));
    paintCaptureActionVectorIcon(p, action, ink, transparent);
    return pix;
}

void setCaptureButtonIcon(QAbstractButton& button, const QString& action, const QString& label) {
    QPixmap icon(20, 20);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(1.5, 1);
    paintCaptureActionVectorIcon(painter, action, resolveWidgetSurfaceTokens(&button).iconPrimary, true);
    painter.end();
    button.setIcon(QIcon(icon));
    button.setIconSize(icon.size());
    button.setToolTip(label);
    button.setAccessibleName(label);
}

QPixmap renderAnnotationToolPixmap(
    const QString& slot, const ToolbarUiStyle& style, bool active, int size, bool transparent, const QColor& fg) {
    const int s = std::max(16, size);
    QPixmap pix(s, s);
    pix.fill(transparent ? Qt::transparent : Qt::white);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (transparent) p.scale(s / 18.0, s / 18.0);
    else p.translate(4.5, 4.0);
    const auto tokens = resolveWidgetSurfaceTokens();
    const QColor ink = fg.isValid()
        ? fg
        : (transparent ? (active ? tokens.selectedFg : tokens.iconPrimary)
                       : QColor(active ? QLatin1StringView(kToolbarAccentBlueHex) : QStringLiteral("#242424")));
    paintAnnotationToolVectorIcon(p, slot, style, ink);
    return pix;
}

}  // namespace pixelpin::ui
