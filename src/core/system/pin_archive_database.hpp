#pragma once

#include <QSqlDatabase>

#include "../config/settings_internal.hpp"

class QSqlQuery;

namespace swooframe::core::archive {

class ArchiveDatabase {
public:
    ArchiveDatabase(const contracts::StoragePolicyInfo& policy, bool create);
    ~ArchiveDatabase();

    QSqlDatabase db;
    bool ready = false;

private:
    bool initialize();
    static bool migrateCloseState(QSqlQuery& query);
    const QString name_;
};

}  // namespace swooframe::core::archive
