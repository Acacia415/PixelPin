#include "ui/pin/pin_window_chrome.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_title_bar.hpp"

#include <cmath>

#include <QApplication>
#include <QEvent>
#include <QScreen>
#include <QStringList>
#include <QWindow>

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#endif

namespace pixelpin::ui {

void PinWindow::setTranslationStatus(const QString& text) {
    translationStatus_ = text;
    updateStateTooltip();
}

void PinWindow::updateStateTooltip() {
    QStringList states;
    if (thumbnail_.collapsed) states.append(QStringLiteral("缩略图"));
    if (viewport_.locked) states.append(QStringLiteral("已锁定"));
    if (viewport_.clickThrough) states.append(QStringLiteral("鼠标穿透"));
    QString text;
    if (!translationStatus_.isEmpty()) text = translationStatus_ + u'\n';
    text += QStringLiteral("缩放 %1% · 透明度 %2%")
        .arg(QString::number(std::nearbyint(viewport_.zoom * 100.0), 'f', 0)).arg(viewport_.opacityPercent);
    if (!states.isEmpty()) text += QStringLiteral(" · ") + states.join(QStringLiteral(" / "));
    text += QStringLiteral(
        "\n边框拖拽等比缩放 · 滚轮缩放 · Ctrl+滚轮透明度"
        "\n双击关闭 · Shift+双击缩略图 · Ctrl+L 锁定 · Ctrl+T 鼠标穿透");
    setToolTip(text);
}

void applyPinTopmost(QWidget& window, bool topmost) {
#ifdef _WIN32
    if (QApplication::platformName() == QStringLiteral("windows") && window.internalWinId()) {
        // Synchronize the platform flags while retaining the QWidget's native window.
        if (auto* nativeWindow = window.windowHandle();
            nativeWindow && nativeWindow->flags().testFlag(Qt::WindowStaysOnTopHint) != topmost) {
            nativeWindow->setFlag(Qt::WindowStaysOnTopHint, topmost);
        }
        const auto hwnd = reinterpret_cast<HWND>(window.internalWinId());
        const bool current = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (current != topmost) {
            SetWindowPos(hwnd, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
        }
        return;
    }
#endif
    if (window.windowFlags().testFlag(Qt::WindowStaysOnTopHint) == topmost) return;
    const bool wasVisible = window.isVisible();
    window.setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
    if (wasVisible) window.show();
}

void PinWindow::syncWindowChrome() {
    if (closed_) return;
#ifdef _WIN32
    const bool windowsGui = QApplication::platformName() == QStringLiteral("windows");
    const auto previousNative = windowsGui ? reinterpret_cast<HWND>(internalWinId()) : nullptr;
    constexpr LONG_PTR taskbarMask = WS_EX_APPWINDOW | WS_EX_TOOLWINDOW;
    const LONG_PTR previousTaskbar = previousNative ? GetWindowLongPtrW(previousNative, GWL_EXSTYLE) & taskbarMask : 0;
#endif
    applyPinTopmost(*this, viewport_.topmost);
#ifdef _WIN32
    if (!windowsGui || !internalWinId()) return;
    const auto native = reinterpret_cast<HWND>(internalWinId());
    const LONG_PTR current = GetWindowLongPtrW(native, GWL_EXSTYLE);
    const bool showInTaskbar = !viewport_.topmost && settings_.pin_show_taskbar_when_unpinned;
    const LONG_PTR desired = showInTaskbar ? ((current & ~LONG_PTR(WS_EX_TOOLWINDOW)) | WS_EX_APPWINDOW)
                                          : ((current & ~LONG_PTR(WS_EX_APPWINDOW)) | WS_EX_TOOLWINDOW);
    if (desired == current && (desired & taskbarMask) == previousTaskbar) return;
    if (desired != current) SetWindowLongPtrW(native, GWL_EXSTYLE, desired);
    if (!isVisible()) return;

    static constexpr CLSID clsidTaskbarList{0x56FDF344, 0xFD6D, 0x11D0, {0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90}};
    static constexpr IID iidTaskbarList{0x56FDF342, 0xFD6D, 0x11D0, {0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90}};
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ITaskbarList* taskbar = nullptr;
    if (SUCCEEDED(CoCreateInstance(clsidTaskbarList, nullptr, CLSCTX_INPROC_SERVER, iidTaskbarList,
                                  reinterpret_cast<void**>(&taskbar))) && taskbar) {
        if (SUCCEEDED(taskbar->HrInit())) {
            if (showInTaskbar) taskbar->AddTab(native);
            else taskbar->DeleteTab(native);
        }
        taskbar->Release();
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
#endif
}

void PinWindow::setAlwaysOnTop(bool topmost, bool interactive) {
    const bool changed = viewport_.topmost != topmost;
    viewport_.topmost = topmost;
    syncWindowChrome();
    if (!changed) return;
    if (topmost) {
        dismissTaskbarPrompt();
    } else if (interactive) {
        promptTaskbarIcon();
    }
    syncAuxiliaryBars();
    if (interactive) showPinTip(topmost ? QStringLiteral("窗口置顶") : QStringLiteral("取消窗口置顶"));
    emit stateChanged();
}

void PinWindow::syncAuxiliaryBars() {
    if (auto* bar = findChild<PinTitleBar*>(QStringLiteral("pinTitleBar"), Qt::FindDirectChildrenOnly)) bar->sync();
    if (markup_) markup_->syncToolbarPlacement();
    syncPinTip();
    if (viewport_.clickThrough && isVisible() && settings_.pin_through_toolbar) {
        if (penetrationBar_.isNull()) penetrationBar_ = new PinPenetrationBar(this);
        penetrationBar_->syncFromPin();
        penetrationBar_->adjustSize();
        const QRect gcr = globalContentRect();
        QScreen* scr = QApplication::screenAt(gcr.center());
        if (!scr) scr = screen();
        if (!scr) scr = QApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
        penetrationBar_->move(placePenetrationBar(gcr, penetrationBar_->size(), avail));
        if (!penetrationBar_->isVisible()) penetrationBar_->show();
        penetrationBar_->raise();
    } else if (!penetrationBar_.isNull()) {
        penetrationBar_->hide();
    }
}

void PinWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (shadowFrame_ < 0) {
        shadowFrame_ = 0;
        shadowTimer_.start();
    }
    syncWindowChrome();
    syncAuxiliaryBars();
}

void PinWindow::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (!isVisible()) {
        PinMultiSelection::instance().remove(*this);
        syncAuxiliaryBars();
    }
}

void PinWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange || event->type() == QEvent::PaletteChange) update();
    if (event->type() == QEvent::WindowStateChange) syncAuxiliaryBars();
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        const auto mods = settings_.pin_mouse_multi_select & 0xFFFF0000;
        const bool holding = mods && (QApplication::queryKeyboardModifiers().toInt() & mods) == mods;
        PinMultiSelection::instance().recordActive(*this, holding);
    }
}

void PinWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    archiveDirty_ = true;
    syncAuxiliaryBars();
}

void PinWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    syncPinTip();
}

}  // namespace pixelpin::ui
