#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QAction>
#include <QElapsedTimer>
#include <QIcon>
#include <QImage>
#include <QMenu>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include "common/save_filename_template.hpp"
#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "service_registry.hpp"

class QJsonObject;

namespace swooframe::ui {
class CaptureSession;
class DesktopEntryController;
class HistoryCenterDialog;
class ImageEditWindow;
class LongShotPreviewHud;
class OcrSplitWindow;
class OcrWorker;
class PinWindow;
class RecorderHudWindow;
class SettingsDialogShell;
class TableMarkdownDialog;
class TranslationWorker;
enum class AiRecognitionMode : uint8_t;
}  // namespace swooframe::ui

namespace swooframe::app {

class ReleaseUpdates;

class AppController final : public QObject {
    Q_OBJECT

public:
    explicit AppController(ServiceRegistry services, QObject* parent = nullptr);
    ~AppController() override;

    bool initializeTray(bool showTrayIcon = true, bool synchronizeSystem = true);
    void setInteractiveUiEnabled(bool enabled);
    [[nodiscard]] bool isInteractiveUiEnabled() const noexcept { return interactiveUi_; }

    void handleCliArguments(const QStringList& arguments);
    void requestQuit();
    void applyUpdatedSettings(const contracts::SettingsData& updated, bool persistToStore = true);

    ui::CaptureSession* triggerCapture(const QString& presetAction = {}, bool polygon = false);
    ui::CaptureSession* startCaptureSession(const QString& presetAction = {}, bool showOverlays = true,
                                            bool polygon = false);
    ui::PinWindow* triggerPinAction();
    ui::PinWindow* spawnPinFromImage(
        const QImage& image,
        std::optional<contracts::PixelRect> originRect = std::nullopt,
        bool liveWindowMirror = false, bool runInitialOcr = true);
    ui::PinWindow* spawnPinFromBuffer(
        const contracts::ImageBuffer& buffer,
        std::optional<contracts::PixelRect> originRect = std::nullopt,
        bool liveWindowMirror = false);
    ui::PinWindow* spawnPinFromFile(const QString& filePath);

    bool dispatchSelectionAction(
        const contracts::PixelRect& selection,
        const contracts::ImageBuffer& image,
        const QString& action, int additionalAutoSaveFlags = 0);
    QString quickSaveBuffer(const contracts::ImageBuffer& image);

    ui::OcrSplitWindow* openOcrWindow(
        const contracts::ImageBuffer& image,
        std::optional<contracts::OcrResult> cachedResult = std::nullopt);
    ui::TableMarkdownDialog* openAiRecognitionDialog(
        const contracts::ImageBuffer& image,
        ui::AiRecognitionMode mode);
    ui::LongShotPreviewHud* openLongShotHud(const contracts::PixelRect& region,
                                           const contracts::ImageBuffer& initialFrame = {});
    ui::RecorderHudWindow* openRecorderHud(const contracts::PixelRect& region);
    ui::ImageEditWindow* openImageEditWindow(const contracts::ImageBuffer& image);
    ui::HistoryCenterDialog* openHistoryCenter();
    ui::SettingsDialogShell* openSettingsCenter(int initialPage = 0, bool show = true);

    [[nodiscard]] QImage capturePrimaryPreview();
    [[nodiscard]] contracts::SettingsData currentSettings() const;
    [[nodiscard]] const QIcon& appIcon() const noexcept { return appIcon_; }
    [[nodiscard]] QMenu* trayMenu() const noexcept { return trayMenu_.get(); }
    [[nodiscard]] ServiceRegistry& services() noexcept { return services_; }
    [[nodiscard]] const ServiceRegistry& services() const noexcept { return services_; }
    [[nodiscard]] int captureTriggerCount() const noexcept { return captureTriggerCount_; }
    [[nodiscard]] int pinTriggerCount() const noexcept { return pinTriggerCount_; }

    [[nodiscard]] ui::DesktopEntryController* desktopEntry() const noexcept { return desktopEntry_.get(); }
    [[nodiscard]] ui::CaptureSession* activeCaptureSession() const noexcept { return activeCapture_.get(); }
    [[nodiscard]] ui::SettingsDialogShell* settingsDialog() const noexcept { return settingsDialog_.get(); }
    [[nodiscard]] ui::HistoryCenterDialog* historyDialog() const noexcept { return historyDialog_.get(); }
    [[nodiscard]] ui::OcrSplitWindow* lastOcrWindow() const noexcept;
    [[nodiscard]] ui::TableMarkdownDialog* lastAiDialog() const noexcept;
    [[nodiscard]] ui::LongShotPreviewHud* activeLongShotHud() const noexcept;
    [[nodiscard]] ui::RecorderHudWindow* activeRecorderHud() const noexcept;
    [[nodiscard]] ui::ImageEditWindow* lastImageEditor() const noexcept;
    [[nodiscard]] const QString& lastQuickSavedPath() const noexcept { return lastQuickSavedPath_; }
    [[nodiscard]] std::size_t openPinCount() const noexcept;

signals:
    void captureRequested();
    void pinRequested();
    void quitRequested();
    void workflowDispatched(const QString& action);
    void quickSaveCompleted(const QString& filePath);
    void applicationSettingsChanged(const contracts::SettingsData& settings);

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void refreshAppearanceAndIcons();
    void bindConfiguredHotkeys();
    void buildTrayMenu();
    void updateTrayTooltip();
    void setTrayShortcutPreference(bool disabled, bool fullscreenGame);
    void syncSystemPreferences(const contracts::SettingsData& settings);
    void setupReleaseUpdates(bool allowAutomatic);
    void syncReleasePreferences(const contracts::SettingsData& settings);
    void advancePinGroup();
    void restoreDesktopToolbar();
    void handleTrayActivation(QSystemTrayIcon::ActivationReason reason);
    void dispatchTrayAction(int action);
    void dispatchCustomAction(const QJsonObject& action);
    void restoreLastClosedPin(bool activeGroupOnly = false);
    void togglePinsVisibility();
    void setupDesktopEntry();
    void refreshHistoryEntry();
    void onPinGroupMembersChanged(const QString& previousGroup, const QString& destination);
    void applyHistoryLimits(const contracts::SettingsData& settings);
    void restoreStartupPinsIfConfigured();
    ui::PinWindow* pinResolvedPayload(const QImage& image);
    void registerPin(ui::PinWindow* pin, bool runInitialOcr);
    void restorePinFromHistory(const contracts::PinArchiveItem& item);
    void updatePinGroupVisibility(const QString& groupId);
    void setPinsUserHidden(bool hidden, const ui::PinWindow* except = nullptr);
    void onPinDragShake(ui::PinWindow* pin);
    void openPinOcrConfirmation(ui::PinWindow* pin, int flag, const QString& text);
    void handleDesktopActionKey(const QString& key);
    [[nodiscard]] bool canStartCapture() const;
    void handleGlobalMouseGesture(const contracts::MouseGestureEvent& event);
    ui::CaptureSession* createCaptureSession(const QString& presetAction, bool showOverlays, bool polygon,
                                            const contracts::MouseGestureEvent* gesture);
    void updateCaptureSaveContext();
    bool openTranslation(const contracts::ImageBuffer& image, const contracts::PixelRect& selection);
    bool queueQuickSave(const contracts::ImageBuffer& image);
    void queueAutomaticSave(const contracts::ImageBuffer& image, int actionFlags);
    void completeQuickSave(const QString& path, const contracts::SettingsData& settings);
    void handleQuickSaveNotice();
    void onClipboardChanged();
    void invalidateClipboardIntent();
    [[nodiscard]] bool clipboardContentStillCurrent() const;
    bool copyClipboardImage(const contracts::ImageBuffer& image, bool report, bool pasteAfterCopy = false);
    void executePasteAfterCopy();
    [[nodiscard]] contracts::ImageBuffer scaleCopyForDisplay(const contracts::ImageBuffer& image,
                                                            const contracts::PixelRect& selection, int targetPercent) const;
    void showTrayMessage(const QString& message, QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information,
                         int milliseconds = 3500);
    void trackManagedWindow(QWidget* window);
    void closeAllManagedWindows();
    void finishQuit();

    ServiceRegistry services_;
    QThreadPool captureSavePool_;
    std::unique_ptr<ui::OcrWorker> ocrWorker_;
    std::unique_ptr<ui::TranslationWorker> translationWorker_;
    std::unique_ptr<ReleaseUpdates> releaseUpdates_;
    std::shared_ptr<std::stop_source> clipboardOcr_;
    quint64 clipboardGeneration_ = 0;
    std::optional<quint32> clipboardSequence_;
    QIcon appIcon_;
    QIcon trayVisualIcon_;
    std::unique_ptr<QMenu> trayMenu_;
    std::unique_ptr<QSystemTrayIcon> trayIcon_;
    QTimer trayClickTimer_, delayedCaptureTimer_, pasteAfterCopyTimer_;
    QElapsedTimer lastTrayDoubleClick_;
    int pendingTrayAction_ = 0;
    std::unique_ptr<ui::DesktopEntryController> desktopEntry_;
    std::unique_ptr<ui::CaptureSession> activeCapture_;
    QPointer<ui::CaptureSession> globalMouseCapture_;
    QElapsedTimer inputClock_;
    qint64 lastMouseRelease_ = -1, lastControlPress_ = -1;
    bool ignoreCopyMacros_ = true;
    std::unique_ptr<ui::HistoryCenterDialog> historyDialog_;
    std::unique_ptr<ui::SettingsDialogShell> settingsDialog_;

    std::vector<QPointer<ui::PinWindow>> openPins_;
    QPointer<ui::PinWindow> pinShakeOwner_;
    std::vector<QPointer<QWidget>> managedWindows_;
    QPointer<ui::OcrSplitWindow> lastOcrWindow_;
    QPointer<ui::TableMarkdownDialog> lastAiDialog_;
    QPointer<ui::LongShotPreviewHud> activeLongShot_;
    QPointer<ui::RecorderHudWindow> activeRecorder_;
    QPointer<ui::ImageEditWindow> lastImageEditor_;

    struct HistoryLimits { int areas, screenshots, pins; };
    std::optional<HistoryLimits> historyLimits_;
    bool globalAnnotationSerial_ = false;
    std::optional<contracts::PixelRect> lastSelection_;
    QImage lastCaptureImage_;
    QString lastQuickSavedPath_;
    struct QuickSaveNotice { QString path; int action; QElapsedTimer shown; };
    std::optional<QuickSaveNotice> quickSaveNotice_;
    SaveFilenameContext captureSaveContext_;
    int captureTriggerCount_ = 0;
    int pinTriggerCount_ = 0;
    bool interactiveUi_ = false;
    bool exitPending_ = false;
    bool startupPinsRestored_ = false;
    bool syncSystemPreferencesEnabled_ = false;
    bool automaticReleaseChecks_ = false;
    std::optional<bool> appliedAutorun_;
    std::optional<std::pair<int, std::string>> appliedExplorerMenu_;
};

}  // namespace swooframe::app
