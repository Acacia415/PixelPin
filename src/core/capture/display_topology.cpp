#include "capture_internal.hpp"

#include <QGuiApplication>
#include <QScreen>
#include <QThread>

#ifdef _WIN32
#include <dxgi1_6.h>
#include <shellscalingapi.h>
#include <wrl/client.h>

#include "../../common/windows_display_config.hpp"
#endif

namespace swooframe::core::capture {

bool applyScreenLayout(std::span<Display> displays, std::span<const DisplayGeometry> screens) {
    if (screens.empty() || screens.size() != displays.size()) return false;
    std::vector<Display*> matches;
    for (const auto& screen : screens) {
        if (!screen.logical.isValid() || !(screen.dpr > 0) || !std::isfinite(screen.dpr)) return false;
        Display* match = nullptr;
        const auto name = QString::fromStdString(screen.name);
        for (auto& display : displays) {
            if (name.compare(QString::fromStdString(display.geometry.name), Qt::CaseInsensitive) != 0) continue;
            if (match) return false;
            match = &display;
        }
        if (!match) {
            // Qt can expose an EDID name. On Windows the screen origin stays in physical pixels.
            const auto& rect = screen.logical;
            for (auto& display : displays) {
                const auto& native = display.geometry.physical;
                if (native.x != rect.x || native.y != rect.y ||
                    std::abs(native.width - rect.width * screen.dpr) > 2 ||
                    std::abs(native.height - rect.height * screen.dpr) > 2) continue;
                if (match) return false;
                match = &display;
            }
        }
        if (!match || std::find(matches.begin(), matches.end(), match) != matches.end()) return false;
        matches.push_back(match);
    }
    for (std::size_t i = 0; i < screens.size(); ++i) {
        matches[i]->geometry.logical = screens[i].logical;
        matches[i]->geometry.dpr = screens[i].dpr;
    }
    return true;
}

bool sameLayout(std::span<const Display> before, std::span<const Display> after) {
    if (before.size() != after.size()) return false;
    return std::all_of(before.begin(), before.end(), [&](const auto& initial) {
        return std::any_of(after.begin(), after.end(), [&](const auto& current) {
#ifdef _WIN32
            if (initial.monitor != current.monitor) return false;
#endif
            const auto& a = initial.geometry;
            const auto& b = current.geometry;
            return a.name == b.name && a.physical == b.physical && a.logical == b.logical &&
                   a.dpr == b.dpr && a.isPrimary == b.isPrimary;
        });
    });
}

#ifdef _WIN32
namespace {

BOOL CALLBACK appendMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM context) {
    auto& displays = *reinterpret_cast<std::vector<Display>*>(context);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return FALSE;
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
    for (const auto& path : activeDisplayPaths()) {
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

        const bool advanced = (advancedColorFlags(path.targetInfo) & 3) == 3;

        struct SdrWhiteLevel {
            DISPLAYCONFIG_DEVICE_INFO_HEADER header;
            ULONG level;
        } white{{static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(11), sizeof(SdrWhiteLevel),
                 path.targetInfo.adapterId, path.targetInfo.id}, 0};
        const bool gotWhite = advanced && DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS;
        it->setAdvancedColor(advanced, gotWhite ? white.level : 0);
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
            const bool pq = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
                            desc.ColorSpace == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020;
            it->setDxgiColor(pq, desc.MaxLuminance);
        }
    }
}

}  // namespace
#endif

std::vector<Display> displayLayout() {
    std::vector<Display> displays;
#ifdef _WIN32
    const PhysicalDpiContext dpiContext;
    if (!EnumDisplayMonitors(nullptr, nullptr, appendMonitor, reinterpret_cast<LPARAM>(&displays))) return {};
    if (QThread::isMainThread() && qobject_cast<QGuiApplication*>(QCoreApplication::instance()) &&
        QGuiApplication::platformName() == QStringLiteral("windows")) {
        std::vector<DisplayGeometry> screens;
        for (const auto* screen : QGuiApplication::screens()) {
            const auto rect = screen->geometry();
            screens.push_back({screen->name().toStdString(), {}, {},
                               {rect.x(), rect.y(), rect.width(), rect.height()}, screen->devicePixelRatio()});
        }
        if (!applyScreenLayout(displays, screens)) return {};
    }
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

std::vector<Display> displayTopology() {
    auto displays = displayLayout();
#ifdef _WIN32
    if (!displays.empty()) {
        readDisplayConfig(displays);
        readDxgiColor(displays);
    }
#endif
    return displays;
}

}  // namespace swooframe::core::capture
