# Third-party components in Swooframe 2.0

Swooframe's own code is distributed under the [MIT license](LICENSE). The following components retain their upstream notices and license terms.

| Component | Use | Source and notices |
| --- | --- | --- |
| Qt 6.12.0 | GUI, network, printing, SQLite, SVG and Windows plugins | [Qt Base](https://code.qt.io/cgit/qt/qtbase.git/tree/?h=v6.12.0), [Qt SVG](https://code.qt.io/cgit/qt/qtsvg.git/tree/?h=v6.12.0) |
| ONNX Runtime 1.32.0 | Offline OCR inference | [Microsoft ONNX Runtime](https://github.com/microsoft/onnxruntime/tree/v1.32.0), [license](https://github.com/microsoft/onnxruntime/blob/v1.32.0/LICENSE), [notices](https://github.com/microsoft/onnxruntime/blob/v1.32.0/ThirdPartyNotices.txt) |
| PP-OCRv6 and text orientation models | Text detection, recognition and orientation | [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR), [RapidOCR](https://github.com/RapidAI/RapidOCR) |
| quirc | QR code decoding | [Upstream revision](src/core/ocr/third_party/quirc/UPSTREAM), [license](src/core/ocr/third_party/quirc/LICENSE) |
| OpenCV 5.1.0, zlib, libtiff, libwebp | Image processing and codecs | [OpenCV](https://github.com/opencv/opencv), licenses in the installed `licenses` folder |
| libavif and libaom | AVIF support | [libavif](https://github.com/AOMediaCodec/libavif), [libaom](https://aomedia.googlesource.com/aom/), licenses and patent notice in the installed `licenses` folder |
| LLVM-MinGW | C++ runtime, unwinding, Windows threads | [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw), [LLVM](https://github.com/llvm/llvm-project/blob/main/LICENSE.TXT), [MinGW-w64](https://www.mingw-w64.org/) |

The Windows distribution dynamically loads the Qt libraries and plugins. Users may replace these libraries with compatible modified builds and debug those modifications. See the [GNU Lesser General Public License version 3](https://www.gnu.org/licenses/lgpl-3.0.html) and the [GNU General Public License version 3](https://www.gnu.org/licenses/gpl-3.0.html). The Qt source links above identify the corresponding module versions.

ONNX Runtime is copyright Microsoft Corporation and distributed under the [MIT license](https://github.com/microsoft/onnxruntime/blob/v1.32.0/LICENSE). The OCR models are distributed separately from this source tree with the Windows installer. See the upstream [PaddleOCR license](https://github.com/PaddlePaddle/PaddleOCR/blob/main/LICENSE) and [RapidOCR license](https://github.com/RapidAI/RapidOCR/blob/main/LICENSE).
