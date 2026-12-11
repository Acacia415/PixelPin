#include <algorithm>

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <QFile>
#include <QMimeData>
#include <QPointer>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include "app/app_controller.hpp"
#include "app/service_registry.hpp"
#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_window.hpp"

using pixelpin::app::AppController;
using pixelpin::app::ServiceRegistry;
using pixelpin::ui::PinWindow;

class AppPinPayloadTest final : public QObject {
    Q_OBJECT

private slots:
    void pinMimeTypesFollowTheLegacyMask() {
        QMimeData mime;
        mime.setText(QStringLiteral("#336699"));
        const QImage color = pixelpin::ui::resolvePinMime(&mime, 8);
        QCOMPARE(color.size(), QSize(236, 144));
        QCOMPARE(color.pixelColor(32, 32), QColor("#336699"));
        const QImage literal = pixelpin::ui::resolvePinMime(&mime, 2);
        QVERIFY(!literal.isNull());
        QVERIFY(literal.size() != color.size());
        QVERIFY(pixelpin::ui::resolvePinMime(&mime, 1).isNull());

        mime.setText(QStringLiteral(R"($\frac{1}{2}+\theta^2$)"));
        const auto formula = pixelpin::ui::resolvePinMime(&mime, 16);
        QVERIFY(formula.width() >= 200);
        QVERIFY(formula.height() >= 78);
        QVERIFY(pixelpin::ui::resolvePinMime(&mime, 8).isNull());

        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-mime-file-XXXXXX")));
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(QStringLiteral("example.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("file contents"), 13);
        file.close();
        mime.setUrls({QUrl::fromLocalFile(file.fileName())});
        const QImage fileCard = pixelpin::ui::resolvePinMime(&mime, 4);
        QCOMPARE(fileCard.height(), 76);
        QVERIFY(fileCard.width() >= 240);
        QVERIFY(pixelpin::ui::resolvePinMime(&mime, 1).isNull());
    }

    void repeatAndReplacementUseTheInstalledSettings() {
        const QTemporaryDir dir(QDir::temp().filePath(QStringLiteral("pin-mime-app-XXXXXX")));
        QVERIFY(dir.isValid());
        const bool hadData = qEnvironmentVariableIsSet("PIXELPIN_DATA_DIR");
        const auto previous = qgetenv("PIXELPIN_DATA_DIR");
        const auto reset = qScopeGuard([&]() {
            if (hadData) qputenv("PIXELPIN_DATA_DIR", previous);
            else qunsetenv("PIXELPIN_DATA_DIR");
        });
        qputenv("PIXELPIN_DATA_DIR", dir.path().toUtf8());
        AppController controller(ServiceRegistry::createDefault(false));
        controller.setInteractiveUiEnabled(true);
        auto cfg = controller.currentSettings();
        cfg.pin_default_text_selectable = false;
        cfg.pin_repeat_action = 1;
        cfg.pin_replace_action = 1;
        controller.applyUpdatedSettings(cfg);

        QImage image(80, 64, QImage::Format_RGBA8888);
        image.fill(Qt::red);
        QApplication::clipboard()->setImage(image);
        QPointer<PinWindow> source = controller.triggerPinAction();
        QVERIFY(source);
        QCOMPARE(controller.triggerPinAction(), source.data());
        QCOMPARE(controller.openPinCount(), std::size_t(1));

        cfg.pin_repeat_action = 0;
        controller.applyUpdatedSettings(cfg);
        QVERIFY(!controller.triggerPinAction());
        QCOMPARE(controller.openPinCount(), std::size_t(1));

        QMimeData incoming;
        incoming.setText(QStringLiteral("#336699"));
        const QPoint center = source->globalContentRect().center();
        const auto dropOnSource = [&]() {
            const QPoint local = source->contentRect().center();
            QDragEnterEvent enter(local, Qt::CopyAction, &incoming, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(source, &enter);
            QDropEvent drop(local, Qt::CopyAction, &incoming, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(source, &drop);
            return drop.isAccepted();
        };
        source->setLocked(true);
        QVERIFY(!dropOnSource());
        QCOMPARE(controller.openPinCount(), std::size_t(1));
        source->setLocked(false);
        QVERIFY(dropOnSource());
        QVERIFY(source.isNull() || source->isClosed());
        QCOMPARE(controller.openPinCount(), std::size_t(1));

        PinWindow* replacement = nullptr;
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* pin = qobject_cast<PinWindow*>(widget); pin && !pin->isClosed()) replacement = pin;
        }
        QVERIFY(replacement);
        QCOMPARE(replacement->exportImage(true).pixelColor(32, 32), QColor("#336699"));
        QVERIFY((replacement->globalContentRect().center() - center).manhattanLength() <= 2);
        const auto records = controller.services().pinArchive->loadGroupPins("default");
        QVERIFY(std::ranges::any_of(records, [](const auto& item) { return item.closedAtEpochNs.has_value(); }));
    }
};

QTEST_MAIN(AppPinPayloadTest)
#include "test_app_pin_payload.moc"
