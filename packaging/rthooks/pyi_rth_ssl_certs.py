"""PyInstaller runtime hook: ensure stdlib ssl.SSLContext works before user imports."""


def _pyi_ssl_bootstrap() -> None:
    import _ssl
    import os
    from pathlib import Path
    import ssl
    import sys
    import warnings

    for env_key, check_fn in (("SSL_CERT_FILE", os.path.isfile), ("SSL_CERT_DIR", os.path.isdir)):
        raw = os.environ.get(env_key)
        if raw is not None and (not raw.strip() or not check_fn(os.path.expandvars(raw))):
            os.environ.pop(env_key, None)

    keylog = os.environ.get("SSLKEYLOGFILE")
    if keylog is not None:
        expanded = os.path.expandvars(keylog.strip())
        parent = os.path.dirname(expanded) if expanded else ""
        if not expanded or (parent and not os.path.isdir(parent)):
            os.environ.pop("SSLKEYLOGFILE", None)

    try:
        ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    except FileNotFoundError:
        meipass = getattr(sys, "_MEIPASS", "")
        bundled_pems = (
            tuple(str(p) for p in sorted(Path(meipass).glob("*.pem")) if p.is_file())
            if meipass
            else ()
        )

        def _safe_sslcontext_new(cls, protocol=None, *args, **kwargs):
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

        ssl.SSLContext.__new__ = staticmethod(_safe_sslcontext_new)


_pyi_ssl_bootstrap()
del _pyi_ssl_bootstrap
