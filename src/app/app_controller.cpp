#include "app_controller.hpp"

#include <vector>

#include <QApplication>
#include <QDir>
#include <QFileInfo>

static void ensurePixelPinResourcesInitialized() {
    static const bool initialized = []() {
        Q_INIT_RESOURCE(assets);
        Q_INIT_RESOURCE(config);
        return true;
    }();
    (void)initialized;
}

namespace pixelpin::app {

AppController::AppController(ServiceRegistry services, QObject* parent)
    : QObject(parent),
      services_(std::move(services)) {
    ensurePixelPinResourcesInitialized();
    appIcon_ = QIcon(QStringLiteral(":/pixelpin/icons/pixelpin.png"));
    if (appIcon_.isNull()) {
        appIcon_ = QIcon(QStringLiteral(":/pixelpin/icons/pixelpin.ico"));
    }
    if (services_.settings) {
        services_.settings->load();
    }
    bindConfiguredHotkeys();
}

AppController::~AppController() {
    if (services_.globalInput) {
        services_.globalInput->unregisterAllHotkeys();
    }
    if (trayIcon_) {
        trayIcon_->hide();
    }
}

bool AppController::initializeTray(bool showTrayIcon) {
    buildTrayMenu();
    trayIcon_ = std::make_unique<QSystemTrayIcon>(appIcon_, this);
    trayIcon_->setToolTip(QStringLiteral("PixelPin (Native C++20)"));
    trayIcon_->setContextMenu(trayMenu_.get());

    connect(trayIcon_.get(), &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                    ++captureTriggerCount_;
                    emit captureRequested();
                }
            });

    if (showTrayIcon && QSystemTrayIcon::isSystemTrayAvailable()) {
        trayIcon_->show();
    }
    return trayMenu_ != nullptr && !trayMenu_->actions().isEmpty();
}

void AppController::handleCliArguments(const QStringList& arguments) {
    for (int i = 0; i < arguments.size(); ++i) {
        const QString& arg = arguments[i];
        if (arg == QStringLiteral("--capture")) {
            ++captureTriggerCount_;
            emit captureRequested();
        } else if (arg == QStringLiteral("--pin")) {
            ++pinTriggerCount_;
            emit pinRequested();
        } else if (arg == QStringLiteral("--pin-file") && (i + 1) < arguments.size()) {
            const QFileInfo fi(arguments[++i]);
            if (fi.exists()) {
                ++pinTriggerCount_;
                emit pinRequested();
            }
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
    if (!services_.globalInput || !services_.settings) {
        return;
    }
    const auto cfg = services_.settings->current();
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
    services_.globalInput->setGlobalShortcutsEnabled(!cfg.shortcuts_disabled);
    services_.globalInput->setFullscreenGameDnd(cfg.shortcuts_disable_fullscreen_game);
    services_.globalInput->setHotkeyCallback([this](contracts::GlobalActionId action) {
        if (action == contracts::GlobalActionId::Capture) {
            ++captureTriggerCount_;
            emit captureRequested();
        } else if (action == contracts::GlobalActionId::PinClipboard) {
            ++pinTriggerCount_;
            emit pinRequested();
        }
    });
    services_.globalInput->registerHotkeys(bindings);
}

void AppController::buildTrayMenu() {
    trayMenu_ = std::make_unique<QMenu>();
    const auto cfg = services_.settings ? services_.settings->current() : contracts::SettingsData{};

    QAction* actCapture = trayMenu_->addAction(
        QStringLiteral("截图 (%1)").arg(QString::fromStdString(cfg.capture_hotkey)));
    connect(actCapture, &QAction::triggered, this, [this]() {
        ++captureTriggerCount_;
        emit captureRequested();
    });

    QAction* actPin = trayMenu_->addAction(
        QStringLiteral("贴图 (%1)").arg(QString::fromStdString(cfg.pin_hotkey)));
    connect(actPin, &QAction::triggered, this, [this]() {
        ++pinTriggerCount_;
        emit pinRequested();
    });

    trayMenu_->addAction(QStringLiteral("OCR 文字识别"));
    trayMenu_->addAction(QStringLiteral("截图翻译"));
    trayMenu_->addAction(QStringLiteral("长截图"));
    trayMenu_->addAction(QStringLiteral("区域录屏"));
    trayMenu_->addSeparator();
    trayMenu_->addAction(QStringLiteral("设置..."));
    trayMenu_->addSeparator();

    QAction* actQuit = trayMenu_->addAction(QStringLiteral("退出"));
    connect(actQuit, &QAction::triggered, this, [this]() {
        emit quitRequested();
        if (auto* app = QApplication::instance()) {
            app->quit();
        }
    });
}

}  // namespace pixelpin::app
