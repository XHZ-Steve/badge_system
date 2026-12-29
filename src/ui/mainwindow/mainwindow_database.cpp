#include "mainwindow.h"
#include "backupmanager.h"
#include "photoimporter.h"
#include "tableimport.h"
#include "uikit.h"

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

namespace {
bool copyFileAtomically(const QString &sourcePath, const QString &targetPath)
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

QString commonBrokenPrefix(const QVector<Student> &students)
{
    QStringList dirs;
    for (const Student &s : students) {
        const QString p = s.photoPath.trimmed();
        if (p.isEmpty() || QFileInfo::exists(p)) continue;
        const QString dir = QFileInfo(QDir::fromNativeSeparators(p)).path();
        if (!dir.isEmpty()) dirs.append(dir);
    }
    if (dirs.isEmpty()) return {};
    QStringList prefix = dirs.first().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (int i = 1; i < dirs.size() && !prefix.isEmpty(); ++i) {
        const QStringList parts = dirs.at(i).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        int keep = 0;
        while (keep < prefix.size() && keep < parts.size()
               && prefix.at(keep).compare(parts.at(keep), Qt::CaseInsensitive) == 0) {
            ++keep;
        }
        prefix = prefix.mid(0, keep);
    }
    if (prefix.size() < 2) return {};
    return prefix.join(QLatin1Char('/'));
}
} // namespace

void MainWindow::onExportDb()
{
    const QString defaultName = QStringLiteral("students_%1.db")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出数据库"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))
            .filePath(defaultName),
        QStringLiteral("数据库文件 (*.db);;所有文件 (*.*)"));
    if (path.isEmpty()) return;

    if (QFileInfo(path).absoluteFilePath().compare(QFileInfo(m_dbPath).absoluteFilePath(),
                                                     Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("不能导出到当前正在使用的数据库。"));
        return;
    }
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
                             QStringLiteral("数据库已导出到：\n%1").arg(path));
    logOperation(QStringLiteral("导出数据库"), path);
}

void MainWindow::onImportDb()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入数据库"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStringLiteral("数据库文件 (*.db);;所有文件 (*.*)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).absoluteFilePath().compare(QFileInfo(m_dbPath).absoluteFilePath(),
                                                     Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("所选文件就是当前数据库。"));
        return;
    }

    QString validationError;
    QTemporaryDir stagedDirectory;
    if (!stagedDirectory.isValid()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("无法创建导入临时目录。"));
        return;
    }
    const QString stagedPath = QDir(stagedDirectory.path()).filePath(QStringLiteral("import.db"));
    QVector<Student> sourceStudents;
    int sourceTaskCount = 0;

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
                if (!query.exec(QStringLiteral("VACUUM INTO '%1'").arg(escaped))) {
                    validationError = query.lastError().text();
                } else {
                    if (query.exec(QStringLiteral(
                            "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path FROM students"))) {
                        QMap<int, QMap<QString, QString>> extrasBySrcId;
                        QSqlQuery eq(check);
                        if (eq.exec(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type='table' AND name='student_extra'"))
                            && eq.next()) {
                            if (eq.exec(QStringLiteral("SELECT student_id,field_name,field_value FROM student_extra"))) {
                                while (eq.next()) {
                                    extrasBySrcId[eq.value(0).toInt()]
                                        .insert(eq.value(1).toString(), eq.value(2).toString());
                                }
                            }
                        }
                        while (query.next()) {
                            Student s;
                            s.id = query.value(0).toInt();
                            s.cohort = query.value(1).toString();
                            s.department = query.value(2).toString();
                            s.className = query.value(3).toString();
                            s.name = query.value(4).toString();
                            s.gender = query.value(5).toString();
                            s.boarding = query.value(6).toString();
                            s.photoPath = query.value(7).toString();
                            s.extras = extrasBySrcId.value(s.id);
                            sourceStudents.append(s);
                        }
                    }
                    if (query.exec(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type='table' AND name='print_tasks'"))
                        && query.next()
                        && query.exec(QStringLiteral("SELECT COUNT(*) FROM print_tasks"))
                        && query.next()) {
                        sourceTaskCount = query.value(0).toInt();
                    }
                }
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

    const QVector<Student> existingFormal = m_db.getAll();
    QMap<int, QMap<QString, QString>> existingExtras;
    for (const Student &s : existingFormal) {
        const auto ex = m_db.extrasOf(s.id);
        if (!ex.isEmpty()) existingExtras.insert(s.id, ex);
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("导入数据库"));
    dlg.resize(500, 260);
    auto *layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    auto *summaryLabel = new QLabel(&dlg);
    summaryLabel->setWordWrap(true);
    layout->addWidget(summaryLabel);

    auto *mergeRadio = new QRadioButton(QStringLiteral("合并人员到当前数据库（推荐）"), &dlg);
    auto *replaceRadio = new QRadioButton(QStringLiteral("完全替换当前数据库（自动备份当前库）"), &dlg);
    mergeRadio->setChecked(true);
    auto *modeGroup = new QButtonGroup(&dlg);
    modeGroup->addButton(mergeRadio);
    modeGroup->addButton(replaceRadio);
    layout->addWidget(mergeRadio);

    auto *stratRow = new QHBoxLayout;
    stratRow->setContentsMargins(24, 0, 0, 0);
    auto *stratLabel = new QLabel(QStringLiteral("重复人员处理："), &dlg);
    auto *stratCombo = new QComboBox(&dlg);
    stratCombo->addItem(QStringLiteral("仅补全空字段（推荐）"), static_cast<int>(TableImport::DuplicateStrategy::FillEmpty));
    stratCombo->addItem(QStringLiteral("跳过已有人员"), static_cast<int>(TableImport::DuplicateStrategy::SkipExisting));
    stratCombo->addItem(QStringLiteral("覆盖更新已有人员"), static_cast<int>(TableImport::DuplicateStrategy::OverwriteExisting));
    stratRow->addWidget(stratLabel);
    stratRow->addWidget(stratCombo, 1);
    layout->addLayout(stratRow);

    layout->addWidget(replaceRadio);
    layout->addStretch();

    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto *okBtn = new QPushButton(QStringLiteral("开始导入"), &dlg);
    UiKit::setButtonVariant(okBtn, QStringLiteral("primary"));
    layout->addWidget(UiKit::makeDialogFooter(okBtn, cancelBtn));

    const QString fileName = QFileInfo(path).fileName();
    auto refreshSummary = [&]() {
        const bool isMerge = mergeRadio->isChecked();
        stratLabel->setEnabled(isMerge);
        stratCombo->setEnabled(isMerge);
        const auto strategy = static_cast<TableImport::DuplicateStrategy>(
            stratCombo->currentData().toInt());
        const auto preview = TableImport::planImport(
            sourceStudents, existingFormal, existingExtras, strategy);
        if (isMerge) {
            summaryLabel->setText(
                QStringLiteral("文件：%1\n源库：人员 %2 人 · 打印任务 %3 条\n合并预览：新增 %4 人 · 更新 %5 人 · 跳过 %6 人")
                    .arg(fileName)
                    .arg(sourceStudents.size())
                    .arg(sourceTaskCount)
                    .arg(preview.insertCount)
                    .arg(preview.updateCount)
                    .arg(preview.skipCount));
        } else {
            summaryLabel->setText(
                QStringLiteral("文件：%1\n源库：人员 %2 人 · 打印任务 %3 条\n注意：将完全覆盖当前数据库（当前 %4 人），原库会自动备份。")
                    .arg(fileName)
                    .arg(sourceStudents.size())
                    .arg(sourceTaskCount)
                    .arg(existingFormal.size()));
        }
    };
    QObject::connect(mergeRadio, &QRadioButton::toggled, &dlg, refreshSummary);
    QObject::connect(stratCombo, QOverload<int>::of(&QComboBox::activated), &dlg, refreshSummary);
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    UiKit::polishDialog(&dlg);
    refreshSummary();

    if (dlg.exec() != QDialog::Accepted) return;

    if (mergeRadio->isChecked()) {
        const auto strategy = static_cast<TableImport::DuplicateStrategy>(
            stratCombo->currentData().toInt());
        const auto plan = TableImport::planImport(
            sourceStudents, existingFormal, existingExtras, strategy);
        if (plan.toInsert.isEmpty() && plan.toUpdate.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("无需合并"),
                                     QStringLiteral("没有可新增或更新的人员记录。"));
            return;
        }
        const QString historyLabel = QStringLiteral("合并数据库 %1：新增 %2 · 更新 %3")
                                         .arg(fileName)
                                         .arg(plan.insertCount)
                                         .arg(plan.updateCount);
        if (!m_db.batchUpsert(plan.toInsert, plan.toUpdate, historyLabel)) {
            QMessageBox::critical(this, QStringLiteral("合并失败"), m_db.lastError());
            return;
        }
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        updateStatus();
        scheduleFaceIndex();
        const QString msg = QStringLiteral("已合并 %1：新增 %2 人 · 更新 %3 人 · 跳过 %4 人")
                                .arg(fileName)
                                .arg(plan.insertCount)
                                .arg(plan.updateCount)
                                .arg(plan.skipCount);
        showTempStatus(msg);
        logOperation(QStringLiteral("合并数据库"), msg);
        QMessageBox::information(this, QStringLiteral("合并完成"), msg);
        return;
    }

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
    refreshBadgeList();
    updateStatus();
    scheduleFaceIndex();
    QMessageBox::information(this, QStringLiteral("成功"),
                             QStringLiteral("数据库已替换，共 %1 名学生。\n原数据库备份：%2")
                                 .arg(m_db.count()).arg(backup));
    logOperation(QStringLiteral("导入数据库"), path);
}

void MainWindow::onRelocatePhotoPaths()
{
    const QVector<Student> students = m_db.getAll();
    const PhotoRelocationResult initial = relocateBrokenPhotoPaths(students, QString(), QString());
    if (initial.brokenCount == 0) {
        QMessageBox::information(this, QStringLiteral("重定位照片路径"),
                                 QStringLiteral("共 %1 名人员已关联照片，所有路径均有效，无需修复。")
                                     .arg(initial.totalWithPhotos));
        return;
    }

    QMap<int, Student> byId;
    for (const Student &s : students) byId.insert(s.id, s);

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("重定位照片路径"));
    dlg.resize(860, 560);
    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    auto *statusLabel = new QLabel(
        QStringLiteral("共 %1 人已关联照片 · 有效 %2 · 失效 %3")
            .arg(initial.totalWithPhotos).arg(initial.validCount).arg(initial.brokenCount),
        &dlg);
    root->addWidget(statusLabel);

    auto *form = new QFormLayout;
    auto *oldPrefixEdit = new QLineEdit(commonBrokenPrefix(students), &dlg);
    oldPrefixEdit->setPlaceholderText(QStringLiteral("可选，例如 C:/Users/旧电脑/Desktop/学生照片"));

    auto *newRootRow = new QHBoxLayout;
    auto *newRootEdit = new QLineEdit(&dlg);
    newRootEdit->setPlaceholderText(QStringLiteral("选择当前电脑上的照片根目录"));
    auto *browseBtn = new QPushButton(QStringLiteral("浏览…"), &dlg);
    newRootRow->addWidget(newRootEdit, 1);
    newRootRow->addWidget(browseBtn);

    form->addRow(QStringLiteral("原路径前缀："), oldPrefixEdit);
    form->addRow(QStringLiteral("新照片根目录："), newRootRow);
    root->addLayout(form);

    auto *table = new QTableWidget(0, 4, &dlg);
    table->setHorizontalHeaderLabels({
        QStringLiteral("姓名"), QStringLiteral("班级"),
        QStringLiteral("原路径"), QStringLiteral("修复后路径")
    });
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    UiKit::configureTable(table, {
        {0, 74, 8}, {1, 96, 12}, {2, 260, 32}, {3, 260, 32}
    });
    root->addWidget(table, 1);

    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto *applyBtn = new QPushButton(QStringLiteral("应用修复 (0)"), &dlg);
    UiKit::setButtonVariant(applyBtn, QStringLiteral("primary"));
    applyBtn->setEnabled(false);
    root->addWidget(UiKit::makeDialogFooter(applyBtn, cancelBtn));

    PhotoRelocationResult current;
    auto refreshPreview = [&]() {
        const QString newRoot = newRootEdit->text().trimmed();
        if (newRoot.isEmpty() || !QDir(newRoot).exists()) {
            current = {};
            table->setRowCount(0);
            applyBtn->setText(QStringLiteral("应用修复 (0)"));
            applyBtn->setEnabled(false);
            statusLabel->setText(
                QStringLiteral("共 %1 人已关联照片 · 有效 %2 · 失效 %3")
                    .arg(initial.totalWithPhotos).arg(initial.validCount).arg(initial.brokenCount));
            return;
        }
        current = relocateBrokenPhotoPaths(students, oldPrefixEdit->text(), newRoot);
        const int fixed = current.repairedPaths.size();
        statusLabel->setText(
            QStringLiteral("共 %1 人已关联照片 · 有效 %2 · 失效 %3 · 可修复 %4 · 仍缺失 %5")
                .arg(current.totalWithPhotos).arg(current.validCount)
                .arg(current.brokenCount).arg(fixed).arg(current.stillMissingCount));

        table->setRowCount(fixed);
        int row = 0;
        for (auto it = current.repairedPaths.cbegin(); it != current.repairedPaths.cend(); ++it, ++row) {
            const Student s = byId.value(it.key());
            table->setItem(row, 0, new QTableWidgetItem(s.name));
            table->setItem(row, 1, new QTableWidgetItem(s.className));
            auto *oldItem = new QTableWidgetItem(s.photoPath);
            oldItem->setToolTip(s.photoPath);
            table->setItem(row, 2, oldItem);
            auto *newItem = new QTableWidgetItem(it.value());
            newItem->setToolTip(it.value());
            table->setItem(row, 3, newItem);
        }
        applyBtn->setText(QStringLiteral("应用修复 (%1)").arg(fixed));
        applyBtn->setEnabled(fixed > 0);
    };

    QObject::connect(browseBtn, &QPushButton::clicked, &dlg, [&] {
        const QString dir = QFileDialog::getExistingDirectory(
            &dlg, QStringLiteral("选择新照片根目录"),
            QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
        if (!dir.isEmpty()) newRootEdit->setText(QDir::cleanPath(dir));
    });
    QObject::connect(newRootEdit, &QLineEdit::textChanged, &dlg, refreshPreview);
    QObject::connect(oldPrefixEdit, &QLineEdit::textChanged, &dlg, refreshPreview);
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(applyBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    UiKit::polishDialog(&dlg);

    if (dlg.exec() != QDialog::Accepted || current.repairedPaths.isEmpty()) return;
    if (!m_db.updatePhotoPaths(current.repairedPaths)) {
        QMessageBox::critical(this, QStringLiteral("修复失败"), m_db.lastError());
        return;
    }
    scheduleFaceIndex();
    onRefresh();
    refreshBadgeList();
    const QString msg = QStringLiteral("已修复 %1 人照片路径（仍缺失 %2 人）")
                            .arg(current.repairedPaths.size())
                            .arg(current.stillMissingCount);
    showTempStatus(msg);
    logOperation(QStringLiteral("重定位照片路径"),
                 QStringLiteral("目录=%1 修复=%2 仍缺失=%3")
                     .arg(newRootEdit->text().trimmed())
                     .arg(current.repairedPaths.size())
                     .arg(current.stillMissingCount));
    QMessageBox::information(this, QStringLiteral("修复完成"), msg);
}

void MainWindow::ensureScheduledDatabaseBackup()
{
    if (m_dbPath.isEmpty() || !QFileInfo::exists(m_dbPath)) return;
    const QDir databaseDirectory(QFileInfo(m_dbPath).absolutePath());
    const QString backupDirectoryPath = databaseDirectory.filePath(QStringLiteral(".backups"));
    if (!QDir().mkpath(backupDirectoryPath)) return;
    const QString databaseBaseName = QFileInfo(m_dbPath).completeBaseName();
    const QList<BackupManager::BackupEntry> existing =
        BackupManager::listBackups(backupDirectoryPath, databaseBaseName);
    if (!BackupManager::shouldRunAutoBackup(existing, m_backupIntervalHours))
        return;

    const QString fileName = BackupManager::makeBackupFileName(databaseBaseName, /*manual=*/false);
    const QString target = QDir(backupDirectoryPath).filePath(fileName);
    if (m_db.createFullBackup(target)) {
        const qint64 maxBytes = qint64(qMax(10, m_backupMaxSizeMb)) * 1024LL * 1024LL;
        const BackupManager::PruneResult pruned =
            BackupManager::pruneAutoBackups(backupDirectoryPath, databaseBaseName, maxBytes, target);
        if (pruned.removedCount > 0) {
            logOperation(QStringLiteral("自动数据库备份"),
                         QStringLiteral("%1（已自动清理 %2 份旧自动备份，释放 %3）")
                             .arg(target)
                             .arg(pruned.removedCount)
                             .arg(BackupManager::formatSize(pruned.freedBytes)));
        } else {
            logOperation(QStringLiteral("自动数据库备份"), target);
        }
    } else {
        showTempStatus(QStringLiteral("自动数据库备份失败：%1").arg(m_db.lastError()));
    }
}

namespace {
int readBackupStudentCount(const QString &dbPath)
{
    int count = -1;
    const QString connName = QStringLiteral("backup_inspect_")
                             + QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        db.setDatabaseName(dbPath);
        if (db.open()) {
            QSqlQuery q(db);
            if (q.exec(QStringLiteral(
                    "SELECT 1 FROM sqlite_master WHERE type='table' AND name='students'"))
                && q.next()
                && q.exec(QStringLiteral("SELECT COUNT(*) FROM students"))
                && q.next()) {
                count = q.value(0).toInt();
            }
            q.finish();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connName);
    return count;
}

bool validateBackupDatabase(const QString &dbPath, QString *error)
{
    bool ok = false;
    QString errMsg;
    const QString connName = QStringLiteral("backup_validate_")
                             + QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        db.setDatabaseName(dbPath);
        if (!db.open()) {
            errMsg = db.lastError().text();
        } else {
            QSqlQuery q(db);
            if (!q.exec(QStringLiteral("PRAGMA quick_check")) || !q.next()
                || q.value(0).toString() != QStringLiteral("ok")) {
                errMsg = QStringLiteral("SQLite 完整性检查未通过");
            } else if (!q.exec(QStringLiteral(
                           "SELECT 1 FROM sqlite_master WHERE type='table' AND name='students'"))
                       || !q.next()) {
                errMsg = QStringLiteral("备份文件中缺少 students 人员表");
            } else {
                ok = true;
            }
            q.finish();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connName);
    if (!ok && error) *error = errMsg;
    return ok;
}
} // namespace

void MainWindow::onBackupManager()
{
    if (m_dbPath.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("数据库备份管理"),
                                 QStringLiteral("当前未打开数据库。"));
        return;
    }

    const QString backupDir = QDir(QFileInfo(m_dbPath).absolutePath())
                                  .filePath(QStringLiteral(".backups"));
    QDir().mkpath(backupDir);
    const QString dbBaseName = QFileInfo(m_dbPath).completeBaseName();

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("数据库备份管理"));
    dlg.resize(840, 500);
    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    auto *policyLabel = new QLabel(&dlg);
    policyLabel->setWordWrap(true);
    UiKit::setTone(policyLabel, QStringLiteral("muted"));
    root->addWidget(policyLabel);

    auto *table = new QTableWidget(0, 5, &dlg);
    table->setHorizontalHeaderLabels({
        QStringLiteral("备份时间"),
        QStringLiteral("类型"),
        QStringLiteral("大小"),
        QStringLiteral("人员数"),
        QStringLiteral("文件名")
    });
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    UiKit::configureTable(table, {
        {0, 148, 18},
        {1, 96, 12},
        {2, 86, 11},
        {3, 72, 9},
        {4, 240, 40},
    });
    root->addWidget(table, 1);

    auto *manualBtn = new QPushButton(QStringLiteral("立即手动备份"), &dlg);
    UiKit::setButtonVariant(manualBtn, QStringLiteral("primary"));
    auto *restoreBtn = new QPushButton(QStringLiteral("回滚到此备份"), &dlg);
    auto *deleteBtn = new QPushButton(QStringLiteral("删除所选"), &dlg);
    auto *openDirBtn = new QPushButton(QStringLiteral("打开备份目录"), &dlg);
    auto *closeBtn = new QPushButton(QStringLiteral("关闭"), &dlg);
    root->addWidget(UiKit::makeDialogFooter(
        manualBtn, closeBtn, {restoreBtn, deleteBtn, openDirBtn}));

    QList<BackupManager::BackupEntry> entries;
    auto refreshList = [&](const QString &selectPath = QString()) {
        entries = BackupManager::listBackups(backupDir, dbBaseName);
        int manualCount = 0;
        int autoCount = 0;
        qint64 totalBytes = 0;
        for (const auto &e : std::as_const(entries)) {
            totalBytes += qMax<qint64>(0, e.sizeBytes);
            if (e.isManual) ++manualCount;
            else ++autoCount;
        }
        policyLabel->setText(
            QStringLiteral("自动备份策略：每 %1 小时一次 · 空间上限 %2 MB（超出上限仅自动删除自动备份，手动备份永久保留）\n"
                           "当前备份：共 %3 份（手动 %4 / 自动 %5） · 总大小 %6")
                .arg(m_backupIntervalHours)
                .arg(m_backupMaxSizeMb)
                .arg(entries.size())
                .arg(manualCount)
                .arg(autoCount)
                .arg(BackupManager::formatSize(totalBytes)));

        table->blockSignals(true);
        table->setRowCount(entries.size());
        int selectRow = -1;
        for (int i = 0; i < entries.size(); ++i) {
            const auto &e = entries.at(i);
            if (!selectPath.isEmpty()
                && QFileInfo(e.filePath).absoluteFilePath().compare(
                       QFileInfo(selectPath).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
                selectRow = i;
            }
            auto *timeItem = new QTableWidgetItem(
                e.modifiedAt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
            timeItem->setData(Qt::UserRole, e.filePath);
            auto *kindItem = new QTableWidgetItem(e.kindLabel);
            kindItem->setTextAlignment(Qt::AlignCenter);
            if (e.isManual) {
                QFont f = kindItem->font();
                f.setBold(true);
                kindItem->setFont(f);
                kindItem->setForeground(QColor(QStringLiteral("#007acc")));
            }
            auto *sizeItem = new QTableWidgetItem(BackupManager::formatSize(e.sizeBytes));
            sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            const int studentCnt = readBackupStudentCount(e.filePath);
            auto *countItem = new QTableWidgetItem(
                studentCnt >= 0 ? QString::number(studentCnt) : QStringLiteral("—"));
            countItem->setTextAlignment(Qt::AlignCenter);
            auto *nameItem = new QTableWidgetItem(e.fileName);
            nameItem->setToolTip(QDir::toNativeSeparators(e.filePath));

            table->setItem(i, 0, timeItem);
            table->setItem(i, 1, kindItem);
            table->setItem(i, 2, sizeItem);
            table->setItem(i, 3, countItem);
            table->setItem(i, 4, nameItem);
        }
        table->blockSignals(false);
        if (selectRow >= 0) table->selectRow(selectRow);
        else if (!entries.isEmpty()) table->selectRow(0);
        const bool hasSel = table->currentRow() >= 0;
        restoreBtn->setEnabled(hasSel);
        deleteBtn->setEnabled(hasSel);
    };

    auto currentEntry = [&]() -> const BackupManager::BackupEntry * {
        const int row = table->currentRow();
        if (row < 0 || row >= entries.size()) return nullptr;
        return &entries.at(row);
    };

    QObject::connect(table, &QTableWidget::itemSelectionChanged, &dlg, [&] {
        const bool hasSel = table->currentRow() >= 0 && table->currentRow() < entries.size();
        restoreBtn->setEnabled(hasSel);
        deleteBtn->setEnabled(hasSel);
    });

    QObject::connect(manualBtn, &QPushButton::clicked, &dlg, [&] {
        if (!QDir().mkpath(backupDir)) {
            QMessageBox::warning(&dlg, QStringLiteral("备份失败"),
                                 QStringLiteral("无法创建备份目录。"));
            return;
        }
        QString fileName = BackupManager::makeBackupFileName(dbBaseName, /*manual=*/true);
        QString target = QDir(backupDir).filePath(fileName);
        if (QFileInfo::exists(target)) {
            fileName = BackupManager::makeBackupFileName(
                dbBaseName, /*manual=*/true, QDateTime::currentDateTime(),
                QStringLiteral("manual_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(4)));
            target = QDir(backupDir).filePath(fileName);
        }
        if (!m_db.createFullBackup(target)) {
            QMessageBox::warning(&dlg, QStringLiteral("备份失败"),
                                 QStringLiteral("创建手动备份失败：%1").arg(m_db.lastError()));
            return;
        }
        logOperation(QStringLiteral("手动数据库备份"), target);
        showTempStatus(QStringLiteral("已创建手动备份：%1").arg(QFileInfo(target).fileName()));
        refreshList(target);
    });

    QObject::connect(restoreBtn, &QPushButton::clicked, &dlg, [&] {
        const auto *entry = currentEntry();
        if (!entry) return;
        QString valErr;
        if (!validateBackupDatabase(entry->filePath, &valErr)) {
            QMessageBox::warning(&dlg, QStringLiteral("无法回滚"),
                                 QStringLiteral("所选备份未通过校验：%1").arg(valErr));
            return;
        }
        const QString msg = QStringLiteral(
            "确定要将当前数据库回滚到以下备份吗？\n\n"
            "时间：%1\n类型：%2\n文件：%3\n\n"
            "回滚前系统会自动生成一份“回滚前备份”，以防误操作。")
            .arg(entry->modifiedAt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                 entry->kindLabel, entry->fileName);
        if (QMessageBox::question(&dlg, QStringLiteral("确认回滚数据库"), msg,
                                  QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        const QString safetyName = BackupManager::makeBackupFileName(
            dbBaseName, /*manual=*/false, QDateTime::currentDateTime(),
            QStringLiteral("before_restore_%1")
                .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(6)));
        const QString safetyPath = QDir(backupDir).filePath(safetyName);
        if (!m_db.createFullBackup(safetyPath)) {
            QMessageBox::warning(&dlg, QStringLiteral("回滚中止"),
                                 QStringLiteral("回滚前自动备份失败：%1").arg(m_db.lastError()));
            return;
        }

        const QString chosenPath = entry->filePath;
        m_db.close();
        if (!copyFileAtomically(chosenPath, m_dbPath)) {
            const bool reopened = m_db.open(m_dbPath) && m_db.initSchema();
            QMessageBox::critical(&dlg, QStringLiteral("回滚失败"),
                                  reopened ? QStringLiteral("无法写入目标数据库，已保留原数据库。")
                                           : QStringLiteral("写入与重开均失败，请从备份恢复：%1").arg(safetyPath));
            if (!reopened) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
            return;
        }
        if (!m_db.open(m_dbPath) || !m_db.initSchema()) {
            const QString err = m_db.lastError();
            m_db.close();
            const bool restored = copyFileAtomically(safetyPath, m_dbPath);
            const bool reopened = m_db.open(m_dbPath) && m_db.initSchema();
            QMessageBox::critical(&dlg, QStringLiteral("回滚失败"),
                                  QStringLiteral("回滚库初始化失败：%1\n%2")
                                      .arg(err, restored && reopened
                                                    ? QStringLiteral("已自动恢复至回滚前状态。")
                                                    : QStringLiteral("自动恢复失败，备份：%1").arg(safetyPath)));
            if (!reopened) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
            return;
        }

        onRefresh();
        refreshFilters();
        refreshBadgeList();
        refreshPrintTasks();
        updateStatus();
        scheduleFaceIndex();
        logOperation(QStringLiteral("回滚数据库"), QFileInfo(chosenPath).fileName());
        showTempStatus(QStringLiteral("已回滚到备份：%1").arg(QFileInfo(chosenPath).fileName()));
        refreshList(chosenPath);
        QMessageBox::information(&dlg, QStringLiteral("回滚完成"),
                                 QStringLiteral("数据库已回滚到：\n%1\n\n当前人员总数：%2")
                                     .arg(QFileInfo(chosenPath).fileName())
                                     .arg(m_db.count()));
    });

    QObject::connect(deleteBtn, &QPushButton::clicked, &dlg, [&] {
        const auto *entry = currentEntry();
        if (!entry) return;
        const QString prompt = entry->isManual
            ? QStringLiteral("确定删除此手动备份？\n%1\n删除后无法恢复。").arg(entry->fileName)
            : QStringLiteral("确定删除此备份？\n%1").arg(entry->fileName);
        if (QMessageBox::question(&dlg, QStringLiteral("删除备份"), prompt,
                                  QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        if (!QFile::remove(entry->filePath)) {
            QMessageBox::warning(&dlg, QStringLiteral("删除失败"),
                                 QStringLiteral("无法删除文件：%1").arg(entry->fileName));
            return;
        }
        logOperation(QStringLiteral("删除数据库备份"), entry->fileName);
        refreshList();
    });

    QObject::connect(openDirBtn, &QPushButton::clicked, &dlg, [&] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(backupDir));
    });
    QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    UiKit::polishDialog(&dlg);
    refreshList();
    dlg.exec();
}
