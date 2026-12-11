#pragma once

#include <functional>
#include <memory>
#include <utility>

#include <QColor>
#include <QImage>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "pixelpin/contracts/geometry.hpp"
#include "pixelpin/contracts/i_capture_backend.hpp"
#include "pixelpin/contracts/i_longshot_stitcher.hpp"
#include "pixelpin/contracts/image_buffer.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "pixelpin/fakes/fake_longshot_stitcher.hpp"

class QCheckBox;
class QLabel;
class QPushButton;

namespace pixelpin::contracts { class ISettingsStore; }
namespace pixelpin::ui {

class LongShotGuideOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit LongShotGuideOverlay(
        const QRect& targetLogicalRect,
        const QColor& accentColor = QColor(QStringLiteral("#1677ff")),
        QWidget* parent = nullptr);

    void setTargetLogicalRect(const QRect& targetLogicalRect);
    void setActiveScrolling(bool scrolling);
    [[nodiscard]] bool isActiveScrolling() const noexcept { return scrolling_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor accent_;
    QRect targetRect_;
    bool scrolling_ = false;
};

class LongShotThumbnailWidget final : public QWidget {
    Q_OBJECT

public:
    explicit LongShotThumbnailWidget(QWidget* parent = nullptr);

    void setPreviewData(
        const QImage& stitchedImage,
        std::pair<double, double> viewportRange = {0.0, 1.0},
        bool mismatchWarning = false);

    [[nodiscard]] const QImage& previewImage() const noexcept { return preview_; }
    [[nodiscard]] std::pair<double, double> viewportRange() const noexcept { return viewportRange_; }
    [[nodiscard]] bool hasMismatchWarning() const noexcept { return mismatch_; }
    [[nodiscard]] int updateCount() const noexcept { return updateCount_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage preview_;
    std::pair<double, double> viewportRange_{0.0, 1.0};
    bool mismatch_ = false;
    int updateCount_ = 0;
};

class LongShotPreviewHud final : public QWidget {
    Q_OBJECT

public:
    using FrameSupplier = std::function<contracts::ImageBuffer()>;

    explicit LongShotPreviewHud(
        const contracts::PixelRect& captureRegion,
        const contracts::SettingsData& settings = {},
        contracts::ILongShotStitcher* stitcher = nullptr,
        contracts::ICaptureBackend* captureBackend = nullptr,
        QWidget* parent = nullptr);
    ~LongShotPreviewHud() override;

    void setStitcher(contracts::ILongShotStitcher* stitcher);
    void setSettingsStore(contracts::ISettingsStore* store) noexcept { settingsStore_ = store; }
    void setFrameSupplier(FrameSupplier supplier) { frameSupplier_ = std::move(supplier); }

    bool startSession();
    void setAutoScrollActive(bool active);
    [[nodiscard]] bool isAutoScrollActive() const noexcept { return autoTimer_.isActive(); }

    contracts::StitchUpdate pushFrame(const contracts::ImageBuffer& frame, bool manual);
    contracts::StitchUpdate captureManualStep();
    contracts::StitchUpdate undoLastFrame();
    void applyStitchUpdate(const contracts::StitchUpdate& update);
    bool finishAndCommit(const QString& action = QStringLiteral("copy"));
    void cancelSession();

    [[nodiscard]] LongShotGuideOverlay* guideOverlay() const noexcept { return guideOverlay_.get(); }
    [[nodiscard]] LongShotThumbnailWidget* thumbnailWidget() const noexcept { return thumbnailWidget_; }
    [[nodiscard]] QWidget* mismatchBanner() const noexcept { return mismatchBanner_; }
    [[nodiscard]] QLabel* mismatchLabel() const noexcept { return mismatchLabel_; }
    [[nodiscard]] QLabel* statsLabel() const noexcept { return statsLabel_; }
    [[nodiscard]] QPushButton* autoToggleButton() const noexcept { return autoButton_; }
    [[nodiscard]] QPushButton* manualCaptureButton() const noexcept { return manualButton_; }
    [[nodiscard]] QPushButton* undoFrameButton() const noexcept { return undoButton_; }
    [[nodiscard]] QPushButton* finishCopyButton() const noexcept { return finishCopyButton_; }
    [[nodiscard]] QPushButton* editButton() const noexcept { return editButton_; }
    [[nodiscard]] int32_t frameCount() const noexcept { return lastUpdate_.frameCount; }
    [[nodiscard]] int32_t totalHeightPx() const noexcept { return lastUpdate_.totalHeightPx; }

signals:
    void stitchUpdated(const contracts::StitchUpdate& update);
    void finishedWithImage(const contracts::ImageBuffer& stitchedImage, const QString& action);
    void cancelled();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    [[nodiscard]] contracts::ImageBuffer grabNextSourceFrame() const;

    contracts::LongShotConfig config_{};
    contracts::SettingsData settings_{};
    contracts::ISettingsStore* settingsStore_ = nullptr;
    std::unique_ptr<fakes::FakeLongShotStitcher> fallbackStitcher_;
    contracts::ILongShotStitcher* stitcher_ = nullptr;
    contracts::ICaptureBackend* captureBackend_ = nullptr;
    FrameSupplier frameSupplier_;

    std::unique_ptr<LongShotGuideOverlay> guideOverlay_;
    contracts::StitchUpdate lastUpdate_{};
    QTimer autoTimer_;

    QWidget* mismatchBanner_ = nullptr;
    QLabel* mismatchLabel_ = nullptr;
    LongShotThumbnailWidget* thumbnailWidget_ = nullptr;
    QLabel* statsLabel_ = nullptr;
    QCheckBox* stripHeadersCheck_ = nullptr;
    QCheckBox* stripSidebarsCheck_ = nullptr;
    QPushButton* autoButton_ = nullptr;
    QPushButton* manualButton_ = nullptr;
    QPushButton* undoButton_ = nullptr;
    QPushButton* editButton_ = nullptr;
    QPushButton* pinButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* finishCopyButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
};

}  // namespace pixelpin::ui
