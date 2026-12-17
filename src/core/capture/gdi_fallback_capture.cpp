#include "capture_internal.hpp"

#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>

namespace swooframe::core::capture {

#ifdef _WIN32
namespace {

ImageBuffer captureGdiPixels(const PixelRect& bounds, DWORD flags) {
    if (!bounds.isValid()) return {};
    const PhysicalDpiContext dpiContext;
    const HDC desktop = GetDC(nullptr);
    if (!desktop) return {};
    const HDC memory = CreateCompatibleDC(desktop);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = bounds.width;
    info.bmiHeader.biHeight = -bounds.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HBITMAP bitmap = memory ? CreateDIBSection(desktop, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    const auto previous = bitmap ? SelectObject(memory, bitmap) : nullptr;
    ImageBuffer result;
    if (previous && BitBlt(memory, 0, 0, bounds.width, bounds.height, desktop,
                           bounds.x, bounds.y, flags)) {
        GdiFlush();
        result = ImageBuffer::fromRaw(static_cast<const uint8_t*>(bits), bounds.width, bounds.height);
        for (int y = 0; y < result.height(); ++y) {
            auto* row = result.rowPtr(y);
            for (int x = 0; x < result.width(); ++x, row += 4) {
                std::swap(row[0], row[2]);
                row[3] = 255;
            }
        }
    }
    if (previous) SelectObject(memory, previous);
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, desktop);
    return result;
}

}  // namespace

ImageBuffer captureGdiRegion(const PixelRect& bounds) { return captureGdiPixels(bounds, SRCCOPY); }
#endif

ImageBuffer captureGdi(const Display& display) {
#ifdef _WIN32
    return captureGdiPixels(display.geometry.physical, SRCCOPY | CAPTUREBLT);
#else
    if (!display.geometry.physical.isValid()) return {};
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return {};
    for (const auto* screen : QGuiApplication::screens()) {
        if (screen->name().toStdString() != display.geometry.name) continue;
        const auto image = screen->grabWindow(0).toImage().convertToFormat(QImage::Format_RGBA8888);
        return ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    }
    return {};
#endif
}

}  // namespace swooframe::core::capture
