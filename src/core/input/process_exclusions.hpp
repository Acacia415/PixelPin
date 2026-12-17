#pragma once

#include <algorithm>
#include <map>
#include <set>
#include <span>
#include <vector>

#include <QString>

#include "swooframe/contracts/i_global_input.hpp"

namespace swooframe::core::input {

inline QString normalizeExclusionProcess(QString name) {
    name = name.trimmed();
    while (!name.isEmpty() && (name.front() == u'"' || name.front() == u'\'')) name.removeFirst();
    while (!name.isEmpty() && (name.back() == u'"' || name.back() == u'\'')) name.chop(1);
    name.replace(u'\\', u'/');
    name = name.section(u'/', -1).toCaseFolded();
    if (name.endsWith(QLatin1StringView(".exe"))) name.chop(4);
    return name;
}

struct ActiveProcessExclusion {
    bool excluded = false;
    std::set<contracts::GlobalActionId> keepActions;

    [[nodiscard]] bool allows(contracts::GlobalActionId action) const noexcept {
        return !excluded || keepActions.contains(action);
    }

    bool operator==(const ActiveProcessExclusion&) const = default;
};

class ProcessExclusionMatcher final {
public:
    void setRules(std::span<const contracts::ShortcutExclusionRule> rules) {
        rules_.clear();
        for (const auto& rule : rules) {
            const QString key = normalizeExclusionProcess(QString::fromStdString(rule.process));
            if (key.isEmpty()) continue;
            auto& kept = rules_[key];
            for (const auto action : rule.keepActions) kept.insert(action);
        }
    }

    [[nodiscard]] bool empty() const noexcept { return rules_.empty(); }

    [[nodiscard]] ActiveProcessExclusion evaluate(const QString& processNameOrPath) const {
        if (rules_.empty()) return {};
        const QString key = normalizeExclusionProcess(processNameOrPath);
        if (key.isEmpty()) return {};
        const auto it = rules_.find(key);
        if (it == rules_.end()) return {};
        return {true, it->second};
    }

private:
    std::map<QString, std::set<contracts::GlobalActionId>> rules_;
};

template <typename BindingT>
struct DifferentialHotkeyPlan {
    std::vector<int> unregisterIds;
    std::vector<BindingT> registerBindings;
};

template <typename BindingT>
[[nodiscard]] DifferentialHotkeyPlan<BindingT> planHotkeyRegistrations(
    const std::vector<BindingT>& desired,
    const std::map<int, BindingT>& current,
    bool enabled,
    bool gameMode,
    const ActiveProcessExclusion& exclusion) {
    const auto shouldHold = [&](const BindingT& b) {
        if (gameMode) return false;
        if (!enabled && b.action != contracts::GlobalActionId::ToggleShortcuts) return false;
        return exclusion.allows(b.action);
    };

    std::vector<BindingT> activeDesired;
    activeDesired.reserve(desired.size());
    for (const auto& b : desired) {
        if (shouldHold(b)) activeDesired.push_back(b);
    }

    DifferentialHotkeyPlan<BindingT> plan;
    for (const auto& [id, existing] : current) {
        const bool keep = std::any_of(activeDesired.begin(), activeDesired.end(), [&](const BindingT& b) {
            return b.action == existing.action && b.chord.modifiers == existing.chord.modifiers &&
                   b.chord.key == existing.chord.key;
        });
        if (!keep) plan.unregisterIds.push_back(id);
    }

    for (const auto& target : activeDesired) {
        const bool alreadyHeld = std::any_of(current.begin(), current.end(), [&](const auto& pair) {
            const auto& existing = pair.second;
            return existing.action == target.action && existing.chord.modifiers == target.chord.modifiers &&
                   existing.chord.key == target.chord.key;
        });
        if (!alreadyHeld) plan.registerBindings.push_back(target);
    }
    return plan;
}

}  // namespace swooframe::core::input
