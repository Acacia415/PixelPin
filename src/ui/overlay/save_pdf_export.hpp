#pragma once

#include <functional>
#include <optional>

#include <QImage>
#include <QPageLayout>
#include <QRect>

namespace swooframe::ui {

enum class SavePdfPaper { A4, A3, Original };
enum class SavePdfMargins { Normal, None, Narrow, Moderate, Wide };

struct SavePdfOptions {
    SavePdfPaper paper = SavePdfPaper::A4;
    QPageLayout::Orientation orientation = QPageLayout::Portrait;
    SavePdfMargins margins = SavePdfMargins::Normal;
    bool paginated = false;

    bool operator==(const SavePdfOptions&) const = default;
};

struct SavePdfPlan {
    QPageLayout layout;
    QRect content;
    QSize pageSize;
    QSize sourceSize;
    int sliceHeight = 0;
    int pageCount = 0;
    qreal scale = 0;
    bool canPaginate = false;

    [[nodiscard]] QRect slice(int index) const;
    [[nodiscard]] QRectF target(int index, bool wholePage) const;
};

std::optional<SavePdfPlan> planSavePdf(const QImage& image, const SavePdfOptions& options);
QImage renderSavePdfPreview(const QImage& image, const SavePdfPlan& plan, int index = 0);
QByteArray encodeSavePdf(const QImage& image, const SavePdfPlan& plan, const std::function<bool()>& cancelled);

}  // namespace swooframe::ui
