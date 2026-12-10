#pragma once

#include <memory>

#include <QColor>
#include <QImage>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "pixelpin/contracts/geometry.hpp"
#include "pixelpin/contracts/i_screen_recorder.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "pixelpin/fakes/fake_screen_recorder.hpp"

class QComboBox;
class QLabel;
class QPushButton;

namespace pixelpin::ui {

class RecorderRegionOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit RecorderRegionOverlay(const QRect& targetLogicalRect, QWidget* parent = nullptr);

    void setTargetLogicalRect(const QRect& targetLogicalRect);
    void setRecorderState(contracts::RecorderState state);
    void setCameraPipVisible(bool visible, bool mirrored = true);
    [[nodiscard]] bool isCameraPipVisible() const noexcept { return showCameraPip_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QRect targetRect_;
    contracts::RecorderState state_ = contracts::RecorderState::Idle;
    bool showCameraPip_ = false;
    bool mirrorCamera_ = true;
};

class RecorderHudWindow final : public QWidget {
    Q_OBJECT

public:
    explicit RecorderHudWindow(
        const contracts::PixelRect& captureRegion,
        const contracts::SettingsData& settings = {},
        contracts::IScreenRecorder* recorder = nullptr,
        contracts::ISettingsStore* settingsStore = nullptr,
        QWidget* parent = nullptr);
    ~RecorderHudWindow() override;

    void setRecorder(contracts::IScreenRecorder* recorder);
    void setOutputFilePath(const QString& filePath) { explicitOutputPath_ = filePath; }
    [[nodiscard]] QString resolvedOutputFilePath() const;

    bool beginCountdown(int seconds = 3);
    bool stepCountdownTick();
    bool startRecordingNow();
    bool togglePauseResume();
    bool stopAndFinalize();
    void cancelRecording();

    [[nodiscard]] contracts::RecorderState recorderState() const noexcept { return state_; }
    [[nodiscard]] int countdownRemaining() const noexcept { return countdownRemaining_; }
    [[nodiscard]] const contracts::RecordStats& lastStats() const noexcept { return lastStats_; }
    [[nodiscard]] RecorderRegionOverlay* regionOverlay() const noexcept { return regionOverlay_.get(); }

    [[nodiscard]] QComboBox* formatCombo() const noexcept { return formatCombo_; }
    [[nodiscard]] QComboBox* fpsCombo() const noexcept { return fpsCombo_; }
    [[nodiscard]] QPushButton* systemAudioButton() const noexcept { return sysAudioBtn_; }
    [[nodiscard]] QPushButton* microphoneButton() const noexcept { return micBtn_; }
    [[nodiscard]] QPushButton* cameraPipButton() const noexcept { return camPipBtn_; }
    [[nodiscard]] QPushButton* keyMouseHintButton() const noexcept { return keyMouseBtn_; }
    [[nodiscard]] QPushButton* startPauseButton() const noexcept { return startPauseBtn_; }
    [[nodiscard]] QPushButton* stopSaveButton() const noexcept { return stopSaveBtn_; }
    [[nodiscard]] QLabel* statusTimerLabel() const noexcept { return timerLabel_; }

signals:
    void stateChanged(contracts::RecorderState newState);
    void statsUpdated(const contracts::RecordStats& stats);
    void recordingSaved(const QString& outputPath, const contracts::RecordStats& finalStats);
    void recordingFailed(const QString& reason);
    void cancelled();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    [[nodiscard]] contracts::RecordConfig buildRecordConfig(const QString& outPath) const;
    void applyStateVisuals(contracts::RecorderState nextState);

    contracts::PixelRect region_{};
    contracts::SettingsData settings_{};
    std::unique_ptr<fakes::FakeScreenRecorder> fallbackRecorder_;
    contracts::IScreenRecorder* recorder_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;

    std::unique_ptr<RecorderRegionOverlay> regionOverlay_;
    contracts::RecorderState state_ = contracts::RecorderState::Idle;
    contracts::RecordStats lastStats_{};
    QString explicitOutputPath_;
    QString activeOutputPath_;
    QTimer countdownTimer_;
    int countdownRemaining_ = 0;

    QComboBox* formatCombo_ = nullptr;
    QComboBox* fpsCombo_ = nullptr;
    QPushButton* sysAudioBtn_ = nullptr;
    QPushButton* micBtn_ = nullptr;
    QPushButton* camPipBtn_ = nullptr;
    QPushButton* keyMouseBtn_ = nullptr;
    QLabel* timerLabel_ = nullptr;
    QPushButton* startPauseBtn_ = nullptr;
    QPushButton* stopSaveBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
};

}  // namespace pixelpin::ui
