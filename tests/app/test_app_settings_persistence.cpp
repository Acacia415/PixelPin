#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QtTest>

#include "../core/a7/local_http_server.hpp"
#include "app/service_registry.hpp"
#include "pixelpin/contracts/core_factories.hpp"
#include "ui/settings/settings_dialog_shell.hpp"

using namespace pixelpin;

class AppSettingsPersistenceTest final : public QObject {
    Q_OBJECT

    const QByteArray originalData_ = qgetenv("PIXELPIN_DATA_DIR");
    std::unique_ptr<QTemporaryDir> data_;
    std::unique_ptr<contracts::ISettingsStore> store_;

    QByteArray fileBytes(const QString& name = QStringLiteral("settings.json")) const {
        QFile file(data_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

    bool diskValue() const {
        return QJsonDocument::fromJson(fileBytes()).object().value("shortcuts_disabled").toBool();
    }

private slots:
    void init() {
        data_ = std::make_unique<QTemporaryDir>();
        QVERIFY(data_->isValid());
        qputenv("PIXELPIN_DATA_DIR", data_->path().toUtf8());
        store_ = core::createSettingsStore();
    }

    void cleanup() {
        store_.reset();
        data_.reset();
        if (originalData_.isNull()) qunsetenv("PIXELPIN_DATA_DIR");
        else qputenv("PIXELPIN_DATA_DIR", originalData_);
    }

    void closePersistsLiveEdits_data() {
        QTest::addColumn<int>("method");
        QTest::newRow("window-close") << 0;
        QTest::newRow("escape") << 1;
        QTest::newRow("accept") << 2;
        QTest::newRow("shutdown") << 3;
    }

    void closePersistsLiveEdits() {
        QFETCH(int, method);
        QVERIFY(store_->save({}).ok);
        const auto original = fileBytes();
        {
            ui::SettingsDialogShell dialog(store_->current(), store_.get());
            dialog.show();
            auto* check = dialog.fieldControl<QCheckBox>("shortcuts_disabled");
            QVERIFY(check);
            QSignalSpy changes(&dialog, &ui::SettingsDialogShell::settingsChanged);
            check->click();
            QCOMPARE(changes.size(), 1);
            QVERIFY(store_->current().shortcuts_disabled);
            QCOMPARE(fileBytes(), original);
            if (method == 0) QVERIFY(dialog.close());
            if (method == 1) QTest::keyClick(&dialog, Qt::Key_Escape);
            if (method == 2) dialog.accept();
            if (method != 3) {
                QVERIFY(!dialog.isVisible());
                QVERIFY(diskValue());
            }
        }
        QVERIFY(diskValue());
    }

    void focusedEditPersistsOnClose_data() {
        QTest::addColumn<int>("method");
        QTest::newRow("window-close") << 0;
        QTest::newRow("escape") << 1;
        QTest::newRow("accept") << 2;
    }

    void focusedEditPersistsOnClose() {
        QFETCH(int, method);
        auto settings = store_->defaults();
        settings.translate_provider = "ai";
        settings.ai_model = "original";
        QVERIFY(store_->save(settings).ok);
        const auto original = fileBytes();
        ui::SettingsDialogShell dialog(settings, store_.get());
        auto* field = dialog.fieldControl<QLineEdit>("ai_model");
        QVERIFY(field);
        dialog.show();
        for (int page = 0; page < dialog.pageCount() && !field->isVisible(); ++page)
            dialog.setCurrentPageIndex(page);
        QVERIFY(field->isVisible());
        dialog.activateWindow();
        field->setFocus();
        QTRY_VERIFY(field->hasFocus());
        field->selectAll();
        QTest::keyClicks(field, "edited");
        QCOMPARE(store_->current().ai_model, std::string("original"));
        QCOMPARE(fileBytes(), original);
        if (method == 0) QVERIFY(dialog.close());
        if (method == 1) QTest::keyClick(field, Qt::Key_Escape);
        if (method == 2) dialog.accept();
        QVERIFY(!dialog.isVisible());
        QCOMPARE(store_->current().ai_model, std::string("edited"));
        const auto reader = core::createSettingsStore();
        QVERIFY(reader->load().ok);
        QCOMPARE(reader->current().ai_model, std::string("edited"));
    }

#if defined(PIXELPIN_HAS_CORE_AITOOLBOX)
    void recognitionUsesTheEditedModelBeforeTheSettingsWindowCloses() {
        QStringList requested;
        LocalHttpServer server([&](QTcpSocket& socket, const TestRequest& request) {
            requested.append(request.json().value("model").toString());
            LocalHttpServer::send(socket, LocalHttpServer::reply(QStringLiteral("fixture")));
        });
        auto services = app::ServiceRegistry::createDefault(false);
        auto settings = services.settings->defaults();
        settings.translate_provider = "ai";
        settings.ai_api_base_url = server.url();
        settings.ai_api_key = "fixture";
        settings.ai_model = "original";
        settings.ai_use_vision = true;
        QVERIFY(services.settings->save(settings).ok);
        const auto original = fileBytes();
        ui::SettingsDialogShell dialog(settings, services.settings.get());
        dialog.show();
        auto* model = dialog.fieldControl<QLineEdit>("ai_model");
        QVERIFY(model);
        model->setText(QStringLiteral("edited"));
        QVERIFY(QMetaObject::invokeMethod(model, "editingFinished"));
        QCOMPARE(services.settings->current().ai_model, std::string("edited"));
        contracts::ImageBuffer frame(128, 64);
        frame.fillRgba(255, 255, 255);
        QVERIFY(services.aiToolbox->recognizeDocument(frame).ok);
        QCOMPARE(requested, QStringList{QStringLiteral("edited")});
        QCOMPARE(fileBytes(), original);
        QVERIFY(dialog.close());
        QVERIFY(store_->load().ok);
        QCOMPARE(store_->current().ai_model, std::string("edited"));
    }
#endif

    void failedCloseLeavesWindowAndDraftAvailableForRetry() {
        QDir folder(data_->path());
        QVERIFY(folder.mkdir("settings.json"));
        ui::SettingsDialogShell dialog(store_->current(), store_.get());
        dialog.show();
        auto* check = dialog.fieldControl<QCheckBox>("shortcuts_disabled");
        QVERIFY(check);
        check->click();
        QVERIFY(!dialog.close());
        QVERIFY(dialog.isVisible());
        QVERIFY(dialog.connectivityStatusLabel()->text().startsWith(QStringLiteral("设置未保存：")));
        QVERIFY(check->isChecked());
        QVERIFY(store_->current().shortcuts_disabled);
        QVERIFY(folder.rmdir("settings.json"));
        QVERIFY(dialog.close());
        QVERIFY(diskValue());
    }

    void importAndRestoreUseTheOpenDialogValuesUntilClose() {
        QVERIFY(store_->save({}).ok);
        const auto original = fileBytes();
        ui::SettingsDialogShell dialog(store_->current(), store_.get());
        dialog.show();
        auto* check = dialog.fieldControl<QCheckBox>("shortcuts_disabled");
        QVERIFY(check);
        check->click();
        const auto path = data_->filePath("profile.json");
        QFile profile(path);
        QVERIFY(profile.open(QIODevice::WriteOnly));
        profile.write(R"({"schema":"pixelpin-settings","version":1,"settings":{"shortcuts_disabled":false}})");
        profile.close();
        QSignalSpy changes(&dialog, &ui::SettingsDialogShell::settingsChanged);
        QVERIFY(dialog.importPixconfFile(path));
        QVERIFY(!check->isChecked());
        QCOMPARE(fileBytes(), original);
        QCOMPARE(changes.size(), 1);
        QVERIFY(dialog.importPixconfFile(data_->filePath("settings-before-import.json")));
        QVERIFY(check->isChecked());
        QCOMPARE(fileBytes(), original);
        QCOMPARE(changes.size(), 2);
        QVERIFY(dialog.close());
        QVERIFY(diskValue());
    }
};

QTEST_MAIN(AppSettingsPersistenceTest)
#include "test_app_settings_persistence.moc"
