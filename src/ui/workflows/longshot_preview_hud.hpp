#pragma once

#include <functional>
#include <memory>
#include <optional>

#include <QImage>
#include <QTimer>
#include <QWidget>

#include "swooframe/contracts/i_capture_backend.hpp"
#include "swooframe/contracts/i_longshot_stitcher.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/workflows/workflow_hud_controls.hpp"

class QCloseEvent;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

namespace swooframe::contracts { class ISettingsStore; }
namespace swooframe::ui {

class LongShotGuideOverlay final : public QWidget {
public:
    explicit LongShotGuideOverlay(const QRect& targetLogicalRect, const QColor& accent);
    void setActiveScrolling(bool scrolling) noexcept { scrolling_ = scrolling; }
    [[nodiscard]] bool isActiveScrolling() const noexcept { return scrolling_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor accent_;
    bool scrolling_ = false;
};

class LongShotThumbnailWidget final : public WorkflowPanel {
public:
    explicit LongShotThumbnailWidget(QWidget* owner);
    void setPreviewData(const QImage& stitchedImage, std::pair<double, double> viewportRange,
                        bool mismatchWarning, bool horizontal, std::pair<double, double> crops);
    [[nodiscard]] const QImage& previewImage() const noexcept { return preview_; }
    [[nodiscard]] std::pair<double, double> viewportRange() const noexcept { return viewportRange_; }
    [[nodiscard]] bool hasMismatchWarning() const noexcept { return mismatch_; }
    [[nodiscard]] int updateCount() const noexcept { return updateCount_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QRectF slice(const QRect& bounds, double start, double end) const;
    QImage preview_;
    std::pair<double, double> viewportRange_{0.0, 1.0};
    std::pair<double, double> crops_{0.0, 0.0};
    bool horizontal_ = false;
    bool mismatch_ = false;
    int updateCount_ = 0;
};

class LongShotFrameWorker;

class LongShotPreviewHud final : public WorkflowPanel {
    Q_OBJECT

public:
    using FrameSupplier = std::function<contracts::ImageBuffer()>;
    using ScrollInjector = std::function<void(bool horizontal, int delta)>;

    explicit LongShotPreviewHud(
        const contracts::PixelRect& captureRegion, const contracts::SettingsData& settings = {},
        contracts::ILongShotStitcher* stitcher = nullptr, contracts::ICaptureBackend* captureBackend = nullptr,
        QWidget* parent = nullptr);
    ~LongShotPreviewHud() override;

    void setSettingsStore(contracts::ISettingsStore* store) noexcept { settingsStore_ = store; }
    void setFrameSupplier(FrameSupplier supplier);
    void setScrollInjector(ScrollInjector injector) { scrollInjector_ = std::move(injector); }
    bool startSession(const contracts::ImageBuffer& initialFrame = {}, bool showWindows = true);
    void setAutoScrollActive(bool active);
    [[nodiscard]] bool isAutoScrollActive() const noexcept { return autoScrolling_; }
    [[nodiscard]] bool isCapturing() const noexcept { return sampleTimer_.isActive(); }

    contracts::StitchUpdate pushFrame(const contracts::ImageBuffer& frame, bool manual);
    contracts::StitchUpdate captureManualStep();
    contracts::StitchUpdate undoLastFrame();
    void applyStitchUpdate(const contracts::StitchUpdate& update);
    bool finishAndCommit(const QString& action = QStringLiteral("copy"));
    void cancelSession();

    [[nodiscard]] LongShotGuideOverlay* guideOverlay() const noexcept { return guideOverlay_.get(); }
    [[nodiscard]] LongShotThumbnailWidget* thumbnailWidget() const noexcept { return thumbnailWidget_; }
    [[nodiscard]] QWidget* mismatchBanner() const noexcept;
    [[nodiscard]] QLabel* mismatchLabel() const noexcept { return mismatchLabel_; }
    [[nodiscard]] QPushButton* manualCaptureButton() const noexcept { return manualButton_; }
    [[nodiscard]] QPushButton* undoFrameButton() const noexcept { return undoButton_; }
    [[nodiscard]] QPushButton* editButton() const noexcept { return editButton_; }
    [[nodiscard]] int32_t frameCount() const noexcept { return lastUpdate_.frameCount; }
    [[nodiscard]] int32_t totalHeightPx() const noexcept { return lastUpdate_.totalHeightPx; }

signals:
    void stitchUpdated(const contracts::StitchUpdate& update);
    void finishedWithImage(const contracts::ImageBuffer& stitchedImage, const QString& action);
    void cancelled();
    void autoCropSaved(bool saved);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void buildLayout();
    void positionWindows();
    void showSessionWindows();
    void showCropPanel(QSlider* focus = nullptr);
    void syncCropSliders();
    void refreshThumbnail();
    void updateTerminalButtons();
    void updateStartStopButton();
    void switchDirection(int index);
    void setCapturing(bool active);
    void setAutoCrop(bool enabled);
    void sampleTick();
    void endSession();
    bool complete(contracts::ImageBuffer image, const QString& action);
    [[nodiscard]] int totalLength() const noexcept;
    [[nodiscard]] bool horizontal() const noexcept;

    contracts::LongShotConfig config_{};
    const contracts::SettingsData settings_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    std::unique_ptr<LongShotFrameWorker> worker_;
    ScrollInjector scrollInjector_;
    const QRect logicalRegion_;
    std::unique_ptr<LongShotGuideOverlay> guideOverlay_;
    contracts::StitchUpdate lastUpdate_{};
    QImage previewImage_;
    QTimer sampleTimer_;
    bool active_ = false;
    bool autoScrolling_ = false;
    bool finishing_ = false;
    int cropStart_ = 0;
    int cropEnd_ = 0;

    QLabel* mismatchLabel_ = nullptr;
    LongShotThumbnailWidget* thumbnailWidget_ = nullptr;
    QLabel* statsLabel_ = nullptr;
    QWidget* cropPanel_ = nullptr;
    QSlider* cropStartSlider_ = nullptr;
    QSlider* cropEndSlider_ = nullptr;
    QComboBox* directionCombo_ = nullptr;
    QPushButton* autoButton_ = nullptr;
    HudButton* startStopButton_ = nullptr;
    QPushButton* cropButton_ = nullptr;
    QPushButton* manualButton_ = nullptr;
    QPushButton* undoButton_ = nullptr;
    QPushButton* editButton_ = nullptr;
    QPushButton* ocrButton_ = nullptr;
    QPushButton* pinButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* quickSaveButton_ = nullptr;
    QPushButton* finishCopyButton_ = nullptr;
};

}  // namespace swooframe::ui
