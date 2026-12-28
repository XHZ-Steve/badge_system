#include "mainwindow.h"
#include "xlsxreader.h"
#include "photoimporter.h"
#include "rosterimporter.h"
#include "rosterstaging.h"
#include "tablestatusdelegate.h"

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
#endif
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QUrl>
#include <QtConcurrentRun>

namespace {

QString rosterDefaultDirectory()
{
    const QString besideExe = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("resources/花名册"));
    if (QDir(besideExe).exists()) return besideExe;
    const QString source = QDir(QCoreApplication::applicationDirPath())
                               .filePath(QStringLiteral("../resources/花名册"));
    return QDir(source).exists() ? QDir(source).absolutePath()
                                 : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString formalIdentity(const Student &student)
{
    QString cohort = student.cohort.trimmed();
    cohort.remove(QRegularExpression(QStringLiteral("[届级年]$")));
    QString className = student.className.trimmed();
    if (!cohort.isEmpty() && className.startsWith(cohort)) className.remove(0, cohort.size());
    return cohort + QChar(0x1f) + className
           + QChar(0x1f) + student.name.trimmed();
}

} // namespace

void MainWindow::onImportRoster()
{
    RosterStaging staging;
    const QString stagingPath = QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db"));
    if (!staging.open(stagingPath)) {
        QMessageBox::critical(this, QStringLiteral("花名册暂存库"),
                              QStringLiteral("无法打开暂存数据库：%1").arg(staging.lastError()));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("花名册人员暂存"));
    dialog.resize(980, 620);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(&dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *stagingTabs = new QTabWidget(&dialog);
    auto createStagingTable = [&]() {
        auto *table = new QTableWidget(stagingTabs);
        preserveTableStatusOnSelection(table);
        table->setColumnCount(10);
        table->setHorizontalHeaderLabels({QStringLiteral("届数"), QStringLiteral("专业部"),
                                          QStringLiteral("班级"), QStringLiteral("姓名"),
                                          QStringLiteral("性别"), QStringLiteral("走读/住宿"),
                                          QStringLiteral("照片"), QStringLiteral("花名册来源"),
                                          QStringLiteral("补全来源"), QStringLiteral("更新时间")});
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        const int widths[] = {62, 130, 130, 92, 54, 88, 150, 150, 150, 145};
        for (int column = 0; column < 10; ++column) table->setColumnWidth(column, widths[column]);
        return table;
    };
    auto *pendingTable = createStagingTable();
    auto *readyTable = createStagingTable();
    stagingTabs->addTab(pendingTable, QStringLiteral("待补全"));
    stagingTabs->addTab(readyTable, QStringLiteral("待分发"));
    layout->addWidget(stagingTabs, 1);
    auto *workflowButtons = new QHBoxLayout;
    auto *buttons = new QHBoxLayout;
    auto *importButton = new QPushButton(QStringLiteral("导入花名册…"), &dialog);
    auto *matchAccessButton = new QPushButton(QStringLiteral("导入门禁并匹配…"), &dialog);
    auto *matchExcelButton = new QPushButton(QStringLiteral("导入表格并匹配…"), &dialog);
    auto *matchPhotosButton = new QPushButton(QStringLiteral("导入照片并匹配…"), &dialog);
    auto *deleteButton = new QPushButton(QStringLiteral("删除选中"), &dialog);
    auto *distributeButton = new QPushButton(QStringLiteral("将选中人员加入正式库"), &dialog);
    auto *distributeAllButton = new QPushButton(QStringLiteral("分发全部就绪人员"), &dialog);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    workflowButtons->addWidget(importButton);
    workflowButtons->addWidget(matchAccessButton);
    workflowButtons->addWidget(matchExcelButton);
    workflowButtons->addWidget(matchPhotosButton);
    workflowButtons->addStretch();
    buttons->addWidget(deleteButton);
    buttons->addStretch();
    buttons->addWidget(distributeButton);
    buttons->addWidget(distributeAllButton);
    buttons->addWidget(closeButton);
    layout->addLayout(workflowButtons);
    layout->addLayout(buttons);

    auto reload = [&]() {
        const QVector<StagedRosterStudent> items = staging.all();
        QVector<StagedRosterStudent> pending;
        QVector<StagedRosterStudent> ready;
        for (const auto &item : items) (item.isReady() ? ready : pending).append(item);
        auto populate = [](QTableWidget *table, const QVector<StagedRosterStudent> &rows) {
            table->setRowCount(rows.size());
            for (int row = 0; row < rows.size(); ++row) {
                const auto &item = rows.at(row);
                const QString photo = item.student.photoPath.isEmpty()
                                          ? QStringLiteral("未关联")
                                          : QFileInfo(item.student.photoPath).fileName();
                const QString updated = item.matchedAt.isEmpty() ? item.importedAt : item.matchedAt;
                const QStringList values = {item.student.cohort, item.student.department,
                                            item.student.className, item.student.name,
                                            item.student.gender, item.student.boarding, photo,
                                            item.sourceFile, item.matchedSource, updated};
                for (int column = 0; column < values.size(); ++column) {
                    auto *cellItem = new QTableWidgetItem(values.at(column));
                    if (column == 0) cellItem->setData(Qt::UserRole, item.id);
                    if (column == 6 && !item.student.photoPath.isEmpty())
                        cellItem->setToolTip(item.student.photoPath);
                    table->setItem(row, column, cellItem);
                }
            }
        };
        populate(pendingTable, pending);
        populate(readyTable, ready);
        stagingTabs->setTabText(0, QStringLiteral("待补全 %1").arg(pending.size()));
        stagingTabs->setTabText(1, QStringLiteral("待分发 %1").arg(ready.size()));
        summary->setText(QStringLiteral("共暂存 %1 人 · 待补全 %2 人 · 待分发 %3 人。补全数据只进入待分发，由你确认后才写入正式人员库。")
                             .arg(items.size()).arg(pending.size()).arg(ready.size()));
        distributeButton->setEnabled(!ready.isEmpty());
        distributeAllButton->setEnabled(!ready.isEmpty());
    };
    reload();

    // 不在隐藏的 exec() 模态窗口后面继续打开文件选择器。Windows 会继续把隐藏窗口
    // 当作模态输入接收者，导致文件选择器/结果框关闭后整个进程看似“无法聚焦”。
    std::function<void()> deferredMatchingImport;
    connect(matchAccessButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImportAccessControl(); };
                dialog.accept();
            });
    connect(matchExcelButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImport(); };
                dialog.accept();
            });
    connect(matchPhotosButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImportPhotos(); };
                dialog.accept();
            });

    connect(importButton, &QPushButton::clicked, &dialog, [&]() {
        const QStringList files = QFileDialog::getOpenFileNames(
            &dialog, QStringLiteral("选择花名册（可多选）"), rosterDefaultDirectory(),
            QStringLiteral("Excel 花名册 (*.xlsx *.xls)"));
        if (files.isEmpty()) return;
        struct ParsedRosterFile {
            QString path;
            QVector<Student> students;
        };
        QVector<ParsedRosterFile> parsedFiles;
        QStringList failures;
        QProgressDialog parsingProgress(QStringLiteral("正在解析花名册…"), QStringLiteral("取消"),
                                        0, files.size(), &dialog);
        parsingProgress.setWindowTitle(QStringLiteral("导入花名册"));
        parsingProgress.setWindowModality(Qt::WindowModal);
        parsingProgress.setMinimumDuration(0);
        for (int fileIndex = 0; fileIndex < files.size(); ++fileIndex) {
            const QString file = files.at(fileIndex);
            parsingProgress.setLabelText(QStringLiteral("正在解析 %1\n%2 / %3")
                                             .arg(QFileInfo(file).fileName())
                                             .arg(fileIndex + 1).arg(files.size()));
            parsingProgress.setValue(fileIndex);
            QApplication::processEvents();
            if (parsingProgress.wasCanceled()) break;
            QString error;
            const QVector<XlsxSheet> sheets = XlsxReader::readAllSheets(file, &error);
            const RosterImportResult parsed = parseRosterSheets(sheets, QFileInfo(file).fileName());
            if (!parsed.error.isEmpty()) {
                failures.append(QStringLiteral("%1：%2").arg(QFileInfo(file).fileName(), parsed.error));
                continue;
            }
            parsedFiles.append({file, parsed.students});
        }
        parsingProgress.setValue(files.size());
        if (parsedFiles.isEmpty()) {
            QMessageBox::warning(&dialog, QStringLiteral("花名册导入失败"),
                                 failures.isEmpty() ? QStringLiteral("没有读取到可导入的人员。")
                                                    : failures.join(QLatin1Char('\n')));
            return;
        }

        // 先展示解析结果，再由用户按“届数 → 班级”选择本次导入范围。
        QMap<QString, QMap<QString, int>> groupCounts;
        QMap<QString, QString> groupLabels;
        for (const ParsedRosterFile &parsedFile : std::as_const(parsedFiles)) {
            for (const Student &student : parsedFile.students) {
                const QString key = student.cohort + QChar(0x1f) + student.department
                                    + QChar(0x1f) + student.className;
                ++groupCounts[student.cohort][key];
                groupLabels[key] = student.className + QStringLiteral(" · ") + student.department;
            }
        }
        QDialog selector(&dialog);
        selector.setWindowTitle(QStringLiteral("选择导入的届数与班级"));
        selector.resize(620, 620);
        auto *selectorLayout = new QVBoxLayout(&selector);
        auto *selectorHint = new QLabel(
            QStringLiteral("请选择本次需要导入的届数和班级。取消勾选届数会同时取消其全部班级。"),
            &selector);
        selectorHint->setWordWrap(true);
        selectorLayout->addWidget(selectorHint);
        auto *tree = new QTreeWidget(&selector);
        tree->setHeaderLabels({QStringLiteral("届数 / 班级"), QStringLiteral("人数")});
        tree->setRootIsDecorated(true);
        tree->setAlternatingRowColors(true);
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        for (auto cohortIt = groupCounts.cbegin(); cohortIt != groupCounts.cend(); ++cohortIt) {
            auto *cohortItem = new QTreeWidgetItem(tree);
            cohortItem->setText(0, cohortIt.key() + QStringLiteral("届"));
            cohortItem->setFlags(cohortItem->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
            cohortItem->setCheckState(0, Qt::Checked);
            int cohortCount = 0;
            for (auto classIt = cohortIt.value().cbegin(); classIt != cohortIt.value().cend(); ++classIt) {
                auto *classItem = new QTreeWidgetItem(cohortItem);
                classItem->setText(0, groupLabels.value(classIt.key()));
                classItem->setText(1, QString::number(classIt.value()));
                classItem->setData(0, Qt::UserRole, classIt.key());
                classItem->setFlags(classItem->flags() | Qt::ItemIsUserCheckable);
                classItem->setCheckState(0, Qt::Checked);
                cohortCount += classIt.value();
            }
            cohortItem->setText(1, QString::number(cohortCount));
            cohortItem->setExpanded(true);
        }
        selectorLayout->addWidget(tree, 1);
        auto *selectorActions = new QHBoxLayout;
        auto *selectAllButton = new QPushButton(QStringLiteral("全选"), &selector);
        auto *clearAllButton = new QPushButton(QStringLiteral("清空"), &selector);
        selectorActions->addWidget(selectAllButton);
        selectorActions->addWidget(clearAllButton);
        selectorActions->addStretch();
        auto *selectorButtons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &selector);
        selectorButtons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("导入选中班级"));
        selectorButtons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
        selectorActions->addWidget(selectorButtons);
        selectorLayout->addLayout(selectorActions);
        auto setAllChecked = [tree](Qt::CheckState state) {
            QSignalBlocker blocker(tree);
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                QTreeWidgetItem *cohortItem = tree->topLevelItem(i);
                cohortItem->setCheckState(0, state);
                for (int j = 0; j < cohortItem->childCount(); ++j)
                    cohortItem->child(j)->setCheckState(0, state);
            }
        };
        connect(selectAllButton, &QPushButton::clicked, &selector,
                [setAllChecked]() { setAllChecked(Qt::Checked); });
        connect(clearAllButton, &QPushButton::clicked, &selector,
                [setAllChecked]() { setAllChecked(Qt::Unchecked); });
        connect(selectorButtons, &QDialogButtonBox::accepted, &selector, &QDialog::accept);
        connect(selectorButtons, &QDialogButtonBox::rejected, &selector, &QDialog::reject);
        if (selector.exec() != QDialog::Accepted) return;

        QSet<QString> selectedGroups;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            const QTreeWidgetItem *cohortItem = tree->topLevelItem(i);
            for (int j = 0; j < cohortItem->childCount(); ++j) {
                const QTreeWidgetItem *classItem = cohortItem->child(j);
                if (classItem->checkState(0) == Qt::Checked)
                    selectedGroups.insert(classItem->data(0, Qt::UserRole).toString());
            }
        }
        if (selectedGroups.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("未导入"),
                                     QStringLiteral("没有选择任何届数或班级，本次未写入暂存库。"));
            return;
        }

        int imported = 0;
        int workbooks = 0;
        QProgressDialog writingProgress(QStringLiteral("正在写入选中人员…"), QStringLiteral("取消"),
                                        0, parsedFiles.size(), &dialog);
        writingProgress.setWindowTitle(QStringLiteral("导入花名册"));
        writingProgress.setWindowModality(Qt::WindowModal);
        writingProgress.setMinimumDuration(0);
        for (int fileIndex = 0; fileIndex < parsedFiles.size(); ++fileIndex) {
            const ParsedRosterFile &parsedFile = parsedFiles.at(fileIndex);
            writingProgress.setLabelText(QStringLiteral("正在写入 %1\n%2 / %3")
                                             .arg(QFileInfo(parsedFile.path).fileName())
                                             .arg(fileIndex + 1).arg(parsedFiles.size()));
            writingProgress.setValue(fileIndex);
            QApplication::processEvents();
            if (writingProgress.wasCanceled()) break;
            QVector<Student> selectedStudents;
            for (const Student &student : parsedFile.students) {
                const QString key = student.cohort + QChar(0x1f) + student.department
                                    + QChar(0x1f) + student.className;
                if (selectedGroups.contains(key)) selectedStudents.append(student);
            }
            if (selectedStudents.isEmpty()) continue;
            const int count = staging.upsert(selectedStudents, parsedFile.path);
            if (count != selectedStudents.size()) {
                failures.append(QStringLiteral("%1：写入暂存库失败（%2）")
                                    .arg(QFileInfo(parsedFile.path).fileName(), staging.lastError()));
                continue;
            }
            imported += count;
            ++workbooks;
        }
        writingProgress.setValue(parsedFiles.size());
        reload();
        QString message = QStringLiteral("已从 %1 个花名册导入 %2 个选中班级，共暂存 %3 名学生。重复人员已更新，不会重复新增。")
                              .arg(workbooks).arg(selectedGroups.size()).arg(imported);
        if (!failures.isEmpty()) message += QStringLiteral("\n\n未导入：\n%1").arg(failures.join(QLatin1Char('\n')));
        QMessageBox::information(&dialog, QStringLiteral("花名册导入完成"), message);
        logOperation(QStringLiteral("花名册人员导入"),
                     QStringLiteral("工作簿=%1 暂存=%2 失败=%3")
                         .arg(workbooks).arg(imported).arg(failures.size()));
    });
    connect(deleteButton, &QPushButton::clicked, &dialog, [&]() {
        QVector<int> ids;
        QTableWidget *table = stagingTabs->currentIndex() == 1 ? readyTable : pendingTable;
        const QModelIndexList rows = table->selectionModel()->selectedRows();
        for (const QModelIndex &index : rows)
            ids.append(table->item(index.row(), 0)->data(Qt::UserRole).toInt());
        if (ids.isEmpty()) return;
        if (QMessageBox::question(&dialog, QStringLiteral("删除暂存人员"),
                                  QStringLiteral("确定从暂存库删除选中的 %1 人吗？").arg(ids.size()))
            != QMessageBox::Yes) return;
        if (!staging.removeIds(ids))
            QMessageBox::warning(&dialog, QStringLiteral("删除失败"), staging.lastError());
        reload();
    });
    auto distribute = [&](bool allReady) {
        QVector<int> requestedIds;
        if (allReady) {
            for (int row = 0; row < readyTable->rowCount(); ++row)
                requestedIds.append(readyTable->item(row, 0)->data(Qt::UserRole).toInt());
        } else {
            const QModelIndexList rows = readyTable->selectionModel()->selectedRows();
            for (const QModelIndex &index : rows)
                requestedIds.append(readyTable->item(index.row(), 0)->data(Qt::UserRole).toInt());
        }
        if (requestedIds.isEmpty()) {
            stagingTabs->setCurrentIndex(1);
            QMessageBox::information(&dialog, QStringLiteral("待分发"),
                                     QStringLiteral("请先在“待分发”中选择需要加入正式库的人员。"));
            return;
        }
        const QSet<int> requested(requestedIds.cbegin(), requestedIds.cend());
        QVector<Student> students;
        QVector<int> distributedIds;
        QSet<QString> existing;
        for (const Student &student : m_db.getAll()) existing.insert(formalIdentity(student));
        int duplicateCount = 0;
        for (const StagedRosterStudent &item : staging.all()) {
            if (!requested.contains(item.id) || !item.isReady()) continue;
            if (existing.contains(formalIdentity(item.student))) {
                ++duplicateCount;
                continue;
            }
            students.append(item.student);
            distributedIds.append(item.id);
            existing.insert(formalIdentity(item.student));
        }
        if (students.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("无需分发"),
                                     duplicateCount > 0
                                         ? QStringLiteral("选中人员均已存在于正式库，暂存记录已保留供你核对。")
                                         : QStringLiteral("没有可分发的完整人员。"));
            return;
        }
        if (QMessageBox::question(&dialog, QStringLiteral("确认加入正式库"),
                                  QStringLiteral("将 %1 名已补全人员加入正式数据库？\n\n成功后，这些人员会从待分发列表移除。")
                                      .arg(students.size())) != QMessageBox::Yes) return;
        const int inserted = m_db.batchInsert(students);
        if (inserted != students.size()) {
            QMessageBox::critical(&dialog, QStringLiteral("分发失败"), m_db.lastError());
            return;
        }
        if (!staging.removeIds(distributedIds)) {
            QMessageBox::warning(&dialog, QStringLiteral("暂存库清理失败"), staging.lastError());
            return;
        }
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        reload();
        logOperation(QStringLiteral("分发花名册人员"), QStringLiteral("加入正式库=%1").arg(inserted));
        QString message = QStringLiteral("已将 %1 名人员加入正式库。" ).arg(inserted);
        if (duplicateCount > 0)
            message += QStringLiteral("\n另有 %1 名人员已存在于正式库，未重复加入。" ).arg(duplicateCount);
        QMessageBox::information(&dialog, QStringLiteral("分发完成"), message);
    };
    connect(distributeButton, &QPushButton::clicked, &dialog, [&]() { distribute(false); });
    connect(distributeAllButton, &QPushButton::clicked, &dialog, [&]() { distribute(true); });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
    if (deferredMatchingImport) {
        deferredMatchingImport();
        // 等导入流程及其消息框完全退出后再创建新的模态窗口，避免嵌套模态焦点链。
        QTimer::singleShot(0, this, [this] {
            raise();
            activateWindow();
            onImportRoster();
        });
    }
}

#ifdef Q_OS_WIN
static QStringList pickNativeFoldersWin(QWidget *parent, const QString &title,
                                        const QString &acceptLabel, const QString &initialDir,
                                        bool *ok = nullptr)
{
    if (ok) *ok = false;
    QStringList selected;
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = SUCCEEDED(hrInit);

    IFileOpenDialog *dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(hr) && dialog) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_ALLOWMULTISELECT
                               | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));
        if (!acceptLabel.isEmpty())
            dialog->SetOkButtonLabel(reinterpret_cast<LPCWSTR>(acceptLabel.utf16()));
        if (!initialDir.isEmpty()) {
            const QString nativeDir = QDir::toNativeSeparators(initialDir);
            IShellItem *folderItem = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(
                    reinterpret_cast<LPCWSTR>(nativeDir.utf16()), nullptr, IID_PPV_ARGS(&folderItem)))
                && folderItem) {
                dialog->SetFolder(folderItem);
                folderItem->Release();
            }
        }
        HWND owner = parent ? reinterpret_cast<HWND>(parent->winId()) : nullptr;
        hr = dialog->Show(owner);
        if (SUCCEEDED(hr)) {
            IShellItemArray *results = nullptr;
            if (SUCCEEDED(dialog->GetResults(&results)) && results) {
                DWORD count = 0;
                results->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem *item = nullptr;
                    if (SUCCEEDED(results->GetItemAt(i, &item)) && item) {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                            selected.append(QDir::fromNativeSeparators(QString::fromWCharArray(path)));
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                results->Release();
            }
            if (ok) *ok = true;
        } else if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            if (ok) *ok = true;
        }
        dialog->Release();
    }
    if (needUninit) CoUninitialize();
    return selected;
}
#endif

void MainWindow::onImportPhotos()
{
    const QString initialDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    QStringList rootDirectories;
#ifdef Q_OS_WIN
    bool nativeOk = false;
    rootDirectories = pickNativeFoldersWin(
        this,
        QStringLiteral("选择一个或多个学生图片文件夹"),
        QStringLiteral("导入所选文件夹"),
        initialDir,
        &nativeOk);
    if (!nativeOk) {
        const QString fallback = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择学生图片文件夹"), initialDir,
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
        if (!fallback.isEmpty()) rootDirectories.append(fallback);
    }
#else
    const QString picked = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择学生图片文件夹"), initialDir,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (!picked.isEmpty()) rootDirectories.append(picked);
#endif
    if (rootDirectories.isEmpty()) return;

    QVector<Student> allStudents = m_db.getAll();
    RosterStaging staging;
    QVector<StagedRosterStudent> stagedStudents;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    if (stagingReady) stagedStudents = staging.all();

    // 已经存在于正式库的同一人员不再作为第二候选，顺便从暂存库清理。
    QSet<QString> formalKeys;
    for (const Student &student : std::as_const(allStudents))
        formalKeys.insert(formalIdentity(student));
    for (const StagedRosterStudent &item : std::as_const(stagedStudents)) {
        // “待分发”是人工确认区，任何后续照片导入都不得再改写。
        if (item.isReady()) continue;
        if (formalKeys.contains(formalIdentity(item.student))) {
            continue;
        }
        Student candidate = item.student;
        candidate.id = -item.id; // 负数 ID 只在本次匹配计划中代表暂存库记录。
        allStudents.append(candidate);
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const PhotoImportPlan plan = buildPhotoImportPlan(allStudents, rootDirectories);
    QApplication::restoreOverrideCursor();
    if (!plan.error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入图片失败"), plan.error);
        return;
    }
    auto openReviewCache = [this, &allStudents, &plan]() {
        const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const PhotoReviewResult review = createPhotoReviewDirectory(allStudents, plan, cacheRoot);
        QApplication::restoreOverrideCursor();
        if (!review.error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("查看图片失败"), review.error);
        } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(review.directory))) {
            QMessageBox::warning(this, QStringLiteral("查看图片失败"),
                                 QStringLiteral("缓存已创建，但无法打开文件夹：\n%1")
                                     .arg(review.directory));
        } else {
            logOperation(QStringLiteral("查看导入图片"),
                         QStringLiteral("缓存目录=%1 已匹配=%2 未匹配=%3 跳过=%4")
                             .arg(review.directory)
                             .arg(review.matchedCopiedFiles)
                             .arg(review.unmatchedCopiedFiles)
                             .arg(review.skippedFiles));
        }
    };
    if (plan.photoPaths.isEmpty()) {
        QString message = QStringLiteral(
            "没有找到可关联的学生图片。\n\n已扫描 %1 张图片，未匹配 %2 张，班级或人员信息有歧义 %3 张。")
                              .arg(plan.imageFiles)
                              .arg(plan.unmatchedFiles)
                              .arg(plan.ambiguousFiles + plan.conflictingFiles);
        if (!plan.unmatchedExamples.isEmpty())
            message += QStringLiteral("\n\n未匹配示例：%1").arg(plan.unmatchedExamples.join(QStringLiteral("、")));
        QMessageBox completed(QMessageBox::Warning, QStringLiteral("导入图片"), message,
                              QMessageBox::NoButton, this);
        QPushButton *viewButton = nullptr;
        if (!plan.unmatchedPhotoPaths.isEmpty())
            viewButton = completed.addButton(QStringLiteral("查看"), QMessageBox::ActionRole);
        completed.addButton(QStringLiteral("关闭"), QMessageBox::AcceptRole);
        completed.exec();
        if (viewButton && completed.clickedButton() == viewButton) openReviewCache();
        return;
    }
    QMap<int, QString> formalPhotoPaths;
    QMap<int, QString> formalBoarding;
    QMap<int, Student> stagedUpdates;
    for (auto it = plan.photoPaths.cbegin(); it != plan.photoPaths.cend(); ++it) {
        if (it.key() > 0) {
            formalPhotoPaths.insert(it.key(), it.value());
            formalBoarding.insert(it.key(), plan.boardingByStudentId.value(it.key()));
            continue;
        }
        const int stagingId = -it.key();
        for (const StagedRosterStudent &item : std::as_const(stagedStudents)) {
            if (item.id != stagingId) continue;
            Student updated = item.student;
            const QString boarding = plan.boardingByStudentId.value(it.key()).trimmed();
            if (boarding == QStringLiteral("住宿") || boarding == QStringLiteral("走读"))
                updated.boarding = boarding;
            updated.photoPath = it.value();
            stagedUpdates.insert(stagingId, updated);
            break;
        }
    }
    if (!m_db.updatePhotoData(formalPhotoPaths, formalBoarding)) {
        QMessageBox::critical(this, QStringLiteral("导入图片失败"),
                              QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
        return;
    }
    scheduleFaceIndex();
    if (stagingReady && !stagedUpdates.isEmpty()
        && !staging.updateStudents(stagedUpdates, rootDirectories.join(QStringLiteral("；")))) {
        QMessageBox::critical(this, QStringLiteral("导入图片失败"),
                              QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
        return;
    }

    onRefresh();
    refreshBadgeList();
    QString message = QStringLiteral(
        "已关联 %1 名学生的照片，其中 %2 名花名册暂存人员已更新；住宿信息完整者已进入“待分发”，不会自动写入正式库。\n\n共选择 %3 个来源文件夹，扫描图片 %4 张，匹配图片 %5 张，识别班级目录 %6 个，未匹配 %7 张，冲突或歧义 %8 张。")
                          .arg(plan.photoPaths.size())
                          .arg(stagedUpdates.size())
                          .arg(rootDirectories.size())
                          .arg(plan.imageFiles)
                          .arg(plan.matchedFiles)
                          .arg(plan.matchedClassFolders)
                          .arg(plan.unmatchedFiles)
                          .arg(plan.ambiguousFiles + plan.conflictingFiles);
    if (!plan.unmatchedExamples.isEmpty())
        message += QStringLiteral("\n\n未匹配示例：%1").arg(plan.unmatchedExamples.join(QStringLiteral("、")));
    QMessageBox completed(QMessageBox::Information, QStringLiteral("导入图片完成"), message,
                          QMessageBox::NoButton, this);
    auto *viewButton = completed.addButton(QStringLiteral("查看"), QMessageBox::ActionRole);
    completed.addButton(QStringLiteral("关闭"), QMessageBox::AcceptRole);
    completed.exec();
    if (completed.clickedButton() == viewButton) openReviewCache();
    logOperation(QStringLiteral("导入图片"),
                 QStringLiteral("目录=%1 关联学生=%2 扫描=%3 未匹配=%4 歧义=%5")
                     .arg(rootDirectories.join(QStringLiteral("；")))
                     .arg(plan.photoPaths.size())
                     .arg(plan.imageFiles)
                     .arg(plan.unmatchedFiles)
                     .arg(plan.ambiguousFiles + plan.conflictingFiles));
}

void MainWindow::onExportPhotoPackage()
{
    const QString destination = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择图片包保存位置"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    if (destination.isEmpty()) return;

    const QVector<Student> students = m_db.getAll();
    auto *progress = new QProgressDialog(QStringLiteral("正在导出学生图片包…"), QString(), 0, 0, this);
    progress->setWindowTitle(QStringLiteral("导出标准图片包"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setCancelButton(nullptr);
    progress->setWindowFlag(Qt::WindowCloseButtonHint, false);
    progress->setMinimumDuration(0);
    progress->show();
    auto *watcher = new QFutureWatcher<PhotoPackageResult>(this);
    connect(watcher, &QFutureWatcher<PhotoPackageResult>::finished, this, [this, watcher, progress] {
        const auto result = watcher->result();
        watcher->deleteLater();
        progress->close();
        progress->deleteLater();
        if (!result.error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("导出图片包失败"), result.error);
            return;
        }
        const QString summary = QStringLiteral("已导出 %1 张照片，跳过 %2 张")
                                    .arg(result.exported).arg(result.skipped);
        logOperation(QStringLiteral("导出标准图片包"), summary + QStringLiteral("　") + result.directory);
        showTempStatus(summary);
        QMessageBox done(QMessageBox::Information, QStringLiteral("图片包已导出"),
                         summary + QStringLiteral("\n") + QDir::toNativeSeparators(result.directory),
                         QMessageBox::Close, this);
        auto *open = done.addButton(QStringLiteral("打开文件夹"), QMessageBox::ActionRole);
        done.exec();
        if (done.clickedButton() == open) QDesktopServices::openUrl(QUrl::fromLocalFile(result.directory));
    });
    watcher->setFuture(QtConcurrent::run([students, destination] {
        return exportPhotoPackage(students, destination);
    }));
}
