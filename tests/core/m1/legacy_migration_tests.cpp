#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "swooframe/contracts/core_factories.hpp"

namespace {

class LegacyMigration : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(temp.isValid());
        qputenv("LOCALAPPDATA", temp.path().toUtf8());
        qunsetenv("SWOOFRAME_DATA_DIR");
        ASSERT_TRUE(QDir().mkpath(temp.filePath("PixelPin/data/updates")));
    }

    void TearDown() override {
        if (local.isNull()) qunsetenv("LOCALAPPDATA");
        else qputenv("LOCALAPPDATA", local);
        if (data.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", data);
    }

    void put(const QString& name, const QByteArray& bytes) {
        QFile file(temp.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_EQ(file.write(bytes), bytes.size());
    }

    QByteArray read(const QString& name) {
        QFile file(temp.filePath(name));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        return file.readAll();
    }

    const QByteArray local = qgetenv("LOCALAPPDATA");
    const QByteArray data = qgetenv("SWOOFRAME_DATA_DIR");
    QTemporaryDir temp;
};

TEST_F(LegacyMigration, InheritsOnceWithoutMovingDataOrStagedUpdates) {
    const QByteArray settings = R"({"capture_hotkey":"F8","pin_hotkey":"","delay_capture_hotkey":"Alt+1",)"
                                R"("save_manual_template":"PixelPin_$yyyy-MM-dd_HH-mm-ss$.png","extra":47})";
    put("PixelPin/data/settings.json", settings);
    put("PixelPin/data/pin-history.sqlite3", "history");
    put("PixelPin/data/updates/package.exe", "ignore");
    auto store = swooframe::core::createSettingsStore();
    ASSERT_TRUE(store->load().ok);
    EXPECT_EQ(store->current().capture_hotkey, "F8");
    EXPECT_EQ(store->current().pin_hotkey, "");
    EXPECT_EQ(store->current().save_manual_template, store->defaults().save_manual_template);
    EXPECT_EQ(read("Swooframe/data/pin-history.sqlite3"), "history");
    EXPECT_FALSE(QFile::exists(temp.filePath("Swooframe/data/updates/package.exe")));
    auto changed = store->current();
    changed.capture_hotkey = "F9";
    changed.save_manual_template = "custom_$yyyy$.png";
    ASSERT_TRUE(store->save(changed).ok);
    ASSERT_TRUE(store->load().ok);
    EXPECT_EQ(store->current().capture_hotkey, "F9");
    EXPECT_EQ(store->current().save_manual_template, changed.save_manual_template);
    EXPECT_EQ(read("PixelPin/data/settings.json"), settings);
    EXPECT_EQ(QJsonDocument::fromJson(read("Swooframe/data/settings.json")).object().value("extra").toInt(), 47);
}

TEST_F(LegacyMigration, ExplicitStorageWinsAndOldBackupsExportWithTheNewSchema) {
    put("PixelPin/data/settings.json", R"({"capture_hotkey":"F8"})");
    qputenv("SWOOFRAME_DATA_DIR", temp.filePath("custom").toUtf8());
    auto store = swooframe::core::createSettingsStore();
    ASSERT_TRUE(store->load().ok);
    EXPECT_EQ(store->current().capture_hotkey, store->defaults().capture_hotkey);
    EXPECT_FALSE(QFile::exists(temp.filePath("Swooframe/data")));
    const auto path = temp.filePath("backup.json").toStdWString();
    put("backup.json", R"({"schema":"pixelpin-settings","version":1,"settings":{"capture_hotkey":"F7"}})");
    ASSERT_TRUE(store->importPixconf(path).ok);
    EXPECT_EQ(store->current().capture_hotkey, "F7");
    ASSERT_TRUE(store->exportPixconf(path).ok);
    EXPECT_EQ(QJsonDocument::fromJson(read("backup.json")).object().value("schema").toString(), QStringLiteral("swooframe-settings"));
    put("backup.json", R"({"schema":"pixelpin-settings","version":2,"settings":{}})");
    EXPECT_FALSE(store->importPixconf(path).ok);
}

}  // namespace
