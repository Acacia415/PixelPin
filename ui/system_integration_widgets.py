"""Privilege-aware configuration widget for `Run After Boot.RunAsAdmin` (0x1400510e0)."""
from __future__ import annotations

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import QPushButton, QVBoxLayout, QWidget

from ui.settings_layout import SettingsCheckBox


class RunAsAdminControl(QWidget):
    """Clean-room widget matching ConfDefWidgetRunAsAdmin (0x1400510e0)."""

    valueChanged = Signal(bool)
    restartRequested = Signal()

    BASE_LABEL = "以管理员身份运行"
    NON_ADMIN_SUFFIX = " (需要以管理员身份运行才能使用此设置)"
    RESTART_BUTTON_TEXT = "以管理员身份重启"

    def __init__(
        self,
        checked: bool = False,
        *,
        is_admin: bool = False,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._is_admin = bool(is_admin)

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)

        self.checkbox = SettingsCheckBox("", self)
        self.checkbox.setProperty("settingsInternalControl", True)
        layout.addWidget(self.checkbox)
        self._settings_label = self.checkbox

        self.restart_button = QPushButton(self.RESTART_BUTTON_TEXT, self)
        self.restart_button.setProperty("MainButton", "1")
        self.restart_button.clicked.connect(self.restartRequested.emit)
        layout.addWidget(self.restart_button, 0, Qt.AlignmentFlag.AlignLeft)

        self._apply_privilege_state()
        self.setValue(checked)
        self.checkbox.toggled.connect(self._on_toggled)

    @property
    def is_admin(self) -> bool:
        return self._is_admin

    def _apply_privilege_state(self) -> None:
        if self._is_admin:
            self.checkbox.setText(self.BASE_LABEL)
            self.checkbox.setEnabled(True)
            self.restart_button.hide()
        else:
            self.checkbox.setText(f"{self.BASE_LABEL}{self.NON_ADMIN_SUFFIX}")
            self.checkbox.setEnabled(False)
            self.restart_button.show()

    def _on_toggled(self, checked: bool) -> None:
        if not self._is_admin:
            return
        self.valueChanged.emit(bool(checked))

    def value(self) -> bool:
        if not self._is_admin:
            return False
        return bool(self.checkbox.isChecked())

    def setValue(self, checked: bool) -> None:
        effective = bool(checked) if self._is_admin else False
        was_blocked = self.checkbox.blockSignals(True)
        try:
            self.checkbox.setChecked(effective)
        finally:
            self.checkbox.blockSignals(was_blocked)
