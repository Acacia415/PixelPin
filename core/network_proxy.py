"""System network proxy serialization, Qt global proxy, and stdlib HTTP/SOCKS5 client."""
from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum
import http.client
import ipaddress
import json
import logging
import socket
import ssl
import struct
import time
from typing import Callable
import urllib.parse
import urllib.request

from PySide6.QtCore import QObject, QThread, Signal, Slot
from PySide6.QtNetwork import QNetworkProxy, QNetworkProxyFactory

from utils.ssl_compat import ensure_ssl_runtime_ready, shared_ssl_context

ensure_ssl_runtime_ready()

log = logging.getLogger(__name__)


class ProxyType(IntEnum):
    """Exact QNetworkProxy::ProxyType values registered in PixPin 0x140048dc0."""

    SYSTEM = 0
    SOCKS5 = 1
    NO_PROXY = 2
    HTTP = 3


VALID_PROXY_TYPES: tuple[int, ...] = (
    int(ProxyType.SYSTEM),
    int(ProxyType.SOCKS5),
    int(ProxyType.NO_PROXY),
    int(ProxyType.HTTP),
)

# Exact dropdown order in ConfWidgetNetworkProxy (0x140048dc0): 0 -> 2 -> 1 -> 3
PROXY_TYPE_CHOICES: tuple[tuple[str, int], ...] = (
    ("使用系统代理", int(ProxyType.SYSTEM)),
    ("不使用代理", int(ProxyType.NO_PROXY)),
    ("Socks5", int(ProxyType.SOCKS5)),
    ("HTTP", int(ProxyType.HTTP)),
)


@dataclass(frozen=True)
class NetworkProxyConfig:
    proxy_type: int = int(ProxyType.SYSTEM)
    host: str = ""
    port: int = 0
    username: str = ""
    password: str = ""

    @property
    def uses_custom_endpoint(self) -> bool:
        """Matches (type & 0xfffffffd) != 0 in 0x1400484d0: True for Socks5(1) and HTTP(3)."""
        return (self.proxy_type & ~2) != 0

    @property
    def has_valid_endpoint(self) -> bool:
        return bool(self.host.strip()) and 1 <= self.port <= 65535


def parse_network_proxy(raw: str) -> NetworkProxyConfig:
    """Parse NetworkProxy JSON string (REA 0x1401f5be0); empty/invalid falls back to defaults."""
    if not isinstance(raw, str) or not raw.strip():
        return NetworkProxyConfig()
    try:
        obj = json.loads(raw)
    except ValueError:
        return NetworkProxyConfig()
    if not isinstance(obj, dict) or not obj:
        return NetworkProxyConfig()
    raw_type = obj.get("type", 0)
    proxy_type = raw_type if type(raw_type) is int and raw_type in VALID_PROXY_TYPES else 0
    raw_host = obj.get("host", "")
    host = raw_host.strip() if isinstance(raw_host, str) else ""
    raw_port = obj.get("port", 0)
    port = raw_port if type(raw_port) is int and 0 <= raw_port <= 65535 else 0
    raw_user = obj.get("username", "")
    username = raw_user if isinstance(raw_user, str) else ""
    raw_pass = obj.get("password", "")
    password = raw_pass if isinstance(raw_pass, str) else ""
    return NetworkProxyConfig(
        proxy_type=proxy_type,
        host=host,
        port=port,
        username=username,
        password=password,
    )


def validate_network_proxy(raw: str) -> NetworkProxyConfig:
    """Strict validation used by Settings.validate()."""
    if not isinstance(raw, str):
        raise ValueError("网络代理配置必须为字符串")
    if not raw.strip():
        return NetworkProxyConfig()
    try:
        obj = json.loads(raw)
    except ValueError as exc:
        raise ValueError("网络代理配置 JSON 格式无效") from exc
    if not isinstance(obj, dict):
        raise ValueError("网络代理配置必须为 JSON 对象")
    if not obj:
        return NetworkProxyConfig()
    proxy_type = obj.get("type", 0)
    if type(proxy_type) is not int or proxy_type not in VALID_PROXY_TYPES:
        raise ValueError("未知网络代理类型")
    host = obj.get("host", "")
    if not isinstance(host, str) or len(host) > 255 or any(ord(ch) <= 32 for ch in host.strip()):
        raise ValueError("代理服务器地址无效")
    port = obj.get("port", 0)
    if type(port) is not int or not 0 <= port <= 65535:
        raise ValueError("代理端口必须在 0～65535 之间")
    username = obj.get("username", "")
    password = obj.get("password", "")
    if not isinstance(username, str) or not isinstance(password, str):
        raise ValueError("代理认证信息无效")
    if len(username) > 256 or len(password) > 512:
        raise ValueError("代理认证信息过长")
    if any(ord(ch) < 32 for ch in username) or any(ord(ch) < 32 for ch in password):
        raise ValueError("代理认证信息包含控制字符")
    return NetworkProxyConfig(
        proxy_type=proxy_type,
        host=host.strip(),
        port=port,
        username=username,
        password=password,
    )


def serialize_network_proxy(config: NetworkProxyConfig, *, include_password: bool = True) -> str:
    """Serialize NetworkProxyConfig; returns empty string when equal to pristine default."""
    cleaned = NetworkProxyConfig(
        proxy_type=int(config.proxy_type),
        host=(config.host or "").strip(),
        port=int(config.port),
        username=config.username or "",
        password=(config.password or "") if include_password else "",
    )
    if cleaned == NetworkProxyConfig():
        return ""
    payload = {
        "type": cleaned.proxy_type,
        "host": cleaned.host,
        "port": cleaned.port,
        "username": cleaned.username,
        "password": cleaned.password,
    }
    return json.dumps(payload, ensure_ascii=False, separators=(",", ":"))


def strip_network_proxy_secret(raw: str) -> str:
    """Remove proxy password before exporting settings to disk."""
    if not raw or not raw.strip():
        return ""
    cfg = validate_network_proxy(raw)
    return serialize_network_proxy(cfg, include_password=False)


def apply_qt_application_proxy(raw_or_config: str | NetworkProxyConfig) -> QNetworkProxy:
    """Apply proxy to Qt global network stack (REA 0x1401f5a40 ApplyConfigProxyToAppliction)."""
    cfg = (
        raw_or_config
        if isinstance(raw_or_config, NetworkProxyConfig)
        else parse_network_proxy(raw_or_config)
    )
    if cfg.proxy_type == ProxyType.SYSTEM:
        QNetworkProxyFactory.setUseSystemConfiguration(True)
        log.info("Applied system network proxy configuration")
        return QNetworkProxy(QNetworkProxy.ProxyType.DefaultProxy)

    QNetworkProxyFactory.setUseSystemConfiguration(False)
    if cfg.proxy_type == ProxyType.NO_PROXY:
        qt_proxy = QNetworkProxy(QNetworkProxy.ProxyType.NoProxy)
        QNetworkProxy.setApplicationProxy(qt_proxy)
        log.info("Applied NoProxy network configuration")
        return qt_proxy

    if not cfg.has_valid_endpoint:
        # Incomplete custom proxy while editing: keep direct/no-system override until host+port valid.
        qt_proxy = QNetworkProxy(QNetworkProxy.ProxyType.NoProxy)
        QNetworkProxy.setApplicationProxy(qt_proxy)
        return qt_proxy

    qt_type = (
        QNetworkProxy.ProxyType.Socks5Proxy
        if cfg.proxy_type == ProxyType.SOCKS5
        else QNetworkProxy.ProxyType.HttpProxy
    )
    qt_proxy = QNetworkProxy(qt_type, cfg.host, cfg.port, cfg.username, cfg.password)
    QNetworkProxy.setApplicationProxy(qt_proxy)
    log.info("Applied custom Qt network proxy type=%s host=%s port=%d", cfg.proxy_type, cfg.host, cfg.port)
    return qt_proxy


def is_loopback_url(url: str) -> bool:
    try:
        host = (urllib.parse.urlparse(url).hostname or "").strip("[]").lower()
    except Exception:
        return False
    return host in ("127.0.0.1", "localhost", "::1")


def _recv_exact(sock: socket.socket, count: int) -> bytes:
    buf = bytearray()
    while len(buf) < count:
        chunk = sock.recv(count - len(buf))
        if not chunk:
            raise ConnectionError("SOCKS5 代理连接意外关闭")
        buf.extend(chunk)
    return bytes(buf)


def socks5_handshake(
    sock: socket.socket,
    *,
    username: str = "",
    password: str = "",
    connect_target: tuple[str, int] | None = None,
) -> None:
    """Perform RFC 1928 / RFC 1929 SOCKS5 negotiation and optional CONNECT."""
    use_auth = bool(username or password)
    methods = bytes([0x00, 0x02]) if use_auth else bytes([0x00])
    sock.sendall(bytes([0x05, len(methods)]) + methods)
    ver, chosen = _recv_exact(sock, 2)
    if ver != 0x05:
        raise ConnectionError("目标端口不是有效的 SOCKS5 代理服务")
    if chosen == 0xFF:
        raise PermissionError("SOCKS5 代理拒绝了认证方式")
    if chosen == 0x02:
        user_bytes = username.encode("utf-8")
        pass_bytes = password.encode("utf-8")
        if len(user_bytes) > 255 or len(pass_bytes) > 255:
            raise ValueError("SOCKS5 用户名或密码超过 255 字节上限")
        auth_pkt = (
            bytes([0x01, len(user_bytes)])
            + user_bytes
            + bytes([len(pass_bytes)])
            + pass_bytes
        )
        sock.sendall(auth_pkt)
        auth_ver, status = _recv_exact(sock, 2)
        if auth_ver != 0x01 or status != 0x00:
            raise PermissionError("SOCKS5 代理用户名或密码认证失败")
    elif chosen != 0x00:
        raise ConnectionError(f"SOCKS5 代理返回了不支持的认证方法：{chosen}")

    if connect_target is None:
        return

    target_host, target_port = connect_target
    clean_host = target_host.strip("[]")
    try:
        ip_obj = ipaddress.ip_address(clean_host)
        if ip_obj.version == 4:
            addr_part = bytes([0x01]) + ip_obj.packed
        else:
            addr_part = bytes([0x04]) + ip_obj.packed
    except ValueError:
        host_bytes = clean_host.encode("idna")
        if len(host_bytes) > 255:
            raise ValueError("目标主机名过长")
        addr_part = bytes([0x03, len(host_bytes)]) + host_bytes

    req = bytes([0x05, 0x01, 0x00]) + addr_part + struct.pack("!H", int(target_port))
    sock.sendall(req)
    rep_ver, rep_code, _rsv, atyp = _recv_exact(sock, 4)
    if rep_ver != 0x05 or rep_code != 0x00:
        raise ConnectionError(f"SOCKS5 代理连接目标失败（状态码 {rep_code}）")
    if atyp == 0x01:
        _recv_exact(sock, 4 + 2)
    elif atyp == 0x04:
        _recv_exact(sock, 16 + 2)
    elif atyp == 0x03:
        domain_len = _recv_exact(sock, 1)[0]
        _recv_exact(sock, domain_len + 2)
    else:
        raise ConnectionError("SOCKS5 代理返回了未知地址类型")


class _Socks5HTTPConnection(http.client.HTTPConnection):
    def __init__(self, proxy_cfg: NetworkProxyConfig, host: str, port: int | None = None, timeout: float = 12.0):
        super().__init__(host, port=port, timeout=timeout)
        self._proxy_cfg = proxy_cfg

    def connect(self) -> None:
        raw_timeout = None if self.timeout is socket._GLOBAL_DEFAULT_TIMEOUT else self.timeout
        sock = socket.create_connection((self._proxy_cfg.host, self._proxy_cfg.port), timeout=raw_timeout)
        try:
            if raw_timeout is not None:
                sock.settimeout(raw_timeout)
            socks5_handshake(
                sock,
                username=self._proxy_cfg.username,
                password=self._proxy_cfg.password,
                connect_target=(self.host, self.port or 80),
            )
        except Exception:
            sock.close()
            raise
        self.sock = sock


class _Socks5HTTPSConnection(http.client.HTTPSConnection):
    def __init__(
        self,
        proxy_cfg: NetworkProxyConfig,
        host: str,
        port: int | None = None,
        timeout: float = 12.0,
        context: ssl.SSLContext | None = None,
    ):
        super().__init__(host, port=port, timeout=timeout, context=context)
        self._proxy_cfg = proxy_cfg

    def connect(self) -> None:
        raw_timeout = None if self.timeout is socket._GLOBAL_DEFAULT_TIMEOUT else self.timeout
        sock = socket.create_connection((self._proxy_cfg.host, self._proxy_cfg.port), timeout=raw_timeout)
        try:
            if raw_timeout is not None:
                sock.settimeout(raw_timeout)
            socks5_handshake(
                sock,
                username=self._proxy_cfg.username,
                password=self._proxy_cfg.password,
                connect_target=(self.host, self.port or 443),
            )
            ssl_ctx = (
                self._context
                if hasattr(self, "_context") and self._context
                else shared_ssl_context(for_urllib3=False)
            )
            self.sock = ssl_ctx.wrap_socket(sock, server_hostname=self.host)
        except Exception:
            sock.close()
            raise


class _Socks5HTTPHandler(urllib.request.HTTPHandler):
    def __init__(self, proxy_cfg: NetworkProxyConfig):
        super().__init__()
        self._proxy_cfg = proxy_cfg

    def http_open(self, req: urllib.request.Request):
        return self.do_open(
            lambda host, **kw: _Socks5HTTPConnection(self._proxy_cfg, host, **kw),
            req,
        )


class _Socks5HTTPSHandler(urllib.request.HTTPSHandler):
    def __init__(self, proxy_cfg: NetworkProxyConfig):
        super().__init__()
        self._proxy_cfg = proxy_cfg
        self._ssl_ctx = shared_ssl_context(for_urllib3=False)

    def https_open(self, req: urllib.request.Request):
        return self.do_open(
            lambda host, **kw: _Socks5HTTPSConnection(self._proxy_cfg, host, context=self._ssl_ctx, **kw),
            req,
        )


def _build_http_proxy_url(cfg: NetworkProxyConfig) -> str:
    host_str = f"[{cfg.host}]" if ":" in cfg.host and not cfg.host.startswith("[") else cfg.host
    if cfg.username or cfg.password:
        user = urllib.parse.quote(cfg.username, safe="")
        pwd = urllib.parse.quote(cfg.password, safe="")
        return f"http://{user}:{pwd}@{host_str}:{cfg.port}"
    return f"http://{host_str}:{cfg.port}"


def open_url_with_proxy(
    request: urllib.request.Request,
    timeout: float,
    raw_or_config: str | NetworkProxyConfig = "",
    *,
    bypass_loopback: bool = True,
) -> bytes:
    """Execute urllib Request honoring PixPin's 4-mode NetworkProxy configuration."""
    cfg = (
        raw_or_config
        if isinstance(raw_or_config, NetworkProxyConfig)
        else parse_network_proxy(raw_or_config)
    )
    extra_handlers = (
        (urllib.request.HTTPSHandler(context=shared_ssl_context(for_urllib3=False)),)
        if request.full_url.lower().startswith("https:")
        else ()
    )
    if bypass_loopback and is_loopback_url(request.full_url):
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), *extra_handlers)
        with opener.open(request, timeout=timeout) as resp:
            return resp.read()

    if cfg.proxy_type == ProxyType.SYSTEM:
        opener = urllib.request.build_opener(urllib.request.ProxyHandler(), *extra_handlers)
    elif cfg.proxy_type == ProxyType.NO_PROXY:
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), *extra_handlers)
    elif cfg.proxy_type == ProxyType.HTTP:
        if not cfg.has_valid_endpoint:
            raise ValueError("HTTP 代理未配置有效的服务器地址与端口（1～65535）")
        proxy_url = _build_http_proxy_url(cfg)
        opener = urllib.request.build_opener(
            urllib.request.ProxyHandler({"http": proxy_url, "https": proxy_url}),
            *extra_handlers,
        )
    elif cfg.proxy_type == ProxyType.SOCKS5:
        if not cfg.has_valid_endpoint:
            raise ValueError("Socks5 代理未配置有效的服务器地址与端口（1～65535）")
        opener = urllib.request.build_opener(
            urllib.request.ProxyHandler({}),
            _Socks5HTTPHandler(cfg),
            _Socks5HTTPSHandler(cfg),
        )
    else:
        raise ValueError("未知网络代理模式")

    with opener.open(request, timeout=timeout) as resp:
        return resp.read()


def make_proxy_http_open(
    raw_or_config: str | NetworkProxyConfig,
    *,
    bypass_loopback: bool = True,
) -> Callable[[urllib.request.Request, float], bytes]:
    """Return an http_open(request, timeout) callable bound to the configured proxy."""
    cfg = (
        raw_or_config
        if isinstance(raw_or_config, NetworkProxyConfig)
        else parse_network_proxy(raw_or_config)
    )

    def _open(request: urllib.request.Request, timeout: float) -> bytes:
        return open_url_with_proxy(request, timeout, cfg, bypass_loopback=bypass_loopback)

    return _open


def verify_network_proxy(
    raw_or_config: str | NetworkProxyConfig,
    *,
    timeout: float = 5.0,
    probe_fn: Callable[[NetworkProxyConfig, float], None] | None = None,
) -> float:
    """Verify proxy endpoint connectivity / SOCKS5 handshake (REA 0x1400490e0 NetworkProxyVerifier)."""
    cfg = (
        raw_or_config
        if isinstance(raw_or_config, NetworkProxyConfig)
        else validate_network_proxy(raw_or_config)
    )
    if not cfg.uses_custom_endpoint:
        raise ValueError("仅 Socks5 或 HTTP 自定义代理需要验证")
    if not cfg.has_valid_endpoint:
        raise ValueError("请先填写有效的代理服务器地址与端口（1～65535）")

    started = time.perf_counter()
    if probe_fn is not None:
        probe_fn(cfg, timeout)
    else:
        with socket.create_connection((cfg.host, cfg.port), timeout=timeout) as sock:
            sock.settimeout(timeout)
            if cfg.proxy_type == ProxyType.SOCKS5:
                socks5_handshake(sock, username=cfg.username, password=cfg.password)
    return round((time.perf_counter() - started) * 1000.0, 1)


class _ProxyVerifyWorker(QObject):
    verified = Signal(int, float)
    failed = Signal(int, str)

    def __init__(self, probe_fn: Callable[[NetworkProxyConfig, float], None] | None = None) -> None:
        super().__init__()
        self._probe_fn = probe_fn

    @Slot(int, object, float)
    def run_verify(self, request_id: int, config: object, timeout: float) -> None:
        if QThread.currentThread().isInterruptionRequested():
            return
        assert isinstance(config, NetworkProxyConfig)
        try:
            elapsed = verify_network_proxy(config, timeout=timeout, probe_fn=self._probe_fn)
            self.verified.emit(request_id, elapsed)
        except Exception as exc:
            msg = str(exc)
            if config.password:
                msg = msg.replace(config.password, "[已隐藏]")
            self.failed.emit(request_id, msg[:300])


class AsyncProxyVerifier(QObject):
    """Background QThread wrapper for ConfWidgetNetworkProxy's Verify button."""

    verified = Signal(int, float)
    failed = Signal(int, str)
    _dispatch = Signal(int, object, float)

    def __init__(
        self,
        parent: QObject | None = None,
        *,
        probe_fn: Callable[[NetworkProxyConfig, float], None] | None = None,
    ) -> None:
        super().__init__(parent)
        self._seq = 0
        self._accepting = True
        self._thread = QThread(self)
        self._worker = _ProxyVerifyWorker(probe_fn=probe_fn)
        self._worker.moveToThread(self._thread)
        self._dispatch.connect(self._worker.run_verify)
        self._worker.verified.connect(self.verified)
        self._worker.failed.connect(self.failed)
        self._thread.finished.connect(self._worker.deleteLater)
        self._thread.start()

    def verify(self, config: NetworkProxyConfig, *, timeout: float = 5.0) -> int:
        if not self._accepting:
            raise RuntimeError("代理验证器已关闭")
        self._seq += 1
        self._dispatch.emit(self._seq, config, float(timeout))
        return self._seq

    def shutdown(self, wait: bool = False) -> None:
        self._accepting = False
        if self._thread.isRunning():
            self._thread.requestInterruption()
            self._thread.quit()
            if wait:
                self._thread.wait(2000)
