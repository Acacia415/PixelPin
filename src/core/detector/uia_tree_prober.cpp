#include "detector_internal.hpp"

#ifdef _WIN32
#include <chrono>
#include <limits>

#include <oleauto.h>
#include <uiautomationclient.h>
#include <wrl/client.h>

#include "../windows/physical_dpi_context.hpp"
#endif

namespace swooframe::core::detector {

#ifdef _WIN32
namespace {

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Apartment {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

std::string cachedText(IUIAutomationElement& element,
                       HRESULT (STDMETHODCALLTYPE IUIAutomationElement::*get)(BSTR*)) {
    BSTR value = nullptr;
    const auto status = (element.*get)(&value);
    auto text = SUCCEEDED(status) && value ? utf8(value, static_cast<int>(SysStringLen(value))) : std::string{};
    SysFreeString(value);
    return text;
}

std::optional<ElementHit> cachedHit(IUIAutomationElement& element, PixelPoint point) {
    RECT rect{};
    BOOL offscreen = FALSE;
    if (FAILED(element.get_CachedBoundingRectangle(&rect)) ||
        (SUCCEEDED(element.get_CachedIsOffscreen(&offscreen)) && offscreen)) return {};
    const auto bounds = toPixelRect(rect);
    if (!bounds.contains(point)) return {};
    return ElementHit{bounds, cachedText(element, &IUIAutomationElement::get_CachedName),
                      cachedText(element, &IUIAutomationElement::get_CachedClassName),
                      cachedText(element, &IUIAutomationElement::get_CachedLocalizedControlType)};
}

HWND cachedWindow(IUIAutomationElement& element) {
    UIA_HWND hwnd = nullptr;
    return SUCCEEDED(element.get_CachedNativeWindowHandle(&hwnd)) ? static_cast<HWND>(hwnd) : nullptr;
}

}  // namespace
#endif

struct AutomationTree::State {
#ifdef _WIN32
    Apartment apartment;
    ComPtr<IUIAutomation> automation;
    ComPtr<IUIAutomationCacheRequest> cache;
    ComPtr<IUIAutomationTreeWalker> parents;
    ComPtr<IUIAutomationCondition> controls;

    State() {
        if (FAILED(apartment.result)) return;
        if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&automation)))) return;
        ComPtr<IUIAutomation2> timed;
        if (SUCCEEDED(automation.As(&timed))) {
            timed->put_ConnectionTimeout(150);
            timed->put_TransactionTimeout(150);
        }
        if (FAILED(automation->CreateCacheRequest(&cache)) ||
            FAILED(automation->get_RawViewWalker(&parents)) ||
            FAILED(automation->get_ControlViewCondition(&controls))) return;
        for (auto property : {UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId, UIA_NamePropertyId,
                              UIA_ClassNamePropertyId, UIA_LocalizedControlTypePropertyId,
                              UIA_NativeWindowHandlePropertyId}) {
            if (FAILED(cache->AddProperty(property))) {
                cache.Reset();
                return;
            }
        }
    }

    std::vector<ElementHit> fromDesktop(HWND root, PixelPoint point, Clock::time_point deadline, std::stop_token stop) {
        ComPtr<IUIAutomationElement> element;
        if (FAILED(automation->ElementFromPointBuildCache({point.x, point.y}, cache.Get(), &element))) return {};
        std::vector<ElementHit> hierarchy;
        bool belongsToRoot = false;
        for (int depth = 0; element && depth < 20 && !stop.stop_requested(); ++depth) {
            const auto native = cachedWindow(*element.Get());
            if (native) {
                if (native == root) return hierarchy;
                if (GetAncestor(native, GA_ROOT) == root) belongsToRoot = true;
                else break;
            }
            if (auto hit = cachedHit(*element.Get(), point)) hierarchy.push_back(std::move(*hit));
            if (Clock::now() >= deadline) break;
            ComPtr<IUIAutomationElement> parent;
            if (FAILED(parents->GetParentElementBuildCache(element.Get(), cache.Get(), &parent))) break;
            element = std::move(parent);
        }
        return belongsToRoot ? hierarchy : std::vector<ElementHit>{};
    }

    std::vector<ElementHit> insideWindow(HWND root, PixelPoint point, Clock::time_point deadline, std::stop_token stop) {
        // The capture overlay can hide the target from the desktop hit test.
        ComPtr<IUIAutomationElement> element;
        if (FAILED(automation->ElementFromHandle(root, &element))) return {};
        std::vector<ElementHit> hierarchy;
        for (int depth = 0; element && depth < 12 && !stop.stop_requested() && Clock::now() < deadline; ++depth) {
            ComPtr<IUIAutomationElementArray> children;
            if (FAILED(element->FindAllBuildCache(TreeScope_Children, controls.Get(), cache.Get(), &children)) || !children)
                break;
            int count = 0;
            if (FAILED(children->get_Length(&count))) break;
            std::optional<ElementHit> best;
            int64_t area = std::numeric_limits<int64_t>::max();
            ComPtr<IUIAutomationElement> next;
            for (int i = 0; i < std::min(count, 256) && Clock::now() < deadline && !stop.stop_requested(); ++i) {
                ComPtr<IUIAutomationElement> child;
                if (FAILED(children->GetElement(i, &child)) || !child) continue;
                auto hit = cachedHit(*child.Get(), point);
                if (!hit) continue;
                const auto hitArea = static_cast<int64_t>(hit->bounds.width) * hit->bounds.height;
                if (hitArea >= area) continue;
                area = hitArea;
                best = std::move(hit);
                next = std::move(child);
            }
            if (!best) break;
            hierarchy.push_back(std::move(*best));
            element = std::move(next);
        }
        std::reverse(hierarchy.begin(), hierarchy.end());
        return hierarchy;
    }
#endif
};

AutomationTree::AutomationTree() : state_(std::make_unique<State>()) {}
AutomationTree::~AutomationTree() = default;

std::vector<ElementHit> AutomationTree::probe(const Window& window, PixelPoint point, std::stop_token stop) {
#ifdef _WIN32
    if (!state_->cache || !state_->parents || !state_->controls || !windowExists(window) || stop.stop_requested()) return {};
    const auto root = reinterpret_cast<HWND>(static_cast<uintptr_t>(window.hit.nativeWindowId));
    if (IsHungAppWindow(root)) return {};
    const PhysicalDpiContext dpiContext;
    const auto deadline = Clock::now() + 120ms;
    std::vector<ElementHit> hierarchy;
    const auto covering = WindowFromPoint({point.x, point.y});
    if (covering && GetAncestor(covering, GA_ROOT) == root)
        hierarchy = state_->fromDesktop(root, point, deadline, stop);
    if (hierarchy.empty() && Clock::now() < deadline && !stop.stop_requested())
        hierarchy = state_->insideWindow(root, point, deadline, stop);
    return hierarchy;
#else
    return {};
#endif
}

}  // namespace swooframe::core::detector
