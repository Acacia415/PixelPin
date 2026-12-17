#include "ui/pin/pin_native_window_source.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include <QApplication>

#include "ui/pin/pin_window.hpp"

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace swooframe::ui {

#ifdef _WIN32
namespace {

using contracts::PixelRect;

PixelRect pixelRect(const RECT& r) { return {r.left, r.top, r.right - r.left, r.bottom - r.top}; }

QPoint offscreenEdge(const PixelRect& window, const PixelRect& monitor, const PixelRect& desktop) {
    if (monitor.right() == desktop.right()) return {monitor.right() - 1, monitor.y};
    if (monitor.x == desktop.x) return {monitor.x - window.width + 1, monitor.y};
    if (monitor.bottom() == desktop.bottom()) return {monitor.x, monitor.bottom() - 1};
    if (monitor.y == desktop.y) return {monitor.x, monitor.y - window.height + 1};
    return {desktop.right() - 1, desktop.y};
}

QString windowTitle(HWND window) {
    const int length = std::clamp(GetWindowTextLengthW(window), 0, 4096);
    if (length == 0) return {};
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    const int read = GetWindowTextW(window, text.data(), int(text.size()));
    return QString::fromWCharArray(text.data(), read);
}

struct SourcePlacement {
    WINDOWPLACEMENT placement{};
    PixelRect rect;
    LONG_PTR style = 0, extendedStyle = 0;
};

}  // namespace

struct PinNativeWindowSource::Native {
    HWND window = nullptr, destination = nullptr;
    HTHUMBNAIL thumbnail = nullptr;
    DWORD process = 0, thread = 0;
    PixelRect selected, roi;
    QString title;
    std::optional<SourcePlacement> parked;

    [[nodiscard]] bool matchesSource() const {
        DWORD currentProcess = 0;
        return window && IsWindow(window) && GetWindowThreadProcessId(window, &currentProcess) == thread &&
               currentProcess == process;
    }

    void unbind() {
        if (thumbnail) DwmUnregisterThumbnail(thumbnail);
        thumbnail = nullptr;
        destination = nullptr;
    }
};

PinNativeWindowSource::PinNativeWindowSource(std::unique_ptr<Native> native) : native_(std::move(native)) {}
PinNativeWindowSource::~PinNativeWindowSource() { stop(); }

std::unique_ptr<PinNativeWindowSource> PinNativeWindowSource::detect(const PixelRect& selection) {
    if (!selection.isValid() || QApplication::platformName() != QStringLiteral("windows")) return {};
    const POINT center{selection.x + selection.width / 2, selection.y + selection.height / 2};
    const HWND child = WindowFromPoint(center);
    const HWND window = child ? GetAncestor(child, GA_ROOT) : nullptr;
    if (!window || !IsWindow(window)) return {};
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (qobject_cast<PinWindow*>(widget) && reinterpret_cast<HWND>(widget->internalWinId()) == window) return {};
    }

    RECT real{};
    if (!GetWindowRect(window, &real)) return {};
    const PixelRect full = pixelRect(real);
    RECT extended{};
    const auto attribute = DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &extended, sizeof(extended));
    const PixelRect visible = SUCCEEDED(attribute) && pixelRect(extended).isValid() ? pixelRect(extended) : full;
    const auto clipped = selection.intersection(visible);
    if (!full.isValid() || !clipped) return {};
    auto native = std::make_unique<Native>();
    native->window = window;
    native->thread = GetWindowThreadProcessId(window, &native->process);
    native->selected = *clipped;
    native->roi = {clipped->x - full.x, clipped->y - full.y, clipped->width, clipped->height};
    native->title = windowTitle(window);
    return std::unique_ptr<PinNativeWindowSource>(new PinNativeWindowSource(std::move(native)));
}

contracts::PixelRect PinNativeWindowSource::screenSelection() const noexcept { return native_->selected; }
QString PinNativeWindowSource::title() const { return native_->title; }

PinSourceState PinNativeWindowSource::state() const noexcept {
    if (!native_->matchesSource()) return PinSourceState::Closed;
    return IsIconic(native_->window) ? PinSourceState::Minimized : PinSourceState::Active;
}

bool PinNativeWindowSource::synchronize(quintptr destination, const QRect& pixels, bool visible) {
    if (!native_->matchesSource()) {
        native_->unbind();
        native_->parked.reset();
        return false;
    }
    const HWND target = reinterpret_cast<HWND>(destination);
    if (!target || target == native_->window || !pixels.isValid()) return false;
    if (target != native_->destination || !native_->thumbnail) {
        native_->unbind();
        if (FAILED(DwmRegisterThumbnail(target, native_->window, &native_->thumbnail)) || !native_->thumbnail) return false;
        native_->destination = target;
    }
    const auto source = native_->roi;
    DWM_THUMBNAIL_PROPERTIES properties{};
    properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY |
                         DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    properties.rcSource = {source.x, source.y, source.right(), source.bottom()};
    properties.rcDestination = {pixels.x(), pixels.y(), pixels.x() + pixels.width(), pixels.y() + pixels.height()};
    properties.opacity = 255;
    properties.fVisible = visible && !IsIconic(native_->window);
    properties.fSourceClientAreaOnly = FALSE;
    if (SUCCEEDED(DwmUpdateThumbnailProperties(native_->thumbnail, &properties))) return true;
    native_->unbind();
    return false;
}

bool PinNativeWindowSource::hideOriginal() {
    if (native_->parked || state() != PinSourceState::Active) return false;
    const HWND window = native_->window;
    SourcePlacement saved;
    saved.placement.length = sizeof(WINDOWPLACEMENT);
    RECT bounds{};
    if (!GetWindowRect(window, &bounds) || !GetWindowPlacement(window, &saved.placement)) return false;
    saved.rect = pixelRect(bounds);
    saved.style = GetWindowLongPtrW(window, GWL_STYLE);
    saved.extendedStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    native_->parked = saved;
    if (saved.style & WS_MAXIMIZE) SetWindowLongPtrW(window, GWL_STYLE, saved.style & ~LONG_PTR(WS_MAXIMIZE));
    SetWindowLongPtrW(window, GWL_EXSTYLE, (saved.extendedStyle | WS_EX_TOOLWINDOW) & ~LONG_PTR(WS_EX_APPWINDOW));
    const PixelRect desktop{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                            GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    MONITORINFO info{};
    info.cbSize = sizeof(MONITORINFO);
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    const PixelRect monitorBounds = monitor && GetMonitorInfoW(monitor, &info) ? pixelRect(info.rcMonitor) : desktop;
    const QPoint location = offscreenEdge(saved.rect, monitorBounds, desktop);
    if (SetWindowPos(window, HWND_BOTTOM, location.x(), location.y(), saved.rect.width, saved.rect.height,
                     SWP_NOACTIVATE | SWP_FRAMECHANGED)) return true;
    stop();
    return false;
}

void PinNativeWindowSource::stop() {
    if (!native_) return;
    native_->unbind();
    const auto saved = std::exchange(native_->parked, std::nullopt);
    if (!saved || !native_->matchesSource()) return;
    const HWND window = native_->window;
    SetWindowLongPtrW(window, GWL_STYLE, saved->style);
    SetWindowLongPtrW(window, GWL_EXSTYLE, saved->extendedStyle);
    const auto& rect = saved->rect;
    SetWindowPos(window, saved->extendedStyle & WS_EX_TOPMOST ? HWND_TOPMOST : HWND_NOTOPMOST,
                 rect.x, rect.y, rect.width, rect.height, SWP_NOACTIVATE | SWP_FRAMECHANGED);
    SetWindowPlacement(window, &saved->placement);
}

QImage PinNativeWindowSource::capture() const {
    if (state() != PinSourceState::Active || IsHungAppWindow(native_->window)) return {};
    RECT bounds{};
    if (!GetWindowRect(native_->window, &bounds)) return {};
    const PixelRect area = pixelRect(bounds);
    if (!area.isValid() || qint64(area.width) * area.height > 32'000'000) return {};
    const auto clipped = native_->roi.intersection({0, 0, area.width, area.height});
    if (!clipped) return {};
    const HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return {};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = area.width;
    info.bmiHeader.biHeight = -area.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        return {};
    }
    const auto old = SelectObject(dc, bitmap);
    if (!old || old == HGDI_ERROR) {
        DeleteObject(bitmap);
        DeleteDC(dc);
        return {};
    }
    constexpr UINT renderFullContent = 2;
    const bool rendered = PrintWindow(native_->window, dc, renderFullContent) || PrintWindow(native_->window, dc, 0);
    QImage cropped;
    if (rendered) {
        const QImage view(static_cast<const uchar*>(pixels), area.width, area.height, area.width * 4, QImage::Format_RGB32);
        cropped = view.copy(clipped->x, clipped->y, clipped->width, clipped->height);
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return cropped;
}

#else

struct PinNativeWindowSource::Native {};
PinNativeWindowSource::PinNativeWindowSource(std::unique_ptr<Native> native) : native_(std::move(native)) {}
PinNativeWindowSource::~PinNativeWindowSource() = default;
std::unique_ptr<PinNativeWindowSource> PinNativeWindowSource::detect(const contracts::PixelRect&) { return {}; }
contracts::PixelRect PinNativeWindowSource::screenSelection() const noexcept { return {}; }
QString PinNativeWindowSource::title() const { return {}; }
PinSourceState PinNativeWindowSource::state() const noexcept { return PinSourceState::Closed; }
bool PinNativeWindowSource::synchronize(quintptr, const QRect&, bool) { return false; }
bool PinNativeWindowSource::hideOriginal() { return false; }
void PinNativeWindowSource::stop() {}
QImage PinNativeWindowSource::capture() const { return {}; }

#endif

}  // namespace swooframe::ui
