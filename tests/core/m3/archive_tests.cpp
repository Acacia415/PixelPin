#include <gtest/gtest.h>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>

#include "swooframe/contracts/core_factories.hpp"
#include "swooframe/contracts/i_closed_pin_archive.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createPinArchiveStore;

class ArchiveTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(temp_.isValid());
        ASSERT_TRUE(QSqlDatabase::isDriverAvailable("QSQLITE"));
        qputenv("SWOOFRAME_DATA_DIR", temp_.path().toUtf8());
    }
    void TearDown() override {
        if (old_.isNull()) qunsetenv("SWOOFRAME_DATA_DIR");
        else qputenv("SWOOFRAME_DATA_DIR", old_);
    }
    const QByteArray old_ = qgetenv("SWOOFRAME_DATA_DIR");
    const QTemporaryDir temp_{QDir::temp().filePath("swooframe-m3-XXXXXX")};
};

PinArchiveItem samplePin(std::string group = "default") {
    PinArchiveItem item;
    item.groupId = std::move(group);
    item.title = "Swooframe";
    item.screenBounds = {-420, 32, 130, 90};
    item.scale = 1.5;
    item.opacityPercent = 67;
    item.rotationDeg = 90;
    item.topmost = false;
    item.thumbnailCollapsed = true;
    item.createdAtEpochMs = 1796850000000;
    item.image = ImageBuffer(8, 10);
    item.image.fillRgba(20, 60, 95, 128);
    return item;
}

TEST_F(ArchiveTest, PersistsDisplayPixelsAndTheCompleteThumbnailState) {
    const auto archive = createPinArchiveStore();
    auto pin = samplePin();
    pin.windowPosition = PixelPoint{-434, 18};
    pin.devicePixelRatio = 1.5;
    pin.locked = true;
    pin.textSelectable = false;
    pin.imageTransformed = true;
    pin.flipHorizontal = true;
    pin.thumbnail = PinArchiveThumbnail{{0.25, 1.5, 6.0, 7.25}, 53, 42, 0.75, PixelPoint{-501, 4}, true};
    pin.displayImage = ImageBuffer(pin.image.width(), pin.image.height());
    pin.displayImage.fillRgba(50, 25, 75, 130);
    const auto id = archive->savePin(pin);
    ASSERT_FALSE(id.empty());
    const auto records = archive->loadGroupPins("default");
    ASSERT_EQ(records.size(), 1u);
    const auto& restored = records.front();
    EXPECT_EQ(restored.windowPosition, pin.windowPosition);
    EXPECT_EQ(restored.devicePixelRatio, pin.devicePixelRatio);
    EXPECT_EQ(restored.locked, pin.locked);
    EXPECT_EQ(restored.textSelectable, pin.textSelectable);
    EXPECT_EQ(restored.imageTransformed, pin.imageTransformed);
    EXPECT_EQ(restored.flipHorizontal, pin.flipHorizontal);
    ASSERT_TRUE(restored.thumbnail);
    EXPECT_EQ(restored.thumbnail->sourceRect, pin.thumbnail->sourceRect);
    EXPECT_EQ(restored.thumbnail->normalPosition, pin.thumbnail->normalPosition);
    EXPECT_EQ(restored.thumbnail->normalScale, pin.thumbnail->normalScale);
    EXPECT_TRUE(std::ranges::equal(restored.image.bytes(), pin.image.bytes()));
    EXPECT_TRUE(std::ranges::equal(restored.displayImage.bytes(), pin.displayImage.bytes()));
    pin.id = id;
    pin.displayImage = {};
    ASSERT_EQ(archive->savePin(pin), id);
    EXPECT_TRUE(archive->loadGroupPins("default").front().displayImage.empty());
}

TEST_F(ArchiveTest, ClosedIndexListsMetadataWithoutReadingPixelsAndRejectsStaleRestores) {
    const auto store = createPinArchiveStore();
    const auto* index = dynamic_cast<const IClosedPinArchive*>(store.get());
    ASSERT_NE(index, nullptr);
    ASSERT_TRUE(store->upsertGroup({"work", "Work", false}));

    auto withDisplay = samplePin("work");
    withDisplay.id = "work-closed";
    withDisplay.closedAtEpochNs = 1900;
    withDisplay.displayImage = ImageBuffer(withDisplay.image.width(), withDisplay.image.height());
    withDisplay.displayImage.fillRgba(50, 25, 75, 130);
    ASSERT_EQ(store->savePin(withDisplay), withDisplay.id);
    auto unreadable = samplePin();
    unreadable.id = "damaged-payload";
    unreadable.closedAtEpochNs = 1700;
    ASSERT_EQ(store->savePin(unreadable), unreadable.id);
    ASSERT_FALSE(store->savePin(samplePin("work")).empty());

    const auto connectionName = QStringLiteral("closed-index-fixture");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connectionName);
        db.setDatabaseName(temp_.filePath("pin-history.sqlite3"));
        ASSERT_TRUE(db.open());
        QSqlQuery query(db);
        ASSERT_TRUE(query.exec("UPDATE pins SET image=X'012345' WHERE key='damaged-payload'"));
    }
    QSqlDatabase::removeDatabase(connectionName);

    const auto closed = index->listClosedPins();
    ASSERT_EQ(closed.size(), 2u);
    EXPECT_EQ(closed[0].id, withDisplay.id);
    EXPECT_EQ(closed[1].id, unreadable.id);
    EXPECT_EQ(closed[1].title, unreadable.title);
    EXPECT_EQ(index->listClosedPins("work").size(), 1u);
    EXPECT_FALSE(index->readClosedPin(closed[1]).has_value());
    EXPECT_TRUE(index->readClosedPinThumbnailSource(closed[1]).empty());
    const auto restored = index->readClosedPin(closed[0]);
    ASSERT_TRUE(restored);
    EXPECT_TRUE(std::ranges::equal(restored->displayImage.bytes(), withDisplay.displayImage.bytes()));
    EXPECT_TRUE(std::ranges::equal(index->readClosedPinThumbnailSource(closed[0]).bytes(), withDisplay.image.bytes()));
    withDisplay.closedAtEpochNs = 2000;
    ASSERT_EQ(store->savePin(withDisplay), withDisplay.id);
    EXPECT_FALSE(index->readClosedPin(closed[0]).has_value());
    EXPECT_TRUE(index->readClosedPinThumbnailSource(closed[0]).empty());
}

TEST_F(ArchiveTest, PersistsGroupsImagesAndMetadataAcrossInstances) {
    auto writer = createPinArchiveStore();
    ASSERT_EQ(writer->listGroups().size(), 1u);
    ASSERT_TRUE(writer->upsertGroup({"work", " Work ", true, 1796850000000}));
    EXPECT_FALSE(writer->upsertGroup({"duplicate", "work", true}));
    auto pin = samplePin("work");
    const auto id = writer->savePin(pin);
    ASSERT_FALSE(id.empty());
    ASSERT_TRUE(writer->savePin(samplePin("missing")).empty());
    writer.reset();

    const auto reader = createPinArchiveStore();
    const auto groups = reader->listGroups();
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_FALSE(groups[0].active);
    EXPECT_TRUE(groups[1].active);
    EXPECT_EQ(groups[1].name, "Work");
    EXPECT_EQ(groups[1].updatedAtEpochMs, 1796850000000);
    auto pins = reader->loadGroupPins("work");
    ASSERT_EQ(pins.size(), 1u);
    const auto& restored = pins.front();
    EXPECT_EQ(restored.id, id);
    EXPECT_EQ(restored.title, pin.title);
    EXPECT_EQ(restored.screenBounds, pin.screenBounds);
    EXPECT_DOUBLE_EQ(restored.scale, pin.scale);
    EXPECT_EQ(restored.rotationDeg, pin.rotationDeg);
    EXPECT_EQ(restored.opacityPercent, pin.opacityPercent);
    EXPECT_EQ(restored.topmost, pin.topmost);
    EXPECT_EQ(restored.thumbnailCollapsed, pin.thumbnailCollapsed);
    EXPECT_EQ(restored.createdAtEpochMs, pin.createdAtEpochMs);
    EXPECT_TRUE(std::ranges::equal(restored.image.bytes(), pin.image.bytes()));
    EXPECT_TRUE(reader->loadGroupPins("default").empty());

    pin.id = id;
    pin.groupId = "default";
    ASSERT_EQ(reader->savePin(pin), id);
    EXPECT_TRUE(reader->loadGroupPins("work").empty());
    ASSERT_EQ(reader->loadGroupPins("default").size(), 1u);
    EXPECT_FALSE(reader->deleteGroup("default"));
    ASSERT_TRUE(reader->deleteGroup("work"));
    EXPECT_TRUE(reader->listGroups().front().active);
    ASSERT_TRUE(reader->removePin(id));
    EXPECT_TRUE(reader->savePin(pin).empty());
}

TEST_F(ArchiveTest, GroupDeletionDropsItsPinsAndBlocksStaleSaves) {
    const auto store = createPinArchiveStore();
    ASSERT_TRUE(store->upsertGroup({"archive", "Archive", true}));
    auto pin = samplePin("archive");
    pin.id = store->savePin(pin);
    ASSERT_FALSE(pin.id.empty());
    ASSERT_TRUE(store->deleteGroup("archive"));
    ASSERT_TRUE(store->upsertGroup({"archive", "Archive", false}));
    EXPECT_TRUE(store->loadGroupPins("archive").empty());
    EXPECT_TRUE(store->savePin(pin).empty());
    EXPECT_TRUE(store->listGroups().front().active);
}

TEST_F(ArchiveTest, MovesAndClearsPinGroupsWithoutLosingOtherGroups) {
    const auto store = createPinArchiveStore();
    ASSERT_TRUE(store->upsertGroup({"work", "Work", true}));
    ASSERT_TRUE(store->upsertGroup({"review", "Review", false}));
    auto open = samplePin("work");
    open.id = store->savePin(open);
    ASSERT_FALSE(open.id.empty());
    auto closed = samplePin("work");
    closed.closedAtEpochNs = 1796850000000000000ll;
    closed.id = store->savePin(closed);
    ASSERT_FALSE(closed.id.empty());
    auto defaultPin = samplePin();
    defaultPin.id = store->savePin(defaultPin);
    ASSERT_FALSE(defaultPin.id.empty());

    EXPECT_FALSE(store->deleteGroup("work", std::string("missing")));
    EXPECT_FALSE(store->deleteGroup("work", std::string("work")));
    EXPECT_FALSE(store->assignPinToGroup(open.id, "missing"));
    ASSERT_TRUE(store->assignPinToGroup(closed.id, "review"));
    ASSERT_TRUE(store->deleteGroup("work", std::string("review")));
    const auto groups = store->listGroups();
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups.back().id, "review");
    EXPECT_TRUE(groups.back().active);
    const auto moved = store->loadGroupPins("review");
    EXPECT_EQ(moved.size(), 2u);
    EXPECT_EQ(store->loadGroupPins("review", false).size(), 1u);
    EXPECT_EQ(store->loadGroupPins("default").size(), 1u);

    ASSERT_TRUE(store->clearGroup("review"));
    EXPECT_TRUE(store->loadGroupPins("review").empty());
    EXPECT_NE(store->listGroups().back().id, "work");
    EXPECT_TRUE(store->loadGroupPins("default").front().id == defaultPin.id);
    open.groupId = "review";
    EXPECT_TRUE(store->savePin(open).empty());
    EXPECT_FALSE(store->assignPinToGroup(closed.id, "default"));
}

TEST_F(ArchiveTest, ReadsExistingPythonPinAndKeepsItsCreatedTimestamp) {
    const auto image = samplePin().image;
    const auto bytes = swooframe::core::createImageCodec()->encode(image);
    const QByteArray png(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
    const auto dbName = QStringLiteral("legacy-fixture");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", dbName);
        db.setDatabaseName(temp_.filePath("pin-history.sqlite3"));
        ASSERT_TRUE(db.open()) << db.lastError().text().toStdString();
        QSqlQuery query(db);
        ASSERT_TRUE(query.exec("CREATE TABLE pins (key TEXT PRIMARY KEY, created INTEGER NOT NULL, closed INTEGER, metadata TEXT NOT NULL, pixels TEXT NOT NULL, image BLOB NOT NULL, display BLOB)"));
        ASSERT_TRUE(query.prepare("INSERT INTO pins VALUES ('legacy', 1796850000000000000, 1796850001000000000, ?, 'legacy', ?, ?)"));
        query.addBindValue(QStringLiteral(R"({"version":1,"pos":[-25,12],"zoom":2,"opacity":0.8,"top":true,
            "locked":true,"thumbnail":false,"normal_zoom":2,"thumb_rect":[0,0,0,0],"thumb_size":[80,80],"dpr":2,"title":"old pin"})"));
        query.addBindValue(png);
        query.addBindValue(png);
        ASSERT_TRUE(query.exec()) << query.lastError().text().toStdString();
    }
    QSqlDatabase::removeDatabase(dbName);

    const auto store = createPinArchiveStore();
    auto pins = store->loadGroupPins("default");
    ASSERT_EQ(pins.size(), 1u);
    EXPECT_EQ(pins[0].screenBounds, (PixelRect{-25, 12, 8, 10}));
    EXPECT_EQ(pins[0].opacityPercent, 80);
    EXPECT_EQ(pins[0].createdAtEpochMs, 1796850000000);
    ASSERT_TRUE(pins[0].closedAtEpochNs.has_value());
    EXPECT_EQ(*pins[0].closedAtEpochNs, 1796850001000000000);
    EXPECT_TRUE(store->loadGroupPins("default", false).empty());
    pins[0].title = "renamed";
    pins[0].createdAtEpochMs = 1896850000000;
    ASSERT_EQ(store->savePin(pins[0]), "legacy");
    const auto updated = store->loadGroupPins("default");
    ASSERT_EQ(updated.size(), 1u);
    EXPECT_EQ(updated[0].createdAtEpochMs, 1796850000000);
    EXPECT_EQ(updated[0].title, "renamed");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", dbName);
        db.setDatabaseName(temp_.filePath("pin-history.sqlite3"));
        ASSERT_TRUE(db.open());
        QSqlQuery query(db);
        ASSERT_TRUE(query.exec("SELECT closed, display FROM pins WHERE key='legacy'"));
        ASSERT_TRUE(query.next());
        EXPECT_EQ(query.value(0).toLongLong(), 1796850001000000000);
        EXPECT_EQ(query.value(1).toByteArray(), png);
    }
    QSqlDatabase::removeDatabase(dbName);
}

TEST_F(ArchiveTest, RepairsPreviousNativeCloseRecordsAndPreservesPythonOpenRecords) {
    const auto store = createPinArchiveStore();
    auto visible = samplePin();
    visible.id = "python-open";
    ASSERT_EQ(store->savePin(visible), visible.id);
    auto hidden = visible;
    hidden.id = "python-hidden";
    hidden.hidden = true;
    ASSERT_EQ(store->savePin(hidden), hidden.id);
    auto oldNative = visible;
    oldNative.id = "native-previous";
    ASSERT_EQ(store->savePin(oldNative), oldNative.id);

    const auto dbName = QStringLiteral("mixed-history-fixture");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", dbName);
        db.setDatabaseName(temp_.filePath("pin-history.sqlite3"));
        ASSERT_TRUE(db.open());
        QSqlQuery query(db);
        ASSERT_TRUE(query.exec("UPDATE pins SET pixels='f742:1:0' WHERE key LIKE 'python-%'"));
        ASSERT_TRUE(query.exec("UPDATE pins SET pixels='native:1234567890abcdef1234567890abcdef' WHERE key='native-previous'"));
        ASSERT_TRUE(query.exec("PRAGMA user_version=0"));
    }
    QSqlDatabase::removeDatabase(dbName);

    const auto startup = store->loadGroupPins("default", false);
    ASSERT_EQ(startup.size(), 2u);
    EXPECT_EQ(startup[0].id, hidden.id);
    EXPECT_TRUE(startup[0].hidden);
    EXPECT_EQ(startup[1].id, visible.id);
    EXPECT_FALSE(startup[1].hidden);
    const auto all = store->loadGroupPins("default");
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0].id, oldNative.id);
    ASSERT_TRUE(all[0].closedAtEpochNs.has_value());
    EXPECT_EQ(*all[0].closedAtEpochNs, oldNative.createdAtEpochMs * 1'000'000);

    auto reopened = all[0];
    reopened.closedAtEpochNs.reset();
    ASSERT_EQ(store->savePin(reopened), reopened.id);
    EXPECT_EQ(store->loadGroupPins("default", false).size(), 3u);
}

TEST_F(ArchiveTest, CaptureAreasDeduplicateAndKeepMostRecentOnRestart) {
    auto writer = createPinArchiveStore();
    writer->recordCaptureArea({-600, 30, 24, 50}, 2);
    writer->recordCaptureArea({-450, 42, 64, 60}, 2);
    writer->recordCaptureArea({-450, 42, 64, 60}, 2);
    writer->recordCaptureArea({70, -600, 12, 8}, 2);
    writer->recordCaptureArea({INT32_MAX, 0, 2, 3}, 2);
    writer->recordCaptureArea({20, 32, 2, 3}, 0);
    writer.reset();
    const auto reader = createPinArchiveStore();
    ASSERT_EQ(reader->recentCaptureAreas(), (std::vector<PixelRect>{{-450, 42, 64, 60}, {70, -600, 12, 8}}));
    EXPECT_TRUE(QFile::exists(temp_.filePath("history_areas.json")));
    reader->trimCaptureAreas(1);
    EXPECT_EQ(reader->recentCaptureAreas(), (std::vector<PixelRect>{{70, -600, 12, 8}}));
    reader->trimCaptureAreas(0);
    EXPECT_TRUE(createPinArchiveStore()->recentCaptureAreas().empty());
}

TEST_F(ArchiveTest, RestoresPythonScreenshotHistoryAndPersistsBoundedNativeEntries) {
    const QDir directory(temp_.filePath("screenshot_history"));
    ASSERT_TRUE(QDir().mkpath(directory.path()));
    QImage frame(40, 28, QImage::Format_RGBA8888);
    frame.fill(QColor(21, 87, 125, 220));
    ASSERT_TRUE(frame.save(directory.filePath("legacy.png"), "PNG"));
    QFile index(directory.filePath("index.json"));
    ASSERT_TRUE(index.open(QIODevice::WriteOnly));
    ASSERT_GT(index.write(R"({"version":1,"items":[
      {"key":"1796000000000_legacy","dx":9,"dy":8,"width":18,"height":12,"frame_dx":3,"frame_dy":5,
       "frame_width":40,"frame_height":28,"image_file":"legacy.png"},
      {"key":"incorrect-file","dx":0,"dy":0,"width":4,"height":4,"frame_dx":0,"frame_dy":0,
       "frame_width":4,"frame_height":4,"image_file":"index.json"}
    ]})"), 0);
    index.close();

    const auto archive = createPinArchiveStore();
    const auto entries = archive->listScreenshots();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries.front().key, "1796000000000_legacy");
    EXPECT_EQ(entries.front().selection, (PixelRect{9, 8, 18, 12}));
    EXPECT_EQ(entries.front().frameBounds, (PixelRect{3, 5, 40, 28}));
    const auto image = archive->readScreenshotFrame(entries.front());
    ASSERT_EQ(image.width(), 40);
    EXPECT_EQ(image.height(), 28);
    EXPECT_EQ(image.data()[0], 21);
    EXPECT_EQ(image.data()[3], 220);
    EXPECT_TRUE(archive->listScreenshots(0).empty());
    EXPECT_FALSE(archive->recordScreenshot(image, {-100, 5, 40, 28}, {-90, 10, 10, 10}, {-120, 0}, 0));

    ASSERT_TRUE(archive->recordScreenshot(image, {-100, 5, 40, 28}, {-90, 10, 10, 10}, {-120, 0}, 1));
    EXPECT_FALSE(QFile::exists(directory.filePath("legacy.png")));
    const auto reopened = createPinArchiveStore();
    const auto recent = reopened->listScreenshots();
    ASSERT_EQ(recent.size(), 1u);
    EXPECT_EQ(recent.front().selection, (PixelRect{30, 10, 10, 10}));
    EXPECT_EQ(recent.front().frameBounds, (PixelRect{20, 5, 40, 28}));
    ASSERT_FALSE(reopened->readScreenshotFrame(recent.front()).empty());
    EXPECT_TRUE(reopened->removeScreenshot(recent.front().key));
    EXPECT_TRUE(reopened->listScreenshots().empty());
    ASSERT_TRUE(reopened->recordScreenshot(image, {-100, 5, 40, 28}, {-90, 10, 10, 10}, {-120, 0}, 2));
    ASSERT_FALSE(directory.entryList({"*.png"}, QDir::Files).empty());
    reopened->trimScreenshots(0);
    EXPECT_TRUE(reopened->listScreenshots().empty());
    EXPECT_TRUE(directory.entryList({"*.png"}, QDir::Files).empty());

    ASSERT_TRUE(index.open(QIODevice::WriteOnly | QIODevice::Truncate));
    ASSERT_GT(index.write("damaged legacy archive"), 0);
    index.close();
    EXPECT_FALSE(reopened->recordScreenshot(image, {-100, 5, 40, 28}, {-90, 10, 10, 10}, {-120, 0}, 1));
    ASSERT_TRUE(index.open(QIODevice::ReadOnly));
    EXPECT_EQ(index.readAll(), "damaged legacy archive");
    EXPECT_TRUE(directory.entryList({"*.png"}, QDir::Files).empty());
}

TEST_F(ArchiveTest, LimitsClosedPinsAndKeepsReopenedAndActiveItems) {
    const auto store = createPinArchiveStore();
    auto pin = samplePin();
    pin.id = "active";
    ASSERT_EQ(store->savePin(pin), pin.id);
    for (int step = 0; step != 3; ++step) {
        pin.id = "closed-" + std::to_string(step);
        pin.closedAtEpochNs = 1796850000000000000ll + step;
        ASSERT_EQ(store->savePin(pin, 2), pin.id);
    }
    EXPECT_TRUE(store->hasClosedPins());
    const auto recent = store->loadGroupPins("default");
    ASSERT_EQ(recent.size(), 3u);
    EXPECT_EQ(recent[1].id, "closed-1");
    EXPECT_EQ(recent[2].id, "closed-2");

    pin.closedAtEpochNs.reset();
    ASSERT_EQ(store->savePin(pin, 2), pin.id);
    EXPECT_FALSE(store->discardClosedPin(pin.id, 1796850000000000002ll));
    store->trimClosedPins(0);
    EXPECT_FALSE(store->hasClosedPins());
    EXPECT_EQ(store->loadGroupPins("default", false).size(), 2u);

    pin.id = "corrupt-closed";
    pin.closedAtEpochNs = 1796850001000000000ll;
    ASSERT_EQ(store->savePin(pin), pin.id);
    const auto connection = QStringLiteral("pin-history-corruption");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(temp_.filePath("pin-history.sqlite3"));
        ASSERT_TRUE(db.open());
        QSqlQuery query(db);
        ASSERT_TRUE(query.exec("UPDATE pins SET image=x'00' WHERE key IN ('active','corrupt-closed')"));
    }
    QSqlDatabase::removeDatabase(connection);
    EXPECT_EQ(store->pruneInvalidClosedPins(), 1);
    EXPECT_FALSE(store->hasClosedPins());
    EXPECT_TRUE(store->savePin(pin).empty());
    pin.id = "active";
    pin.closedAtEpochNs.reset();
    EXPECT_EQ(store->savePin(pin), "active");
}

}  // namespace
