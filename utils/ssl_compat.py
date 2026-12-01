"""Cross-machine & PyInstaller-frozen TLS/SSL certificate runtime compatibility."""
from __future__ import annotations

from functools import lru_cache
import _ssl
import os
from pathlib import Path
import ssl
import warnings

from utils.storage_policy import bundle_root, is_frozen_app

_RUNTIME_READY = False


def sanitize_ssl_environment() -> None:
    """Clear broken OpenSSL file/directory env vars that would raise FileNotFoundError."""
    cert_file = os.environ.get("SSL_CERT_FILE")
    if cert_file is not None and (not cert_file.strip() or not os.path.isfile(os.path.expandvars(cert_file))):
        os.environ.pop("SSL_CERT_FILE", None)

    cert_dir = os.environ.get("SSL_CERT_DIR")
    if cert_dir is not None and (not cert_dir.strip() or not os.path.isdir(os.path.expandvars(cert_dir))):
        os.environ.pop("SSL_CERT_DIR", None)

    keylog_file = os.environ.get("SSLKEYLOGFILE")
    if keylog_file is not None:
        expanded = os.path.expandvars(keylog_file.strip())
        parent = os.path.dirname(expanded) if expanded else ""
        if not expanded or (parent and not os.path.isdir(parent)):
            os.environ.pop("SSLKEYLOGFILE", None)


def _install_safe_sslcontext_new() -> None:
    """Fallback when a patched stdlib ssl.py looks for sibling .pem files missing in frozen zip."""
    bundled_pems: tuple[str, ...] = ()
    if is_frozen_app():
        root = bundle_root()
        bundled_pems = tuple(str(p) for p in sorted(root.glob("*.pem")) if p.is_file())

    def _safe_new(cls, protocol=None, *args, **kwargs):
        if protocol is None:
            warnings.warn(
                "ssl.SSLContext() without protocol argument is deprecated.",
                category=DeprecationWarning,
                stacklevel=2,
            )
            protocol = ssl.PROTOCOL_TLS
        ctx = _ssl._SSLContext.__new__(cls, protocol)
        for pem_path in bundled_pems:
            try:
                _ssl._SSLContext.load_verify_locations(ctx, cafile=pem_path)
            except OSError:
                pass
        return ctx

    ssl.SSLContext.__new__ = staticmethod(_safe_new)  # type: ignore[method-assign]


def ensure_ssl_runtime_ready() -> None:
    """Guarantee ssl.SSLContext(PROTOCOL_TLS_CLIENT) succeeds in both source and frozen builds."""
    global _RUNTIME_READY
    sanitize_ssl_environment()
    if _RUNTIME_READY:
        return
    try:
        ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    except FileNotFoundError:
        _install_safe_sslcontext_new()
        ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    _RUNTIME_READY = True


def resolve_certifi_cafile() -> str | None:
    """Return path to bundled/installed Mozilla CA bundle if present on disk."""
    try:
        import certifi
    except ImportError:
        return None
    cafile = certifi.where()
    if cafile and os.path.isfile(cafile):
        return cafile
    if is_frozen_app():
        fallback = Path(bundle_root()) / "certifi" / "cacert.pem"
        if fallback.is_file():
            return str(fallback)
    return None


def build_verified_ssl_context(*, for_urllib3: bool = False) -> ssl.SSLContext:
    """Create a verified TLS client SSLContext combining OS trust store and certifi roots."""
    ensure_ssl_runtime_ready()
    if for_urllib3:
        from urllib3.util.ssl_ import create_urllib3_context

        context = create_urllib3_context()
    else:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.verify_mode = ssl.CERT_REQUIRED
        context.check_hostname = True

    loaded_any = False
    if hasattr(context, "load_default_certs"):
        try:
            context.load_default_certs()
            loaded_any = True
        except (OSError, ssl.SSLError):
            pass

    cafile = resolve_certifi_cafile()
    if cafile:
        try:
            context.load_verify_locations(cafile=cafile)
            loaded_any = True
        except (OSError, ssl.SSLError):
            if not loaded_any:
                raise

    return context


@lru_cache(maxsize=2)
def shared_ssl_context(*, for_urllib3: bool = False) -> ssl.SSLContext:
    """Cached verified SSLContext for connection pools and urllib openers."""
    return build_verified_ssl_context(for_urllib3=for_urllib3)
