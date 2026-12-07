"""Independent frosted-glass surfaces with documented Windows DWM / Acrylic blur."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import sys

import numpy as np
from PySide6.QtCore import QPoint, QRect, QRectF, Qt
from PySide6.QtGui import (
    QColor,
    QImage,
    QLinearGradient,
    QPainter,
    QPainterPath,
    QPalette,
    QPen,
    QRadialGradient,
)
from PySide6.QtWidgets import QApplication, QDialog, QFrame, QWidget

from ui.theme import DEFAULT_THEME_COLOR, derive_accent_tokens

try:
    import cv2
except Exception:  # pragma: no cover - optional runtime fallback
    cv2 = None

_WM_ENTERSIZEMOVE = 0x0231
_WM_EXITSIZEMOVE = 0x0232


GLASS_STYLE_TEMPLATE = """
QDialog#glassDialog {background:transparent;}
QWidget {color:#202020; font-size:14px;}
QLabel {background:transparent;}
QLineEdit, QComboBox, QSpinBox, QTextBrowser {background:__CONTROL_BG__;
    color:#202020; border:1px solid __CONTROL_BORDER__; border-radius:5px; padding:5px 8px;}
QComboBox {padding-right:24px;}
QDialog#glassDialog QSpinBox {padding-right:24px;}
QDialog#glassDialog QSpinBox::up-button {subcontrol-origin:border;
    subcontrol-position:top right; width:18px; margin:1px 1px 0 0; border:0; background:transparent;}
QDialog#glassDialog QSpinBox::down-button {subcontrol-origin:border;
    subcontrol-position:bottom right; width:18px; margin:0 1px 1px 0; border:0; background:transparent;}
QDialog#glassDialog QSpinBox::up-arrow {image:url("__SPIN_UP__"); width:8px; height:5px;}
QDialog#glassDialog QSpinBox::down-arrow {image:url("__SPIN_DOWN__"); width:8px; height:5px;}
QPushButton {background:__CONTROL_BG__; color:#202020; border:1px solid __CONTROL_BORDER__;
    border-radius:5px; padding:6px 12px;}
QPushButton:hover {background:__HOVER_BG__; border-color:__ACCENT__;}
QPushButton:disabled {color:#999; background:rgba(245,245,245,190);}
QComboBox QAbstractItemView {background:white; color:#202020; selection-background-color:__SELECTED_BG__;
    selection-color:#202020;}
QCheckBox {background:transparent; spacing:7px;}
QScrollArea, QStackedWidget {background:transparent; border:0;}
QScrollArea > QWidget > QWidget {background:transparent;}
QListWidget#settingsNavigation {background:__NAV_BG__; border:0; outline:0; padding:0;}
QListWidget#settingsNavigation::item {padding:8px 7px; border-radius:6px; margin:3px 0 3px 6px;}
QListWidget#settingsNavigation::item:hover {background:__HOVER_BG__;}
QListWidget#settingsNavigation::item:selected {background:__ACCENT__; color:white;}
QWidget#settingsSidebar {background:__SIDEBAR_BG__; border-right:1px solid __SIDEBAR_BORDER__;}
QFrame#settingsSeparator {background:__SEP_BG__; border:0; margin-left:8px; margin-right:8px;}
QPushButton#restoreSettings {background:#ff666b; color:white; border:0; padding:6px 3px;}
QPushButton#restoreSettings:hover {background:#ff8085;}
"""
GLASS_STYLE_TEMPLATE = GLASS_STYLE_TEMPLATE.replace(
    "__SPIN_UP__", (Path(__file__).parent / "icons" / "spin-up.svg").as_posix()
)
GLASS_STYLE_TEMPLATE = GLASS_STYLE_TEMPLATE.replace(
    "__SPIN_DOWN__", (Path(__file__).parent / "icons" / "spin-down.svg").as_posix()
)

DARK_GLASS_STYLE_TEMPLATE = """
QDialog#glassDialog {background:transparent;}
QWidget {color:#e8eaed; font-size:14px;}
QLabel {background:transparent;}
QLineEdit, QComboBox, QSpinBox, QTextBrowser {background:__DARK_CONTROL_BG__;
    color:#e8eaed; border:1px solid __DARK_CONTROL_BORDER__; border-radius:5px; padding:5px 8px;}
QComboBox {padding-right:24px;}
QDialog#glassDialog QSpinBox {padding-right:24px;}
QDialog#glassDialog QSpinBox::up-button {subcontrol-origin:border;
    subcontrol-position:top right; width:18px; margin:1px 1px 0 0; border:0; background:transparent;}
QDialog#glassDialog QSpinBox::down-button {subcontrol-origin:border;
    subcontrol-position:bottom right; width:18px; margin:0 1px 1px 0; border:0; background:transparent;}
QDialog#glassDialog QSpinBox::up-arrow {image:url("__SPIN_UP__"); width:8px; height:5px;}
QDialog#glassDialog QSpinBox::down-arrow {image:url("__SPIN_DOWN__"); width:8px; height:5px;}
QPushButton {background:__DARK_CONTROL_BG__; color:#e8eaed; border:1px solid __DARK_CONTROL_BORDER__;
    border-radius:5px; padding:6px 12px;}
QPushButton:hover {background:__HOVER_BG__; border-color:__ACCENT__;}
QPushButton:disabled {color:#757980; background:#242528;}
QComboBox QAbstractItemView {background:#242528; color:#e8eaed; selection-background-color:__SELECTED_BG__;
    selection-color:#ffffff;}
QCheckBox {background:transparent; spacing:7px;}
QScrollArea, QStackedWidget {background:transparent; border:0;}
QScrollArea > QWidget > QWidget {background:transparent;}
QListWidget#settingsNavigation {background:__DARK_NAV_BG__; border:0; outline:0; padding:0;}
QListWidget#settingsNavigation::item {padding:8px 7px; border-radius:6px; margin:3px 0 3px 6px; color:#e8eaed;}
QListWidget#settingsNavigation::item:hover {background:__HOVER_BG__;}
QListWidget#settingsNavigation::item:selected {background:__ACCENT__; color:white;}
QWidget#settingsSidebar {background:__DARK_SIDEBAR_BG__; border-right:1px solid __DARK_SIDEBAR_BORDER__;}
QFrame#settingsSeparator {background:__DARK_SEP_BG__; border:0; margin-left:8px; margin-right:8px;}
QPushButton#restoreSettings {background:#d95358; color:white; border:0; padding:6px 3px;}
QPushButton#restoreSettings:hover {background:#e8666b;}
"""
DARK_GLASS_STYLE_TEMPLATE = DARK_GLASS_STYLE_TEMPLATE.replace(
    "__SPIN_UP__", (Path(__file__).parent / "icons" / "spin-up.svg").as_posix()
)
DARK_GLASS_STYLE_TEMPLATE = DARK_GLASS_STYLE_TEMPLATE.replace(
    "__SPIN_DOWN__", (Path(__file__).parent / "icons" / "spin-down.svg").as_posix()
)


def _is_frosted_effect(effect: str | None) -> bool:
    return str(effect or "liquid") != "solid"


def _current_app_dark(explicit: bool | None) -> bool:
    if explicit is not None:
        return bool(explicit)
    app = QApplication.instance()
    return bool(app.property("effectiveDarkMode")) if app is not None else False


def glass_stylesheet(
    accent_color: str | QColor | None = None,
    *,
    dark: bool | None = None,
    effect: str = "liquid",
) -> str:
    if accent_color is None:
        app = QApplication.instance()
        accent_color = (
            app.palette().color(QPalette.ColorRole.Highlight)
            if app is not None
            else DEFAULT_THEME_COLOR
        )
    is_dark = _current_app_dark(dark)
    frosted = _is_frosted_effect(effect)
    tokens = derive_accent_tokens(accent_color, dark=is_dark)
    template = DARK_GLASS_STYLE_TEMPLATE if is_dark else GLASS_STYLE_TEMPLATE
    rendered = (
        template.replace("__ACCENT__", tokens["accent"])
        .replace("__HOVER_BG__", tokens["hover_bg"])
        .replace("__SELECTED_BG__", tokens["selected_bg"])
    )
    if is_dark:
        return (
            rendered.replace("__DARK_CONTROL_BG__", "rgba(44,46,52,192)" if frosted else "rgba(44,45,49,255)")
            .replace("__DARK_CONTROL_BORDER__", "rgba(255,255,255,34)" if frosted else "#44474e")
            .replace("__DARK_NAV_BG__", "transparent" if frosted else "#242528")
            .replace("__DARK_SIDEBAR_BG__", "rgba(36,37,40,148)" if frosted else "#242528")
            .replace("__DARK_SIDEBAR_BORDER__", "rgba(255,255,255,26)" if frosted else "#36383e")
            .replace("__DARK_SEP_BG__", "rgba(255,255,255,22)" if frosted else "#36383e")
        )
    return (
        rendered.replace("__CONTROL_BG__", "rgba(255,255,255,208)" if frosted else "rgba(255,255,255,255)")
        .replace("__CONTROL_BORDER__", "rgba(0,0,0,26)" if frosted else "#dcdcdc")
        .replace("__NAV_BG__", "transparent" if frosted else "white")
        .replace("__SIDEBAR_BG__", "rgba(255,255,255,134)" if frosted else "white")
        .replace("__SIDEBAR_BORDER__", "rgba(255,255,255,180)" if frosted else "#eaeaea")
        .replace("__SEP_BG__", "rgba(0,0,0,18)" if frosted else "#eaeaea")
    )


GLASS_STYLE = glass_stylesheet(DEFAULT_THEME_COLOR, dark=False, effect="liquid")


def paint_glass(painter, rect, effect="liquid", radius=16, card=False, *, dark: bool | None = None):
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    is_dark = _current_app_dark(dark)
    frosted = _is_frosted_effect(effect)
    r = max(0.0, float(radius))
    area = QRectF(rect) if r <= 0.0 else QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5)

    base = QLinearGradient(area.topLeft(), area.bottomRight())
    if not frosted:
        if is_dark:
            c0 = 40 if card else 30
            c1 = 36 if card else 26
            base.setColorAt(0, QColor(c0, c0 + 1, c0 + 4, 255))
            base.setColorAt(1, QColor(c1, c1 + 1, c1 + 4, 255))
            painter.setPen(QPen(QColor(80, 86, 98, 90 if card else 120), 1))
        else:
            base.setColorAt(0, QColor(255, 255, 255, 255))
            base.setColorAt(
                1,
                QColor(255 if card else 243, 255 if card else 243, 255 if card else 243, 255),
            )
            painter.setPen(QPen(QColor(218, 226, 236, 65 if card else 110), 1))
        painter.setBrush(base)
        if r <= 0.0:
            painter.fillRect(area, base)
        else:
            painter.drawRoundedRect(area, r, r)
        painter.restore()
        return

    # Unified frosted-glass ("毛玻璃") layered translucency + 1px specular highlight rim
    if is_dark:
        if card:
            base.setColorAt(0.0, QColor(48, 51, 58, 176))
            base.setColorAt(1.0, QColor(38, 41, 48, 158))
            outer_pen = QPen(QColor(15, 17, 22, 110), 1.0)
        else:
            base.setColorAt(0.0, QColor(30, 32, 38, 146))
            base.setColorAt(1.0, QColor(24, 26, 32, 134))
            outer_pen = QPen(QColor(70, 76, 88, 95), 1.0)
    else:
        if card:
            base.setColorAt(0.0, QColor(255, 255, 255, 172))
            base.setColorAt(0.55, QColor(253, 254, 255, 156))
            base.setColorAt(1.0, QColor(248, 250, 253, 144))
            outer_pen = QPen(QColor(150, 162, 178, 72), 1.0)
        else:
            base.setColorAt(0.0, QColor(250, 251, 253, 118))
            base.setColorAt(1.0, QColor(242, 245, 250, 106))
            outer_pen = QPen(QColor(185, 195, 210, 88), 1.0)

    painter.setPen(Qt.PenStyle.NoPen if r <= 0.0 else outer_pen)
    painter.setBrush(base)
    if r <= 0.0:
        painter.fillRect(area, base)
    else:
        painter.drawRoundedRect(area, r, r)

    clip = QPainterPath()
    if r <= 0.0:
        clip.addRect(area)
    else:
        clip.addRoundedRect(area, r, r)
    painter.setClipPath(clip)

    glow = QRadialGradient(area.topLeft(), max(area.width(), area.height()) * 0.85)
    if is_dark:
        glow.setColorAt(0.0, QColor(255, 255, 255, 18 if card else 12))
        glow.setColorAt(1.0, QColor(255, 255, 255, 0))
    else:
        glow.setColorAt(0.0, QColor(255, 255, 255, 58 if card else 36))
        glow.setColorAt(1.0, QColor(255, 255, 255, 0))
    painter.fillRect(area, glow)

    if r > 0.0 and area.width() > 4.0 and area.height() > 4.0:
        sheen = QLinearGradient(area.topLeft(), area.bottomRight())
        if is_dark:
            sheen.setColorAt(0.0, QColor(255, 255, 255, 62 if card else 42))
            sheen.setColorAt(0.45, QColor(255, 255, 255, 18))
            sheen.setColorAt(1.0, QColor(255, 255, 255, 32 if card else 20))
        else:
            sheen.setColorAt(0.0, QColor(255, 255, 255, 232 if card else 195))
            sheen.setColorAt(0.45, QColor(255, 255, 255, 105))
            sheen.setColorAt(1.0, QColor(255, 255, 255, 165 if card else 125))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.setPen(QPen(sheen, 1.0))
        inner = area.adjusted(1.0, 1.0, -1.0, -1.0)
        painter.drawRoundedRect(inner, max(1.0, r - 1.0), max(1.0, r - 1.0))
    painter.restore()


def _gaussian_blur_qimage_patch(src_patch: QImage) -> QImage:
    if src_patch.isNull() or src_patch.width() < 2 or src_patch.height() < 2:
        return src_patch
    orig_w, orig_h = src_patch.width(), src_patch.height()
    small_w = max(2, round(orig_w * 0.25))
    small_h = max(2, round(orig_h * 0.25))
    small = src_patch.convertToFormat(QImage.Format.Format_RGBA8888).scaled(
        small_w,
        small_h,
        Qt.AspectRatioMode.IgnoreAspectRatio,
        Qt.TransformationMode.SmoothTransformation,
    )
    if cv2 is not None:
        ptr = small.bits()
        arr = np.frombuffer(ptr, dtype=np.uint8).reshape((small.height(), small.bytesPerLine() // 4, 4))
        cropped = arr[:, :small_w, :].copy()
        blurred = cv2.GaussianBlur(cropped, (0, 0), sigmaX=4.2, sigmaY=4.2)
        blurred_qimg = QImage(
            blurred.data,
            small_w,
            small_h,
            small_w * 4,
            QImage.Format.Format_RGBA8888,
        ).copy()
    else:
        tiny = small.scaled(
            max(1, small_w // 3),
            max(1, small_h // 3),
            Qt.AspectRatioMode.IgnoreAspectRatio,
            Qt.TransformationMode.SmoothTransformation,
        )
        blurred_qimg = tiny
    return blurred_qimg.scaled(
        orig_w,
        orig_h,
        Qt.AspectRatioMode.IgnoreAspectRatio,
        Qt.TransformationMode.SmoothTransformation,
    )


def paint_frosted_overlay_panel(
    painter: QPainter,
    widget: QWidget,
    local_rect: QRect | QRectF,
    effect: str = "liquid",
    radius: float = 9.0,
    *,
    dark: bool | None = None,
) -> None:
    """Paint a frosted-glass floating toolbar panel, sampling & Gaussian-blurring static overlay canvas when present."""
    target = QRectF(local_rect)
    if target.isEmpty():
        return
    if _is_frosted_effect(effect):
        overlay = widget.parentWidget()
        while overlay is not None and not hasattr(overlay, "frame"):
            overlay = overlay.parentWidget()
        frame = getattr(overlay, "frame", None) if overlay is not None else None
        base_img: QImage | None = getattr(frame, "image", None) if frame is not None else None
        if overlay is not None and isinstance(base_img, QImage) and not base_img.isNull():
            ov_tl = widget.mapTo(overlay, QPoint(round(target.left()), round(target.top())))
            ov_w = max(1, overlay.width())
            ov_h = max(1, overlay.height())
            sx = base_img.width() / ov_w
            sy = base_img.height() / ov_h
            src_rect = QRect(
                round(ov_tl.x() * sx),
                round(ov_tl.y() * sy),
                max(2, round(target.width() * sx)),
                max(2, round(target.height() * sy)),
            ).intersected(base_img.rect())
            if src_rect.width() >= 2 and src_rect.height() >= 2:
                cache_key = (
                    int(base_img.cacheKey()),
                    src_rect.x(),
                    src_rect.y(),
                    src_rect.width(),
                    src_rect.height(),
                )
                cached = getattr(widget, "_frosted_patch_cache", None)
                if not isinstance(cached, dict):
                    cached = {}
                    setattr(widget, "_frosted_patch_cache", cached)
                blurred_patch = cached.get(cache_key)
                if blurred_patch is None:
                    pad = max(12, round(24 * sx))
                    padded = src_rect.adjusted(-pad, -pad, pad, pad).intersected(base_img.rect())
                    blurred_full = _gaussian_blur_qimage_patch(base_img.copy(padded))
                    sub_rect = QRect(
                        src_rect.x() - padded.x(),
                        src_rect.y() - padded.y(),
                        src_rect.width(),
                        src_rect.height(),
                    ).intersected(blurred_full.rect())
                    blurred_patch = blurred_full.copy(sub_rect)
                    if len(cached) >= 8:
                        cached.clear()
                    cached[cache_key] = blurred_patch
                painter.save()
                painter.setRenderHint(QPainter.RenderHint.Antialiasing)
                painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
                clip = QPainterPath()
                area = target.adjusted(0.5, 0.5, -0.5, -0.5)
                clip.addRoundedRect(area, radius, radius)
                painter.setClipPath(clip)
                painter.drawImage(area, blurred_patch)
                painter.restore()
    paint_glass(painter, target, effect, radius=radius, card=True, dark=dark)


def _apply_win32_accent_blur(handle: int, enabled: bool, *, is_dark: bool) -> bool:
    try:
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        setter = getattr(user32, "SetWindowCompositionAttribute", None)
        if setter is None:
            return False

        class AccentPolicy(ctypes.Structure):
            _fields_ = [
                ("AccentState", ctypes.c_int),
                ("AccentFlags", ctypes.c_uint),
                ("GradientColor", ctypes.c_uint),
                ("AnimationId", ctypes.c_int),
            ]

        class WindowCompositionAttribData(ctypes.Structure):
            _fields_ = [
                ("Attrib", ctypes.c_int),
                ("pvData", ctypes.c_void_p),
                ("cbData", ctypes.c_size_t),
            ]

        setter.argtypes = [ctypes.c_void_p, ctypes.POINTER(WindowCompositionAttribData)]
        setter.restype = ctypes.c_int
        if not enabled:
            policy = AccentPolicy(0, 0, 0, 0)
            data = WindowCompositionAttribData(19, ctypes.cast(ctypes.byref(policy), ctypes.c_void_p), ctypes.sizeof(policy))
            return bool(setter(handle, ctypes.byref(data)))

        # GradientColor is 0xAABBGGRR; non-zero alpha activates Win10/11 Gaussian Acrylic blur.
        tint = 0x3824201E if is_dark else 0x22FCFBF9
        for accent_state in (4, 3):  # 4 = ACCENT_ENABLE_ACRYLICBLURBEHIND, 3 = ACCENT_ENABLE_BLURBEHIND
            policy = AccentPolicy(accent_state, 2, tint if accent_state == 4 else 0, 0)
            data = WindowCompositionAttribData(
                19,
                ctypes.cast(ctypes.byref(policy), ctypes.c_void_p),
                ctypes.sizeof(policy),
            )
            if setter(handle, ctypes.byref(data)):
                return True
        return False
    except (OSError, AttributeError):
        return False


def apply_native_backdrop(widget, effect, *, dark: bool | None = None, themed_caption: bool = False):
    app = QApplication.instance()
    if os.name != "nt" or app is None or app.platformName() == "offscreen":
        return False
    is_dark = _current_app_dark(dark)
    frosted = _is_frosted_effect(effect)
    try:
        dwm = ctypes.WinDLL("dwmapi", use_last_error=True)
        setter = dwm.DwmSetWindowAttribute
        setter.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint]
        setter.restype = ctypes.c_long
        handle = int(widget.winId())

        class Margins(ctypes.Structure):
            _fields_ = [(name, ctypes.c_int) for name in ("left", "right", "top", "bottom")]

        extend = dwm.DwmExtendFrameIntoClientArea
        extend.argtypes = [ctypes.c_void_p, ctypes.POINTER(Margins)]
        extend.restype = ctypes.c_long

        for attribute, value in ((33, 2), (20, 1 if is_dark else 0)):
            native = ctypes.c_int(value)
            setter(handle, attribute, ctypes.byref(native), ctypes.sizeof(native))

        is_frameless = bool(widget.windowFlags() & Qt.WindowType.FramelessWindowHint)
        if themed_caption and not is_frameless:
            caption_color = QColor("#1e1e20" if is_dark else "#f3f3f3")
            text_color = QColor("#e8eaed" if is_dark else "#202020")
            # Windows 11 uses COLORREF (0x00BBGGRR) for caption and caption text colors.
            for attribute, color in ((35, caption_color), (36, text_color)):
                native = ctypes.c_uint32(color.red() | (color.green() << 8) | (color.blue() << 16))
                if setter(handle, attribute, ctypes.byref(native), ctypes.sizeof(native)) < 0:
                    break

        if not frosted:
            _apply_win32_accent_blur(handle, False, is_dark=is_dark)
            margins = Margins(0, 0, 0, 0)
            extend(handle, ctypes.byref(margins))
            none_backdrop = ctypes.c_int(1)  # DWMSBT_NONE
            setter(handle, 38, ctypes.byref(none_backdrop), ctypes.sizeof(none_backdrop))
            return True

        if not is_frameless:
            _apply_win32_accent_blur(handle, False, is_dark=is_dark)
            # DWMSBT_TRANSIENTWINDOW (3) = real-time Gaussian Desktop Acrylic on Win11 22H2+
            acrylic_backdrop = ctypes.c_int(3)
            if setter(handle, 38, ctypes.byref(acrylic_backdrop), ctypes.sizeof(acrylic_backdrop)) >= 0:
                margins = Margins(-1, -1, -1, -1)
                extend(handle, ctypes.byref(margins))
                return True
            # Legacy Acrylic must compose against the ordinary native frame.
            margins = Margins(0, 0, 0, 0)
            extend(handle, ctypes.byref(margins))
        return _apply_win32_accent_blur(handle, True, is_dark=is_dark)
    except (OSError, AttributeError):
        return False


class GlassDialog(QDialog):
    _themed_caption = False
    _pause_legacy_blur_during_move = False

    def __init__(self, parent=None, effect="liquid", accent_color=None, *, dark: bool | None = None):
        super().__init__(parent)
        self.effect = effect
        self.dark = dark
        self._legacy_blur_paused = False
        self._accent_color = accent_color
        self.setObjectName("glassDialog")
        app = QApplication.instance()
        if os.name == "nt" and app is not None and app.platformName() != "offscreen":
            self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setStyleSheet(glass_stylesheet(accent_color, dark=dark, effect=effect))
        self.native_backdrop_enabled = False

    def _glass_corner_radius(self):
        return 12 if self.windowFlags() & Qt.WindowType.FramelessWindowHint else 0

    def paintEvent(self, event):
        painter = QPainter(self)
        if self._legacy_blur_paused:
            painter.fillRect(self.rect(), QColor("#202227" if _current_app_dark(self.dark) else "#e5e8ec"))
        paint_glass(
            painter,
            self.rect(),
            self.effect,
            radius=self._glass_corner_radius(),
            dark=self.dark,
        )
        painter.end()

    def showEvent(self, event):
        super().showEvent(event)
        self._legacy_blur_paused = False
        self._refresh_native_backdrop()

    def nativeEvent(self, event_type, message):
        if self._pause_legacy_blur_during_move and os.name == "nt" and event_type == b"windows_generic_MSG":
            msg = wintypes.MSG.from_address(int(message))
            if msg.message in (_WM_ENTERSIZEMOVE, _WM_EXITSIZEMOVE) and sys.getwindowsversion().build < 22000:
                self._set_legacy_blur_paused(msg.message == _WM_ENTERSIZEMOVE, msg.hWnd)
        return super().nativeEvent(event_type, message)

    def _set_legacy_blur_paused(self, paused: bool, handle: int) -> None:
        if paused == self._legacy_blur_paused:
            return
        if paused:
            if not self.native_backdrop_enabled or not _is_frosted_effect(self.effect):
                return
            if not _apply_win32_accent_blur(handle, False, is_dark=_current_app_dark(self.dark)):
                return
        self._legacy_blur_paused = paused
        if paused:
            self.repaint()
        else:
            self._refresh_native_backdrop()
            self.update()

    def _refresh_native_backdrop(self):
        effect = "solid" if self._legacy_blur_paused else self.effect
        self.native_backdrop_enabled = apply_native_backdrop(
            self, effect, dark=self.dark, themed_caption=self._themed_caption,
        )


class GlassCard(QFrame):
    def __init__(self, parent=None, effect="liquid", *, dark: bool | None = None):
        super().__init__(parent)
        self.effect = effect
        self.dark = dark

    def paintEvent(self, event):
        painter = QPainter(self)
        paint_glass(painter, self.rect(), self.effect, 12, True, dark=self.dark)
        painter.end()
