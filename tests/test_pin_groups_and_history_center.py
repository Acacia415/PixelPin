from __future__ import annotations

import json
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

import shiboken6
from PySide6.QtCore import QEvent, QPoint, QThreadPool
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication, QToolButton, QWidget

from core.desktop_tools import HISTORY_DESKTOP_ACTION
from core.geometry import PixelRect
from core.pin_groups import DEFAULT_PIN_GROUP, PinGroupStore, dispatch_pin_group_action
from core.pin_history import PinHistoryStore, PinRecord, PinSnapshot
from core.screenshot_history import ScreenshotHistoryStore
from core.tray_actions import HISTORY_TRAY_COMMANDS
from ui.desktop_more_panel import DesktopMorePanel
from ui.history_panel import HistoryPanel


def image(width=10, height=8):
    result = QImage(width, height, QImage.Format.Format_RGB32)
    result.fill(QColor("teal"))
    return result


class PinGroupHistoryTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        work_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_temp.mkdir(parents=True, exist_ok=True)
        self.temp = TemporaryDirectory(dir=work_temp, prefix="pin-groups-")
        self.root = Path(self.temp.name)
        self.history = PinHistoryStore(self.root)
        self.groups = PinGroupStore(self.history)
        self.screenshots = ScreenshotHistoryStore(self.root / "screenshots")
        self.widgets = []

    def tearDown(self):
        for widget in self.widgets:
            if shiboken6.isValid(widget):
                widget.close()
                widget.deleteLater()
        QThreadPool.globalInstance().waitForDone(5000)
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.temp.cleanup()

    def store_pin(self, key, created=10, closed=20, title="示例", hidden=False):
        snapshot = PinSnapshot(image(), QPoint(3, 4), 1.25, 0.8, title=title, hidden=hidden)
        record = PinRecord(key, created, closed, snapshot)
        self.history.write(record, 100)
        return record

    def store_screenshot(self):
        frame = PixelRect(-100, -30, 20, 16)
        selection = PixelRect(-96, -26, 10, 6)
        self.assertTrue(self.screenshots.record(image(), frame, selection, frame, 10))
        return self.screenshots.entries()[0]

    def test_legacy_records_and_switch_respect_user_hidden(self):
        self.store_pin("old", closed=None)
        group = self.groups.create("工作")
        self.groups.rename(DEFAULT_PIN_GROUP, "个人")
        self.groups.assign("new", group.key)
        self.groups.assign("hidden", group.key)
        self.assertEqual(self.groups.group_for("old"), DEFAULT_PIN_GROUP)
        self.assertEqual(self.groups.visibility_for(["old", "new"]), {"old": True, "new": False})
        self.groups.activate(group.key)
        reopened = PinGroupStore(PinHistoryStore(self.root))
        self.assertEqual(reopened.active_group, group.key)
        self.assertEqual(reopened.groups()[0].name, "个人")
        self.assertEqual(reopened.visibility_for(["old", "new", "hidden"], {"hidden"}),
                         {"old": False, "new": True, "hidden": False})
        with self.assertRaises(ValueError):
            self.groups.delete(DEFAULT_PIN_GROUP, move_to=group.key)

    def test_actions_and_name_conflicts(self):
        group = self.groups.create("Plans")
        with self.assertRaises(ValueError):
            self.groups.create(" plans ")
        self.assertEqual(dispatch_pin_group_action("pin_group_next", self.groups), group.key)
        self.assertEqual(dispatch_pin_group_action("pin_group_previous", self.groups), DEFAULT_PIN_GROUP)
        self.assertEqual(dispatch_pin_group_action(f"pin_group_activate:{group.key}", self.groups), group.key)
        self.assertIsNone(dispatch_pin_group_action("translate", self.groups))

    def test_delete_move_then_clear_blocks_queued_archive_write(self):
        source = self.groups.create("源")
        target = self.groups.create("目标")
        late = self.store_pin("closed")
        live = self.store_pin("live", closed=None)
        for key in ("closed", "live", "unsaved"):
            self.groups.assign(key, source.key)
        self.groups.activate(source.key)
        self.assertEqual(self.groups.delete(source.key, move_to=target.key), ())
        self.assertEqual(self.groups.active_group, target.key)
        self.assertEqual(self.groups.group_for("closed"), target.key)
        self.assertCountEqual(self.groups.clear_group(target.key), ["live", "closed", "unsaved"])
        self.history.write(late, 100)
        self.history.write(live, 100)
        self.assertEqual(self.history.list_records(), [])
        with self.assertRaises(ValueError):
            self.groups.assign("unsaved", target.key)

    def test_group_restore_order_and_removal(self):
        group = self.groups.create("其他")
        for key, created, closed in (("created", 2, 5), ("closed", 1, 6), ("other", 3, 7)):
            self.store_pin(key, created, closed)
        self.groups.assign("other", group.key)
        self.assertEqual(self.groups.latest_closed().key, "closed")
        self.assertEqual(self.groups.latest_closed(by_creation=True).key, "created")
        self.groups.activate(group.key)
        self.assertEqual(self.groups.latest_closed().key, "other")
        self.assertEqual(self.groups.delete(group.key), ("other",))
        self.assertEqual(self.groups.active_group, DEFAULT_PIN_GROUP)
        self.assertFalse(self.history.discard_closed("created", expected_closed=100))
        self.assertEqual(len(self.history.closed_entries()), 2)

    def test_screenshot_crop_clips_and_preserves_frame_loader(self):
        entry = self.store_screenshot()
        crop = self.screenshots.selection_image(entry)
        self.assertEqual((crop.width(), crop.height()), (5, 3))
        self.assertEqual(crop.pixelColor(0, 0), QColor("teal"))
        full = self.screenshots.load_at(0, PixelRect(0, 0, 20, 16), 10)
        self.assertEqual(full.frame_image.size(), image().size())
        self.assertEqual(full.selection, PixelRect(4, 4, 10, 6))
        (self.screenshots.directory / entry.image_file).write_text("bad image", encoding="utf-8")
        self.assertEqual(self.screenshots.prune_invalid(), (entry.key,))
        self.assertEqual(ScreenshotHistoryStore(self.screenshots.directory).count, 0)

    def test_index_commit_failure_preserves_existing_screenshots_on_record_and_trim(self):
        entry = self.store_screenshot()
        initial_index = self.screenshots.index_path.read_bytes()
        original_path = self.screenshots.directory / entry.image_file
        original_png = original_path.read_bytes()
        frame = PixelRect(0, 0, 10, 8)
        replacement = image()
        replacement.fill(QColor("orange"))

        with patch.object(self.screenshots, "_save_index", side_effect=OSError("index write failed")):
            with self.assertRaisesRegex(OSError, "index write failed"):
                self.screenshots.record(replacement, frame, frame, frame, 1)
            self.assertEqual(self.screenshots.entries(), (entry,))
            with self.assertRaisesRegex(OSError, "index write failed"):
                self.screenshots.trim(0)

        self.assertEqual(self.screenshots.entries(), (entry,))
        self.assertEqual(self.screenshots.index_path.read_bytes(), initial_index)
        self.assertEqual(original_path.read_bytes(), original_png)
        self.assertEqual(list(self.screenshots.directory.glob("*.png")), [original_path])
        reopened = ScreenshotHistoryStore(self.screenshots.directory)
        self.assertEqual(reopened.entries(), (entry,))
        self.assertEqual(reopened.selection_image(entry).pixelColor(0, 0), QColor("teal"))

        self.assertTrue(self.screenshots.record(replacement, frame, frame, frame, 1))
        latest, = ScreenshotHistoryStore(self.screenshots.directory).entries()
        self.assertEqual(self.screenshots.selection_image(latest).pixelColor(0, 0), QColor("orange"))
        self.assertFalse(original_path.exists())

    def test_reopening_within_same_timestamp_does_not_reuse_image_name(self):
        with patch("core.screenshot_history.time.time", return_value=100):
            first = self.store_screenshot()
            reopened = ScreenshotHistoryStore(self.screenshots.directory)
            frame = PixelRect(0, 0, 10, 8)
            replacement = image()
            replacement.fill(QColor("orange"))
            self.assertTrue(reopened.record(replacement, frame, frame, frame, 2))
        latest, previous = reopened.entries()
        self.assertEqual(previous, first)
        self.assertNotEqual(latest.key, previous.key)
        self.assertNotEqual(latest.image_file, previous.image_file)
        self.assertEqual(reopened.selection_image(previous).pixelColor(0, 0), QColor("teal"))
        self.assertEqual(reopened.selection_image(latest).pixelColor(0, 0), QColor("orange"))

    def test_trim_keeps_image_referenced_by_a_legacy_duplicate_entry(self):
        entry = self.store_screenshot()
        index = self.screenshots.index_path
        manifest = json.loads(index.read_text(encoding="utf-8"))
        manifest["items"].append(dict(manifest["items"][0]))
        index.write_text(json.dumps(manifest), encoding="utf-8")

        reopened = ScreenshotHistoryStore(self.screenshots.directory)
        self.assertEqual(reopened.count, 2)
        reopened.trim(1)
        self.assertEqual(reopened.entries(), (entry,))
        self.assertEqual(reopened.selection_image(entry).pixelColor(0, 0), QColor("teal"))

    def test_pin_cleanup_prunes_invalid_closed_only(self):
        self.store_pin("open", closed=None)
        self.store_pin("bad")
        self.store_pin("valid")
        with self.history._connect() as db:
            db.execute("UPDATE pins SET image = X'00' WHERE key IN ('bad', 'open')")
        self.assertEqual(self.history.prune_invalid(), ("bad",))
        self.assertCountEqual([row.key for row in self.history.list_records()], ["open", "valid"])

    def test_panel_filters_and_restores_both_types(self):
        self.store_pin("alpha", title="Alpha")
        self.store_pin("beta", title="Beta")
        group = self.groups.create("工作")
        self.groups.assign("beta", group.key)
        entry = self.store_screenshot()
        panel = HistoryPanel(self.groups, self.screenshots)
        self.widgets.append(panel)
        panel.search.setText("ALPHA")
        self.assertEqual(panel.grid.count(), 1)
        panel.group.setCurrentIndex(panel.group.findData(group.key))
        self.assertEqual(panel.grid.count(), 0)
        panel.search.clear()
        self.assertEqual(panel.grid.count(), 1)
        restored = []
        panel.pin_restore_requested.connect(lambda key, snapshot: restored.append((key, snapshot)))
        panel.grid.setCurrentRow(0)
        panel.restore_selected()
        self.assertEqual(restored[0][0], "beta")
        self.assertEqual(restored[0][1].pos, QPoint(3, 4))
        panel.kind.setCurrentIndex(1)
        panel.grid.setCurrentRow(0)
        pinned = []
        panel.screenshot_pin_requested.connect(lambda img, key: pinned.append((img, key)))
        panel.restore_selected()
        self.assertEqual(pinned[0][0].size(), self.screenshots.selection_image(entry).size())
        self.assertEqual(pinned[0][1], DEFAULT_PIN_GROUP)

    def test_group_menu_activates_and_panel_cleanup_emits_keys(self):
        self.store_pin("old")
        group = self.groups.create("工作")
        self.groups.assign("old", group.key)
        panel = HistoryPanel(self.groups, self.screenshots)
        self.widgets.append(panel)
        changes = []
        discarded = []
        panel.active_group_changed.connect(changes.append)
        panel.discarded_pins.connect(discarded.append)
        panel._group_actions()
        switch = panel.group_menu.actions()[1].menu()
        switch.actions()[1].trigger()
        self.assertEqual(changes, [group.key])
        with patch.object(panel, "_confirm", return_value=True):
            panel._clear_group(group.key)
        self.assertEqual(discarded, [("old",)])
        self.assertEqual(panel.grid.count(), 0)

    def test_more_panel_optional_history_keeps_existing_layout_order(self):
        owner = QWidget()
        self.widgets.append(owner)
        panel = DesktopMorePanel(owner, lambda _key, _callback, parent: QToolButton(parent))
        self.widgets.append(panel)
        tokens = []
        panel.action_requested.connect(tokens.append)
        panel.set_actions(["screenshot"])
        panel.set_history_entry(True)
        panel.set_actions(["pin", "screenshot"])
        self.assertEqual(panel.keys, ("pin", "screenshot", HISTORY_DESKTOP_ACTION.key))
        panel.buttons[-1].click()
        self.assertEqual(tokens, [HISTORY_TRAY_COMMANDS[0][1]])
        panel.set_history_entry(False)
        self.assertEqual(panel.keys, ("pin", "screenshot"))
        panel.dispose()
