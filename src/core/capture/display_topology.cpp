#include "capture_internal.hpp"

#include <QGuiApplication>
#include <QScreen>

#ifdef _WIN32
#include <dxgi1_6.h>
#include <shellscalingapi.h>
#include <wrl/client.h>
#endif

namespace pixelpin::core::capture {

#ifdef _WIN32
namespace {

BOOL CALLBACK appendMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM context) {
    auto& displays = *reinterpret_cast<std::vector<Display>*>(context);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    const auto& rect = info.rcMonitor;
    Display display;
    display.monitor = monitor;
    auto& geometry = display.geometry;
    geometry.name = QString::fromWCharArray(info.szDevice).toStdString();
    geometry.label = geometry.name;
    geometry.physical = {rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top};
    geometry.isPrimary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    UINT dpiX = 96, dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
        geometry.dpr = dpiX / 96.0;
    // Qt on Windows scales the display size around its physical origin.
    geometry.logical = {rect.left, rect.top,
                        qRound(geometry.physical.width / geometry.dpr),
                        qRound(geometry.physical.height / geometry.dpr)};
    displays.push_back(std::move(display));
    return TRUE;
}

void readDisplayConfig(std::vector<Display>& displays) {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT32 pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return;
        paths.resize(pathCount);
        modes.resize(modeCount);
        const auto result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                                               &modeCount, modes.data(), nullptr);
        if (result == ERROR_INSUFFICIENT_BUFFER) {
            paths.clear();
            continue;
        }
        if (result != ERROR_SUCCESS) return;
        paths.resize(pathCount);
        break;
    }
    for (const auto& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source),
                         path.sourceInfo.adapterId, path.sourceInfo.id};
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) continue;
        const auto name = QString::fromWCharArray(source.viewGdiDeviceName).toStdString();
        auto it = std::find_if(displays.begin(), displays.end(), [&](const Display& item) {
            return item.geometry.name == name;
        });
        if (it == displays.end()) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target),
                         path.targetInfo.adapterId, path.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorFriendlyDeviceName[0])
            it->geometry.label = QString::fromWCharArray(target.monitorFriendlyDeviceName).toStdString();

        struct AdvancedColorInfo {
            DISPLAYCONFIG_DEVICE_INFO_HEADER header;
            UINT32 flags, encoding, bitsPerChannel;
        } color{{static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(9), sizeof(AdvancedColorInfo),
                 path.targetInfo.adapterId, path.targetInfo.id}, 0, 0, 0};
        if (DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS) it->wideColor = (color.flags & 3) == 3;

        struct SdrWhiteLevel {
            DISPLAYCONFIG_DEVICE_INFO_HEADER header;
            ULONG level;
        } white{{static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(11), sizeof(SdrWhiteLevel),
                 path.targetInfo.adapterId, path.targetInfo.id}, 0};
        if (it->wideColor && DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS && white.level > 0)
            it->geometry.sdrWhiteLevelNits = 0.08f * white.level;
    }
}

void readDxgiColor(std::vector<Display>& displays) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf())); ++i) {
        ComPtr<IDXGIOutput> output;
        for (UINT j = 0; SUCCEEDED(adapter->EnumOutputs(j, output.ReleaseAndGetAddressOf())); ++j) {
            ComPtr<IDXGIOutput6> output6;
            DXGI_OUTPUT_DESC1 desc{};
            if (FAILED(output.As(&output6)) || FAILED(output6->GetDesc1(&desc))) continue;
            auto it = std::find_if(displays.begin(), displays.end(), [&](const Display& item) {
                return item.monitor == desc.Monitor;
            });
            if (it == displays.end()) continue;
            it->geometry.isHdrActive = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
                                       desc.ColorSpace == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020;
            it->wideColor = it->wideColor || it->geometry.isHdrActive;
            it->peakNits = std::max(1000.0f, desc.MaxLuminance);
        }
    }
}

}  // namespace
#endif

std::vector<Display> displayTopology() {
    std::vector<Display> displays;
#ifdef _WIN32
    const PhysicalDpiContext dpiContext;
    EnumDisplayMonitors(nullptr, nullptr, appendMonitor, reinterpret_cast<LPARAM>(&displays));
    readDisplayConfig(displays);
    readDxgiColor(displays);
#else
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        for (const auto* screen : QGuiApplication::screens()) {
            const auto rect = screen->geometry();
            const double dpr = screen->devicePixelRatio();
            Display display;
            display.geometry = {screen->name().toStdString(), screen->manufacturer().toStdString(),
                {qRound(rect.x() * dpr), qRound(rect.y() * dpr), qRound(rect.width() * dpr), qRound(rect.height() * dpr)},
                {rect.x(), rect.y(), rect.width(), rect.height()}, dpr, screen == QGuiApplication::primaryScreen()};
            displays.push_back(std::move(display));
        }
    }
#endif
    std::stable_partition(displays.begin(), displays.end(), [](const Display& display) { return display.geometry.isPrimary; });
    return displays;
}

}  // namespace pixelpin::core::capture
