#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "swooframe/contracts/i_global_input.hpp"

namespace swooframe::fakes {

class FakeGlobalInputManager final : public contracts::IGlobalInputManager {
public:
    std::vector<contracts::GlobalActionId> registerHotkeys(
        std::span<const contracts::HotkeyBinding> bindings) override {
        bindings_.assign(bindings.begin(), bindings.end());
        return simulatedConflicts_;
    }

    void unregisterAllHotkeys() override { bindings_.clear(); }

    void setGlobalShortcutsEnabled(bool enabled) override { shortcutsEnabled_ = enabled; }
    void setFullscreenGameDnd(bool enabled) override { fullscreenDnd_ = enabled; }
    void setShortcutExclusionRules(std::span<const contracts::ShortcutExclusionRule> rules) override {
        exclusionRules_.assign(rules.begin(), rules.end());
    }

    void setWinDragBindings(
        std::span<const std::pair<contracts::GlobalActionId, uint64_t>> actionMasks,
        std::string_view ignoredProcessesCsv = {}) override {
        winDragMasks_.assign(actionMasks.begin(), actionMasks.end());
        ignoredProcesses_ = std::string(ignoredProcessesCsv);
    }

    void setHotkeyCallback(HotkeyCallback callback) override { hotkeyCb_ = std::move(callback); }
    void setGestureCallback(GestureCallback callback) override { gestureCb_ = std::move(callback); }

    // Test helpers to drive UI callbacks deterministically without Win32 hooks.
    void setSimulatedConflicts(std::vector<contracts::GlobalActionId> conflicts) {
        simulatedConflicts_ = std::move(conflicts);
    }

    void simulateHotkey(contracts::GlobalActionId action) const {
        if (shortcutsEnabled_ && hotkeyCb_) {
            hotkeyCb_(action);
        }
    }

    void simulateGesture(const contracts::MouseGestureEvent& ev) const {
        if (shortcutsEnabled_ && gestureCb_) {
            gestureCb_(ev);
        }
    }

    [[nodiscard]] const std::vector<contracts::HotkeyBinding>& registeredBindings() const noexcept {
        return bindings_;
    }
    [[nodiscard]] bool shortcutsEnabled() const noexcept { return shortcutsEnabled_; }
    [[nodiscard]] bool fullscreenGameDnd() const noexcept { return fullscreenDnd_; }
    [[nodiscard]] const std::vector<contracts::ShortcutExclusionRule>& shortcutExclusionRules() const noexcept {
        return exclusionRules_;
    }

private:
    std::vector<contracts::HotkeyBinding> bindings_;
    std::vector<contracts::GlobalActionId> simulatedConflicts_;
    std::vector<contracts::ShortcutExclusionRule> exclusionRules_;
    std::vector<std::pair<contracts::GlobalActionId, uint64_t>> winDragMasks_;
    std::string ignoredProcesses_;
    bool shortcutsEnabled_ = true;
    bool fullscreenDnd_ = false;
    HotkeyCallback hotkeyCb_;
    GestureCallback gestureCb_;
};

}  // namespace swooframe::fakes
