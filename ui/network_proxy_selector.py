"""ConfWidgetNetworkProxy clean-room widget (REA 0x140048dc0 / 0x1400484d0 / 0x1400490e0)."""
from __future__ import annotations

from typing import Callable

from PySide6.QtCore import QSignalBlocker, Qt, Signal
from PySide6.QtGui import QIntValidator
from PySide6.QtWidgets import (
    QComboBox,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from core.network_proxy import (
    PROXY_TYPE_CHOICES,
    AsyncProxyVerifier,
    NetworkProxyConfig,
    parse_network_proxy,
    serialize_network_proxy,
)


class NetworkProxySelector(QWidget):
    """4-mode network proxy selector with collapsible Socks5/HTTP fields and async verification."""

    valueChanged = Signal(str)

    def __init__(
        self,
        value: str = "",
        parent: QWidget | None = None,
        *,
        probe_fn: Callable[[NetworkProxyConfig, float], None] | None = None,
    ) -> None:
        super().__init__(parent)
        self._probe_fn = probe_fn
        self._verifier: AsyncProxyVerifier | None = None
        self._verify_req_id: int | None = None

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(8)

        self.mode_combo = QComboBox(self)
        self.mode_combo.setProperty("settingsInternalControl", True)
        self.mode_combo.setFixedWidth(200)
        for label, code in PROXY_TYPE_CHOICES:
            self.mode_combo.addItem(label, code)
            self.mode_combo.setItemData(self.mode_combo.count() - 1, label, Qt.ItemDataRole.ToolTipRole)

        top_row = QHBoxLayout()
        top_row.setContentsMargins(0, 0, 0, 0)
        top_row.addWidget(self.mode_combo)
        top_row.addStretch()
        root.addLayout(top_row)

        self.details_widget = QWidget(self)
        grid = QGridLayout(self.details_widget)
        grid.setContentsMargins(0, 2, 0, 0)
        grid.setHorizontalSpacing(10)
        grid.setVerticalSpacing(6)

        self.host_edit = QLineEdit(self.details_widget)
        self.host_edit.setPlaceholderText("代理服务器地址，如 127.0.0.1")
        self.port_edit = QLineEdit(self.details_widget)
        self.port_edit.setPlaceholderText("端口 (1–65535)")
        self.port_edit.setValidator(QIntValidator(1, 65535, self.port_edit))
        self.port_edit.setFixedWidth(120)

        self.username_edit = QLineEdit(self.details_widget)
        self.username_edit.setPlaceholderText("用户名（可选）")
        self.password_edit = QLineEdit(self.details_widget)
        self.password_edit.setPlaceholderText("密码（可选）")
        self.password_edit.setEchoMode(QLineEdit.EchoMode.Password)

        for edit in (self.host_edit, self.port_edit, self.username_edit, self.password_edit):
            edit.setProperty("settingsInternalControl", True)

        grid.addWidget(QLabel("服务器"), 0, 0)
        grid.addWidget(self.host_edit, 0, 1)
        grid.addWidget(QLabel("端口"), 0, 2)
        grid.addWidget(self.port_edit, 0, 3)

        grid.addWidget(QLabel("用户名"), 1, 0)
        grid.addWidget(self.username_edit, 1, 1)
        grid.addWidget(QLabel("密码"), 1, 2)
        grid.addWidget(self.password_edit, 1, 3)
        grid.setColumnStretch(1, 1)

        action_row = QHBoxLayout()
        action_row.setContentsMargins(0, 2, 0, 0)
        action_row.setSpacing(8)
        self.verify_button = QPushButton("验证代理", self.details_widget)
        self.verify_button.setFixedWidth(96)
        self.feedback_label = QLabel("", self.details_widget)
        self.feedback_label.setWordWrap(True)
        self.feedback_label.setStyleSheet("color:red;")
        self.feedback_label.hide()
        action_row.addWidget(self.verify_button)
        action_row.addWidget(self.feedback_label, 1)
        grid.addLayout(action_row, 2, 0, 1, 4)

        root.addWidget(self.details_widget)

        self._value = ""
        self.setValue(value)

        self.mode_combo.currentIndexChanged.connect(self._on_mode_changed)
        for edit in (self.host_edit, self.port_edit, self.username_edit, self.password_edit):
            edit.textChanged.connect(self._clear_feedback)
            edit.editingFinished.connect(self._emit_if_changed)
        self.verify_button.clicked.connect(self.start_verification)

    def current_config(self) -> NetworkProxyConfig:
        proxy_type = int(self.mode_combo.currentData())
        host = self.host_edit.text().strip()
        port_raw = self.port_edit.text().strip()
        port = 0
        if port_raw:
            try:
                parsed_port = int(port_raw)
            except ValueError as exc:
                raise ValueError("代理端口必须为 1～65535 的整数") from exc
            if not 1 <= parsed_port <= 65535:
                raise ValueError("代理端口必须在 1～65535 之间")
            port = parsed_port
        return NetworkProxyConfig(
            proxy_type=proxy_type,
            host=host,
            port=port,
            username=self.username_edit.text().strip(),
            password=self.password_edit.text(),
        )

    def value(self) -> str:
        return serialize_network_proxy(self.current_config())

    def setValue(self, raw: str) -> None:
        cfg = parse_network_proxy(raw)
        controls = (
            self.mode_combo,
            self.host_edit,
            self.port_edit,
            self.username_edit,
            self.password_edit,
        )
        blockers = [QSignalBlocker(ctrl) for ctrl in controls]
        idx = self.mode_combo.findData(cfg.proxy_type)
        self.mode_combo.setCurrentIndex(idx if idx >= 0 else 0)
        self.host_edit.setText(cfg.host)
        if cfg.port == 0:
            self.port_edit.clear()
        else:
            self.port_edit.setText(str(cfg.port))
        self.username_edit.setText(cfg.username)
        self.password_edit.setText(cfg.password)
        del blockers
        self.mode_combo.setToolTip(self.mode_combo.currentText())
        self.details_widget.setVisible(cfg.uses_custom_endpoint)
        self._clear_feedback()
        self._value = serialize_network_proxy(cfg)

    def _clear_feedback(self, *_args) -> None:
        self.feedback_label.clear()
        self.feedback_label.hide()

    def _show_error(self, message: str) -> None:
        self.feedback_label.setStyleSheet("color:red;")
        self.feedback_label.setText(message)
        self.feedback_label.setVisible(bool(message))

    def _show_success(self, message: str) -> None:
        self.feedback_label.setStyleSheet("color:#2e7d32;")
        self.feedback_label.setText(message)
        self.feedback_label.setVisible(bool(message))

    def _on_mode_changed(self, *_args) -> None:
        self.mode_combo.setToolTip(self.mode_combo.currentText())
        proxy_type = int(self.mode_combo.currentData())
        self.details_widget.setVisible((proxy_type & ~2) != 0)
        self._clear_feedback()
        self._emit_if_changed()

    def _emit_if_changed(self, *_args) -> None:
        try:
            new_val = self.value()
        except ValueError as exc:
            self._show_error(str(exc))
            return
        if new_val != self._value:
            self._value = new_val
            self.valueChanged.emit(new_val)

    def start_verification(self) -> None:
        try:
            cfg = self.current_config()
        except ValueError as exc:
            self._show_error(str(exc))
            return
        if not cfg.uses_custom_endpoint:
            return
        if not cfg.has_valid_endpoint:
            self._show_error("请先填写有效的代理服务器地址与端口（1～65535）")
            return

        self._emit_if_changed()
        if self._verifier is None:
            self._verifier = AsyncProxyVerifier(self, probe_fn=self._probe_fn)
            self._verifier.verified.connect(self._on_verify_ok)
            self._verifier.failed.connect(self._on_verify_failed)
        self.verify_button.setEnabled(False)
        self.verify_button.setText("验证中...")
        self._clear_feedback()
        self._verify_req_id = self._verifier.verify(cfg)

    def _on_verify_ok(self, request_id: int, elapsed_ms: float) -> None:
        if request_id != self._verify_req_id:
            return
        self.verify_button.setEnabled(True)
        self.verify_button.setText("验证代理")
        self._show_success(f"代理连接成功（{elapsed_ms:.0f} ms）")

    def _on_verify_failed(self, request_id: int, message: str) -> None:
        if request_id != self._verify_req_id:
            return
        self.verify_button.setEnabled(True)
        self.verify_button.setText("验证代理")
        self._show_error(f"代理不可用：{message}")

    def shutdown(self) -> None:
        self._verify_req_id = None
        if self._verifier is not None:
            self._verifier.shutdown(wait=True)
            self._verifier = None
