# PixelPin Native (C++20 / Qt 6)

Native Windows screenshot, pin, vector annotation, offline OCR, translation, long-screenshot, screen recording, and AI recognition desktop utility written in **C++20 + Qt 6**.

## Goals
- **Lean & clean native implementation**: Minimal dependencies, zero redundant boilerplate, and naturally small installer size & low resident memory usage without artificial hard caps.
- **Responsive native concurrency**: Multi-threaded C++ workers with cancellation tokens for element detection, OCR, translation, stitching, and recording.
- **100% behavioral & configuration compatibility** with PixelPin `v1.0.x` (`settings.json` / `.pixconf`).

## Directory Structure
- `include/pixelpin/contracts/` — Pure C++20 service interfaces and POD data contracts.
- `include/pixelpin/fakes/` — Deterministic header-only fake/stub implementations for decoupled UI testing.
- `src/core/` — Headless native engines (DXGI capture, COM UIAutomation, ONNX OCR, OpenCV stitcher, FFmpeg recorder, SSE/image translator, OpenXML exporter, HKCU integration, atomic updater).
- `src/ui/` — Qt 6 interactive overlay, glass toolbars, vector canvas, desktop pins, floating ball, and settings dialog.
- `src/app/` — Application entry point, service registry, tray controller, and single-instance IPC.
- `packaging/` — NSIS Windows x64 installer and update rollback scripts.
- `tests/` — GoogleTest / QtTest headless regression suites (`core` and `ui`).
