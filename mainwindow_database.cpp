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

    // 关闭数据库连接, 确保所有数据刷盘后再复制
    m_db.close();
    if (QFile::exists(path)) QFile::remove(path);
    if (!QFile::copy(m_dbPath, path)) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("导出失败, 可能是目标路径不可写。"));
        m_db.open(m_dbPath);
        m_db.initSchema();
        return;
    }
    m_db.open(m_dbPath);
    m_db.initSchema();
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

    // 二次确认 (导入会覆盖当前数据)
    auto ret = QMessageBox::question(this, QStringLiteral("确认导入"),
        QStringLiteral("导入将覆盖当前所有人员数据；程序会先保留当前数据库备份。\n确定要导入 \"%1\" 吗?")
            .arg(QFileInfo(path).fileName()));
    if (ret != QMessageBox::Yes) return;

    // 关闭当前数据库, 用源文件覆盖, 再重新打开
    m_db.close();
    // 备份当前数据库 (以防用户反悔)
    QString backup = m_dbPath + QStringLiteral(".bak");
    if (QFile::exists(backup)) QFile::remove(backup);
    QFile::copy(m_dbPath, backup);
    // 覆盖
    if (QFile::exists(m_dbPath)) QFile::remove(m_dbPath);
    if (!QFile::copy(path, m_dbPath)) {
        QMessageBox::warning(this, QStringLiteral("失败"),
            QStringLiteral("导入失败, 可能是源文件被占用或目标路径不可写。\n已自动恢复原数据库。"));
        QFile::copy(backup, m_dbPath); // 恢复
    }
    m_db.open(m_dbPath);
    m_db.initSchema();
    onRefresh();
    refreshFilters();
    updateStatus();
    QMessageBox::information(this, QStringLiteral("成功"),
        QStringLiteral("数据库已导入, 共 %1 名学生。\n(原数据库已备份为 students.db.bak)")
            .arg(m_db.count()));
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
