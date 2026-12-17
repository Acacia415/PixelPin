#pragma once
#include <memory>
#include <optional>
#include <QImage>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include <QWidget>
#include "common/save_filename_template.hpp"
#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_annotation_engine.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/pin/pin_markup_bridge.hpp"
#include "ui/pin/pin_mouse_actions.hpp"
#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_ocr_text_layer.hpp"
#include "ui/pin/pin_ocr_session.hpp"
#include "ui/pin/pin_shadow.hpp"
#include "ui/pin/pin_thumbnail_collapse.hpp"
#include "ui/pin/pin_viewport_transform.hpp"
class QDialog;
class QLabel;
class QMenu;
class QMimeData;
class QMovie;
namespace swooframe::ui {
class PinLiveWindowMirror;
class PinMultiSelection;
class OverlaySaveDialog;
class PinWindow final : public QWidget {
    Q_OBJECT
public:
    static constexpr int kShadowMargin = kPinShadowMargin;
    explicit PinWindow(const QImage& image, const contracts::SettingsData& settings = {},
                       std::optional<contracts::PixelRect> originRect = std::nullopt, QWidget* parent = nullptr,
                       std::span<const contracts::DisplayGeometry> displays = {});
    explicit PinWindow(const contracts::ImageBuffer& buffer, const contracts::SettingsData& settings = {},
                       std::optional<contracts::PixelRect> originRect = std::nullopt, QWidget* parent = nullptr);
    ~PinWindow() override;
    [[nodiscard]] static std::unique_ptr<PinWindow> fromArchiveItem(
        const contracts::PinArchiveItem& item, const contracts::SettingsData& settings = {});
    void bindServices(contracts::IOcrEngine* ocrEngine, contracts::IAnnotationEngine* annotationEngine = nullptr,
                      contracts::IPinArchiveStore* archiveStore = nullptr, contracts::ISettingsStore* settingsStore = nullptr,
                      bool runInitialOcr = true, std::unique_ptr<contracts::IAnnotationEngine> document = {},
                      OcrWorker* worker = nullptr, std::shared_ptr<const contracts::IImageCodec> imageCodec = {});
    [[nodiscard]] const contracts::SettingsData& settings() const noexcept { return settings_; }
    [[nodiscard]] const PinViewportState& viewportState() const noexcept { return viewport_; }
    [[nodiscard]] auto* shortcutStore() const noexcept { return settingsStore_; }
    void applySettings(const contracts::SettingsData& settings);
    void ensureDisplayed();
    void setZoom(double newZoom, std::optional<QPointF> anchorLocal = std::nullopt);
    [[nodiscard]] double zoom() const noexcept { return viewport_.zoom; }
    void setPinOpacityPercent(int percent, bool showToastHint = true);
    [[nodiscard]] int pinOpacityPercent() const noexcept { return viewport_.opacityPercent; }
    void rotateBy90(bool clockwise = true);
    [[nodiscard]] int rotationDegrees() const noexcept { return viewport_.rotationDeg; }
    void toggleFlipHorizontal();
    void toggleFlipVertical();
    [[nodiscard]] bool isFlippedHorizontal() const noexcept { return viewport_.flipHorizontal; }
    [[nodiscard]] bool isFlippedVertical() const noexcept { return viewport_.flipVertical; }
    void resetViewportTransform();
    void setBorderRadius(double radiusPx);
    [[nodiscard]] double borderRadius() const noexcept { return viewport_.borderRadius; }
    void setAlwaysOnTop(bool topmost, bool interactive = false);
    [[nodiscard]] bool isAlwaysOnTop() const noexcept { return viewport_.topmost; }
    void setLocked(bool locked);
    [[nodiscard]] bool isLocked() const noexcept { return viewport_.locked; }
    void setClickThrough(bool enabled);
    [[nodiscard]] bool isClickThrough() const noexcept { return viewport_.clickThrough; }
    [[nodiscard]] PinPenetrationBar* penetrationBar() const noexcept { return penetrationBar_.data(); }
    [[nodiscard]] PinToastBadge* toastBadge() const noexcept { return toast_; }
    void setThumbnailCollapsed(bool collapsed, std::optional<QPointF> anchorGlobal = std::nullopt);
    [[nodiscard]] bool isThumbnailCollapsed() const noexcept { return thumbnail_.collapsed; }
    [[nodiscard]] const PinThumbnailState& thumbnailState() const noexcept { return thumbnail_; }
    [[nodiscard]] PinMarkupBridge& markup() noexcept { return *markup_; }
    [[nodiscard]] const PinMarkupBridge& markup() const noexcept { return *markup_; }
    void setMarkupToolbarVisible(bool visible);
    [[nodiscard]] bool isMarkupToolbarVisible() const noexcept { return markup_->isToolbarVisible(); }
    bool runSilentOcr(bool restart = false);
    void setOcrResult(const contracts::OcrResult& result);
    void setTextSelectable(bool selectable);
    [[nodiscard]] bool isTextSelectable() const noexcept { return ocr_.selectable; }
    [[nodiscard]] bool isOcrLayerActive() const noexcept;
    [[nodiscard]] PinOcrTextLayer& ocrLayer() noexcept { return ocrLayer_; }
    [[nodiscard]] const PinOcrTextLayer& ocrLayer() const noexcept { return ocrLayer_; }
    bool copySelectedTextToClipboard();
    bool copyAllTextToClipboard();
    void attachLiveMirror(PinLiveWindowMirror* mirror);
    void detachLiveMirror(PinLiveWindowMirror* mirror);
    void updateLiveFrame(const QImage& nextFrame);
    [[nodiscard]] bool isLiveWindowPin() const noexcept { return liveMirror_ != nullptr; }
    [[nodiscard]] PinLiveWindowMirror* liveMirror() const noexcept { return liveMirror_; }
    void setPinTitle(const QString& title);
    [[nodiscard]] const QString& pinTitle() const noexcept { return pinTitle_; }
    void setGroupId(const QString& groupId) { groupId_ = groupId; archiveDirty_ = true; }
    [[nodiscard]] const QString& groupId() const noexcept { return groupId_; }
    [[nodiscard]] const QString& archiveId() const noexcept { return archiveId_; }
    [[nodiscard]] bool isUserHidden() const noexcept { return userHidden_; }
    [[nodiscard]] bool isClosed() const noexcept { return closed_; }
    void setUserHidden(bool hidden);
    void saveOpenArchive();
    [[nodiscard]] QRect contentRect() const noexcept;
    [[nodiscard]] QRect globalContentRect() const noexcept;
    [[nodiscard]] QRectF visibleSourceRect() const noexcept;
    [[nodiscard]] std::optional<QPointF> mapLocalToSource(const QPointF& localPos, bool clamp = false) const noexcept;
    [[nodiscard]] QPointF mapSourceToLocal(const QPointF& sourcePos) const noexcept;
    [[nodiscard]] const QImage& transformedImage() const noexcept { return transformedImage_; }
    void setShortcutSource(PinShortcutSource source);
    void setDisplayImage(const QImage& image);
    void setTranslationStatus(const QString& text);
    [[nodiscard]] QImage exportImage(bool forceOriginal = false) const;
    [[nodiscard]] contracts::ImageBuffer exportImageBuffer(bool forceOriginal = false) const;
    bool copyImageToClipboard();
    bool openExportSaveDialog();
    void setSaveFilenameContext(const SaveFilenameContext& context) { saveFilenameContext_ = context; }
    [[nodiscard]] contracts::PinArchiveItem toArchiveItem() const;
    bool playAttentionShake();
    [[nodiscard]] QMenu* buildContextMenu(QWidget* parent = nullptr, std::optional<QPoint> global = std::nullopt);
    void requestClose(bool destroyWithoutHistory = false, PinCloseSource source = PinCloseSource::Direct);
    void closeDiscardedPin();
    void closeAsReplacedSource(bool destroy);
signals:
    void stateChanged();
    void textCopied(const QString& text);
    void imageCopied();
    void copyImageRequested(const contracts::ImageBuffer& image);
    void ocrSplitWindowRequested(const contracts::ImageBuffer& image, const contracts::OcrResult& cachedResult);
    void qrReferenceClicked(const QString& payload, bool isQrCode);
    void imageSaved(const QString& filePath);
    void saveDialogOpened(QWidget* dialog);
    void replacementRequested(const QImage& image, const PinShortcutSource& source);
    void dragShakeRequested();
    void taskbarPreferenceChanged();
    void ocrConfirmationRequested(int flag, const QString& text);
    void shortcutRequested(const QString& id);
    void imageWorkflowRequested(const QString& action, const contracts::ImageBuffer& image);
    void closedToArchive(const contracts::PinArchiveItem& item);
protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void changeEvent(QEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    bool focusNextPrevChild(bool) override { return false; }
    void keyPressEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
private:
    friend class PinMultiSelection;
    void initCommon();
    void positionAtStart(std::optional<contracts::PixelRect> origin, std::span<const contracts::DisplayGeometry> displays);
    void rebuildTransformedImage();
    void syncAuxiliaryBars();
    void updateStateTooltip();
    void showLockTip();
    void showPinTip(const QString& message);
    void syncPinTip();
    void syncWindowChrome();
    void promptTaskbarIcon();
    void dismissTaskbarPrompt();
    void editPinTitle();
    void fitToCurrentScreen();
    bool replaceFromMime(const QMimeData* mime);
    bool dispatchMouseClick(int64_t code, QMouseEvent& event);
    void openContextMenuAt(const QPoint& global);
    [[nodiscard]] QString selectedOcrText() const;
    void resetMouseView(const QPointF& position);
    bool setThumbnailRegionFromLocalRect(const QRectF& localRect);
    void applyThumbnailGeometry(const PinThumbnailCollapseResult& geometry);
    void resizeFromMouse(const QPointF& global);
    void startContentDrag();
    [[nodiscard]] double clampZoom(double zoom) const noexcept;
    contracts::SettingsData settings_{};
    QImage baseImage_, displayImage_, transformedImage_;
    PinViewportState viewport_{};
    PinMouseState mouse_;
    PinThumbnailState thumbnail_{};
    PinOcrTextLayer ocrLayer_;
    PinMarkupBridge* markup_ = nullptr;
    PinToastBadge* toast_ = nullptr;
    QString translationStatus_;
    QWidget* pinTip_ = nullptr;
    QLabel* pinTipText_ = nullptr;
    QTimer pinTipTimer_;
    QPointer<QDialog> taskbarPrompt_;
    QPointer<PinPenetrationBar> penetrationBar_;
    QPointer<OverlaySaveDialog> saveDialog_;
    SaveFilenameContext saveFilenameContext_;
    PinLiveWindowMirror* liveMirror_ = nullptr;
    PinOcrSession ocr_;
    contracts::IPinArchiveStore* archiveStore_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    std::shared_ptr<const contracts::IImageCodec> imageCodec_;
    QString archiveId_, groupId_ = QStringLiteral("default"), pinTitle_;
    QTimer shadowTimer_;
    bool handleSourceShortcut(std::string_view id);
    PinShortcutSource shortcutSource_;
    QMovie* movie_ = nullptr;
    bool formatted_ = false;
    bool grayscale_ = false, inverted_ = false;
    int brightness_ = 0;
    int shadowFrame_ = -1;
    double dpr_ = 1.0;
    std::optional<int> opacityBeforePenetration_;
    bool recordHistoryOnClose_ = true, closed_ = false, userHidden_ = false, archiveDirty_ = true;
};
}  // namespace swooframe::ui
