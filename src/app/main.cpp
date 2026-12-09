#include <filesystem>

#include <QApplication>
#include <QSslSocket>
#include <QStringList>

#include "app_controller.hpp"
#include "service_registry.hpp"
#include "single_instance_ipc.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("PixelPin"));
    QApplication::setOrganizationName(QStringLiteral("PixelPin"));
    QApplication::setApplicationVersion(QStringLiteral("2.0.0"));
    QApplication::setQuitOnLastWindowClosed(false);

    const QStringList args = QCoreApplication::arguments();
    auto services = pixelpin::app::ServiceRegistry::createDefault();

    if (services.updater) {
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
        pixelpin::app::AppController controller(std::move(services));
        const bool trayReady = controller.initializeTray(false);
        const QImage preview = controller.capturePrimaryPreview();
        return (trayReady && !controller.appIcon().isNull() && !preview.isNull()) ? 0 : 3;
    }

    pixelpin::app::SingleInstanceIpc ipc(QStringLiteral("PixelPinNative_DefaultInstance"));
    if (!ipc.acquirePrimary()) {
        (void)ipc.sendArgumentsToPrimary(args.mid(1));
        return 0;
    }

    pixelpin::app::AppController controller(std::move(services));
    app.setWindowIcon(controller.appIcon());
    controller.initializeTray(true);
    controller.handleCliArguments(args.mid(1));

    QObject::connect(&ipc, &pixelpin::app::SingleInstanceIpc::secondaryArgumentsReceived,
                     &controller, &pixelpin::app::AppController::handleCliArguments);

    return app.exec();
}
