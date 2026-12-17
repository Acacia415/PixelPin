#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "swooframe/contracts/geometry.hpp"

namespace swooframe::contracts {

enum class GlobalActionId : uint8_t {
    Capture = 0,
    PinClipboard = 1,
    TranslateCapture = 2,
    DelayCapture = 3,
    OcrCapture = 4,
    LongShot = 5,
    RecordScreen = 6,
    QuickSaveCapture = 7,
    EditCapture = 8,
    SaveCapture = 9,
    CaptureCopy = 10,
    RestorePin = 11,
    SwitchPinGroup = 12,
    ClosePins = 13,
    TogglePins = 14,
    ToggleOthers = 15,
    PinFile = 16,
    TogglePenetration = 17,
    ToggleShortcuts = 18
};

struct HotkeyBinding {
    GlobalActionId action = GlobalActionId::Capture;
    std::string chord;
    bool enabled = true;
    bool operator==(const HotkeyBinding&) const = default;
};

struct ShortcutExclusionRule {
    std::string process;
    std::vector<GlobalActionId> keepActions;
    bool operator==(const ShortcutExclusionRule&) const = default;
};

enum class MouseGesturePhase : uint8_t {
    Started = 0,
    Dragging = 1,
    Completed = 2,
    Cancelled = 3
};

struct MouseGestureEvent {
    GlobalActionId action = GlobalActionId::Capture;
    MouseGesturePhase phase = MouseGesturePhase::Started;
    PixelPoint startPoint;
    PixelPoint currentPoint;
    uint64_t chordMask = 0;
    bool suppressStartMenu = true;
};

class IGlobalInputManager {
public:
    using HotkeyCallback = std::function<void(GlobalActionId)>;
    using GestureCallback = std::function<void(const MouseGestureEvent&)>;

    virtual ~IGlobalInputManager() = default;

    // Registers hotkeys and returns any actions that failed due to OS conflicts.
    virtual std::vector<GlobalActionId> registerHotkeys(std::span<const HotkeyBinding> bindings) = 0;
    virtual void unregisterAllHotkeys() = 0;

    virtual void setGlobalShortcutsEnabled(bool enabled) = 0;
    virtual void setFullscreenGameDnd(bool enabled) = 0;
    virtual void setShortcutExclusionRules(std::span<const ShortcutExclusionRule> rules) = 0;

    virtual void setWinDragBindings(
        std::span<const std::pair<GlobalActionId, uint64_t>> actionMasks,
        std::string_view ignoredProcessesCsv = {}) = 0;

    virtual void setHotkeyCallback(HotkeyCallback callback) = 0;
    virtual void setGestureCallback(GestureCallback callback) = 0;
};

}  // namespace swooframe::contracts
