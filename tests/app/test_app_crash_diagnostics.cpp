#include <stdexcept>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "local_crash_diagnostics.hpp"
#include "swooframe/fakes/fake_settings_store.hpp"

class AppCrashDiagnosticsTest final : public QObject {
    Q_OBJECT

private slots:
    void storesOnlyLocalNonSensitiveDiagnosticsWhenEnabled() {
        const QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto previous = qgetenv("SWOOFRAME_DATA_DIR");
        const auto restore = qScopeGuard([previous] {
            if (previous.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
            else qputenv("SWOOFRAME_DATA_DIR", previous);
        });
        qputenv("SWOOFRAME_DATA_DIR", data.path().toUtf8());
        swooframe::fakes::FakeSettingsStore store;
        swooframe::app::LocalCrashDiagnostics diagnostics(QStringLiteral("2.0.0"));
        const std::string sensitive = "secret-value from a private screenshot";
        const auto error = std::make_exception_ptr(std::invalid_argument(sensitive));
        const QDir reports(data.filePath(QStringLiteral("crash_reports")));

        diagnostics.configure(&store, false);
        QVERIFY(diagnostics.record(error).isEmpty());
        QVERIFY(!reports.exists());
        diagnostics.configure(&store, true);
        const auto first = diagnostics.record(error);
        QVERIFY(!first.isEmpty());
        QFile file(first);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        file.close();
        QVERIFY(!bytes.contains(QByteArray::fromStdString(sensitive)));
        const auto report = QJsonDocument::fromJson(bytes).object();
        QCOMPARE(report.value("schema").toString(), QStringLiteral("swooframe-local-crash-report"));
        QCOMPARE(report.value("exception_type").toString(), QStringLiteral("std::invalid_argument"));
        QCOMPARE(report.value("app_version").toString(), QStringLiteral("2.0.0"));
        QVERIFY(!report.value("timestamp_utc").toString().isEmpty());

        QFile unrelated(reports.filePath(QStringLiteral("user-note.txt")));
        QVERIFY(unrelated.open(QIODevice::WriteOnly));
        QVERIFY(unrelated.write("keep") > 0);
        unrelated.close();
        for (int count = 0; count < 12; ++count) {
            const auto newest = diagnostics.record(error);
            QVERIFY(QFile::exists(newest));
        }
        QCOMPARE(reports.entryList({QStringLiteral("crash-*.json")}, QDir::Files).size(), 10);
        QVERIFY(unrelated.exists());
        diagnostics.configure(&store, false);
        QVERIFY(diagnostics.record(error).isEmpty());
    }
};

QTEST_GUILESS_MAIN(AppCrashDiagnosticsTest)
#include "test_app_crash_diagnostics.moc"
