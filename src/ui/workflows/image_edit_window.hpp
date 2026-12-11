#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <QColor>
#include <QImage>
#include <QMargins>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include "common/save_filename_template.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/image_buffer.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QCheckBox;
class QLabel;
class QPrinter;
class QPushButton;
class QScrollArea;
class QSpinBox;

namespace pixelpin::ui {

enum class StripDeleteMode : uint8_t {
    Horizontal = 1,
    Vertical = 2
};

[[nodiscard]] QImage applyImageStripDelete(
    const QImage& source,
    const QRectF& selectionInImage,
    StripDeleteMode mode);

[[nodiscard]] QImage applyImageResize(
    const QImage& source,
    int targetWidth,
    int targetHeight,
    bool smooth = true);

[[nodiscard]] QImage applyImagePadding(
    const QImage& source,
    const QMargins& margins,
    const QColor& fillColor = Qt::white);

class StripEditCanvas final : public QWidget {
    Q_OBJECT

public:
    explicit StripEditCanvas(const QImage& image, QWidget* parent = nullptr);

    void setImage(const QImage& image);
    [[nodiscard]] const QImage& image() const noexcept { return image_; }

    void setZoom(double zoom);
    [[nodiscard]] double zoom() const noexcept { return zoom_; }

    void setStripMode(StripDeleteMode mode);
    [[nodiscard]] StripDeleteMode stripMode() const noexcept { return mode_; }

    void setSelectionBand(int startCoord, int endCoord);
    void clearSelection();
    [[nodiscard]] std::optional<QRectF> selectionImageRect() const noexcept { return selectionImgRect_; }
    [[nodiscard]] QRectF imageTargetRect() const noexcept;
    [[nodiscard]] QPushButton* cropButton() const noexcept { return cropButton_; }

    bool triggerStripCrop();

signals:
    void stripCropRequested(const QRectF& bandInImage, StripDeleteMode mode);
    void selectionChanged();
    void zoomStepRequested(int wheelDelta);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    [[nodiscard]] QPointF mapWidgetToImage(const QPointF& localPos) const noexcept;
    void syncCanvasDimensions();
    void repositionCropButton();

    QImage image_;
    double zoom_ = 1.0;
    StripDeleteMode mode_ = StripDeleteMode::Horizontal;
    bool dragging_ = false;
    QPointF dragStartImg_;
    std::optional<QRectF> selectionImgRect_;
    QPushButton* cropButton_ = nullptr;
};

class ImageEditWindow final : public GlassDialog {
    Q_OBJECT

public:
    explicit ImageEditWindow(
        const contracts::ImageBuffer& initialBuffer,
        const contracts::SettingsData& settings = {},
        contracts::ISettingsStore* settingsStore = nullptr,
        QWidget* parent = nullptr, std::shared_ptr<const contracts::IImageCodec> imageCodec = {});

    void setSaveFilenameContext(const SaveFilenameContext& context) { saveFilenameContext_ = context; }
    [[nodiscard]] const QImage& currentImage() const noexcept { return canvas_->image(); }
    [[nodiscard]] contracts::ImageBuffer currentImageBuffer() const;
    [[nodiscard]] StripEditCanvas* canvas() const noexcept { return canvas_; }

    void setStripMode(StripDeleteMode mode);
    bool applyStripBandDelete(int startCoord, int endCoord);
    bool resizeCanvasImage(int targetWidth, int targetHeight, bool smooth = true);
    bool expandCanvasPadding(const QMargins& margins, const QColor& fillColor = Qt::white);
    bool rotate90(bool clockwise = true);
    bool flipImage(bool horizontal);

    bool undo();
    bool redo();
    bool resetToOriginal();
    [[nodiscard]] bool canUndo() const noexcept { return historyIndex_ > 0; }
    [[nodiscard]] bool canRedo() const noexcept { return historyIndex_ + 1 < history_.size(); }
    [[nodiscard]] std::size_t historyDepth() const noexcept { return history_.size(); }

    bool renderToPrinter(QPrinter* printer) const;
    bool openInteractivePrintDialog();
    bool copyAndClose();

    [[nodiscard]] QSpinBox* resizeWidthSpin() const noexcept { return widthSpin_; }
    [[nodiscard]] QSpinBox* resizeHeightSpin() const noexcept { return heightSpin_; }
    [[nodiscard]] QCheckBox* lockAspectCheck() const noexcept { return lockAspectCheck_; }
    [[nodiscard]] QSpinBox* padMarginSpin() const noexcept { return padSpin_; }
    [[nodiscard]] QLabel* statusLabel() const noexcept { return statusLabel_; }
    [[nodiscard]] QPushButton* undoButton() const noexcept { return undoButton_; }
    [[nodiscard]] QPushButton* redoButton() const noexcept { return redoButton_; }

signals:
    void imageModified(const QSize& newSize);
    void actionCommitted(const contracts::ImageBuffer& editedImage, const QString& action);
    void imagePrinted();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void commitEditedImage(const QImage& nextImage);
    void openSaveDialog();
    void syncUiFromHistory();

    contracts::SettingsData settings_{};
    contracts::ISettingsStore* settingsStore_ = nullptr;
    std::shared_ptr<const contracts::IImageCodec> imageCodec_;
    SaveFilenameContext saveFilenameContext_;
    std::vector<QImage> history_;
    std::size_t historyIndex_ = 0;
    QColor padColor_ = Qt::white;
    bool syncingSpin_ = false;

    QScrollArea* scrollArea_ = nullptr;
    StripEditCanvas* canvas_ = nullptr;
    QPushButton* hStripBtn_ = nullptr;
    QPushButton* vStripBtn_ = nullptr;
    QPushButton* undoButton_ = nullptr;
    QPushButton* redoButton_ = nullptr;
    QPushButton* resetButton_ = nullptr;
    QSpinBox* widthSpin_ = nullptr;
    QSpinBox* heightSpin_ = nullptr;
    QCheckBox* lockAspectCheck_ = nullptr;
    QSpinBox* padSpin_ = nullptr;
    QPushButton* padColorBtn_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace pixelpin::ui
