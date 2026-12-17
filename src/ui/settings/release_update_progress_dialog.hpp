#pragma once

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QLabel;
class QProgressBar;
class QPushButton;

namespace swooframe::ui {

[[nodiscard]] QString currentReleaseVersion();
[[nodiscard]] QLabel* createVersionLabel(QWidget* parent);
void showReleaseNotice(const QString& message, bool success = true);

class ReleaseUpdateProgressDialog final : public GlassDialog {
    Q_OBJECT

public:
    explicit ReleaseUpdateProgressDialog(
        const contracts::ReleaseInfo& releaseInfo,
        contracts::IUpdateCoordinator* coordinator,
        contracts::ISettingsStore* settingsStore = nullptr,
        QWidget* parent = nullptr);

    void presentOffer(bool installed, bool verified);
    void setProgress(const contracts::UpdateProgress& progress);
    void syncAppearance();
    bool runDownloadAndStage(const QString& destinationFilePath);

    [[nodiscard]] QProgressBar* progressBar() const noexcept { return progressBar_; }
    [[nodiscard]] QLabel* statusLabel() const noexcept { return statusLabel_; }
    [[nodiscard]] QLabel* sha256Badge() const noexcept { return sha256Badge_; }
    [[nodiscard]] bool isSha256Verified() const noexcept { return shaVerified_; }
    [[nodiscard]] bool isStagedForInstall() const noexcept { return staged_; }

signals:
    void deferred();
    void updateStaged(const QString& packagePath);
    void updateFailed(const QString& reason);

protected:
    void onGlassAppearanceChanged() override;

private:
    QLabel* heading_ = nullptr;
    QLabel* details_ = nullptr;
    QPushButton* primary_ = nullptr;
    QPushButton* secondary_ = nullptr;
    contracts::ReleaseInfo release_;
    contracts::IUpdateCoordinator* coordinator_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QLabel* sha256Badge_ = nullptr;
    bool shaVerified_ = false;
    bool staged_ = false;
};

}  // namespace swooframe::ui
