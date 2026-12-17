#pragma once

#include <memory>
#include <span>

#include "swooframe/contracts/i_element_detector.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace swooframe::core::detector {

using namespace contracts;

struct Window {
    ElementHit hit;
    uint32_t processId = 0;
};

std::vector<Window> listWindows();
bool windowExists(const Window& window);
ElementHitStack makeHitStack(const ElementHit& window, std::span<const ElementHit> children, PixelPoint point);

class AutomationTree {
public:
    AutomationTree();
    ~AutomationTree();
    std::vector<ElementHit> probe(const Window& window, PixelPoint point, std::stop_token stop);

private:
    struct State;
    std::unique_ptr<State> state_;
};

#ifdef _WIN32
inline PixelRect toPixelRect(const RECT& rect) {
    const auto width = static_cast<int64_t>(rect.right) - rect.left;
    const auto height = static_cast<int64_t>(rect.bottom) - rect.top;
    if (width <= 0 || height <= 0 || width > INT32_MAX || height > INT32_MAX) return {};
    return {rect.left, rect.top, static_cast<int32_t>(width), static_cast<int32_t>(height)};
}

std::string utf8(const wchar_t* text, int length);
#endif

}  // namespace swooframe::core::detector
