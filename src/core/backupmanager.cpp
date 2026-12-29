#include "backupmanager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace BackupManager {

bool isManualBackupFileName(const QString &fileName)
{
    const QString base = QFileInfo(fileName).completeBaseName().toLower();
    return base.endsWith(QStringLiteral("_manual"))
        || base.contains(QStringLiteral("_manual_"));
}

QString backupKindLabel(const QString &fileName)
{
    if (isManualBackupFileName(fileName))
        return QStringLiteral("手动备份");
    const QString base = QFileInfo(fileName).completeBaseName().toLower();
    if (base.contains(QStringLiteral("_before_import")))
        return QStringLiteral("导入前备份");
    if (base.contains(QStringLiteral("_before_restore")))
        return QStringLiteral("回滚前备份");
    return QStringLiteral("自动备份");
}

QString makeBackupFileName(const QString &dbBaseName,
                           bool manual,
                           const QDateTime &now,
                           const QString &tag)
{
    const QDateTime stamp = now.isValid() ? now : QDateTime::currentDateTime();
    const QString ts = stamp.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    const QString safeDb = dbBaseName.trimmed().isEmpty()
        ? QStringLiteral("students")
        : dbBaseName.trimmed();
    QString suffix = tag.trimmed();
    if (suffix.isEmpty())
        suffix = manual ? QStringLiteral("manual") : QStringLiteral("auto");
    return QStringLiteral("%1_%2_%3.db").arg(ts, safeDb, suffix);
}

QList<BackupEntry> listBackups(const QString &backupDir, const QString &dbBaseName)
{
    QList<BackupEntry> result;
    QDir dir(backupDir);
    if (!dir.exists()) return result;

    const QString safeDb = dbBaseName.trimmed().toLower();
    const QFileInfoList files = dir.entryInfoList(
        {QStringLiteral("*.db")}, QDir::Files, QDir::NoSort);

    for (const QFileInfo &fi : files) {
        const QString name = fi.fileName();
        const QString baseLower = fi.completeBaseName().toLower();
        const bool matchDb = !safeDb.isEmpty()
            && (baseLower.contains(QStringLiteral("_") + safeDb)
                || baseLower.endsWith(safeDb));
        const bool matchLegacySafety = baseLower.contains(QStringLiteral("_before_import"))
            || baseLower.contains(QStringLiteral("_before_restore"));
        if (!matchDb && !matchLegacySafety)
            continue;

        BackupEntry entry;
        entry.filePath = fi.absoluteFilePath();
        entry.fileName = name;
        entry.modifiedAt = fi.lastModified();
        entry.sizeBytes = fi.size();
        entry.isManual = isManualBackupFileName(name);
        entry.kindLabel = backupKindLabel(name);
        result.append(entry);
    }

    std::sort(result.begin(), result.end(), [](const BackupEntry &a, const BackupEntry &b) {
        if (a.modifiedAt != b.modifiedAt)
            return a.modifiedAt > b.modifiedAt;
        return a.fileName > b.fileName;
    });
    return result;
}

bool shouldRunAutoBackup(const QList<BackupEntry> &entries,
                         int intervalHours,
                         const QDateTime &now)
{
    const QDateTime refNow = now.isValid() ? now : QDateTime::currentDateTime();
    const qint64 intervalSecs = qMax(1, intervalHours) * 3600LL;
    bool foundAuto = false;
    QDateTime latestAuto;
    for (const BackupEntry &entry : entries) {
        if (entry.isManual || entry.kindLabel != QStringLiteral("自动备份"))
            continue;
        if (!foundAuto || entry.modifiedAt > latestAuto) {
            foundAuto = true;
            latestAuto = entry.modifiedAt;
        }
    }
    if (!foundAuto || !latestAuto.isValid())
        return true;
    return latestAuto.secsTo(refNow) >= intervalSecs;
}

PruneResult pruneAutoBackups(const QString &backupDir,
                             const QString &dbBaseName,
                             qint64 maxTotalBytes,
                             const QString &protectedFilePath)
{
    PruneResult result;
    if (maxTotalBytes <= 0)
        return result;

    const QList<BackupEntry> allEntries = listBackups(backupDir, dbBaseName);
    qint64 totalBytes = 0;
    for (const BackupEntry &entry : allEntries)
        totalBytes += qMax<qint64>(0, entry.sizeBytes);

    if (totalBytes <= maxTotalBytes)
        return result;

    const QString protectedCanon = protectedFilePath.trimmed().isEmpty()
        ? QString()
        : QFileInfo(protectedFilePath).canonicalFilePath();
    const QString protectedAbs = protectedFilePath.trimmed().isEmpty()
        ? QString()
        : QDir::cleanPath(QFileInfo(protectedFilePath).absoluteFilePath());

    QList<BackupEntry> autoCandidates;
    for (const BackupEntry &entry : allEntries) {
        if (entry.isManual)
            continue;
        const QFileInfo fi(entry.filePath);
        const QString canon = fi.canonicalFilePath();
        const QString abs = QDir::cleanPath(fi.absoluteFilePath());
        if (!protectedCanon.isEmpty() && !canon.isEmpty()
            && canon.compare(protectedCanon, Qt::CaseInsensitive) == 0) {
            continue;
        }
        if (!protectedAbs.isEmpty()
            && abs.compare(protectedAbs, Qt::CaseInsensitive) == 0) {
            continue;
        }
        autoCandidates.append(entry);
    }

    // Oldest-first deletion order.
    std::sort(autoCandidates.begin(), autoCandidates.end(),
              [](const BackupEntry &a, const BackupEntry &b) {
                  if (a.modifiedAt != b.modifiedAt)
                      return a.modifiedAt < b.modifiedAt;
                  return a.fileName < b.fileName;
              });

    for (const BackupEntry &candidate : autoCandidates) {
        if (totalBytes <= maxTotalBytes)
            break;
        if (QFile::remove(candidate.filePath)) {
            totalBytes -= qMax<qint64>(0, candidate.sizeBytes);
            result.removedCount++;
            result.freedBytes += qMax<qint64>(0, candidate.sizeBytes);
            result.removedPaths.append(candidate.filePath);
        }
    }
    return result;
}

namespace {
struct ParsedVersion {
    QList<int> core;
    QString prerelease;
};

ParsedVersion parseVersion(const QString &raw)
{
    ParsedVersion v;
    QString s = raw.trimmed();
    if (s.startsWith(QLatin1Char('v')) || s.startsWith(QLatin1Char('V')))
        s = s.mid(1);
    const int plusPos = s.indexOf(QLatin1Char('+'));
    if (plusPos >= 0) s = s.left(plusPos);
    const int dashPos = s.indexOf(QLatin1Char('-'));
    if (dashPos >= 0) {
        v.prerelease = s.mid(dashPos + 1).trimmed();
        s = s.left(dashPos);
    }
    const QStringList parts = s.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        bool ok = false;
        const int num = part.toInt(&ok);
        v.core.append(ok ? qMax(0, num) : 0);
    }
    if (v.core.isEmpty()) v.core.append(0);
    return v;
}
} // namespace

int compareVersions(const QString &lhs, const QString &rhs)
{
    const ParsedVersion a = parseVersion(lhs);
    const ParsedVersion b = parseVersion(rhs);
    const int maxLen = qMax(a.core.size(), b.core.size());
    for (int i = 0; i < maxLen; ++i) {
        const int av = i < a.core.size() ? a.core.at(i) : 0;
        const int bv = i < b.core.size() ? b.core.at(i) : 0;
        if (av != bv) return av < bv ? -1 : 1;
    }

    if (a.prerelease.isEmpty() && b.prerelease.isEmpty()) return 0;
    if (a.prerelease.isEmpty()) return 1;  // 3.0.0 > 3.0.0-beta.1
    if (b.prerelease.isEmpty()) return -1;

    const QStringList ap = a.prerelease.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const QStringList bp = b.prerelease.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const int pLen = qMax(ap.size(), bp.size());
    for (int i = 0; i < pLen; ++i) {
        if (i >= ap.size()) return -1;
        if (i >= bp.size()) return 1;
        bool aOk = false, bOk = false;
        const int aNum = ap.at(i).toInt(&aOk);
        const int bNum = bp.at(i).toInt(&bOk);
        if (aOk && bOk) {
            if (aNum != bNum) return aNum < bNum ? -1 : 1;
        } else {
            const int cmp = ap.at(i).compare(bp.at(i), Qt::CaseInsensitive);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
        }
    }
    return 0;
}

QString formatSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(qMax<qint64>(0, bytes));
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

} // namespace BackupManager
