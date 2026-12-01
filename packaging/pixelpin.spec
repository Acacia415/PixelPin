# -*- mode: python ; coding: utf-8 -*-
"""PyInstaller onedir specification for PixelPin (Windows x64)."""
from pathlib import Path
import ssl as _stdlib_ssl
from PyInstaller.utils.hooks import collect_data_files, collect_dynamic_libs, copy_metadata

SPEC_DIR = Path(SPECPATH).resolve()
REPO_ROOT = SPEC_DIR.parent

datas = [
    (str(REPO_ROOT / "config" / "defaults.json"), "config"),
    (str(REPO_ROOT / "ui" / "icons"), "ui/icons"),
    (str(REPO_ROOT / "LICENSE"), "."),
    (str(REPO_ROOT / "THIRD_PARTY_NOTICES.md"), "."),
]
# Bundle any sibling .pem files referenced by stdlib ssl.py (e.g. rejected/custom CAs)
for _ssl_pem in Path(_stdlib_ssl.__file__).resolve().parent.glob("*.pem"):
    if _ssl_pem.is_file():
        datas.append((str(_ssl_pem), "."))
datas += collect_data_files("certifi")
datas += collect_data_files("rapidocr")
datas += copy_metadata("rapidocr")
datas += copy_metadata("onnxruntime")

binaries = []
binaries += collect_dynamic_libs("onnxruntime")

hiddenimports = [
    "PySide6.QtSvg",
    "PySide6.QtMultimedia",
    "PySide6.QtNetwork",
    "PySide6.QtPrintSupport",
    "core.detector_worker",
    "core.local_ocr_worker",
    "core.accessibility",
    "onnxruntime",
    "rapidocr",
    "dxcam",
    "uiautomation",
    "comtypes",
    "comtypes.stream",
]

excludes = [
    "PySide6.QtWebEngineCore",
    "PySide6.QtWebEngineWidgets",
    "PySide6.QtWebEngineQuick",
    "PySide6.QtWebChannel",
    "PySide6.QtQuick",
    "PySide6.QtQuickWidgets",
    "PySide6.QtQuick3D",
    "PySide6.QtQml",
    "PySide6.Qt3DCore",
    "PySide6.Qt3DRender",
    "PySide6.Qt3DInput",
    "PySide6.Qt3DLogic",
    "PySide6.Qt3DExtras",
    "PySide6.Qt3DAnimation",
    "PySide6.QtCharts",
    "PySide6.QtDataVisualization",
    "PySide6.QtGraphs",
    "PySide6.QtPdf",
    "PySide6.QtPdfWidgets",
    "PySide6.QtDesigner",
    "PySide6.QtHelp",
    "PySide6.QtTest",
    "PySide6.QtSql",
    "PySide6.QtBluetooth",
    "PySide6.QtNfc",
    "PySide6.QtPositioning",
    "PySide6.QtRemoteObjects",
    "PySide6.QtScxml",
    "PySide6.QtSensors",
    "PySide6.QtSerialBus",
    "PySide6.QtSerialPort",
    "PySide6.QtSpatialAudio",
    "PySide6.QtStateMachine",
    "PySide6.QtTextToSpeech",
    "PySide6.QtWebSockets",
    "tkinter",
]

a = Analysis(
    [str(REPO_ROOT / "main.py")],
    pathex=[str(REPO_ROOT)],
    binaries=binaries,
    datas=datas,
    hiddenimports=hiddenimports,
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[str(REPO_ROOT / "packaging" / "rthooks" / "pyi_rth_ssl_certs.py")],
    excludes=excludes,
    noarchive=False,
    optimize=0,
)

pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    [],
    exclude_binaries=True,
    name="PixelPin",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=False,
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    icon=str(REPO_ROOT / "ui" / "icons" / "pixelpin.ico"),
)

coll = COLLECT(
    exe,
    a.binaries,
    a.datas,
    strip=False,
    upx=False,
    upx_exclude=[],
    name="PixelPin",
)
