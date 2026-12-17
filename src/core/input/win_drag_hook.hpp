#pragma once

#include "drag_sequence.hpp"

#ifdef _WIN32
#include <QStringList>
#include <windows.h>

namespace swooframe::core::input {

class WinDragHook {
public:
    using Bindings = std::vector<std::pair<contracts::GlobalActionId, uint64_t>>;
    explicit WinDragHook(contracts::IGlobalInputManager::GestureCallback dispatch);
    ~WinDragHook();

    void configure(Bindings bindings, std::string_view ignores);
    void setEnabled(bool enabled);

private:
    void updateHooks();
    bool mouse(WPARAM message, const MSLLHOOKSTRUCT& data);
    void keyboard(WPARAM message, const KBDLLHOOKSTRUCT& data);
    bool ignoredForeground() const;
    static LRESULT CALLBACK mouseProc(int code, WPARAM message, LPARAM data);
    static LRESULT CALLBACK keyboardProc(int code, WPARAM message, LPARAM data);

    static thread_local WinDragHook* current_;
    contracts::IGlobalInputManager::GestureCallback dispatch_;
    Bindings bindings_;
    QStringList ignoredProcesses_;
    HHOOK mouseHook_ = nullptr;
    HHOOK keyboardHook_ = nullptr;
    bool enabled_ = true;
    bool suppressWinRelease_ = false;
    unsigned ownedButton_ = 0;
    DragSequence drag_;
};

}  // namespace swooframe::core::input
#endif
