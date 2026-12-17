#pragma once

#include <vector>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include "swooframe/contracts/global_shortcuts.hpp"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace swooframe::ui::shortcut_exclusions {

struct ExclusionEntry {
    QString process;
    QStringList keep;
};

struct ActionChoice {
    QString key;
    QString label;
    QString chord;
};

inline QString normalizeProcessInput(QString name) {
    name = name.trimmed();
    for (const auto quote : {u'"', u'\''}) {
        while (name.startsWith(quote)) name.removeFirst();
        while (name.endsWith(quote)) name.chop(1);
    }
    name.replace(u'\\', u'/');
    if (name.contains(u'/')) name = name.section(u'/', -1);
    return name.trimmed();
}

inline QString processMatchKey(const QString& name) {
    QString key = normalizeProcessInput(name).toCaseFolded();
    if (key.endsWith(QLatin1StringView(".exe"))) key.chop(4);
    return key;
}

inline std::vector<ExclusionEntry> parseRulesJson(const QString& raw) {
    std::vector<ExclusionEntry> out;
    if (raw.trimmed().isEmpty()) return out;
    const auto doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isArray()) return out;
    QSet<QString> seen;
    for (const auto& item : doc.array()) {
        if (!item.isObject()) continue;
        const auto obj = item.toObject();
        const QString proc = normalizeProcessInput(obj.value(QLatin1StringView("process")).toString());
        const QString key = processMatchKey(proc);
        if (key.isEmpty() || seen.contains(key)) continue;
        seen.insert(key);
        QStringList keep;
        for (const auto& k : obj.value(QLatin1StringView("keep")).toArray()) {
            const QString token = k.toString().trimmed();
            if (!token.isEmpty() && !keep.contains(token)) keep.push_back(token);
        }
        out.push_back({proc, keep});
    }
    return out;
}

inline QString serializeRulesJson(const std::vector<ExclusionEntry>& rules) {
    if (rules.empty()) return {};
    QJsonArray arr;
    for (const auto& rule : rules) {
        const QString proc = normalizeProcessInput(rule.process);
        if (proc.isEmpty()) continue;
        QJsonArray keepArr;
        for (const auto& k : rule.keep) keepArr.append(k);
        arr.append(QJsonObject{{QStringLiteral("process"), proc}, {QStringLiteral("keep"), keepArr}});
    }
    if (arr.isEmpty()) return {};
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

inline QStringList runningProcessNames() {
    QStringList names;
#ifdef _WIN32
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return names;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    QSet<QString> seen;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == GetCurrentProcessId()) continue;
        const auto name = QString::fromWCharArray(entry.szExeFile).trimmed();
        const auto key = name.toCaseFolded();
        if (!key.endsWith(QLatin1StringView(".exe")) || seen.contains(key)) continue;
        seen.insert(key);
        names.push_back(name);
    }
    CloseHandle(snapshot);
    names.sort(Qt::CaseInsensitive);
#endif
    return names;
}

inline std::vector<ActionChoice> buildActionChoices(
    const contracts::SettingsData& data, const QJsonArray& customActions) {
    std::vector<ActionChoice> choices;
    for (const auto& spec : contracts::globalShortcuts) {
        choices.push_back({QString::fromLatin1(spec.field), QString::fromUtf8(spec.label),
                           QString::fromStdString(data.*spec.key).trimmed()});
    }
    for (const auto& entry : customActions) {
        const auto obj = entry.toObject();
        const QString id = obj.value(QLatin1StringView("id")).toString().trimmed();
        const QString name = obj.value(QLatin1StringView("name")).toString().trimmed();
        const QString chord = obj.value(QLatin1StringView("shortcut")).toString().trimmed();
        if (id.isEmpty() || name.isEmpty() || !obj.value(QLatin1StringView("enabled")).toBool(true)) continue;
        choices.push_back({QStringLiteral("custom:%1").arg(id), name, chord});
    }
    return choices;
}

inline QString labelForActionKey(const QString& key, const std::vector<ActionChoice>& choices) {
    for (const auto& c : choices) {
        if (c.key == key) return c.label;
    }
    return key;
}

inline QString formatRuleBadge(const ExclusionEntry& entry) {
    if (entry.keep.isEmpty()) return QStringLiteral("%1 · 全部禁用").arg(entry.process);
    return QStringLiteral("%1 · 保留 %2 项").arg(entry.process).arg(entry.keep.size());
}

inline QString formatInlineSummary(
    const std::vector<ExclusionEntry>& rules, const std::vector<ActionChoice>& choices, QString* fullTip) {
    if (rules.empty()) {
        if (fullTip) *fullTip = QStringLiteral("未配置按程序排除规则");
        return QStringLiteral("未配置");
    }
    QStringList tipLines;
    for (const auto& rule : rules) {
        if (rule.keep.isEmpty()) {
            tipLines.push_back(QStringLiteral("%1：禁用全部全局快捷键").arg(rule.process));
        } else {
            QStringList names;
            for (const auto& k : rule.keep) names.push_back(labelForActionKey(k, choices));
            tipLines.push_back(QStringLiteral("%1：仅保留 %2").arg(rule.process, names.join(QStringLiteral("、"))));
        }
    }
    if (fullTip) *fullTip = tipLines.join(u'\n');
    const auto& first = rules.front();
    if (rules.size() == 1) {
        if (first.keep.isEmpty()) return QStringLiteral("%1（全部禁用）").arg(first.process);
        QStringList names;
        for (const auto& k : first.keep) names.push_back(labelForActionKey(k, choices));
        return QStringLiteral("%1（保留：%2）").arg(first.process, names.join(QStringLiteral("、")));
    }
    return QStringLiteral("%1 等 %2 个程序").arg(first.process).arg(rules.size());
}

}  // namespace swooframe::ui::shortcut_exclusions
