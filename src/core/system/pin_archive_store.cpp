#include "pin_archive_format.hpp"
#include "screenshot_history_store.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

#include "pixelpin/contracts/core_factories.hpp"

namespace pixelpin::core::archive {
namespace {

constexpr auto defaultGroup = "default";
constexpr qint64 nanosPerMillis = 1000000;
constexpr qsizetype maxImageBytes = 128 * 1024 * 1024;

QString idFor(const std::string& value) {
    const auto id = QString::fromStdString(value);
    return id.isEmpty() || id.size() > 256 || id.contains(QChar::Null) ? QString{} : id;
}

bool exec(QSqlQuery& query, const QString& sql, std::initializer_list<QVariant> parameters = {}) {
    if (!query.prepare(sql)) return false;
    for (const auto& value : parameters) query.addBindValue(value);
    return query.exec();
}

class ArchiveDatabase {
public:
    ArchiveDatabase(const StoragePolicyInfo& policy, bool create)
        : name_(QUuid::createUuid().toString(QUuid::Id128)) {
        const auto path = config::permittedPath(policy, policy.dataDirectory / "pin-history.sqlite3");
        if (path.empty() || (!create && !QFile::exists(config::fileName(path)))) return;
        for (auto suffix : {"-wal", "-shm", "-journal"}) {
            auto companion = path;
            companion += suffix;
            if (config::permittedPath(policy, companion).empty()) return;
        }
        if (create && !QDir().mkpath(config::fileName(path.parent_path()))) return;
        db = QSqlDatabase::addDatabase("QSQLITE", name_);
        db.setDatabaseName(config::fileName(path));
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=4000");
        ready = db.open() && initialize();
    }

    ~ArchiveDatabase() {
        if (QSqlDatabase::contains(name_)) {
            db.close();
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(name_);
        }
    }

    QSqlDatabase db;
    bool ready = false;

private:
    bool initialize() {
        QSqlQuery q(db);
        if (!q.exec("PRAGMA temp_store=MEMORY")) return false;
        if (db.tables().contains("pin_native_group_mtime")) return migrateCloseState(q);
        if (!q.exec("PRAGMA journal_mode=WAL")) return false;
        q.finish();
        if (!q.exec("BEGIN IMMEDIATE")) return false;
        return q.exec(R"(CREATE TABLE IF NOT EXISTS pins (
                            key TEXT PRIMARY KEY, created INTEGER NOT NULL, closed INTEGER, metadata TEXT NOT NULL,
                            pixels TEXT NOT NULL, image BLOB NOT NULL, display BLOB))") &&
               q.exec("CREATE INDEX IF NOT EXISTS pin_closed_idx ON pins (closed, key)") &&
               q.exec("CREATE TABLE IF NOT EXISTS discarded_pin_keys (key TEXT PRIMARY KEY)") &&
               q.exec(R"(CREATE TABLE IF NOT EXISTS pin_groups (
                            key TEXT PRIMARY KEY, name TEXT NOT NULL, folded_name TEXT NOT NULL UNIQUE,
                            position INTEGER NOT NULL))") &&
               q.exec("CREATE TABLE IF NOT EXISTS pin_group_members (pin_key TEXT PRIMARY KEY, group_key TEXT NOT NULL)") &&
               q.exec("CREATE INDEX IF NOT EXISTS pin_group_members_group ON pin_group_members(group_key)") &&
               q.exec("CREATE TABLE IF NOT EXISTS pin_group_active (id INTEGER PRIMARY KEY CHECK(id=1), group_key TEXT NOT NULL)") &&
               q.exec("CREATE TABLE IF NOT EXISTS pin_native_group_mtime (key TEXT PRIMARY KEY, updated_ms INTEGER NOT NULL)") &&
               q.exec("INSERT OR IGNORE INTO pin_groups VALUES ('default', 'Default', 'default', 0)") &&
               q.exec("INSERT OR IGNORE INTO pin_group_active VALUES (1, 'default')") &&
               q.exec("COMMIT") && migrateCloseState(q);
    }

    static bool migrateCloseState(QSqlQuery& q) {
        if (!q.exec("PRAGMA user_version") || !q.next()) return false;
        const bool migrated = q.value(0).toInt() >= 1;
        q.finish();
        // The previous native build wrote snapshots only on close and left closed NULL.
        return migrated || (q.exec("BEGIN IMMEDIATE") &&
            q.exec("UPDATE pins SET closed=created WHERE closed IS NULL AND pixels GLOB 'native:*'") &&
            q.exec("PRAGMA user_version=1") && q.exec("COMMIT"));
    }

    const QString name_;
};

bool trimClosedRecords(QSqlQuery& query, int limit) {
    const QString oldest = QStringLiteral("SELECT key FROM pins WHERE closed IS NOT NULL ORDER BY closed DESC, key DESC LIMIT -1 OFFSET ?");
    const int keep = std::clamp(limit, 0, maxHistoryCount);
    return exec(query, QStringLiteral("DELETE FROM pin_group_members WHERE pin_key IN (") + oldest + u')', {keep}) &&
           exec(query, QStringLiteral("DELETE FROM pins WHERE key IN (") + oldest + u')', {keep});
}

bool discardRecord(QSqlQuery& query, const QString& id, std::optional<int64_t> expectedClosed) {
    const auto closed = expectedClosed ? QVariant(qint64(*expectedClosed)) : QVariant();
    if (!query.exec("BEGIN IMMEDIATE")) return false;
    if (exec(query, "DELETE FROM pins WHERE key=? AND (? IS NULL OR closed=?)", {id, closed, closed}) &&
        query.numRowsAffected() == 1 && exec(query, "DELETE FROM pin_group_members WHERE pin_key=?", {id}) &&
        exec(query, "INSERT OR IGNORE INTO discarded_pin_keys VALUES (?)", {id}) && query.exec("COMMIT")) return true;
    query.exec("ROLLBACK");
    return false;
}

bool writeActive(QSqlQuery& query, const QString& group) {
    return exec(query, "UPDATE pin_group_active SET group_key=? WHERE id=1", {group});
}

QByteArray pngBytes(const IImageCodec& codec, const ImageBuffer& image) {
    const auto png = codec.encode(image, EncodedImageFormat::Png, 50);
    return {reinterpret_cast<const char*>(png.data()), static_cast<qsizetype>(png.size())};
}

std::optional<ImageBuffer> readImage(const IImageCodec& codec, const QByteArray& png) {
    if (png.isEmpty() || png.size() > maxImageBytes) return {};
    return codec.decode({reinterpret_cast<const uint8_t*>(png.constData()), static_cast<std::size_t>(png.size())});
}

bool samePixels(const ImageBuffer& a, const ImageBuffer& b) {
    if (a.width() != b.width() || a.height() != b.height()) return false;
    const auto rowBytes = static_cast<std::size_t>(a.width()) * 4;
    for (int y = 0; y < a.height(); ++y)
        if (std::memcmp(a.rowPtr(y), b.rowPtr(y), rowBytes) != 0) return false;
    return true;
}

bool usableBounds(PixelRect bounds) {
    return bounds.isValid() && int64_t(bounds.x) + bounds.width <= INT32_MAX &&
           int64_t(bounds.y) + bounds.height <= INT32_MAX;
}

class PinArchiveStore final : public IPinArchiveStore {
public:
    std::vector<PinGroup> listGroups() const override {
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return {PinGroup{}};
        QSqlQuery query(connection.db);
        if (!query.exec(R"(SELECT g.key, g.name, g.key=COALESCE(a.key, 'default'), COALESCE(t.updated_ms, 0)
            FROM pin_groups AS g
            LEFT JOIN pin_group_active AS active ON active.id=1
            LEFT JOIN pin_groups AS a ON a.key=active.group_key
            LEFT JOIN pin_native_group_mtime AS t ON g.key=t.key ORDER BY g.position, g.key)")) return {PinGroup{}};
        std::vector<PinGroup> groups;
        while (query.next()) groups.push_back({query.value(0).toString().toStdString(),
            query.value(1).toString().toStdString(), query.value(2).toBool(), query.value(3).toLongLong()});
        return groups;
    }

    bool upsertGroup(const PinGroup& group) override {
        const auto id = idFor(group.id);
        const auto name = QString::fromStdString(group.name).trimmed();
        if (id.isEmpty() || name.isEmpty() || name.toUcs4().size() > 128 || name.contains(QChar::Null)) return false;
        ArchiveDatabase connection(policy_, true);
        if (!connection.ready) return false;
        QSqlQuery query(connection.db);
        const auto updated = group.updatedAtEpochMs > 0 ? group.updatedAtEpochMs : QDateTime::currentMSecsSinceEpoch();
        if (!query.exec("BEGIN IMMEDIATE") ||
            !exec(query, R"(INSERT INTO pin_groups
                SELECT ?, ?, ?, COALESCE(MAX(position), -1)+1 FROM pin_groups
                WHERE true ON CONFLICT(key) DO UPDATE SET name=excluded.name, folded_name=excluded.folded_name)",
                {id, name, name.toCaseFolded()}) ||
            !exec(query, R"(INSERT INTO pin_native_group_mtime VALUES (?, ?)
                ON CONFLICT(key) DO UPDATE SET updated_ms=excluded.updated_ms)", {id, qint64(updated)})) return false;
        if (group.active) {
            if (!writeActive(query, id)) return false;
        } else if (!exec(query, "UPDATE pin_group_active SET group_key='default' WHERE group_key=?", {id})) {
            return false;
        }
        return query.exec("COMMIT");
    }

    bool deleteGroup(const std::string& groupId) override {
        const auto id = idFor(groupId);
        if (id.isEmpty() || id == defaultGroup) return false;
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return false;
        QSqlQuery query(connection.db);
        return query.exec("BEGIN IMMEDIATE") &&
               exec(query, "DELETE FROM pin_groups WHERE key=?", {id}) && query.numRowsAffected() == 1 &&
               exec(query, "INSERT OR IGNORE INTO discarded_pin_keys SELECT pin_key FROM pin_group_members WHERE group_key=?", {id}) &&
               exec(query, "DELETE FROM pins WHERE key IN (SELECT pin_key FROM pin_group_members WHERE group_key=?)", {id}) &&
               exec(query, "DELETE FROM pin_group_members WHERE group_key=?", {id}) &&
               exec(query, "DELETE FROM pin_native_group_mtime WHERE key=?", {id}) &&
               exec(query, "UPDATE pin_group_active SET group_key='default' WHERE group_key=?", {id}) &&
               query.exec("COMMIT");
    }

    std::string savePin(const PinArchiveItem& item, int32_t maxClosedHistory) override {
        const auto group = idFor(item.groupId);
        const auto id = item.id.empty() ? QUuid::createUuid().toString(QUuid::Id128) : idFor(item.id);
        const auto epoch = item.createdAtEpochMs > 0 ? item.createdAtEpochMs : QDateTime::currentMSecsSinceEpoch();
        if (group.isEmpty() || id.isEmpty() || item.image.empty() || !usableBounds(item.screenBounds) ||
            !(item.scale > 0 && item.scale <= 100) || item.opacityPercent < 0 || item.opacityPercent > 100 ||
            QString::fromStdString(item.title).toUcs4().size() > 4096 || epoch > INT64_MAX / nanosPerMillis) return {};
        const auto codec = createImageCodec();
        const auto png = pngBytes(*codec, item.image);
        if (png.isEmpty() || png.size() > maxImageBytes) return {};
        ArchiveDatabase connection(policy_, true);
        if (!connection.ready) return {};
        QSqlQuery query(connection.db);
        if (!query.exec("BEGIN IMMEDIATE") ||
            !exec(query, "SELECT 1 FROM pin_groups WHERE key=? AND NOT EXISTS(SELECT 1 FROM discarded_pin_keys WHERE key=?)",
                  {group, id}) || !query.next()) return {};
        QJsonObject prior;
        bool preserveDisplay = false;
        if (!exec(query, R"(SELECT metadata, CASE WHEN display IS NOT NULL AND length(image)<=? THEN image END
                            FROM pins WHERE key=?)", {qint64(maxImageBytes), id})) return {};
        if (query.next()) {
            prior = QJsonDocument::fromJson(query.value(0).toByteArray()).object();
            const auto previous = query.value(1).toByteArray();
            if (!previous.isEmpty()) {
                if (previous == png) preserveDisplay = true;
                else if (const auto decoded = readImage(*codec, previous)) preserveDisplay = samePixels(*decoded, item.image);
            }
        }
        const auto metadata = QString::fromUtf8(QJsonDocument(writePinMetadata(item, prior)).toJson(QJsonDocument::Compact));
        const auto closed = item.closedAtEpochNs ? QVariant(qint64(*item.closedAtEpochNs)) : QVariant();
        if (!exec(query, R"(INSERT INTO pins VALUES (?, ?, ?, ?, ?, ?, NULL)
            ON CONFLICT(key) DO UPDATE SET closed=excluded.closed, metadata=excluded.metadata, pixels=excluded.pixels,
            display=CASE WHEN ? THEN pins.display ELSE NULL END, image=excluded.image)",
            {id, qint64(epoch * nanosPerMillis), closed, metadata, "native-v2:" + QUuid::createUuid().toString(QUuid::Id128),
            png, preserveDisplay}) ||
            !exec(query, "INSERT INTO pin_group_members VALUES (?, ?) ON CONFLICT(pin_key) DO UPDATE SET group_key=excluded.group_key",
                  {id, group}) || (item.closedAtEpochNs && !trimClosedRecords(query, maxClosedHistory)) || !query.exec("COMMIT")) return {};
        return id.toStdString();
    }

    std::vector<PinArchiveItem> loadGroupPins(const std::string& groupId, bool includeClosed) const override {
        const auto group = idFor(groupId);
        if (group.isEmpty()) return {};
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return {};
        QSqlQuery query(connection.db);
        query.setForwardOnly(true);
        if (!exec(query, R"(SELECT p.key, p.created, p.metadata, p.image, p.closed FROM pins AS p
            LEFT JOIN pin_group_members AS m ON p.key=m.pin_key
            WHERE COALESCE(m.group_key,'default')=? AND length(p.image)<=? AND (? OR p.closed IS NULL)
            ORDER BY p.created, p.key)",
            {group, qint64(maxImageBytes), includeClosed})) return {};
        const auto codec = createImageCodec();
        std::vector<PinArchiveItem> items;
        while (query.next()) {
            auto image = readImage(*codec, query.value(3).toByteArray());
            if (!image) continue;
            PinArchiveItem item;
            item.id = query.value(0).toString().toStdString();
            item.groupId = groupId;
            item.createdAtEpochMs = query.value(1).toLongLong() / nanosPerMillis;
            item.image = std::move(*image);
            if (!query.isNull(4)) item.closedAtEpochNs = query.value(4).toLongLong();
            if (readPinMetadata(QJsonDocument::fromJson(query.value(2).toByteArray()).object(), item))
                items.push_back(std::move(item));
        }
        return items;
    }

    bool removePin(const std::string& pinId) override { return removeByKey(pinId, std::nullopt); }

    bool discardClosedPin(const std::string& pinId, int64_t closedAtEpochNs) override {
        return removeByKey(pinId, closedAtEpochNs);
    }

    int32_t pruneInvalidClosedPins() override {
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return 0;
        QSqlQuery query(connection.db);
        if (!exec(query, R"(SELECT key, closed, metadata, CASE WHEN length(image)<=? THEN image END
                             FROM pins WHERE closed IS NOT NULL)", {qint64(maxImageBytes)})) return 0;
        const auto codec = createImageCodec();
        std::vector<std::pair<QString, int64_t>> invalid;
        while (query.next()) {
            auto image = readImage(*codec, query.value(3).toByteArray());
            PinArchiveItem item;
            if (image) {
                item.image = std::move(*image);
                if (readPinMetadata(QJsonDocument::fromJson(query.value(2).toByteArray()).object(), item)) continue;
            }
            invalid.emplace_back(query.value(0).toString(), query.value(1).toLongLong());
        }
        query.finish();
        int32_t removed = 0;
        for (const auto& [id, closed] : invalid) if (discardRecord(query, id, closed)) ++removed;
        return removed;
    }

    bool hasClosedPins() const override {
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return false;
        QSqlQuery query(connection.db);
        return query.exec("SELECT 1 FROM pins WHERE closed IS NOT NULL LIMIT 1") && query.next();
    }

    void trimClosedPins(int32_t limit) override {
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return;
        QSqlQuery query(connection.db);
        if (query.exec("BEGIN IMMEDIATE") && trimClosedRecords(query, limit)) query.exec("COMMIT");
    }

    void recordCaptureArea(const PixelRect& area, int32_t limit) override { recordArea(policy_, area, limit); }
    std::vector<PixelRect> recentCaptureAreas() const override { return readAreas(policy_); }
    void trimCaptureAreas(int32_t limit) override { trimAreas(policy_, limit); }

    bool recordScreenshot(const ImageBuffer& frame, PixelRect frameBounds, PixelRect selection,
                          PixelPoint desktopOrigin, int32_t maxHistory) override {
        return archive::recordScreenshot(policy_, frame, frameBounds, selection, desktopOrigin, maxHistory);
    }
    std::vector<ScreenshotHistoryEntry> listScreenshots(int32_t limit) const override {
        return archive::listScreenshots(policy_, limit);
    }
    ImageBuffer readScreenshotFrame(const ScreenshotHistoryEntry& entry) const override {
        return archive::readScreenshotFrame(policy_, entry);
    }
    bool removeScreenshot(const std::string& key) override { return archive::removeScreenshot(policy_, key); }
    void trimScreenshots(int32_t limit) override { archive::trimScreenshots(policy_, limit); }

private:
    bool removeByKey(const std::string& pinId, std::optional<int64_t> expectedClosed) const {
        const auto id = idFor(pinId);
        if (id.isEmpty()) return false;
        ArchiveDatabase connection(policy_, false);
        if (!connection.ready) return false;
        QSqlQuery query(connection.db);
        return discardRecord(query, id, expectedClosed);
    }

    const StoragePolicyInfo policy_ = config::resolveStoragePolicy();
};

}  // namespace
}  // namespace pixelpin::core::archive

namespace pixelpin::core {
std::unique_ptr<contracts::IPinArchiveStore> createPinArchiveStore() {
    return std::make_unique<archive::PinArchiveStore>();
}
}  // namespace pixelpin::core
