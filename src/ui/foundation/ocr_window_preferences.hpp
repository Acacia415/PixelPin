#pragma once

#include <QJsonObject>
#include <QString>

namespace pixelpin::contracts { class ISettingsStore; }

namespace pixelpin::ui {

QJsonObject loadOcrWindowPreferences(const contracts::ISettingsStore* store);
bool saveOcrWindowPreference(const contracts::ISettingsStore* store, const QString& key, const QJsonValue& value);

}  // namespace pixelpin::ui
