"""Tests for System -> Network Proxy (PixPin 0x14003c730 / 0x140048dc0 / 0x1401f5a40)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import socket
import struct
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
import urllib.request

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtNetwork import QNetworkProxy, QNetworkProxyFactory
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.network_proxy import (
    PROXY_TYPE_CHOICES,
    NetworkProxyConfig,
    ProxyType,
    apply_qt_application_proxy,
    open_url_with_proxy,
    parse_network_proxy,
    serialize_network_proxy,
    strip_network_proxy_secret,
    validate_network_proxy,
    verify_network_proxy,
)
from core.ocr import OcrLine, OcrResult
from core.settings_transfer import export_settings, import_settings
from core.translator import redact_translation_error, translate_screenshot
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


def _ensure_app() -> QApplication:
    app = QApplication.instance()
    if app is None:
        app = QApplication([])
    return app


def _read_full_http_request(conn: socket.socket) -> bytes:
    """Read HTTP headers plus full Content-Length body to avoid Windows TCP RST (WinError 10054) on close."""
    data = bytearray()
    while b"\r\n\r\n" not in data:
        chunk = conn.recv(4096)
        if not chunk:
            return bytes(data)
        data.extend(chunk)
    hdr_end = data.index(b"\r\n\r\n") + 4
    content_len = 0
    for raw_line in bytes(data[:hdr_end]).decode("iso-8859-1", errors="replace").split("\r\n"):
        if raw_line.lower().startswith("content-length:"):
            try:
                content_len = max(0, int(raw_line.split(":", 1)[1].strip()))
            except ValueError:
                content_len = 0
            break
    while len(data) - hdr_end < content_len:
        chunk = conn.recv(min(4096, content_len - (len(data) - hdr_end)))
        if not chunk:
            break
        data.extend(chunk)
    return bytes(data)


class _LoopbackHttpProxy:
    """Minimal loopback HTTP proxy server for offline unit tests."""

    def __init__(self, response_body: bytes) -> None:
        self._response_body = response_body
        self.requests: list[bytes] = []
        self._srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._srv.bind(("127.0.0.1", 0))
        self._srv.listen(4)
        self.port = self._srv.getsockname()[1]
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._serve, daemon=True)
        self._thread.start()

    def _serve(self) -> None:
        self._srv.settimeout(0.2)
        while not self._stop.is_set():
            try:
                conn, _ = self._srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            with conn:
                conn.settimeout(2.0)
                raw_req = _read_full_http_request(conn)
                self.requests.append(raw_req)
                header = (
                    f"HTTP/1.1 200 OK\r\n"
                    f"Content-Type: application/json\r\n"
                    f"Content-Length: {len(self._response_body)}\r\n"
                    f"Connection: close\r\n\r\n"
                ).encode("ascii")
                conn.sendall(header + self._response_body)
                try:
                    conn.shutdown(socket.SHUT_WR)
                except OSError:
                    pass

    def close(self) -> None:
        self._stop.set()
        self._srv.close()
        self._thread.join(timeout=2.0)


class _LoopbackSocks5Server:
    """Minimal loopback RFC 1928 / RFC 1929 SOCKS5 server for offline unit tests."""

    def __init__(
        self,
        *,
        expected_user: str = "",
        expected_pass: str = "",
        http_payload: bytes = b"{}",
    ) -> None:
        self.expected_user = expected_user
        self.expected_pass = expected_pass
        self.http_payload = http_payload
        self.connected_targets: list[tuple[str, int]] = []
        self._srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._srv.bind(("127.0.0.1", 0))
        self._srv.listen(4)
        self.port = self._srv.getsockname()[1]
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._serve, daemon=True)
        self._thread.start()

    @staticmethod
    def _recv_exact(conn: socket.socket, n: int) -> bytes:
        buf = bytearray()
        while len(buf) < n:
            chunk = conn.recv(n - len(buf))
            if not chunk:
                raise ConnectionError("eof")
            buf.extend(chunk)
        return bytes(buf)

    def _serve(self) -> None:
        self._srv.settimeout(0.2)
        while not self._stop.is_set():
            try:
                conn, _ = self._srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle_client, args=(conn,), daemon=True).start()

    def _handle_client(self, conn: socket.socket) -> None:
        with conn:
            conn.settimeout(2.0)
            try:
                ver, nmethods = self._recv_exact(conn, 2)
                if ver != 0x05:
                    return
                methods = self._recv_exact(conn, nmethods)
                if self.expected_user or self.expected_pass:
                    if 0x02 not in methods:
                        conn.sendall(b"\x05\xff")
                        return
                    conn.sendall(b"\x05\x02")
                    aver, ulen = self._recv_exact(conn, 2)
                    user = self._recv_exact(conn, ulen).decode("utf-8")
                    plen = self._recv_exact(conn, 1)[0]
                    pwd = self._recv_exact(conn, plen).decode("utf-8")
                    if aver != 0x01 or user != self.expected_user or pwd != self.expected_pass:
                        conn.sendall(b"\x01\x01")
                        return
                    conn.sendall(b"\x01\x00")
                else:
                    conn.sendall(b"\x05\x00")

                # Optional CONNECT request (verify_network_proxy closes right after handshake)
                try:
                    hdr = self._recv_exact(conn, 4)
                except ConnectionError:
                    return
                _v, cmd, _rsv, atyp = hdr
                if cmd != 0x01:
                    conn.sendall(b"\x05\x07\x00\x01\x00\x00\x00\x00\x00\x00")
                    return
                if atyp == 0x01:
                    host = socket.inet_ntoa(self._recv_exact(conn, 4))
                elif atyp == 0x03:
                    dlen = self._recv_exact(conn, 1)[0]
                    host = self._recv_exact(conn, dlen).decode("ascii")
                else:
                    conn.sendall(b"\x05\x08\x00\x01\x00\x00\x00\x00\x00\x00")
                    return
                dst_port = struct.unpack("!H", self._recv_exact(conn, 2))[0]
                self.connected_targets.append((host, dst_port))
                conn.sendall(b"\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x50")

                # Read tunneled HTTP request and return canned HTTP response
                raw_req = _read_full_http_request(conn)
                if not raw_req:
                    return
                resp_hdr = (
                    f"HTTP/1.1 200 OK\r\n"
                    f"Content-Type: application/json\r\n"
                    f"Content-Length: {len(self.http_payload)}\r\n"
                    f"Connection: close\r\n\r\n"
                ).encode("ascii")
                conn.sendall(resp_hdr + self.http_payload)
                try:
                    conn.shutdown(socket.SHUT_WR)
                except OSError:
                    pass
            except OSError:
                return

    def close(self) -> None:
        self._stop.set()
        self._srv.close()
        self._thread.join(timeout=2.0)


class SystemNetworkProxyTests(unittest.TestCase):
    def setUp(self) -> None:
        _ensure_app()
        base_tmp = Path(__file__).resolve().parents[1] / "work" / "temp"
        base_tmp.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=str(base_tmp))
        self.root = Path(self._tmp.name)
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()

    def tearDown(self) -> None:
        QNetworkProxyFactory.setUseSystemConfiguration(False)
        QNetworkProxy.setApplicationProxy(QNetworkProxy(QNetworkProxy.ProxyType.NoProxy))
        self._env.stop()
        self._tmp.cleanup()

    def test_choices_order_and_json_roundtrip(self) -> None:
        self.assertEqual(
            [code for _, code in PROXY_TYPE_CHOICES],
            [0, 2, 1, 3],
        )
        default_cfg = parse_network_proxy("")
        self.assertEqual(default_cfg, NetworkProxyConfig(0, "", 0, "", ""))
        self.assertFalse(default_cfg.uses_custom_endpoint)
        self.assertEqual(serialize_network_proxy(default_cfg), "")

        no_proxy_cfg = NetworkProxyConfig(proxy_type=int(ProxyType.NO_PROXY))
        self.assertFalse(no_proxy_cfg.uses_custom_endpoint)
        raw_no_proxy = serialize_network_proxy(no_proxy_cfg)
        self.assertEqual(parse_network_proxy(raw_no_proxy), no_proxy_cfg)

        socks_cfg = NetworkProxyConfig(1, "127.0.0.1", 1080, "alice", "secret123")
        self.assertTrue(socks_cfg.uses_custom_endpoint)
        self.assertTrue(socks_cfg.has_valid_endpoint)
        raw_socks = serialize_network_proxy(socks_cfg)
        self.assertEqual(validate_network_proxy(raw_socks), socks_cfg)

    def test_settings_validation_rejects_malformed_proxy(self) -> None:
        Settings(network_proxy="").validate()
        with self.assertRaises(ValueError):
            Settings(network_proxy="{bad json").validate()
        with self.assertRaises(ValueError):
            Settings(network_proxy=json.dumps({"type": 9, "host": "127.0.0.1", "port": 8080})).validate()
        with self.assertRaises(ValueError):
            Settings(network_proxy=json.dumps({"type": 3, "host": "127.0.0.1", "port": 70000})).validate()
        with self.assertRaises(ValueError):
            Settings(network_proxy=json.dumps({"type": 3, "host": "bad host", "port": 8080})).validate()

    def test_export_strips_password_and_import_preserves_local_proxy(self) -> None:
        local_proxy = serialize_network_proxy(
            NetworkProxyConfig(3, "127.0.0.1", 7890, "user1", "TopSecretProxyPwd!")
        )
        stripped = strip_network_proxy_secret(local_proxy)
        self.assertNotIn("TopSecretProxyPwd!", stripped)
        self.assertEqual(parse_network_proxy(stripped).password, "")
        self.assertEqual(parse_network_proxy(stripped).host, "127.0.0.1")

        s_export = Settings(
            network_proxy=local_proxy,
            pin_wheel_step=15,
        )
        profile_file = self.root / "exported-profile.json"
        export_settings(s_export, profile_file)
        file_text = profile_file.read_text(encoding="utf-8")
        self.assertNotIn("TopSecretProxyPwd!", file_text)

        # Simulate importing on another machine whose local proxy is NoProxy:
        # setFlagSystemLocal requires keeping current.network_proxy untouched.
        current_local = Settings(
            network_proxy=serialize_network_proxy(NetworkProxyConfig(proxy_type=2)),
            desktop_toolbar_mode=0,
        )
        imported = import_settings(profile_file, current_local)
        self.assertEqual(imported.pin_wheel_step, 15)
        self.assertEqual(imported.network_proxy, current_local.network_proxy)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        redacted = redact_translation_error("Auth failed for TopSecretProxyPwd! at proxy", s_export)
        self.assertNotIn("TopSecretProxyPwd!", redacted)
        self.assertIn("[已隐藏]", redacted)

    def test_apply_qt_application_proxy_modes(self) -> None:
        p_no = apply_qt_application_proxy(serialize_network_proxy(NetworkProxyConfig(proxy_type=2)))
        self.assertEqual(p_no.type(), QNetworkProxy.ProxyType.NoProxy)
        self.assertEqual(QNetworkProxy.applicationProxy().type(), QNetworkProxy.ProxyType.NoProxy)

        p_http = apply_qt_application_proxy(
            serialize_network_proxy(NetworkProxyConfig(3, "127.0.0.1", 8888, "u", "p"))
        )
        self.assertEqual(p_http.type(), QNetworkProxy.ProxyType.HttpProxy)
        app_proxy = QNetworkProxy.applicationProxy()
        self.assertEqual(app_proxy.type(), QNetworkProxy.ProxyType.HttpProxy)
        self.assertEqual(app_proxy.hostName(), "127.0.0.1")
        self.assertEqual(app_proxy.port(), 8888)
        self.assertEqual(app_proxy.user(), "u")
        self.assertEqual(app_proxy.password(), "p")

        p_socks = apply_qt_application_proxy(
            serialize_network_proxy(NetworkProxyConfig(1, "127.0.0.1", 10808, "", ""))
        )
        self.assertEqual(p_socks.type(), QNetworkProxy.ProxyType.Socks5Proxy)
        self.assertEqual(QNetworkProxy.applicationProxy().type(), QNetworkProxy.ProxyType.Socks5Proxy)

        p_sys = apply_qt_application_proxy("")
        self.assertEqual(p_sys.type(), QNetworkProxy.ProxyType.DefaultProxy)

    def test_http_proxy_and_loopback_bypass_for_local_ollama(self) -> None:
        ai_reply = json.dumps(
            {"choices": [{"message": {"content": json.dumps({"translations": ["你好"]})}}]}
        ).encode("utf-8")
        proxy_srv = _LoopbackHttpProxy(ai_reply)
        local_ollama_srv = _LoopbackHttpProxy(ai_reply)
        try:
            proxy_str = serialize_network_proxy(
                NetworkProxyConfig(3, "127.0.0.1", proxy_srv.port, "bob", "pw123")
            )
            from PySide6.QtGui import QImage

            img = QImage(32, 16, QImage.Format.Format_ARGB32)
            img.fill(0xFFFFFFFF)
            cached = OcrResult(lines=(OcrLine(text="Hello", rect=PixelRect(1, 1, 20, 10)),))

            # Remote AI endpoint goes through configured HTTP proxy
            s_remote = Settings(
                translate_provider="ai",
                ai_api_base_url="http://api.example.invalid/v1",
                ai_api_key="sk-test",
                ai_model="gpt-4o-mini",
                network_proxy=proxy_str,
            )
            outcome, _ = translate_screenshot(img, s_remote, cached_ocr=cached)
            self.assertEqual(outcome.blocks[0].translation, "你好")
            self.assertEqual(len(proxy_srv.requests), 1)
            self.assertIn(b"api.example.invalid", proxy_srv.requests[0])

            # Local loopback endpoint bypasses unreachable external proxy
            dead_proxy = serialize_network_proxy(NetworkProxyConfig(3, "127.0.0.1", 1, "", ""))
            req = urllib.request.Request(f"http://127.0.0.1:{local_ollama_srv.port}/v1/models")
            body = open_url_with_proxy(req, 3.0, dead_proxy, bypass_loopback=True)
            self.assertEqual(body, ai_reply)
            self.assertEqual(len(local_ollama_srv.requests), 1)
        finally:
            proxy_srv.close()
            local_ollama_srv.close()

    def test_socks5_proxy_auth_tunnel_and_verifier(self) -> None:
        payload = b'{"ok":true}'
        socks_srv = _LoopbackSocks5Server(
            expected_user="pixuser",
            expected_pass="pixpass",
            http_payload=payload,
        )
        try:
            good_cfg = NetworkProxyConfig(1, "127.0.0.1", socks_srv.port, "pixuser", "pixpass")
            elapsed = verify_network_proxy(good_cfg, timeout=3.0)
            self.assertGreaterEqual(elapsed, 0.0)

            req = urllib.request.Request("http://translate.example.invalid/api/test")
            raw = open_url_with_proxy(req, 3.0, good_cfg)
            self.assertEqual(raw, payload)
            self.assertEqual(socks_srv.connected_targets, [("translate.example.invalid", 80)])

            bad_cfg = replace(good_cfg, password="wrong")
            with self.assertRaises(PermissionError):
                verify_network_proxy(bad_cfg, timeout=3.0)
        finally:
            socks_srv.close()

    def test_settings_dialog_ui_visibility_and_async_verify(self) -> None:
        dlg = SettingsDialog(Settings())
        try:
            selector = dlg.network_proxy
            # Default is System Proxy (0): custom details hidden
            self.assertEqual(selector.mode_combo.currentData(), int(ProxyType.SYSTEM))
            self.assertTrue(selector.details_widget.isHidden())

            # Switch to No Proxy (2): still hidden, settings updated
            idx_no = selector.mode_combo.findData(int(ProxyType.NO_PROXY))
            selector.mode_combo.setCurrentIndex(idx_no)
            self.assertTrue(selector.details_widget.isHidden())
            self.assertEqual(parse_network_proxy(dlg._applied.network_proxy).proxy_type, int(ProxyType.NO_PROXY))

            # Switch to Socks5 (1): details become visible
            idx_socks = selector.mode_combo.findData(int(ProxyType.SOCKS5))
            selector.mode_combo.setCurrentIndex(idx_socks)
            self.assertFalse(selector.details_widget.isHidden())

            # Clicking verify with empty host/port shows red error immediately
            selector.start_verification()
            self.assertFalse(selector.feedback_label.isHidden())
            self.assertIn("1～65535", selector.feedback_label.text())

            # Inject offline probe_fn and verify valid endpoint
            probed: list[NetworkProxyConfig] = []
            selector._probe_fn = lambda cfg, _t: probed.append(cfg)
            selector.host_edit.setText("127.0.0.1")
            selector.port_edit.setText("1080")
            selector.host_edit.editingFinished.emit()
            selector.port_edit.editingFinished.emit()
            self.assertEqual(
                parse_network_proxy(dlg._applied.network_proxy),
                NetworkProxyConfig(1, "127.0.0.1", 1080, "", ""),
            )

            selector.start_verification()
            deadline = time.monotonic() + 3.0
            while not selector.verify_button.isEnabled() and time.monotonic() < deadline:
                QApplication.processEvents()
                time.sleep(0.02)
            QApplication.processEvents()
            self.assertTrue(selector.verify_button.isEnabled())
            self.assertEqual(len(probed), 1)
            self.assertIn("代理连接成功", selector.feedback_label.text())
        finally:
            dlg.close_for_shutdown()


if __name__ == "__main__":
    unittest.main()
