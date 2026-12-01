"""Light glass browser for the pin archive and historical screenshot selections."""
from __future__ import annotations

from datetime import datetime
import sqlite3

from PySide6.QtCore import QObject, QRunnable, QSize, Qt, QThreadPool, Signal
from PySide6.QtGui import QIcon, QImage, QPixmap
from PySide6.QtWidgets import (
    QComboBox, QHBoxLayout, QInputDialog, QLabel, QLineEdit, QListView,
    QListWidget, QListWidgetItem, QMenu, QMessageBox, QPushButton, QVBoxLayout,
)

from core.pin_groups import DEFAULT_PIN_GROUP, PinGroupStore
from core.pin_history import ClosedPinEntry
from core.screenshot_history import HistoryScreenshotMeta, ScreenshotHistoryStore
from ui.glass import GlassDialog


_HISTORY_ERRORS = (OSError, ValueError, sqlite3.Error)
_ICON_SIZE = QSize(128, 88)
_PAGE_SIZE = 24
_ITEM_ID = Qt.ItemDataRole.UserRole


def _pin_reader(store):
    return lambda entry: store.read(entry.key).image


class _ThumbnailSignals(QObject):
    loaded = Signal(int, str, QImage)


class _Thumbnails(QRunnable):
    def __init__(self, revision, entries, read):
        super().__init__()
        self.revision = revision
        self.entries = entries
        self.read = read
        self.signals = _ThumbnailSignals()
        self.cancelled = False

    def run(self):
        for entry in self.entries:
            if self.cancelled:
                break
            try:
                image = self.read(entry)
            except _HISTORY_ERRORS:
                continue
            if not image.isNull():
                thumb = image.scaled(_ICON_SIZE, Qt.AspectRatioMode.KeepAspectRatio,
                                     Qt.TransformationMode.SmoothTransformation)
                thumb.setDevicePixelRatio(1)
                self.signals.loaded.emit(self.revision, entry.key, thumb)


class HistoryPanel(GlassDialog):
    """Host owns restored pin windows and applies changed group visibility."""

    pin_restore_requested = Signal(str, object)
    screenshot_pin_requested = Signal(QImage, str)
    discarded_pins = Signal(tuple)
    active_group_changed = Signal(str)

    def __init__(
        self, groups: PinGroupStore, screenshots: ScreenshotHistoryStore,
        parent=None, effect="liquid",
    ):
        super().__init__(parent, effect, dark=False)
        self.groups = groups
        self.pins = groups.history
        self.screenshots = screenshots
        self._page = 0
        self._revision = 0
        self._thumbnails = None
        self._items = {}
        self._entries = {}
        self.setWindowTitle("历史记录")
        self.resize(690, 500)

        self.kind = QComboBox()
        self.kind.addItem("已关闭贴图", "pin")
        self.kind.addItem("历史截图", "screenshot")
        self.group = QComboBox()
        self.search = QLineEdit()
        self.search.setPlaceholderText("搜索名称、时间或编号")
        self.grid = QListWidget()
        self.grid.setViewMode(QListView.ViewMode.IconMode)
        self.grid.setResizeMode(QListView.ResizeMode.Adjust)
        self.grid.setMovement(QListView.Movement.Static)
        self.grid.setIconSize(_ICON_SIZE)
        self.grid.setGridSize(QSize(148, 122))
        self.grid.setSpacing(4)
        self.grid.setAccessibleName("历史缩略图")
        self.status = QLabel()
        self.restore = QPushButton("重贴")
        self.remove = QPushButton("删除记录")
        self.previous = QPushButton("上一页")
        self.next = QPushButton("下一页")
        self.group_menu = QMenu(self)
        self.manage = QPushButton("贴图组")
        self.manage.setMenu(self.group_menu)
        prune = QPushButton("清理失效项")

        filters = QHBoxLayout()
        for widget in (self.kind, self.group, self.search, self.manage):
            filters.addWidget(widget)
        buttons = QHBoxLayout()
        for widget in (self.previous, self.next, self.status):
            buttons.addWidget(widget)
        buttons.addStretch()
        for widget in (prune, self.remove, self.restore):
            buttons.addWidget(widget)
        layout = QVBoxLayout(self)
        layout.addLayout(filters)
        layout.addWidget(self.grid, 1)
        layout.addLayout(buttons)

        self.kind.currentIndexChanged.connect(self.reset_page)
        self.group.currentIndexChanged.connect(self.reset_page)
        self.search.textChanged.connect(self.reset_page)
        self.grid.itemSelectionChanged.connect(self._selection_changed)
        self.grid.itemActivated.connect(self.restore_selected)
        self.restore.clicked.connect(self.restore_selected)
        self.remove.clicked.connect(self.delete_selected)
        self.previous.clicked.connect(lambda: self._step(-1))
        self.next.clicked.connect(lambda: self._step(1))
        prune.clicked.connect(self.prune_invalid)
        self.group_menu.aboutToShow.connect(self._group_actions)
        self.refresh()

    def showEvent(self, event):
        self.refresh()
        super().showEvent(event)

    def refresh(self):
        selected = self.group.currentData()
        self.group.blockSignals(True)
        self.group.clear()
        self.group.addItem("全部贴图组", None)
        for group in self.groups.groups():
            self.group.addItem(group.name, group.key)
        self.group.setCurrentIndex(max(0, self.group.findData(selected)))
        self.group.blockSignals(False)
        self._populate()

    def reset_page(self, *_):
        self._page = 0
        self._populate()

    def _step(self, increment):
        self._page += increment
        self._populate()

    @staticmethod
    def _label(entry: ClosedPinEntry | HistoryScreenshotMeta) -> tuple[str, str]:
        if isinstance(entry, ClosedPinEntry):
            timestamp = entry.closed / 1_000_000_000
            label = entry.title or "贴图"
        else:
            stamp = entry.key.partition("_")[0]
            label = f"{entry.width} × {entry.height}"
        try:
            if isinstance(entry, HistoryScreenshotMeta):
                timestamp = int(stamp) / 1000
            date = datetime.fromtimestamp(timestamp).strftime("%Y-%m-%d %H:%M")
        except (OSError, ValueError, OverflowError):
            date = ""
        return label, date

    def _populate(self):
        pin_mode = self.kind.currentData() == "pin"
        self.group.setEnabled(pin_mode)
        group_filter = self.group.currentData() if pin_mode else None
        assignments = self.groups.assignments() if group_filter is not None else {}
        entries = self.pins.closed_entries() if pin_mode else self.screenshots.entries()
        query = self.search.text().strip().casefold()
        filtered = []
        for entry in entries:
            if group_filter is not None and assignments.get(entry.key, DEFAULT_PIN_GROUP) != group_filter:
                continue
            label, date = self._label(entry)
            if query in f"{label} {date} {entry.key}".casefold():
                filtered.append((entry, label, date))
        pages = max(1, (len(filtered) + _PAGE_SIZE - 1) // _PAGE_SIZE)
        self._page = min(max(0, self._page), pages - 1)
        self.previous.setEnabled(self._page > 0)
        self.next.setEnabled(self._page + 1 < pages)
        self.status.setText(f"{len(filtered)} 项 · {self._page + 1}/{pages} 页")
        offset = self._page * _PAGE_SIZE
        page = filtered[offset:offset + _PAGE_SIZE]
        self._cancel_thumbnails()
        self.grid.clear()
        self._items.clear()
        self._entries.clear()
        for entry, label, date in page:
            item = QListWidgetItem(f"{label}\n{date}" if date else label)
            item.setData(_ITEM_ID, entry.key)
            item.setToolTip(f"{label}\n{date}")
            self._items[entry.key] = item
            self._entries[entry.key] = entry
            self.grid.addItem(item)
        self._selection_changed()
        if page:
            reader = _pin_reader(self.pins) if pin_mode else self.screenshots.selection_image
            task = _Thumbnails(self._revision, tuple(row[0] for row in page), reader)
            task.signals.loaded.connect(self._apply_thumbnail, Qt.ConnectionType.QueuedConnection)
            self._thumbnails = task
            QThreadPool.globalInstance().start(task)


    def _cancel_thumbnails(self):
        self._revision += 1
        if self._thumbnails is not None:
            self._thumbnails.cancelled = True
            self._thumbnails = None

    def _apply_thumbnail(self, revision, key, image):
        if revision == self._revision and key in self._items:
            self._items[key].setIcon(QIcon(QPixmap.fromImage(image)))

    def _selected(self):
        item = self.grid.currentItem()
        return self._entries.get(item.data(_ITEM_ID)) if item else None

    def _selection_changed(self):
        selected = self._selected() is not None
        self.restore.setEnabled(selected)
        self.remove.setEnabled(selected)

    def restore_selected(self, *_):
        entry = self._selected()
        try:
            if isinstance(entry, ClosedPinEntry):
                snapshot = self.pins.read(entry.key)
                self.pin_restore_requested.emit(entry.key, snapshot)
            elif isinstance(entry, HistoryScreenshotMeta):
                image = self.screenshots.selection_image(entry)
                if image.isNull():
                    raise ValueError("历史截图已丢失或损坏")
                self.screenshot_pin_requested.emit(image, self.groups.active_group)
        except _HISTORY_ERRORS as exc:
            self.status.setText(str(exc))

    def delete_selected(self, *_):
        entry = self._selected()
        if entry is None or not self._confirm("删除历史记录", "删除选中的历史记录？"):
            return
        try:
            if isinstance(entry, ClosedPinEntry):
                if self.pins.discard_closed(entry.key, expected_closed=entry.closed):
                    self.discarded_pins.emit((entry.key,))
            else:
                self.screenshots.delete(entry.key)
            self.refresh()
        except _HISTORY_ERRORS as exc:
            self.status.setText(str(exc))

    def prune_invalid(self):
        try:
            if self.kind.currentData() == "pin":
                removed = self.pins.prune_invalid()
                if removed:
                    self.discarded_pins.emit(removed)
            else:
                removed = self.screenshots.prune_invalid()
            self.refresh()
            self.status.setText(f"已清理 {len(removed)} 条失效记录")
        except _HISTORY_ERRORS as exc:
            self.status.setText(str(exc))

    def _confirm(self, title, text):
        return QMessageBox.question(self, title, text,
                                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
                                    QMessageBox.StandardButton.No) == QMessageBox.StandardButton.Yes

    def _group_actions(self):
        menu = self.group_menu
        active = self.groups.active_group
        target = self.group.currentData() or active
        groups = self.groups.groups()
        menu.clear()
        menu.addAction("新建贴图组", self._create_group)
        switch = menu.addMenu("切换活跃组")
        for group in groups:
            action = switch.addAction(group.name, lambda _checked=False, key=group.key: self._activate_group(key))
            action.setCheckable(True)
            action.setChecked(group.key == active)
        menu.addAction("重命名所选组", lambda: self._rename_group(target))
        menu.addAction("清空所选组", lambda: self._clear_group(target))
        if target != DEFAULT_PIN_GROUP:
            menu.addAction("删除所选组", lambda: self._delete_group(target))
        entry = self._selected()
        if isinstance(entry, ClosedPinEntry):
            move = menu.addMenu("将所选贴图移至")
            for group in groups:
                move.addAction(group.name, lambda _checked=False, key=group.key: self._move_pin(entry.key, key))

    def _activate_group(self, key):
        self._mutate_group(lambda: self.groups.activate(key))

    def _create_group(self):
        name, ok = QInputDialog.getText(self, "新建贴图组", "名称")
        if ok:
            self._mutate_group(lambda: self.groups.create(name))

    def _rename_group(self, key):
        current = next(group.name for group in self.groups.groups() if group.key == key)
        name, ok = QInputDialog.getText(self, "重命名贴图组", "名称", text=current)
        if ok:
            self._mutate_group(lambda: self.groups.rename(key, name))

    def _clear_group(self, key):
        if self._confirm("清空贴图组", "清空此组的桌面贴图和已关闭历史？"):
            self._mutate_group(lambda: self.groups.clear_group(key))

    def _delete_group(self, key):
        targets = {group.name: group.key for group in self.groups.groups() if group.key != key}
        options = [f"移至 {name}" for name in targets]
        options.append("删除组及其中的贴图")
        choice, ok = QInputDialog.getItem(self, "删除贴图组", "处理组内贴图", options, 0, False)
        if ok and choice == options[-1]:
            if self._confirm("删除贴图组", "删除此组及全部桌面贴图和已关闭历史？"):
                self._mutate_group(lambda: self.groups.delete(key))
        elif ok:
            self._mutate_group(lambda: self.groups.delete(key, move_to=targets[choice[3:]]))

    def _move_pin(self, key, group_key):
        self._mutate_group(lambda: self.groups.assign(key, group_key))

    def _mutate_group(self, operation):
        before = self.groups.active_group
        try:
            result = operation()
            if isinstance(result, tuple) and result:
                self.discarded_pins.emit(result)
            after = self.groups.active_group
            if before != after:
                self.active_group_changed.emit(after)
            self.refresh()
        except _HISTORY_ERRORS as exc:
            self.status.setText(str(exc))

    def closeEvent(self, event):
        self._cancel_thumbnails()
        super().closeEvent(event)
