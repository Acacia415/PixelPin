#include "pin_archive_database.hpp"

#include <QDir>
#include <QFile>
#include <QSqlQuery>
#include <QUuid>

namespace swooframe::core::archive {

ArchiveDatabase::ArchiveDatabase(const contracts::StoragePolicyInfo& policy, bool create)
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

ArchiveDatabase::~ArchiveDatabase() {
    if (QSqlDatabase::contains(name_)) {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name_);
    }
}

bool ArchiveDatabase::initialize() {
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
           q.exec("INSERT OR IGNORE INTO pin_groups VALUES ('default', '默认', '默认', 0)") &&
           q.exec("INSERT OR IGNORE INTO pin_group_active VALUES (1, 'default')") &&
           q.exec("COMMIT") && migrateCloseState(q);
}

bool ArchiveDatabase::migrateCloseState(QSqlQuery& q) {
    if (!q.exec("PRAGMA user_version") || !q.next()) return false;
    const bool migrated = q.value(0).toInt() >= 1;
    q.finish();
    // The previous native build wrote snapshots only on close and left closed NULL.
    return migrated || (q.exec("BEGIN IMMEDIATE") &&
        q.exec("UPDATE pins SET closed=created WHERE closed IS NULL AND pixels GLOB 'native:*'") &&
        q.exec("PRAGMA user_version=1") && q.exec("COMMIT"));
}

}  // namespace swooframe::core::archive
