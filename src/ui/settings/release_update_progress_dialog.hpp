#pragma once

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QLabel;
class QProgressBar;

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

}  // namespace pixelpin::ui
