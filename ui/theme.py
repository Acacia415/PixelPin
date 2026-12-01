from PySide6.QtCore import Qt
import os
from pathlib import Path

from PySide6.QtGui import QColor, QFont, QFontDatabase, QIcon, QPainter, QPalette, QPen, QPixmap

ACCENT = "#3388ff"
DEFAULT_THEME_COLOR = "#ff3388ff"
DEFAULT_TRAY_ICON_COLOR = "#ffffffff"
VALID_TRAY_ICON_MODES = ("auto", "src", "color", "hide")
VALID_TOOLBAR_ICON_SIZES = (0, 1, 2)
VALID_THEME_MODES = (0, 1, 2)
THEME_MODE_CHOICES: tuple[tuple[str, int], ...] = (
    ("浅色模式", 0),
    ("深色模式", 1),
    ("跟随系统", 2),
)
TOOLBAR_ICON_SCALES = {
    0: 0.8,
    1: 1.0,
    2: 1.2,
}


def toolbar_icon_scale(level: int = 1) -> float:
    if type(level) is not int:
        return 1.0
    return TOOLBAR_ICON_SCALES.get(level, 1.0)
STYLE = """
QWidget { color: #202020; font-family: 'Microsoft YaHei UI'; font-size: 14px; }
QMainWindow, QDialog { background: #f3f3f3; }
QLabel { background: transparent; }
QFrame#card { background: white; border: 1px solid #e6e6e6; border-radius: 8px; }
QPushButton { background: white; border: 1px solid #dcdcdc; border-radius: 5px;
              padding: 6px 12px; color: #202020; }
QPushButton:hover { background: __HOVER_BG__; border-color: __ACCENT__; }
QPushButton:pressed { background: __PRESSED_BG__; }
QPushButton:disabled { color: #999; background: #f7f7f7; border-color: #e8e8e8; }
QPushButton#primary { background: __ACCENT__; color: white; border-color: __ACCENT__; }
QPushButton#primary:hover { background: __PRIMARY_HOVER__; }
QLineEdit, QComboBox, QSpinBox, QTextBrowser { background: white; color: #202020;
    border: 1px solid #dcdcdc; border-radius: 4px; padding: 5px 8px;
    selection-background-color: __ACCENT__; selection-color: white; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: __ACCENT__; }
QComboBox { padding-right: 24px; }
QComboBox::drop-down { border: 0; width: 24px; background: transparent; }
QComboBox::down-arrow { image: url("__PIXELPIN_CHEVRON__"); width: 12px; height: 12px; }
QComboBox QAbstractItemView { background: white; color: #202020; selection-background-color: __SELECTED_BG__;
    selection-color: #202020; }
QCheckBox { spacing: 7px; background: transparent; }
QMenu { background: white; color: #202020; padding: 5px; border: 1px solid #dedede; }
QMenu::item { padding: 8px 22px; }
QMenu::item:selected { background: __SELECTED_BG__; }
QMenu::item:disabled { color: #999; }
QToolTip { color: #202020; background: #fff; border: 1px solid #dcdcdc; padding: 5px; }
QScrollArea, QStackedWidget { border: 0; background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }
QScrollBar::handle:vertical { background: #c6c6c6; border-radius: 3px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
"""
STYLE = STYLE.replace('__PIXELPIN_CHEVRON__', (Path(__file__).parent / 'icons' / 'chevron-down.svg').as_posix())

DARK_STYLE = """
QWidget { color: #e8eaed; font-family: 'Microsoft YaHei UI'; font-size: 14px; }
QMainWindow, QDialog { background: #1e1e20; }
QLabel { background: transparent; }
QFrame#card { background: #28292c; border: 1px solid #3c4043; border-radius: 8px; }
QPushButton { background: #2d2e32; border: 1px solid #44474e; border-radius: 5px;
              padding: 6px 12px; color: #e8eaed; }
QPushButton:hover { background: __HOVER_BG__; border-color: __ACCENT__; }
QPushButton:pressed { background: __PRESSED_BG__; }
QPushButton:disabled { color: #757980; background: #252629; border-color: #35383d; }
QPushButton#primary { background: __ACCENT__; color: white; border-color: __ACCENT__; }
QPushButton#primary:hover { background: __PRIMARY_HOVER__; }
QLineEdit, QComboBox, QSpinBox, QTextBrowser { background: #28292c; color: #e8eaed;
    border: 1px solid #44474e; border-radius: 4px; padding: 5px 8px;
    selection-background-color: __ACCENT__; selection-color: white; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: __ACCENT__; }
QComboBox { padding-right: 24px; }
QComboBox::drop-down { border: 0; width: 24px; background: transparent; }
QComboBox::down-arrow { image: url("__PIXELPIN_CHEVRON__"); width: 12px; height: 12px; }
QComboBox QAbstractItemView { background: #28292c; color: #e8eaed; selection-background-color: __SELECTED_BG__;
    selection-color: #ffffff; }
QCheckBox { spacing: 7px; background: transparent; }
QMenu { background: #28292c; color: #e8eaed; padding: 5px; border: 1px solid #3c4043; }
QMenu::item { padding: 8px 22px; }
QMenu::item:selected { background: __SELECTED_BG__; }
QMenu::item:disabled { color: #757980; }
QToolTip { color: #e8eaed; background: #28292c; border: 1px solid #44474e; padding: 5px; }
QScrollArea, QStackedWidget { border: 0; background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }
QScrollBar::handle:vertical { background: #5f6368; border-radius: 3px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
"""
DARK_STYLE = DARK_STYLE.replace('__PIXELPIN_CHEVRON__', (Path(__file__).parent / 'icons' / 'chevron-down.svg').as_posix())


def _blend_with_base(color: QColor, base_rgb: tuple[int, int, int], alpha_ratio: float) -> str:
    br, bg, bb = base_rgb
    r = round(br * (1.0 - alpha_ratio) + color.red() * alpha_ratio)
    g = round(bg * (1.0 - alpha_ratio) + color.green() * alpha_ratio)
    b = round(bb * (1.0 - alpha_ratio) + color.blue() * alpha_ratio)
    return QColor(max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b))).name()


def _blend_with_white(color: QColor, alpha_ratio: float) -> str:
    return _blend_with_base(color, (255, 255, 255), alpha_ratio)


def derive_accent_tokens(
    accent_color: str | QColor = DEFAULT_THEME_COLOR,
    *,
    dark: bool = False,
) -> dict[str, str]:
    base = QColor(accent_color) if not isinstance(accent_color, QColor) else QColor(accent_color)
    if not base.isValid():
        base = QColor(ACCENT)
    opaque = QColor(base.red(), base.green(), base.blue())
    if dark:
        bg = (40, 41, 44)
        return {
            "accent": opaque.name(),
            "hover_bg": _blend_with_base(opaque, bg, 0.22),
            "pressed_bg": _blend_with_base(opaque, bg, 0.34),
            "selected_bg": _blend_with_base(opaque, bg, 0.28),
            "primary_hover": opaque.lighter(118).name(),
        }
    return {
        "accent": opaque.name(),
        "hover_bg": _blend_with_white(opaque, 0.08),
        "pressed_bg": _blend_with_white(opaque, 0.16),
        "selected_bg": _blend_with_white(opaque, 0.12),
        "primary_hover": opaque.lighter(115).name(),
    }


def detect_system_apps_light_mode() -> int:
    """Return 0 when Windows apps use light theme, 1 for dark, 2 when unknown (`0x140209e00(1)`)."""
    if os.name != "nt":
        return 2
    try:
        import winreg

        with winreg.OpenKey(
            winreg.HKEY_CURRENT_USER,
            r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize",
        ) as key:
            value, _ = winreg.QueryValueEx(key, "AppsUseLightTheme")
            if int(value) == 1:
                return 0
            if int(value) == 0:
                return 1
    except (OSError, TypeError, ValueError):
        return 2
    return 2


def resolve_effective_dark_mode(
    theme_mode: int = 0,
    *,
    system_mode: int | None = None,
) -> bool:
    """Resolve effective dark boolean per `0x140094910` (`0`=Light, `1`=Dark, `2`=Follow system)."""
    mode = theme_mode if type(theme_mode) is int and theme_mode in VALID_THEME_MODES else 0
    if mode == 2:
        detected = detect_system_apps_light_mode() if system_mode is None else int(system_mode)
        return detected == 1
    return mode == 1


def build_app_stylesheet(
    font_family: str = "Microsoft YaHei UI",
    accent_color: str | QColor = DEFAULT_THEME_COLOR,
    *,
    dark: bool = False,
) -> str:
    tokens = derive_accent_tokens(accent_color, dark=dark)
    template = DARK_STYLE if dark else STYLE
    return (
        template.replace("'Microsoft YaHei UI'", f"'{font_family}'")
        .replace("__ACCENT__", tokens["accent"])
        .replace("__HOVER_BG__", tokens["hover_bg"])
        .replace("__PRESSED_BG__", tokens["pressed_bg"])
        .replace("__SELECTED_BG__", tokens["selected_bg"])
        .replace("__PRIMARY_HOVER__", tokens["primary_hover"])
    )


def apply_theme(
    app,
    font_family="Microsoft YaHei UI",
    accent_color=DEFAULT_THEME_COLOR,
    toolbar_icon_size: int = 1,
    theme_mode: int = 0,
):
    # Qt's offscreen plugin has no Windows font database. Reuse installed fonts
    # for faithful preview/test metrics; do not copy or redistribute font files.
    if app.platformName() == "offscreen" and not QFontDatabase.families():
        fonts = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"
        for name in ("msyh.ttc", "msyhbd.ttc", "consola.ttf", "segoeui.ttf"):
            path = fonts / name
            if path.exists():
                QFontDatabase.addApplicationFont(str(path))
    accent_qcolor = QColor(accent_color)
    if not accent_qcolor.isValid():
        accent_qcolor = QColor(DEFAULT_THEME_COLOR)
    normalized_mode = theme_mode if type(theme_mode) is int and theme_mode in VALID_THEME_MODES else 0
    is_dark = resolve_effective_dark_mode(normalized_mode)
    palette = QPalette()
    if is_dark:
        roles = (
            (QPalette.ColorRole.Window, '#1e1e20'),
            (QPalette.ColorRole.WindowText, '#e8eaed'),
            (QPalette.ColorRole.Base, '#28292c'),
            (QPalette.ColorRole.AlternateBase, '#222326'),
            (QPalette.ColorRole.Text, '#e8eaed'),
            (QPalette.ColorRole.Button, '#2d2e32'),
            (QPalette.ColorRole.ButtonText, '#e8eaed'),
            (QPalette.ColorRole.Highlight, accent_qcolor),
            (QPalette.ColorRole.HighlightedText, '#ffffff'),
            (QPalette.ColorRole.PlaceholderText, '#9aa0a6'),
        )
        disabled_fg = '#757980'
    else:
        roles = (
            (QPalette.ColorRole.Window, '#f3f3f3'),
            (QPalette.ColorRole.WindowText, '#202020'),
            (QPalette.ColorRole.Base, '#ffffff'),
            (QPalette.ColorRole.AlternateBase, '#f7f7f7'),
            (QPalette.ColorRole.Text, '#202020'),
            (QPalette.ColorRole.Button, '#ffffff'),
            (QPalette.ColorRole.ButtonText, '#202020'),
            (QPalette.ColorRole.Highlight, accent_qcolor),
            (QPalette.ColorRole.HighlightedText, '#ffffff'),
            (QPalette.ColorRole.PlaceholderText, '#888888'),
        )
        disabled_fg = '#999999'
    for role, color in roles:
        palette.setColor(role, QColor(color))
    palette.setColor(QPalette.ColorGroup.Disabled, QPalette.ColorRole.Text, QColor(disabled_fg))
    palette.setColor(QPalette.ColorGroup.Disabled, QPalette.ColorRole.ButtonText, QColor(disabled_fg))
    app.setProperty("themeMode", normalized_mode)
    app.setProperty("effectiveDarkMode", is_dark)
    app.setPalette(palette)
    app.setFont(QFont(font_family))
    app.setStyleSheet(build_app_stylesheet(font_family, accent_qcolor, dark=is_dark))
    app.setWindowIcon(app_icon(accent_qcolor))
    normalized_level = toolbar_icon_size if type(toolbar_icon_size) is int and toolbar_icon_size in VALID_TOOLBAR_ICON_SIZES else 1
    app.setProperty("toolbarIconSizeLevel", normalized_level)
    app.setProperty("toolbarIconSizeScale", toolbar_icon_scale(normalized_level))


def _custom_icon_paths() -> tuple[Path, Path]:
    from utils.storage_policy import bundle_root

    icons_dir = Path(__file__).resolve().parent / "icons"
    if not icons_dir.is_dir():
        icons_dir = bundle_root() / "ui" / "icons"
    return icons_dir / "pixelpin.ico", icons_dir / "pixelpin.png"


def app_icon(accent_color: str | QColor = ACCENT):
    ico_path, png_path = _custom_icon_paths()
    if ico_path.is_file():
        icon = QIcon(str(ico_path))
        if not icon.isNull() and not icon.pixmap(64, 64).isNull():
            return icon
    if png_path.is_file():
        pix = QPixmap(str(png_path))
        if not pix.isNull():
            return QIcon(pix)
    tokens = derive_accent_tokens(accent_color)
    accent = QColor(tokens["accent"])
    pixmap = QPixmap(64, 64)
    pixmap.fill(Qt.GlobalColor.transparent)
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor("#172c31"))
    painter.drawRoundedRect(2, 2, 60, 60, 15, 15)
    painter.setPen(QPen(accent, 4))
    for x, y, dx, dy in [(17, 17, 12, 12), (47, 17, -12, 12),
                          (17, 47, 12, -12), (47, 47, -12, -12)]:
        painter.drawLine(x, y, x + dx, y)
        painter.drawLine(x, y, x, y + dy)
    painter.setBrush(accent)
    painter.drawEllipse(28, 28, 8, 8)
    painter.end()
    return QIcon(pixmap)


def detect_system_taskbar_light_mode() -> int:
    """Return 0 when Windows taskbar uses light theme, 1 for dark, 2 when unknown."""
    if os.name != "nt":
        return 2
    try:
        import winreg

        with winreg.OpenKey(
            winreg.HKEY_CURRENT_USER,
            r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize",
        ) as key:
            value, _ = winreg.QueryValueEx(key, "SystemUsesLightTheme")
            if int(value) == 1:
                return 0
            if int(value) == 0:
                return 1
    except OSError:
        return 2
    except (TypeError, ValueError):
        return 2
    return 2


def monochrome_tray_pixmap(size: int = 64) -> QPixmap:
    """Independently drawn transparent-background monochrome tray glyph template."""
    pixmap = QPixmap(size, size)
    pixmap.fill(Qt.GlobalColor.transparent)
    scale = size / 64.0
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.scale(scale, scale)
    pen = QPen(QColor("#ffffff"), 5.2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
    painter.setPen(pen)
    painter.setBrush(Qt.BrushStyle.NoBrush)
    for x, y, dx, dy in [(10, 10, 16, 16), (54, 10, -16, 16), (10, 54, 16, -16), (54, 54, -16, -16)]:
        painter.drawLine(x, y, x + dx, y)
        painter.drawLine(x, y, x, y + dy)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor("#ffffff"))
    painter.drawEllipse(25, 25, 14, 14)
    painter.end()
    return pixmap


def tint_tray_pixmap(template: QPixmap, color: str | QColor) -> QPixmap:
    tinted = QPixmap(template)
    qcolor = QColor(color) if not isinstance(color, QColor) else QColor(color)
    if not qcolor.isValid():
        qcolor = QColor(DEFAULT_TRAY_ICON_COLOR)
    painter = QPainter(tinted)
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_SourceIn)
    painter.fillRect(tinted.rect(), qcolor)
    painter.end()
    return tinted


def _overlay_disabled_shortcut_badge(base: QPixmap) -> QPixmap:
    result = QPixmap(base)
    w, h = result.width(), result.height()
    if w <= 0 or h <= 0:
        return result
    bx, by, bw, bh = w // 2, h // 2, max(1, w - w // 2), max(1, h - h // 2)
    painter = QPainter(result)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_SourceOver)
    painter.setPen(QPen(QColor("#ffffff"), max(1.5, bw * 0.08)))
    painter.setBrush(QColor("#e53935"))
    pad = max(1.0, bw * 0.06)
    painter.drawEllipse(int(round(bx + pad)), int(round(by + pad)), int(round(bw - 2 * pad)), int(round(bh - 2 * pad)))
    painter.setPen(QPen(QColor("#ffffff"), max(1.8, bw * 0.12), Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
    inset = bw * 0.28
    painter.drawLine(
        int(round(bx + inset)),
        int(round(by + inset)),
        int(round(bx + bw - inset)),
        int(round(by + bh - inset)),
    )
    painter.end()
    return result


def build_tray_icon(
    mode: str = "auto",
    custom_color: str | QColor = DEFAULT_TRAY_ICON_COLOR,
    accent_color: str | QColor = DEFAULT_THEME_COLOR,
    *,
    shortcuts_disabled: bool = False,
    system_light_state: int | None = None,
) -> QIcon:
    if mode == "hide":
        return QIcon()
    size = 64
    if mode == "src":
        base_icon = app_icon(accent_color)
        if not shortcuts_disabled and not base_icon.isNull():
            return base_icon
        pixmap = base_icon.pixmap(size, size)
    elif mode == "color":
        pixmap = tint_tray_pixmap(monochrome_tray_pixmap(size), custom_color)
    elif mode == "auto":
        state = detect_system_taskbar_light_mode() if system_light_state is None else system_light_state
        if state == 0:
            pixmap = tint_tray_pixmap(monochrome_tray_pixmap(size), QColor("#ff000000"))
        elif state == 1:
            pixmap = tint_tray_pixmap(monochrome_tray_pixmap(size), QColor("#ffffffff"))
        else:
            pixmap = app_icon(accent_color).pixmap(size, size)
    else:
        loaded = QPixmap(mode) if isinstance(mode, str) and mode.strip() else QPixmap()
        if not loaded.isNull():
            pixmap = loaded.scaled(
                size,
                size,
                Qt.AspectRatioMode.KeepAspectRatio,
                Qt.TransformationMode.SmoothTransformation,
            )
        else:
            pixmap = app_icon(accent_color).pixmap(size, size)
    if shortcuts_disabled:
        pixmap = _overlay_disabled_shortcut_badge(pixmap)
    return QIcon(pixmap)


def label_font(size, bold=False, mono=False):
    font = QFont("Consolas" if mono else "Microsoft YaHei UI", size)
    font.setBold(bold)
    return font
