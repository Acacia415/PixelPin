#include "release_internal.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>

namespace swooframe::core::updates {
namespace {

QString fullPath(const QString& path) { return QDir::cleanPath(QFileInfo(path).absoluteFilePath()); }

QString existingPath(const QString& path) { return QDir::cleanPath(QFileInfo(path).canonicalFilePath()); }

#ifdef _WIN32
constexpr auto pathCase = Qt::CaseInsensitive;
#else
constexpr auto pathCase = Qt::CaseSensitive;
#endif

bool inside(const QString& path, const QString& root) {
    return !root.isEmpty() && !path.isEmpty() && path.startsWith(root + (root.endsWith(u'/') ? QString{} : QStringLiteral("/")), pathCase);
}

bool anchored(const QString& path, const QString& parent) {
    const QFileInfo info(path);
    if (!permittedPath(path) || info.isSymLink() || info.isDir() ||
        existingPath(info.absolutePath()).compare(parent, pathCase) != 0) return false;
    return !info.exists() || existingPath(path).compare(fullPath(path), pathCase) == 0;
}

QByteArray readSmallFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536) return {};
    return file.read(65537);
}

QJsonObject readJson(const QString& path) { return QJsonDocument::fromJson(readSmallFile(path)).object(); }

bool writeAtomically(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool writeJson(const QString& path, const QJsonObject& object) {
    return writeAtomically(path, QJsonDocument(object).toJson(QJsonDocument::Compact));
}

bool copyVerified(const QString& source, const QString& dest, uint64_t size, QByteArrayView expectedHash) {
    QFile from(source);
    QSaveFile to(dest);
    if (!from.open(QIODevice::ReadOnly) || from.size() != static_cast<qint64>(size) || !to.open(QIODevice::WriteOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    uint64_t copied = 0;
    while (!from.atEnd()) {
        const auto chunk = from.read(256 * 1024);
        const auto bytes = static_cast<uint64_t>(chunk.size());
        if (!bytes || bytes > size - copied || to.write(chunk) != chunk.size()) return false;
        hash.addData(chunk);
        copied += bytes;
    }
    from.close();
    return copied == size && hash.result().toHex() == expectedHash && to.commit();
}

struct Transaction {
    QString directory, id, state, oldVersion, newVersion;
    qint64 deadline = 0;
};

Transaction installedTransaction(const QString& directory, const QJsonObject& object) {
    Transaction result{directory, object.value("transactionId").toString(), object.value("state").toString(),
                       object.value("previousVersion").toString(), object.value("targetVersion").toString(),
                       object.value("healthDeadlineUtcMs").toInteger()};
    static const QRegularExpression id(QStringLiteral(R"(\A[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\z)"));
    if (object.value("schema") != QLatin1StringView(transactionSchema) || !id.match(result.id).hasMatch() ||
        !newerVersion(result.newVersion, result.oldVersion) ||
        ((result.state == "awaiting-health" || result.state == "failed") && result.deadline <= 0)) result.id.clear();
    return result;
}

bool healthy(const Transaction& transaction) {
    const QDir directory(transaction.directory);
    const auto proofPath = directory.filePath(QStringLiteral("healthy.json"));
    const auto markerPath = directory.filePath(QStringLiteral("healthy"));
    if (!anchored(proofPath, transaction.directory) || !anchored(markerPath, transaction.directory) ||
        readSmallFile(markerPath) != transaction.newVersion.toLatin1()) return false;
    const auto marker = readJson(proofPath);
    return marker.value("schema") == QLatin1StringView(transactionSchema) && marker.value("transactionId") == transaction.id &&
           sameVersion(marker.value("version").toString(), transaction.newVersion);
}

bool requestRollback(const Transaction& transaction, const QString& reason) {
    const QDir root(transaction.directory);
    const auto output = root.filePath(QStringLiteral("rollback-request.json"));
    if (!anchored(output, transaction.directory)) return false;
    return writeJson(output, {{"schema", transactionSchema}, {"transactionId", transaction.id},
                              {"state", "rollback-required"}, {"reason", reason},
                              {"previousVersion", transaction.oldVersion}, {"targetVersion", transaction.newVersion},
                              {"backupExecutable", "Swooframe.exe"}, {"backupRuntimeDirectory", "runtime_snapshot"}});
}

void acknowledge(const Transaction& expected) {
    const QDir directory(expected.directory);
    const auto journal = directory.filePath(QStringLiteral("transaction.json"));
    const auto marker = directory.filePath(QStringLiteral("healthy"));
    const auto proof = directory.filePath(QStringLiteral("healthy.json"));
    const auto rollback = directory.filePath(QStringLiteral("rollback-request.json"));
    if (!anchored(journal, expected.directory) || !anchored(marker, expected.directory) ||
        !anchored(proof, expected.directory) || QFileInfo::exists(rollback)) return;
    const auto transaction = installedTransaction(expected.directory, readJson(journal));
    if (transaction.id != expected.id || transaction.state != "awaiting-health" ||
        !sameVersion(expected.newVersion, transaction.newVersion) || QDateTime::currentMSecsSinceEpoch() >= transaction.deadline) return;
    if (writeJson(proof, {{"schema", transactionSchema}, {"transactionId", transaction.id}, {"version", transaction.newVersion}}))
        writeAtomically(marker, transaction.newVersion.toLatin1());
}

bool hasInstallerBackup(const QString& directory) {
    const auto executable = QDir(directory).filePath(QStringLiteral("Swooframe.exe"));
    return QFileInfo(executable).isFile() && anchored(executable, directory);
}

bool acknowledgeInstaller(const QString& directory, const QString& version, bool healthLaunch) {
    if (!healthLaunch || !hasInstallerBackup(directory)) return true;
    auto runningVersion = version;
    if (runningVersion.startsWith(u'v')) runningVersion.remove(0, 1);
    const auto* app = QCoreApplication::instance();
    if (!app || !isVersion(runningVersion)) return false;
    // The NSIS supervisor reserves the backup before launching --update-health and waits for the plain version.
    QTimer::singleShot(0, app, [directory, runningVersion] {
        const QDir backup(directory);
        const auto marker = backup.filePath(QStringLiteral("healthy"));
        if (!QFileInfo::exists(backup.filePath(QStringLiteral("transaction.json"))) &&
            hasInstallerBackup(directory) && anchored(marker, directory)) writeAtomically(marker, runningVersion.toLatin1());
    });
    return true;
}

}  // namespace

QString stagingDirectory(const UpdatePaths& paths) {
    auto installation = fullPath(paths.installation);
#ifdef _WIN32
    installation = installation.toCaseFolded();
#endif
    const auto key = QCryptographicHash::hash(installation.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return QDir(paths.dataRoot).absoluteFilePath(QStringLiteral("updates/native-") + QString::fromLatin1(key));
}

bool stageVerifiedPackage(const UpdatePaths& paths, const QString& source, const ReleaseInfo& verification) {
    const auto size = verification.assetSizeBytes;
    const auto digest = sha256Hex(QByteArray::fromStdString(verification.expectedSha256));
    const auto version = QString::fromStdString(verification.latestVersion);
    if (size == 0 || size > maximumInstallerBytes || digest.isEmpty() || !permittedPath(source) ||
        !newerVersion(version, paths.runtimeVersion) || !permittedPath(fullPath(paths.installation))) return false;
    const auto folder = stagingDirectory(paths);
    if (!permittedPath(folder) || !QDir().mkpath(folder)) return false;
    const auto root = existingPath(folder), base = existingPath(paths.dataRoot);
    if (!inside(root, base)) return false;

    const QDir output(root);
    const auto lockPath = output.filePath(QStringLiteral("stage.lock"));
    if (!anchored(lockPath, root)) return false;
    QLockFile lock(lockPath);
    if (!lock.tryLock()) return false;
    const auto name = QStringLiteral("package-") + QString::fromLatin1(digest) + QStringLiteral(".exe");
    const auto package = output.filePath(name);
    const auto plan = output.filePath(QStringLiteral("pending.json"));
    if (!anchored(package, root) || !anchored(plan, root) || !copyVerified(source, package, size, digest)) return false;

    const auto previous = readJson(plan);
    const auto previousId = previous.value("transactionId").toString();
    if (!previousId.isEmpty() && previous.value("schema") == QLatin1StringView(transactionSchema) &&
        previous.value("state") == "staged" && previous.value("installer") == name && previous.value("targetVersion") == version &&
        previous.value("size").toInteger() == static_cast<qint64>(size) &&
        previous.value("sha256").toString().toLatin1() == digest && previous.value("previousVersion") == paths.runtimeVersion)
        return true;

    return writeJson(plan, {{"schema", transactionSchema}, {"transactionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                            {"state", "staged"}, {"previousVersion", paths.runtimeVersion}, {"targetVersion", version},
                            {"installDirectory", fullPath(paths.installation)}, {"installer", name},
                            {"sha256", QString::fromLatin1(digest)}, {"size", static_cast<qint64>(size)}});
}

bool inspectTransaction(const UpdatePaths& paths, bool healthLaunch) {
    const auto installation = existingPath(paths.installation);
    if (installation.isEmpty()) return true;
    const auto directory = QDir(installation).filePath(QStringLiteral(".swooframe-update"));
    const auto path = QDir(directory).filePath(QStringLiteral("transaction.json"));
    if (!QFileInfo::exists(directory)) return true;
    if (existingPath(directory).compare(directory, pathCase) != 0) return false;
    if (!QFileInfo::exists(path)) return acknowledgeInstaller(directory, paths.runtimeVersion, healthLaunch);
    if (!anchored(path, directory)) return false;

    const auto transaction = installedTransaction(directory, readJson(path));
    if (transaction.id.isEmpty()) return false;
    if (transaction.state == "committed" || transaction.state == "rolled-back") return true;
    if (transaction.state == "failed") return requestRollback(transaction, QStringLiteral("installer-reported-failure"));
    if (transaction.state != "awaiting-health") return false;
    if (healthy(transaction)) return true;
    if (QDateTime::currentMSecsSinceEpoch() >= transaction.deadline)
        return requestRollback(transaction, QStringLiteral("startup-deadline-expired"));
    if (!healthLaunch) return true;
    if (!sameVersion(paths.runtimeVersion, transaction.newVersion))
        return requestRollback(transaction, QStringLiteral("unexpected-running-version"));

    const auto* app = QCoreApplication::instance();
    if (!app) return false;
    QTimer::singleShot(0, app, [transaction] { acknowledge(transaction); });
    return true;
}

}  // namespace swooframe::core::updates
