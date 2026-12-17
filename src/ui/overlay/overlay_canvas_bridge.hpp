#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <QCursor>
#include <QImage>
#include <QObject>
#include <QPlainTextEdit>
#include <QPainterPath>
#include <QCache>
#include <QPointer>
#include <QString>
#include <QTransform>

#include "swooframe/contracts/annotation_types.hpp"
#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_annotation_engine.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "swooframe/fakes/fake_annotation_engine.hpp"
#include "ui/overlay/auto_mosaic_layer.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

class QKeyEvent;
class QPainter;
class QWidget;

namespace swooframe::ui {

class OverlayCanvasBridge final : public QObject {
    Q_OBJECT

public:
    explicit OverlayCanvasBridge(
        contracts::IAnnotationEngine* externalEngine = nullptr,
        const contracts::SettingsData& settings = {},
        QObject* parent = nullptr);
    ~OverlayCanvasBridge() override;

    [[nodiscard]] contracts::IAnnotationEngine& engine() noexcept { return *engine_; }
    [[nodiscard]] const contracts::IAnnotationEngine& engine() const noexcept { return *engine_; }
    void setExternalEngine(contracts::IAnnotationEngine* externalEngine);
    void adoptAnnotationDocument(std::unique_ptr<contracts::IAnnotationEngine> document);
    void bindMarkingServices(contracts::IOcrEngine* ocr, contracts::ISettingsStore* store);
    void ensureWatermark();
    void refreshAutoMosaic(const QImage& cleanImage, const contracts::PixelRect& selection);
    bool hoverAutoMosaic(contracts::PixelPoint point, contracts::PixelRect selection);
    bool adjustAutoMosaicStrength(int delta);
    [[nodiscard]] bool isAutoMosaicActive() const { return uiStyle_.automaticMosaic && activeSlot_ == QStringLiteral("mosaic"); }

    void setSettings(const contracts::SettingsData& settings);
    void setActiveToolSlot(const QString& slotOrEmpty);
    void dismissMarkTool();
    void restoreMarkToolbar(bool pin);
    [[nodiscard]] QCursor markToolCursor(double logicalScale) const;
    bool activateToolShortcut(std::string_view action);
    [[nodiscard]] const QString& activeToolSlot() const noexcept { return activeSlot_; }

    void setUiStyle(const ToolbarUiStyle& style);
    [[nodiscard]] const ToolbarUiStyle& uiStyle() const noexcept { return uiStyle_; }

    [[nodiscard]] bool isAnnotationDragging() const noexcept { return dragging_; }
    [[nodiscard]] bool editingMosaic() const;
    [[nodiscard]] bool hasInlineTextEditor() const noexcept { return !textEditor_.isNull(); }
    [[nodiscard]] QPlainTextEdit* inlineTextEditor() const noexcept { return textEditor_.data(); }
    [[nodiscard]] std::optional<uint64_t> focusedPrimitiveId() const noexcept { return focusedId_; }
    [[nodiscard]] bool canUndo() const noexcept { return engine_->canUndo(); }
    [[nodiscard]] bool canRedo() const noexcept { return engine_->canRedo(); }

    void setDesktopBounds(contracts::PixelRect bounds) noexcept { desktopBounds_ = bounds; }
    void setMosaicSceneProvider(std::function<contracts::ImageBuffer()> provider) {
        mosaicScene_ = std::move(provider);
        mosaicPreview_ = {};
    }
    void resetForSelection(const std::optional<contracts::PixelRect>& selection);
    void anchorDocumentToSelection(const contracts::PixelRect& selection) noexcept;

    bool beginPointerInteraction(
        contracts::PixelPoint worldPoint,
        const contracts::PixelRect& selection,
        bool altPressed,
        bool shiftPressed,
        QWidget* overlayHost = nullptr);

    void updatePointerInteraction(
        contracts::PixelPoint worldPoint,
        const contracts::PixelRect& selection,
        bool shiftPressed, bool altPressed = false);

    bool endPointerInteraction(
        contracts::PixelPoint worldPoint,
        const contracts::PixelRect& selection,
        bool shiftPressed, bool altPressed = false);

    bool handleRightClick(const contracts::PixelRect& selection);
    bool editAnnotationTextAt(contracts::PixelPoint world, const contracts::PixelRect& selection, QWidget* host);
    void hoverAnnotationControls(contracts::PixelPoint world, const contracts::PixelRect& selection);
    bool isCornerHandleAt(contracts::PixelPoint world, const contracts::PixelRect& selection, bool alt) const;
    const contracts::AnnotationPrimitive* movableMosaicAt(contracts::PixelPoint world, const contracts::PixelRect& selection) const;
    bool supportsElementMark() const;
    bool addElementMark(const contracts::PixelRect& bounds, const contracts::PixelRect& selection);
    bool resetArrowCurveAt(contracts::PixelPoint world, const contracts::PixelRect& selection);
    bool finishPolylineAt(contracts::PixelPoint world, const contracts::PixelRect& selection, bool shiftPressed = false);
    bool cancelPointerInteraction();
    bool prepareForDoubleClickCommit();
    bool commitInlineTextEditor(const contracts::PixelRect& selection);
    void cancelInlineTextEditor();
    void setPinTextEditorMapping(const QTransform& transform, const QRect& content);

    bool undo();
    bool redo();
    void clearAll();
    bool deleteFocusedPrimitive();
    bool adjustStyleByWheel(int delta);
    bool handleKeyPress(QKeyEvent* event, const std::optional<contracts::PixelRect>& selection);

    void paintAnnotations(
        QPainter& worldPainter,
        const contracts::PixelRect& selection,
        const QImage& cleanSelectionImage, std::optional<contracts::PixelRect> annotationBounds = {},
        const std::function<void(QPainter&)>& repaintBase = {}) const;
    void paintAnnotationGuides(QPainter& painter, const contracts::PixelRect& selection, double scale = 1.0) const;

    [[nodiscard]] contracts::ImageBuffer composeAnnotatedSelection(
        const contracts::ImageBuffer& cleanSelectionBuffer,
        const contracts::PixelRect& selection) const;

signals:
    void canvasChanged();
    void styleSyncedFromFocus(const ToolbarUiStyle& style);

private:
    [[nodiscard]] contracts::PixelPoint documentOrigin(const contracts::PixelRect& selection) const noexcept;
    [[nodiscard]] contracts::PixelRect selectionInDocument(const contracts::PixelRect& selection) const noexcept;
    [[nodiscard]] contracts::ImageBuffer rasterizeSelectionItems(
        const contracts::ImageBuffer& base, std::span<const contracts::AnnotationPrimitive> items,
        const contracts::PixelRect& selection, contracts::ImageBuffer* draftGrid = nullptr) const;
    [[nodiscard]] contracts::PixelPoint toCanvasPoint(
        contracts::PixelPoint worldPoint, const contracts::PixelRect& selection) const noexcept;
    [[nodiscard]] std::optional<uint64_t> probeStrokeOrEdgeContinuation(
        contracts::PixelPoint canvasPt,
        contracts::AnnotationKind kind,
        const contracts::PixelRect& selection) const;
    static contracts::PixelRect boundsOfPoints(std::span<const contracts::PixelPoint> points) noexcept;
    bool usesMosaicBrush() const;
    int mosaicBrushWidth() const;
    int eraserRadius() const;
    std::span<const contracts::AnnotationPrimitive> visibleAnnotations() const;
    contracts::PixelRect localAnnotationBounds(const contracts::PixelRect& selection) const noexcept;
    contracts::PixelPoint snapAnnotationEnd(contracts::PixelPoint start, contracts::PixelPoint end,
                                            const contracts::PixelRect& selection, bool shiftPressed) const noexcept;
    [[nodiscard]] contracts::AnnotationPrimitive buildDraftPrimitive(contracts::PixelPoint currentCanvasPt,
        const contracts::PixelRect& selection, bool shiftPressed, bool altPressed) const;
    bool syncWatermarkDocument(bool ensure);
    void paintDocumentWatermark(QPainter& painter, const contracts::PixelRect& selection) const;
    bool paintBackdropEffectPreview(QPainter& painter, const contracts::AnnotationPrimitive& item,
                          const contracts::PixelRect& selection, const contracts::PixelRect& viewport, const QImage& clean) const;
    bool paintVectorPreview(QPainter& painter, const contracts::AnnotationPrimitive& item,
                            contracts::PixelPoint origin, const contracts::PixelRect& viewport) const;
    bool paintMosaicPreview(QPainter& painter, const contracts::PixelRect& selection, const QImage& clean) const;
    void openInlineTextEditor(contracts::PixelPoint canvasPt, const contracts::PixelRect& selection,
                              QWidget* overlayHost, std::optional<uint64_t> editing = {});
    void updateInlineTextAppearance();
    bool canEditAnnotation(const contracts::AnnotationPrimitive& item) const;
    void paintArrowCurveHandle(QPainter& painter, contracts::PixelPoint origin) const;
    void paintGeometryCornerHandles(QPainter& painter, contracts::PixelPoint origin, double scale) const;
    const contracts::AnnotationPrimitive* focusedRectangle() const;
    bool beginEraserRectangleEdit(contracts::PixelPoint point, bool alt);
    void updateEraserRectangleEdit(contracts::PixelPoint point, const contracts::PixelRect& selection);
    void updateMosaicEdit(contracts::PixelPoint point, const contracts::PixelRect& selection);
    void paintEraserGuides(QPainter& painter, contracts::PixelPoint origin) const;
    void rememberEraserRadius(int radius);
    void beginPrimitiveDrag(const contracts::AnnotationPrimitive& primitive, contracts::HandleRole handle,
                            contracts::PixelPoint point);
    void selectMarkTool(const QString& slot, bool persist);
    void syncMarkStrokeColor();
    void saveMarkStyle(const ToolbarUiStyle& before, const ToolbarUiStyle& after);
    void saveMarkTool();
    bool pinMarkup_ = false;
    std::unique_ptr<contracts::IAnnotationEngine> ownedEngine_;
    contracts::IAnnotationEngine* engine_ = nullptr;
    contracts::SettingsData settings_{};
    contracts::PixelRect desktopBounds_;
    std::optional<contracts::PixelPoint> documentOrigin_;
    QString activeSlot_;
    ToolbarUiStyle uiStyle_{};
    AutoMosaicLayer autoMosaic_;
    contracts::ISettingsStore* markingStore_ = nullptr;
    mutable std::optional<contracts::AnnotationPrimitive> cachedWatermark_;
    mutable WatermarkStamp watermarkStamp_;
    struct VectorPreview {
        contracts::AnnotationPrimitive item;
        contracts::PixelRect viewport;
        contracts::AnnotationLayer layer;
    };
    mutable QCache<uint64_t, VectorPreview> vectorPreviews_{24 * 1024 * 1024};
    struct LensSample {
        uint64_t beforeId;
        std::vector<contracts::AnnotationPrimitive> prior;
        contracts::ImageBuffer pixels;
    };
    struct MosaicPreview {
        qint64 sourceKey = 0;
        contracts::PixelRect selection, scene;
        contracts::PixelPoint origin;
        std::optional<uint64_t> focus;
        std::vector<contracts::AnnotationPrimitive> items;
        contracts::ImageBuffer pixels;
        int draftStrength = 0;
        contracts::ImageBuffer draftGrid;
    };
    mutable qint64 previewCleanKey_ = 0;
    mutable contracts::ImageBuffer previewClean_;
    mutable std::vector<LensSample> lensSamples_;
    mutable MosaicPreview mosaicPreview_;
    std::function<contracts::ImageBuffer()> mosaicScene_;
    bool dragging_ = false;
    bool secondaryEditing_ = false;
    bool continuingExistingStroke_ = false;
    struct EraserStroke {
        std::vector<contracts::AnnotationPrimitive> initial, working;
    };
    std::optional<EraserStroke> eraserStroke_;
    int32_t takeSerialNumber();
    int pencilWidth() const noexcept;
    void addStrokePoint(contracts::PixelPoint point, const contracts::PixelRect& selection, bool shift);
    bool strokeUsesLine(bool shift) const noexcept;
    std::optional<std::size_t> strokeLinePrefix_;
    std::optional<contracts::PixelPoint> pinStrokeEnd_;
    std::vector<contracts::PixelPoint> strokePoints() const;
    std::optional<uint64_t> lastSingleTapPrimitiveId_;
    contracts::PixelPoint lastSingleTapCanvasPt_{0, 0};
    contracts::PixelPoint startCanvasPt_{0, 0};
    std::vector<contracts::PixelPoint> draftPoints_;
    std::optional<contracts::AnnotationPrimitive> draftPreview_;
    struct MosaicEditState { std::optional<uint64_t> focus; ToolbarUiStyle style; };
    MosaicEditState beforeMosaicEdit_;
    std::optional<uint64_t> focusedId_;
    std::optional<contracts::PixelPoint> annotationHover_;
    std::optional<uint64_t> activeEditId_;
    contracts::HandleRole activeEditHandle_ = contracts::HandleRole::None;
    contracts::AnnotationPrimitive editOriginalPrimitive_{};
    QPointer<QPlainTextEdit> textEditor_;
    std::optional<uint64_t> editingTextId_;
    QTransform pinTextEditorTransform_;
    QRect pinTextEditorContent_;
    double textEditorScale_ = 1.0;
    int textAvailableWidth_ = 0;
    contracts::PixelPoint textCanvasAnchor_{0, 0};
};
}  // namespace swooframe::ui
