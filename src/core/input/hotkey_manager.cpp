#include "hotkey_chord.hpp"
#include "process_exclusions.hpp"
#include "win_drag_hook.hpp"

#include <QCoreApplication>
#include <QObject>
#include <QThread>

#include <atomic>
#include <map>
#include <set>

#include "swooframe/contracts/core_factories.hpp"

#ifdef _WIN32
#include <shellapi.h>
#include <shlobj.h>
#endif

namespace swooframe::core {
namespace {

using namespace contracts;
using input::HotkeyChord;

struct Binding {
    GlobalActionId action;
    HotkeyChord chord;
};

#ifdef _WIN32
class NativeInput final : public QObject {
public:
    NativeInput(IGlobalInputManager::HotkeyCallback hotkey, IGlobalInputManager::GestureCallback gesture)
        : hotkey_(std::move(hotkey)), gesture_(std::move(gesture)) {}

    void open() {
        const auto module = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = module;
        wc.lpszClassName = L"Swooframe.Native.GlobalInput";
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        window_ = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                                  HWND_MESSAGE, nullptr, module, this);
        if (window_) hook_ = std::make_unique<input::WinDragHook>(gesture_);
    }

    void close() {
        unhookForegroundEvents();
        unregister();
        hook_.reset();
        if (window_) {
            DestroyWindow(window_);
            window_ = nullptr;
        }
    }

    std::vector<GlobalActionId> configure(std::vector<Binding> bindings) {
        bindings_ = std::move(bindings);
        return syncRegistrations();
    }

    void shortcutsEnabled(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (hook_) hook_->setEnabled(enabled_);
        (void)syncRegistrations();
    }

    void fullscreenDnd(bool enabled) {
        if (!window_) return;
        KillTimer(window_, gameTimer);
        if (enabled) SetTimer(window_, gameTimer, 8000, nullptr);
        setGameMode(enabled && fullscreenGame());
    }

    void setExclusionRules(std::span<const ShortcutExclusionRule> rules) {
        exclusions_.setRules(rules);
        lastForegroundPid_ = 0;
        lastForegroundProcess_.clear();
        updateForegroundHooks();
    }

    void gestures(input::WinDragHook::Bindings bindings, std::string_view ignored) {
        if (hook_) hook_->configure(std::move(bindings), ignored);
    }

private:
    static constexpr UINT_PTR gameTimer = 1;
    static thread_local NativeInput* currentNative_;

    static bool fullscreenGame() {
        QUERY_USER_NOTIFICATION_STATE state{};
        return SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN;
    }

    void setGameMode(bool active) {
        if (gameMode_ == active) return;
        gameMode_ = active;
        (void)syncRegistrations();
    }

    void unhookForegroundEvents() {
        if (foregroundHook_) {
            UnhookWinEvent(foregroundHook_);
            foregroundHook_ = nullptr;
        }
        if (minimizeEndHook_) {
            UnhookWinEvent(minimizeEndHook_);
            minimizeEndHook_ = nullptr;
        }
        if (currentNative_ == this) currentNative_ = nullptr;
    }

    void updateForegroundHooks() {
        if (!window_ || exclusions_.empty()) {
            unhookForegroundEvents();
            if (activeExclusion_.excluded) {
                activeExclusion_ = {};
                (void)syncRegistrations();
            }
            return;
        }
        currentNative_ = this;
        if (!foregroundHook_) {
            foregroundHook_ = SetWinEventHook(
                EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
        }
        if (!minimizeEndHook_) {
            minimizeEndHook_ = SetWinEventHook(
                EVENT_SYSTEM_MINIMIZEEND, EVENT_SYSTEM_MINIMIZEEND,
                nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
        }
        refreshForegroundExclusion(GetForegroundWindow());
    }

    QString queryForegroundProcess(HWND hwnd) {
        HWND target = hwnd ? hwnd : GetForegroundWindow();
        if (!target) return {};
        DWORD pid = 0;
        GetWindowThreadProcessId(target, &pid);
        if (!pid) {
            if (HWND owner = GetAncestor(target, GA_ROOTOWNER)) GetWindowThreadProcessId(owner, &pid);
        }
        if (!pid) return {};
        if (pid == lastForegroundPid_ && !lastForegroundProcess_.isEmpty()) return lastForegroundProcess_;
        const HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!proc) return {};
        wchar_t buf[1024]{};
        DWORD size = static_cast<DWORD>(std::size(buf));
        const bool ok = QueryFullProcessImageNameW(proc, 0, buf, &size);
        CloseHandle(proc);
        if (!ok || size == 0) return {};
        lastForegroundPid_ = pid;
        lastForegroundProcess_ = input::normalizeExclusionProcess(QString::fromWCharArray(buf, static_cast<qsizetype>(size)));
        return lastForegroundProcess_;
    }

    void refreshForegroundExclusion(HWND hwnd) {
        if (exclusions_.empty()) return;
        const auto next = exclusions_.evaluate(queryForegroundProcess(hwnd));
        if (next == activeExclusion_) return;
        activeExclusion_ = next;
        (void)syncRegistrations();
    }

    static void CALLBACK winEventProc(
        HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
        if (!currentNative_ || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
        currentNative_->refreshForegroundExclusion(hwnd);
    }

    void unregister() {
        for (const auto& [id, binding] : registered_) UnregisterHotKey(window_, id);
        registered_.clear();
    }

    std::vector<GlobalActionId> syncRegistrations() {
        std::vector<GlobalActionId> failed;
        const auto plan = input::planHotkeyRegistrations(bindings_, registered_, enabled_, gameMode_, activeExclusion_);
        for (const int id : plan.unregisterIds) {
            UnregisterHotKey(window_, id);
            registered_.erase(id);
        }
        for (const auto& binding : plan.registerBindings) {
            const int id = nextId_;
            nextId_ = nextId_ == 0xbfff ? 1 : nextId_ + 1;
            if (window_ && RegisterHotKey(window_, id, binding.chord.modifiers | MOD_NOREPEAT, binding.chord.key))
                registered_.emplace(id, binding);
            else
                failed.push_back(binding.action);
        }
        return failed;
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM param, LPARAM data) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(data);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<NativeInput*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self && message == WM_HOTKEY) {
            const auto it = self->registered_.find(static_cast<int>(param));
            if (it != self->registered_.end() && !self->gameMode_ &&
                self->activeExclusion_.allows(it->second.action) &&
                (self->enabled_ || it->second.action == GlobalActionId::ToggleShortcuts))
                self->hotkey_(it->second.action);
            return 0;
        }
        if (self && message == WM_TIMER && param == gameTimer) {
            self->setGameMode(fullscreenGame());
            return 0;
        }
        return DefWindowProcW(window, message, param, data);
    }

    const IGlobalInputManager::HotkeyCallback hotkey_;
    const IGlobalInputManager::GestureCallback gesture_;
    std::unique_ptr<input::WinDragHook> hook_;
    HWND window_ = nullptr;
    HWINEVENTHOOK foregroundHook_ = nullptr;
    HWINEVENTHOOK minimizeEndHook_ = nullptr;
    DWORD lastForegroundPid_ = 0;
    QString lastForegroundProcess_;
    input::ProcessExclusionMatcher exclusions_;
    input::ActiveProcessExclusion activeExclusion_;
    std::vector<Binding> bindings_;
    std::map<int, Binding> registered_;
    bool enabled_ = true;
    bool gameMode_ = false;
    int nextId_ = 1;
};

thread_local NativeInput* NativeInput::currentNative_ = nullptr;
#endif

class GlobalInputManager final : public IGlobalInputManager {
public:
    ~GlobalInputManager() override {
#ifdef _WIN32
        if (!native_) return;
        QMetaObject::invokeMethod(native_, [this] { native_->close(); }, Qt::BlockingQueuedConnection);
        thread_.quit();
        thread_.wait();
#endif
    }

    std::vector<GlobalActionId> registerHotkeys(std::span<const HotkeyBinding> bindings) override {
        std::vector<GlobalActionId> failed;
        std::vector<Binding> parsed;
        std::set<std::pair<unsigned, unsigned>> chords;
        const auto fail = [&](GlobalActionId action) {
            if (std::find(failed.begin(), failed.end(), action) == failed.end()) failed.push_back(action);
        };
        for (const auto& binding : bindings) {
            const auto chord = QString::fromStdString(binding.chord);
            if (!binding.enabled || chord.trimmed().isEmpty()) continue;
            const auto key = input::parseHotkey(chord);
            if (!key || !chords.emplace(key->modifiers, key->key).second) {
                fail(binding.action);
                continue;
            }
            parsed.push_back({binding.action, *key});
        }

        ++epoch_;
#ifdef _WIN32
        if (native_ || (!parsed.empty() && start())) {
            QMetaObject::invokeMethod(native_, [&] {
                for (const auto action : native_->configure(std::move(parsed))) fail(action);
            }, Qt::BlockingQueuedConnection);
        } else if (enabled_ && !sandboxed_) {
            for (const auto& binding : parsed) fail(binding.action);
        }
#else
        if (enabled_) for (const auto& binding : parsed) fail(binding.action);
#endif
        return failed;
    }

    void unregisterAllHotkeys() override { registerHotkeys({}); }

    void setGlobalShortcutsEnabled(bool enabled) override {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        ++epoch_;
#ifdef _WIN32
        if (native_) QMetaObject::invokeMethod(native_, [this] { native_->shortcutsEnabled(enabled_); },
                                               Qt::BlockingQueuedConnection);
#endif
    }

    void setFullscreenGameDnd(bool enabled) override {
#ifdef _WIN32
        dnd_ = enabled;
        if (native_) QMetaObject::invokeMethod(native_, [this] { native_->fullscreenDnd(dnd_); },
                                               Qt::BlockingQueuedConnection);
#endif
    }

    void setShortcutExclusionRules(std::span<const ShortcutExclusionRule> rules) override {
#ifdef _WIN32
        exclusionRules_.assign(rules.begin(), rules.end());
        if (native_) QMetaObject::invokeMethod(native_, [this] { native_->setExclusionRules(exclusionRules_); },
                                               Qt::BlockingQueuedConnection);
#else
        (void)rules;
#endif
    }

    void setWinDragBindings(std::span<const std::pair<GlobalActionId, uint64_t>> masks,
                            std::string_view ignoredProcesses) override {
#ifdef _WIN32
        input::WinDragHook::Bindings bindings;
        for (const auto& binding : masks) {
            const auto mask = binding.second;
            const auto trigger = mask & ~input::modifierMask;
            if (!(mask & input::modifierMask)) continue;
            if (trigger == 0x80 || trigger == 0x100 || trigger == 0x200 || trigger == 0x1000 || trigger == 0x8000)
                bindings.push_back(binding);
        }
        if (native_ || (!bindings.empty() && start()))
            QMetaObject::invokeMethod(native_, [&] { native_->gestures(std::move(bindings), ignoredProcesses); },
                                      Qt::BlockingQueuedConnection);
#endif
    }

    void setHotkeyCallback(HotkeyCallback callback) override { hotkey_ = std::move(callback); }
    void setGestureCallback(GestureCallback callback) override { gesture_ = std::move(callback); }

private:
#ifdef _WIN32
    bool start() {
        if (sandboxed_ || !QCoreApplication::instance()) return false;
        native_ = new NativeInput([this](GlobalActionId action) {
            const auto epoch = epoch_.load();
            QMetaObject::invokeMethod(&receiver_, [this, action, epoch] {
                if (epoch != epoch_ || (!enabled_ && action != GlobalActionId::ToggleShortcuts)) return;
                if (auto dispatch = hotkey_) dispatch(action);
            }, Qt::QueuedConnection);
        }, [this](const MouseGestureEvent& event) {
            QMetaObject::invokeMethod(&receiver_, [this, event] {
                if (auto dispatch = gesture_) dispatch(event);
            }, Qt::QueuedConnection);
        });
        native_->moveToThread(&thread_);
        QObject::connect(&thread_, &QThread::finished, native_, &QObject::deleteLater);
        thread_.start();
        QMetaObject::invokeMethod(native_, [this] {
            native_->open();
            native_->shortcutsEnabled(enabled_);
            native_->fullscreenDnd(dnd_);
            native_->setExclusionRules(exclusionRules_);
        }, Qt::BlockingQueuedConnection);
        return true;
    }

    const bool sandboxed_ = qEnvironmentVariableIsSet("SWOOFRAME_ENFORCE_DRIVE") ||
        qEnvironmentVariable("QT_QPA_PLATFORM").compare("offscreen", Qt::CaseInsensitive) == 0;
    bool dnd_ = false;
    std::vector<ShortcutExclusionRule> exclusionRules_;
    QObject receiver_;
    QThread thread_;
    NativeInput* native_ = nullptr;
#endif
    std::atomic_uint64_t epoch_ = 0;
    bool enabled_ = true;
    HotkeyCallback hotkey_;
    GestureCallback gesture_;
};

}  // namespace

std::unique_ptr<contracts::IGlobalInputManager> createGlobalInputManager() {
    return std::make_unique<GlobalInputManager>();
}

}  // namespace swooframe::core
