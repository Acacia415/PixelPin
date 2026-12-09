#include "ui/desktop/fixed_toolbar_widget.hpp"

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QScreen>

#include "ui/foundation/dwm_glass_helper.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace pixelpin::ui {

namespace {

constexpr Qt::WindowFlags kFixedBarFlags =
    Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
    | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint;

class FixedToolbarCloseButton final : public QToolButton {
public:
    explicit FixedToolbarCloseButton(FixedToolbarWidget* owner)
        : QToolButton(owner), owner_(owner) {
        setAccessibleName(QStringLiteral("关闭菜单"));
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        if (!owner_ || !owner_->isHeaderHovered()) return;
        const QRect glyph = owner_->toolbarLayout().closeGlyph.translated(-pos()).adjusted(3, 3, -3, -3);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(underMouse() ? QStringLiteral("#ee5555") : QStringLiteral("#888888")),
                      2.0, Qt::SolidLine, Qt::SquareCap, Qt::BevelJoin));
        p.drawLine(glyph.topLeft(), glyph.bottomRight());
        p.drawLine(glyph.topRight(), glyph.bottomLeft());
    }
    void enterEvent(QEnterEvent* event) override { if (owner_) owner_->update(); update(); QToolButton::enterEvent(event); }
    void leaveEvent(QEvent* event) override { if (owner_) owner_->update(); update(); QToolButton::leaveEvent(event); }

private:
    FixedToolbarWidget* owner_ = nullptr;
};

QPixmap renderFixedToolbarShadow(const FixedToolbarLayout& layout, qreal ratio) {
    const qreal safeRatio = std::max(1.0, ratio);
    QImage image(
        static_cast<int>(std::ceil(layout.size.width() * safeRatio)),
        static_cast<int>(std::ceil(layout.size.height() * safeRatio)),
        QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(safeRatio);
    image.fill(Qt::transparent);

    QPainterPath path;
    path.addRoundedRect(QRectF(layout.body), 12.0, 12.0);
    QGraphicsScene scene;
    auto* item = scene.addPath(path, QPen(Qt::NoPen), QBrush(Qt::white));
    auto* effect = new QGraphicsDropShadowEffect();
    effect->setOffset(0.0, 0.0);
    effect->setBlurRadius(16.0 * safeRatio);
    effect->setColor(QColor(0, 0, 0, 60));
    item->setGraphicsEffect(effect);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF bounds(0.0, 0.0, layout.size.width(), layout.size.height());
    scene.render(&painter, bounds, bounds, Qt::IgnoreAspectRatio);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    painter.fillPath(path, Qt::transparent);
    painter.end();
    scene.clear();
    return QPixmap::fromImage(image);
}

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

FixedToolbarWidget::FixedToolbarWidget(QWidget* parent)
    : QWidget(parent, kFixedBarFlags) {
    setObjectName(QStringLiteral("fixedDesktopToolbar"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);

    grip_ = new FloatingBallWidget(this, true);
    connect(grip_, &FloatingBallWidget::positionChanged, this, &FixedToolbarWidget::positionChanged);
    connect(grip_, &FloatingBallWidget::contextMenuRequested, this, &FixedToolbarWidget::contextMenuRequested);

    closeButton_ = new FixedToolbarCloseButton(this);
    connect(closeButton_, &QToolButton::clicked, this, [this]() {
        emit closeRequested(mapToGlobal(layout_.closeGlyph.bottomRight()));
    });

    setActionKeys({QStringLiteral("screenshot"), QStringLiteral("pin"), QStringLiteral("delayScreenshot")}, true);
}

void FixedToolbarWidget::setGlassEffect(const QString& effect) {
    if (effect_ != effect) {
        effect_ = effect;
        grip_->setGlassEffect(effect);
        update();
    }
}

void FixedToolbarWidget::setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton) {
    for (auto* btn : buttons_) {
        btn->hide();
        btn->deleteLater();
    }
    buttons_.clear();
    moreButton_ = nullptr;

    QStringList full = alwaysShowKeys;
    if (includeMoreButton) {
        full.push_back(QStringLiteral("__more__"));
    }
    for (const QString& key : full) {
        auto* btn = new DesktopActionButton(key, this);
        btn->setProperty("fixedToolbarIcon", true);
        if (key == QStringLiteral("__more__")) {
            moreButton_ = btn;
            btn->installEventFilter(this);
            connect(btn, &QToolButton::clicked, this, [this]() {
                emit moreRequested(mapToGlobal(layout_.moreAnchor()), layout_.body.translated(pos()));
            });
        } else {
            connect(btn, &QToolButton::clicked, this, [this, key]() { emit actionRequested(key); });
        }
        buttons_.push_back(btn);
    }

    layout_ = computeFixedToolbarLayout(static_cast<int>(buttons_.size()));
    setFixedSize(layout_.size);
    grip_->setGeometry(layout_.grip);
    grip_->show();
    for (std::size_t i = 0; i < buttons_.size() && i < layout_.buttons.size(); ++i) {
        buttons_[i]->setGeometry(layout_.buttons[i]);
        buttons_[i]->show();
    }
    closeButton_->setGeometry(layout_.closeHit);
    closeButton_->show();
    closeButton_->raise();
    cachedShadow_ = QPixmap();
    update();
}

QPixmap FixedToolbarWidget::ensureShadowPixmap() {
    const qreal dpr = std::max(1.0, devicePixelRatioF());
    if (cachedShadow_.isNull() || cachedShadowSize_ != size() || std::abs(cachedShadowDpr_ - dpr) > 1e-3) {
        cachedShadow_ = renderFixedToolbarShadow(layout_, dpr);
        cachedShadowSize_ = size();
        cachedShadowDpr_ = dpr;
    }
    return cachedShadow_;
}

void FixedToolbarWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(layout_.closeSensor, QColor(0, 0, 0, 1));
    painter.restore();

    painter.drawPixmap(0, 0, ensureShadowPixmap());
    const QRectF body(layout_.body);
    QPainterPath clip;
    clip.addRoundedRect(body, 12.0, 12.0);
    painter.save();
    painter.setClipPath(clip);
    const QRectF material = body.adjusted(-1.0, -1.0, 1.0, 1.0);
    paintGlass(painter, material, effect_, 12.0, false);
    painter.setClipRect(layout_.grip, Qt::IntersectClip);
    paintGlass(painter, material, effect_, 12.0, true);
    painter.restore();
}

void FixedToolbarWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    applyNativeBackdrop(this, QStringLiteral("solid"));
}

void FixedToolbarWidget::enterEvent(QEnterEvent* event) {
    headerHovered_ = true;
    update();
    closeButton_->update();
    QWidget::enterEvent(event);
}

void FixedToolbarWidget::leaveEvent(QEvent* event) {
    headerHovered_ = false;
    update();
    closeButton_->update();
    QWidget::leaveEvent(event);
}

void FixedToolbarWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        emit contextMenuRequested(event->globalPosition().toPoint());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

bool FixedToolbarWidget::eventFilter(QObject* watched, QEvent* event) {
    if (watched == moreButton_ && moreButton_ && event->type() == QEvent::Enter) {
        emit moreRequested(mapToGlobal(layout_.moreAnchor()), layout_.body.translated(pos()));
    }
    return QWidget::eventFilter(watched, event);
}

DesktopEntryController::DesktopEntryController(const contracts::SettingsData& initialSettings, QObject* parent)
    : QObject(parent), settings_(initialSettings) {
    ball_ = std::make_unique<FloatingBallWidget>(nullptr, false);
    fixedBar_ = std::make_unique<FixedToolbarWidget>(nullptr);
    morePanel_ = std::make_unique<DesktopMorePanel>(fixedBar_.get(), QString::fromStdString(settings_.glass_effect));

    ball_->setDockAllowedCallback([this]() {
        return hiddenReasons_.empty() && settings_.desktop_toolbar_mode == 0
            && !ball_->isHovered() && !ball_->isDragging()
            && (!ball_->drawer() || !ball_->drawer()->isVisible())
            && !morePanel_->isVisible();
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
    connect(morePanel_.get(), &DesktopMorePanel::adjustRequested, this, &DesktopEntryController::configurationRequested);

    envTimer_ = new QTimer(this);
    envTimer_->setInterval(3000);
    connect(envTimer_, &QTimer::timeout, this, &DesktopEntryController::probeNativeEnvironment);

    applySettings(initialSettings);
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
