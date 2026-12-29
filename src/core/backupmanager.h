#ifndef BACKUPMANAGER_H
#define BACKUPMANAGER_H

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace BackupManager {

inline constexpr const char *kAppVersion = "3.0.0";
inline constexpr const char *kAppGithubRepo = "XHZ-Steve/badge_system";
inline constexpr const char *kAppGithubUrl = "https://github.com/XHZ-Steve/badge_system";
inline constexpr const char *kAppGithubLatestReleaseApi =
    "https://api.github.com/repos/XHZ-Steve/badge_system/releases/latest";
inline constexpr int kDefaultBackupIntervalHours = 6;
inline constexpr int kDefaultBackupMaxSizeMb = 200;

struct BackupEntry {
    QString filePath;
    QString fileName;
    QDateTime modifiedAt;
    qint64 sizeBytes = 0;
    bool isManual = false;
    QString kindLabel;
};

struct PruneResult {
    int removedCount = 0;
    qint64 freedBytes = 0;
    QStringList removedPaths;
};

// Returns true iff the file name marks a manual backup (never auto-deleted).
bool isManualBackupFileName(const QString &fileName);

// Human-readable category label for a backup file name.
QString backupKindLabel(const QString &fileName);

// Builds a timestamped backup file name for the given database base name.
QString makeBackupFileName(const QString &dbBaseName,
                           bool manual,
                           const QDateTime &now = QDateTime::currentDateTime(),
                           const QString &tag = QString());

// Lists backup files in backupDir related to dbBaseName, sorted newest-first.
QList<BackupEntry> listBackups(const QString &backupDir, const QString &dbBaseName);

// Returns true when no automatic backup exists within the last intervalHours.
// Manual backups do NOT postpone the automatic backup schedule.
bool shouldRunAutoBackup(const QList<BackupEntry> &entries,
                         int intervalHours,
                         const QDateTime &now = QDateTime::currentDateTime());

// Deletes ONLY automatic backups (oldest-first) until total backup size <= maxTotalBytes.
// Manual backups and protectedFilePath are NEVER deleted.
PruneResult pruneAutoBackups(const QString &backupDir,
                             const QString &dbBaseName,
                             qint64 maxTotalBytes,
                             const QString &protectedFilePath = QString());

// Semantic version comparison: returns -1 if lhs < rhs, 0 if equal, 1 if lhs > rhs.
int compareVersions(const QString &lhs, const QString &rhs);

// Formats a byte count into B / KB / MB / GB.
QString formatSize(qint64 bytes);

} // namespace BackupManager

#endif // BACKUPMANAGER_H
