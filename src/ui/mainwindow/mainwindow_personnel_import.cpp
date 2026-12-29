#include "mainwindow.h"
#include "rosterstaging.h"
#include "tableimport.h"
#include "uikit.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

bool pickSheetsForWorkbooks(QWidget *parent,
                            const QVector<TableImport::LoadedWorkbook> &workbooks,
                            QVector<QSet<int>> *selection)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("选择工作表 / 班级"));
    dlg.resize(520, 520);
    auto *layout = new QVBoxLayout(&dlg);
    auto *tree = new QTreeWidget(&dlg);
    tree->setHeaderLabels({QStringLiteral("文件 / 工作表"), QStringLiteral("行数")});
    tree->setRootIsDecorated(true);
    tree->setAlternatingRowColors(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);

    for (int wbIdx = 0; wbIdx < workbooks.size(); ++wbIdx) {
        const auto &wb = workbooks.at(wbIdx);
        auto *fileItem = new QTreeWidgetItem(tree);
        fileItem->setText(0, wb.fileName);
        fileItem->setFlags(fileItem->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        int totalRows = 0;
        const QSet<int> &sel = selection->at(wbIdx);
        for (int sIdx = 0; sIdx < wb.sheets.size(); ++sIdx) {
            const auto &sheet = wb.sheets.at(sIdx);
            auto *sheetItem = new QTreeWidgetItem(fileItem);
            sheetItem->setText(0, sheet.name);
            sheetItem->setText(1, QString::number(sheet.rows.size()));
            sheetItem->setData(0, Qt::UserRole, wbIdx);
            sheetItem->setData(0, Qt::UserRole + 1, sIdx);
            sheetItem->setFlags(sheetItem->flags() | Qt::ItemIsUserCheckable);
            sheetItem->setCheckState(0, (sel.isEmpty() || sel.contains(sIdx)) ? Qt::Checked : Qt::Unchecked);
            totalRows += sheet.rows.size();
        }
        fileItem->setText(1, QString::number(totalRows));
        fileItem->setExpanded(true);
    }
    layout->addWidget(tree, 1);

    auto *btnRow = new QHBoxLayout;
    auto *allBtn = new QPushButton(QStringLiteral("全选"), &dlg);
    auto *noneBtn = new QPushButton(QStringLiteral("清空"), &dlg);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto *okBtn = new QPushButton(QStringLiteral("确定"), &dlg);
    UiKit::setButtonVariant(okBtn, QStringLiteral("primary"));
    btnRow->addWidget(allBtn);
    btnRow->addWidget(noneBtn);
    btnRow->addStretch();
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    layout->addLayout(btnRow);
    UiKit::polishDialog(&dlg);

    auto setAll = [tree](Qt::CheckState state) {
        QSignalBlocker blocker(tree);
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto *top = tree->topLevelItem(i);
            top->setCheckState(0, state);
            for (int j = 0; j < top->childCount(); ++j)
                top->child(j)->setCheckState(0, state);
        }
    };
    QObject::connect(allBtn, &QPushButton::clicked, &dlg, [setAll] { setAll(Qt::Checked); });
    QObject::connect(noneBtn, &QPushButton::clicked, &dlg, [setAll] { setAll(Qt::Unchecked); });
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    if (dlg.exec() != QDialog::Accepted) return false;
    QVector<QSet<int>> next(workbooks.size());
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        const auto *top = tree->topLevelItem(i);
        for (int j = 0; j < top->childCount(); ++j) {
            const auto *child = top->child(j);
            if (child->checkState(0) == Qt::Checked) {
                const int wbIdx = child->data(0, Qt::UserRole).toInt();
                const int sIdx = child->data(0, Qt::UserRole + 1).toInt();
                next[wbIdx].insert(sIdx);
            }
        }
    }
    *selection = next;
    return true;
}

} // namespace

void MainWindow::onImport()
{
    const QString filter = QStringLiteral(
        "所有人员表格 (*.xlsx *.xls *.csv);;Excel 文件 (*.xlsx *.xls);;CSV 文本 (*.csv)");
    const QStringList files = QFileDialog::getOpenFileNames(
        this,
        QStringLiteral("选择人员表格（可多选）"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        filter);
    if (files.isEmpty()) return;

    QVector<TableImport::LoadedWorkbook> workbooks;
    QStringList readErrors;
    for (const QString &file : files) {
        TableImport::LoadedWorkbook wb = TableImport::loadWorkbook(file);
        if (!wb.error.isEmpty()) {
            readErrors.append(QStringLiteral("%1：%2").arg(QFileInfo(file).fileName(), wb.error));
            continue;
        }
        workbooks.append(wb);
    }
    if (workbooks.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("无法读取文件"), readErrors.join(QLatin1Char('\n')));
        return;
    }

    int totalSheets = 0;
    QVector<QSet<int>> selectedSheets(workbooks.size());
    for (int i = 0; i < workbooks.size(); ++i) {
        totalSheets += workbooks.at(i).sheets.size();
        for (int s = 0; s < workbooks.at(i).sheets.size(); ++s)
            selectedSheets[i].insert(s);
    }

    // Load current formal DB + extras once for live dedupe/diff preview.
    const QVector<Student> existingFormal = m_db.getAll();
    QMap<int, QMap<QString, QString>> existingExtras;
    for (const Student &s : existingFormal) {
        const QMap<QString, QString> ex = m_db.extrasOf(s.id);
        if (!ex.isEmpty()) existingExtras.insert(s.id, ex);
    }

    RosterStaging staging;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    int pendingRosterCount = 0;
    if (stagingReady) {
        for (const StagedRosterStudent &item : staging.all()) {
            if (!item.isReady()) ++pendingRosterCount;
        }
    }

    const TableImport::TableFormat detectedFormat = workbooks.first().detectedFormat;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("导入人员表格"));
    dlg.resize(1060, 650);
    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    // Row 1: file info + format + sheet picker + target + duplicate strategy
    auto *ctrlRow = new QHBoxLayout;
    ctrlRow->setSpacing(8);

    auto *formatLabel = new QLabel(QStringLiteral("解析格式："), &dlg);
    auto *formatCombo = new QComboBox(&dlg);
    formatCombo->addItem(QStringLiteral("门禁人员数据"), static_cast<int>(TableImport::TableFormat::AccessControl));
    formatCombo->addItem(QStringLiteral("通用人员表格"), static_cast<int>(TableImport::TableFormat::StandardTable));
    formatCombo->addItem(QStringLiteral("多表花名册"), static_cast<int>(TableImport::TableFormat::Roster));
    const int initFmtIdx = formatCombo->findData(static_cast<int>(detectedFormat));
    formatCombo->setCurrentIndex(initFmtIdx >= 0 ? initFmtIdx : 1);

    auto *detectedHint = new QLabel(QStringLiteral("自动识别"), &dlg);
    UiKit::setTone(detectedHint, QStringLiteral("muted"));

    auto *sheetsBtn = new QPushButton(&dlg);
    sheetsBtn->setVisible(totalSheets > 1);

    auto *targetLabel = new QLabel(QStringLiteral("导入目标："), &dlg);
    auto *targetCombo = new QComboBox(&dlg);
    targetCombo->addItem(QStringLiteral("花名册暂存区（推荐）"), 0);
    targetCombo->addItem(QStringLiteral("直接写入正式库"), 1);

    auto *strategyLabel = new QLabel(QStringLiteral("重复处理："), &dlg);
    auto *strategyCombo = new QComboBox(&dlg);
    strategyCombo->addItem(QStringLiteral("仅补全空字段（推荐）"), static_cast<int>(TableImport::DuplicateStrategy::FillEmpty));
    strategyCombo->addItem(QStringLiteral("跳过已有人员"), static_cast<int>(TableImport::DuplicateStrategy::SkipExisting));
    strategyCombo->addItem(QStringLiteral("覆盖更新已有人员"), static_cast<int>(TableImport::DuplicateStrategy::OverwriteExisting));

    ctrlRow->addWidget(formatLabel);
    ctrlRow->addWidget(formatCombo);
    ctrlRow->addWidget(detectedHint);
    ctrlRow->addWidget(sheetsBtn);
    ctrlRow->addSpacing(8);
    ctrlRow->addWidget(targetLabel);
    ctrlRow->addWidget(targetCombo);
    ctrlRow->addWidget(strategyLabel);
    ctrlRow->addWidget(strategyCombo);
    ctrlRow->addStretch();
    root->addLayout(ctrlRow);

    // Row 2: conditional staging reconciliation bar
    auto *stagingRowWidget = new QWidget(&dlg);
    auto *stagingRow = new QHBoxLayout(stagingRowWidget);
    stagingRow->setContentsMargins(0, 0, 0, 0);
    stagingRow->setSpacing(8);
    auto *reconcileCheck = new QCheckBox(
        QStringLiteral("匹配花名册暂存区（当前待补全 %1 人）").arg(pendingRosterCount), stagingRowWidget);
    reconcileCheck->setChecked(pendingRosterCount > 0);
    auto *reconcileModeCombo = new QComboBox(stagingRowWidget);
    reconcileModeCombo->addItem(QStringLiteral("其余人员同步导入正式库"), 0);
    reconcileModeCombo->addItem(QStringLiteral("仅匹配暂存区，不写入正式库"), 1);
    stagingRow->addWidget(reconcileCheck);
    stagingRow->addWidget(reconcileModeCombo);
    stagingRow->addStretch();
    root->addWidget(stagingRowWidget);

    // Row 3: summary + filter pills
    auto *summaryRow = new QHBoxLayout;
    auto *summaryLabel = new QLabel(&dlg);
    summaryLabel->setWordWrap(true);
    summaryRow->addWidget(summaryLabel, 1);

    auto *filterGroup = new QButtonGroup(&dlg);
    auto makeFilterBtn = [&](const QString &text, int id) {
        auto *btn = new QPushButton(text, &dlg);
        btn->setCheckable(true);
        filterGroup->addButton(btn, id);
        summaryRow->addWidget(btn);
        return btn;
    };
    auto *fAllBtn = makeFilterBtn(QStringLiteral("全部"), -1);
    auto *fInsertBtn = makeFilterBtn(QStringLiteral("新增"), static_cast<int>(TableImport::RowAction::Insert));
    auto *fUpdateBtn = makeFilterBtn(QStringLiteral("更新"), static_cast<int>(TableImport::RowAction::Update));
    auto *fStageBtn = makeFilterBtn(QStringLiteral("暂存补全"), static_cast<int>(TableImport::RowAction::StageResolve));
    auto *fSkipBtn = makeFilterBtn(QStringLiteral("跳过"), static_cast<int>(TableImport::RowAction::SkipDuplicate));
    fAllBtn->setChecked(true);
    root->addLayout(summaryRow);

    // Preview table
    auto *table = new QTableWidget(0, 8, &dlg);
    table->setHorizontalHeaderLabels({
        QStringLiteral("状态"), QStringLiteral("届数"), QStringLiteral("专业部"),
        QStringLiteral("班级"), QStringLiteral("姓名"), QStringLiteral("性别"),
        QStringLiteral("走读/住宿"), QStringLiteral("说明")
    });
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    UiKit::configureTable(table, {
        {0, 74, 8}, {1, 48, 5}, {2, 102, 12}, {3, 108, 13},
        {4, 72, 8}, {5, 48, 5}, {6, 72, 8}, {7, 220, 26}
    });
    root->addWidget(table, 1);

    auto *footerRow = new QHBoxLayout;
    auto *capHint = new QLabel(&dlg);
    UiKit::setTone(capHint, QStringLiteral("muted"));
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto *applyBtn = new QPushButton(&dlg);
    UiKit::setButtonVariant(applyBtn, QStringLiteral("primary"));
    footerRow->addWidget(capHint, 1);
    footerRow->addWidget(cancelBtn);
    footerRow->addWidget(applyBtn);
    root->addLayout(footerRow);

    if (!readErrors.isEmpty()) {
        capHint->setText(QStringLiteral("部分文件读取失败：%1").arg(readErrors.join(QStringLiteral("；"))));
    }

    TableImport::ImportPlan currentPlan;
    QVector<Student> currentParsedStudents;
    QVector<QPair<QString, QVector<Student>>> currentRosterByFile;
    QStringList currentExtraFields;
    int skippedNonStudents = 0;
    int skippedInvalid = 0;
    QString parseError;

    const bool dark = UiKit::isDarkPalette(this);
    const QColor okColor = dark ? QColor(QStringLiteral("#73c991")) : QColor(QStringLiteral("#15803d"));
    const QColor accentColor = dark ? QColor(QStringLiteral("#62bfff")) : QColor(QStringLiteral("#0369a1"));
    const QColor mutedColor = dark ? QColor(QStringLiteral("#9ca3af")) : QColor(QStringLiteral("#6b7280"));

    auto renderTable = [&]() {
        const int filterId = filterGroup->checkedId();
        const int MAX_PREVIEW = 500;
        QVector<const TableImport::PlannedRow *> shown;
        shown.reserve(qMin(currentPlan.rows.size(), MAX_PREVIEW));
        int totalMatching = 0;
        for (const auto &pr : std::as_const(currentPlan.rows)) {
            if (filterId >= 0 && static_cast<int>(pr.action) != filterId) continue;
            ++totalMatching;
            if (shown.size() < MAX_PREVIEW) shown.append(&pr);
        }

        table->setRowCount(shown.size());
        for (int r = 0; r < shown.size(); ++r) {
            const auto *pr = shown.at(r);
            QString statusText;
            QColor color;
            switch (pr->action) {
            case TableImport::RowAction::Insert:
                statusText = QStringLiteral("新增");
                color = okColor;
                break;
            case TableImport::RowAction::Update:
                statusText = QStringLiteral("更新");
                color = accentColor;
                break;
            case TableImport::RowAction::StageResolve:
                statusText = QStringLiteral("暂存补全");
                color = accentColor;
                break;
            case TableImport::RowAction::SkipDuplicate:
                statusText = QStringLiteral("跳过");
                color = mutedColor;
                break;
            }
            auto *stItem = new QTableWidgetItem(statusText);
            stItem->setForeground(color);
            table->setItem(r, 0, stItem);
            table->setItem(r, 1, new QTableWidgetItem(pr->student.cohort));
            table->setItem(r, 2, new QTableWidgetItem(pr->student.department));
            table->setItem(r, 3, new QTableWidgetItem(pr->student.className));
            table->setItem(r, 4, new QTableWidgetItem(pr->student.name));
            table->setItem(r, 5, new QTableWidgetItem(pr->student.gender));
            table->setItem(r, 6, new QTableWidgetItem(pr->student.boarding));
            auto *detailItem = new QTableWidgetItem(pr->detail);
            detailItem->setToolTip(pr->detail);
            table->setItem(r, 7, detailItem);
        }
        if (totalMatching > MAX_PREVIEW) {
            capHint->setText(QStringLiteral("预览前 %1 条（共 %2 条，执行时将处理全部记录）")
                                 .arg(MAX_PREVIEW).arg(totalMatching));
        } else if (readErrors.isEmpty()) {
            capHint->clear();
        }
    };

    auto recompute = [&]() {
        const auto fmt = static_cast<TableImport::TableFormat>(formatCombo->currentData().toInt());
        detectedHint->setVisible(fmt == detectedFormat);

        const bool isRoster = (fmt == TableImport::TableFormat::Roster);
        targetLabel->setVisible(isRoster);
        targetCombo->setVisible(isRoster);
        const bool toStaging = isRoster && targetCombo->currentData().toInt() == 0;
        strategyLabel->setVisible(!toStaging);
        strategyCombo->setVisible(!toStaging);
        stagingRowWidget->setVisible(!toStaging && pendingRosterCount > 0);
        reconcileModeCombo->setEnabled(reconcileCheck->isChecked());

        int selectedCount = 0;
        for (const auto &s : std::as_const(selectedSheets)) selectedCount += s.size();
        sheetsBtn->setText(QStringLiteral("工作表 %1/%2…").arg(selectedCount).arg(totalSheets));

        currentParsedStudents.clear();
        currentRosterByFile.clear();
        currentExtraFields.clear();
        skippedNonStudents = 0;
        skippedInvalid = 0;
        parseError.clear();

        QStringList errs;
        for (int i = 0; i < workbooks.size(); ++i) {
            if (selectedSheets.at(i).isEmpty()) continue;
            const auto parsed = TableImport::parseWorkbook(workbooks.at(i), fmt, selectedSheets.at(i));
            if (!parsed.error.isEmpty()) {
                errs.append(QStringLiteral("%1：%2").arg(workbooks.at(i).fileName, parsed.error));
                continue;
            }
            skippedNonStudents += parsed.skippedNonStudents;
            skippedInvalid += parsed.skippedInvalid;
            currentParsedStudents.append(parsed.students);
            currentRosterByFile.append({workbooks.at(i).filePath, parsed.students});
            for (const QString &ef : parsed.extraFields) {
                if (!currentExtraFields.contains(ef)) currentExtraFields.append(ef);
            }
        }
        if (currentParsedStudents.isEmpty()) {
            parseError = errs.isEmpty() ? QStringLiteral("未识别到可导入的人员。") : errs.join(QStringLiteral("；"));
            currentPlan = {};
            summaryLabel->setText(parseError);
            UiKit::setTone(summaryLabel, QStringLiteral("warn"));
            fStageBtn->setVisible(false);
            applyBtn->setText(QStringLiteral("无可导入数据"));
            applyBtn->setEnabled(false);
            renderTable();
            return;
        }
        UiKit::setTone(summaryLabel, QString());

        if (toStaging) {
            currentPlan = {};
            for (const Student &s : std::as_const(currentParsedStudents)) {
                TableImport::PlannedRow pr;
                pr.action = TableImport::RowAction::StageResolve;
                pr.student = s;
                pr.detail = QStringLiteral("写入花名册暂存区（待补全）");
                currentPlan.rows.append(pr);
            }
            summaryLabel->setText(
                QStringLiteral("共识别 %1 人（将写入花名册暂存区，重复人员自动更新）")
                    .arg(currentParsedStudents.size()));
            fInsertBtn->setVisible(false);
            fUpdateBtn->setVisible(false);
            fSkipBtn->setVisible(false);
            fStageBtn->setVisible(false);
            fAllBtn->setChecked(true);
            applyBtn->setText(QStringLiteral("暂存 %1 人").arg(currentParsedStudents.size()));
            applyBtn->setEnabled(true);
            renderTable();
            return;
        }

        const auto strategy = static_cast<TableImport::DuplicateStrategy>(
            strategyCombo->currentData().toInt());
        const bool doReconcile = stagingReady && pendingRosterCount > 0 && reconcileCheck->isChecked();
        const bool stagingOnly = doReconcile && reconcileModeCombo->currentData().toInt() == 1;
        currentPlan = TableImport::planImport(
            currentParsedStudents, existingFormal, existingExtras,
            strategy, doReconcile ? &staging : nullptr, doReconcile, stagingOnly);

        const int stageCount = currentPlan.stagingReconciliation.resolvedStudents;
        QStringList parts;
        parts << QStringLiteral("共识别 %1 人").arg(currentParsedStudents.size());
        if (stageCount > 0) parts << QStringLiteral("暂存补全 %1").arg(stageCount);
        parts << QStringLiteral("新增 %1").arg(currentPlan.insertCount);
        parts << QStringLiteral("更新 %1").arg(currentPlan.updateCount);
        parts << QStringLiteral("跳过 %1").arg(currentPlan.skipCount);
        if (skippedNonStudents > 0) parts << QStringLiteral("排除非学生 %1").arg(skippedNonStudents);
        if (skippedInvalid > 0) parts << QStringLiteral("无效行 %1").arg(skippedInvalid);
        summaryLabel->setText(parts.join(QStringLiteral(" · ")));

        fInsertBtn->setVisible(true);
        fUpdateBtn->setVisible(true);
        fSkipBtn->setVisible(true);
        fStageBtn->setVisible(stageCount > 0);
        fInsertBtn->setText(QStringLiteral("新增 (%1)").arg(currentPlan.insertCount));
        fUpdateBtn->setText(QStringLiteral("更新 (%1)").arg(currentPlan.updateCount));
        fSkipBtn->setText(QStringLiteral("跳过 (%1)").arg(currentPlan.skipCount));
        fStageBtn->setText(QStringLiteral("暂存补全 (%1)").arg(stageCount));

        const int totalOps = currentPlan.insertCount + currentPlan.updateCount + stageCount;
        if (stageCount > 0) {
            applyBtn->setText(QStringLiteral("执行导入（暂存 %1 · 新增 %2 · 更新 %3）")
                                  .arg(stageCount).arg(currentPlan.insertCount).arg(currentPlan.updateCount));
        } else {
            applyBtn->setText(QStringLiteral("执行导入（新增 %1 · 更新 %2）")
                                  .arg(currentPlan.insertCount).arg(currentPlan.updateCount));
        }
        applyBtn->setEnabled(totalOps > 0);
        renderTable();
    };

    QObject::connect(formatCombo, QOverload<int>::of(&QComboBox::activated), &dlg, recompute);
    QObject::connect(targetCombo, QOverload<int>::of(&QComboBox::activated), &dlg, recompute);
    QObject::connect(strategyCombo, QOverload<int>::of(&QComboBox::activated), &dlg, recompute);
    QObject::connect(reconcileCheck, &QCheckBox::toggled, &dlg, recompute);
    QObject::connect(reconcileModeCombo, QOverload<int>::of(&QComboBox::activated), &dlg, recompute);
    QObject::connect(filterGroup, &QButtonGroup::idClicked, &dlg, renderTable);
    QObject::connect(sheetsBtn, &QPushButton::clicked, &dlg, [&] {
        if (pickSheetsForWorkbooks(&dlg, workbooks, &selectedSheets)) recompute();
    });
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(applyBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    UiKit::polishDialog(&dlg);
    recompute();
    if (dlg.exec() != QDialog::Accepted) return;

    const auto fmt = static_cast<TableImport::TableFormat>(formatCombo->currentData().toInt());
    const bool toStaging = (fmt == TableImport::TableFormat::Roster)
                           && targetCombo->currentData().toInt() == 0;
    const QString fileSummary = workbooks.size() == 1
        ? workbooks.first().fileName
        : QStringLiteral("%1 等 %2 个文件").arg(workbooks.first().fileName).arg(workbooks.size());

    if (toStaging) {
        if (!stagingReady) {
            QMessageBox::critical(this, QStringLiteral("花名册暂存库"),
                                  QStringLiteral("无法打开暂存数据库：%1").arg(staging.lastError()));
            return;
        }
        int stagedCount = 0;
        for (const auto &pair : std::as_const(currentRosterByFile)) {
            if (pair.second.isEmpty()) continue;
            const int cnt = staging.upsert(pair.second, pair.first);
            if (cnt != pair.second.size()) {
                QMessageBox::critical(this, QStringLiteral("花名册导入失败"), staging.lastError());
                return;
            }
            stagedCount += cnt;
        }
        logOperation(QStringLiteral("导入花名册"),
                     QStringLiteral("文件=%1 暂存=%2").arg(fileSummary).arg(stagedCount));
        QMessageBox done(QMessageBox::Information, QStringLiteral("已写入暂存区"),
                         QStringLiteral("已暂存 %1 名人员（重复人员已更新）。").arg(stagedCount),
                         QMessageBox::NoButton, this);
        auto *openBtn = done.addButton(QStringLiteral("打开暂存区"), QMessageBox::ActionRole);
        done.addButton(QStringLiteral("关闭"), QMessageBox::AcceptRole);
        done.exec();
        if (done.clickedButton() == openBtn) onImportRoster();
        return;
    }

    const bool doReconcile = stagingReady && pendingRosterCount > 0 && reconcileCheck->isChecked();
    if (doReconcile && currentPlan.stagingReconciliation.resolvedStudents > 0) {
        if (!staging.applyReconciliation(currentPlan.stagingReconciliation, fileSummary)) {
            QMessageBox::critical(this, QStringLiteral("导入失败"),
                                  QStringLiteral("更新暂存区失败：%1").arg(staging.lastError()));
            return;
        }
    }

    if (!currentPlan.toInsert.isEmpty() || !currentPlan.toUpdate.isEmpty()) {
        const QString historyLabel = QStringLiteral("导入表格 %1：新增 %2 · 更新 %3")
                                         .arg(fileSummary)
                                         .arg(currentPlan.insertCount)
                                         .arg(currentPlan.updateCount);
        if (!m_db.batchUpsert(currentPlan.toInsert, currentPlan.toUpdate, historyLabel)) {
            QMessageBox::critical(this, QStringLiteral("导入失败"),
                                  QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
            return;
        }
    }

    onRefresh();
    refreshFilters();
    refreshBadgeList();
    updateSearchHint();

    QString resultMsg = QStringLiteral("新增 %1 人 · 更新 %2 人 · 跳过 %3 条")
                            .arg(currentPlan.insertCount)
                            .arg(currentPlan.updateCount)
                            .arg(currentPlan.skipCount);
    if (currentPlan.stagingReconciliation.resolvedStudents > 0) {
        resultMsg += QStringLiteral("\n已补全 %1 名花名册暂存人员并移入「待分发」。")
                         .arg(currentPlan.stagingReconciliation.resolvedStudents);
    }
    if (!currentExtraFields.isEmpty()) {
        resultMsg += QStringLiteral("\n额外字段已纳入搜索：%1")
                         .arg(currentExtraFields.join(QStringLiteral("、")));
    }
    showTempStatus(resultMsg.section(QLatin1Char('\n'), 0, 0));
    logOperation(QStringLiteral("导入人员表格"),
                 QStringLiteral("文件=%1 格式=%2 新增=%3 更新=%4 跳过=%5 暂存补全=%6")
                     .arg(fileSummary,
                          TableImport::formatDisplayName(fmt))
                     .arg(currentPlan.insertCount)
                     .arg(currentPlan.updateCount)
                     .arg(currentPlan.skipCount)
                     .arg(currentPlan.stagingReconciliation.resolvedStudents));
    QMessageBox::information(this, QStringLiteral("导入完成"), resultMsg);
}
