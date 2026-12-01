# Third-Party Open-Source Notices

PixelPin is an independent clean-room implementation licensed under the [MIT License](LICENSE).
Binary distributions and source installations rely on the following open-source software packages and models, which remain governed by their respective licenses:

| Component | License | Upstream / Source | Usage in PixelPin |
| --- | --- | --- | --- |
| **PySide6 / shiboken6 (Qt for Python)** | LGPL-3.0-only | https://www.qt.io/qt-for-python | Dynamically linked GUI toolkit, DPI windowing, painting, and multimedia |
| **NumPy** | BSD-3-Clause | https://github.com/numpy/numpy | Image array operations and pixel compositing |
| **Pillow (PIL Fork)** | MIT-CMU | https://github.com/python-pillow/Pillow | Image encoding/decoding (PNG, JPEG, WebP, GIF, TIFF, ICO) |
| **OpenCV (`opencv-python-headless`)** | Apache-2.0 | https://github.com/opencv/opencv-python | Scrollable long-screenshot stitching, inpainting fallback, and MP4 video encoding |
| **DXcam** | MIT | https://github.com/ra1nty/DXcam | Windows DXGI Desktop Duplication high-speed screen capture |
| **comtypes** | MIT | https://github.com/enthought/comtypes | Windows COM interfaces (IAccessible / UI Automation / Shell dialogs) |
| **uiautomation** | Apache-2.0 | https://github.com/yinkaisheng/Python-UIAutomation-for-Windows | Windows UI Automation element boundary inspection |
| **RapidOCR & PP-OCRv6 ONNX Models** | Apache-2.0 | https://github.com/RapidAI/RapidOCR | Offline local Chinese/English text detection, orientation, and recognition |
| **ONNX Runtime** | MIT | https://github.com/microsoft/onnxruntime | Local CPU inference runtime for bundled OCR models |
| **urllib3 / Requests** | MIT / Apache-2.0 | https://github.com/psf/requests | Optional user-configured translation / AI HTTP client |

## LGPL-3.0 Dynamic Linking Notice (PySide6 / Qt6)

In packaged Windows installer releases (`PixelPin-Setup-x64.exe`), Qt6 and PySide6 shared libraries (`*.dll` / `*.pyd`) are distributed unmodified in the `_internal/PySide6` directory alongside the executable rather than statically linked. Users may inspect or replace those LGPL shared libraries in accordance with the GNU Lesser General Public License v3.0.
