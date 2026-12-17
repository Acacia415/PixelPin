#include <cstdlib>
#include <exception>
#include <filesystem>

#include <QApplication>
#include <QGuiApplication>
#include <QSslSocket>
#include <QStringList>

#include "app_controller.hpp"
#include "local_crash_diagnostics.hpp"
#include "service_registry.hpp"
#include "single_instance_ipc.hpp"

namespace {

int runSwooframe(QApplication& app, swooframe::app::LocalCrashDiagnostics& diagnostics) {
    const QStringList args = QCoreApplication::arguments();
    const bool healthLaunch = args.contains(QStringLiteral("--update-health"));
    auto services = swooframe::app::ServiceRegistry::createDefault();

    if (!healthLaunch && services.updater) {
        services.updater->rollbackPendingTransactionIfBroken();
    }

    if (args.contains(QStringLiteral("--internal-sync-installer-autorun"))) {
        const std::filesystem::path exePath(QCoreApplication::applicationFilePath().toStdWString());
        const bool ok = services.systemIntegration && services.systemIntegration->syncInstallerAutorun(exePath);
        return ok ? 0 : 1;
    }

    if (args.contains(QStringLiteral("--internal-ssl-selfcheck"))) {
        // QtNetwork on Windows uses native Schannel TLS backend without bundling OpenSSL DLLs.
        const bool tlsReady = QSslSocket::supportsSsl() || !QSslSocket::availableBackends().isEmpty();
        return tlsReady ? 0 : 2;
    }

    if (args.contains(QStringLiteral("--smoke-selfcheck"))) {
        if (!services.allInitialized()) {
            return 3;
        }
        swooframe::app::AppController controller(std::move(services));
        const bool trayReady = controller.initializeTray(false);
        const QImage preview = controller.capturePrimaryPreview();
        bool captureReady = !preview.isNull();
        if (!captureReady && controller.services().capture && controller.services().imageCodec) {
            swooframe::contracts::ScreenFrame synthFrame;
            synthFrame.display.physical = {0, 0, 32, 24};
            synthFrame.display.logical = {0, 0, 32, 24};
            synthFrame.image = swooframe::contracts::ImageBuffer(32, 24);
            synthFrame.image.fillRgba(51, 136, 255, 255);
            const swooframe::contracts::CaptureSnapshot synthSnap{{synthFrame}, {0, 0, 32, 24}, 1};
            const auto composed = controller.services().capture->composeSelection(synthSnap, {4, 4, 16, 12});
            const auto encoded = controller.services().imageCodec->encode(composed);
            const auto decoded = controller.services().imageCodec->decode(encoded);
            captureReady = !composed.empty() && decoded.has_value() && decoded->width() == 16 && decoded->height() == 12;
        }
        return (trayReady && !controller.appIcon().isNull() && captureReady && !controller.services().anyFakeBound())
            ? 0
            : 3;
    }

    const auto storage = services.settings ? services.settings->storagePolicy() : swooframe::contracts::StoragePolicyInfo{};
    swooframe::app::SingleInstanceIpc ipc(swooframe::app::singleInstanceKey(storage));
    const bool takingOver = args.contains(QStringLiteral("--wait-for-primary-release"))
        && services.systemIntegration && services.systemIntegration->isRunningAsAdmin();
    if (!ipc.acquirePrimary(takingOver ? 30000 : 50)) {
        if (healthLaunch) return 4;
        if (takingOver) return 1;
        (void)ipc.sendArgumentsToPrimary(args.mid(1));
        return 0;
    }

    swooframe::app::AppController controller(std::move(services));
    QObject::connect(&controller, &swooframe::app::AppController::quitRequested, &app, [] { QApplication::quit(); });
    diagnostics.configure(controller.services().settings.get(), controller.currentSettings().upload_crash_information);
    QObject::connect(&controller, &swooframe::app::AppController::applicationSettingsChanged, &controller,
        [&](const swooframe::contracts::SettingsData& settings) {
            diagnostics.configure(controller.services().settings.get(), settings.upload_crash_information);
        });
    app.setWindowIcon(controller.appIcon());
    const bool trayReady = controller.initializeTray(true, !healthLaunch);
    if (healthLaunch) {
        const auto& registry = controller.services();
        if (!trayReady || !registry.allInitialized() || registry.anyFakeBound() ||
            !registry.updater->rollbackPendingTransactionIfBroken()) return 4;
    }
    if (takingOver) {
        auto elevated = controller.currentSettings();
        elevated.run_as_admin = true;
        controller.applyUpdatedSettings(elevated);
    }
    controller.handleCliArguments(args.mid(1));

    QObject::connect(&ipc, &swooframe::app::SingleInstanceIpc::secondaryArgumentsReceived,
                     &controller, &swooframe::app::AppController::handleCliArguments);

    return app.exec();
}

}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Swooframe"));
    QApplication::setApplicationDisplayName(QStringLiteral("衔帧 Swooframe"));
    QApplication::setOrganizationName(QStringLiteral("Swooframe"));
    QApplication::setApplicationVersion(QStringLiteral(SWOOFRAME_VERSION));
    QApplication::setQuitOnLastWindowClosed(false);

    swooframe::app::LocalCrashDiagnostics diagnostics(QCoreApplication::applicationVersion());
    try {
        return runSwooframe(app, diagnostics);
    } catch (...) {
        (void)diagnostics.record(std::current_exception());
        return EXIT_FAILURE;
    }
}
