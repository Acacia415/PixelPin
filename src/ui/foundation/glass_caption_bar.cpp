#include "ui/foundation/glass_caption_bar.hpp"

#include <algorithm>
#include <cmath>

#include <QAbstractButton>
#include <QApplication>
#include <QCursor>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QScrollBar>
#include <QToolButton>
#include <QWindow>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace swooframe::ui {

bool needsGlassCaptionForPlatform(const QString& platformName, int osBuild) noexcept {
    return platformName == QStringLiteral("windows") && osBuild > 0;
}

bool needsGlassCaption() noexcept {
    return needsGlassCaptionForPlatform(QGuiApplication::platformName(), queryWindowsBuildNumber());
}

int glassCaptionResizeBorder(qreal dpr) noexcept {
    // Python round() uses ties to even, including 10.5 physical pixels at 175%.
    return std::max(1, static_cast<int>(std::nearbyint(dpr * 6.0)));
}

QIcon buildGlassCaptionIcon(const QString& glyph, const QColor& color) {
    QPixmap pixmap(24, 24);
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    if (glyph == QStringLiteral("min")) {
        painter.drawLine(QPointF(1.5, 6.5), QPointF(10.5, 6.5));
    } else if (glyph == QStringLiteral("max")) {
        painter.drawRoundedRect(QRectF(2.0, 2.0, 8.0, 8.0), 1.0, 1.0);
    } else if (glyph == QStringLiteral("restore")) {
        painter.drawRoundedRect(QRectF(1.8, 3.6, 6.6, 6.6), 0.9, 0.9);
        painter.drawLine(QPointF(3.6, 3.6), QPointF(3.6, 2.0));
        painter.drawLine(QPointF(3.6, 2.0), QPointF(10.2, 2.0));
        painter.drawLine(QPointF(10.2, 2.0), QPointF(10.2, 8.4));
        painter.drawLine(QPointF(10.2, 8.4), QPointF(8.4, 8.4));
    } else {
        painter.drawLine(QPointF(2.0, 2.0), QPointF(10.0, 10.0));
        painter.drawLine(QPointF(10.0, 2.0), QPointF(2.0, 10.0));
    }
    painter.end();
    return QIcon(pixmap);
}

void showNativeWindowSystemMenu(QWidget* window, const QPoint& globalPos) {
#ifdef _WIN32
    if (!window || QGuiApplication::platformName() != QStringLiteral("windows")) return;
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) return;
    HMENU menu = ::GetSystemMenu(hwnd, FALSE);
    if (!menu) return;

    const bool zoomed = ::IsZoomed(hwnd) != FALSE;
    const bool hasMin = (::GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_MINIMIZEBOX) != 0;
    const bool hasMax = (::GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_MAXIMIZEBOX) != 0;
    const bool canSize = hasMax && !zoomed;
    ::EnableMenuItem(menu, SC_RESTORE, MF_BYCOMMAND | (zoomed ? MF_ENABLED : MF_GRAYED));
    ::EnableMenuItem(menu, SC_MOVE, MF_BYCOMMAND | (!zoomed ? MF_ENABLED : MF_GRAYED));
    ::EnableMenuItem(menu, SC_SIZE, MF_BYCOMMAND | (canSize ? MF_ENABLED : MF_GRAYED));
    ::EnableMenuItem(menu, SC_MINIMIZE, MF_BYCOMMAND | (hasMin ? MF_ENABLED : MF_GRAYED));
    ::EnableMenuItem(menu, SC_MAXIMIZE, MF_BYCOMMAND | ((hasMax && !zoomed) ? MF_ENABLED : MF_GRAYED));

    const qreal dpr = window->devicePixelRatioF();
    const int sx = static_cast<int>(std::lround(globalPos.x() * dpr));
    const int sy = static_cast<int>(std::lround(globalPos.y() * dpr));
    const UINT cmd = ::TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, sx, sy, 0, hwnd, nullptr);
    if (cmd != 0) {
        ::PostMessageW(hwnd, WM_SYSCOMMAND, static_cast<WPARAM>(cmd), 0);
    }
#else
    (void)window;
    (void)globalPos;
#endif
}

bool applyGlassFrameWindowStyle(QWidget* window, bool resizable) noexcept {
#ifdef _WIN32
    if (!window || QGuiApplication::platformName() != QStringLiteral("windows")
        || queryWindowsBuildNumber() < 22000) {
        return false;
    }
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) return false;
    LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
    style |= WS_THICKFRAME | WS_SYSMENU;
    if (resizable) style |= WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    else style &= ~(WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    style &= ~WS_CAPTION;
    ::SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return true;
#else
    (void)window;
    (void)resizable;
    return false;
#endif
}

bool handleGlassFrameNativeEvent(
    QWidget* window, QWidget* captionBar, bool resizable,
    const QByteArray& eventType, void* message, qintptr* result) {
#ifdef _WIN32
    if (!window || !captionBar || eventType != "windows_generic_MSG" || !result) return false;
    const auto& msg = *static_cast<const MSG*>(message);
    if (msg.message == WM_NCCALCSIZE && msg.wParam == TRUE && queryWindowsBuildNumber() >= 22000) {
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg.lParam);
        if (::IsZoomed(msg.hwnd)) {
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (const HMONITOR mon = ::MonitorFromWindow(msg.hwnd, MONITOR_DEFAULTTONEAREST);
                mon && ::GetMonitorInfoW(mon, &mi)) {
                params->rgrc[0] = mi.rcWork;
            }
        }
        *result = 0;
        return true;
    }
    if (msg.message == WM_NCHITTEST) {
        const POINT pt{GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam)};
        RECT wr{};
        if (::GetWindowRect(msg.hwnd, &wr) && ::PtInRect(&wr, pt)) {
            const qreal dpr = std::max<qreal>(1.0, window->devicePixelRatioF());
            if (resizable && !window->isMaximized()) {
                const int border = glassCaptionResizeBorder(dpr);
                const int edge = std::max(2, static_cast<int>(std::lround(dpr * 2.0)));
                const bool left = pt.x < wr.left + border;
                const bool right = pt.x >= wr.right - border;
                const bool top = pt.y < wr.top + border;
                const bool bottom = pt.y >= wr.bottom - border;
                auto hitsScrollbar = [&]() {
                    const QPoint local(static_cast<int>(std::floor((pt.x - wr.left) / dpr)),
                                       static_cast<int>(std::floor((pt.y - wr.top) / dpr)));
                    for (QWidget* hit = window->childAt(local); hit && hit != window; hit = hit->parentWidget()) {
                        if (qobject_cast<QScrollBar*>(hit)) return true;
                    }
                    return false;
                };
                if (top) { *result = left ? HTTOPLEFT : (right ? HTTOPRIGHT : HTTOP); return true; }
                if (bottom && (left || right)) { *result = left ? HTBOTTOMLEFT : HTBOTTOMRIGHT; return true; }
                if (bottom) {
                    if (pt.y < wr.bottom - edge && hitsScrollbar()) { *result = HTCLIENT; return true; }
                    *result = HTBOTTOM;
                    return true;
                }
                if (left) { *result = HTLEFT; return true; }
                if (right) {
                    if (pt.x < wr.right - edge && hitsScrollbar()) { *result = HTCLIENT; return true; }
                    *result = HTRIGHT;
                    return true;
                }
            }
            if (captionBar->isVisible()) {
                const int capH = static_cast<int>(std::lround(captionBar->height() * dpr));
                if (pt.y < wr.top + capH) {
                    const QPoint local(static_cast<int>(std::floor((pt.x - wr.left) / dpr)),
                                       static_cast<int>(std::floor((pt.y - wr.top) / dpr)));
                    QWidget* hit = captionBar->childAt(local);
                    while (hit && hit != captionBar) {
                        if (qobject_cast<QAbstractButton*>(hit)) {
                            *result = HTCLIENT;
                            return true;
                        }
                        hit = hit->parentWidget();
                    }
                    *result = HTCAPTION;
                    return true;
                }
            }
        }
    }
    if (msg.message == WM_NCRBUTTONUP && msg.wParam == HTCAPTION) {
        showNativeWindowSystemMenu(window, QCursor::pos());
        *result = 0;
        return true;
    }
#else
    (void)window; (void)captionBar; (void)resizable; (void)eventType; (void)message; (void)result;
#endif
    return false;
}

GlassCaptionBar::GlassCaptionBar(QWidget* window, bool showMinMaxButtons)
    : QWidget(window), window_(window), showMinMaxButtons_(showMinMaxButtons) {
    setObjectName(QStringLiteral("glassCaptionBar"));
    setFixedHeight(34);
    setAutoFillBackground(false);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 0, 0);
    row->setSpacing(0);

    iconLabel_ = new QLabel(this);
    iconLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    iconLabel_->setStyleSheet(QStringLiteral("background: transparent;"));
    const auto updateIcon = [this](const QIcon& value) {
        const QIcon effective = value.isNull() ? QApplication::windowIcon() : value;
        if (effective.isNull()) {
            iconLabel_->clear();
            iconLabel_->setFixedSize(0, 0);
        } else {
            iconLabel_->setFixedSize(16, 16);
            iconLabel_->setPixmap(effective.pixmap(QSize(16, 16), devicePixelRatioF()));
        }
    };
    updateIcon(window_->windowIcon());
    connect(window_, &QWidget::windowIconChanged, this, updateIcon);
    row->addWidget(iconLabel_);
    row->addSpacing(7);

    titleLabel_ = new QLabel(window_->windowTitle(), this);
    titleLabel_->setObjectName(QStringLiteral("glassCaptionTitle"));
    titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    titleLabel_->setStyleSheet(QStringLiteral("background: transparent; font-size: 13px;"));
    connect(window_, &QWidget::windowTitleChanged, titleLabel_, &QLabel::setText);
    row->addWidget(titleLabel_);
    row->addStretch(1);

    const auto makeButton = [this, row](const QString& label, bool isClose) {
        auto* button = new QToolButton(this);
        button->setFixedSize(46, height());
        button->setIconSize(QSize(12, 12));
        button->setToolTip(label);
        button->setAccessibleName(label);
        button->setFocusPolicy(Qt::NoFocus);
        if (isClose) {
            button->setObjectName(QStringLiteral("glassCaptionCloseButton"));
            button->setStyleSheet(QStringLiteral(
                "QToolButton { background: transparent; border: 0; }"
                "QToolButton:hover, QToolButton:focus { background: #c42b1c; }"
                "QToolButton:pressed { background: #a82417; }"));
            button->installEventFilter(this);
        } else {
            button->setStyleSheet(QStringLiteral(
                "QToolButton { background: transparent; border: 0; }"
                "QToolButton:hover, QToolButton:focus { background: rgba(120,128,140,45); }"
                "QToolButton:pressed { background: rgba(120,128,140,75); }"));
        }
        row->addWidget(button);
        return button;
    };

    if (showMinMaxButtons_) {
        minimizeButton_ = makeButton(QStringLiteral("最小化"), false);
        maximizeButton_ = makeButton(QStringLiteral("最大化"), false);
        connect(minimizeButton_, &QToolButton::clicked, window_, &QWidget::showMinimized);
        connect(maximizeButton_, &QToolButton::clicked, this, &GlassCaptionBar::toggleMaximize);
    }
    closeButton_ = makeButton(QStringLiteral("关闭"), true);
    connect(closeButton_, &QToolButton::clicked, window_, &QWidget::close);

    syncTheme();
}

void GlassCaptionBar::syncMaximizeButton() {
    if (!maximizeButton_ || !window_) return;
    const bool maximized = window_->isMaximized();
    const QString label = maximized ? QStringLiteral("还原") : QStringLiteral("最大化");
    const auto tokens = resolveWidgetSurfaceTokens(this);
    maximizeButton_->setIcon(buildGlassCaptionIcon(maximized ? QStringLiteral("restore") : QStringLiteral("max"), tokens.iconPrimary));
    maximizeButton_->setToolTip(label);
    maximizeButton_->setAccessibleName(label);
}

void GlassCaptionBar::syncTheme() {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    if (titleLabel_) {
        titleLabel_->setStyleSheet(QStringLiteral("color: %1; background: transparent; font-size: 13px;")
                                       .arg(colorToCssRgba(tokens.textPrimary)));
    }
    if (minimizeButton_) {
        minimizeButton_->setIcon(buildGlassCaptionIcon(QStringLiteral("min"), tokens.iconPrimary));
    }
    syncMaximizeButton();
    updateCloseButtonIcon(closeHovered_);
}

void GlassCaptionBar::updateCloseButtonIcon(bool hovered) {
    if (!closeButton_) return;
    const auto tokens = resolveWidgetSurfaceTokens(this);
    const QColor glyphColor = hovered ? QColor(Qt::white) : tokens.iconPrimary;
    closeButton_->setIcon(buildGlassCaptionIcon(QStringLiteral("close"), glyphColor));
}

bool GlassCaptionBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == closeButton_ && event) {
        if (event->type() == QEvent::Enter || event->type() == QEvent::FocusIn) {
            closeHovered_ = true;
            updateCloseButtonIcon(true);
        } else if (event->type() == QEvent::Leave || event->type() == QEvent::FocusOut) {
            closeHovered_ = false;
            updateCloseButtonIcon(false);
        }
    }
    return QWidget::eventFilter(watched, event);
}

void GlassCaptionBar::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event && (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::PaletteChange)) {
        syncTheme();
    }
}

void GlassCaptionBar::toggleMaximize() {
    if (!window_ || !showMinMaxButtons_) return;
    if (window_->isMaximized()) window_->showNormal();
    else window_->showMaximized();
}

void GlassCaptionBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        showNativeWindowSystemMenu(window_, event->globalPosition().toPoint());
        event->accept();
        return;
    }
    auto* handle = window_ ? window_->windowHandle() : nullptr;
    if (event->button() == Qt::LeftButton && handle && handle->startSystemMove()) {
        event->accept();
    } else {
        QWidget::mousePressEvent(event);
    }
}

void GlassCaptionBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (showMinMaxButtons_ && event->button() == Qt::LeftButton) {
        toggleMaximize();
        event->accept();
    } else {
        QWidget::mouseDoubleClickEvent(event);
    }
}

}  // namespace swooframe::ui
