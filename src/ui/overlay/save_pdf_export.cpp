#include "save_pdf_export.hpp"

#include <algorithm>
#include <cmath>

#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>

namespace swooframe::ui {
namespace {

constexpr int pdfResolution = 300;

QMarginsF pageMargins(SavePdfMargins mode) {
    switch (mode) {
    case SavePdfMargins::None: return {};
    case SavePdfMargins::Narrow: return {12.7, 12.7, 12.7, 12.7};
    case SavePdfMargins::Moderate: return {19.1, 25.4, 19.1, 25.4};
    case SavePdfMargins::Wide: return {50.8, 25.4, 50.8, 25.4};
    case SavePdfMargins::Normal: return {31.8, 25.4, 31.8, 25.4};
    }
    return {};
}

}  // namespace

std::optional<SavePdfPlan> planSavePdf(const QImage& image, const SavePdfOptions& options) {
    if (image.isNull()) return {};
    const bool original = options.paper == SavePdfPaper::Original;
    QPageSize size(options.paper == SavePdfPaper::A3 ? QPageSize::A3 : QPageSize::A4);
    if (original) {
        const qreal dpiX = image.dotsPerMeterX() > 0 ? image.dotsPerMeterX() * 0.0254 : 96.0;
        const qreal dpiY = image.dotsPerMeterY() > 0 ? image.dotsPerMeterY() * 0.0254 : 96.0;
        size = QPageSize(QSizeF(image.width() / dpiX * 25.4, image.height() / dpiY * 25.4),
                         QPageSize::Millimeter);
    }
    SavePdfPlan plan;
    plan.layout.setPageSize(size);
    plan.layout.setUnits(QPageLayout::Millimeter);
    plan.layout.setOrientation(original ? QPageLayout::Portrait : options.orientation);
    if (!size.isValid() || !plan.layout.setMargins(pageMargins(original ? SavePdfMargins::None : options.margins)))
        return {};
    plan.content = plan.layout.paintRectPixels(pdfResolution);
    plan.pageSize = plan.layout.fullRectPixels(pdfResolution).size();
    if (plan.content.isEmpty() || plan.pageSize.isEmpty()) return {};
    plan.sourceSize = image.size();
    const auto paperRatio = plan.content.width() / static_cast<qreal>(plan.content.height());
    const auto imageRatio = image.width() / static_cast<qreal>(image.height());
    plan.canPaginate = !original && imageRatio < paperRatio - 0.0001;
    plan.sliceHeight = plan.canPaginate && options.paginated ? std::max(1, qRound(image.width() / paperRatio))
                                                            : image.height();
    plan.pageCount = 1 + (image.height() - 1) / plan.sliceHeight;
    plan.scale = std::min(plan.content.width() / static_cast<qreal>(image.width()),
                          plan.content.height() / static_cast<qreal>(std::min(plan.sliceHeight, image.height())));
    return plan;
}

QRect SavePdfPlan::slice(int index) const {
    const int y = index * sliceHeight;
    return {0, y, sourceSize.width(), std::min(sliceHeight, sourceSize.height() - y)};
}

QRectF SavePdfPlan::target(int index, bool wholePage) const {
    const QSizeF scaled = QSizeF(slice(index).size()) * scale;
    const qreal x = (content.width() - scaled.width()) * 0.5;
    const qreal y = pageCount == 1 ? (content.height() - scaled.height()) * 0.5 : 0.0;
    QRectF area(x, y, scaled.width(), scaled.height());
    if (wholePage) area.translate(content.topLeft());
    return area;
}

QImage renderSavePdfPreview(const QImage& image, const SavePdfPlan& plan, int index) {
    if (index < 0 || index >= plan.pageCount) return {};
    const int width = plan.pageSize.width();
    const int height = plan.pageSize.height();
    const qreal factor = std::min({1.0, std::max(1.0 / plan.scale, 1440.0 / std::max(width, height)),
                                  std::sqrt(8388608.0 / (static_cast<qreal>(width) * height))});
    const QSize size(std::max(1, static_cast<int>(width * factor)), std::max(1, static_cast<int>(height * factor)));
    QImage preview(size, QImage::Format_RGB32);
    if (preview.isNull()) return {};
    preview.fill(Qt::white);
    QPainter painter(&preview);
    painter.scale(factor, factor);
    painter.setClipRect(plan.content);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(plan.target(index, true), image, plan.slice(index));
    return preview;
}

QByteArray encodeSavePdf(const QImage& image, const SavePdfPlan& plan, const std::function<bool()>& cancelled) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) return {};
    QPdfWriter writer(&buffer);
    writer.setResolution(pdfResolution);
    writer.setCreator(QStringLiteral("Swooframe"));
    if (!writer.setPageLayout(plan.layout)) return {};
    QPainter painter;
    if (!painter.begin(&writer)) return {};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int page = 0; page < plan.pageCount; ++page) {
        if (cancelled() || (page > 0 && !writer.newPage())) return {};
        painter.drawImage(plan.target(page, false), image, plan.slice(page));
    }
    if (!painter.end()) return {};
    return bytes;
}

}  // namespace swooframe::ui
