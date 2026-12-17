#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <QPointer>
#include <QString>
#include <QVariant>
#include <QWidget>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/i_translator_service.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "swooframe/fakes/fake_translator_service.hpp"
#include "release_update_progress_dialog.hpp"

class QCheckBox; class QComboBox; class QLabel; class QLineEdit; class QListWidget;
class QProgressBar; class QPushButton; class QSpinBox; class QStackedWidget; class QVBoxLayout;

namespace swooframe::ui {
class MarkToolbarOptionsDialog; class SettingsCaption; class SettingsRows;
class ToolbarCustomizerDialog; class TranslationWorker;

class SettingsDialogShell final : public GlassDialog {
    Q_OBJECT

public:
    using IntChoiceList = std::vector<std::pair<QString, int>>;
    using StrChoiceList = std::vector<std::pair<QString, std::string>>;

    explicit SettingsDialogShell(
        const contracts::SettingsData& initialSettings = {}, contracts::ISettingsStore* settingsStore = nullptr,
        contracts::ITranslatorService* translatorService = nullptr, contracts::ISystemIntegration* systemIntegration = nullptr,
        contracts::IUpdateCoordinator* updateCoordinator = nullptr, QWidget* parent = nullptr,
        contracts::IOcrEngine* ocrEngine = nullptr, TranslationWorker* translationWorker = nullptr);
    ~SettingsDialogShell() override;

    [[nodiscard]] const contracts::SettingsData& currentSettings() const noexcept { return data_; }
    void applyExternalSettings(const contracts::SettingsData& settings);
    void restoreAllDefaults();
    void openDesktopOptions();
    void setSystemPreferencesManagedExternally(bool managed) noexcept { handlesSystemPreferences_ = !managed; }

    void setCurrentPageIndex(int index);
    [[nodiscard]] int currentPageIndex() const noexcept;
    [[nodiscard]] int pageCount() const noexcept;
    [[nodiscard]] std::size_t boundFieldCount() const noexcept { return fieldWidgets_.size(); }

    [[nodiscard]] QWidget* findFieldWidget(const std::string& fieldName) const;
    template <typename T>
    [[nodiscard]] T* fieldControl(const std::string& fieldName) const {
        return qobject_cast<T*>(findFieldWidget(fieldName));
    }
    bool exportPixconfFile(const QString& filePath, bool includeSecrets = false) const;
    bool importPixconfFile(const QString& filePath);
    void done(int result) override;
    contracts::ConnectivityReport probeTranslationConnectivity();
    contracts::ReleaseInfo triggerUpdateCheck(const QString& currentVersion = currentReleaseVersion());
    void showShortcutRegistration(const char* field, bool paused, bool failed);
    void showShortcutError(const QString& text);
    void showUpdateStatus(const QString& message, bool success);
    void setLocalUpdateAvailable(bool available);
    ReleaseUpdateProgressDialog* openUpdateProgressDialog(const contracts::ReleaseInfo& info);
    [[nodiscard]] QListWidget* navigationList() const noexcept { return navigation_; }
    [[nodiscard]] QStackedWidget* pagesStack() const noexcept { return pages_; }
    [[nodiscard]] QPushButton* restoreDefaultsButton() const noexcept { return restoreBtn_; }
    [[nodiscard]] QPushButton* probeConnectivityButton() const noexcept { return probeConnectivityBtn_; }
    [[nodiscard]] QLabel* connectivityStatusLabel() const noexcept { return status_; }
    [[nodiscard]] QPushButton* restartAdminButton() const noexcept { return restartAdminBtn_; }
    [[nodiscard]] QPushButton* checkUpdateButton() const noexcept { return checkUpdateBtn_; }
    [[nodiscard]] QLabel* updateStatusLabel() const noexcept { return updateStatusLbl_; }

signals:
    void settingsChanged(const contracts::SettingsData& updated);
    void shortcutRecordingChanged(bool recording);
    void shortcutRetryRequested();
    void restartAsAdminRequested();
    void checkUpdatesCompleted(const contracts::ReleaseInfo& info);
    void releaseCheckRequested();

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    qreal glassCornerRadius() const noexcept override { return 0; }
    QVBoxLayout* addNavigationPage(const QString& title);
    SettingsRows* addSectionCard(QVBoxLayout* page, const QString& title);
    void refreshAppearance();
    void syncPageAppearance(int pageIndex);
    void updateChangedLabels();
    void snapshotFieldDefaults();
    void registerBoundWidget(const char* fieldKey, QWidget* widget, std::function<void()> syncToUi);
    void notifyFieldMutated();
    void showStatus(const QString& text);

    QCheckBox* bindBool(SettingsRows* form, const char* key, const QString& label, bool& field, const QString& rowLabel = {});
    QSpinBox* bindInt(SettingsRows* form, const char* key, const QString& label, int& field, int minVal, int maxVal);
    QLineEdit* bindString(SettingsRows* form, const char* key, const QString& label, std::string& field,
                          bool secret = false, QLineEdit* editor = nullptr);
    QComboBox* bindIntCombo(SettingsRows* form, const char* key, const QString& label, int& field, const IntChoiceList& choices);
    QComboBox* bindStrCombo(SettingsRows* form, const char* key, const QString& label, std::string& field, const StrChoiceList& choices);
    QPushButton* bindColor(SettingsRows* form, const char* key, const QString& label, std::string& field);

    void addHint(SettingsRows*, const QString& text);
    void bindThemeFont(SettingsRows*);
    void bindTrayIcon(SettingsRows*);
    void bindColorMode(SettingsRows*, const char*, const QString&, std::string&, const char*, std::string&);
    QPushButton* colorButton(const char* key, std::string& field);
    void bindBoolCombo(SettingsRows*, const char*, const QString&, bool&, const IntChoiceList&);
    void bindWideSpin(SettingsRows*, const char*, const QString&, int64_t&, int min, int max);
    void bindHotkey(SettingsRows*, const char*, const QString&, std::string&, const std::string& defaults);
    void bindOcrLanguage(SettingsRows*);
    void bindProxy(SettingsRows*);
    void bindIgnoredProcesses(SettingsRows*); void bindShortcutExclusions(SettingsRows*);
    void addCaptureButtonsRow(SettingsRows*); void addMarkButtonsRow(SettingsRows*);
    void addMagnifierFormatsRow(SettingsRows*);
    void bindFlags(SettingsRows*, const char*, const QString&, int&, const IntChoiceList&, bool compact = true);
    void bindMouse(SettingsRows*, const char*, const QString&, int64_t&, const IntChoiceList&, bool);
    void buildSystem();
    void buildTranslation(QVBoxLayout* page);
    void beginConnectivityProbe();
    void cancelConnectivityProbe();
    void showConnectivityResult(const contracts::ConnectivityReport& report);
    void buildAppearance();
    void buildCapture();
    void buildAnnotations();
    void buildPin();
    void buildSaving();
    bool applyPendingSaveEdits();
    void buildShortcuts();
    void applyGlobalShortcuts(contracts::SettingsData candidate, QJsonArray actions, const QString& source = {});
    void addGlobalActionsEditor(SettingsRows* rows);
    void addBuiltinShortcutsEditor(SettingsRows* rows);
    void addWatermarkTemplate(SettingsRows* rows);
    void buildMouse();
    void buildTransfer();

    contracts::SettingsData data_{};
    contracts::SettingsData defaults_{};
    std::unique_ptr<fakes::FakeSettingsStore> fallbackStore_;
    std::unique_ptr<fakes::FakeTranslatorService> fallbackTranslator_;
    std::unique_ptr<fakes::FakeSystemIntegration> fallbackSystem_;
    std::unique_ptr<fakes::FakeUpdateCoordinator> fallbackUpdater_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    contracts::ITranslatorService* translator_ = nullptr;
    bool handlesSystemPreferences_ = true;
    TranslationWorker* translationWorker_ = nullptr;
    std::shared_ptr<std::stop_source> translationProbe_;
    contracts::ISystemIntegration* sysIntegration_ = nullptr;
    contracts::IUpdateCoordinator* updater_ = nullptr;
    contracts::IOcrEngine* ocrEngine_ = nullptr;

    std::unordered_map<std::string, QWidget*> fieldWidgets_;
    std::unordered_map<std::string, QVariant> defaultFieldValues_;
    std::vector<std::function<void()>> syncUiCallbacks_;
    bool loadingUi_ = false;

    SettingsCaption* clientCaption_ = nullptr;
    QWidget* sidebar_ = nullptr;
    QListWidget* navigation_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QString cachedGlassStylesheet_, currentAppearanceKey_;
    QPushButton *restoreBtn_ = nullptr, *probeConnectivityBtn_ = nullptr, *restartAdminBtn_ = nullptr, *checkUpdateBtn_ = nullptr;
    QLabel *updateStatusLbl_ = nullptr, *status_ = nullptr;
    QPointer<MarkToolbarOptionsDialog> activeMarkToolbarDlg_;
    QPointer<ToolbarCustomizerDialog> activeCaptureToolbarDlg_;
    QPointer<ReleaseUpdateProgressDialog> activeUpdateDlg_;
};

}  // namespace swooframe::ui
