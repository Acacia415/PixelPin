#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPainterPath>

#include "pixelpin/contracts/i_annotation_engine.hpp"

class QPainter;

namespace pixelpin::core::annotations {

using namespace contracts;

inline QRectF box(PixelRect rect) { return {qreal(rect.x), qreal(rect.y), qreal(rect.width), qreal(rect.height)}; }
inline QPointF pixel(PixelPoint point) { return {point.x + 0.5, point.y + 0.5}; }
inline QColor color(RgbaColor value) { return {value.r, value.g, value.b, value.a}; }
inline qreal penWidth(const AnnotationPrimitive& item) { return std::clamp(item.style.strokeWidth, 1, 999); }

bool pathKind(AnnotationKind kind);
bool brushKind(AnnotationKind kind);
bool boxKind(AnnotationKind kind);
bool effectKind(AnnotationKind kind);
QPainterPath boxPath(const AnnotationPrimitive& item);
QPainterPath strokeOutline(const QPainterPath& path, qreal width);
std::pair<QPointF, QPointF> endpoints(const AnnotationPrimitive& item);
QPainterPath linePath(const AnnotationPrimitive& item);
QPainterPath arrowHead(const QPainterPath& path, qreal width);
QPainterPath serialLeader(const AnnotationPrimitive& item);
QRectF arrowCommentBounds(const AnnotationPrimitive& item);
QPainterPath brushPath(const AnnotationPrimitive& item);
QPainterPath effectPath(const AnnotationPrimitive& item);
QPainterPath lensAperture(const AnnotationPrimitive& item);
void drawConfiguredLens(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item);
std::optional<AnnotationLayer> renderLensOverlay(const AnnotationPrimitive& item, const ImageBuffer& sample, PixelRect viewport);
QImage prepareMosaicImage(const QImage& source, AnnotationKind kind, int32_t strength);
void drawConfiguredMosaic(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item, const QPainterPath& path);
std::optional<AnnotationLayer> renderMosaicOverlay(const AnnotationPrimitive& item, const ImageBuffer& filtered, PixelRect viewport);
void drawGeometry(QPainter& painter, const AnnotationPrimitive& item);
void drawBrush(QPainter& painter, const AnnotationPrimitive& item);
void drawEffect(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item);
bool drawSmartErase(QImage& canvas, const QImage& clean, const QPainterPath& mask, const QPainterPath& clip);
QImage gaussianBlur(QImage image, qreal sigma);
QFont annotationFont(const AnnotationPrimitive& item);
QRectF textBounds(const AnnotationPrimitive& item);
void drawText(QPainter& painter, const AnnotationPrimitive& item, const QRect& canvas);
HitTestResult hitPrimitive(const AnnotationPrimitive& item, PixelPoint point, int tolerance);
bool nearContinuation(const AnnotationPrimitive& item, PixelPoint point, int tolerance);
ImageBuffer render(std::span<const AnnotationPrimitive> items, const ImageBuffer& base);
std::optional<AnnotationLayer> renderOverlay(const AnnotationPrimitive& item, PixelRect viewport);

class History {
public:
    using Items = std::vector<AnnotationPrimitive>;

    void insert(Items& items, AnnotationPrimitive item);
    void replace(Items& items, std::size_t index, AnnotationPrimitive item);
    void erase(Items& items, std::size_t index);
    void eraseSerial(Items& items, std::size_t index);
    void replaceAll(Items& items, Items replacement);
    void clear(Items& items);
    bool discardLastInsertion(Items& items);
    bool canUndo() const noexcept { return cursor_ > 0; }
    bool canRedo() const noexcept { return cursor_ < changes_.size(); }
    bool undo(Items& items);
    bool redo(Items& items);

private:
    struct Edit {
        std::size_t index;
        Items before;
        Items after;
    };
    void commit(Items& items, Edit edit);
    static void apply(Items& items, std::size_t index, std::size_t eraseCount, const Items& inserted);
    std::vector<Edit> changes_;
    std::size_t cursor_ = 0;
};

}  // namespace pixelpin::core::annotations
