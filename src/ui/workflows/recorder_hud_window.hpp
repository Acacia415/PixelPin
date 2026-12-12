#pragma once

#include <memory>

#include <QColor>
#include <QImage>
#include <QRect>
#include <QString>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include "pixelpin/contracts/geometry.hpp"
#include "pixelpin/contracts/i_screen_recorder.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "common/save_filename_template.hpp"

class QComboBox;
class QLabel;
class QProgressBar;
class QToolButton;
class QPushButton;

namespace pixelpin::ui {

class RecorderRegionOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit RecorderRegionOverlay(const QRect& targetLogicalRect, QWidget* parent = nullptr);

    void setTargetLogicalRect(const QRect& targetLogicalRect);
    void setRecorderState(contracts::RecorderState state);
    void setCountdown(int remaining);
    void setIdleColor(const QColor& accent);
    void setCameraPipVisible(bool visible, bool mirrored = true);
    [[nodiscard]] bool isCameraPipVisible() const noexcept { return showCameraPip_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor accent_ = QColor(QStringLiteral("#3388ff"));
    contracts::RecorderState state_ = contracts::RecorderState::Idle;
    bool showCameraPip_ = false;
    bool mirrorCamera_ = false;
    int countdown_ = 0;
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

    using SavePathPicker = std::function<QString(QWidget*, const QString&, const QString&)>;

    void setSavePathPicker(SavePathPicker picker) { savePathPicker_ = std::move(picker); }
    void setSaveFilenameContext(SaveFilenameContext context) { filenameContext_ = std::move(context); }
    [[nodiscard]] bool isSessionClosed() const noexcept { return closed_; }
    void showSession(const QRect& logicalRegion = {});
    void setOutputFilePath(const QString& filePath) { explicitOutputPath_ = filePath; }
    [[nodiscard]] QString resolvedOutputFilePath() const;

    bool beginCountdown(int seconds = 3);
    bool stepCountdownTick();
    bool startRecordingNow();
    bool togglePauseResume();
    bool stopAndFinalize();
    void cancelRecording();
    bool exportManual();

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
    void recordingSaved(const QString& outputPath, const contracts::RecordStats& finalStats, bool quick);
    void recordingFailed(const QString& reason);
    void cancelled();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    [[nodiscard]] contracts::RecordConfig buildRecordConfig() const;
    void buildLayout();
    void positionControls();
    void updateStats(const contracts::RecordStats& stats);
    bool beginExport(const QString& path, bool quick);
    void completeExport(const contracts::RecordExportResult& result, bool quick);
    void handleEscape();
    void cancelCountdown();
    void cancelExport();
    void applyStateVisuals(contracts::RecorderState nextState);

    contracts::PixelRect region_{};
    contracts::SettingsData settings_{};
    std::unique_ptr<contracts::IScreenRecorder> fallbackRecorder_;
    contracts::IScreenRecorder* recorder_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;

    std::unique_ptr<RecorderRegionOverlay> regionOverlay_;
    contracts::RecorderState state_ = contracts::RecorderState::Idle;
    contracts::RecordStats lastStats_{};
    QString explicitOutputPath_;
    QString savedDirectory_;
    SaveFilenameContext filenameContext_;
    SavePathPicker savePathPicker_;
    QThreadPool exportPool_;
    std::stop_source exportStop_;
    QTimer countdownTimer_, escapeTimer_;
    bool hasRecording_ = false;
    bool saveCompleted_ = false;
    bool chooserOpen_ = false;
    bool closed_ = false;
    bool endedByExport_ = false;
    bool escapeHeld_ = false;
    uint64_t recordingGeneration_ = 0;
    int countdownRemaining_ = 0;
    int countdownSeconds_ = 0;
    QRect logicalRegion_;

    QComboBox* formatCombo_ = nullptr;
    QComboBox* fpsCombo_ = nullptr;
    QComboBox* cameraSizeCombo_ = nullptr;
    bool mirrorCamera_ = false;
    QPushButton* sysAudioBtn_ = nullptr;
    QPushButton* micBtn_ = nullptr;
    QPushButton* camPipBtn_ = nullptr;
    QPushButton* keyMouseBtn_ = nullptr;
    QLabel* timerLabel_ = nullptr;
    QPushButton* startPauseBtn_ = nullptr;
    QPushButton* stopSaveBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    QPushButton* pauseBtn_ = nullptr;
    QPushButton* rerecordBtn_ = nullptr;
    QPushButton* cancelEncodeBtn_ = nullptr;
    QLabel* sizeLabel_ = nullptr;
    QToolButton* optionsBtn_ = nullptr;
    QProgressBar* encodeProgress_ = nullptr;
};

}  // namespace pixelpin::ui
