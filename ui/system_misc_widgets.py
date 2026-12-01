"""Composite update configuration widget matching ConfWidgetUpdate (0x140056560)."""
from __future__ import annotations

from PySide6.QtCore import QSignalBlocker, Signal
from PySide6.QtWidgets import QComboBox, QHBoxLayout, QPushButton, QWidget

from core.system_misc import (
    UPGRADE_MODE_CHOICES,
    UPGRADE_TYPE_BASE_CHOICES,
    UPGRADE_TYPE_DEV_CHOICES,
)


class UpgradeTypeFieldBinding(QWidget):
    """Lightweight binding proxy exposing `upgrade_type` to SettingsDialog.extra_controls."""

    valueChanged = Signal(int)

    def __init__(self, owner: "UpgradeConfigWidget") -> None:
        super().__init__(owner)
        self._owner = owner
        self.hide()

    def value(self) -> int:
        return self._owner.upgrade_type()

    def setValue(self, value: int) -> None:
        self._owner.set_upgrade_type(value)


class UpgradeConfigWidget(QWidget):
    """Clean-room composite row: UpgradeMode combo + UpgradeType combo + UpdateButton."""

    CHECK_TEXT = "检查更新"
    NEW_VERSION_TEXT = "发现新版本"

    valueChanged = Signal(int)
    typeChanged = Signal(int)
    checkRequested = Signal()

    def __init__(
        self,
        upgrade_mode: int = 1,
        upgrade_type: int = 0,
        *,
        dev_mode: bool = False,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._dev_mode = bool(dev_mode)
        self._has_new_version = False

        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)

        self.mode_combo = QComboBox(self)
        self.mode_combo.setProperty("settingsInternalControl", True)
        for label, data in UPGRADE_MODE_CHOICES:
            self.mode_combo.addItem(label, data)

        self.type_combo = QComboBox(self)
        self.type_combo.setProperty("settingsInternalControl", True)
        self._populate_type_choices(include_dev=self._dev_mode or int(upgrade_type) == 2)

        self.check_button = QPushButton(self.CHECK_TEXT, self)
        self.check_button.setObjectName("btnUpdate")
        self.check_button.setProperty("MainButton", "1")

        layout.addWidget(self.mode_combo)
        layout.addWidget(self.type_combo)
        layout.addWidget(self.check_button)
        layout.addStretch()

        self.type_binding = UpgradeTypeFieldBinding(self)

        self.setValue(upgrade_mode)
        self.set_upgrade_type(upgrade_type)

        self.mode_combo.currentIndexChanged.connect(self._on_mode_changed)
        self.type_combo.currentIndexChanged.connect(self._on_type_changed)
        self.check_button.clicked.connect(self.checkRequested.emit)

    def _populate_type_choices(self, *, include_dev: bool) -> None:
        choices = UPGRADE_TYPE_DEV_CHOICES if include_dev else UPGRADE_TYPE_BASE_CHOICES
        with QSignalBlocker(self.type_combo):
            self.type_combo.clear()
            for label, data in choices:
                self.type_combo.addItem(label, data)

    def _on_mode_changed(self, *_: object) -> None:
        self.valueChanged.emit(self.value())

    def _on_type_changed(self, *_: object) -> None:
        val = self.upgrade_type()
        self.typeChanged.emit(val)
        self.type_binding.valueChanged.emit(val)

    def value(self) -> int:
        data = self.mode_combo.currentData()
        return int(data) if data is not None else 1

    def setValue(self, mode: int) -> None:
        with QSignalBlocker(self.mode_combo):
            idx = self.mode_combo.findData(int(mode))
            if idx >= 0:
                self.mode_combo.setCurrentIndex(idx)

    def upgrade_type(self) -> int:
        data = self.type_combo.currentData()
        return int(data) if data is not None else 0

    def set_upgrade_type(self, upgrade_type: int) -> None:
        target = int(upgrade_type)
        if target == 2 and self.type_combo.findData(2) < 0:
            self._populate_type_choices(include_dev=True)
        with QSignalBlocker(self.type_combo):
            idx = self.type_combo.findData(target)
            if idx >= 0:
                self.type_combo.setCurrentIndex(idx)

    def set_new_version_available(self, available: bool) -> None:
        self._has_new_version = bool(available)
        self.check_button.setText(self.NEW_VERSION_TEXT if self._has_new_version else self.CHECK_TEXT)
