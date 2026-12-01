"""Capture immutable per-output frames, then compose in physical pixel space."""
from dataclasses import dataclass
import logging
import time

from PySide6.QtCore import QObject, QThread, QTimer, Qt, Signal, Slot
from PySide6.QtGui import QImage, QPainter

from core.geometry import PixelRect, ScreenMapping
from core.hdr_capture import (
    ColdStartFrameNotReadyError,
    DisplayHdrInfo,
    Float16Duplicator,
    query_display_hdr_info,
)
from core.screenshot_mode import should_use_dxgi_for_output
from core.windows import qt_screen_for_mapping, screen_mappings

log = logging.getLogger(__name__)


@dataclass
class ScreenFrame:
    mapping: ScreenMapping
    image: QImage
    backend: str

    def sample(self, x, y):
        if not self.mapping.physical.contains((x, y)):
            return None
        return self.image.pixelColor(x - self.mapping.physical.x, y - self.mapping.physical.y)


def compose_selection(frames, selection, maximum_pixels=100_000_000):
    if selection.width * selection.height > maximum_pixels:
        raise ValueError("选区超过像素上限，请缩小截图区域")
    result = QImage(selection.width, selection.height, QImage.Format.Format_ARGB32)
    if result.isNull():
        raise MemoryError("无法分配截图缓冲区")
    result.fill(0)  # Unoccupied desktop gaps remain transparent.
    painter = QPainter(result)
    try:
        for frame in frames:
            overlap = selection.intersection(frame.mapping.physical)
            if overlap:
                cropped = frame.image.copy(overlap.x - frame.mapping.physical.x,
                                           overlap.y - frame.mapping.physical.y,
                                           overlap.width, overlap.height)
                painter.drawImage(overlap.x - selection.x, overlap.y - selection.y, cropped)
    finally:
        painter.end()
    return result


def _dxcam_outputs(dxcam):
    # DXcam 0.3.0's public output_info omits display names. Keep this guarded
    # descriptor bridge isolated: never guess monitor identity from dimensions/order.
    factory = getattr(dxcam, "__factory", None)
    outputs = getattr(factory, "outputs", None)
    if outputs is None:
        raise RuntimeError("DXcam 输出名称接口变化；请选择 Qt 后端")
    return {output.devicename.casefold(): (device, index)
            for device, group in enumerate(outputs) for index, output in enumerate(group)}


class _CaptureWorker(QObject):
    ready = Signal(object)
    failed = Signal(str)

    def __init__(self):
        super().__init__()
        self._cameras = {}
        self._hdr_filter = 2

    @Slot(int)
    def set_hdr_filter(self, hdr_filter):
        self._hdr_filter = int(hdr_filter)

    def _drop_camera(self, key):
        camera = self._cameras.pop(key, None)
        if camera is not None:
            try:
                camera.release()
            except Exception:
                pass

    @Slot()
    def release_all(self):
        for key in list(self._cameras):
            self._drop_camera(key)

    @Slot(object, str)
    def warmup(self, mappings, backend):
        """Pre-initialize DXGI / HDR desktop duplication in the background before the first F1 press."""
        if backend == "qt" or not mappings:
            return
        try:
            import dxcam
            outputs = _dxcam_outputs(dxcam)
            factory = getattr(dxcam, "__factory", None)
            devices_list = getattr(factory, "devices", None)
            outputs_list = getattr(factory, "outputs", None)
            hdr_infos = query_display_hdr_info() if devices_list is not None else {}
            for mapping in mappings:
                try:
                    name_cf = mapping.name.casefold()
                    indices = outputs.get(name_cf)
                    if indices is None:
                        continue
                    dev_idx, out_idx = indices
                    hdr_info = (hdr_infos.get(name_cf) or DisplayHdrInfo(device_name=mapping.name)).with_filter(
                        self._hdr_filter
                    )
                    if not should_use_dxgi_for_output(backend, advanced_color=bool(hdr_info.advanced_color)):
                        continue
                    raw_output = (
                        outputs_list[dev_idx][out_idx]
                        if outputs_list is not None and dev_idx < len(outputs_list) and out_idx < len(outputs_list[dev_idx])
                        else None
                    )
                    use_hdr = bool(
                        hdr_info.advanced_color
                        and devices_list is not None
                        and dev_idx < len(devices_list)
                        and raw_output is not None
                        and hasattr(raw_output, "output")
                    )
                    key = (dev_idx, out_idx, mapping.physical.width, mapping.physical.height, use_hdr)
                    camera = self._cameras.get(key)
                    if use_hdr:
                        if camera is None:
                            camera = Float16Duplicator(devices_list[dev_idx], raw_output)
                            self._cameras[key] = camera
                        camera.warmup(hdr_info, max_attempts=4, timeout_ms=25)
                    else:
                        if camera is None:
                            camera = dxcam.create(
                                device_idx=dev_idx,
                                output_idx=out_idx,
                                output_color="BGRA",
                                processor_backend="numpy",
                                max_buffer_len=2,
                            )
                            self._cameras[key] = camera
                        for _ in range(3):
                            if camera.grab(new_frame_only=False) is not None:
                                break
                            time.sleep(0.015)
                except Exception:
                    log.debug("Background DXGI warmup skipped for %s", mapping.name, exc_info=True)
        except Exception:
            log.debug("Background DXGI warmup skipped", exc_info=True)

    @Slot(object, str)
    def capture(self, mappings, backend):
        started = time.perf_counter()
        images, issues = {}, []
        if backend != "qt":
            try:
                import dxcam
                outputs = _dxcam_outputs(dxcam)
                factory = getattr(dxcam, "__factory", None)
                devices_list = getattr(factory, "devices", None)
                outputs_list = getattr(factory, "outputs", None)
                hdr_infos = query_display_hdr_info() if devices_list is not None else {}
                active_keys = set()
                for mapping in mappings:
                    key = None
                    try:
                        name_cf = mapping.name.casefold()
                        indices = outputs.get(name_cf)
                        if indices is None:
                            raise RuntimeError("DXGI 未报告此显示器")
                        dev_idx, out_idx = indices
                        hdr_info = (hdr_infos.get(name_cf) or DisplayHdrInfo(device_name=mapping.name)).with_filter(
                            self._hdr_filter
                        )
                        if not should_use_dxgi_for_output(backend, advanced_color=bool(hdr_info.advanced_color)):
                            continue
                        raw_output = (
                            outputs_list[dev_idx][out_idx]
                            if outputs_list is not None and dev_idx < len(outputs_list) and out_idx < len(outputs_list[dev_idx])
                            else None
                        )
                        use_hdr = bool(
                            hdr_info.advanced_color
                            and devices_list is not None
                            and dev_idx < len(devices_list)
                            and raw_output is not None
                            and hasattr(raw_output, "output")
                        )
                        # Drop any opposite-mode duplicator on the same DXGI output before opening a new one.
                        opposite_key = (dev_idx, out_idx, mapping.physical.width, mapping.physical.height, not use_hdr)
                        self._drop_camera(opposite_key)

                        key = (dev_idx, out_idx, mapping.physical.width, mapping.physical.height, use_hdr)
                        active_keys.add(key)
                        camera = self._cameras.get(key)
                        if use_hdr:
                            if camera is None:
                                camera = Float16Duplicator(devices_list[dev_idx], raw_output)
                                self._cameras[key] = camera
                            img = camera.grab(hdr_info)
                            if img.isNull() or (img.width(), img.height()) != (mapping.physical.width, mapping.physical.height):
                                raise RuntimeError(f"HDR 画面尺寸 {(img.width(), img.height())} 与显示器不一致")
                            images[mapping.name] = img
                        else:
                            if camera is None:
                                camera = dxcam.create(device_idx=dev_idx, output_idx=out_idx,
                                                      output_color="BGRA", processor_backend="numpy",
                                                      max_buffer_len=2)
                                self._cameras[key] = camera
                            frame = None
                            for _ in range(10):
                                frame = camera.grab(new_frame_only=False)
                                if frame is not None:
                                    break
                                time.sleep(0.01)
                            if frame is None:
                                raise ColdStartFrameNotReadyError("DXGI 首帧尚未就绪，本次自动回退")
                            if frame.shape[:2] != (mapping.physical.height, mapping.physical.width):
                                raise RuntimeError(f"画面尺寸 {frame.shape[:2]} 与显示器不一致")
                            images[mapping.name] = QImage(frame.data, frame.shape[1], frame.shape[0],
                                                         frame.strides[0], QImage.Format.Format_RGB32).copy()
                    except ColdStartFrameNotReadyError as exc:
                        # Keep camera subscribed in self._cameras so the next F1 hits a warm duplicator!
                        issues.append(f"{mapping.name}: {exc}")
                        log.info("DXGI cold-start frame deferred on %s; keeping duplicator warm", mapping.name)
                    except Exception as exc:
                        if key is not None:
                            self._drop_camera(key)
                        issues.append(f"{mapping.name}: {exc}")
                        log.warning("DXcam capture: %s", issues[-1])
                for stale_key in set(self._cameras) - active_keys:
                    self._drop_camera(stale_key)
            except Exception as exc:
                self.release_all()
                issues.append(f"DXcam 不可用：{exc}")
                log.exception("DXcam initialization failed")
        else:
            self.release_all()
        if backend == "dxcam" and len(images) != len(mappings):
            self.failed.emit("；".join(issues))
            return
        self.ready.emit((mappings, images, issues, started))


class CaptureService(QObject):
    request = Signal(object, str)
    warmup_requested = Signal(object, str)
    hdr_filter_changed = Signal(int)
    release_requested = Signal()
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.app = app
        self.thread = QThread(self)
        self.worker = _CaptureWorker()
        self.worker.moveToThread(self.thread)
        self.request.connect(self.worker.capture)
        self.warmup_requested.connect(self.worker.warmup)
        self.hdr_filter_changed.connect(self.worker.set_hdr_filter)
        self.release_requested.connect(self.worker.release_all, Qt.ConnectionType.BlockingQueuedConnection)
        self.worker.ready.connect(self._finish)
        self.worker.failed.connect(self.failed)
        self.thread.finished.connect(self.worker.deleteLater)
        self.thread.start()
        self._preferred_backend = "auto"
        self._hdr_filter = 2
        self._warmup_timer = QTimer(self)
        self._warmup_timer.setSingleShot(True)
        self._warmup_timer.timeout.connect(lambda: self.prewarm(self._preferred_backend))
        if app.platformName() != "offscreen":
            self._warmup_timer.start(60)

    def set_hdr_filter(self, hdr_filter: int, *, prewarm_on_change: bool = True):
        normalized = int(hdr_filter)
        if self._hdr_filter == normalized:
            return
        self._hdr_filter = normalized
        self.hdr_filter_changed.emit(normalized)
        if prewarm_on_change and self._preferred_backend != "qt":
            self.prewarm(self._preferred_backend)

    def refresh_mode(self, backend="auto"):
        self._preferred_backend = backend
        self._warmup_timer.stop()
        if backend == "qt":
            if self.thread.isRunning():
                self.release_requested.emit()
            return
        self.prewarm(backend)

    def prewarm(self, backend="auto"):
        if backend == "qt" or self.app.platformName() == "offscreen" or not self.thread.isRunning():
            return
        try:
            self.warmup_requested.emit(screen_mappings(self.app), backend)
        except Exception:
            log.debug("CaptureService prewarm skipped", exc_info=True)

    def capture(self, backend="auto"):
        try:
            self.request.emit(screen_mappings(self.app), backend)
        except Exception as exc:
            self.failed.emit(str(exc))

    @Slot(object)
    def _finish(self, payload):
        mappings, images, issues, started = payload
        try:
            if mappings != screen_mappings(self.app):
                raise RuntimeError("抓屏过程中显示布局变化，请重新截图")
            frames = []
            for mapping in mappings:
                image = images.get(mapping.name)
                backend = "DXcam / DXGI"
                if image is None:
                    # QScreen/QPixmap access stays exclusively on the GUI thread.
                    image = qt_screen_for_mapping(self.app, mapping).grabWindow(0).toImage().convertToFormat(QImage.Format.Format_RGB32)
                    image.setDevicePixelRatio(1)
                    backend = "Qt / Win32"
                if image.isNull() or (image.width(), image.height()) != (mapping.physical.width, mapping.physical.height):
                    raise RuntimeError(f"{mapping.name} 抓屏尺寸不正确，已取消以避免错位")
                frames.append(ScreenFrame(mapping, image, backend))
            self.ready.emit(frames, {"milliseconds": round((time.perf_counter() - started) * 1000, 1),
                                     "issues": issues, "backends": [f.backend for f in frames]})
        except Exception as exc:
            log.exception("Finishing capture failed")
            self.failed.emit(str(exc))

    def shutdown(self):
        self._warmup_timer.stop()
        if self.thread.isRunning():
            self.release_requested.emit()
            self.thread.quit()
            self.thread.wait()
