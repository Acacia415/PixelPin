#include "settings_internal.hpp"

#include <QDateTime>
#include <QDir>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>

namespace pixelpin::core::config {
namespace {

QString standardPath(QStandardPaths::StandardLocation type) {
    return QStandardPaths::writableLocation(type);
}

QString environmentValue(const QProcessEnvironment& env, const QString& name) {
    // QProcessEnvironment is case-insensitive on Windows.
#ifdef _WIN32
    return env.value(name);
#else
    for (const auto& key : env.keys())
        if (key.compare(name, Qt::CaseInsensitive) == 0) return env.value(key);
    return {};
#endif
}

QString templateVariable(const QString& name, const QProcessEnvironment& env) {
    const auto upper = name.toUpper();
    if (upper == "MYDOCUMENTS") return standardPath(QStandardPaths::DocumentsLocation);
    if (upper == "MYDESKTOP") return standardPath(QStandardPaths::DesktopLocation);
    if (upper == "ONEDRIVE") {
        for (auto candidate : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) {
            const auto value = environmentValue(env, QString::fromLatin1(candidate));
            if (!value.isEmpty()) return value;
        }
        const auto directory = QDir::home().filePath("OneDrive");
        return QDir(directory).exists() ? directory : QString{};
    }
    if (upper == "COMPUTERNAME") return QStringLiteral("Computer");
    if (upper == "USERNAME") {
        for (auto candidate : {"USERNAME", "USER", "LOGNAME"}) {
            const auto value = environmentValue(env, QString::fromLatin1(candidate));
            if (!value.isEmpty()) return value;
        }
        return QDir::home().dirName();
    }
    if (name == "title") return QStringLiteral("PixelPin");
    if (name == "process") return QStringLiteral("PixelPin.exe");
    if (name == "os") return QStringLiteral("windows");
    if (name == "width" || name == "height" || name == "timestampS" || name == "timestampMS")
        return QStringLiteral("0");
    if (name == "uuid" || name == "uuidv7") return QStringLiteral("00000000-0000-0000-0000-000000000000");
    static const QRegularExpression credential(QStringLiteral("(^|_)(API_?KEY|SECRET|TOKEN|PASSWORD|PASSWD|CREDENTIAL)(_|$)"),
                                              QRegularExpression::CaseInsensitiveOption);
    if (credential.match(name).hasMatch()) return {};
    return environmentValue(env, name);
}

QString expandTemplate(QString text, const QString& extension) {
    if (text.contains(QChar::Null)) return {};
    const auto suffix = QStringLiteral(".") + extension;
    if (text.isEmpty() || text.endsWith(u'/') || text.endsWith(u'\\'))
        text += QStringLiteral("PixelPin_$yyyy-MM-dd_HH-mm-ss$") + suffix;
    else if (text.endsWith(u'.'))
        text += extension;
    else if (!text.contains(u'.'))
        text += suffix;

    static const QRegularExpression tokens(QStringLiteral(R"(\$([^$]*)\$|%([^%]*)%)"));
    static const QRegularExpression variable(QStringLiteral(R"(^([^#!&]+)(&)?(!)?(?:#([0-9]+))?$)"));
    static const QRegularExpression pathChars(QStringLiteral(R"([*?"<>|])"));
    static const QRegularExpression nameChars(QStringLiteral(R"([\\/:*?"<>|])"));
    const auto now = QDateTime::currentDateTime();
    const auto env = QProcessEnvironment::systemEnvironment();
    QString expanded;
    qsizetype cursor = 0;
    auto matches = tokens.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto literal = text.mid(cursor, match.capturedStart() - cursor);
        if (literal.contains(u'$') || literal.contains(u'%')) return {};
        expanded += literal;
        cursor = match.capturedEnd();
        if (match.capturedStart(1) >= 0) {
            const auto format = match.captured(1);
            expanded += format.isEmpty() ? QStringLiteral("$") : now.toString(format);
            continue;
        }
        const auto spec = match.captured(2);
        if (spec.isEmpty()) {
            expanded += u'%';
            continue;
        }
        const auto parsed = variable.match(spec);
        if (!parsed.hasMatch()) return {};
        const auto name = parsed.captured(1);
        auto value = templateVariable(name, env);
        if (value.isNull()) return {};
        if (parsed.capturedStart(3) >= 0 && value.contains(u'.')) value.truncate(value.lastIndexOf(u'.'));
        if (parsed.capturedStart(4) >= 0) {
            bool ok = false;
            const auto length = parsed.captured(4).toLongLong(&ok);
            if (ok && length < value.size()) value.truncate(length);
        }
        const auto upper = name.toUpper();
        const bool allowPath = parsed.capturedStart(2) >= 0 || upper == "MYDOCUMENTS" ||
                               upper == "MYDESKTOP" || upper == "ONEDRIVE";
        expanded += value.replace(allowPath ? pathChars : nameChars, QStringLiteral("-"));
    }
    const auto tail = text.mid(cursor);
    if (tail.contains(u'$') || tail.contains(u'%')) return {};
    expanded += tail;
    return expanded.remove(pathChars);
}

}  // namespace

bool validSaveTemplate(const QString& text, bool manual, bool recording, const Path& root,
                       const StoragePolicyInfo& policy) {
    const auto rendered = expandTemplate(text, recording ? QStringLiteral("mp4") : QStringLiteral("png"));
    if (rendered.isEmpty()) return false;
    const auto path = nativePath(rendered);
    if (path.filename().empty() || (manual && path.has_parent_path())) return false;
    if (path.has_root_name() && !path.is_absolute()) return false;
    const auto target = permittedPath(policy, path.is_absolute() ? path : root / path);
    if (target.empty()) return false;
    static const QRegularExpression invalid(QStringLiteral(R"([:*?"<>|\x00-\x1f])"));
    static const QRegularExpression reserved(QStringLiteral(R"(^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\.|$))"),
                                             QRegularExpression::CaseInsensitiveOption);
    for (const auto& part : target.lexically_normal().relative_path()) {
        const auto name = fileName(part);
        if (invalid.match(name).hasMatch() || reserved.match(name).hasMatch() ||
            name.endsWith(u'.') || name.endsWith(u' ')) return false;
    }
    return true;
}

}  // namespace pixelpin::core::config
