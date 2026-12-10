#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <QPointer>
#include <QString>
#include <QWidget>

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/i_translator_service.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "pixelpin/fakes/fake_settings_store.hpp"
#include "pixelpin/fakes/fake_system_and_archive.hpp"
#include "pixelpin/fakes/fake_translator_service.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;

namespace pixelpin::ui {

class ReleaseUpdateProgressDialog final : public GlassDialog {
    Q_OBJECT

public:
    explicit ReleaseUpdateProgressDialog(
        const contracts::ReleaseInfo& releaseInfo,
        contracts::IUpdateCoordinator* coordinator,
        contracts::ISettingsStore* settingsStore = nullptr,
        QWidget* parent = nullptr);

    bool runDownloadAndStage(const QString& destinationFilePath);

    [[nodiscard]] QProgressBar* progressBar() const noexcept { return progressBar_; }
    [[nodiscard]] QLabel* statusLabel() const noexcept { return statusLabel_; }
    [[nodiscard]] QLabel* sha256Badge() const noexcept { return sha256Badge_; }
    [[nodiscard]] bool isSha256Verified() const noexcept { return shaVerified_; }
    [[nodiscard]] bool isStagedForInstall() const noexcept { return staged_; }

signals:
    void updateStaged(const QString& packagePath);
    void updateFailed(const QString& reason);

private:
    contracts::ReleaseInfo release_;
    contracts::IUpdateCoordinator* coordinator_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QLabel* sha256Badge_ = nullptr;
    bool shaVerified_ = false;
    bool staged_ = false;
};

class SettingsDialogShell final : public GlassDialog {
    Q_OBJECT

public:
    using IntChoiceList = std::vector<std::pair<QString, int>>;
    using StrChoiceList = std::vector<std::pair<QString, std::string>>;

    explicit SettingsDialogShell(
        const contracts::SettingsData& initialSettings = {},
        contracts::ISettingsStore* settingsStore = nullptr,
        contracts::ITranslatorService* translatorService = nullptr,
        contracts::ISystemIntegration* systemIntegration = nullptr,
        contracts::IUpdateCoordinator* updateCoordinator = nullptr,
        QWidget* parent = nullptr);

    [[nodiscard]] const contracts::SettingsData& currentSettings() const noexcept { return data_; }
    void applyExternalSettings(const contracts::SettingsData& settings);
    void restoreAllDefaults();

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
    contracts::ConnectivityReport probeTranslationConnectivity();
    contracts::ReleaseInfo triggerUpdateCheck(const QString& currentVersion = QStringLiteral("2.0.0"));
    ReleaseUpdateProgressDialog* openUpdateProgressDialog(const contracts::ReleaseInfo& info);

    [[nodiscard]] QListWidget* navigationList() const noexcept { return navigation_; }
    [[nodiscard]] QStackedWidget* pagesStack() const noexcept { return pages_; }
    [[nodiscard]] QPushButton* restoreDefaultsButton() const noexcept { return restoreBtn_; }
    [[nodiscard]] QPushButton* probeConnectivityButton() const noexcept { return probeConnectivityBtn_; }
    [[nodiscard]] QLabel* connectivityStatusLabel() const noexcept { return connectivityStatusLbl_; }
    [[nodiscard]] QPushButton* restartAdminButton() const noexcept { return restartAdminBtn_; }
    [[nodiscard]] QPushButton* checkUpdateButton() const noexcept { return checkUpdateBtn_; }
    [[nodiscard]] QLabel* updateStatusLabel() const noexcept { return updateStatusLbl_; }

signals:
    void settingsChanged(const contracts::SettingsData& updated);
    void restartAsAdminRequested();
    void checkUpdatesCompleted(const contracts::ReleaseInfo& info);

private:
    QVBoxLayout* addNavigationPage(const QString& navTitle);
    QFormLayout* addSectionCard(QVBoxLayout* pageLayout, const QString& cardTitle);
    void registerBoundWidget(const char* fieldKey, QWidget* widget, std::function<void()> syncToUi);
    void notifyFieldMutated();

    QCheckBox* bindBool(QFormLayout* form, const char* key, const QString& label, bool& field);
    QSpinBox* bindInt(QFormLayout* form, const char* key, const QString& label, int& field, int minVal, int maxVal);
    QLineEdit* bindInt64(QFormLayout* form, const char* key, const QString& label, int64_t& field);
    QLineEdit* bindString(QFormLayout* form, const char* key, const QString& label, std::string& field, bool secret = false);
    QComboBox* bindIntCombo(QFormLayout* form, const char* key, const QString& label, int& field, const IntChoiceList& choices);
    QComboBox* bindStrCombo(QFormLayout* form, const char* key, const QString& label, std::string& field, const StrChoiceList& choices);
    QPushButton* bindColor(QFormLayout* form, const char* key, const QString& label, std::string& field);

    void buildPageGeneralAndCapture();
    void buildPagePinAndMark();
    void buildPageToolbarAndShortcuts();
    void buildPageOcrAndTranslate();
    void buildPageLongshotAndRecord();
    void buildPageSystemProxyUpdate();

    contracts::SettingsData data_{};
    contracts::SettingsData defaults_{};
    std::unique_ptr<fakes::FakeSettingsStore> fallbackStore_;
    std::unique_ptr<fakes::FakeTranslatorService> fallbackTranslator_;
    std::unique_ptr<fakes::FakeSystemIntegration> fallbackSystem_;
    std::unique_ptr<fakes::FakeUpdateCoordinator> fallbackUpdater_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    contracts::ITranslatorService* translator_ = nullptr;
    contracts::ISystemIntegration* sysIntegration_ = nullptr;
    contracts::IUpdateCoordinator* updater_ = nullptr;

    std::unordered_map<std::string, QWidget*> fieldWidgets_;
    std::vector<std::function<void()>> syncUiCallbacks_;
    bool loadingUi_ = false;

    QListWidget* navigation_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QPushButton* restoreBtn_ = nullptr;
    QPushButton* probeConnectivityBtn_ = nullptr;
    QLabel* connectivityStatusLbl_ = nullptr;
    QPushButton* restartAdminBtn_ = nullptr;
    QPushButton* checkUpdateBtn_ = nullptr;
    QLabel* updateStatusLbl_ = nullptr;
    QPointer<ReleaseUpdateProgressDialog> activeUpdateDlg_;
};

}  // namespace pixelpin::ui
