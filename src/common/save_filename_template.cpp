#include "common/save_filename_template.hpp"

#include <algorithm>

#include <QDir>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUuid>
#include <QtEndian>

namespace swooframe {
namespace {

QString standardPath(QStandardPaths::StandardLocation type) {
    return QStandardPaths::writableLocation(type);
}

QString templateError(QString* error, const QString& message) {
    if (error) *error = message;
    return {};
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

QString timeOrderedUuid(const QDateTime& now) {
    QByteArray bytes = QUuid::createUuid().toRfc4122();
    uchar millis[8];
    qToBigEndian(static_cast<quint64>(now.toMSecsSinceEpoch()), millis);
    for (int index = 0; index < 6; ++index) bytes[index] = static_cast<char>(millis[index + 2]);
    bytes[6] = static_cast<char>((bytes.at(6) & 0x0f) | 0x70);
    return QUuid::fromRfc4122(bytes).toString(QUuid::WithoutBraces);
}

QString templateVariable(const QString& name, const QProcessEnvironment& env,
                         const SaveFilenameContext& context, const QDateTime& now, QString* error) {
    const auto upper = name.toUpper();
    if (upper == "MYDOCUMENTS") return standardPath(QStandardPaths::DocumentsLocation);
    if (upper == "MYDESKTOP") return standardPath(QStandardPaths::DesktopLocation);
    if (upper == "ONEDRIVE") {
        for (auto candidate : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) {
            const auto value = environmentValue(env, QString::fromLatin1(candidate));
            if (!value.isEmpty()) return value;
        }
        const auto directory = QDir::home().filePath("OneDrive");
        if (QDir(directory).exists()) return directory;
        return templateError(error, QStringLiteral("未找到 OneDrive 目录"));
    }
    if (upper == "COMPUTERNAME") return QSysInfo::machineHostName();
    if (upper == "USERNAME") {
        for (auto candidate : {"USERNAME", "USER", "LOGNAME"}) {
            const auto value = environmentValue(env, QString::fromLatin1(candidate));
            if (!value.isEmpty()) return value;
        }
        return QDir::home().dirName();
    }
    if (name == "title") return !context.title.isEmpty() ? context.title
        : (!context.process.isEmpty() ? context.process : QStringLiteral("Swooframe"));
    if (name == "process") return !context.process.isEmpty() ? context.process
        : (!context.title.isEmpty() ? context.title : QStringLiteral("Swooframe.exe"));
    if (name == "os") return QStringLiteral("windows");
    if (name == "width") return QString::number(std::max(0, context.imageSize.width()));
    if (name == "height") return QString::number(std::max(0, context.imageSize.height()));
    if (name == "timestampS") return QString::number(now.toSecsSinceEpoch());
    if (name == "timestampMS") return QString::number(now.toMSecsSinceEpoch());
    if (name == "uuid") return QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (name == "uuidv7") return timeOrderedUuid(now);
    static const QRegularExpression credential(QStringLiteral("(^|_)(API_?KEY|SECRET|TOKEN|PASSWORD|PASSWD|CREDENTIAL)(_|$)"),
                                              QRegularExpression::CaseInsensitiveOption);
    if (credential.match(name).hasMatch())
        return templateError(error, QStringLiteral("文件名不能使用凭据类环境变量"));
    const auto value = environmentValue(env, name);
    if (value.isNull()) return templateError(error, QStringLiteral("未找到变量：%1").arg(name));
    return value;
}

}  // namespace

QString expandSaveTemplate(const QString& pattern, const QString& extension, const SaveFilenameContext& context,
                           const QDateTime& now, QString* error) {
    if (error) error->clear();
    if (pattern.size() > 8192 || pattern.contains(QChar::Null))
        return templateError(error, QStringLiteral("保存模板无效或过长"));
    QString text = pattern;
    const auto suffix = QStringLiteral(".") + extension;
    if (text.isEmpty() || text.endsWith(u'/') || text.endsWith(u'\\'))
        text += QStringLiteral("Swooframe_$yyyy-MM-dd_HH-mm-ss$") + suffix;
    else if (text.endsWith(u'.'))
        text += extension;
    else if (!text.contains(u'.'))
        text += suffix;

    static const QRegularExpression tokens(QStringLiteral(R"(\$([^$]*)\$|%([^%]*)%)"));
    static const QRegularExpression variable(QStringLiteral(R"(^([^#!&]+)(&)?(!)?(?:#([0-9]+))?$)"));
    static const QRegularExpression pathChars(QStringLiteral(R"([*?"<>|])"));
    static const QRegularExpression nameChars(QStringLiteral(R"([\\/:*?"<>|])"));
    const auto env = QProcessEnvironment::systemEnvironment();
    QString expanded;
    qsizetype cursor = 0;
    auto matches = tokens.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto literal = text.mid(cursor, match.capturedStart() - cursor);
        if (literal.contains(u'$') || literal.contains(u'%'))
            return templateError(error, QStringLiteral("保存模板中的 $ 或 % 未闭合"));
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
        if (!parsed.hasMatch()) return templateError(error, QStringLiteral("变量修饰符无效"));
        const auto name = parsed.captured(1);
        auto value = templateVariable(name, env, context, now, error);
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
    if (tail.contains(u'$') || tail.contains(u'%'))
        return templateError(error, QStringLiteral("保存模板中的 $ 或 % 未闭合"));
    expanded += tail;
    return expanded.remove(pathChars);
}

bool isValidSaveFilename(const QString& name) {
    static const QRegularExpression invalid(QStringLiteral(R"filename([\\/:*?"<>|\x00-\x1f]|[. ]$|^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$))filename"),
                                            QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && !invalid.match(name).hasMatch();
}

}  // namespace swooframe
