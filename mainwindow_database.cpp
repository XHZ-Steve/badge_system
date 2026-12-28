#include "mainwindow.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>

namespace {
static bool copyFileAtomically(const QString &sourcePath, const QString &targetPath)
{
    QFile source(sourcePath);
    QSaveFile destination(targetPath);
    bool copied = source.open(QIODevice::ReadOnly) && destination.open(QIODevice::WriteOnly);
    while (copied && !source.atEnd()) {
        const QByteArray chunk = source.read(1024 * 1024);
        copied = !chunk.isEmpty() && destination.write(chunk) == chunk.size();
    }
    if (copied) return destination.commit();
    destination.cancelWriting();
    return false;
}
}

void MainWindow::onExportDb()
{
    QString defaultName = QStringLiteral("students_%1.db")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出数据库"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))
            .filePath(defaultName),
        QStringLiteral("数据库文件 (*.db);;所有文件 (*.*)"));
    if (path.isEmpty()) return;

    if (QFileInfo(path).absoluteFilePath().compare(QFileInfo(m_dbPath).absoluteFilePath(),
                                                  Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("不能导出到当前正在使用的数据库。"));
        return;
    }
    // VACUUM INTO 会生成一致的 SQLite 快照；先写临时文件，成功后再替换目标。
    const QString snapshot = path + QStringLiteral(".tmp-")
                             + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!m_db.createFullBackup(snapshot)) {
        QFile::remove(snapshot);
        QMessageBox::warning(this, QStringLiteral("失败"),
                             QStringLiteral("导出快照失败：%1").arg(m_db.lastError()));
        return;
    }
    const bool copied = copyFileAtomically(snapshot, path);
    QFile::remove(snapshot);
    if (!copied) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("导出失败，目标文件未被替换。"));
        return;
    }
    QMessageBox::information(this, QStringLiteral("成功"),
        QStringLiteral("数据库已导出到:\n%1").arg(path));
    logOperation(QStringLiteral("导出数据库"), path);
}

void MainWindow::onImportDb()
{
    QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入数据库"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStringLiteral("数据库文件 (*.db);;所有文件 (*.*)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).absoluteFilePath().compare(QFileInfo(m_dbPath).absoluteFilePath(),
                                                  Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("所选文件就是当前数据库。"));
        return;
    }

    // 只读验证并生成一致快照；源库即使启用了 WAL，也不遗漏尚未合并的事务。
    QString validationError;
    QTemporaryDir stagedDirectory;
    if (!stagedDirectory.isValid()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("无法创建导入临时目录。"));
        return;
    }
    const QString stagedPath = QDir(stagedDirectory.path()).filePath(QStringLiteral("import.db"));
    const QString connectionName = QStringLiteral("import_check_")
                                   + QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QSqlDatabase check = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        check.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        check.setDatabaseName(path);
        if (!check.open()) {
            validationError = check.lastError().text();
        } else {
            QSqlQuery query(check);
            if (!query.exec(QStringLiteral("PRAGMA quick_check")) || !query.next()
                || query.value(0).toString() != QStringLiteral("ok")) {
                validationError = QStringLiteral("SQLite 完整性检查未通过");
            } else if (!query.exec(QStringLiteral(
                           "SELECT 1 FROM sqlite_master WHERE type='table' AND name='students'"))
                       || !query.next()) {
                validationError = QStringLiteral("文件中没有人员数据表 students");
            } else {
                QString escaped = QDir::fromNativeSeparators(stagedPath);
                escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
                if (!query.exec(QStringLiteral("VACUUM INTO '%1'").arg(escaped)))
                    validationError = query.lastError().text();
            }
            query.finish();
            check.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);
    if (!validationError.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"), validationError);
        return;
    }

    // 二次确认 (导入会覆盖当前数据)
    auto ret = QMessageBox::question(this, QStringLiteral("确认导入"),
        QStringLiteral("导入将覆盖当前所有人员数据；程序会先保留当前数据库备份。\n确定要导入 \"%1\" 吗?")
            .arg(QFileInfo(path).fileName()));
    if (ret != QMessageBox::Yes) return;

    const QString backupDirectory = QDir(QFileInfo(m_dbPath).absolutePath())
                                        .filePath(QStringLiteral(".backups"));
    if (!QDir().mkpath(backupDirectory)) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("无法创建数据库备份目录，未执行导入。"));
        return;
    }
    const QString backup = QDir(backupDirectory).filePath(
        QStringLiteral("%1_%2_before_import.db")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")),
                 QUuid::createUuid().toString(QUuid::WithoutBraces).left(8)));
    if (!m_db.createFullBackup(backup)) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("当前数据库备份失败，未执行导入：%1").arg(m_db.lastError()));
        return;
    }
    m_db.close();
    if (!copyFileAtomically(stagedPath, m_dbPath)) {
        const bool reopened = m_db.open(m_dbPath) && m_db.initSchema();
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             reopened ? QStringLiteral("无法写入目标数据库，原数据库未被替换。")
                                      : QStringLiteral("无法写入目标数据库，也无法重新打开原库。备份：%1")
                                            .arg(backup));
        if (!reopened) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        return;
    }
    if (!m_db.open(m_dbPath) || !m_db.initSchema()) {
        const QString error = m_db.lastError();
        m_db.close();
        const bool restored = copyFileAtomically(backup, m_dbPath);
        const bool reopened = m_db.open(m_dbPath) && m_db.initSchema();
        QMessageBox::critical(this, QStringLiteral("导入失败"),
                              QStringLiteral("导入库无法初始化：%1\n%2\n备份：%3")
                                  .arg(error,
                                       restored && reopened ? QStringLiteral("已恢复原数据库。")
                                                            : QStringLiteral("自动恢复失败，请从备份文件恢复。"),
                                       backup));
        if (!reopened) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        return;
    }
    onRefresh();
    refreshFilters();
    updateStatus();
    QMessageBox::information(this, QStringLiteral("成功"),
        QStringLiteral("数据库已导入, 共 %1 名学生。\n原数据库备份：%2")
            .arg(m_db.count()).arg(backup));
    logOperation(QStringLiteral("导入数据库"), path);
}

void MainWindow::ensureDailyDatabaseBackup()
{
    if (m_dbPath.isEmpty() || !QFileInfo::exists(m_dbPath)) return;
    const QDir databaseDirectory(QFileInfo(m_dbPath).absolutePath());
    const QString backupDirectoryPath = databaseDirectory.filePath(QStringLiteral(".backups"));
    if (!QDir().mkpath(backupDirectoryPath)) return;
    const QString databaseBaseName = QFileInfo(m_dbPath).completeBaseName();
    QDir backupDirectory(backupDirectoryPath);
    const QFileInfoList existing = backupDirectory.entryInfoList(
        {QStringLiteral("*_%1.db").arg(databaseBaseName)}, QDir::Files, QDir::Time);
    if (!existing.isEmpty()
        && existing.first().lastModified().secsTo(QDateTime::currentDateTime()) < 24 * 60 * 60)
        return;

    const QString fileName = QStringLiteral("%1_%2.db")
                                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")),
                                      databaseBaseName);
    const QString target = backupDirectory.filePath(fileName);
    if (m_db.createFullBackup(target)) {
        logOperation(QStringLiteral("每日数据库备份"), target);
    } else {
        showTempStatus(QStringLiteral("每日数据库备份失败：%1").arg(m_db.lastError()));
    }
}
