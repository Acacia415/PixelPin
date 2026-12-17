#pragma once

#include <QJsonObject>
#include <QString>

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

QJsonObject loadOcrWindowPreferences(const contracts::ISettingsStore* store);
bool saveOcrWindowPreference(const contracts::ISettingsStore* store, const QString& key, const QJsonValue& value);

}  // namespace swooframe::ui
