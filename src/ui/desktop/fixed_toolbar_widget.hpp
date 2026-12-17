#pragma once

#include <memory>
#include <set>
#include <vector>

#include <QImage>
#include <QJsonObject>
#include <QPointer>
#include <QObject>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

#include "swooframe/contracts/settings_data.hpp"
#include "ui/desktop/floating_ball_widget.hpp"

class QDialog;
class QMenu;
namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

class FixedToolbarWidget final : public QWidget {
    Q_OBJECT

public:
    explicit FixedToolbarWidget(QWidget* parent = nullptr);

    void setGlassEffect(const QString& effect);
    void setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton = true);

    [[nodiscard]] const FixedToolbarLayout& toolbarLayout() const noexcept { return layout_; }
    [[nodiscard]] FloatingBallWidget* gripWidget() const noexcept { return grip_; }
    [[nodiscard]] const std::vector<DesktopActionButton*>& actionButtons() const noexcept { return buttons_; }
    [[nodiscard]] DesktopActionButton* moreButton() const noexcept { return moreButton_; }
    [[nodiscard]] QToolButton* closeButton() const noexcept { return closeButton_; }
    [[nodiscard]] bool isHeaderHovered() const noexcept { return headerHovered_; }

signals:
    void actionRequested(const QString& key);
    void moreRequested(const QPoint& anchorGlobalPos, const QRect& avoidGlobalRect);
    void moreLeft();
    void moreClicked();
    void positionChanged(const QPoint& newPos);
    void contextMenuRequested(const QPoint& globalPos);
    void closeRequested(const QPoint& globalPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QPixmap ensureShadowPixmap();

    QString effect_ = QStringLiteral("liquid");
    FixedToolbarLayout layout_{};
    FloatingBallWidget* grip_ = nullptr;
    QToolButton* closeButton_ = nullptr;
    std::vector<DesktopActionButton*> buttons_;
    DesktopActionButton* moreButton_ = nullptr;
    QPixmap cachedShadow_;
    QSize cachedShadowSize_;
    qreal cachedShadowDpr_ = 0.0;
    bool headerHovered_ = false;
};

class DesktopEntryController final : public QObject {
    Q_OBJECT

public:
    explicit DesktopEntryController(
        const contracts::SettingsData& initialSettings = {}, QObject* parent = nullptr,
        const contracts::ISettingsStore* stateStore = nullptr);
    ~DesktopEntryController() override;

    void applySettings(const contracts::SettingsData& settings);
    [[nodiscard]] const contracts::SettingsData& settings() const noexcept { return settings_; }

    void setCaptureActive(bool active);
    void setHiddenReason(const QString& reason, bool hidden);
    [[nodiscard]] bool hasHiddenReason(const QString& reason) const;
    [[nodiscard]] bool isEffectivelyVisible() const noexcept;

    void evaluateEnvironmentState(bool fullscreenActive, const QString& foregroundProcessPath);
    void setHistoryEntryEnabled(bool enabled);
    bool restoreTools();

    [[nodiscard]] FloatingBallWidget* floatingBall() const noexcept { return ball_.get(); }
    [[nodiscard]] FixedToolbarWidget* fixedToolbar() const noexcept { return fixedBar_.get(); }
    [[nodiscard]] DesktopMorePanel* morePanel() const noexcept { return morePanel_.get(); }

signals:
    void actionRequested(const QString& actionKey);
    void settingsUpdated(const contracts::SettingsData& updated);
    void configurationRequested();
    void customizationRequested();
    void stateSaveFailed(const QString& message);
    void filesDroppedForPin(const QStringList& filePaths);
    void imageDroppedForPin(const QImage& image);

private:
    void syncVisibility();
    void probeNativeEnvironment();
    void updateSnooze();
    void hideForToday();
    void savePosition(int mode, const QPoint& point);
    void restorePosition(int mode, const QRect& previousGeometry = {});
    void repositionOnDisplayChange();
    [[nodiscard]] QJsonObject readDesktopState() const;
    bool writeDesktopState(const QString& key, const QJsonValue& value);
    QWidget* activeWindow() const;
    void showMoreAt(const QPoint& anchor, const QRect& avoid, QWidget* owner);
    void activateDesktopAction(const QString& key);
    [[nodiscard]] bool retainsDesktopInteraction() const;
    void showDesktopMenu(const QPoint& globalPos, bool closeMenu);
    void requestPermanentClose();
    const contracts::ISettingsStore* stateStore_;
    qint64 hiddenUntil_ = 0;
    QPointer<QMenu> activeMenu_;
    QPointer<QDialog> closeConfirmation_;

    contracts::SettingsData settings_{};
    DesktopActionGroups groups_{};
    std::set<QString> hiddenReasons_;
    bool captureActive_ = false;
    quint64 hoverEpoch_ = 0;
    QTimer moreButtonLeaveTimer_;

    std::unique_ptr<FloatingBallWidget> ball_;
    std::unique_ptr<FixedToolbarWidget> fixedBar_;
    std::unique_ptr<DesktopMorePanel> morePanel_;
    QTimer* envTimer_ = nullptr;
};

}  // namespace swooframe::ui
