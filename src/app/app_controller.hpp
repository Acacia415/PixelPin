#pragma once

#include <memory>

#include <QAction>
#include <QIcon>
#include <QImage>
#include <QMenu>
#include <QObject>
#include <QStringList>
#include <QSystemTrayIcon>

#include "service_registry.hpp"

namespace pixelpin::app {

class AppController final : public QObject {
    Q_OBJECT

public:
    explicit AppController(ServiceRegistry services, QObject* parent = nullptr);
    ~AppController() override;

    bool initializeTray(bool showTrayIcon = true);
    void handleCliArguments(const QStringList& arguments);

    [[nodiscard]] QImage capturePrimaryPreview();
    [[nodiscard]] const QIcon& appIcon() const noexcept { return appIcon_; }
    [[nodiscard]] QMenu* trayMenu() const noexcept { return trayMenu_.get(); }
    [[nodiscard]] ServiceRegistry& services() noexcept { return services_; }
    [[nodiscard]] const ServiceRegistry& services() const noexcept { return services_; }
    [[nodiscard]] int captureTriggerCount() const noexcept { return captureTriggerCount_; }
    [[nodiscard]] int pinTriggerCount() const noexcept { return pinTriggerCount_; }

signals:
    void captureRequested();
    void pinRequested();
    void quitRequested();

private:
    void bindConfiguredHotkeys();
    void buildTrayMenu();

    ServiceRegistry services_;
    QIcon appIcon_;
    std::unique_ptr<QMenu> trayMenu_;
    std::unique_ptr<QSystemTrayIcon> trayIcon_;
    int captureTriggerCount_ = 0;
    int pinTriggerCount_ = 0;
};

}  // namespace pixelpin::app
