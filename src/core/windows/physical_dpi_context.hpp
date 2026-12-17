#pragma once

#ifdef _WIN32
#include <windows.h>

namespace swooframe::core {

class PhysicalDpiContext {
public:
    PhysicalDpiContext() : previous_(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {}
    ~PhysicalDpiContext() { if (previous_) SetThreadDpiAwarenessContext(previous_); }
    PhysicalDpiContext(const PhysicalDpiContext&) = delete;
    PhysicalDpiContext& operator=(const PhysicalDpiContext&) = delete;
private:
    DPI_AWARENESS_CONTEXT previous_;
};

}  // namespace swooframe::core
#endif
