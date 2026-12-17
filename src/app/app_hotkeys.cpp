#include "app_controller.hpp"

#include <algorithm>
#include <QCursor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QTimer>

#include "swooframe/contracts/global_shortcuts.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/settings/custom_shortcut_actions.hpp"

#ifdef _WIN32
#include <windows.h>
#include <exdisp.h>
#include <shldisp.h>
#include <wrl/client.h>
#endif

namespace swooframe::app {
namespace {
constexpr int firstCustomBinding = 32;

QString selectedExplorerFile() {
#ifdef _WIN32
    using Microsoft::WRL::ComPtr;
    const auto foreground = GetForegroundWindow();
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                                IID_IShellWindows, reinterpret_cast<void**>(windows.GetAddressOf())))) return {};
    long count = 0;
    windows->get_Count(&count);
    for (long i = 0; i < count; ++i) {
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        ComPtr<IDispatch> window, document;
        ComPtr<IWebBrowser2> explorer;
        ComPtr<IShellFolderViewDual> view;
        ComPtr<FolderItems> selection;
        ComPtr<FolderItem> file;
        SHANDLE_PTR handle = 0;
        if (FAILED(windows->Item(index, &window)) || !window || FAILED(window.As(&explorer)) ||
            FAILED(explorer->get_HWND(&handle)) || reinterpret_cast<HWND>(handle) != foreground ||
            FAILED(explorer->get_Document(&document)) || !document || FAILED(document.As(&view)) ||
            FAILED(view->SelectedItems(&selection)) || !selection) continue;
        index.lVal = 0;
        if (FAILED(selection->Item(index, &file)) || !file) continue;
        BSTR path = nullptr;
        if (FAILED(file->get_Path(&path)) || !path) continue;
        const QString result = QString::fromWCharArray(path);
        SysFreeString(path);
        return result;
    }
#endif
    return {};
}

std::vector<contracts::ShortcutExclusionRule> parseExclusionRules(
    const std::string& rawJson, const QJsonArray& customActions) {
    std::vector<contracts::ShortcutExclusionRule> rules;
    const QString trimmed = QString::fromStdString(rawJson).trimmed();
    if (trimmed.isEmpty()) return rules;
    const auto doc = QJsonDocument::fromJson(trimmed.toUtf8());
    if (!doc.isArray()) return rules;
    for (const auto& entry : doc.array()) {
        if (!entry.isObject()) continue;
        const auto obj = entry.toObject();
        const QString proc = obj.value(QLatin1StringView("process")).toString().trimmed();
        if (proc.isEmpty()) continue;
        contracts::ShortcutExclusionRule rule;
        rule.process = proc.toStdString();
        for (const auto& keepVal : obj.value(QLatin1StringView("keep")).toArray()) {
            const QString token = keepVal.toString().trimmed();
            if (token.isEmpty()) continue;
            bool matched = false;
            for (const auto& spec : contracts::globalShortcuts) {
                if (token == QLatin1StringView(spec.field)) {
                    rule.keepActions.push_back(spec.action);
                    matched = true;
                    break;
                }
            }
            if (!matched && token.startsWith(QLatin1StringView("custom:"))) {
                const QString id = token.mid(7);
                for (int i = 0; i < int(customActions.size()); ++i) {
                    if (customActions.at(i).toObject().value(QLatin1StringView("id")).toString() == id) {
                        rule.keepActions.push_back(static_cast<contracts::GlobalActionId>(firstCustomBinding + i));
                        break;
                    }
                }
            }
        }
        rules.push_back(std::move(rule));
    }
    return rules;
}
}  // namespace

void AppController::bindConfiguredHotkeys() {
    if (!services_.globalInput) {
        return;
    }
    const auto cfg = currentSettings();
    std::vector<contracts::HotkeyBinding> bindings;
    for (const auto& spec : contracts::globalShortcuts) {
        const auto& key = cfg.*spec.key;
        if (!key.empty()) bindings.push_back({spec.action, key,
            !cfg.shortcuts_disabled || spec.action == contracts::GlobalActionId::ToggleShortcuts});
    }
    const auto custom = services_.settings ? ui::readCustomActions(services_.settings->shortcutPreferences().globalActions) : QJsonArray{};
    for (int i = 0; i < int(custom.size()); ++i) {
        const auto action = custom[i].toObject();
        const auto chord = action.value("shortcut").toString().toStdString();
        if (!chord.empty() && action.value("enabled").toBool(true))
            bindings.push_back({static_cast<contracts::GlobalActionId>(firstCustomBinding + i), chord, !cfg.shortcuts_disabled});
    }

    std::vector<std::pair<contracts::GlobalActionId, uint64_t>> dragMasks;
    auto pushMask = [&dragMasks](contracts::GlobalActionId id, int64_t rawMask) {
        if (rawMask > 0) {
            dragMasks.emplace_back(id, static_cast<uint64_t>(rawMask));
        }
    };
    pushMask(contracts::GlobalActionId::PinClipboard, cfg.global_mouse_shot_and_pin);
    pushMask(contracts::GlobalActionId::Capture, cfg.global_mouse_shot_and_copy);
    pushMask(contracts::GlobalActionId::OcrCapture, cfg.global_mouse_shot_and_ocr);
    pushMask(contracts::GlobalActionId::QuickSaveCapture, cfg.global_mouse_shot_and_quick_save);
    pushMask(contracts::GlobalActionId::TranslateCapture, cfg.global_mouse_shot_and_translate);
    pushMask(contracts::GlobalActionId::EditCapture, cfg.global_mouse_shot_and_edit);
    pushMask(contracts::GlobalActionId::SaveCapture, cfg.global_mouse_shot_and_save);

    services_.globalInput->setGlobalShortcutsEnabled(!cfg.shortcuts_disabled);
    services_.globalInput->setFullscreenGameDnd(cfg.shortcuts_disable_fullscreen_game);
    services_.globalInput->setShortcutExclusionRules(parseExclusionRules(cfg.shortcuts_ignore_processes, custom));
    services_.globalInput->setHotkeyCallback([this, custom](contracts::GlobalActionId action) {
        using Id = contracts::GlobalActionId;
        if (settingsDialog_ && settingsDialog_->property("recordingShortcut").toBool()) return;
        const int customIndex = static_cast<int>(action) - firstCustomBinding;
        if (customIndex >= 0 && customIndex < custom.size()) {
            dispatchCustomAction(custom[customIndex].toObject());
        } else if (action == contracts::GlobalActionId::Capture) {
            if (activeCapture_ && activeCapture_->isActive() && currentSettings().capture_hotkey == "F1") {
                QKeyEvent event(QEvent::KeyPress, Qt::Key_F1, Qt::NoModifier);
                activeCapture_->handleKeyPress(&event);
            } else triggerCapture();
        } else if (action == contracts::GlobalActionId::PinClipboard) {
            triggerPinAction();
        } else if (action == Id::DelayCapture) {
            delayedCaptureTimer_.start(3000);
        } else if (action == Id::CaptureCopy) {
            triggerCapture(QStringLiteral("copy"));
        } else if (action == Id::RestorePin) {
            restoreLastClosedPin(true);
        } else if (action == Id::SwitchPinGroup) {
            advancePinGroup();
        } else if (action == Id::TogglePins) {
            togglePinsVisibility();
        } else if (action == Id::ClosePins) {
            for (const auto& pin : openPins_) if (pin && !pin->isClosed()) pin->requestClose();
        } else if (action == Id::ToggleOthers || action == Id::TogglePenetration) {
            ui::PinWindow* target = nullptr;
            for (const auto& pin : openPins_) {
                if (!pin || pin->isClosed() || !pin->isVisible()) continue;
                if (pin->globalContentRect().contains(QCursor::pos())) { target = pin; break; }
                if (action == Id::ToggleOthers && pin->isActiveWindow()) target = pin;
            }
            if (action == Id::ToggleOthers) {
                const auto hidden = std::ranges::any_of(openPins_, [target](const auto& pin) {
                    return pin && pin != target && !pin->isClosed() && pin->isUserHidden();
                });
                if (target || hidden) setPinsUserHidden(!hidden, target);
            } else if (target) target->setClickThrough(!target->isClickThrough());
            else for (const auto& pin : openPins_) if (pin && !pin->isClosed()) pin->setClickThrough(false);
        } else if (action == Id::PinFile) {
            const auto path = selectedExplorerFile();
            if (!path.isEmpty()) spawnPinFromFile(path);
        } else if (action == Id::ToggleShortcuts) {
            setTrayShortcutPreference(!currentSettings().shortcuts_disabled, false);
        } else if (action == contracts::GlobalActionId::TranslateCapture) {
            triggerCapture(QStringLiteral("translate"));
        } else if (action == contracts::GlobalActionId::OcrCapture) {
            triggerCapture(QStringLiteral("ocr"));
        } else if (action == contracts::GlobalActionId::LongShot) {
            triggerCapture(QStringLiteral("long_shot"));
        } else if (action == contracts::GlobalActionId::RecordScreen) {
            triggerCapture(QStringLiteral("record"));
        }
    });
    services_.globalInput->setGestureCallback([this](const contracts::MouseGestureEvent& ev) {
        handleGlobalMouseGesture(ev);
    });
    if (settingsDialog_ && settingsDialog_->property("recordingShortcut").toBool()) bindings.clear();
    const auto failed = services_.globalInput->registerHotkeys(bindings);
    if (settingsDialog_ && !settingsDialog_->property("recordingShortcut").toBool()) {
        for (const auto& spec : contracts::globalShortcuts) {
            const bool paused = cfg.shortcuts_disabled && spec.action != contracts::GlobalActionId::ToggleShortcuts;
            const bool busy = !paused && !(cfg.*spec.key).empty() && std::ranges::find(failed, spec.action) != failed.end();
            settingsDialog_->showShortcutRegistration(spec.field, paused, busy);
            if (busy) settingsDialog_->showShortcutError(
                QStringLiteral("%1 快捷键注册失败，请检查是否被其他程序占用。").arg(QString::fromUtf8(spec.label)));
        }
    }
    services_.globalInput->setWinDragBindings(dragMasks, cfg.global_mouse_ignore_processes);
}

}  // namespace swooframe::app
