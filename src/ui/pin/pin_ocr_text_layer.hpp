#pragma once

#include <optional>
#include <vector>

#include <QChar>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>

#include "swooframe/contracts/i_ocr_engine.hpp"

class QPainter;

namespace swooframe::ui {

struct OcrCharacterCell {
    QChar ch;
    QRectF sourceBounds;
    int lineIndex = 0;
    bool lineEnd = false;
    int verticalColumn = -1;
    QPolygonF sourcePolygon;
    int unitFirst = -1;
    int unitLast = -1;
};

struct OcrReferenceBadge {
    QString payload;
    QRectF sourceBounds;
    QRectF widgetBadgeRect;
    bool isQrCode = false;
};

class PinOcrTextLayer final {
public:
    void clear();
    void setOcrResult(const contracts::OcrResult& result);
    void setVerticalOrder(int order);

    [[nodiscard]] bool empty() const noexcept { return cells_.empty() && qrCodes_.empty(); }
    [[nodiscard]] bool hasText() const noexcept { return !cells_.empty(); }
    [[nodiscard]] const contracts::OcrResult& rawResult() const noexcept { return result_; }
    [[nodiscard]] const std::vector<OcrCharacterCell>& cells() const noexcept { return cells_; }
    [[nodiscard]] const std::vector<contracts::QrCodeHit>& qrCodes() const noexcept { return qrCodes_; }

    [[nodiscard]] int characterAt(const QPointF& sourcePt, bool nearest = false) const noexcept;
    [[nodiscard]] bool hasSelection() const noexcept { return first_ >= 0 && last_ >= 0; }
    [[nodiscard]] bool isSelecting() const noexcept { return anchor_ >= 0; }
    [[nodiscard]] std::pair<int, int> normalizedSelectionRange() const noexcept;
    [[nodiscard]] std::vector<int> selectedIndices() const;
    [[nodiscard]] QString selectedText(bool mergeLinesWithSpace = false) const;
    [[nodiscard]] QString fullText(bool mergeParagraphs = false) const;

    bool beginSelection(const QPointF& sourcePt);
    bool updateSelection(const QPointF& sourcePt);
    void endSelection();
    void clearSelection() noexcept;
    void selectRange(int firstIdx, int lastIdx) noexcept;
    void selectAll() noexcept;

    void setHighlightIndices(std::vector<int> indices);
    [[nodiscard]] const std::vector<int>& highlightIndices() const noexcept { return highlightIndices_; }

    [[nodiscard]] std::vector<OcrReferenceBadge> computeReferenceBadges(
        const QRectF& contentRect,
        const QRectF& visibleSourceRect,
        bool includeQr = true,
        bool includeLinks = true) const;

    [[nodiscard]] std::optional<OcrReferenceBadge> hitTestBadge(
        const QPointF& widgetLocal,
        const QRectF& contentRect,
        const QRectF& visibleSourceRect) const;

    void paintOverlay(
        QPainter& painter,
        const QRectF& contentRect,
        const QRectF& visibleSourceRect,
        bool drawBadges = true) const;

private:
    struct LinkSpan {
        QString url;
        QRectF sourceBounds;
    };

    contracts::OcrResult result_{};
    std::vector<OcrCharacterCell> cells_;
    std::vector<contracts::QrCodeHit> qrCodes_;
    std::vector<LinkSpan> links_;
    std::vector<int> highlightIndices_;
    int verticalOrder_ = 0;
    int anchor_ = -1;
    int first_ = -1;
    int last_ = -1;
};

}  // namespace swooframe::ui
