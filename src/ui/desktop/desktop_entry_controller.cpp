#include "ui/desktop/fixed_toolbar_widget.hpp"

#include <algorithm>

#include <QApplication>
#include <QDateTime>
#include <QGuiApplication>
#include <QDialog>
#include <QMenu>
#include <QScreen>

#include "ui/desktop/desktop_popups.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace pixelpin::ui {
namespace {

#ifdef _WIN32
QString queryForegroundProcessPath(bool* outIsFullscreen, const QRect& screenPhysical) {
    if (outIsFullscreen) *outIsFullscreen = false;
    const HWND fg = ::GetForegroundWindow();
    if (!fg) return {};
    DWORD pid = 0;
    ::GetWindowThreadProcessId(fg, &pid);
    if (pid == 0 || pid == ::GetCurrentProcessId()) return {};
    RECT wr{};
    if (outIsFullscreen && ::GetWindowRect(fg, &wr) && screenPhysical.isValid()) {
        wchar_t cls[64]{};
        ::GetClassNameW(fg, cls, 63);
        const QString clsName = QString::fromWCharArray(cls);
        if (clsName != QStringLiteral("Shell_TrayWnd") && clsName != QStringLiteral("Shell_SecondaryTrayWnd")) {
            *outIsFullscreen = (QRect(wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top) == screenPhysical);
        }
    }
    QString path;
    if (HANDLE hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[2048]{};
        DWORD len = 2047;
        if (::QueryFullProcessImageNameW(hProc, 0, buf, &len)) path = QString::fromWCharArray(buf, static_cast<int>(len));
        ::CloseHandle(hProc);
    }
    return path;
}
#endif

}  // namespace

DesktopEntryController::DesktopEntryController(const contracts::SettingsData& initialSettings, QObject* parent,
                                               const contracts::ISettingsStore* stateStore)
    : QObject(parent), stateStore_(stateStore), settings_(initialSettings) {
    ball_ = std::make_unique<FloatingBallWidget>(nullptr, false);
    fixedBar_ = std::make_unique<FixedToolbarWidget>(nullptr);
    morePanel_ = std::make_unique<DesktopMorePanel>(fixedBar_.get(), QString::fromStdString(settings_.glass_effect));

    ball_->setDockAllowedCallback([this]() {
        return hiddenReasons_.empty() && settings_.desktop_toolbar_mode == 0
            && !ball_->isHovered() && !ball_->isDragging()
            && (!ball_->drawer() || !ball_->drawer()->isVisible())
            && !morePanel_->isVisible() && !activeMenu_ && !closeConfirmation_;
    });

    connect(ball_.get(), &FloatingBallWidget::idleTimeoutTriggered, this, [this]() {
        if (QScreen* sc = QApplication::screenAt(ball_->geometry().center())) {
            ball_->dockToWorkArea(sc->availableGeometry());
        } else if (QScreen* primary = QApplication::primaryScreen()) {
            ball_->dockToWorkArea(primary->availableGeometry());
        }
    });
    connect(ball_.get(), &FloatingBallWidget::actionRequested, this, &DesktopEntryController::actionRequested);
    connect(ball_.get(), &FloatingBallWidget::filesDroppedForPin, this, &DesktopEntryController::filesDroppedForPin);
    connect(ball_.get(), &FloatingBallWidget::imageDroppedForPin, this, &DesktopEntryController::imageDroppedForPin);
    connect(ball_.get(), &FloatingBallWidget::moreRequested, this, [this](const QPoint& anchor) {
        const QRect area = QApplication::primaryScreen() ? QApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1920, 1080);
        const QRect avoid = ball_->drawer() ? ball_->drawer()->geometry() : ball_->geometry();
        morePanel_->showAt(anchor, area, avoid);
    });

    connect(fixedBar_.get(), &FixedToolbarWidget::actionRequested, this, &DesktopEntryController::actionRequested);
    connect(fixedBar_.get(), &FixedToolbarWidget::moreRequested, this, [this](const QPoint& anchor, const QRect& avoid) {
        const QRect area = QApplication::primaryScreen() ? QApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1920, 1080);
        morePanel_->showAt(anchor, area, avoid);
    });
    connect(morePanel_.get(), &DesktopMorePanel::actionRequested, this, &DesktopEntryController::actionRequested);
    connect(morePanel_.get(), &DesktopMorePanel::adjustRequested, this, &DesktopEntryController::customizationRequested);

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

void DesktopEntryController::syncVisibility() {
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
    if (settings_.desktop_toolbar_mode == 2 || QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        return;
    }
#ifdef _WIN32
    QScreen* sc = QApplication::primaryScreen();
    const QRect phys = sc ? sc->geometry() : QRect();
    bool isFs = false;
    const QString proc = queryForegroundProcessPath(&isFs, phys);
    evaluateEnvironmentState(isFs, proc);
#endif
}

}  // namespace pixelpin::ui
