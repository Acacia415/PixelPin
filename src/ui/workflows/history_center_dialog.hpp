#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include <QString>
#include <QThreadPool>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_closed_pin_archive.hpp"
#include "swooframe/fakes/fake_system_and_archive.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;

namespace swooframe::ui {

class HistoryCenterDialog final : public GlassDialog {
    Q_OBJECT

public:
    static constexpr int kPageSize = 24;

    explicit HistoryCenterDialog(
        contracts::IPinArchiveStore* archiveStore = nullptr,
        const QString& glassEffect = QStringLiteral("liquid"),
        QWidget* parent = nullptr);
    ~HistoryCenterDialog() override;

    void setArchiveStore(contracts::IPinArchiveStore* archiveStore);
    [[nodiscard]] contracts::IPinArchiveStore& archiveStore() noexcept { return *store_; }
    [[nodiscard]] const contracts::IPinArchiveStore& archiveStore() const noexcept { return *store_; }

    void refresh();
    bool createPinGroup(const QString& groupId, const QString& displayName);
    bool activatePinGroup(const QString& groupId);
    bool renamePinGroup(const QString& groupId, const QString& name);
    bool clearPinGroup(const QString& groupId);
    bool deletePinGroup(const QString& groupId, std::optional<QString> moveTo = std::nullopt);
    bool moveHistoryPin(const QString& pinId, const QString& groupId);
    [[nodiscard]] QString activeGroupId() const;

    bool restoreSelectedItem();
    bool deleteSelectedItem();
    void stepPage(int delta);

    [[nodiscard]] QComboBox* kindCombo() const noexcept { return kindCombo_; }
    [[nodiscard]] QComboBox* groupCombo() const noexcept { return groupCombo_; }
    [[nodiscard]] QLineEdit* searchEdit() const noexcept { return searchEdit_; }
    [[nodiscard]] QListWidget* gridWidget() const noexcept { return grid_; }
    [[nodiscard]] QLabel* statusLabel() const noexcept { return statusLabel_; }
    [[nodiscard]] QPushButton* restoreButton() const noexcept { return restoreButton_; }
    [[nodiscard]] QPushButton* removeButton() const noexcept { return removeButton_; }
    [[nodiscard]] QPushButton* previousButton() const noexcept { return prevButton_; }
    [[nodiscard]] QPushButton* nextButton() const noexcept { return nextButton_; }
    [[nodiscard]] QPushButton* groupManageButton() const noexcept { return manageButton_; }

signals:
    void pinRestoreRequested(const contracts::PinArchiveItem& item);
    void screenshotPinRequested(const contracts::ImageBuffer& image);
    void activeGroupChanged(const QString& groupId);
    void archiveChanged();
    void groupMembersChanged(const QString& previousGroup, const QString& destination);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    struct PinRow {
        contracts::ClosedPinEntry entry;
        std::optional<contracts::PinArchiveItem> cachedPin;
    };

    void populateGrid();
    void populatePins(const QString& query);
    void rebuildGroupMenu();
    void updateSelectionButtons();
    void populateScreenshots(const QString& query);
    [[nodiscard]] bool pinMode() const;
    void updatePagination(int count);
    [[nodiscard]] bool confirmRemoval(const QString& text);
    void pruneInvalidEntries();
    void cancelThumbnailJobs();
    void queueThumbnail(QListWidgetItem* item, std::function<contracts::ImageBuffer()> read);

    std::unique_ptr<fakes::FakePinArchiveStore> fallbackStore_;
    contracts::IPinArchiveStore* store_ = nullptr;
    int page_ = 0;

    std::unordered_map<std::string, PinRow> pagePins_;
    std::unordered_map<std::string, contracts::ScreenshotHistoryEntry> pageScreenshots_;
    QThreadPool thumbnailPool_;
    std::atomic<uint64_t> gridRevision_{0};

    QComboBox* kindCombo_ = nullptr;
    QComboBox* groupCombo_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QPushButton* manageButton_ = nullptr;
    QMenu* groupMenu_ = nullptr;
    QListWidget* grid_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* prevButton_ = nullptr;
    QPushButton* nextButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* pruneButton_ = nullptr;
    QPushButton* restoreButton_ = nullptr;
};

}  // namespace swooframe::ui
