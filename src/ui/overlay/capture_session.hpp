#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QPainterPath>
#include <QPointer>
#include <QString>
#include <QTimer>
#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_capture_backend.hpp"
#include "swooframe/contracts/i_element_detector.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/overlay/capture_qr_layer.hpp"
#include "ui/overlay/magnifier_hud.hpp"
#include "ui/overlay/overlay_canvas_bridge.hpp"
#include "ui/overlay/overlay_save_dialog.hpp"
#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/overlay/selection_info_bar.hpp"
#include "ui/overlay/selection_rect_controller.hpp"
#include "ui/toolbar/toolbar_customizer_dialog.hpp"

class QKeyEvent;
namespace swooframe::contracts { class IPinArchiveStore; }
namespace swooframe::ui {
class OverlayScreenWidget;
class CaptureSession final : public QObject {
    Q_OBJECT
public:
    explicit CaptureSession(contracts::ICaptureBackend& captureBackend, const contracts::SettingsData& settings = {},
                            contracts::IElementDetector* elementDetector = nullptr,
                            std::optional<contracts::PixelRect> lastSelection = std::nullopt, QObject* parent = nullptr);
    ~CaptureSession() override;
    void bindServices(contracts::IAnnotationEngine* annotationEngine, contracts::ISettingsStore* settingsStore = nullptr,
                      std::shared_ptr<const contracts::IImageCodec> imageCodec = {}, contracts::ITranslatorService* translatorService = nullptr,
                      contracts::IOcrEngine* ocrEngine = nullptr);
    void bindArchiveStore(contracts::IPinArchiveStore* store);
    void recordCaptureHistory(contracts::PixelRect selection) const;
    [[nodiscard]] bool hasCaptureAreaHistory() const noexcept;
    bool startInPlaceTranslation();
    bool start();
    void showOverlays();
    [[nodiscard]] auto* shortcutStore() const noexcept { return settingsStore_; }
    bool handlePolygonKey(int key);
    void cancel();
    bool commit(const QString& action = QStringLiteral("copy"));
    bool completeSelection(const QString& action);
    [[nodiscard]] bool isActive() const noexcept { return active_; }
    [[nodiscard]] bool isDragging() const noexcept { return dragging_; }
    [[nodiscard]] bool isModalOpen() const noexcept {
        return closeConfirmDialog_ || coordinateEditor_ || customizerDialog_ || saveDialog_;
    }
    [[nodiscard]] bool toolbarHidden() const noexcept { return toolbarHidden_ || !customizerDialog_.isNull(); }
    void setInitialCaptureMask(bool visible) noexcept { showCaptureMask_ = visible; }
    [[nodiscard]] bool showCaptureMask() const noexcept { return showCaptureMask_; }
    [[nodiscard]] bool showAuxiliary() const noexcept { return showAuxiliary_; }
    [[nodiscard]] const contracts::SettingsData& settings() const noexcept { return settings_; }
    [[nodiscard]] const contracts::CaptureSnapshot& snapshot() const noexcept { return snapshot_; }
    [[nodiscard]] contracts::PixelRect virtualBounds() const noexcept { return snapshot_.virtualBounds; }
    [[nodiscard]] contracts::PixelPoint cursorPosition() const noexcept { return cursor_; }
    [[nodiscard]] std::optional<contracts::PixelRect> selection() const noexcept { return selection_; }
    [[nodiscard]] std::optional<contracts::PixelRect> displaySelection() const;
    [[nodiscard]] QRectF displaySelectionFrame() const;
    [[nodiscard]] double selectionFrameDpr(const QRectF& frame, double fallback) const noexcept;
    [[nodiscard]] std::optional<double> lockedAspectRatio() const noexcept { return lockedAspectRatio_; }
    [[nodiscard]] OverlayCanvasBridge& canvasBridge() noexcept { return canvasBridge_; }
    [[nodiscard]] const OverlayCanvasBridge& canvasBridge() const noexcept { return canvasBridge_; }
    [[nodiscard]] CaptureQrLayer& qrLayer() noexcept { return qrLayer_; }
    [[nodiscard]] OverlayTranslateLayer& translateLayer() noexcept { return translateLayer_; }
    [[nodiscard]] const OverlayTranslateLayer& translateLayer() const noexcept { return translateLayer_; }
    [[nodiscard]] const QImage& cleanSelectionImage() const;
    [[nodiscard]] const QImage& annotationBaseImage() const;
    [[nodiscard]] contracts::ImageBuffer currentAnnotatedSelectionImage() const;
    [[nodiscard]] const MeasurementOptions& measurementOptions() const noexcept { return measurementOptions_; }
    [[nodiscard]] const MagnifierOptions& magnifierOptions() const noexcept { return magnifierOptions_; }
    [[nodiscard]] const std::vector<std::unique_ptr<OverlayScreenWidget>>& screenWindows() const noexcept { return windows_; }
    bool setPolygonMode(bool enabled);
    [[nodiscard]] bool isDrawingPolygon() const noexcept { return polygonMode_ && !selection_; }
    void addPolygonVertex(contracts::PixelPoint point);
    bool finishPolygon();
    [[nodiscard]] QPainterPath polygonPath() const;
    void paintPolygonDraft(QPainter& painter, const QColor& color) const;
    void setSelection(const std::optional<contracts::PixelRect>& rect);
    void setMeasurementOptions(const MeasurementOptions& options);
    void setShowAuxiliary(bool visible);
    bool toggleAuxiliary();
    void syncKeyboardModifiers(Qt::KeyboardModifiers modifiers);
    void setSpaceDown(bool pressed);
    [[nodiscard]] bool isAltDown() const noexcept { return altDown_; }
    [[nodiscard]] bool isShiftDown() const noexcept { return shiftDown_; }
    void moveCursor(contracts::PixelPoint point);
    [[nodiscard]] SelectionHandle selectionHandleAt(contracts::PixelPoint point) const noexcept;
    [[nodiscard]] bool waitsForExternalDragRelease() const noexcept { return externalDragRelease_; }
    void beginDrag(contracts::PixelPoint point, bool manual = false, bool externalRelease = false);
    void updateDrag(contracts::PixelPoint point);
    void endDrag(contracts::PixelPoint point);
    bool nudgeSelection(int32_t dx, int32_t dy, SelectionNudgeMode mode);
    bool handleWheel(contracts::PixelPoint point, int delta);
    void handleRightClick(contracts::PixelPoint point);
    void triggerConfiguredClickAction(contracts::PixelPoint point, int actionCode);
    [[nodiscard]] OverlayScreenWidget* informationOwner(const contracts::PixelRect& rect) const;
    [[nodiscard]] OverlayScreenWidget* toolbarOwner(const contracts::PixelRect& rect) const;
    [[nodiscard]] std::optional<QPoint> manualToolbarPosition(const OverlayScreenWidget* win) const noexcept;
    void setManualToolbarPosition(OverlayScreenWidget* owner, const QPoint& localPos);
    void resetToolbarPosition();
    void dispatchToolbarAction(const QString& action, OverlayScreenWidget* owner = nullptr);
    [[nodiscard]] QString informationText(const contracts::PixelRect& rect) const;
    SelectionCoordinateDialog* openCoordinateEditor(OverlayScreenWidget* owner = nullptr);
    ToolbarCustomizerDialog* openToolbarCustomizer(OverlayScreenWidget* owner = nullptr, const QString& focusedAction = {});
    OverlaySaveDialog* openSaveDialog(OverlayScreenWidget* owner = nullptr);
    void setSaveFilenameContext(const SaveFilenameContext& context) { saveFilenameContext_ = context; }
    [[nodiscard]] OverlaySaveDialog* activeSaveDialog() const noexcept { return saveDialog_.data(); }
    [[nodiscard]] MagnifierCoordinateInfo magnifierCoordinates() const noexcept;
    [[nodiscard]] QString magnifierColorText(std::optional<QColor> colorOverride = std::nullopt) const;
    [[nodiscard]] QColor samplePhysicalColor(contracts::PixelPoint point) const;
    bool switchMagnifierColorFormat();
    bool switchMagnifierCoordinateMode();
    bool copyMagnifierColorToClipboard();
    bool handleKeyPress(QKeyEvent* event);
    bool handleKeyRelease(QKeyEvent* event);
signals:
    void saveDialogOpened(QWidget* dialog);
    void automaticSaveRequested(const contracts::ImageBuffer& image, int actionFlags);
    void completed(const contracts::PixelRect& selection, const contracts::ImageBuffer& image, const QString& action);
    void cancelled();
    void failed(const QString& reason);
    void selectionChanged(const std::optional<contracts::PixelRect>& selection);
    void measurementOptionsChanged(const MeasurementOptions& options);
    void magnifierOptionsChanged(const MagnifierOptions& options);
    void colorCopied(const QString& formattedColor);
    void qrCodeCopied(const QString& payload);
    void functionButtonsChanged(const QString& serialized);
    void confirmCloseChanged(bool saved);
    void imageSaved(const QString& filePath);
private:
    [[nodiscard]] std::optional<double> effectiveAspectRatio() const noexcept;
    [[nodiscard]] const contracts::ScreenFrame* cursorScreenFrame() const noexcept;
    [[nodiscard]] contracts::PixelPoint initialCursorPoint() const noexcept;
    void probeHoverElement(contracts::PixelPoint point);
    void pollHoverElement();
    void updateHoverFrame();
    bool confirmHoverSelection();
    void syncAllToolbars();
    void refreshAllOverlays(bool syncMagnifiers = true, bool repositionToolbar = true);
    void disposeSession();
    void requestCloseByKey();
    [[nodiscard]] contracts::ImageBuffer applyPolygonMask(contracts::ImageBuffer image) const;
    void ensureAutomaticWatermark();
    bool stepHistoryArea(int direction);
    bool stepHistoryImage(int direction);
    void applyHistorySelection(const contracts::PixelRect& target);
    void loadCaptureHistory();
    contracts::CaptureSnapshot grabFrames();
    void refreshFrames(quint32 nativeKey);
    void toggleCapturedCursor();
    void rememberCursor();
    struct CaptureHistory;
    std::unique_ptr<CaptureHistory> history_;
    contracts::ICaptureBackend& captureBackend_;
    contracts::SettingsData settings_;
    contracts::IElementDetector* detector_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    std::shared_ptr<const contracts::IImageCodec> imageCodec_;
    contracts::CaptureSnapshot snapshot_;
    QImage cursorIcon_, cursorUnderlay_;
    QPoint cursorOrigin_;
    bool altTapArmed_ = false;
    std::vector<contracts::DisplayGeometry> displayList_;
    std::vector<std::unique_ptr<OverlayScreenWidget>> windows_;
    OverlayCanvasBridge canvasBridge_;
    OverlayTranslateLayer translateLayer_;
    CaptureQrLayer qrLayer_;
    mutable QImage cachedCleanSelection_;
    mutable QImage translatedBase_;
    mutable std::optional<contracts::PixelRect> cachedCleanRect_;
    MeasurementOptions measurementOptions_;
    MagnifierOptions magnifierOptions_;
    HoverTransitionController hoverTransition_;
    QTimer hoverProbeTimer_;
    QElapsedTimer hoverProbeStarted_;
    QPointer<SelectionCoordinateDialog> coordinateEditor_;
    QPointer<ToolbarCustomizerDialog> customizerDialog_;
    QPointer<OverlaySaveDialog> saveDialog_;
    QPointer<QDialog> closeConfirmDialog_;
    QElapsedTimer closeConfirmCooldown_;
    SaveFilenameContext saveFilenameContext_;
    OverlayScreenWidget* manualToolbarOwner_ = nullptr;
    std::optional<QPoint> manualToolbarPos_;
    contracts::PixelPoint toolbarAnchorPoint_;
    contracts::PixelPoint cursor_{0, 0}, dragStart_{0, 0}, lastDragPoint_{0, 0};
    std::optional<contracts::PixelRect> selection_, originalSelection_, lastSelection_, hoverRawRect_, clickCandidate_;
    contracts::ElementHitStack hoverStack_;
    std::optional<double> lockedAspectRatio_;
    std::vector<QPointF> polygonVertices_;
    QPainterPath polygonClip_;
    bool pendingAutomaticWatermark_ = false;
    bool polygonMode_ = false;
    SelectionHandle dragHandle_ = SelectionHandle::None;
    bool active_ = false, dragging_ = false, hoverClickPending_ = false, externalDragRelease_ = false;
    bool showCaptureMask_ = true, showAuxiliary_ = false, toolbarHidden_ = false;
    bool shiftDown_ = false, altDown_ = false, spaceDown_ = false, spacePanned_ = false, shiftTapArmed_ = false;
};
}  // namespace swooframe::ui

Q_DECLARE_METATYPE(swooframe::contracts::PixelRect)
Q_DECLARE_METATYPE(swooframe::contracts::ImageBuffer)
