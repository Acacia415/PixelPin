#include "hotkey_chord.hpp"
#include "win_drag_hook.hpp"

#include <QCoreApplication>
#include <QObject>
#include <QThread>

#include <atomic>
#include <map>
#include <set>

#include "pixelpin/contracts/core_factories.hpp"

#ifdef _WIN32
#include <shellapi.h>
#include <shlobj.h>
#endif

namespace pixelpin::core {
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
        wc.lpszClassName = L"PixelPin.Native.GlobalInput";
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        window_ = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                                  HWND_MESSAGE, nullptr, module, this);
        if (window_) hook_ = std::make_unique<input::WinDragHook>(gesture_);
    }

    void close() {
        unregister();
        hook_.reset();
        if (window_) {
            DestroyWindow(window_);
            window_ = nullptr;
        }
    }

    std::vector<GlobalActionId> configure(std::vector<Binding> bindings) {
        bindings_ = std::move(bindings);
        return registerActive();
    }

    void shortcutsEnabled(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (hook_) hook_->setEnabled(enabled_);
        registerActive();
    }

    void fullscreenDnd(bool enabled) {
        if (!window_) return;
        KillTimer(window_, gameTimer);
        if (enabled) SetTimer(window_, gameTimer, 8000, nullptr);
        setGameMode(enabled && fullscreenGame());
    }

    void gestures(input::WinDragHook::Bindings bindings, std::string_view ignored) {
        if (hook_) hook_->configure(std::move(bindings), ignored);
    }

private:
    static constexpr UINT_PTR gameTimer = 1;

    static bool fullscreenGame() {
        QUERY_USER_NOTIFICATION_STATE state{};
        return SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN;
    }

    void setGameMode(bool active) {
        if (gameMode_ == active) return;
        gameMode_ = active;
        registerActive();
    }

    void unregister() {
        for (const auto& [id, binding] : registered_) UnregisterHotKey(window_, id);
        registered_.clear();
    }

    std::vector<GlobalActionId> registerActive() {
        unregister();
        std::vector<GlobalActionId> failed;
        if (gameMode_) return failed;
        for (const auto& binding : bindings_) {
            if (!enabled_ && binding.action != GlobalActionId::ToggleShortcuts) continue;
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
    std::vector<Binding> bindings_;
    std::map<int, Binding> registered_;
    bool enabled_ = true;
    bool gameMode_ = false;
    int nextId_ = 1;
};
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
        }, Qt::BlockingQueuedConnection);
        return true;
    }

    const bool sandboxed_ = qEnvironmentVariableIsSet("PIXELPIN_ENFORCE_DRIVE") ||
        qEnvironmentVariable("QT_QPA_PLATFORM").compare("offscreen", Qt::CaseInsensitive) == 0;
    bool dnd_ = false;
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

}  // namespace pixelpin::core
