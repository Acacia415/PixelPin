#pragma once

#include <QJsonObject>
#include <QString>

#include "pixelpin/contracts/i_settings_store.hpp"

namespace pixelpin::app {

class AutoSaveLedger {
public:
    explicit AutoSaveLedger(const contracts::ISettingsStore& store);
    [[nodiscard]] bool load();
    [[nodiscard]] bool owns(const QString& file) const;
    void record(const QString& file);
    void removeExpiredFiles(int days);
    [[nodiscard]] bool save() const;

private:
    const contracts::ISettingsStore& store_;
    QString path_;
    QJsonObject files_;
};

}  // namespace pixelpin::app
