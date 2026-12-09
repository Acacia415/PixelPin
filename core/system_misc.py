"""Clean-room application language, local update config, and local crash diagnostics (#125, #144, #146)."""
from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
from enum import IntEnum
import json
import os
from pathlib import Path
import platform
import re
import traceback
from typing import Any
from uuid import uuid4

from PySide6.QtCore import QLocale
from PySide6.QtWidgets import QApplication

from core.system_integration import LocalSystemStateStore
from utils.settings import data_directory

APP_VERSION = "1.0.10"

APP_LANGUAGE_CHOICES: tuple[tuple[str, str], ...] = (
    ("跟随系统", "auto"),
    ("简体中文", "zh-cn"),
    ("繁體中文", "zh-cht"),
    ("English", "en-us"),
    ("日本語", "ja-jp"),
    ("한국어", "ko-kr"),
    ("Français", "fr-fr"),
    ("Deutsch", "de-de"),
    ("Español", "es-es"),
    ("Português", "pt-pt"),
)

VALID_APP_LANGUAGES = frozenset(code for _, code in APP_LANGUAGE_CHOICES)

_APP_LANG_TO_OCR_TAG: dict[str, str] = {
    "zh-cn": "zh-Hans-CN",
    "zh-cht": "zh-Hant-TW",
    "en-us": "en-US",
    "ja-jp": "ja-JP",
    "ko-kr": "ko-KR",
    "fr-fr": "fr-FR",
    "de-de": "de-DE",
    "es-es": "es-ES",
    "pt-pt": "pt-PT",
}

_APP_LANG_TO_QLOCALE: dict[str, str] = {
    "zh-cn": "zh_CN",
    "zh-cht": "zh_TW",
    "en-us": "en_US",
    "ja-jp": "ja_JP",
    "ko-kr": "ko_KR",
    "fr-fr": "fr_FR",
    "de-de": "de_DE",
    "es-es": "es_ES",
    "pt-pt": "pt_PT",
}


def resolve_effective_app_language(
    app_language: str,
    *,
    system_locale: str | None = None,
) -> str:
    """Resolve `auto` or an explicit language code to a canonical UI language code."""
    normalized = (app_language or "auto").strip().lower()
    if normalized != "auto" and normalized in VALID_APP_LANGUAGES:
        return normalized

    if system_locale is None:
        app = QApplication.instance()
        if app is not None and app.platformName() == "offscreen":
            return "zh-cn"
        system_locale = QLocale.system().name()

    loc = (system_locale or "").strip().lower().replace("-", "_")
    if loc.startswith(("zh_tw", "zh_hk", "zh_mo", "zh_hant")):
        return "zh-cht"
    if loc.startswith("zh"):
        return "zh-cn"
    for prefix, target in (
        ("en", "en-us"),
        ("ja", "ja-jp"),
        ("ko", "ko-kr"),
        ("fr", "fr-fr"),
        ("de", "de-de"),
        ("es", "es-es"),
        ("pt", "pt-pt"),
    ):
        if loc.startswith(prefix):
            return target
    return "zh-cn"


def app_language_to_ocr_tag(
    app_language: str,
    *,
    system_locale: str | None = None,
) -> str:
    effective = resolve_effective_app_language(app_language, system_locale=system_locale)
    return _APP_LANG_TO_OCR_TAG.get(effective, "zh-Hans-CN")


def apply_qt_application_language(app: QApplication | None, app_language: str) -> str:
    effective = resolve_effective_app_language(app_language)
    locale_name = _APP_LANG_TO_QLOCALE.get(effective, "zh_CN")
    QLocale.setDefault(QLocale(locale_name))
    if app is not None:
        app.setProperty("appLanguage", effective)
    return effective


def localized_context_menu_title(
    app_language: str,
    *,
    system_locale: str | None = None,
) -> str:
    effective = resolve_effective_app_language(app_language, system_locale=system_locale)
    if effective == "zh-cn":
        return "使用 PixPin 贴图"
    if effective == "zh-cht":
        return "使用 PixPin 貼圖"
    return "Pin with PixPin"


_TRAY_STRINGS_ZH_CN: dict[str, str] = {
    "tooltip_base": "PixelPin · 截图与贴图",
    "admin_suffix": "管理员权限",
    "capture": "截图",
    "polygon_capture": "多边形截图",
    "long_capture": "长截图",
    "record_screen": "录制屏幕",
    "translate_capture": "截图翻译",
    "pin_clipboard": "贴出剪贴板图片",
    "restore_closed_pin": "恢复上次关闭的贴图",
    "restore_pins_interaction": "恢复所有贴图交互",
    "pin_manager": "贴图管理",
    "pm_visible": "调整全部贴图至可见",
    "pm_thumbnail": "全部设为缩略图",
    "pm_unthumbnail": "全部取消缩略图",
    "pm_hide": "全部隐藏 / 显示",
    "pm_close": "关闭全部贴图",
    "pm_destroy": "销毁全部贴图",
    "pm_restore": "恢复贴图交互",
    "pm_history": "清空关闭历史",
    "disable_shortcuts": "禁用快捷键",
    "disable_game_shortcuts": "全屏游戏时禁用快捷键",
    "configuration": "配置",
    "show_desktop_toolbar": "显示桌面工具栏",
    "quit": "退出",
}

_TRAY_STRINGS_ZH_CHT: dict[str, str] = {
    "tooltip_base": "PixelPin · 截圖與貼圖",
    "admin_suffix": "系統管理員權限",
    "capture": "截圖",
    "polygon_capture": "多邊形截圖",
    "long_capture": "長截圖",
    "record_screen": "錄製螢幕",
    "translate_capture": "截圖翻譯",
    "pin_clipboard": "貼出剪貼簿圖片",
    "restore_closed_pin": "復原上次關閉的貼圖",
    "restore_pins_interaction": "復原所有貼圖互動",
    "pin_manager": "貼圖管理",
    "pm_visible": "調整全部貼圖至可見",
    "pm_thumbnail": "全部設為縮圖",
    "pm_unthumbnail": "全部取消縮圖",
    "pm_hide": "全部隱藏 / 顯示",
    "pm_close": "關閉全部貼圖",
    "pm_destroy": "銷毀全部貼圖",
    "pm_restore": "復原貼圖互動",
    "pm_history": "清空關閉歷史",
    "disable_shortcuts": "停用快速鍵",
    "disable_game_shortcuts": "全螢幕遊戲時停用快速鍵",
    "configuration": "設定",
    "show_desktop_toolbar": "顯示桌面工具列",
    "quit": "結束",
}

_TRAY_STRINGS_EN_US: dict[str, str] = {
    "tooltip_base": "PixelPin · Capture & Pin",
    "admin_suffix": "Administrator rights",
    "capture": "Capture",
    "polygon_capture": "Polygon Capture",
    "long_capture": "Long Screenshot",
    "record_screen": "Record Screen",
    "translate_capture": "Translate Capture",
    "pin_clipboard": "Pin Clipboard",
    "restore_closed_pin": "Restore Last Closed Pin",
    "restore_pins_interaction": "Restore All Pin Interactions",
    "pin_manager": "Pin Manager",
    "pm_visible": "Bring All Pins Into View",
    "pm_thumbnail": "Set All to Thumbnail",
    "pm_unthumbnail": "Exit All Thumbnails",
    "pm_hide": "Hide / Show All Pins",
    "pm_close": "Close All Pins",
    "pm_destroy": "Destroy All Pins",
    "pm_restore": "Restore Pin Interaction",
    "pm_history": "Clear Closed History",
    "disable_shortcuts": "Disable Shortcuts",
    "disable_game_shortcuts": "Disable Shortcuts in Fullscreen Game",
    "configuration": "Configuration",
    "show_desktop_toolbar": "Show Desktop Toolbar",
    "quit": "Quit",
}


def localized_tray_strings(
    app_language: str,
    *,
    system_locale: str | None = None,
) -> dict[str, str]:
    effective = resolve_effective_app_language(app_language, system_locale=system_locale)
    if effective == "zh-cn":
        return dict(_TRAY_STRINGS_ZH_CN)
    if effective == "zh-cht":
        return dict(_TRAY_STRINGS_ZH_CHT)
    return dict(_TRAY_STRINGS_EN_US)


class UpgradeMode(IntEnum):
    NO_CHECK = 0
    AUTO_UPGRADE = 1
    UPDATE_POPUPS = 2


class UpgradeType(IntEnum):
    OFFICIAL = 0
    BETA = 1
    DEVELOP = 2


VALID_UPGRADE_MODES = frozenset(int(m) for m in UpgradeMode)
VALID_UPGRADE_TYPES = frozenset(int(t) for t in UpgradeType)

# Strictly ordered per 0x140056560: 1 -> Auto Upgrade, 2 -> Update Popups, 0 -> No Check
UPGRADE_MODE_CHOICES: tuple[tuple[str, int], ...] = (
    ("自动升级", int(UpgradeMode.AUTO_UPGRADE)),
    ("更新弹窗", int(UpgradeMode.UPDATE_POPUPS)),
    ("不检查", int(UpgradeMode.NO_CHECK)),
)

UPGRADE_TYPE_BASE_CHOICES: tuple[tuple[str, int], ...] = (
    ("正式版", int(UpgradeType.OFFICIAL)),
    ("测试版", int(UpgradeType.BETA)),
)

UPGRADE_TYPE_DEV_CHOICES: tuple[tuple[str, int], ...] = (
    ("正式版", int(UpgradeType.OFFICIAL)),
    ("测试版", int(UpgradeType.BETA)),
    ("开发版", int(UpgradeType.DEVELOP)),
)

_CHANNEL_LABELS: dict[int, str] = {
    int(UpgradeType.OFFICIAL): "正式版",
    int(UpgradeType.BETA): "测试版",
    int(UpgradeType.DEVELOP): "开发版",
}


def _parse_version_key(version_str: str) -> tuple[int, int, int, int, str]:
    cleaned = version_str.strip().lstrip("vV")
    main_part, _, pre_part = cleaned.partition("-")
    nums = [int(part) if part.isdigit() else 0 for part in (main_part.split(".") + ["0", "0", "0"])[:3]]
    stability_rank = 1 if not pre_part else 0
    return (nums[0], nums[1], nums[2], stability_rank, pre_part)


@dataclass(frozen=True)
class UpdateCheckResult:
    has_update: bool
    current_version: str
    latest_version: str
    upgrade_type: int
    message: str


class LocalUpdateCoordinator:
    """Offline-only clean-room version checker (zero proprietary server requests)."""

    def __init__(
        self,
        root_dir: Path | None = None,
        *,
        current_version: str = APP_VERSION,
        state_store: LocalSystemStateStore | None = None,
    ) -> None:
        self._base = Path(root_dir).resolve() if root_dir is not None else data_directory()
        self.current_version = current_version
        self.state_store = state_store or LocalSystemStateStore(self._base)
        self._last_type: int | None = None
        self.last_result: UpdateCheckResult | None = None

    @property
    def manifest_path(self) -> Path:
        return self._base / "release_manifest.json"

    def on_upgrade_type_changed(self, upgrade_type: int) -> None:
        if self._last_type is not None and self._last_type != int(upgrade_type):
            self.state_store.clear_skip_upgrade_version()
            self.last_result = None
        self._last_type = int(upgrade_type)

    def _read_channel_version(self, upgrade_type: int) -> str:
        if not self.manifest_path.is_file():
            return self.current_version
        try:
            payload = json.loads(self.manifest_path.read_text(encoding="utf-8"))
            if isinstance(payload, dict):
                channels = payload.get("channels", {})
                if isinstance(channels, dict):
                    candidate = channels.get(str(int(upgrade_type)))
                    if isinstance(candidate, str) and candidate.strip():
                        return candidate.strip()
        except (OSError, ValueError):
            pass
        return self.current_version

    def check_for_updates(self, upgrade_type: int) -> UpdateCheckResult:
        channel = int(upgrade_type)
        channel_label = _CHANNEL_LABELS.get(channel, "正式版")
        latest = self._read_channel_version(channel)
        skipped = self.state_store.get_skip_upgrade_version()
        is_newer = _parse_version_key(latest) > _parse_version_key(self.current_version)
        has_update = bool(is_newer and latest != skipped)
        if has_update:
            msg = f"发现新版本 v{latest}（{channel_label}，纯本地清单检测）"
        else:
            msg = f"当前已是最新版本 v{self.current_version}（{channel_label}）"
        result = UpdateCheckResult(
            has_update=has_update,
            current_version=self.current_version,
            latest_version=latest,
            upgrade_type=channel,
            message=msg,
        )
        self.last_result = result
        return result


_SENSITIVE_FIELD_RE = re.compile(r"(key|secret|token|password|passwd|auth|credential)", re.IGNORECASE)
_INLINE_SECRET_PATTERNS: tuple[tuple[re.Pattern[str], str], ...] = (
    (re.compile(r"([a-zA-Z][a-zA-Z0-9+.-]*://[^/\s:@]+:)([^@\s/]+)(@)"), r"\1<REDACTED>\3"),
    (re.compile(r"\b(sk-[A-Za-z0-9_-]{8,})\b"), "<REDACTED_API_KEY>"),
    (re.compile(r"(Bearer\s+)[A-Za-z0-9._~+/=-]+", re.IGNORECASE), r"\1<REDACTED>"),
)


def scrub_sensitive_text(text: str) -> str:
    scrubbed = str(text)
    for pattern, repl in _INLINE_SECRET_PATTERNS:
        scrubbed = pattern.sub(repl, scrubbed)
    return scrubbed


def _scrub_mapping(value: Any) -> Any:
    if isinstance(value, dict):
        cleaned: dict[str, Any] = {}
        for k, v in value.items():
            key_str = str(k)
            if _SENSITIVE_FIELD_RE.search(key_str):
                cleaned[key_str] = "<REDACTED>"
            else:
                cleaned[key_str] = _scrub_mapping(v)
        return cleaned
    if isinstance(value, (list, tuple)):
        return [_scrub_mapping(item) for item in value]
    if isinstance(value, str):
        return scrub_sensitive_text(value)
    return value


class LocalCrashDiagnosticsRecorder:
    """Strictly offline D-drive crash snapshot writer (never uploads any telemetry)."""

    def __init__(
        self,
        root_dir: Path | None = None,
        *,
        enabled: bool = False,
        max_reports: int = 10,
    ) -> None:
        from utils.storage_policy import require_storage_path
        base = require_storage_path(root_dir if root_dir is not None else data_directory(), "本地崩溃诊断目录")
        self._crash_dir = base / "crash_reports"
        self.enabled = bool(enabled)
        self.max_reports = max(1, int(max_reports))

    @property
    def crash_dir(self) -> Path:
        return self._crash_dir

    def record_exception(
        self,
        exc_type: type[BaseException],
        exc_value: BaseException,
        exc_tb: Any,
        *,
        extra_context: dict[str, Any] | None = None,
    ) -> Path | None:
        if not self.enabled:
            return None
        self._crash_dir.mkdir(parents=True, exist_ok=True)
        now = datetime.now(timezone.utc)
        raw_tb = "".join(traceback.format_exception(exc_type, exc_value, exc_tb))
        payload: dict[str, Any] = {
            "schema": "pixelpin-local-crash-report",
            "version": 1,
            "app_version": APP_VERSION,
            "timestamp_utc": now.isoformat(),
            "platform": platform.platform(),
            "python_version": platform.python_version(),
            "exception_type": getattr(exc_type, "__name__", str(exc_type)),
            "exception_message": scrub_sensitive_text(str(exc_value)),
            "traceback": scrub_sensitive_text(raw_tb),
            "context": _scrub_mapping(extra_context or {}),
        }
        stamp = now.strftime("%Y%m%dT%H%M%SZ")
        target = self._crash_dir / f"crash-{stamp}-{uuid4().hex[:8]}.json"
        tmp = target.with_suffix(".json.tmp")
        tmp.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
        tmp.replace(target)
        self._trim_old_reports()
        return target

    def _trim_old_reports(self) -> None:
        if not self._crash_dir.is_dir():
            return
        reports = sorted(
            self._crash_dir.glob("crash-*.json"),
            key=lambda p: (p.stat().st_mtime_ns, p.name),
        )
        excess = len(reports) - self.max_reports
        for stale in reports[: max(0, excess)]:
            try:
                stale.unlink(missing_ok=True)
            except OSError:
                pass
