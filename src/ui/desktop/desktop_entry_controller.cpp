#include "ui/desktop/fixed_toolbar_widget.hpp"

#include <algorithm>

#include <QApplication>
#include <QDateTime>
#include <QGuiApplication>
#include <QDialog>
#include <QMenu>
#include <QScreen>

#include "ui/desktop/desktop_popups.hpp"
#include "ui/desktop/desktop_native_environment.hpp"

namespace swooframe::ui {

DesktopEntryController::DesktopEntryController(const contracts::SettingsData& initialSettings, QObject* parent,
                                               const contracts::ISettingsStore* stateStore)
    : QObject(parent), stateStore_(stateStore), settings_(initialSettings) {
    ball_ = std::make_unique<FloatingBallWidget>(nullptr, false);
    fixedBar_ = std::make_unique<FixedToolbarWidget>(nullptr);
    morePanel_ = std::make_unique<DesktopMorePanel>(fixedBar_.get(), QString::fromStdString(settings_.glass_effect));
    auto* drawer = ball_->drawer();

    moreButtonLeaveTimer_.setSingleShot(true);
    moreButtonLeaveTimer_.setInterval(100);
    connect(&moreButtonLeaveTimer_, &QTimer::timeout, this, [this] {
        if (!morePanel_->isPointerInside()) morePanel_->hide();
    });

    ball_->setDockAllowedCallback([this]() {
        return hiddenReasons_.empty() && settings_.desktop_toolbar_mode == 0
            && !ball_->isHovered() && !ball_->isDragging()
            && (!ball_->drawer() || !ball_->drawer()->isVisible())
            && !morePanel_->isVisible() && !activeMenu_ && !closeConfirmation_;
    });
    ball_->setDrawerRetentionCallback([this] {
        return morePanel_->isVisible() || retainsDesktopInteraction();
    });

    connect(ball_.get(), &FloatingBallWidget::idleTimeoutTriggered, this, [this]() {
        if (QScreen* sc = QApplication::screenAt(ball_->geometry().center())) {
            ball_->dockToWorkArea(sc->availableGeometry());
        } else if (QScreen* primary = QApplication::primaryScreen()) {
            ball_->dockToWorkArea(primary->availableGeometry());
        }
    });
    connect(ball_.get(), &FloatingBallWidget::actionRequested, this, &DesktopEntryController::activateDesktopAction);
    connect(ball_.get(), &FloatingBallWidget::filesDroppedForPin, this, &DesktopEntryController::filesDroppedForPin);
    connect(ball_.get(), &FloatingBallWidget::imageDroppedForPin, this, &DesktopEntryController::imageDroppedForPin);
    connect(ball_.get(), &FloatingBallWidget::moreRequested, this, [this, drawer](const QPoint& anchor) {
        showMoreAt(anchor, drawer->geometry(), drawer);
    });

    connect(fixedBar_.get(), &FixedToolbarWidget::actionRequested, this, &DesktopEntryController::activateDesktopAction);
    connect(fixedBar_.get(), &FixedToolbarWidget::moreRequested, this, [this](const QPoint& anchor, const QRect& avoid) {
        showMoreAt(anchor, avoid, fixedBar_.get());
    });
    const auto scheduleMoreClose = [this] { if (morePanel_->isVisible()) moreButtonLeaveTimer_.start(); };
    connect(drawer, &FloatingBallDrawer::moreLeft, this, scheduleMoreClose);
    connect(fixedBar_.get(), &FixedToolbarWidget::moreLeft, this, scheduleMoreClose);
    connect(drawer, &FloatingBallDrawer::moreClicked, morePanel_.get(), &QWidget::hide);
    connect(fixedBar_.get(), &FixedToolbarWidget::moreClicked, morePanel_.get(), &QWidget::hide);
    connect(drawer, &FloatingBallDrawer::drawerHidden, this, [this] {
        ++hoverEpoch_;
        moreButtonLeaveTimer_.stop();
        if (settings_.desktop_toolbar_mode == 0) morePanel_->hide();
    });
    connect(morePanel_.get(), &DesktopMorePanel::panelEntered, this, [this, drawer] {
        moreButtonLeaveTimer_.stop();
        if (settings_.desktop_toolbar_mode == 0 && drawer->isVisible() && ball_->isVisible()) {
            ball_->cancelDrawerCollapse();
            ball_->setToolActive(true);
        }
    });
    connect(morePanel_.get(), &DesktopMorePanel::panelLeft, this, [this, drawer] {
        const auto epoch = hoverEpoch_;
        QTimer::singleShot(50, this, [this, drawer, epoch] {
            if (epoch == hoverEpoch_ && settings_.desktop_toolbar_mode == 0 && drawer->isVisible() &&
                !drawer->isPointerInside() && !morePanel_->isPointerInside() && !retainsDesktopInteraction())
                ball_->setToolActive(false);
        });
    });
    connect(morePanel_.get(), &DesktopMorePanel::panelClosed, this, [this, drawer] {
        moreButtonLeaveTimer_.stop();
        auto* more = settings_.desktop_toolbar_mode == 0 ? drawer->moreButton() : fixedBar_->moreButton();
        if (more) more->setDown(false);
        if (settings_.desktop_toolbar_mode == 0) ball_->scheduleDrawerCollapse();
    });
    connect(morePanel_.get(), &DesktopMorePanel::actionRequested, this, &DesktopEntryController::activateDesktopAction);
    connect(morePanel_.get(), &DesktopMorePanel::adjustRequested, this, [this] {
        if (settings_.desktop_toolbar_mode == 0) ball_->retractDrawer();
        emit customizationRequested();
    });

    const auto openMenu = [this](const QPoint& point) { showDesktopMenu(point, false); };
    const auto openCloseMenu = [this](const QPoint& point) { showDesktopMenu(point, true); };
    connect(ball_.get(), &FloatingBallWidget::contextMenuRequested, this, openMenu);
    connect(fixedBar_.get(), &FixedToolbarWidget::contextMenuRequested, this, openMenu);
    connect(morePanel_.get(), &DesktopMorePanel::contextMenuRequested, this, openMenu);
    connect(ball_.get(), &FloatingBallWidget::closeRequested, this, openCloseMenu);
    connect(fixedBar_.get(), &FixedToolbarWidget::closeRequested, this, openCloseMenu);
    connect(ball_.get(), &FloatingBallWidget::positionChanged, this,
            [this](const QPoint& point) { savePosition(0, point); });
    connect(fixedBar_.get(), &FixedToolbarWidget::positionChanged, this,
            [this](const QPoint& point) { savePosition(1, point); });

    const auto reposition = [this] { QTimer::singleShot(0, this, &DesktopEntryController::repositionOnDisplayChange); };
    const auto watchScreen = [this, reposition](QScreen* screen) {
        connect(screen, &QScreen::geometryChanged, this, reposition);
        connect(screen, &QScreen::availableGeometryChanged, this, reposition);
    };
    for (auto* screen : QApplication::screens()) watchScreen(screen);
    connect(qApp, &QGuiApplication::screenAdded, this, [watchScreen, reposition](QScreen* screen) {
        watchScreen(screen);
        reposition();
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, reposition);

    envTimer_ = new QTimer(this);
    envTimer_->setInterval(3000);
    connect(envTimer_, &QTimer::timeout, this, &DesktopEntryController::probeNativeEnvironment);

    hiddenUntil_ = std::max<qint64>(0, readDesktopState().value("hidden_until_ms").toInteger());
    if (hiddenUntil_ > QDateTime::currentMSecsSinceEpoch()) hiddenReasons_.insert(QStringLiteral("today"));
    applySettings(initialSettings);
    restorePosition(settings_.desktop_toolbar_mode);
    envTimer_->start();
}

DesktopEntryController::~DesktopEntryController() {
    envTimer_->stop();
    moreButtonLeaveTimer_.stop();
    if (morePanel_) morePanel_->hide();
    if (fixedBar_) fixedBar_->hide();
    if (ball_) ball_->hide();
}

void DesktopEntryController::applySettings(const contracts::SettingsData& settings) {
    const int oldMode = settings_.desktop_toolbar_mode;
    const auto previous = activeWindow()->geometry();
    if (oldMode != settings.desktop_toolbar_mode) {
        ball_->resetDocking(false);
    }
    settings_ = settings;
    groups_ = parseDesktopActionGroups(
        QString::fromStdString(settings_.desktop_always_show),
        QString::fromStdString(settings_.desktop_more),
        QString::fromStdString(settings_.desktop_always_hide));

    const QString glass = QString::fromStdString(settings_.glass_effect);
    ball_->setGlassEffect(glass);
    ball_->setIdleOpacityPercent(settings_.desktop_idle_opacity);
    ball_->setActionKeys(groups_.alwaysShow, true);

    fixedBar_->setGlassEffect(glass);
    fixedBar_->setActionKeys(groups_.alwaysShow, true);

    morePanel_->setGlassEffect(glass);
    morePanel_->setActionKeys(groups_.more);

    if (!settings_.desktop_hide_fullscreen) {
        hiddenReasons_.erase(QStringLiteral("fullscreen"));
    }
    if (QString::fromStdString(settings_.desktop_hide_processes).trimmed().isEmpty()) {
        hiddenReasons_.erase(QStringLiteral("process"));
    }
    if (oldMode != settings_.desktop_toolbar_mode)
        restorePosition(settings_.desktop_toolbar_mode, oldMode == 2 ? QRect{} : previous);
    setHiddenReason(QStringLiteral("screenshot"), captureActive_ && settings_.desktop_hide_screenshot);
    syncVisibility();
}

void DesktopEntryController::setCaptureActive(bool active) {
    captureActive_ = active;
    setHiddenReason(QStringLiteral("screenshot"), active && settings_.desktop_hide_screenshot);
}

void DesktopEntryController::setHiddenReason(const QString& reason, bool hidden) {
    const bool had = hiddenReasons_.contains(reason);
    hidden ? (void)hiddenReasons_.insert(reason) : (void)hiddenReasons_.erase(reason);
    if (had != hidden) syncVisibility();
}

bool DesktopEntryController::hasHiddenReason(const QString& reason) const { return hiddenReasons_.contains(reason); }

bool DesktopEntryController::isEffectivelyVisible() const noexcept {
    return hiddenReasons_.empty() && (settings_.desktop_toolbar_mode == 0 || settings_.desktop_toolbar_mode == 1);
}

void DesktopEntryController::evaluateEnvironmentState(bool fullscreenActive, const QString& foregroundProcessPath) {
    setHiddenReason(QStringLiteral("fullscreen"), fullscreenActive && settings_.desktop_hide_fullscreen);
    setHiddenReason(QStringLiteral("process"),
                    processMatchesHidePatterns(foregroundProcessPath, QString::fromStdString(settings_.desktop_hide_processes)));
}

void DesktopEntryController::setHistoryEntryEnabled(bool enabled) { morePanel_->setHistoryEntryEnabled(enabled); }

void DesktopEntryController::showMoreAt(const QPoint& anchor, const QRect& avoid, QWidget* owner) {
    if (!isEffectivelyVisible() || !owner->isVisible()) return;
    moreButtonLeaveTimer_.stop();
    const auto* screen = QApplication::screenAt(anchor);
    if (!screen) screen = owner->screen();
    const auto area = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
    morePanel_->setOwnerWindow(owner);
    morePanel_->showAt(anchor, area, avoid);
}

void DesktopEntryController::activateDesktopAction(const QString& key) {
    morePanel_->hide();
    if (settings_.desktop_toolbar_mode == 0) ball_->retractDrawer();
    emit actionRequested(key);
}

bool DesktopEntryController::retainsDesktopInteraction() const {
    return activeMenu_ || closeConfirmation_ ||
        std::ranges::any_of(ball_->drawer()->buttons(), [](const auto* button) { return button->isDown(); });
}

void DesktopEntryController::syncVisibility() {
    ++hoverEpoch_;
    moreButtonLeaveTimer_.stop();
    ball_->cancelDrawerCollapse();
    morePanel_->hide();
    if (!hiddenReasons_.empty() || settings_.desktop_toolbar_mode == 2) {
        ball_->hide();
        fixedBar_->hide();
        return;
    }
    if (settings_.desktop_toolbar_mode == 0) {
        fixedBar_->hide();
        ball_->show();
    } else if (settings_.desktop_toolbar_mode == 1) {
        ball_->hide();
        fixedBar_->show();
        fixedBar_->raise();
    } else {
        ball_->hide();
        fixedBar_->hide();
    }
}

void DesktopEntryController::probeNativeEnvironment() {
    updateSnooze();
    if (settings_.desktop_toolbar_mode == 2 || QGuiApplication::platformName() == QStringLiteral("offscreen") ||
        qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION")) return;
    const bool checkProcess = !QString::fromStdString(settings_.desktop_hide_processes).trimmed().isEmpty();
    const auto state = queryDesktopEnvironment(*activeWindow(), settings_.desktop_hide_fullscreen, checkProcess);
    evaluateEnvironmentState(state.fullscreen, state.foregroundProcess);
}

}  // namespace swooframe::ui
