#include "app_controller.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include <QApplication>
#include <QColor>
#include <QClipboard>
#include <QFileInfo>
#include <QTimer>

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ocr_worker.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/settings/custom_shortcut_actions.hpp"
#include "ui/workflows/history_center_dialog.hpp"
#include "ui/workflows/table_markdown_dialog.hpp"
#include "ui/workflows/translation_worker.hpp"

static void ensurePixelPinResourcesInitialized() {
    static const bool initialized = []() {
        Q_INIT_RESOURCE(assets);
        Q_INIT_RESOURCE(config);
        return true;
    }();
    (void)initialized;
}

namespace pixelpin::app {

namespace {
constexpr int firstCustomBinding = 32;
enum class TrayAction { Capture = 1, Pin = 2, Configuration = 4, Shortcuts = 8, PinVisibility = 16 };
}

AppController::AppController(ServiceRegistry services, QObject* parent)
    : QObject(parent),
      services_(std::move(services)),
      ocrWorker_(services_.ocr ? std::make_unique<ui::OcrWorker>(services_.ocr) : nullptr),
      translationWorker_(services_.translator
          ? std::make_unique<ui::TranslationWorker>(*services_.translator, services_.ocr.get()) : nullptr) {
    captureSavePool_.setMaxThreadCount(1);
    captureSavePool_.setExpiryTimeout(3000);
    ensurePixelPinResourcesInitialized();
    ui::ensureFoundationIconsInitialized();
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &AppController::invalidateClipboardIntent);
    if (services_.settings) {
        services_.settings->load();
    }
    ignoreCopyMacros_ = currentSettings().ignore_copy_macros;
    inputClock_.start();
    qApp->installEventFilter(this);
    refreshAppearanceAndIcons();
    setupDesktopEntry();
    applyHistoryLimits(currentSettings());
    globalAnnotationSerial_ = currentSettings().serial_global_counting;
    bindConfiguredHotkeys();
    delayedCaptureTimer_.setSingleShot(true);
    connect(&delayedCaptureTimer_, &QTimer::timeout, this, [this]() { triggerCapture(); });
    trayClickTimer_.setSingleShot(true);
    trayClickTimer_.setTimerType(Qt::PreciseTimer);
    connect(&trayClickTimer_, &QTimer::timeout, this, [this]() {
        dispatchTrayAction(std::exchange(pendingTrayAction_, 0));
    });
}

AppController::~AppController() {
    qApp->removeEventFilter(this);
    if (services_.globalInput) {
        services_.globalInput->unregisterAllHotkeys();
    }
    if (trayIcon_) {
        trayIcon_->hide();
    }
    closeAllManagedWindows();
}

contracts::SettingsData AppController::currentSettings() const {
    return services_.settings ? services_.settings->current() : contracts::SettingsData{};
}

void AppController::refreshAppearanceAndIcons() {
    const auto cfg = currentSettings();
    const QColor accent(QString::fromStdString(cfg.theme_color));
    const QColor trayCustom(QString::fromStdString(cfg.tray_icon_color));

    if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
        ui::applyTheme(*app, cfg);
    }

    appIcon_ = ui::appIcon(accent.isValid() ? accent : QColor(QStringLiteral("#3388ff")));
    if (appIcon_.isNull()) {
        appIcon_ = QIcon(QStringLiteral(":/pixelpin/icons/pixelpin.png"));
    }
    if (appIcon_.isNull()) {
        appIcon_ = QIcon(QStringLiteral(":/pixelpin/icons/pixelpin.ico"));
    }

    trayVisualIcon_ = ui::buildTrayIcon(
        QString::fromStdString(cfg.tray_icon_mode),
        trayCustom.isValid() ? trayCustom : QColor(QStringLiteral("#ffffffff")),
        accent.isValid() ? accent : QColor(QStringLiteral("#ff3388ff")),
        cfg.shortcuts_disabled);
    if (trayVisualIcon_.isNull()) {
        trayVisualIcon_ = appIcon_;
    }
    if (trayIcon_) {
        trayIcon_->setIcon(trayVisualIcon_);
        trayIcon_->setVisible(interactiveUi_ && cfg.tray_icon_mode != "hide" && QSystemTrayIcon::isSystemTrayAvailable());
    }
}

void AppController::setInteractiveUiEnabled(bool enabled) {
    interactiveUi_ = enabled;
    if (desktopEntry_) {
        desktopEntry_->setHiddenReason(QStringLiteral("headless"), !interactiveUi_);
    }
    if (interactiveUi_ && !startupPinsRestored_) {
        restoreStartupPinsIfConfigured();
    }
}

bool AppController::initializeTray(bool showTrayIcon) {
    setInteractiveUiEnabled(showTrayIcon);
    buildTrayMenu();
    trayIcon_ = std::make_unique<QSystemTrayIcon>(trayVisualIcon_.isNull() ? appIcon_ : trayVisualIcon_, this);
    trayIcon_->setToolTip(QStringLiteral("PixelPin (Native C++20)"));
    trayIcon_->setContextMenu(trayMenu_.get());

    connect(trayIcon_.get(), &QSystemTrayIcon::activated, this, &AppController::handleTrayActivation);
    connect(trayIcon_.get(), &QSystemTrayIcon::messageClicked, this, &AppController::handleQuickSaveNotice);

    if (showTrayIcon && currentSettings().tray_icon_mode != "hide" && QSystemTrayIcon::isSystemTrayAvailable()) {
        trayIcon_->show();
    }
    return trayMenu_ != nullptr && !trayMenu_->actions().isEmpty();
}

void AppController::handleTrayActivation(QSystemTrayIcon::ActivationReason reason) {
    if (reason == QSystemTrayIcon::Trigger) {
        const int interval = QApplication::doubleClickInterval();
        if (lastTrayDoubleClick_.isValid() && lastTrayDoubleClick_.elapsed() < interval) return;
        pendingTrayAction_ = currentSettings().tray_single_action;
        trayClickTimer_.start(interval);
        return;
    }
    trayClickTimer_.stop();
    pendingTrayAction_ = 0;
    if (reason == QSystemTrayIcon::DoubleClick) {
        lastTrayDoubleClick_.start();
        dispatchTrayAction(currentSettings().tray_double_action);
    } else if (reason == QSystemTrayIcon::MiddleClick) {
        dispatchTrayAction(currentSettings().tray_middle_action);
    }
}

void AppController::dispatchTrayAction(int action) {
    switch (static_cast<TrayAction>(action)) {
    case TrayAction::Capture: triggerCapture(); break;
    case TrayAction::Pin: triggerPinAction(); break;
    case TrayAction::Configuration:
        if (!activeCapture_ || !activeCapture_->isActive()) {
            openSettingsCenter(settingsDialog_ && settingsDialog_->isVisible() ? settingsDialog_->currentPageIndex() : 0);
        }
        break;
    case TrayAction::Shortcuts: {
        auto settings = currentSettings();
        settings.shortcuts_disabled = !settings.shortcuts_disabled;
        applyUpdatedSettings(settings);
        if (settingsDialog_) settingsDialog_->applyExternalSettings(currentSettings());
        break;
    }
    case TrayAction::PinVisibility: togglePinsVisibility(); break;
    default: break;
    }
}

void AppController::setupDesktopEntry() {
    desktopEntry_ = std::make_unique<ui::DesktopEntryController>(currentSettings());
    desktopEntry_->setHiddenReason(QStringLiteral("headless"), !interactiveUi_);
    refreshHistoryEntry();

    connect(desktopEntry_.get(), &ui::DesktopEntryController::actionRequested,
            this, &AppController::handleDesktopActionKey);
    connect(desktopEntry_.get(), &ui::DesktopEntryController::configurationRequested,
            this, [this]() {
                if (interactiveUi_) openSettingsCenter(0, false)->openDesktopOptions();
            });
    connect(desktopEntry_.get(), &ui::DesktopEntryController::settingsUpdated,
            this, [this](const contracts::SettingsData& updated) { applyUpdatedSettings(updated, true); });
    connect(desktopEntry_.get(), &ui::DesktopEntryController::filesDroppedForPin,
            this, [this](const QStringList& paths) {
                for (const QString& p : paths) {
                    spawnPinFromFile(p);
                }
            });
    connect(desktopEntry_.get(), &ui::DesktopEntryController::imageDroppedForPin,
            this, [this](const QImage& img) {
                if (!img.isNull()) {
                    ++pinTriggerCount_;
                    emit pinRequested();
                    spawnPinFromImage(img);
                }
            });
}

void AppController::handleDesktopActionKey(const QString& key) {
    if (key == QStringLiteral("screenshot")) {
        triggerCapture();
    } else if (key == QStringLiteral("delayScreenshot")) {
        delayedCaptureTimer_.start(3000);
    } else if (key == QStringLiteral("pin")) {
        triggerPinAction();
    } else if (key == QStringLiteral("ocr")) {
        triggerCapture(QStringLiteral("ocr"));
    } else if (key == QStringLiteral("translate")) {
        triggerCapture(QStringLiteral("translate"));
    } else if (key == QStringLiteral("longScreenshot")) {
        triggerCapture(QStringLiteral("long_shot"));
    } else if (key == QStringLiteral("gif")) {
        triggerCapture(QStringLiteral("record"));
    } else if (key == QStringLiteral("tableRecognition")) {
        triggerCapture(QStringLiteral("ocr_table"));
    } else if (key == QStringLiteral("documentRecognition")) {
        triggerCapture(QStringLiteral("ocr_doc"));
    } else if (key == QStringLiteral("formulaRecognition")) {
        triggerCapture(QStringLiteral("latex_ocr"));
    } else if (key == QStringLiteral("history")) {
        openHistoryCenter();
    }
}

void AppController::handleCliArguments(const QStringList& arguments) {
    if (arguments.isEmpty()) {
        openSettingsCenter(0);
        return;
    }
    for (int i = 0; i < arguments.size(); ++i) {
        const QString& arg = arguments[i];
        if (arg == QStringLiteral("--capture")) {
            triggerCapture();
        } else if (arg == QStringLiteral("--pin")) {
            triggerPinAction();
        } else if (arg == QStringLiteral("--pin-file") && (i + 1) < arguments.size()) {
            const QString filePath = arguments[++i];
            const QFileInfo fi(filePath);
            if (fi.exists()) {
                ++pinTriggerCount_;
                emit pinRequested();
                if (interactiveUi_) {
                    spawnPinFromFile(fi.absoluteFilePath());
                }
            }
        } else if (arg == QStringLiteral("--ocr")) {
            triggerCapture(QStringLiteral("ocr"));
        } else if (arg == QStringLiteral("--translate")) {
            triggerCapture(QStringLiteral("translate"));
        } else if (arg == QStringLiteral("--longshot")) {
            triggerCapture(QStringLiteral("long_shot"));
        } else if (arg == QStringLiteral("--record")) {
            triggerCapture(QStringLiteral("record"));
        } else if (arg == QStringLiteral("--settings")) {
            openSettingsCenter(0);
        } else if (arg == QStringLiteral("--history")) {
            openHistoryCenter();
        }
    }
}

QImage AppController::capturePrimaryPreview() {
    if (!services_.capture) {
        return {};
    }
    const auto snapshot = services_.capture->captureAllDisplays();
    if (snapshot.empty()) {
        return {};
    }
    const auto& frame = snapshot.frames.front();
    const QImage view(
        frame.image.data(),
        frame.image.width(),
        frame.image.height(),
        frame.image.stride(),
        QImage::Format_RGBA8888);
    return view.copy();
}

void AppController::bindConfiguredHotkeys() {
    if (!services_.globalInput) {
        return;
    }
    const auto cfg = currentSettings();
    std::vector<contracts::HotkeyBinding> bindings;
    if (!cfg.capture_hotkey.empty()) {
        bindings.push_back({contracts::GlobalActionId::Capture, cfg.capture_hotkey, !cfg.shortcuts_disabled});
    }
    if (!cfg.pin_hotkey.empty()) {
        bindings.push_back({contracts::GlobalActionId::PinClipboard, cfg.pin_hotkey, !cfg.shortcuts_disabled});
    }
    if (!cfg.translate_hotkey.empty()) {
        bindings.push_back({contracts::GlobalActionId::TranslateCapture, cfg.translate_hotkey, !cfg.shortcuts_disabled});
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
    services_.globalInput->setHotkeyCallback([this, custom](contracts::GlobalActionId action) {
        const int customIndex = static_cast<int>(action) - firstCustomBinding;
        if (customIndex >= 0 && customIndex < custom.size()) {
            dispatchCustomAction(custom[customIndex].toObject());
        } else if (action == contracts::GlobalActionId::Capture) {
            triggerCapture();
        } else if (action == contracts::GlobalActionId::PinClipboard) {
            triggerPinAction();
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
    services_.globalInput->registerHotkeys(bindings);
    services_.globalInput->setWinDragBindings(dragMasks, cfg.global_mouse_ignore_processes);
}

void AppController::buildTrayMenu() {
    trayMenu_ = std::make_unique<QMenu>();
    const auto cfg = currentSettings();

    auto addItem = [this](const QString& title, auto&& handler) {
        QAction* act = trayMenu_->addAction(title);
        connect(act, &QAction::triggered, this, std::forward<decltype(handler)>(handler));
        return act;
    };

    addItem(QStringLiteral("截图 (%1)").arg(QString::fromStdString(cfg.capture_hotkey)),
            [this]() { triggerCapture(); });
    addItem(QStringLiteral("多边形截图"), [this]() { triggerCapture({}, true); });
    addItem(QStringLiteral("贴图 (%1)").arg(QString::fromStdString(cfg.pin_hotkey)),
            [this]() { triggerPinAction(); });
    addItem(QStringLiteral("OCR 文字识别"), [this]() { triggerCapture(QStringLiteral("ocr")); });
    addItem(QStringLiteral("截图翻译"), [this]() { triggerCapture(QStringLiteral("translate")); });
    addItem(QStringLiteral("长截图"), [this]() { triggerCapture(QStringLiteral("long_shot")); });
    addItem(QStringLiteral("区域录屏"), [this]() { triggerCapture(QStringLiteral("record")); });
    trayMenu_->addSeparator();
    addItem(QStringLiteral("打开历史中心..."), [this]() { openHistoryCenter(); });
    addItem(QStringLiteral("设置..."), [this]() { openSettingsCenter(0); });
    if (services_.settings) {
        const auto custom = ui::readCustomActions(services_.settings->shortcutPreferences().globalActions);
        for (const auto& value : custom) {
            const auto action = value.toObject();
            if (!action.value("enabled").toBool(true) || !action.value("show_in_tray").toBool()) continue;
            addItem(action.value("name").toString(), [this, action]() { dispatchCustomAction(action); });
        }
    }
    trayMenu_->addSeparator();
    addItem(QStringLiteral("退出"), [this]() {
        emit quitRequested();
        if (auto* app = QApplication::instance()) {
            app->quit();
        }
    });
}
}  // namespace pixelpin::app
