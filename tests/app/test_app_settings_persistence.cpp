#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QTemporaryDir>
#include <QtTest>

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
