#pragma once

#include <QImage>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QWidget>

#include "swooframe/contracts/i_annotation_engine.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/overlay/overlay_canvas_bridge.hpp"

class QKeyEvent;
class QPainter;

namespace swooframe::ui {

class CaptureMainToolbar;
class PinWindow;

class PinMarkupFloatingBar final : public QWidget {
    Q_OBJECT

public:
    explicit PinMarkupFloatingBar(const contracts::SettingsData& settings, QWidget* parent = nullptr);

    [[nodiscard]] CaptureMainToolbar* toolbar() const noexcept { return toolbar_; }

private:
    CaptureMainToolbar* toolbar_ = nullptr;
};

class PinMarkupBridge final : public QObject {
    Q_OBJECT

public:
    explicit PinMarkupBridge(
        PinWindow* ownerPin,
        const contracts::SettingsData& settings = {},
        contracts::IAnnotationEngine* externalEngine = nullptr);
    ~PinMarkupBridge() override;

    void setAnnotationEngine(contracts::IAnnotationEngine* externalEngine);
    void applySettings(const contracts::SettingsData& settings);
    [[nodiscard]] OverlayCanvasBridge& canvas() noexcept { return canvas_; }
    [[nodiscard]] const OverlayCanvasBridge& canvas() const noexcept { return canvas_; }

    void setToolbarVisible(bool visible);
    [[nodiscard]] bool isToolbarVisible() const noexcept { return toolbarOpen_; }
    void syncToolbarPlacement();

    void setAnnotationsHidden(bool hidden);
    [[nodiscard]] bool annotationsHidden() const noexcept { return hideAnnotations_; }

    [[nodiscard]] bool hasActiveTool() const noexcept { return !canvas_.activeToolSlot().isEmpty(); }
    [[nodiscard]] bool isDrawing() const noexcept { return canvas_.isAnnotationDragging(); }

    bool beginPointerAtSource(const QPointF& sourcePt, const QSize& sourceSize, bool altDown, bool shiftDown);
    void updatePointerAtSource(const QPointF& sourcePt, const QSize& sourceSize, bool shiftDown);
    bool endPointerAtSource(const QPointF& sourcePt, const QSize& sourceSize, bool shiftDown);
    bool handleRightClick(const QSize& sourceSize);
    bool editTextAtSource(const QPointF& sourcePt, const QSize& sourceSize);
    bool handleWheel(int delta);
    bool handleKeyPress(QKeyEvent* event, const QSize& sourceSize);

    void paintMarkup(
        QPainter& painter,
        const QRectF& contentRect,
        const QRectF& visibleSourceRect,
        const QImage& transformedCleanImage) const;

    [[nodiscard]] QImage composeAnnotatedImage(const QImage& transformedCleanImage) const;

signals:
    void markupChanged();

private:
    void ensureToolbarCreated();
    void destroyToolbar();
    void updateTextEditorMapping();

    PinWindow* pin_ = nullptr;
    contracts::SettingsData settings_{};
    OverlayCanvasBridge canvas_;
    QPointer<PinMarkupFloatingBar> floatingBar_;
    bool toolbarOpen_ = false;
    bool hideAnnotations_ = false;
};

}  // namespace swooframe::ui
