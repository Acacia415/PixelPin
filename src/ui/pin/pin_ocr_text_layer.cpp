#include "ui/pin/pin_ocr_text_layer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

void PinOcrTextLayer::clear() {
    result_ = {};
    cells_.clear();
    qrCodes_.clear();
    links_.clear();
    highlightIndices_.clear();
    anchor_ = first_ = last_ = -1;
}

void PinOcrTextLayer::setOcrResult(const contracts::OcrResult& result) {
    clear();
    result_ = result;
    qrCodes_ = result.qrCodes;

    static const QRegularExpression kUrlRe(QStringLiteral(R"(https?://[^\s<>"]+)"));
    for (std::size_t lineIdx = 0; lineIdx < result.lines.size(); ++lineIdx) {
        const auto& line = result.lines[lineIdx];
        const QString qLine = QString::fromStdString(line.text);
        if (qLine.isEmpty()) continue;

        const double lx = line.bounds.x;
        const double ly = line.bounds.y;
        const double lw = std::max<int32_t>(4, line.bounds.width);
        const double lh = std::max<int32_t>(8, line.bounds.height);
        const double step = lw / static_cast<double>(qLine.size());

        for (int i = 0; i < qLine.size(); ++i) {
            OcrCharacterCell cell;
            cell.ch = qLine.at(i);
            cell.sourceBounds = QRectF(lx + i * step, ly, std::max(2.0, step), lh);
            cell.lineIndex = static_cast<int>(lineIdx);
            cell.lineEnd = (i + 1 == qLine.size());
            cells_.push_back(cell);
        }

        auto it = kUrlRe.globalMatch(qLine);
        while (it.hasNext()) {
            const auto m = it.next();
            const double ux = lx + m.capturedStart() * step;
            const double uw = std::max(8.0, m.capturedLength() * step);
            links_.push_back({m.captured(0), QRectF(ux, ly, uw, lh)});
        }
    }
}

int PinOcrTextLayer::characterAt(const QPointF& sourcePt, bool nearest) const noexcept {
    if (cells_.empty()) return -1;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (cells_[i].sourceBounds.adjusted(-1.5, -1.5, 1.5, 1.5).contains(sourcePt)) {
            return static_cast<int>(i);
        }
    }
    if (!nearest) return -1;
    int bestIdx = 0;
    double bestDist = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const QPointF c = cells_[i].sourceBounds.center();
        const double d = std::hypot(c.x() - sourcePt.x(), c.y() - sourcePt.y());
        if (d < bestDist) {
            bestDist = d;
            bestIdx = static_cast<int>(i);
        }
    }
    return bestIdx;
}

std::pair<int, int> PinOcrTextLayer::normalizedSelectionRange() const noexcept {
    if (first_ < 0 || last_ < 0 || cells_.empty()) return {-1, -1};
    const int maxIdx = static_cast<int>(cells_.size()) - 1;
    const int lo = std::clamp(std::min(first_, last_), 0, maxIdx);
    const int hi = std::clamp(std::max(first_, last_), 0, maxIdx);
    return {lo, hi};
}

std::vector<int> PinOcrTextLayer::selectedIndices() const {
    const auto [lo, hi] = normalizedSelectionRange();
    if (lo < 0 || hi < lo) return {};
    std::vector<int> out;
    out.reserve(static_cast<std::size_t>(hi - lo + 1));
    for (int i = lo; i <= hi; ++i) out.push_back(i);
    return out;
}

QString PinOcrTextLayer::selectedText(bool mergeLinesWithSpace) const {
    const auto [lo, hi] = normalizedSelectionRange();
    if (lo < 0 || hi < lo) return {};
    QString out;
    out.reserve(hi - lo + 4);
    for (int i = lo; i <= hi; ++i) {
        out.append(cells_[static_cast<std::size_t>(i)].ch);
        if (i < hi && cells_[static_cast<std::size_t>(i)].lineEnd) {
            out.append(mergeLinesWithSpace ? QLatin1Char(' ') : QLatin1Char('\n'));
        }
    }
    return out;
}

QString PinOcrTextLayer::fullText(bool mergeParagraphs) const {
    if (mergeParagraphs && !result_.paragraphs.empty()) {
        QStringList paras;
        for (const auto& p : result_.paragraphs) paras.push_back(QString::fromStdString(p.text));
        return paras.join(QStringLiteral("\n\n"));
    }
    if (!result_.fullText.empty()) return QString::fromStdString(result_.fullText);
    QStringList lines;
    for (const auto& l : result_.lines) lines.push_back(QString::fromStdString(l.text));
    return lines.join(QLatin1Char('\n'));
}

bool PinOcrTextLayer::beginSelection(const QPointF& sourcePt) {
    const int idx = characterAt(sourcePt, false);
    if (idx < 0) {
        clearSelection();
        return false;
    }
    anchor_ = first_ = last_ = idx;
    return true;
}

bool PinOcrTextLayer::updateSelection(const QPointF& sourcePt) {
    if (anchor_ < 0) return false;
    const int idx = characterAt(sourcePt, true);
    if (idx < 0) return false;
    first_ = anchor_;
    last_ = idx;
    return true;
}

void PinOcrTextLayer::endSelection() {
    anchor_ = -1;
}

void PinOcrTextLayer::clearSelection() noexcept {
    anchor_ = first_ = last_ = -1;
}

void PinOcrTextLayer::selectRange(int firstIdx, int lastIdx) noexcept {
    if (cells_.empty() || firstIdx < 0 || lastIdx < 0) {
        clearSelection();
        return;
    }
    const int maxIdx = static_cast<int>(cells_.size()) - 1;
    first_ = std::clamp(firstIdx, 0, maxIdx);
    last_ = std::clamp(lastIdx, 0, maxIdx);
    anchor_ = -1;
}

void PinOcrTextLayer::selectAll() noexcept {
    if (cells_.empty()) {
        clearSelection();
        return;
    }
    first_ = 0;
    last_ = static_cast<int>(cells_.size()) - 1;
    anchor_ = -1;
}

void PinOcrTextLayer::setHighlightIndices(std::vector<int> indices) {
    highlightIndices_ = std::move(indices);
}

std::vector<OcrReferenceBadge> PinOcrTextLayer::computeReferenceBadges(
    const QRectF& contentRect,
    const QRectF& visibleSourceRect,
    bool includeQr,
    bool includeLinks) const {
    std::vector<OcrReferenceBadge> out;
    if (contentRect.isEmpty() || visibleSourceRect.isEmpty()) return out;
    const double sx = contentRect.width() / visibleSourceRect.width();
    const double sy = contentRect.height() / visibleSourceRect.height();

    if (includeQr) {
        for (const auto& qr : qrCodes_) {
            const QRectF sb(qr.bounds.x, qr.bounds.y, qr.bounds.width, qr.bounds.height);
            if (!visibleSourceRect.intersects(sb)) continue;
            const double cx = contentRect.left() + (sb.center().x() - visibleSourceRect.left()) * sx;
            const double cy = contentRect.top() + (sb.center().y() - visibleSourceRect.top()) * sy;
            out.push_back({QString::fromStdString(qr.payload), sb, QRectF(cx - 11.0, cy - 11.0, 22.0, 22.0), true});
        }
    }
    if (includeLinks) {
        for (const auto& lnk : links_) {
            if (!visibleSourceRect.intersects(lnk.sourceBounds)) continue;
            const double cx = std::min(
                contentRect.right() - 10.0,
                contentRect.left() + (lnk.sourceBounds.right() - visibleSourceRect.left()) * sx + 8.0);
            const double cy = contentRect.top() + (lnk.sourceBounds.center().y() - visibleSourceRect.top()) * sy;
            out.push_back({lnk.url, lnk.sourceBounds, QRectF(cx - 9.0, cy - 11.0, 18.0, 22.0), false});
        }
    }
    return out;
}

std::optional<OcrReferenceBadge> PinOcrTextLayer::hitTestBadge(
    const QPointF& widgetLocal,
    const QRectF& contentRect,
    const QRectF& visibleSourceRect) const {
    for (const auto& b : computeReferenceBadges(contentRect, visibleSourceRect)) {
        if (b.widgetBadgeRect.contains(widgetLocal)) return b;
    }
    return std::nullopt;
}

void PinOcrTextLayer::paintOverlay(
    QPainter& painter,
    const QRectF& contentRect,
    const QRectF& visibleSourceRect,
    bool drawBadges) const {
    if (contentRect.isEmpty() || visibleSourceRect.isEmpty()) return;

    painter.save();
    painter.setClipRect(contentRect);
    painter.translate(contentRect.topLeft());
    painter.scale(contentRect.width() / visibleSourceRect.width(),
                  contentRect.height() / visibleSourceRect.height());
    painter.translate(-visibleSourceRect.topLeft());

    if (!highlightIndices_.empty()) {
        QPainterPath hlPath;
        for (int idx : highlightIndices_) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < cells_.size()) {
                hlPath.addRect(cells_[static_cast<std::size_t>(idx)].sourceBounds);
            }
        }
        painter.fillPath(hlPath, QColor(22, 119, 255, 56));
    }

    const auto [lo, hi] = normalizedSelectionRange();
    if (lo >= 0 && hi >= lo) {
        QPainterPath selPath;
        for (int i = lo; i <= hi; ++i) {
            selPath.addRect(cells_[static_cast<std::size_t>(i)].sourceBounds);
        }
        painter.fillPath(selPath, QColor(22, 119, 255, 86));
    }
    painter.restore();

    if (drawBadges) {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setFont(labelFont(8.5, true));
        painter.setPen(QPen(QColor(QStringLiteral("#2562ad")), 1.0));
        for (const auto& b : computeReferenceBadges(contentRect, visibleSourceRect)) {
            painter.setBrush(QColor(QStringLiteral("#edf6ff")));
            painter.drawRoundedRect(b.widgetBadgeRect, 4.0, 4.0);
            painter.drawText(b.widgetBadgeRect, Qt::AlignCenter,
                             b.isQrCode ? QStringLiteral("码") : QStringLiteral("↗"));
        }
        painter.restore();
    }
}

}  // namespace pixelpin::ui
