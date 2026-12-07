"""Client-drawn settings caption for the legacy Windows acrylic compositor."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
import sys

from PySide6.QtCore import QSize, Qt
from PySide6.QtWidgets import QApplication, QHBoxLayout, QLabel, QStyle, QToolButton, QWidget


def needs_client_caption() -> bool:
    app = QApplication.instance()
    return (
        sys.platform == "win32"
        and app is not None
        and app.platformName() == "windows"
        and sys.getwindowsversion().build < 22000
    )


class SettingsCaption(QWidget):
    def __init__(self, window):
        super().__init__(window)
        self.setFixedHeight(34)
        row = QHBoxLayout(self)
        row.setContentsMargins(10, 0, 0, 0)
        row.setSpacing(0)
        self._icon = QLabel(self)
        self._icon.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        self._set_icon(window.windowIcon())
        window.windowIconChanged.connect(self._set_icon)
        row.addWidget(self._icon)
        row.addSpacing(7)
        title = QLabel(window.windowTitle(), self)
        title.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        window.windowTitleChanged.connect(title.setText)
        row.addWidget(title)
        row.addStretch()

        standard = QStyle.StandardPixmap
        minimize = self._button("最小化", standard.SP_TitleBarMinButton, window.showMinimized)
        self.maximize = self._button("最大化", standard.SP_TitleBarMaxButton, self.toggle_maximize)
        close = self._button("关闭", standard.SP_TitleBarCloseButton, window.close)
        for button in (minimize, self.maximize, close):
            row.addWidget(button)

    def _button(self, label, icon, action):
        button = QToolButton(self)
        button.setFixedSize(46, self.height())
        button.setIconSize(QSize(12, 12))
        button.setIcon(self.style().standardIcon(icon))
        button.setAccessibleName(label)
        button.setToolTip(label)
        button.setStyleSheet(
            "QToolButton { background: transparent; border: 0; }"
            "QToolButton:hover, QToolButton:focus { background: rgba(120, 128, 140, 45); }"
        )
        button.clicked.connect(action)
        return button

    def _set_icon(self, icon):
        self._icon.setPixmap(icon.pixmap(QSize(16, 16), self.devicePixelRatioF()))

    def sync_maximize_button(self):
        maximized = self.window().isMaximized()
        standard = QStyle.StandardPixmap
        icon = standard.SP_TitleBarNormalButton if maximized else standard.SP_TitleBarMaxButton
        label = "还原" if maximized else "最大化"
        self.maximize.setIcon(self.style().standardIcon(icon))
        self.maximize.setAccessibleName(label)
        self.maximize.setToolTip(label)

    def toggle_maximize(self):
        window = self.window()
        if window.isMaximized():
            window.showNormal()
        else:
            window.showMaximized()

    def mousePressEvent(self, event):
        handle = self.window().windowHandle()
        if event.button() == Qt.MouseButton.LeftButton and handle and handle.startSystemMove():
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseDoubleClickEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            self.toggle_maximize()
            event.accept()
            return
        super().mouseDoubleClickEvent(event)


def client_resize_hit(message, border: int) -> int:
    """Return a Win32 resize edge for WM_NCHITTEST in physical pixels."""
    point = wintypes.POINT(ctypes.c_short(message.lParam).value, ctypes.c_short(message.lParam >> 16).value)
    rect = wintypes.RECT()
    user32 = ctypes.windll.user32
    handle = wintypes.HWND(message.hWnd)
    if not user32.ScreenToClient(handle, ctypes.byref(point)) or not user32.GetClientRect(handle, ctypes.byref(rect)):
        return 0
    x, y = point.x, point.y
    if not (0 <= x < rect.right and 0 <= y < rect.bottom):
        return 0
    horizontal = 10 if x < border else 11 if x >= rect.right - border else 0
    if y < border:
        return {10: 13, 11: 14}.get(horizontal, 12)  # HTTOPLEFT, HTTOPRIGHT, HTTOP
    if y >= rect.bottom - border:
        return {10: 16, 11: 17}.get(horizontal, 15)  # HTBOTTOMLEFT, HTBOTTOMRIGHT, HTBOTTOM
    return horizontal
