"""Nonblocking GitHub release checks and user-confirmed installer handoff."""
from __future__ import annotations

import os
from pathlib import Path
import sys
from threading import Event

from PySide6.QtCore import QObject, QProcess, QThreadPool, QTimer, Qt, Signal
from PySide6.QtWidgets import QMessageBox, QProgressDialog

from core.release_update import ReleaseJob, check_release, download_release
from core.system_misc import APP_VERSION
from core.update_health import rolled_back_version
from utils.storage_policy import is_frozen_app, require_storage_path


class ReleaseUpdates(QObject):
    status = Signal(str)
    available = Signal(bool)
    install_started = Signal()

    def __init__(self, parent, data_root: Path, skipped_version, can_prompt, remember_version):
        super().__init__(parent)
        self._data_root = data_root
        self._skip = skipped_version
        self._can_prompt = can_prompt
        self._remember_version = remember_version
        self._offer = None
        self._ready_path = None
        self._cancel = Event()
        self._job = None
        self._stage = None
        self._automatic = False
        self._mode = 0
        self._channel = 0
        self._active_channel = 0
        self._confirm_install = False
        self._dialog = None
        self._progress_dialog = None
        self._percent = 0
        self._periodic = QTimer(self)
        self._periodic.setInterval(6 * 60 * 60 * 1000)
        self._periodic.timeout.connect(self.check_automatically)
        self._pending_prompt = QTimer(self)
        self._pending_prompt.setInterval(1500)
        self._pending_prompt.timeout.connect(self._prompt)

    @property
    def has_update(self) -> bool:
        return self._offer is not None

    def configure(self, mode: int, channel: int) -> None:
        if channel != self._channel or (mode == 0 and self._automatic):
            self._cancel.set()
            self._active_channel = None
            self._pending_prompt.stop()
            self._offer = self._ready_path = None
            self.available.emit(False)
            self._close_progress()
            if self._dialog is not None:
                self._dialog.reject()
        self._mode, self._channel = mode, channel
        if mode and is_frozen_app():
            self._periodic.start()
        else:
            self._periodic.stop()

    def check_automatically(self) -> None:
        if self._mode and is_frozen_app() and self._offer is None:
            self.check(automatic=True)

    def check(self, *, automatic=False) -> None:
        if self._job is not None:
            if self._stage == "download" and not automatic:
                self._show_progress()
            elif not automatic:
                self.status.emit("正在检查更新…")
            return
        self._automatic = automatic
        if self._offer is not None:
            self._prompt()
            return
        channel = self._channel
        skipped = (self._skip(), rolled_back_version()) if automatic else ()
        self._confirm_install = False
        self._start("check", lambda _progress: check_release(channel, APP_VERSION, skipped))

    def _start(self, stage, operation) -> None:
        self._stage, self._active_channel = stage, self._channel
        self._job = ReleaseJob(operation)
        self._job.signals.finished.connect(self._finished, Qt.ConnectionType.QueuedConnection)
        self._job.signals.progress.connect(self._update_progress, Qt.ConnectionType.QueuedConnection)
        if stage == "check" and not self._automatic:
            self.status.emit("正在检查更新…")
        QThreadPool.globalInstance().start(self._job)

    def _finished(self, result, error: str) -> None:
        self._job = None
        self._close_progress()
        if self._channel != self._active_channel or (self._automatic and self._mode == 0):
            return
        if self._stage == "download" and self._cancel.is_set():
            self.status.emit("已取消更新下载。")
            return
        if error:
            if not self._automatic or self._confirm_install:
                self.status.emit(f"更新失败，{error}")
            return
        if self._stage == "download":
            self._ready_path = result
            if self._confirm_install:
                self._install()
            else:
                self._prompt()
            return
        self._offer = result
        self.available.emit(result is not None)
        if result is None:
            if not self._automatic:
                self.status.emit(f"当前渠道没有可安装的更新（v{APP_VERSION}）。")
            return
        if self._automatic and self._mode == 1:
            self._download(confirm_install=False)
        else:
            self._prompt()

    def _prompt(self) -> None:
        if self._offer is None or self._dialog is not None:
            self._pending_prompt.stop()
            return
        if not self._can_prompt():
            if not self._pending_prompt.isActive():
                self._pending_prompt.start()
            return
        self._pending_prompt.stop()
        ready = self._ready_path is not None
        if ready and self._confirm_install:
            self._install()
            return
        dialog = QMessageBox(QMessageBox.Icon.Information, "PixelPin 更新", f"发现新版本 v{self._offer.version}")
        dialog.setInformativeText("安装包已下载并完成校验。" if ready else "可从这里下载 Windows 安装包。")
        action = ("安装并重启" if ready else "下载并安装") if is_frozen_app() else ("查看保存位置" if ready else "下载安装包")
        install = dialog.addButton(action, QMessageBox.ButtonRole.AcceptRole)
        later = dialog.addButton("稍后", QMessageBox.ButtonRole.RejectRole)
        dialog.setDefaultButton(later)
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        self._dialog = dialog

        def confirm(_result):
            self._dialog = None
            if self._offer is None:
                return
            if dialog.clickedButton() is install:
                self._automatic = False
                if ready:
                    self._install()
                else:
                    self._download(confirm_install=True)
            elif dialog.clickedButton() is later:
                self._remember_version(self._offer.version)
                self._offer = self._ready_path = None
                self.available.emit(False)

        dialog.finished.connect(confirm)
        dialog.open()

    def _download(self, *, confirm_install: bool) -> None:
        self._confirm_install = confirm_install
        install = self._offer
        self._cancel = Event()
        cancel = self._cancel
        self._percent = 0
        if confirm_install:
            self._show_progress()
        self._start("download", lambda progress: download_release(install, self._data_root, cancel, progress))

    def _show_progress(self) -> None:
        if self._progress_dialog is not None or self._cancel.is_set():
            return
        dialog = QProgressDialog("正在下载更新…", "取消下载", 0, 100)
        dialog.setWindowTitle("PixelPin 更新")
        dialog.setAutoClose(False)
        dialog.setAutoReset(False)
        dialog.setMinimumDuration(0)
        dialog.canceled.connect(self._cancel.set)
        self._progress_dialog = dialog
        self._update_progress(self._percent)
        dialog.show()

    def _update_progress(self, percent: int) -> None:
        self._percent = percent
        if self._progress_dialog is not None:
            self._progress_dialog.setLabelText(f"正在下载更新 {percent}%" if percent < 100 else "安装包已校验")
            self._progress_dialog.setValue(percent)

    def _close_progress(self) -> None:
        if self._progress_dialog is not None:
            self._progress_dialog.hide()
            self._progress_dialog.deleteLater()
            self._progress_dialog = None

    def _install(self) -> None:
        if not self._can_prompt():
            self._pending_prompt.start()
            return
        self._confirm_install = False
        if not is_frozen_app():
            self.status.emit(f"安装包已下载到 {self._ready_path}")
            return
        try:
            directory = require_storage_path(Path(sys.executable).resolve().parent, "安装目录")
        except ValueError as exc:
            self.status.emit(str(exc))
            return
        process = QProcess(self)
        process.setProgram(str(self._ready_path))
        process.setNativeArguments(f"/S /UPDATE={os.getpid()} /D={directory}")
        started, _pid = process.startDetached()
        process.deleteLater()
        if started:
            self.install_started.emit()
        else:
            self.status.emit("无法启动安装程序，请重新尝试。")

    def shutdown(self) -> None:
        self._cancel.set()
        self._active_channel = None
        self._offer = self._ready_path = None
        self._close_progress()
        self._periodic.stop()
        self._pending_prompt.stop()
        if self._dialog is not None:
            self._dialog.reject()
