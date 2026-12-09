"""PixelPin Phases 1–2: original capture, element detection and desktop pins."""
import os
import sys

if "--internal-detector-worker" in sys.argv[1:]:
    if sys.stderr is None:
        sys.stderr = open(os.devnull, "w", encoding="utf-8")
    for _stream in (sys.stdin, sys.stdout, sys.stderr):
        if hasattr(_stream, "reconfigure"):
            try:
                _stream.reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass
    sys.argv = [sys.argv[0], *(a for a in sys.argv[1:] if a != "--internal-detector-worker")]
    from core.detector_worker import main as _detector_worker_main

    _detector_worker_main()
    raise SystemExit(0)

if "--internal-ocr-worker" in sys.argv[1:]:
    if sys.stderr is None:
        sys.stderr = open(os.devnull, "w", encoding="utf-8")
    for _stream in (sys.stdin, sys.stdout, sys.stderr):
        if hasattr(_stream, "reconfigure"):
            try:
                _stream.reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass
    sys.argv = [sys.argv[0], *(a for a in sys.argv[1:] if a != "--internal-ocr-worker")]
    from core.local_ocr_worker import main as _ocr_worker_main

    _ocr_worker_main()
    raise SystemExit(0)

if "--internal-ssl-selfcheck" in sys.argv[1:]:
    for _stream in (sys.stdout, sys.stderr):
        if hasattr(_stream, "reconfigure"):
            try:
                _stream.reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass
    _remaining = [a for a in sys.argv[1:] if a != "--internal-ssl-selfcheck"]
    from utils.ssl_compat import shared_ssl_context

    _u3_stats = shared_ssl_context(for_urllib3=True).cert_store_stats()
    _std_stats = shared_ssl_context(for_urllib3=False).cert_store_stats()
    _probe_result: dict[str, object] = {"urllib3_ca": _u3_stats.get("x509_ca", 0), "stdlib_ca": _std_stats.get("x509_ca", 0)}
    if _remaining:
        from core.translator import AiLlmTranslator, _AiRequestError

        try:
            AiLlmTranslator(
                base_url=_remaining[0],
                api_key="sk-selfcheck-probe",
                model="gpt-4o-mini",
                timeout=10.0,
            ).translate_lines(["ping"], source_lang="en", target_lang="zh-CHS")
            _probe_result["http_status"] = 200
        except _AiRequestError as _exc:
            _probe_result["http_status"] = _exc.status
    import json as _json

    print(_json.dumps(_probe_result, ensure_ascii=False), flush=True)
    raise SystemExit(0)

if "--internal-sync-installer-autorun" in sys.argv[1:]:
    _sync_args = [a for a in sys.argv[1:] if a != "--internal-sync-installer-autorun"]
    _skip_reg = "--no-registry" in _sync_args
    _val_tokens = [a for a in _sync_args if a != "--no-registry"]
    _autorun_on = bool(_val_tokens and _val_tokens[0].strip().lower() in ("1", "true", "yes", "on"))
    from core.system_integration import sync_installer_autorun_setting

    sync_installer_autorun_setting(_autorun_on, sync_registry=not _skip_reg)
    raise SystemExit(0)

import argparse
from dataclasses import asdict, replace
import json
import logging
from logging.handlers import RotatingFileHandler
from pathlib import Path
import sqlite3
import time
import weakref
from uuid import uuid4

from core.windows import enable_per_monitor_dpi
from utils.ssl_compat import ensure_ssl_runtime_ready

ensure_ssl_runtime_ready()
enable_per_monitor_dpi()

from PySide6.QtCore import QLockFile, QMimeData, QObject, QTimer, QUrl, Qt
from PySide6.QtGui import QImage
from PySide6.QtWidgets import QApplication, QMenu, QSystemTrayIcon
from shiboken6 import isValid

from core.annotations import reset_global_serial_index
from core.area_history import AreaHistoryStore
from core.capture import CaptureService, ScreenFrame, compose_selection
from core.copy_zoom import resolve_selection_dpr, scale_copied_image_for_hdpi
from core.element_detector import ElementDetector
from core.focus_paste import PASTE_AFTER_COPY_DELAY_MS, paste_if_input_focused
from core.geometry import PixelRect
from core.global_mouse import GlobalMouseDrag, GlobalMouseManager, resolve_global_mouse_show_mask
from core.hotkeys import HotkeyManager
from core.image_edit import print_qimage
from core.image_export import IMAGE_FILTERS
from core.native_save_dialog import pick_save_path
from core.save_paths import formatted_output_path
from core.save_preview import SavePreviewService
from core.save_service import ImageSaveService,file_clipboard_data
from core.save_notifications import locate_saved_file
from core.save_metadata import foreground_save_variables
from core.screenshot_mode import effective_capture_backend
from core.screenshot_sound import ScreenshotSoundTiming, trigger_screenshot_sound
from core.clipboard_images import ClipboardImagePublisher
from core.custom_actions import CUSTOM_ACTION_PREFIX, dispatch_custom_action, parse_custom_actions
from core.magnifier import MagnifierOptions
from core.measurements import MeasurementOptions
from core.network_proxy import apply_qt_application_proxy
from core.pin_groups import PinGroupStore, dispatch_pin_group_action
from core.pin_history import PinHistoryStore, PinHistoryWriter, PinRecord
from core.pin_multiselect import PinMultiSelectManager
from core.pin_repeat import RepeatPinAction, compute_pin_image_digest
from core.pin_replace import (
    ReplacePinAction,
    compute_aligned_pin_pos,
    extract_replaceable_image,
)
from core.pin_supported_types import (
    PinSupportedType,
    ResolvedPinPayload,
    resolve_pin_mime_data,
)
from core.presets import PresetStore
from core.screenshot_history import ScreenshotHistoryStore
from core.shortcut_policies import SyntheticCopyMacroFilter
from core.system_integration import (
    ADMIN_DRAG_DROP_WARNING_MESSAGE,
    LocalSystemStateStore,
    PinFileIpcQueue,
    create_default_system_integration_backend,
    is_current_process_admin,
)
from core.system_misc import (
    APP_VERSION,
    LocalCrashDiagnosticsRecorder,
    LocalUpdateCoordinator,
    apply_qt_application_language,
    localized_context_menu_title,
    localized_tray_strings,
)
from core.update_health import acknowledge_update, rolled_back_version
from ui.release_updates import ReleaseUpdates
from core.tray_actions import HISTORY_TRAY_COMMANDS, TrayAction
from core.translator import shutdown_translation_workers, translation_workers_running
from core.ocr_runner import shutdown_ocr_workers, ocr_workers_running
from core.ocr_backend import prewarm_local_ocr
from core.local_ocr_client import shutdown_local_ocr
from core.long_screenshot import grab_selection_region_win32
from core.window_pin import (
    InMemoryWindowPinBackend,
    Win32DwmWindowPinBackend,
    WindowRoiSession,
)
from core.windows import qt_screen_for_mapping, screen_mappings
from ui.settings_panel import SettingsDialog
from ui.ai_recognition_window import (
    DocumentRecognitionWindow,
    FormulaRecognitionWindow,
    TableRecognitionWindow,
)
from ui.history_panel import HistoryPanel
from ui.image_edit_window import ImageEditWindow
from ui.ocr_window import OcrWindow
from ui.overlay import CaptureSession
from ui.long_screenshot_window import LongScreenshotControlBar
from ui.screen_record_window import ScreenRecordWindow
from ui.pin import PinWindow
from ui.inplace_translation import PinTranslation
from ui.translate_window import TranslateWindow
from ui.save_dialog import ModernSaveDialog
from ui.theme import apply_theme, build_tray_icon
from ui.desktop_tools import DesktopTools
from utils.settings import Settings, data_directory

log = logging.getLogger("pixelpin")


class Controller(QObject):
    def __init__(
        self,
        app,
        settings,
        *,
        archive_root=None,
        system_backend=None,
        is_admin=None,
    ):
        super().__init__(app)
        self.app = app
        if is_admin is None:
            if system_backend is not None:
                is_admin = bool(getattr(system_backend, "is_admin", False))
            elif app.platformName() == "offscreen":
                is_admin = False
            else:
                is_admin = is_current_process_admin()
        self._is_admin = bool(is_admin)
        self.system_state = LocalSystemStateStore(archive_root)
        self.system_backend = (
            system_backend
            if system_backend is not None
            else create_default_system_integration_backend(is_admin=self._is_admin)
        )
        if not self._is_admin:
            self.system_state.clear_run_as_admin()
            if settings.run_as_admin:
                settings = replace(settings, run_as_admin=False)
        self.settings = settings
        apply_qt_application_language(app, settings.app_language)
        self.update_coordinator = LocalUpdateCoordinator(
            archive_root,
            state_store=self.system_state,
        )
        self.update_coordinator.on_upgrade_type_changed(settings.upgrade_type)
        self.release_updates = ReleaseUpdates(
            self, self.update_coordinator.manifest_path.parent,
            self.system_state.get_skip_upgrade_version,
            lambda: not (self.session or self.long_shot_session or self.record_session or self.busy or self.exit_pending),
            self.system_state.set_skip_upgrade_version,
        )
        self.release_updates.status.connect(self._show_update_status)
        self.release_updates.available.connect(self._show_update_available)
        self.release_updates.install_started.connect(self.request_quit)
        self.release_updates.configure(settings.upgrade_mode, settings.upgrade_type)
        self.crash_recorder = LocalCrashDiagnosticsRecorder(
            archive_root,
            enabled=settings.upload_crash_information,
        )
        apply_theme(
            app,
            settings.theme_font,
            settings.theme_color,
            settings.toolbar_icon_size,
            settings.theme_mode,
        )
        apply_qt_application_proxy(settings.network_proxy)
        self.last_message = ""
        self.last_error = False
        self.display_mappings = []
        self.busy = False
        self.exit_pending = False
        self._shut_down = False
        self.session = None
        self.long_shot_session = None
        self._long_shot_frame_grabber = None
        self.record_session = None
        self._record_frame_grabber = None
        self.window_pin_backend = (
            InMemoryWindowPinBackend()
            if app.platformName() == "offscreen"
            else Win32DwmWindowPinBackend()
        )
        self.settings_dialog = None
        self.ocr_windows = []
        self.ai_recognition_windows = []
        self.image_edit_windows = []
        self._print_dialog_runner = None
        self.translate_windows = []
        self._capture_action = None
        self._capture_polygon_mode = False
        self._global_mouse_drag_context = None
        self._global_mouse_native_drag: GlobalMouseDrag | None = None
        self._delayed_capture_timer = QTimer(self)
        self._delayed_capture_timer.setSingleShot(True)
        self._delayed_capture_timer.timeout.connect(self.start_capture)
        self._quit_timer = QTimer(self)
        self._quit_timer.setInterval(50)
        self._quit_timer.timeout.connect(self._try_quit)
        self._ocr_warm_timer=QTimer(self)
        self._ocr_warm_timer.setSingleShot(True)
        self._ocr_warm_timer.timeout.connect(self.prewarm_ocr)
        if app.platformName()=='windows':
            self._ocr_warm_timer.start(800)
        self._tray_click_timer = QTimer(self)
        self._tray_click_timer.setSingleShot(True)
        self._tray_click_timer.timeout.connect(self.finish_tray_click)
        self._pending_tray_action = TrayAction.NONE
        self._ignore_tray_trigger_until = 0.0
        self.last_image = None
        self.last_selection = None
        self._last_capture_mappings = []
        self._last_capture_frames = []
        self._capture_variables={}
        self._save_notification=None
        self._save_dialogs = []
        self._save_previews = SavePreviewService(self)
        self.saves=ImageSaveService(self)
        self.saves.completed.connect(self.save_completed)
        self.saves.failed_request.connect(self.image_save_failed)
        self.clipboard_images=ClipboardImagePublisher(app.clipboard(),self.saves,self)
        self.clipboard_images.copied.connect(self.image_copied)
        self.clipboard_images.paste_requested.connect(self.schedule_paste_after_copy)
        self.clipboard_images.failed.connect(lambda message:self.notify(f'复制失败：{message}',True))
        self._paste_executor = None
        self._sound_player = None
        self._paste_after_copy_timer = QTimer(self)
        self._paste_after_copy_timer.setSingleShot(True)
        self._paste_after_copy_timer.setInterval(PASTE_AFTER_COPY_DELAY_MS)
        self._paste_after_copy_timer.timeout.connect(self._execute_paste_after_copy)
        self.clipboard_images.intent_started.connect(self._paste_after_copy_timer.stop)
        app.clipboard().dataChanged.connect(self._on_clipboard_data_changed)
        self.preset_store = PresetStore()
        self.area_history = AreaHistoryStore()
        self.screenshot_history = ScreenshotHistoryStore()
        self.pins = []
        self.pin_multi_select = PinMultiSelectManager(self)
        self.closed_pins = []
        self._hidden_pins = set()
        self._group_hidden_pins = set()
        self._save_hidden_pins = set()
        self._shake_owner = None
        self._pin_records = {}
        self._pin_timestamp = 0
        self._pin_archive = None
        self.pin_groups: PinGroupStore | None = None
        self.history_panel: HistoryPanel | None = None
        self._custom_tray_actions = []
        self._dirty_pins = set()
        self._pin_archive_timer = QTimer(self, interval=220, singleShot=True)
        self._pin_archive_timer.timeout.connect(self._flush_pin_archive)
        self.last_capture_info = {}
        self.service = CaptureService(app)
        set_hdr_fn = getattr(self.service, "set_hdr_filter", None)
        if set_hdr_fn is not None:
            set_hdr_fn(settings.capture_hdr_filter, prewarm_on_change=False)
        initial_backend = self._effective_capture_backend(settings)
        if initial_backend != "auto":
            refresh_fn = getattr(self.service, "refresh_mode", None)
            if refresh_fn is not None:
                refresh_fn(initial_backend)
        self.detector = ElementDetector(self)
        self.service.ready.connect(self.captured)
        self.service.failed.connect(self.capture_failed)
        self.hotkeys = HotkeyManager(app)
        self.hotkeys.activated.connect(self.hotkey)
        self.global_mouse = GlobalMouseManager(
            self,
            enable_native_hook=(app.platformName() == "windows"),
            fullscreen_game_provider=lambda: bool(getattr(self.hotkeys, "is_fullscreen_game_active", lambda: False)()),
        )
        self.global_mouse.triggered.connect(self._on_global_mouse_triggered)
        self.global_mouse.native_drag_started.connect(self._on_native_global_mouse_started)
        self.global_mouse.native_drag_released.connect(self._on_native_global_mouse_released)
        self.synthetic_copy_filter = SyntheticCopyMacroFilter(self, enabled=settings.ignore_copy_macros)
        app.installEventFilter(self.synthetic_copy_filter)
        self.tray = QSystemTrayIcon(app.windowIcon(), app)
        self.desktop_tools = DesktopTools(settings, self)
        self.desktop_tools.action_requested.connect(self.desktop_action)
        self.desktop_tools.settings_requested.connect(self.apply_desktop_settings)
        self.desktop_tools.configuration_requested.connect(self.open_settings)
        self.desktop_tools.error.connect(lambda message:self.notify(message,True))
        menu = QMenu()
        self.capture_action = menu.addAction("截图", self.start_capture)
        self.polygon_capture_action = menu.addAction("多边形截图", self.start_polygon_capture)
        self.long_capture_action = menu.addAction("长截图", self.start_long_capture)
        self.record_screen_action = menu.addAction("录制屏幕", self.start_record_capture)
        self.translate_capture_action = menu.addAction("截图翻译", self.start_translate_capture)
        self.pin_clipboard_action = menu.addAction("贴出剪贴板图片", self.pin_clipboard)
        self.restore_closed_pin_action = menu.addAction("恢复上次关闭的贴图", self.restore_last_closed_pin)
        self.restore_closed_pin_action.setEnabled(False)
        self.restore_pins_action = menu.addAction("恢复所有贴图交互", self.restore_pins)
        self.restore_pins_action.setEnabled(False)
        manager = menu.addMenu("贴图管理")
        self.pin_manager_menu = manager
        self.pin_manager_actions = {}
        for label, key, callback in (
            ("调整全部贴图至可见", "visible", self.ensure_pins_displayed),
            ("全部设为缩略图", "thumbnail", lambda: self.set_pins_thumbnail(True)),
            ("全部取消缩略图", "unthumbnail", lambda: self.set_pins_thumbnail(False)),
            ("全部隐藏 / 显示", "hide", self.toggle_pins_visibility),
            ("关闭全部贴图", "close", self.close_all_pins),
            ("销毁全部贴图", "destroy", self.destroy_all_pins),
            ("恢复贴图交互", "restore", self.restore_pins),
            ("清空关闭历史", "history", self.clear_closed_pins),
        ):
            self.pin_manager_actions[key] = manager.addAction(label, callback)
        manager.addSeparator()
        self.history_center_action = manager.addAction(HISTORY_TRAY_COMMANDS[0][0], self.open_history_panel)
        self.restore_group_pin_action = manager.addAction(HISTORY_TRAY_COMMANDS[1][0], self.restore_group_pin)
        self.next_pin_group_action = manager.addAction(
            HISTORY_TRAY_COMMANDS[2][0],
            lambda: self.handle_pin_group_token("pin_group_next"),
        )
        self.disable_shortcuts_action = menu.addAction("禁用快捷键")
        self.disable_shortcuts_action.setCheckable(True)
        self.disable_shortcuts_action.setChecked(self.settings.shortcuts_disabled)
        self.disable_shortcuts_action.toggled.connect(self.set_shortcuts_disabled)
        self.disable_game_shortcuts_action = menu.addAction("全屏游戏时禁用快捷键")
        self.disable_game_shortcuts_action.setCheckable(True)
        self.disable_game_shortcuts_action.setChecked(self.settings.shortcuts_disable_fullscreen_game)
        self.disable_game_shortcuts_action.toggled.connect(self.set_game_shortcuts_disabled)
        menu.addSeparator()
        self.configuration_action = menu.addAction("配置", self.open_settings)
        self.show_desktop_toolbar_action = menu.addAction("显示桌面工具栏", self.restore_desktop_tools)
        menu.addSeparator()
        self.quit_action = menu.addAction("退出", self.request_quit)
        self.tray_menu = menu
        self._refresh_tray_texts()
        self.tray.setContextMenu(menu)
        self.tray.activated.connect(self.tray_activated)
        self.tray.messageClicked.connect(self.save_notification_clicked)
        self.exit_on_settings_close = not QSystemTrayIcon.isSystemTrayAvailable()
        self.configure_hotkeys()
        self.refresh_pin_controls()
        app.screenAdded.connect(self.screen_added)
        app.screenRemoved.connect(self.display_changed)
        for screen in app.screens():
            screen.geometryChanged.connect(self.display_changed)
            screen.availableGeometryChanged.connect(self.display_changed)
        app.aboutToQuit.connect(self.shutdown)
        if archive_root is not None:
            self._load_pin_archive(archive_root)
        self._sync_system_integration()
        if self.settings.upgrade_mode != 0 and self.update_coordinator.manifest_path.is_file():
            self.update_coordinator.check_for_updates(self.settings.upgrade_type)
        elif self.settings.upgrade_mode != 0:
            QTimer.singleShot(900, self.release_updates.check_automatically)
        self._pin_ipc_queue = PinFileIpcQueue(archive_root)
        self._pin_ipc_timer = QTimer(self)
        self._pin_ipc_timer.setInterval(250)
        self._pin_ipc_timer.timeout.connect(self._poll_pin_file_ipc)
        if archive_root is not None:
            self._pin_ipc_timer.start()
            QTimer.singleShot(0, self.consume_startup_configuration_request)

    def notify(self, message, error=False):
        self._save_notification=None
        log.log(logging.ERROR if error else logging.INFO, message)
        self.last_message, self.last_error = message, error
        if self.settings_dialog is not None:
            self.settings_dialog.show_status(message)
        if self.tray.isVisible():
            self.tray.showMessage("PixelPin", message,
                                  QSystemTrayIcon.MessageIcon.Warning if error else QSystemTrayIcon.MessageIcon.Information, 3500)

    def refresh_tray_icon(self):
        if self.settings.tray_icon_mode == "hide":
            self.tray.hide()
            return
        icon = build_tray_icon(
            self.settings.tray_icon_mode,
            self.settings.tray_icon_color,
            self.settings.theme_color,
            shortcuts_disabled=self.settings.shortcuts_disabled,
        )
        self.tray.setIcon(icon)
        if not self.exit_on_settings_close and not self._shut_down and not self.exit_pending:
            self.tray.show()

    def configure_hotkeys(self):
        prepare_game_fn = getattr(self.hotkeys, "prepare_game_mode_flag", None)
        if callable(prepare_game_fn):
            prepare_game_fn(self.settings.shortcuts_disable_fullscreen_game)
        try:
            if hasattr(self.hotkeys, "configure_settings"):
                status = self.hotkeys.configure_settings(self.settings)
            else:
                status = self.hotkeys.configure(
                    self.settings.capture_hotkey,
                    self.settings.pin_hotkey,
                    self.settings.translate_hotkey,
                    self.settings.shortcuts_disabled,
                )
        except ValueError as exc:
            self.notify(str(exc), True)
            status = getattr(self.hotkeys, "status", {})
        self._sync_custom_tray_actions()
        self.global_mouse.configure(self.settings)
        self.disable_shortcuts_action.blockSignals(True)
        self.disable_shortcuts_action.setChecked(self.settings.shortcuts_disabled)
        self.disable_shortcuts_action.blockSignals(False)
        self.disable_game_shortcuts_action.blockSignals(True)
        self.disable_game_shortcuts_action.setChecked(self.settings.shortcuts_disable_fullscreen_game)
        self.disable_game_shortcuts_action.blockSignals(False)
        self.refresh_tray_icon()
        self.refresh_status()
        unavailable = [item["key"] for item in status.values() if not item["registered"] and not item.get("disabled")]
        if unavailable:
            self.notify(f"快捷键 {', '.join(unavailable)} 未注册。请检查占用，或在设置中改键。", True)
        elif self.settings.shortcuts_disabled:
            self.last_message, self.last_error = "全局快捷键已禁用，可从托盘操作。", False
        else:
            self.last_message, self.last_error = "快捷键已就绪。关闭配置窗口后仍驻留托盘。", False
        log.info("Hotkeys: %s", status)

    def _sync_custom_tray_actions(self):
        if not hasattr(self, "tray_menu") or not hasattr(self, "disable_shortcuts_action"):
            return
        for old_act in list(getattr(self, "_custom_tray_actions", ())):
            self.tray_menu.removeAction(old_act)
            old_act.deleteLater()
        self._custom_tray_actions = []
        try:
            custom_list = parse_custom_actions(self.settings.global_shortcut_actions)
        except ValueError:
            return
        for item in custom_list:
            if not item.enabled or not item.show_in_tray:
                continue
            qact = QMenu.addAction(self.tray_menu, item.name)
            self.tray_menu.removeAction(qact)
            qact.triggered.connect(
                lambda _checked=False, tok=item.token: self._dispatch_custom_token(tok, from_tray=True)
            )
            self.tray_menu.insertAction(self.disable_shortcuts_action, qact)
            self._custom_tray_actions.append(qact)

    def _toggle_all_pins_penetration(self):
        if not self.pins:
            return
        any_normal = any(not pin.click_through for pin in self.pins)
        for pin in self.pins:
            pin.set_click_through(any_normal)
        self.refresh_pin_controls()

    def _custom_action_handlers(self):
        return {
            "screenshot": lambda variant: (
                self._start_capture("copy")
                if variant == "copy"
                else (self.start_polygon_capture() if variant == "polygon" else self.start_capture())
            ),
            "delayScreenshot": lambda _variant: (
                self._delayed_capture_timer.start(3000),
                self.notify("3 秒后开始截图。"),
            ),
            "pin": lambda _variant: self.pin_clipboard(),
            "restorePin": lambda _variant: self.restore_last_closed_pin(),
            "pinWindows": lambda variant: (
                self.toggle_pins_visibility()
                if variant == "hideShow"
                else (
                    self.close_all_pins()
                    if variant == "closeAll"
                    else self._toggle_all_pins_penetration()
                )
            ),
            "translate": lambda _variant: self.start_translate_capture(),
            "ocr": lambda _variant: self.start_ocr_capture(),
            "longScreenshot": lambda _variant: self.start_long_capture(),
            "gif": lambda _variant: self.start_record_capture(),
            "tableRecognition": lambda _variant: self.start_table_recognition_capture(),
            "documentRecognition": lambda _variant: self.start_document_recognition_capture(),
            "formulaRecognition": lambda _variant: self.start_formula_recognition_capture(),
        }

    def _dispatch_custom_token(self, token: str, *, from_tray: bool = False) -> bool:
        return dispatch_custom_action(
            token,
            self.settings,
            self._custom_action_handlers(),
            from_tray=from_tray,
        )

    def refresh_status(self):
        try:
            self.display_mappings = screen_mappings(self.app)
        except Exception as exc:
            self.notify(str(exc), True)

    def hotkey(self, action):
        if isinstance(action, str) and action.startswith(CUSTOM_ACTION_PREFIX):
            self._dispatch_custom_token(action, from_tray=False)
            return
        if self.settings.shortcuts_disabled:
            return
        if isinstance(action, str) and self.handle_pin_group_token(action):
            return
        if action == "history_center":
            self.open_history_panel()
            return
        if action == "restore_group_pin":
            self.restore_group_pin()
            return
        if action == "capture":
            self.start_capture()
        elif action == "translate":
            self.start_translate_capture()
        elif action == "pin":
            self.pin_clipboard()

    def _on_global_mouse_triggered(
        self, action_target: str, start_pos: tuple[int, int], qt_button, *, native_drag: GlobalMouseDrag | None = None,
    ):
        if (
            self.settings.shortcuts_disabled
            or self.busy
            or self.session is not None
            or self.long_shot_session is not None
            or self.record_session is not None
            or self.exit_pending
        ):
            self.global_mouse.reset_state()
            return
        show_mask = resolve_global_mouse_show_mask(action_target, self.settings.global_mouse_display_mask)
        auto_action = None if action_target == "edit" else action_target
        self._global_mouse_drag_context = (start_pos, qt_button, show_mask)
        self._global_mouse_native_drag = native_drag
        self._start_capture(auto_action)

    def _on_native_global_mouse_started(self, drag: GlobalMouseDrag) -> None:
        self._on_global_mouse_triggered(drag.target, drag.start, drag.button, native_drag=drag)

    def _on_native_global_mouse_released(self, drag: GlobalMouseDrag) -> None:
        session = self.session
        if drag is not self._global_mouse_native_drag or drag.released_at is None or session is None or not session.dragging:
            return
        self._global_mouse_native_drag = None
        session.end_drag(drag.released_at)

    def start_capture(self):
        self._start_capture()

    def start_polygon_capture(self):
        self._start_capture(polygon_mode=True)

    def start_long_capture(self):
        self._start_capture("long_shot")

    def start_record_capture(self):
        self._start_capture("record")

    def start_translate_capture(self):
        self._start_capture("translate")

    def start_ocr_capture(self):
        self._start_capture('ocr')

    def start_document_recognition_capture(self):
        self._start_capture('ocr_doc')

    def start_table_recognition_capture(self):
        self._start_capture('ocr_table')

    def start_formula_recognition_capture(self):
        self._start_capture('latex_ocr')

    def prewarm_ocr(self):
        if not self._shut_down and not self.exit_pending:
            prewarm_local_ocr()

    def desktop_action(self, key):
        if self.exit_pending:
            return
        if key == 'history_center':
            self.open_history_panel()
            return
        if key == 'restore_group_pin':
            self.restore_group_pin()
            return
        if isinstance(key, str) and self.handle_pin_group_token(key):
            return
        if (
            self.busy
            or self.session is not None
            or self.long_shot_session is not None
            or self.record_session is not None
        ):
            return
        if key == 'screenshot':
            self.start_capture()
        elif key == 'polygonScreenshot':
            self.start_polygon_capture()
        elif key == 'longScreenshot':
            self.start_long_capture()
        elif key == 'gif':
            self.start_record_capture()
        elif key == 'pin':
            self.pin_clipboard()
        elif key == 'translate':
            self.start_translate_capture()
        elif key == 'ocr':
            self.start_ocr_capture()
        elif key == 'documentRecognition':
            self.start_document_recognition_capture()
        elif key == 'tableRecognition':
            self.start_table_recognition_capture()
        elif key == 'formulaRecognition':
            self.start_formula_recognition_capture()
        elif key == 'delayScreenshot':
            self._delayed_capture_timer.start(3000)
            self.notify('3 秒后开始截图。')

    def restore_desktop_tools(self):
        if self.settings.desktop_toolbar_mode == 2:
            self.apply_desktop_settings(replace(self.settings, desktop_toolbar_mode=0))
        self.desktop_tools.restore()

    def apply_desktop_settings(self, settings):
        # Merge only this module's fields; other modeless edits can be newer.
        fields = [key for key in Settings.__dataclass_fields__ if key.startswith('desktop_')]
        candidate = replace(self.settings, **{key: getattr(settings, key) for key in fields})
        candidate.validate()
        self.apply_settings(candidate)
        try:
            candidate.save()
        except OSError as exc:
            self.notify(f'桌面工具设置已应用，但未能保存：{exc}', True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(candidate)

    def _effective_capture_backend(self, settings=None):
        current = self.settings if settings is None else settings
        return effective_capture_backend(current.capture_screenshot_mode, current.capture_backend)

    def _start_capture(self, action=None, *, polygon_mode: bool = False):
        if (
            self.busy
            or self.session is not None
            or self.long_shot_session is not None
            or self.record_session is not None
            or self.exit_pending
        ):
            return
        self._paste_after_copy_timer.stop()
        self._capture_action = action
        self._capture_polygon_mode = bool(polygon_mode)
        self._capture_variables=foreground_save_variables() if self.app.platformName()=='windows' else {}
        self._delayed_capture_timer.stop()
        self.busy = True
        getattr(self, "_set_interactive_session_active", lambda _a: None)(True)
        backend = self._effective_capture_backend()
        QTimer.singleShot(0, lambda: self.service.capture(backend))

    def captured(self, frames, info):
        self.busy = False
        self.last_capture_info = info
        self._last_capture_mappings = [frame.mapping for frame in frames]
        self._last_capture_frames = list(frames)
        log.info("Capture: %s", info)
        if self.exit_pending:
            self._last_capture_frames = []
            self._try_quit()
            return
        try:
            desktop_bounds = PixelRect.union(frame.mapping.physical for frame in frames)
            history_areas = self.area_history.areas_for_desktop(
                desktop_bounds,
                self.settings.capture_history_areas_limit,
            )
            effective_last = (
                history_areas[-1]
                if history_areas
                else (self.last_selection if self.settings.capture_history_areas_limit > 0 else None)
            )
            initial_poly = bool(self._capture_polygon_mode)
            self._capture_polygon_mode = False
            gm_ctx = self._global_mouse_drag_context
            self._global_mouse_drag_context = None
            native_drag = self._global_mouse_native_drag if gm_ctx is not None else None
            show_mask = True if gm_ctx is None else bool(gm_ctx[2])
            self.session = CaptureSession(self.app, frames, self.settings.max_capture_pixels,
                                          detector=self.detector if self.settings.element_detection > 0 else None,
                                          measurement_options=MeasurementOptions(self.settings.information_unit,
                                              self.settings.information_show_position, self.settings.information_show_unit),
                                          magnifier_options=MagnifierOptions.from_settings(self.settings),
                                          last_selection=effective_last,
                                          preset_store=self.preset_store,
                                          auto_commit_action=self._capture_action,preferences=self.settings,
                                          history_areas=history_areas,
                                          screenshot_history=getattr(self, "screenshot_history", None),
                                          initial_polygon_mode=initial_poly,
                                          show_capture_mask=show_mask)
            self._capture_action = None
            self.session.measurement_options_changed.connect(self.save_measurement_options)
            self.session.magnifier_options_changed.connect(self.save_magnifier_options)
            self.session.confirm_close_changed.connect(self.save_confirm_close_option)
            self.session.function_buttons_changed.connect(self.save_capture_function_buttons)
            self.session.qrcode_copied.connect(self._on_capture_qrcode_copied)
            self.session.completed.connect(self.selection_completed)
            self.session.cancelled.connect(self.session_cancelled)
            self.session.failed.connect(lambda message: self.notify(message, True))
            self.session.show()
            if gm_ctx is not None:
                self.session.begin_drag(
                    gm_ctx[0], manual=True, button=gm_ctx[1], external_release=native_drag is not None,
                )
            self._trigger_screenshot_sound(ScreenshotSoundTiming.START_SCREENSHOT)
            log.info("Overlay shown: %s", [(w.windowTitle(), w.isVisible()) for w in self.session.windows])
            if native_drag is not None:
                self._on_native_global_mouse_released(native_drag)
        except Exception as exc:
            if self.session:
                self.session.dispose()
                self.session = None
            self.capture_failed(str(exc))

    def _set_interactive_session_active(self, active: bool) -> None:
        if not active:
            self._global_mouse_native_drag = None
        self.desktop_tools.set_capture_active(active)
        gm = getattr(self, "global_mouse", None)
        if gm is not None and hasattr(gm, "set_session_suspended"):
            gm.set_session_suspended(active)

    def capture_failed(self, message):
        self.busy = False
        getattr(self, "_set_interactive_session_active", lambda _a: None)(False)
        self._capture_action = None
        self._capture_polygon_mode = False
        self._global_mouse_drag_context = None
        self._last_capture_frames = []
        if self.exit_pending:
            self._try_quit()
            return
        self.open_settings()
        self.notify(f"截图未完成：{message}", True)

    def session_cancelled(self):
        self.session = None
        self._last_capture_frames = []
        getattr(self, "_set_interactive_session_active", lambda _a: None)(False)
        log.info("Capture cancelled")

    def _on_capture_qrcode_copied(self, _text: str):
        if hasattr(self, "clipboard_images") and self.clipboard_images is not None:
            self.clipboard_images.invalidate()
        self.notify("已复制二维码内容")

    def save_measurement_options(self, options):
        self.settings = replace(self.settings, information_unit=options.unit,
                                information_show_position=options.show_position,
                                information_show_unit=options.show_unit)
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"信息栏选项本次已应用，但未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def save_magnifier_options(self, options):
        self.settings = replace(self.settings, magnifier_color_format=options.color_format,
                                magnifier_relative_coords=options.relative_coordinates)
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"放大镜选项本次已应用，但未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def save_confirm_close_option(self, enabled):
        self.settings = replace(self.settings, capture_confirm_close_by_key=bool(enabled))
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"关闭确认选项本次已应用，但未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def save_capture_function_buttons(self, raw: str) -> None:
        self.settings = replace(self.settings, capture_function_buttons=raw)
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"截图工具栏已调整，但未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def selection_completed(self, image, rect, action):
        self.session = None
        getattr(self, "_set_interactive_session_active", lambda _a: None)(False)
        self.last_image = image
        self.last_selection = rect
        area_history = getattr(self, "area_history", None)
        screenshot_history = getattr(self, "screenshot_history", None)
        mappings = getattr(self, "_last_capture_mappings", None)
        frames_snapshot = list(getattr(self, "_last_capture_frames", ()))
        self._last_capture_frames = []
        if mappings:
            desktop_bounds = PixelRect.union(m.physical for m in mappings)
            if area_history is not None:
                try:
                    area_history.record(rect, desktop_bounds, self.settings.capture_history_areas_limit)
                except (OSError, ValueError) as exc:
                    log.warning("Failed to persist history screenshot area: %s", exc)
            if screenshot_history is not None and frames_snapshot:
                best_frame = frames_snapshot[0]
                best_area = -1
                for frame_item in frames_snapshot:
                    inter = frame_item.mapping.physical.intersection(rect)
                    area = (inter.width * inter.height) if inter is not None else 0
                    if area > best_area:
                        best_area = area
                        best_frame = frame_item
                try:
                    screenshot_history.record(
                        best_frame.image,
                        best_frame.mapping.physical,
                        rect,
                        desktop_bounds,
                        self.settings.capture_history_screenshots_limit,
                    )
                except (OSError, ValueError) as exc:
                    log.warning("Failed to persist history screenshot snapshot: %s", exc)
        log.info("Selection: %s, action=%s", rect, action)
        if action == "long_shot":
            self.start_long_screenshot_session(image, rect)
            return
        if action == "record":
            self.start_screen_record_session(rect)
            return
        if action == "win_pin":
            self.pin_window_roi(image, rect)
            return
        if action == "copy" and self.settings.capture_zoom_out_on_copy:
            app = getattr(self, "app", None)
            primary = app.primaryScreen() if app is not None else None
            fallback_dpr = primary.devicePixelRatio() if primary is not None else 1.0
            screen_dpr = resolve_selection_dpr(rect, mappings, fallback_dpr=fallback_dpr)
            image = scale_copied_image_for_hdpi(
                image,
                self.settings.capture_zoom_out_on_copy,
                screen_dpr,
            )
            self.last_image = image
        variables=dict(self._capture_variables,width=str(image.width()),height=str(image.height()))
        auto_types={
            'copy':(1,),'pin':(2,),'translate':(8,2),
            'ocr':(4,),'ocr_doc':(4,),'ocr_table':(4,),'latex_ocr':(4,),
            'save':(16,),'quick_save':(16,),'image_edit':(64,),
        }.get(action,())
        if self.settings.save_auto_enabled and any(self.settings.save_auto_types & bit for bit in auto_types):
            self.queue_save(image,'auto',variables=variables)
        if action == "save":
            self.save_image(image)
        elif action=='quick_save':
            self.queue_save(image,'quick',variables=variables)
        elif action == "translate":
            self.show_translation(image, origin_rect=rect, mappings=self._last_capture_mappings)
        elif action == 'ocr':
            self.show_ocr(image)
        elif action == 'ocr_doc':
            self.show_ai_recognition(image, 'document')
        elif action == 'ocr_table':
            self.show_ai_recognition(image, 'table')
        elif action == 'latex_ocr':
            self.show_ai_recognition(image, 'formula')
        elif action == 'image_edit':
            self.show_image_edit(image)
        elif action == 'print':
            self.print_image(image)
        else:
            sound_fn = getattr(self, "_trigger_screenshot_sound", None)
            if sound_fn is not None:
                if action == "pin":
                    sound_fn(ScreenshotSoundTiming.PIN_SCREENSHOT)
                elif action == "copy":
                    sound_fn(ScreenshotSoundTiming.COPY_SCREENSHOT)
            if action!='pin' or self.settings.capture_pin_copy:
                if action == "copy" and self.settings.capture_paste_after_copy:
                    self.clipboard_images.copy_image(
                        image,
                        self.settings,
                        variables=variables,
                        report=True,
                        paste_after_copy=True,
                    )
                else:
                    self.clipboard_images.copy_image(image,self.settings,variables=variables,report=action!='pin')
            if action == "pin":
                self.pin_image(image, origin_rect=rect, mappings=self._last_capture_mappings)

    def _grab_physical_selection(self, selection: PixelRect):
        if callable(self._long_shot_frame_grabber):
            return self._long_shot_frame_grabber(selection)
        app = getattr(self, "app", None)
        if app is not None and app.platformName() != "offscreen":
            direct = grab_selection_region_win32(selection, self.settings.max_capture_pixels)
            if not direct.isNull():
                return direct
            try:
                mappings = screen_mappings(app)
                frames = []
                for mapping in mappings:
                    if selection.intersection(mapping.physical) is None:
                        continue
                    qscr = qt_screen_for_mapping(app, mapping)
                    img = qscr.grabWindow(0).toImage().convertToFormat(QImage.Format.Format_RGB32)
                    img.setDevicePixelRatio(1)
                    if not img.isNull() and (img.width(), img.height()) == (
                        mapping.physical.width,
                        mapping.physical.height,
                    ):
                        frames.append(ScreenFrame(mapping, img, "Qt / Win32"))
                if frames:
                    return compose_selection(frames, selection, self.settings.max_capture_pixels)
            except Exception as exc:
                log.debug("Long screenshot live grab fallback: %s", exc)
        return self.last_image

    def start_long_screenshot_session(self, initial_image, rect: PixelRect):
        if self.long_shot_session is not None:
            self.long_shot_session.cancel()
        app = getattr(self, "app", None)
        primary = app.primaryScreen() if app is not None else None
        fallback_dpr = primary.devicePixelRatio() if primary is not None else 1.0
        screen_dpr = resolve_selection_dpr(rect, self._last_capture_mappings, fallback_dpr=fallback_dpr)
        getattr(self, "_set_interactive_session_active", lambda _a: None)(True)
        bar = LongScreenshotControlBar(
            rect,
            self.settings,
            self._grab_physical_selection,
            initial_frame=initial_image,
            dpr=screen_dpr,
        )
        bar.completed.connect(lambda img, act, r=rect: self._on_long_screenshot_completed(img, r, act))
        bar.cancelled.connect(self._on_long_screenshot_cancelled)
        bar.autoCropChanged.connect(self.save_long_shot_auto_crop_option)
        self.long_shot_session = bar
        bar.show_session()
        return bar

    def save_long_shot_auto_crop_option(self, enabled: bool):
        self.settings = replace(self.settings, long_shot_auto_crop=bool(enabled))
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"长截图自动裁剪选项本次已应用，但未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def _on_long_screenshot_cancelled(self):
        self.long_shot_session = None
        getattr(self, "_set_interactive_session_active", lambda _a: None)(False)

    def _grab_record_selection(self, selection: PixelRect):
        if callable(self._record_frame_grabber):
            return self._record_frame_grabber(selection)
        return self._grab_physical_selection(selection)

    def start_screen_record_session(self, rect: PixelRect):
        if self.record_session is not None:
            self.record_session.cancel()
        app = getattr(self, "app", None)
        primary = app.primaryScreen() if app is not None else None
        fallback_dpr = primary.devicePixelRatio() if primary is not None else 1.0
        screen_dpr = resolve_selection_dpr(rect, self._last_capture_mappings, fallback_dpr=fallback_dpr)
        getattr(self, "_set_interactive_session_active", lambda _a: None)(True)
        variables = dict(self._capture_variables, width=str(rect.width), height=str(rect.height))
        win = ScreenRecordWindow(
            rect,
            self.settings,
            self._grab_record_selection,
            dpr=screen_dpr,
            variables=variables,
        )
        win.exported.connect(self._on_screen_record_exported)
        win.cancelled.connect(self._on_screen_record_cancelled)
        win.error.connect(lambda msg: self.notify(msg, True))
        self.record_session = win
        win.show_session()
        return win

    def _on_screen_record_cancelled(self):
        self.record_session = None
        getattr(self, "_set_interactive_session_active", lambda _a: None)(False)

    def _on_screen_record_exported(self, saved_path: Path, mode: str):
        if self.record_session is not None and self.record_session._closed:
            self.record_session = None
            getattr(self, "_set_interactive_session_active", lambda _a: None)(False)
        if self.settings.save_after_actions:
            self.app.clipboard().setMimeData(
                file_clipboard_data(saved_path, self.settings.save_after_actions)
            )
        msg = f"录屏已保存：{saved_path}"
        if mode == "quick" and not self.settings.save_quick_notification:
            log.info(msg)
            self.last_message, self.last_error = msg, False
            return
        self.notify(msg)
        self._save_notification = (
            saved_path,
            self.settings.save_quick_notification_action,
            time.monotonic(),
        )

    def _on_long_screenshot_completed(self, image, rect: PixelRect, action: str):
        self.long_shot_session = None
        getattr(self, "_set_interactive_session_active", lambda _a: None)(False)
        if action == "copy" and self.settings.capture_zoom_out_on_copy:
            app = getattr(self, "app", None)
            primary = app.primaryScreen() if app is not None else None
            fallback_dpr = primary.devicePixelRatio() if primary is not None else 1.0
            screen_dpr = resolve_selection_dpr(rect, self._last_capture_mappings, fallback_dpr=fallback_dpr)
            image = scale_copied_image_for_hdpi(
                image,
                self.settings.capture_zoom_out_on_copy,
                screen_dpr,
            )
        self.last_image = image
        variables = dict(self._capture_variables, width=str(image.width()), height=str(image.height()))
        auto_bits = {
            "copy": (32, 1),
            "pin": (32, 2),
            "edit": (32, 2),
            "ocr": (32, 4),
            "save": (32, 16),
            "quick_save": (32, 16),
        }.get(action, (32,))
        if self.settings.save_auto_enabled and any(self.settings.save_auto_types & bit for bit in auto_bits):
            self.queue_save(image, "auto", variables=variables)
        if action == "save":
            self.save_image(image)
        elif action == "quick_save":
            self.queue_save(image, "quick", variables=variables)
        elif action == "ocr":
            self.show_ocr(image)
        elif action == "edit":
            if self.settings.capture_pin_copy:
                self.clipboard_images.copy_image(image, self.settings, variables=variables, report=False)
            pin = self.pin_image(image, origin_rect=rect, mappings=self._last_capture_mappings)
            pin.set_markup_bar_visible(True)
        elif action == "pin":
            sound_fn = getattr(self, "_trigger_screenshot_sound", None)
            if sound_fn is not None:
                sound_fn(ScreenshotSoundTiming.PIN_SCREENSHOT)
            if self.settings.capture_pin_copy:
                self.clipboard_images.copy_image(image, self.settings, variables=variables, report=False)
            self.pin_image(image, origin_rect=rect, mappings=self._last_capture_mappings)
        else:
            sound_fn = getattr(self, "_trigger_screenshot_sound", None)
            if sound_fn is not None:
                sound_fn(ScreenshotSoundTiming.COPY_SCREENSHOT)
            if self.settings.capture_paste_after_copy:
                self.clipboard_images.copy_image(
                    image,
                    self.settings,
                    variables=variables,
                    report=True,
                    paste_after_copy=True,
                )
            else:
                self.clipboard_images.copy_image(image, self.settings, variables=variables, report=True)

    def _trigger_screenshot_sound(self, timing_flag):
        if self._shut_down or self.exit_pending:
            return False
        app = getattr(self, "app", None)
        platform_name = app.platformName() if app is not None else None
        return trigger_screenshot_sound(
            self.settings.capture_sound_timing,
            int(timing_flag),
            player=getattr(self, "_sound_player", None),
            platform_name=platform_name,
        )

    def image_copied(self,width,height,report):
        if report:
            self.notify(f'已复制 {width} × {height} 像素截图')

    def _on_clipboard_data_changed(self):
        if not self.clipboard_images._publishing:
            self._paste_after_copy_timer.stop()

    def schedule_paste_after_copy(self):
        if self.exit_pending or self._shut_down or not self.settings.capture_paste_after_copy:
            return
        self._paste_after_copy_timer.start(PASTE_AFTER_COPY_DELAY_MS)

    def _execute_paste_after_copy(self):
        if (
            self.exit_pending
            or self._shut_down
            or self.busy
            or self.session is not None
            or not self.settings.capture_paste_after_copy
        ):
            return
        if self._paste_executor is not None:
            self._paste_executor()
            return
        if self.app.platformName() == "windows":
            paste_if_input_focused()

    def copy_pin_image(self,image):
        self.clipboard_images.copy_image(image,self.settings,variables=self._capture_variables)

    def pin_clipboard(self):
        if self.session is not None:
            self.session.commit("pin")
            return None
        if self.busy or self.exit_pending:
            return None
        cb = self.app.clipboard()
        mime_data = cb.mimeData() if hasattr(cb, "mimeData") else None
        resolved = resolve_pin_mime_data(
            mime_data,
            self.settings.pin_supported_types,
            fallback_image=self.last_image,
        )
        if resolved is None and (self.settings.pin_supported_types & int(PinSupportedType.IMAGE)):
            raw_img = cb.image() if hasattr(cb, "image") else None
            if raw_img is not None and not raw_img.isNull():
                resolved = ResolvedPinPayload(PinSupportedType.IMAGE, raw_img)
        if resolved is None or resolved.image.isNull():
            self.notify("剪贴板没有可贴图的内容。请先截图，或从其他应用复制已启用类型的内容。")
            return None
        return self._pin_resolved_payload(resolved)

    def _pin_resolved_payload(self, resolved):
        image = resolved.image
        digest = compute_pin_image_digest(image)
        matched = next((pin for pin in self.pins if getattr(pin, "image_digest", b"") == digest), None)
        if matched is not None:
            action = self.settings.pin_repeat_action
            if action == RepeatPinAction.NO_ACTION:
                return None
            if action == RepeatPinAction.SHAKE_WINDOW:
                if matched in self._hidden_pins and not self.settings.pin_keep_hidden_on_new:
                    self._reveal_hidden_pins()
                matched.play_attention_shake()
                matched.raise_()
                matched.activateWindow()
                return matched
            if action == RepeatPinAction.RESTORE_LAST_CLOSED:
                return self.restore_last_closed_pin()
        return self.pin_image(image)

    def pin_files(self, paths):
        """Pin local files via the unified QMimeData URL pipeline (0x140094f60 -> 0x1400cba10)."""
        if self.busy or self.exit_pending or self._shut_down:
            return []
        created = []
        for raw_path in paths:
            candidate = Path(raw_path)
            if not candidate.exists():
                continue
            mime_data = QMimeData()
            mime_data.setUrls([QUrl.fromLocalFile(str(candidate.resolve()))])
            resolved = resolve_pin_mime_data(
                mime_data,
                self.settings.pin_supported_types,
            )
            if resolved is not None and not resolved.image.isNull():
                pin = self._pin_resolved_payload(resolved)
                if pin is not None:
                    created.append(pin)
        return created

    def _poll_pin_file_ipc(self):
        if self._shut_down or self.exit_pending:
            return
        pending = self._pin_ipc_queue.drain_pin_files()
        if pending:
            self.pin_files(pending)

    def _next_pin_timestamp(self):
        self._pin_timestamp = max(time.time_ns(), self._pin_timestamp + 1)
        return self._pin_timestamp

    def _load_pin_archive(self, root):
        try:
            store = PinHistoryStore(root)
            entries = store.list_records()
        except (OSError, ValueError, sqlite3.Error) as exc:
            self._pin_archive_failed(str(exc))
            return
        self._pin_archive = PinHistoryWriter(store, self)
        self._pin_archive.failed.connect(self._pin_archive_failed)
        self._pin_archive.stored.connect(self._pin_archive_stored)
        self.pin_groups = PinGroupStore(store)
        if hasattr(self.desktop_tools, "set_history_entry"):
            self.desktop_tools.set_history_entry(True)
        self._pin_timestamp = max((max(entry.created, entry.closed or 0) for entry in entries), default=0)
        self.closed_pins = [entry for entry in entries if entry.closed is not None]
        self._trim_closed_pins()
        if self.settings.pin_restore_on_startup:
            for entry in sorted((item for item in entries if item.closed is None), key=lambda item: item.created):
                try:
                    snapshot = store.read(entry.key)
                    pin = PinWindow.from_snapshot(snapshot, self.settings)
                except (OSError, ValueError, sqlite3.Error) as exc:
                    self._pin_archive_failed(str(exc))
                    continue
                self._register_pin(pin, entry, activate=False, hidden=snapshot.hidden)
            self._apply_pin_group_visibility()
        self.refresh_pin_controls()

    def _pin_archive_failed(self, message):
        message = f'贴图档案操作失败：{message}'
        if self.last_message != message:
            self.notify(message, True)

    def _pin_archive_stored(self, record):
        # Retain the in-memory snapshot until the database commit succeeds.
        record.snapshot = None

    def _schedule_pin_archive(self, pin):
        if self._pin_archive is not None and pin in self._pin_records and not self._shut_down:
            self._dirty_pins.add(pin)
            self._pin_archive_timer.start()

    def _write_open_pin(self, pin):
        if getattr(pin, "window_roi_session", None) is not None:
            self._dirty_pins.discard(pin)
            return
        entry = self._pin_records.get(pin)
        if self._pin_archive is not None and entry is not None:
            snapshot = replace(pin.snapshot(), hidden=pin in self._hidden_pins)
            self._pin_archive.write(PinRecord(entry.key, entry.created, snapshot=snapshot),
                                    self.settings.pin_history_limit)
        self._dirty_pins.discard(pin)

    def _flush_pin_archive(self, *, all_pins=False):
        self._pin_archive_timer.stop()
        if self._pin_archive is not None:
            for pin in list(self.pins if all_pins else self._dirty_pins):
                self._write_open_pin(pin)

    def _trim_closed_pins(self):
        limit = self.settings.pin_history_limit
        if len(self.closed_pins) > limit:
            del self.closed_pins[:len(self.closed_pins) - limit]
        if self._pin_archive is not None:
            self._pin_archive.trim(limit)

    def _ensure_pin_groups(self) -> PinGroupStore | None:
        if self.pin_groups is None:
            if self._pin_archive is None:
                try:
                    self._load_pin_archive(data_directory())
                except Exception as exc:
                    self._pin_archive_failed(str(exc))
                    return None
            elif self.pin_groups is None:
                self.pin_groups = PinGroupStore(self._pin_archive.store)
        return self.pin_groups

    def _apply_pin_group_visibility(self):
        if self.pin_groups is None:
            return
        key_to_pin = {entry.key: pin for pin, entry in self._pin_records.items() if pin in self.pins}
        if not key_to_pin:
            return
        user_hidden_keys = {
            entry.key for pin, entry in self._pin_records.items() if pin in self._hidden_pins
        }
        vis = self.pin_groups.visibility_for(key_to_pin.keys(), user_hidden=user_hidden_keys)
        for key, should_show in vis.items():
            pin = key_to_pin[key]
            if should_show:
                was_group_hidden = pin in self._group_hidden_pins
                self._group_hidden_pins.discard(pin)
                if (
                    (was_group_hidden or not pin.isVisible())
                    and pin not in self._hidden_pins
                    and pin not in self._save_hidden_pins
                ):
                    pin.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating, True)
                    pin.show()
                    pin.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating, False)
            else:
                if pin not in self._hidden_pins:
                    self._group_hidden_pins.add(pin)
                if pin.isVisible():
                    pin.hide()

    def handle_pin_group_token(self, token: str) -> bool:
        groups = self.pin_groups
        if groups is None:
            return False
        try:
            switched = dispatch_pin_group_action(token, groups)
        except ValueError as exc:
            self.notify(str(exc), True)
            return False
        if switched is None:
            return False
        self._apply_pin_group_visibility()
        if self.history_panel is not None and isValid(self.history_panel):
            self.history_panel.refresh()
        self.refresh_pin_controls()
        return True

    def _register_pin(
        self,
        pin: PinWindow,
        entry=None,
        *,
        activate=True,
        hidden=False,
        group_key: str | None = None,
        auto_ocr: bool = True,
    ) -> PinWindow:
        pin.multi_select_manager = self.pin_multi_select
        pin.set_preferences(self.settings)
        pin.copy_handler=self.copy_pin_image
        pin.text_copy_handler=self._copy_pin_plain_text
        pin.ocr_confirm_handler=self.show_pin_ocr_confirmation
        pin.ai_recognize_handler=self.show_pin_ai_recognition
        pin.image_edit_handler=self.show_pin_image_edit
        pin.print_handler=self.print_pin_image
        pin.replace_handler=self.replace_pin_from_mime_data
        pin.convert_to_image_pin_handler=self.convert_window_pin_to_image_pin
        pin.closed.connect(self.pin_closed)
        pin.save_requested.connect(self.save_image)
        pin.state_changed.connect(self.refresh_pin_controls)
        pin.shake_requested.connect(self.pin_shaken)
        pin.confirmation_flags_changed.connect(self.pin_confirmation_flags_changed)
        pin.taskbar_icon_preference_changed.connect(self.pin_taskbar_preference_changed)
        if self._pin_archive is not None:
            pin.state_changed.connect(lambda: self._schedule_pin_archive(pin))
            pin.snapshot_changed.connect(lambda: self._schedule_pin_archive(pin))
        rec = entry if entry is not None else PinRecord(uuid4().hex, self._next_pin_timestamp())
        self._pin_records[pin] = rec
        if self.pin_groups is not None:
            if entry is None:
                try:
                    self.pin_groups.assign(rec.key, group_key)
                except ValueError:
                    pass
            elif group_key is not None:
                try:
                    self.pin_groups.assign(rec.key, group_key)
                except ValueError:
                    pass
            if self.pin_groups.group_for(rec.key) != self.pin_groups.active_group:
                self._group_hidden_pins.add(pin)
        self.pins.append(pin)
        if hidden:
            self._hidden_pins.add(pin)
        elif pin in self._group_hidden_pins:
            pin.hide()
        elif not activate:
            pin.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating, True)
            pin.show()
            pin.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating, False)
        else:
            pin.show()
            pin.raise_()
            pin.activateWindow()
            self.pin_multi_select.record_active_pin(pin, holding_multi_modifier=False)
        self._write_open_pin(pin)
        if entry is None and auto_ocr:
            pin.maybe_start_default_ocr()
        self.refresh_pin_controls()
        return pin

    def pin_image(self, image, origin_rect=None, mappings=None, *, auto_ocr=True):
        pin = PinWindow(image, origin_rect=origin_rect, mappings=mappings,preferences=self.settings)
        pin.set_always_on_top(self.settings.pin_default_topmost)
        if not self.settings.pin_keep_hidden_on_new:
            self._reveal_hidden_pins()
        self._register_pin(pin, auto_ocr=auto_ocr)
        log.info("Pin opened: %sx%s origin=%s", image.width(), image.height(), origin_rect)
        return pin

    def pin_window_roi(self, fallback_image, selection: PixelRect):
        exclude = [int(p.winId()) for p in self.pins]
        detected = self.window_pin_backend.detect_window_at(selection, exclude_hwnds=exclude)
        if detected is None:
            self.notify("未能探测到可映射的顶层窗口，已回退为静态图片贴图。")
            return self.pin_image(fallback_image, origin_rect=selection, mappings=self._last_capture_mappings)

        roi_img = self.window_pin_backend.capture_roi_image(detected)
        if roi_img.isNull():
            roi_img = fallback_image
        pin = PinWindow(
            roi_img,
            origin_rect=detected.selected_screen_rect,
            mappings=self._last_capture_mappings,
            preferences=self.settings,
        )
        pin.set_always_on_top(self.settings.pin_default_topmost)
        w_session = WindowRoiSession(
            detected,
            self.window_pin_backend,
            hide_original=self.settings.pin_hide_original_window,
            parent=pin,
        )
        if not pin.attach_window_roi_session(w_session):
            pin.close()
            self.notify("注册实时窗口映射失败，已回退为静态图片贴图。")
            return self.pin_image(fallback_image, origin_rect=selection, mappings=self._last_capture_mappings)

        if not self.settings.pin_keep_hidden_on_new:
            self._reveal_hidden_pins()
        self._register_pin(pin)
        log.info(
            "Window Pin opened: hwnd=%s roi=%s hide_original=%s",
            hex(detected.hwnd),
            detected.source_roi_rect,
            self.settings.pin_hide_original_window,
        )
        return pin

    def convert_window_pin_to_image_pin(self, source_pin: PinWindow) -> PinWindow | None:
        if self._shut_down or self.exit_pending or source_pin.window_roi_session is None:
            return None
        captured = source_pin.export_image()
        if captured is None or captured.isNull():
            self.notify("无法抓取窗口画面以转换为图片贴图。", True)
            return None
        source_center = source_pin.content_global_rect().center()
        saved_zoom = source_pin.zoom
        saved_opacity = source_pin.opacity
        new_pin = self.pin_image(captured)
        new_pin.set_opacity(saved_opacity)
        new_pin.set_zoom(saved_zoom)
        new_pin.move(compute_aligned_pin_pos(source_center, new_pin.size()))
        if self.settings.pin_ensure_displayed:
            new_pin.ensure_displayed()
        new_pin.raise_()
        new_pin.activateWindow()
        self._write_open_pin(new_pin)
        source_pin.close_as_replaced_source(destroy=True)
        return new_pin

    def replace_pin_from_mime_data(self, source_pin: PinWindow, mime_data) -> PinWindow | None:
        if self.busy or self.exit_pending or self._shut_down:
            return None
        image = extract_replaceable_image(mime_data, self.settings.pin_supported_types)
        if image is None or image.isNull():
            return None
        source_center = source_pin.content_global_rect().center()
        new_pin = self.pin_image(image)
        new_pin.move(compute_aligned_pin_pos(source_center, new_pin.size()))
        if self.settings.pin_ensure_displayed:
            new_pin.ensure_displayed()
        new_pin.raise_()
        new_pin.activateWindow()
        self._write_open_pin(new_pin)

        action = self.settings.pin_replace_action
        if action == ReplacePinAction.DESTROY_SOURCE_PIN:
            source_pin.close_as_replaced_source(destroy=True)
        elif action == ReplacePinAction.CLOSE_SOURCE_PIN:
            source_pin.close_as_replaced_source(destroy=False)
        return new_pin

    def pin_closed(self, pin):
        if pin in self.pins:
            self.pins.remove(pin)
        self._dirty_pins.discard(pin)
        self._hidden_pins.discard(pin)
        self._group_hidden_pins.discard(pin)
        self._save_hidden_pins.discard(pin)
        if self._shake_owner is pin:
            self._shake_owner = None
        entry = self._pin_records.pop(pin, None)
        limit = self.settings.pin_history_limit
        if entry is not None and not self._shut_down and not self.exit_pending:
            if limit and pin.record_close_history:
                closed = PinRecord(entry.key, entry.created, self._next_pin_timestamp(), pin.snapshot())
                self.closed_pins.append(closed)
                if len(self.closed_pins) > limit:
                    del self.closed_pins[:-limit]
                if self._pin_archive is not None:
                    self._pin_archive.write(closed, limit)
            elif self._pin_archive is not None:
                self._pin_archive.delete(entry.key)
        if self.history_panel is not None and isValid(self.history_panel) and not self._shut_down:
            QTimer.singleShot(260, lambda: self.history_panel.refresh() if self.history_panel is not None and isValid(self.history_panel) else None)
        self.refresh_pin_controls()
        log.info("Pin closed (record_history=%s)", getattr(pin, "record_close_history", True))

    def restore_group_pin(self):
        return self.restore_last_closed_pin(active_group_only=True)

    def restore_last_closed_pin(self, *, active_group_only: bool = False):
        by_creation = self.settings.pin_restore_order == 1
        live_keys = {rec.key for p, rec in self._pin_records.items() if p in self.pins}
        candidate_list = [item for item in self.closed_pins if item.key not in live_keys]
        if self.pin_groups is not None:
            active_grp = self.pin_groups.active_group
            group_candidates = [
                item for item in candidate_list if self.pin_groups.group_for(item.key) == active_grp
            ]
            if group_candidates or active_group_only:
                candidate_list = group_candidates
            if not candidate_list and self._pin_archive is not None:
                db_rec = self.pin_groups.latest_closed(by_creation=by_creation, group_key=active_grp)
                if db_rec is not None and db_rec.key not in live_keys:
                    candidate_list = [db_rec]
                else:
                    archived = [
                        rec
                        for rec in self._pin_archive.store.list_records()
                        if rec.closed is not None and rec.key not in live_keys
                    ]
                    grp_archived = [
                        rec for rec in archived if self.pin_groups.group_for(rec.key) == active_grp
                    ]
                    if grp_archived or active_group_only:
                        candidate_list = grp_archived
                    else:
                        candidate_list = archived
        if not candidate_list:
            self.notify("没有可恢复的已关闭贴图。")
            return None
        entry = (
            max(candidate_list, key=lambda item: (item.created, item.closed or 0))
            if by_creation
            else max(candidate_list, key=lambda item: (item.closed or 0, item.created))
        )
        try:
            snapshot = entry.snapshot
            if snapshot is None and self._pin_archive is not None:
                snapshot = self._pin_archive.store.read(entry.key)
            if snapshot is None:
                raise ValueError("历史贴图快照不可用")
            pin = PinWindow.from_snapshot(snapshot, self.settings)
        except (OSError, ValueError, sqlite3.Error) as exc:
            self._pin_archive_failed(str(exc))
            return None
        self.closed_pins = [item for item in self.closed_pins if item.key != entry.key]
        restored_rec = PinRecord(entry.key, entry.created)
        self._register_pin(pin, restored_rec)
        if self.history_panel is not None and isValid(self.history_panel):
            self.history_panel.refresh()
        log.info("Pin restored from close history")
        return pin

    def _on_history_pin_restore_requested(self, pin_key: str, snapshot):
        if self._shut_down or self.exit_pending:
            return None
        existing = next(
            (p for p, rec in self._pin_records.items() if rec.key == pin_key and p in self.pins),
            None,
        )
        if existing is not None:
            if self.pin_groups is not None:
                grp = self.pin_groups.group_for(pin_key)
                if grp != self.pin_groups.active_group:
                    self.pin_groups.activate(grp)
                    self._apply_pin_group_visibility()
            if existing in self._hidden_pins:
                self._hidden_pins.discard(existing)
            existing.show()
            existing.raise_()
            existing.activateWindow()
            return existing
        mem_match = next((item for item in self.closed_pins if item.key == pin_key), None)
        created_ts = mem_match.created if mem_match is not None else self._next_pin_timestamp()
        if mem_match is None and self._pin_archive is not None:
            for row in self._pin_archive.store.list_records():
                if row.key == pin_key:
                    created_ts = row.created
                    break
        if self.pin_groups is not None:
            grp = self.pin_groups.group_for(pin_key)
            if grp != self.pin_groups.active_group:
                self.pin_groups.activate(grp)
                self._apply_pin_group_visibility()
        pin = PinWindow.from_snapshot(snapshot, self.settings)
        self.closed_pins = [item for item in self.closed_pins if item.key != pin_key]
        self._register_pin(pin, PinRecord(pin_key, created_ts))
        if self.history_panel is not None and isValid(self.history_panel):
            self.history_panel.refresh()
        return pin

    def _on_history_screenshot_pin_requested(self, image: QImage, group_key: str):
        if self._shut_down or self.exit_pending or image is None or image.isNull():
            return None
        pin = PinWindow(image, preferences=self.settings)
        pin.set_always_on_top(self.settings.pin_default_topmost)
        if not self.settings.pin_keep_hidden_on_new:
            self._reveal_hidden_pins()
        return self._register_pin(pin, group_key=group_key or None)

    def _on_history_discarded_pins(self, discarded_keys):
        key_set = set(discarded_keys or ())
        if not key_set:
            return
        self.closed_pins = [item for item in self.closed_pins if item.key not in key_set]
        for pin in list(self.pins):
            rec = self._pin_records.get(pin)
            if rec is not None and rec.key in key_set:
                self._dirty_pins.discard(pin)
                pin.close_as_replaced_source(destroy=True)
        self.refresh_pin_controls()

    def open_history_panel(self):
        if self._shut_down or self.exit_pending:
            return None
        groups = self._ensure_pin_groups()
        if groups is None:
            return None
        self._flush_pin_archive(all_pins=True)
        if self.history_panel is None or not isValid(self.history_panel):
            panel = HistoryPanel(
                groups,
                self.screenshot_history,
                effect=self.settings.glass_effect,
            )
            panel.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
            panel.pin_restore_requested.connect(self._on_history_pin_restore_requested)
            panel.screenshot_pin_requested.connect(self._on_history_screenshot_pin_requested)
            panel.discarded_pins.connect(self._on_history_discarded_pins)
            panel.active_group_changed.connect(
                lambda _grp: (self._apply_pin_group_visibility(), self.refresh_pin_controls())
            )
            panel.destroyed.connect(lambda *_: setattr(self, "history_panel", None))
            self.history_panel = panel
        else:
            self.history_panel.refresh()
        self.history_panel.show()
        self.history_panel.raise_()
        self.history_panel.activateWindow()
        return self.history_panel

    def refresh_pin_controls(self):
        enabled = any(pin.click_through for pin in self.pins)
        self.restore_pins_action.setEnabled(enabled)
        has_closed = bool(self.closed_pins)
        if not has_closed and self.pin_groups is not None:
            has_closed = self.pin_groups.latest_closed() is not None
        self.restore_closed_pin_action.setEnabled(has_closed)
        if hasattr(self, "restore_group_pin_action"):
            self.restore_group_pin_action.setEnabled(has_closed)
        for key, action in self.pin_manager_actions.items():
            action.setEnabled(has_closed if key == "history" else bool(self.pins))

    def show_translation(self, image, origin_rect=None, mappings=None):
        # REA 0x14012f910: TranslationMode == 1 -> Image to Text window;
        # TranslationMode == 2 (default) -> in-place pin translation at screen origin.
        if self.settings.translate_mode == 1:
            window = TranslateWindow(image, self.settings)
            window.pin_requested.connect(self.pin_image)
            window.settings_requested.connect(self.open_settings)
            window.closed.connect(self._translate_window_closed)
            self.translate_windows.append(window)
            window.show()
            window.raise_()
            window.activateWindow()
            return window
        pin = self.pin_image(image, origin_rect=origin_rect, mappings=mappings, auto_ocr=False)
        pin.translation = PinTranslation(pin, self.settings)
        pin.translation.failed.connect(lambda message: self.notify(message, True))
        pin.translation.start()
        return pin

    def _translate_window_closed(self, window):
        if window in self.translate_windows:
            self.translate_windows.remove(window)

    def _copy_pin_plain_text(self, text: str):
        self.clipboard_images.invalidate()
        self.app.clipboard().setText(text)
        self.notify('已复制识别文本')

    def show_pin_ocr_confirmation(
        self,
        pin: PinWindow,
        *,
        confirm_flag: int,
        initial_text: str | None = None,
        cached_result=None,
        allow_close_source_pin: bool = False,
    ):
        source_img = None if initial_text is not None else pin.export_image()
        window = OcrWindow(
            source_img,
            self.settings,
            clipboard=self.app.clipboard(),
            confirm_flag=confirm_flag,
            initial_text=initial_text,
            cached_result=cached_result,
            allow_close_source_pin=allow_close_source_pin,
        )
        self.clipboard_images.intent_started.connect(window.invalidate_direct_copy)
        window.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        window.closed.connect(self.ocr_closed)
        window.copied.connect(lambda _text: self.notify('已复制识别文本'))
        window.failed.connect(lambda message: self.notify(message, True))
        window.remove_spaces_changed.connect(self.ocr_remove_spaces_changed)
        pin_ref = weakref.ref(pin)
        if allow_close_source_pin:
            window.result_updated.connect(
                lambda res: (
                    pin_ref().set_ocr_result(res)
                    if pin_ref() is not None and isValid(pin_ref()) and not pin_ref()._closed
                    else None
                )
            )
            window.close_source_requested.connect(
                lambda: (
                    pin_ref().request_close(source="ocr")
                    if pin_ref() is not None and isValid(pin_ref()) and not pin_ref()._closed
                    else None
                )
            )
        self.ocr_windows.append(window)
        window.show()
        window.raise_()
        window.activateWindow()
        return window

    def show_ocr(self, image):
        for previous in list(self.ocr_windows):
            if previous.direct_copy:
                previous.close_for_shutdown()
        if not self.settings.ocr_confirmation & 1:
            self.clipboard_images.invalidate()
        window = OcrWindow(image,self.settings,clipboard=self.app.clipboard())
        self.clipboard_images.intent_started.connect(window.invalidate_direct_copy)
        window.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        window.closed.connect(self.ocr_closed)
        window.copied.connect(lambda text:self.notify('已复制识别文本'))
        window.failed.connect(lambda message:self.notify(message,True))
        window.remove_spaces_changed.connect(self.ocr_remove_spaces_changed)
        self.ocr_windows.append(window)
        if not window.direct_copy:
            window.show()
            window.raise_()
            window.activateWindow()
        window.start_recognition()
        return window

    def show_ai_recognition(self, image, mode: str):
        cls_map = {
            "table": TableRecognitionWindow,
            "document": DocumentRecognitionWindow,
            "formula": FormulaRecognitionWindow,
        }
        win_cls = cls_map.get(mode)
        if win_cls is None:
            raise ValueError(f"未知识别模式：{mode}")
        window = win_cls(image, self.settings, clipboard=self.app.clipboard())
        window.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        window.closed.connect(self._ai_recognition_closed)
        window.copied.connect(lambda _text: (self.clipboard_images.invalidate(), self.notify("已复制识别结果")))
        window.exported.connect(self._on_ai_recognition_exported)
        window.failed.connect(lambda message: self.notify(message, True))
        if isinstance(window, FormulaRecognitionWindow):
            window.pin_latex_requested.connect(self._pin_latex_from_formula_window)
        self.ai_recognition_windows.append(window)
        window.show()
        window.raise_()
        window.activateWindow()
        window.start_recognition()
        return window

    def show_pin_ai_recognition(self, pin: PinWindow, mode: str):
        if self._shut_down or self.exit_pending:
            return None
        captured = pin.export_image()
        if captured is None or captured.isNull():
            self.notify("无法获取贴图图像用于识别。", True)
            return None
        return self.show_ai_recognition(captured, mode)

    def _pin_latex_from_formula_window(self, latex_text: str):
        mime = QMimeData()
        mime.setText(latex_text)
        resolved = resolve_pin_mime_data(
            mime,
            int(PinSupportedType.ALL),
        )
        if resolved is not None and not resolved.image.isNull():
            self._pin_resolved_payload(resolved)

    def _on_ai_recognition_exported(self, saved_path: Path):
        msg = f"已导出文件：{saved_path}"
        self.notify(msg)
        self._save_notification = (
            saved_path,
            self.settings.save_quick_notification_action,
            time.monotonic(),
        )

    def _ai_recognition_closed(self, window):
        if window in self.ai_recognition_windows:
            self.ai_recognition_windows.remove(window)

    def show_image_edit(self, image):
        if self._shut_down or self.exit_pending or image is None or image.isNull():
            return None
        window = ImageEditWindow(image, self.settings)
        window.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        window.action_triggered.connect(self._on_image_edit_action)
        window.closed.connect(self._image_edit_closed)
        self.image_edit_windows.append(window)
        window.show()
        window.raise_()
        window.activateWindow()
        return window

    def show_pin_image_edit(self, pin: PinWindow):
        if self._shut_down or self.exit_pending:
            return None
        captured = pin.export_image()
        if captured is None or captured.isNull():
            self.notify("无法获取贴图图像用于编辑。", True)
            return None
        return self.show_image_edit(captured)

    def _on_image_edit_action(self, edited_image: QImage, act: str):
        if self._shut_down or self.exit_pending or edited_image is None or edited_image.isNull():
            return
        self.last_image = edited_image
        variables = dict(
            self._capture_variables,
            width=str(edited_image.width()),
            height=str(edited_image.height()),
        )
        if act == "copy_close":
            self.clipboard_images.copy_image(edited_image, self.settings, variables=variables, report=True)
        elif act == "pin":
            if self.settings.capture_pin_copy:
                self.clipboard_images.copy_image(edited_image, self.settings, variables=variables, report=False)
            self.pin_image(edited_image)
        elif act == "save":
            self.save_image(edited_image)
        elif act == "quick_save":
            self.queue_save(edited_image, "quick", variables=variables)
        elif act == "ocr":
            self.show_ocr(edited_image)
        elif act == "ocr_doc":
            self.show_ai_recognition(edited_image, "document")
        elif act == "ocr_table":
            self.show_ai_recognition(edited_image, "table")
        elif act == "translate":
            self.show_translation(edited_image)
        elif act == "print":
            self.print_image(edited_image)

    def _image_edit_closed(self, window):
        if window in self.image_edit_windows:
            self.image_edit_windows.remove(window)

    def print_pin_image(self, pin: PinWindow) -> bool:
        if self._shut_down or self.exit_pending:
            return False
        captured = pin.export_image()
        if captured is None or captured.isNull():
            self.notify("无法获取贴图图像用于打印。", True)
            return False
        return self.print_image(captured)

    def print_image(self, image: QImage) -> bool:
        if self._shut_down or self.exit_pending or image is None or image.isNull():
            return False
        try:
            ok = print_qimage(image, dialog_runner=self._print_dialog_runner)
            if ok:
                self.notify("已发送打印任务")
            return ok
        except Exception as exc:
            self.notify(f"打印失败：{exc}", True)
            return False

    def ocr_closed(self, window):
        if window in self.ocr_windows:
            self.ocr_windows.remove(window)
        self.clipboard_images.intent_started.disconnect(window.invalidate_direct_copy)
        if not window._shutdown and window.dont_ask.isChecked():
            clear_bit = int(getattr(window, "confirm_flag", 1))
            self.settings = replace(self.settings, ocr_confirmation=self.settings.ocr_confirmation & ~clear_bit)
            for open_pin in self.pins:
                open_pin.set_preferences(self.settings)
            try:
                self.settings.save()
            except (OSError,ValueError) as exc:
                self.notify(f'识别确认偏好未能保存：{exc}',True)
            if self.settings_dialog is not None:
                self.settings_dialog.sync_external_options(self.settings)

    def ocr_remove_spaces_changed(self, enabled):
        self.settings = replace(self.settings,ocr_remove_spaces=enabled)
        for open_pin in self.pins:
            open_pin.set_preferences(self.settings)
        try:
            self.settings.save()
        except (OSError,ValueError) as exc:
            self.notify(f'去空格选项未能保存：{exc}',True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def pin_confirmation_flags_changed(self, flags: int):
        self.settings = replace(self.settings, pin_confirmation_flags=int(flags))
        for open_pin in self.pins:
            open_pin.set_preferences(self.settings)
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"贴图确认选项未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def pin_taskbar_preference_changed(self, show_in_taskbar: bool):
        self.settings = replace(
            self.settings,
            pin_show_taskbar_when_unpinned=bool(show_in_taskbar),
        )
        for open_pin in self.pins:
            open_pin.set_preferences(self.settings)
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"贴图任务栏图标选项未能保存：{exc}", True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def set_shortcuts_disabled(self, disabled):
        self.settings = replace(self.settings, shortcuts_disabled=bool(disabled))
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"快捷键状态未能保存：{exc}", True)
        self.configure_hotkeys()
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def set_game_shortcuts_disabled(self, enabled):
        self.settings = replace(self.settings, shortcuts_disable_fullscreen_game=bool(enabled))
        try:
            self.settings.save()
        except (OSError, ValueError) as exc:
            self.notify(f"全屏游戏快捷键设置未能保存：{exc}", True)
        self.configure_hotkeys()
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def ensure_pins_displayed(self):
        for pin in self.pins:
            pin.ensure_displayed()

    def set_pins_thumbnail(self, enabled):
        for pin in self.pins:
            if not pin.locked:
                pin.set_thumbnail_mode(enabled)

    def toggle_pins_visibility(self):
        if self._hidden_pins:
            self._reveal_hidden_pins()
        else:
            self._hide_pins()

    def _hide_pins(self, except_pin=None):
        for pin in self.pins:
            if pin is not except_pin:
                self._hidden_pins.add(pin)
                pin.hide()
                self._schedule_pin_archive(pin)

    def _reveal_hidden_pins(self, *, adjust=False):
        hidden = self._hidden_pins.copy()
        self._hidden_pins.clear()
        self._shake_owner = None
        for pin in self.pins:
            if pin in hidden:
                if pin not in self._save_hidden_pins and pin not in self._group_hidden_pins:
                    if adjust:
                        pin.ensure_displayed()
                    pin.show()
                self._schedule_pin_archive(pin)

    def pin_shaken(self, pin):
        if (self.exit_pending or not self.settings.pin_hide_on_shake or pin not in self.pins
                or (self._shake_owner is not None and self._shake_owner is not pin)):
            return
        if self._hidden_pins:
            self._reveal_hidden_pins(adjust=self.settings.pin_ensure_displayed)
            self.notify('已显示全部贴图')
        elif len(self.pins) > 1:
            self._hide_pins(except_pin=pin)
            self._shake_owner = pin
            self.notify('已隐藏其他贴图')

    def close_all_pins(self):
        for pin in list(self.pins):
            pin.request_close()

    def destroy_all_pins(self):
        for pin in list(self.pins):
            pin.destroy_pin()

    def clear_closed_pins(self):
        self.closed_pins.clear()
        if self._pin_archive is not None:
            self._pin_archive.trim(0)
        self.refresh_pin_controls()

    def restore_pins(self):
        for pin in self.pins:
            pin.set_click_through(False)
        self.refresh_pin_controls()

    def save_image(self, image):
        if self.exit_pending or image.isNull():
            return
        format_name = self.settings.save_format
        try:
            variables = dict(self._capture_variables, width=str(image.width()), height=str(image.height()))
            name = formatted_output_path(self.settings.save_manual_template, self.settings.capture_path(),
                                         manual=True, variables=variables)
            suffix = name.suffix.lower().lstrip('.')
            suffix = {'jpeg': 'jpg', 'tif': 'tiff'}.get(suffix, suffix)
            if suffix in IMAGE_FILTERS:
                format_name = suffix
            elif name.suffix:
                name = name.with_name(f'{name.name}.{format_name}')
        except (ValueError, OSError, RuntimeError) as exc:
            self.notify(f'保存失败：{exc}', True)
            return

        sender = self.sender()
        owner = sender if isinstance(sender, PinWindow) and sender.isVisible() else None
        owner_ref = weakref.ref(owner) if owner is not None else None
        if self.settings.save_dialog_style == 0:
            handle = int(owner.winId()) if owner is not None else None
            self._hide_save_owner(owner)
            try:
                path, selected = pick_save_path(name, format_name, owner=handle)
                if path and not self.exit_pending:
                    self.queue_save(image, 'manual', path=path, selected_filter=selected)
            except (ValueError, OSError, RuntimeError) as exc:
                self.notify(f'保存失败：{exc}', True)
            finally:
                self._restore_save_owner(owner_ref)
            return

        dialog = ModernSaveDialog(image, name, format_name, self.settings, self._save_previews)
        dialog.setWindowIcon(self.app.windowIcon())
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dialog.save_requested.connect(
            lambda path, payload, overwrite: self._submit_prepared(dialog, path, payload, overwrite))
        dialog.quality_changed.connect(self._save_export_quality)
        dialog.finished.connect(lambda _: self._save_dialog_closed(dialog, owner_ref))
        self._save_dialogs.append(dialog)
        self._hide_save_owner(owner)
        dialog.show_on_cursor_screen()

    def _hide_save_owner(self, owner):
        if owner is not None:
            self._save_hidden_pins.add(owner)
            owner.hide()

    def _restore_save_owner(self, owner_ref):
        owner = owner_ref() if owner_ref is not None else None
        self._save_hidden_pins.discard(owner)
        if (not self.exit_pending and not self._shut_down and owner in self.pins
                and owner not in self._hidden_pins and isValid(owner)):
            owner.show()

    def _save_dialog_closed(self, dialog, owner_ref):
        if dialog in self._save_dialogs:
            self._save_dialogs.remove(dialog)
            self._restore_save_owner(owner_ref)

    def _submit_prepared(self, dialog, path, payload, overwrite):
        if self.exit_pending:
            dialog.save_failed('程序正在退出')
            dialog.close_for_shutdown()
            return
        try:
            self.saves.submit(dialog.source, self.settings, 'manual', path=path, context=dialog,
                              prepared_payload=payload, prepared_format=dialog.prepared.options.format,
                              prepared_overwrite=overwrite)
        except (ValueError, OSError) as exc:
            dialog.save_failed(str(exc))

    def _save_export_quality(self, value):
        if value == self.settings.save_quality:
            return
        self.settings = replace(self.settings, save_quality=value)
        try:
            self.settings.save()
        except (ValueError, OSError) as exc:
            self.notify(f'本次质量已更新，未能写入设置：{exc}', True)
        if self.settings_dialog is not None:
            self.settings_dialog.sync_external_options(self.settings)

    def queue_save(self,image,kind,**arguments):
        try:
            self.saves.submit(image,self.settings,kind,**arguments)
        except (ValueError,OSError) as exc:
            self.notify(f'保存失败：{exc}',True)

    def save_completed(self,result):
        if self._shut_down or result.kind=='clipboard':
            return
        settings=result.settings
        if result.kind=='auto':
            return
        sound_fn = getattr(self, "_trigger_screenshot_sound", None)
        if sound_fn is not None:
            if result.kind == "manual":
                sound_fn(ScreenshotSoundTiming.SAVED_SUCCESSFULLY)
            elif result.kind == "quick":
                sound_fn(ScreenshotSoundTiming.QUICK_SAVE)
        if settings.save_after_actions:
            self.app.clipboard().setMimeData(file_clipboard_data(result.path,settings.save_after_actions))
        extension_error = None
        suffix=result.path.suffix.lower().lstrip('.')
        suffix={'jpeg':'jpg','tif':'tiff'}.get(suffix,suffix)
        if (result.kind=='manual' and suffix in IMAGE_FILTERS
                and settings.save_remember_extension and self.settings.save_remember_extension
                and self.settings.save_manual_template==settings.save_manual_template
                and self.settings.save_format==settings.save_format):
            template=str(Path(self.settings.save_manual_template).with_suffix(result.path.suffix))
            candidate=replace(self.settings,save_format=suffix,save_manual_template=template)
            if candidate!=self.settings:
                self.settings=candidate
                try:
                    self.settings.save()
                except (ValueError,OSError) as exc:
                    extension_error = exc
                if self.settings_dialog is not None:
                    self.settings_dialog.sync_external_options(self.settings)
        message=f'已保存：{result.path}'
        dialog = result.context
        if isinstance(dialog, ModernSaveDialog) and dialog in self._save_dialogs:
            dialog.save_finished(result.path, exiting=self.exit_pending)
        if extension_error is not None:
            self.notify(f'图像已保存，扩展名设置未能保存：{extension_error}',True)
            return
        if isinstance(dialog, ModernSaveDialog) and dialog in self._save_dialogs:
            log.info(message)
            self.last_message, self.last_error = message, False
            return
        if result.kind=='quick' and not settings.save_quick_notification:
            log.info(message)
            self.last_message,self.last_error=message,False
            return
        self.notify(message)
        if result.kind=='quick':
            self._save_notification=(result.path,settings.save_quick_notification_action,time.monotonic())

    def image_save_failed(self,failure):
        dialog = failure.context
        if isinstance(dialog, ModernSaveDialog) and dialog in self._save_dialogs:
            dialog.save_failed(failure.message)
            if self.exit_pending:
                dialog.close_for_shutdown()
            return
        if failure.kind!='clipboard':
            self.notify(f'保存失败：{failure.message}',True)

    def save_notification_clicked(self):
        notification=self._save_notification
        self._save_notification=None
        if notification is None:
            return
        path,action,created=notification
        if time.monotonic()-created>30 or not path.is_file():
            return
        try:
            if action==0:
                locate_saved_file(path)
            else:
                self.app.clipboard().setMimeData(file_clipboard_data(path,1 if action==1 else 2))
        except (ValueError,OSError) as exc:
            self.notify(f'无法处理保存通知：{exc}',True)

    def _refresh_tray_tooltip(self):
        strings = localized_tray_strings(self.settings.app_language)
        tooltip = strings["tooltip_base"]
        if self._is_admin:
            tooltip = f"{tooltip}\n{strings['admin_suffix']}"
        self.tray.setToolTip(tooltip)

    def _refresh_tray_texts(self):
        strings = localized_tray_strings(self.settings.app_language)
        self._refresh_tray_tooltip()
        self.capture_action.setText(strings["capture"])
        self.polygon_capture_action.setText(strings["polygon_capture"])
        self.long_capture_action.setText(strings["long_capture"])
        self.record_screen_action.setText(strings["record_screen"])
        self.translate_capture_action.setText(strings["translate_capture"])
        self.pin_clipboard_action.setText(strings["pin_clipboard"])
        self.restore_closed_pin_action.setText(strings["restore_closed_pin"])
        self.restore_pins_action.setText(strings["restore_pins_interaction"])
        self.pin_manager_menu.setTitle(strings["pin_manager"])
        for key, str_key in (
            ("visible", "pm_visible"),
            ("thumbnail", "pm_thumbnail"),
            ("unthumbnail", "pm_unthumbnail"),
            ("hide", "pm_hide"),
            ("close", "pm_close"),
            ("destroy", "pm_destroy"),
            ("restore", "pm_restore"),
            ("history", "pm_history"),
        ):
            act = self.pin_manager_actions.get(key)
            if act is not None:
                act.setText(strings[str_key])
        self.disable_shortcuts_action.setText(strings["disable_shortcuts"])
        self.disable_game_shortcuts_action.setText(strings["disable_game_shortcuts"])
        self.configuration_action.setText(strings["configuration"])
        self.show_desktop_toolbar_action.setText(strings["show_desktop_toolbar"])
        self.quit_action.setText(strings["quit"])

    def _sync_system_integration(self):
        try:
            self.system_backend.sync_auto_run(
                self.settings.run_after_boot,
                run_as_admin=bool(self._is_admin and self.settings.run_as_admin),
            )
            self.system_backend.sync_context_menu(
                self.settings.explorer_context_menu_mode,
                menu_title=localized_context_menu_title(self.settings.app_language),
            )
        except (OSError, PermissionError, ValueError) as exc:
            log.warning("Failed to synchronize system integration: %s", exc)

    def check_for_updates(self):
        if self.app.platformName() != "offscreen" and not self.update_coordinator.manifest_path.is_file():
            self.release_updates.check()
            return None
        result = self.update_coordinator.check_for_updates(self.settings.upgrade_type)
        self._show_update_available(result.has_update)
        self._show_update_status(result.message)
        return result

    def _show_update_status(self, message):
        if self.settings_dialog is not None:
            self.settings_dialog.show_status(message)
        else:
            self.notify(message)

    def _show_update_available(self, available):
        if self.settings_dialog is not None:
            self.settings_dialog.upgrade_config.set_new_version_available(available)

    def record_unhandled_exception(self, exc_type, exc_value, exc_tb):
        return self.crash_recorder.record_exception(
            exc_type,
            exc_value,
            exc_tb,
            extra_context={"settings": asdict(self.settings)},
        )

    def restart_as_admin(self) -> bool:
        self.system_state.set_open_configuration_after_start("System")
        self.system_state.set_run_as_admin(True)
        try:
            launched = self.system_backend.request_restart_as_admin(("--tray",))
        except (OSError, PermissionError) as exc:
            self.notify(f"以管理员身份重启失败：{exc}", True)
            return False
        if not launched:
            self.notify("已取消或未能以管理员身份启动。", True)
            return False
        self.request_quit()
        return True

    def consume_startup_configuration_request(self) -> bool:
        if self._shut_down or self.exit_pending:
            return False
        target_category = self.system_state.pop_open_configuration_after_start()
        if not target_category:
            return False
        self.open_settings(category=target_category)
        return True

    def open_settings(self, category=None):
        if self.busy or self.session is not None or self.exit_pending:
            return
        if self.settings_dialog is None:
            dialog = SettingsDialog(
                self.settings,
                is_admin=self._is_admin,
                dev_mode=self.system_state.is_dev_mode(),
            )
            dialog.setWindowIcon(self.app.windowIcon())
            dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
            dialog.settings_changed.connect(self.apply_settings)
            dialog.restart_as_admin_requested.connect(self.restart_as_admin)
            dialog.check_updates_requested.connect(self.check_for_updates)
            if self.update_coordinator.last_result is not None:
                dialog.upgrade_config.set_new_version_available(
                    self.update_coordinator.last_result.has_update
                )
            elif self.release_updates.has_update:
                dialog.upgrade_config.set_new_version_available(True)
            dialog.finished.connect(lambda _: self.settings_dialog_closed(dialog))
            self.settings_dialog = dialog
        if isinstance(category, str) and category:
            self.settings_dialog.select_category(category)
        self.settings_dialog.show()
        if self.last_error:
            self.settings_dialog.show_status(self.last_message)
        self.settings_dialog.raise_()
        self.settings_dialog.activateWindow()

    def settings_dialog_closed(self, dialog):
        if self.settings_dialog is dialog:
            self.settings_dialog = None
        if self.exit_on_settings_close and not self.exit_pending:
            self.request_quit()

    def apply_settings(self, settings):
        if self._shut_down:
            return
        previous = self.settings
        self.settings = settings
        prev_backend = self._effective_capture_backend(previous)
        next_backend = self._effective_capture_backend(settings)
        if previous.capture_hdr_filter != settings.capture_hdr_filter:
            set_hdr_fn = getattr(self.service, "set_hdr_filter", None)
            if set_hdr_fn is not None:
                set_hdr_fn(settings.capture_hdr_filter, prewarm_on_change=(prev_backend == next_backend))
        if prev_backend != next_backend:
            refresh_fn = getattr(self.service, "refresh_mode", None)
            if refresh_fn is not None:
                refresh_fn(next_backend)
        if previous.pin_history_limit != settings.pin_history_limit:
            self._trim_closed_pins()
        if previous.capture_history_areas_limit != settings.capture_history_areas_limit:
            if settings.capture_history_areas_limit < previous.capture_history_areas_limit:
                try:
                    self.area_history.trim(settings.capture_history_areas_limit)
                except (OSError, ValueError) as exc:
                    log.warning("Failed to trim history screenshot areas: %s", exc)
            self.refresh_pin_controls()
        if previous.capture_history_screenshots_limit != settings.capture_history_screenshots_limit:
            if settings.capture_history_screenshots_limit < previous.capture_history_screenshots_limit:
                screenshot_history = getattr(self, "screenshot_history", None)
                if screenshot_history is not None:
                    try:
                        screenshot_history.trim(settings.capture_history_screenshots_limit)
                    except (OSError, ValueError) as exc:
                        log.warning("Failed to trim history screenshots: %s", exc)
        self.desktop_tools.apply_settings(settings)
        for pin in self.pins:
            pin.set_preferences(settings)
        for window in list(self.translate_windows):
            window.update_settings(settings)
        if (
            previous.theme_font != settings.theme_font
            or previous.theme_color != settings.theme_color
            or previous.toolbar_icon_size != settings.toolbar_icon_size
            or previous.theme_mode != settings.theme_mode
        ):
            apply_theme(
                self.app,
                settings.theme_font,
                settings.theme_color,
                settings.toolbar_icon_size,
                settings.theme_mode,
            )
            if previous.theme_font != settings.theme_font or previous.theme_color != settings.theme_color:
                if self.settings_dialog is not None:
                    self.settings_dialog.setWindowIcon(self.app.windowIcon())
                for pin in self.pins:
                    pin._backdrop_cache = None
                    pin.update()
        if self.session is not None and self.session.active:
            self.session.preferences = settings
            if previous.toolbar_icon_size != settings.toolbar_icon_size:
                self.session.set_toolbar_icon_size(settings.toolbar_icon_size)
            if previous.mark_toolbar_buttons != settings.mark_toolbar_buttons:
                self.session.set_mark_toolbar_buttons(settings.mark_toolbar_buttons)
            if (
                previous.capture_function_buttons != settings.capture_function_buttons
                or previous.capture_display_secondary_buttons != settings.capture_display_secondary_buttons
            ):
                self.session.set_function_toolbar_buttons(
                    settings.capture_function_buttons,
                    display_secondary=settings.capture_display_secondary_buttons,
                )
        if self.long_shot_session is not None:
            self.long_shot_session.settings = settings
            self.long_shot_session.stitcher.auto_crop_on_reverse = bool(settings.long_shot_auto_crop)
        if self.record_session is not None:
            self.record_session.apply_updated_settings(settings)
        if previous.network_proxy != settings.network_proxy:
            apply_qt_application_proxy(settings.network_proxy)
        if not self._is_admin and settings.run_as_admin:
            settings = replace(settings, run_as_admin=False)
            self.settings = settings
        should_warn_admin_drag_drop = False
        if previous.run_as_admin != settings.run_as_admin and self._is_admin:
            self.system_state.set_run_as_admin(settings.run_as_admin)
            if (
                settings.run_as_admin
                and settings.desktop_toolbar_mode != 2
                and not self.system_state.is_admin_drag_drop_warned()
            ):
                self.system_state.mark_admin_drag_drop_warned()
                should_warn_admin_drag_drop = True
        if previous.app_language != settings.app_language:
            apply_qt_application_language(self.app, settings.app_language)
            self._refresh_tray_texts()
            for ocr_win in list(self.ocr_windows):
                ocr_win.settings = replace(settings)
            for ai_win in list(self.ai_recognition_windows):
                ai_win.settings = replace(settings)
            for edit_win in list(self.image_edit_windows):
                edit_win.settings = replace(settings)
        if previous.upgrade_type != settings.upgrade_type:
            self.update_coordinator.on_upgrade_type_changed(settings.upgrade_type)
            if self.settings_dialog is not None:
                self.settings_dialog.upgrade_config.set_new_version_available(False)
        if (previous.upgrade_type, previous.upgrade_mode) != (settings.upgrade_type, settings.upgrade_mode):
            self.release_updates.configure(settings.upgrade_mode, settings.upgrade_type)
        if previous.upload_crash_information != settings.upload_crash_information:
            self.crash_recorder.enabled = bool(settings.upload_crash_information)
        if (
            previous.run_after_boot != settings.run_after_boot
            or previous.run_as_admin != settings.run_as_admin
            or previous.explorer_context_menu_mode != settings.explorer_context_menu_mode
            or previous.app_language != settings.app_language
        ):
            self._sync_system_integration()
        if previous.serial_global_counting and not settings.serial_global_counting:
            reset_global_serial_index()
        if hasattr(self, "synthetic_copy_filter"):
            self.synthetic_copy_filter.enabled = bool(settings.ignore_copy_macros)
        self.global_mouse.configure(settings)
        keys = (
            'capture_hotkey',
            'pin_hotkey',
            'translate_hotkey',
            'shortcuts_disabled',
            'shortcuts_disable_fullscreen_game',
            'global_shortcut_actions',
        )
        if any(getattr(previous, key) != getattr(settings, key) for key in keys):
            self.configure_hotkeys()
        else:
            if (
                previous.theme_color != settings.theme_color
                or previous.tray_icon_mode != settings.tray_icon_mode
                or previous.tray_icon_color != settings.tray_icon_color
            ):
                self.refresh_tray_icon()
            self.refresh_status()
        if should_warn_admin_drag_drop:
            self.notify(ADMIN_DRAG_DROP_WARNING_MESSAGE)

    def tray_activated(self, reason):
        if self.exit_pending:
            return
        reasons = QSystemTrayIcon.ActivationReason
        if reason == reasons.Trigger:
            if time.monotonic() < self._ignore_tray_trigger_until:
                return
            self._pending_tray_action = self.settings.tray_single_action
            self._tray_click_timer.start(self.app.doubleClickInterval())
        elif reason == reasons.DoubleClick:
            self._tray_click_timer.stop()
            self._pending_tray_action = TrayAction.NONE
            self._ignore_tray_trigger_until = time.monotonic() + self.app.doubleClickInterval() / 1000
            self.dispatch_tray_action(self.settings.tray_double_action)
        elif reason == reasons.MiddleClick:
            self._tray_click_timer.stop()
            self._pending_tray_action = TrayAction.NONE
            self.dispatch_tray_action(self.settings.tray_middle_action)
        elif reason == reasons.Context:
            self._tray_click_timer.stop()
            self._pending_tray_action = TrayAction.NONE

    def finish_tray_click(self):
        self._tray_click_timer.stop()
        action = self._pending_tray_action
        self._pending_tray_action = TrayAction.NONE
        self.dispatch_tray_action(action)

    def dispatch_tray_action(self, action):
        if self.exit_pending:
            return
        callbacks = {TrayAction.CAPTURE: self.start_capture, TrayAction.PIN: self.pin_clipboard,
                     TrayAction.CONFIGURATION: self.open_settings,
                     TrayAction.SHORTCUTS: lambda: self.set_shortcuts_disabled(not self.settings.shortcuts_disabled),
                     TrayAction.PIN_VISIBILITY: self.toggle_pins_visibility}
        callback = callbacks.get(action)
        if callback is not None:
            callback()

    def display_changed(self, *args):
        if self.record_session is not None:
            self.record_session.cancel()
            self.notify("显示布局已变化，录屏已取消，请重新录制。")
        if self.long_shot_session is not None:
            self.long_shot_session.cancel()
            self.notify("显示布局已变化，长截图已取消，请重新截图。")
        if self.session:
            self.session.cancel()
            self.notify("显示布局已变化，截图已取消，请重新截图。")
        self.refresh_status()
        self.desktop_tools.display_changed()
        if self.settings.pin_ensure_displayed and not self.exit_pending:
            for pin in self.pins:
                if pin.isVisible():
                    pin.ensure_displayed()

    def screen_added(self, screen):
        screen.geometryChanged.connect(self.display_changed)
        screen.availableGeometryChanged.connect(self.display_changed)
        self.display_changed()

    def request_quit(self):
        self.exit_pending = True
        if hasattr(self, "_pin_ipc_timer"):
            self._pin_ipc_timer.stop()
        self._paste_after_copy_timer.stop()
        self._flush_pin_archive(all_pins=True)
        self._ocr_warm_timer.stop()
        shutdown_local_ocr()
        self.clipboard_images.shutdown()
        self._delayed_capture_timer.stop()
        self.desktop_tools.shutdown()
        self._tray_click_timer.stop()
        if self.settings_dialog is not None:
            self.settings_dialog.close_for_shutdown()
        if self.history_panel is not None and isValid(self.history_panel):
            self.history_panel.close()
            self.history_panel = None
        for dialog in list(self._save_dialogs):
            dialog.close_for_shutdown()
        if self.record_session is not None:
            self.record_session.cancel()
        if self.long_shot_session is not None:
            self.long_shot_session.cancel()
        if self.session:
            self.session.cancel()
        for pin in list(self.pins):
            if pin.translation is not None:
                pin.close()
        for window in list(self.translate_windows):
            window.close()
        shutdown_translation_workers()
        for window in list(self.ocr_windows):
            window.close_for_shutdown()
        for window in list(self.ai_recognition_windows):
            window.close_for_shutdown()
        for window in list(self.image_edit_windows):
            window.close_for_shutdown()
        shutdown_ocr_workers()
        self._try_quit()

    def _try_quit(self):
        if not self.exit_pending:
            return
        if not self.busy and not translation_workers_running() and not ocr_workers_running() and self.saves.pending==0:
            self._quit_timer.stop()
            self.app.quit()
        else:
            self._quit_timer.start()

    def shutdown(self):
        if self._shut_down:
            return
        self._shut_down = True
        self.release_updates.shutdown()
        if hasattr(self, "_pin_ipc_timer"):
            self._pin_ipc_timer.stop()
        self._last_capture_frames = []
        self._paste_after_copy_timer.stop()
        try:
            self.app.clipboard().dataChanged.disconnect(self._on_clipboard_data_changed)
        except (RuntimeError, TypeError):
            pass
        self._flush_pin_archive(all_pins=True)
        if self._pin_archive is not None:
            self._pin_archive.shutdown()
        self._ocr_warm_timer.stop()
        shutdown_local_ocr()
        self.clipboard_images.shutdown()
        self._delayed_capture_timer.stop()
        if not self.desktop_tools.stopped:
            self.desktop_tools.shutdown()
        self._quit_timer.stop()
        self._tray_click_timer.stop()
        if self.settings_dialog is not None:
            self.settings_dialog.close_for_shutdown()
        if self.history_panel is not None and isValid(self.history_panel):
            self.history_panel.close()
            self.history_panel = None
        for dialog in list(self._save_dialogs):
            dialog.close_for_shutdown(force=True)
        self._save_previews.shutdown()
        for window in list(self.translate_windows):
            window.close()
        shutdown_translation_workers(wait=True)
        for window in list(self.ocr_windows):
            window.close_for_shutdown()
        for window in list(self.ai_recognition_windows):
            window.close_for_shutdown()
        for window in list(self.image_edit_windows):
            window.close_for_shutdown()
        shutdown_ocr_workers(wait=True)
        self.saves.shutdown()
        if self.record_session is not None:
            self.record_session.cancel()
        if self.long_shot_session is not None:
            self.long_shot_session.cancel()
        if self.session:
            self.session.cancel()
        if hasattr(self, "global_mouse"):
            self.global_mouse.shutdown()
        self.hotkeys.shutdown()
        if hasattr(self, "synthetic_copy_filter"):
            self.app.removeEventFilter(self.synthetic_copy_filter)
        self.detector.shutdown()
        self.service.shutdown()
        self.tray.hide()
        for pin in list(self.pins):
            pin.close()
        log.info("Application stopped")


def main(argv=None):
    parser = argparse.ArgumentParser(description="PixelPin Phase 2 Windows prototype")
    parser.add_argument("--tray", action="store_true", help="只显示系统托盘")
    parser.add_argument("--diagnose", action="store_true", help="输出当前显示器坐标信息后退出")
    parser.add_argument("--update-health", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--pin-file", action="append", default=[], help="将本地文件贴图到桌面")
    args = parser.parse_args(argv)
    if os.name != "nt":
        parser.error("当前原型需要 Windows 10/11")
    directory = data_directory()
    handler = RotatingFileHandler(directory / "pixelpin.log", maxBytes=2_000_000, backupCount=2, encoding="utf-8")
    logging.basicConfig(level=logging.INFO, handlers=[handler], format="%(asctime)s %(levelname)s %(name)s: %(message)s")
    prev_excepthook = sys.excepthook
    controller_ref = [None]

    def _on_unhandled(kind, value, tb):
        log.error("Unhandled Qt/Python exception", exc_info=(kind, value, tb))
        active_ctrl = controller_ref[0]
        if active_ctrl is not None:
            try:
                active_ctrl.record_unhandled_exception(kind, value, tb)
            except Exception:
                log.exception("Failed to write local crash report")

    sys.excepthook = _on_unhandled
    try:
        app = QApplication.instance() or QApplication(sys.argv[:1])
        app.setApplicationName("PixelPin")
        app.setOrganizationName("PixelPinLab")
        app.setQuitOnLastWindowClosed(False)
        apply_theme(app)
        if args.diagnose:
            print(json.dumps({"screens": [asdict(mapping) for mapping in screen_mappings(app)],
                              "data_directory": str(directory)}, ensure_ascii=False, indent=2))
            return 0
        lock = QLockFile(str(directory / "pixelpin.lock"))
        if not lock.tryLock(100):
            if args.pin_file:
                PinFileIpcQueue(directory).enqueue_pin_files(args.pin_file)
                return 0
            print("PixelPin 已在运行，请从托盘菜单打开配置。", file=sys.stderr)
            return 2
        settings_error = None
        try:
            settings = Settings.load()
        except Exception as exc:
            log.exception("Settings could not be loaded")
            settings, settings_error = Settings(), str(exc)
        apply_theme(
            app,
            settings.theme_font,
            settings.theme_color,
            settings.toolbar_icon_size,
            settings.theme_mode,
        )
        controller = Controller(app, settings, archive_root=directory)
        controller_ref[0] = controller
        if args.pin_file:
            QTimer.singleShot(0, lambda: controller.pin_files(args.pin_file))
        elif not args.tray or (not controller.tray.isVisible() and settings.tray_icon_mode != "hide"):
            controller.open_settings()
        if settings_error:
            controller.notify(f"配置读取失败，暂用默认设置：{settings_error}", True)
        if args.update_health and not settings_error:
            def mark_healthy():
                try:
                    acknowledge_update(APP_VERSION)
                except (OSError, ValueError):
                    log.exception("Could not confirm startup to the installer")

            QTimer.singleShot(1000, mark_healthy)
        elif not args.update_health and (failed_version := rolled_back_version()):
            controller.notify(f"v{failed_version} 启动未通过检查，已恢复上一版本。", True)
        log.info("Application started; displays=%s", [asdict(m) for m in screen_mappings(app)])
        result = app.exec()
        lock.unlock()
        return result
    finally:
        sys.excepthook = prev_excepthook
        logging.getLogger().removeHandler(handler)
        handler.close()


if __name__ == "__main__":
    raise SystemExit(main())
