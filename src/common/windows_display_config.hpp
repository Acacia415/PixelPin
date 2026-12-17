#pragma once

#ifdef _WIN32
#include <windows.h>

#include <vector>

namespace swooframe {

inline std::vector<DISPLAYCONFIG_PATH_INFO> activeDisplayPaths() {
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT32 pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS ||
            pathCount == 0) return {};
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        const auto result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                                               &modeCount, modes.data(), nullptr);
        if (result == ERROR_INSUFFICIENT_BUFFER) continue;
        if (result != ERROR_SUCCESS) return {};
        paths.resize(pathCount);
        return paths;
    }
    return {};
}

inline UINT32 advancedColorFlags(const DISPLAYCONFIG_PATH_TARGET_INFO& target) {
    struct AdvancedColorInfo {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        UINT32 flags, encoding, bitsPerChannel;
    } info{{static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(9), sizeof(AdvancedColorInfo),
            target.adapterId, target.id}, 0, 0, 0};
    return DisplayConfigGetDeviceInfo(&info.header) == ERROR_SUCCESS ? info.flags : 0;
}

}  // namespace swooframe
#endif
