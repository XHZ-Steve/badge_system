#include "mainwindow.h"
#include "studentdialog.h"
#include "studentfilter.h"
#include "studenttableutils.h"
#include "combofilter.h"
#include "uikit.h"

#include <QTableWidget>
#include <QHeaderView>
#include <QComboBox>
#include <QLineEdit>
#include <QDialog>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QRadioButton>
#include <QLabel>
#include <QPushButton>
#include <QMessageBox>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <utility>

// 人员管理页刷新: 查询在后台线程执行(独立连接), 避免大数据量下同步查询卡死界面
void MainWindow::onRefresh()
{
    // Tab1 筛选项
    if (m_deptCombo) {
        QString cur = m_deptCombo->currentData().toString();
        m_deptCombo->blockSignals(true);
        m_deptCombo->clear();
        m_deptCombo->addItem(QStringLiteral("全部"), QString());
        for (const QString &d : m_db.distinctDepartments())
            m_deptCombo->addItem(d, d);
        int idx = m_deptCombo->findData(cur);
        if (idx >= 0) m_deptCombo->setCurrentIndex(idx);
        m_deptCombo->blockSignals(false);
    }

    QString dept = m_deptCombo ? comboFilterValue(m_deptCombo, QStringLiteral("全部")) : QString();
    QString gender = m_genderCombo ? comboFilterValue(m_genderCombo, QStringLiteral("全部")) : QString();
    QString boarding = m_boardingCombo ? comboFilterValue(m_boardingCombo, QStringLiteral("全部")) : QString();
    QString keyword = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    const bool useAdvancedKw = StudentFilter::containsAdvancedFilter(keyword);

    // 后台线程查询 + generation 丢弃过期结果
    const int gen = ++m_personGeneration;
    const QString dbPath = m_dbPath;
    auto *watcher = new QFutureWatcher<QVector<Student>>(this);
    connect(watcher, &QFutureWatcher<QVector<Student>>::finished, this,
            [this, watcher, gen]() {
                QVector<Student> list = watcher->result();
                watcher->deleteLater();
                if (gen != m_personGeneration) return;
                fillPersonnelTable(list);
                if (std::exchange(m_reportDataRefresh, false))
                    showTempStatus(QStringLiteral("数据已刷新"));
            });
    watcher->setFuture(QtConcurrent::run([dbPath, keyword, useAdvancedKw, dept, gender, boarding]() {
        const QString sqlKw = useAdvancedKw ? QString() : keyword;
        QVector<Student> rows = DbManager::queryBackgroundFiltered(dbPath, sqlKw, QString(), dept, gender, boarding);
        if (!useAdvancedKw) return rows;
        QVector<Student> filtered;
        filtered.reserve(rows.size());
        for (const Student &s : std::as_const(rows)) {
            if (StudentFilter::studentMatchesKeyword(s, keyword))
                filtered.append(s);
        }
        return filtered;
    }));
}

// 后台查询结果落地到人员表格
void MainWindow::fillPersonnelTable(const QVector<Student> &list)
{
    hidePhotoHoverPreview(); // 重建表格会销毁旧单元格，先清理悬停引用与延迟提示。
    m_personCheckAnchorRow = -1;
    const QSet<int> checkedIds = StudentTableUtils::checkedStudentIds(m_table);
    const int activeId = StudentTableUtils::currentStudentId(m_table);
    const bool sortingWasEnabled = m_table->isSortingEnabled();
    const int sortSection = m_table->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder sortOrder = m_table->horizontalHeader()->sortIndicatorOrder();
    // 关闭排序避免填充时行位置错乱
    m_table->setSortingEnabled(false);
    m_table->blockSignals(true);
    // 结果显示上限: 避免命中数千人时重建超大表格卡死界面
    const int MAX_ROWS = 2000;
    const int shown = qMin(list.size(), MAX_ROWS);
    m_table->setRowCount(shown);
    for (int i = 0; i < shown; ++i) {
        const Student &s = list[i];
        StudentTableUtils::fillStudentRow(m_table, i, s, false, checkedIds.contains(s.id));
    }
    m_table->blockSignals(false);
    // 恢复用户当前排序；首次进入时默认按届数升序。
    if (sortingWasEnabled) {
        m_table->setSortingEnabled(true);
        m_table->sortItems(sortSection >= 0 ? sortSection : 1, sortOrder);
    }

    const int activeRow = StudentTableUtils::rowForStudentId(m_table, activeId);
    if (activeRow >= 0) {
        m_table->setCurrentCell(activeRow, qMax(1, m_table->currentColumn()));
        m_table->scrollToItem(m_table->item(activeRow, 0));
    }

    updateStatus();
    updateSearchHint();
    if (list.size() > MAX_ROWS) {
        showTempStatus(QStringLiteral("匹配 %1 人, 仅显示前 %2 条, 请输入更精确的关键字")
                           .arg(list.size()).arg(MAX_ROWS));
    }
}

void MainWindow::onCustomSort()
{
    // 可排序的列 (跳过勾选列0和照片路径列7)
    struct ColDef { const char *name; int col; };
    static const ColDef cols[] = {
        { "届数", 1 }, { "专业部", 2 }, { "班级", 3 }, { "姓名", 4 },
        { "性别", 5 }, { "走读/住宿", 6 }
    };

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("自定义排序"));
    auto *fl = new QFormLayout(&dlg);

    auto *l1 = new QComboBox; auto *l2 = new QComboBox; auto *l3 = new QComboBox;
    auto *o1 = new QComboBox; auto *o2 = new QComboBox; auto *o3 = new QComboBox;
    for (auto *cb : {l1, l2, l3}) {
        cb->addItem(QStringLiteral("(无)"), -1);
        for (const auto &c : cols) cb->addItem(QString::fromLatin1(c.name), c.col);
    }
    for (auto *cb : {o1, o2, o3}) {
        cb->addItem(QStringLiteral("升序"), Qt::AscendingOrder);
        cb->addItem(QStringLiteral("降序"), Qt::DescendingOrder);
    }

    fl->addRow(QStringLiteral("主排序:"), l1);
    fl->addRow(QStringLiteral("  方向:"), o1);
    fl->addRow(QStringLiteral("次排序:"), l2);
    fl->addRow(QStringLiteral("  方向:"), o2);
    fl->addRow(QStringLiteral("第三排序:"), l3);
    fl->addRow(QStringLiteral("  方向:"), o3);

    auto *ok = new QPushButton(QStringLiteral("确定"), &dlg);
    auto *cancel = new QPushButton(QStringLiteral("取消"), &dlg);
    fl->addRow(UiKit::makeDialogFooter(ok, cancel));
    UiKit::polishDialog(&dlg);
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) return;

    // 收集选中的排序级别 (从低到高应用, 利用稳定排序)
    struct SortLevel { int col; Qt::SortOrder order; };
    QVector<SortLevel> levels;
    if (l3->currentData().toInt() >= 0) levels.append({l3->currentData().toInt(), Qt::SortOrder(o3->currentData().toInt())});
    if (l2->currentData().toInt() >= 0) levels.append({l2->currentData().toInt(), Qt::SortOrder(o2->currentData().toInt())});
    if (l1->currentData().toInt() >= 0) levels.append({l1->currentData().toInt(), Qt::SortOrder(o1->currentData().toInt())});

    if (levels.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("排序"), QStringLiteral("未选择排序字段。"));
        return;
    }

    // 暂时关闭 sortingEnabled 避免干扰, 然后从低到高 sortItems (稳定排序)
    m_table->setSortingEnabled(false);
    for (const auto &lv : levels) {
        m_table->sortItems(lv.col, lv.order);
    }
    // 恢复表头排序指示器显示主排序列
    m_table->horizontalHeader()->setSortIndicator(levels.last().col, levels.last().order);
    m_table->setSortingEnabled(true);

    QStringList desc;
    for (int i = levels.size() - 1; i >= 0; --i) {
        desc << QStringLiteral("%1 %2")
                    .arg(m_table->horizontalHeaderItem(levels[i].col)->text())
                    .arg(levels[i].order == Qt::AscendingOrder ? QStringLiteral("升序") : QStringLiteral("降序"));
    }
    logOperation(QStringLiteral("自定义排序"), desc.join(QStringLiteral(", ")));
}

void MainWindow::onAdd()
{
    Student s = studentDialog(this, m_db);
    if (s.id == -1 || s.name.isEmpty()) return;
    if (m_db.insertOne(s)) {
        if (!s.photoPath.isEmpty()) scheduleFaceIndex();
        onRefresh();
        refreshFilters();
        logOperation(QStringLiteral("添加学生"), QStringLiteral("%1 %2 %3").arg(s.department, s.className, s.name));
        showTempStatus(QStringLiteral("已添加人员"));
    } else {
        showTempStatus(QStringLiteral("添加人员失败：%1").arg(m_db.lastError()));
    }
}

void MainWindow::onEdit()
{
    int r = m_table->currentRow();
    if (r < 0) { QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一行")); return; }
    int id = m_table->item(r, 0)->data(Qt::UserRole).toInt();
    const int focusField = m_editFocusField;
    m_editFocusField = -1; // 一次性聚焦, 使用后复位
    editStudentById(id, focusField);
}

void MainWindow::onDelete()
{
    const QSet<int> checkedIds = StudentTableUtils::checkedStudentIds(m_table);
    if (checkedIds.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("删除勾选人员"),
                                 QStringLiteral("请先勾选需要删除的人员。\n仅选中单元格不会触发删除。"));
        return;
    }
    QStringList examples;
    for (int id : checkedIds) {
        const Student student = m_db.get(id);
        if (examples.size() < 8) examples.append(student.className + QStringLiteral(" · ") + student.name);
    }
    QString message = QStringLiteral("确定删除已勾选的 %1 名人员吗？").arg(checkedIds.size());
    if (!examples.isEmpty()) message += QStringLiteral("\n\n%1").arg(examples.join(QLatin1Char('\n')));
    if (checkedIds.size() > examples.size())
        message += QStringLiteral("\n……另有 %1 人").arg(checkedIds.size() - examples.size());
    if (QMessageBox::question(this, QStringLiteral("确认删除勾选人员"), message)
        != QMessageBox::Yes) return;
    QVector<int> idsToRemove;
    idsToRemove.reserve(checkedIds.size());
    for (int id : checkedIds) idsToRemove.append(id);
    int removed = 0;
    // 人工勾选删除逐人提交，确保每名人员都保留独立还原节点。
    for (int id : std::as_const(idsToRemove))
        if (m_db.removeOne(id)) ++removed;
    onRefresh();
    refreshFilters();
    refreshBadgeList();
    updateStatus();
    logOperation(QStringLiteral("删除勾选人员"),
                 QStringLiteral("勾选=%1 成功=%2").arg(checkedIds.size()).arg(removed));
    if (removed != checkedIds.size())
        QMessageBox::warning(this, QStringLiteral("部分删除失败"),
                             QStringLiteral("已删除 %1 人，%2 人删除失败：%3")
                                 .arg(removed).arg(checkedIds.size() - removed).arg(m_db.lastError()));
    else
        showTempStatus(QStringLiteral("已删除 %1 名人员").arg(removed));
}

void MainWindow::onBatchDelete()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("批量删除"));
    dlg.resize(420, 300);
    auto *vl = new QVBoxLayout(&dlg);

    // 删除方式
    auto *modeGroup = new QGroupBox(QStringLiteral("删除方式"));
    auto *modeLay = new QVBoxLayout(modeGroup);
    auto *rbChecked = new QRadioButton(QStringLiteral("按勾选/选中行删除"));
    auto *rbCondition = new QRadioButton(QStringLiteral("按条件删除"));
    rbChecked->setChecked(true);
    modeLay->addWidget(rbChecked);
    modeLay->addWidget(rbCondition);
    vl->addWidget(modeGroup);

    // 条件区
    auto *condGroup = new QGroupBox(QStringLiteral("删除条件 (全部满足)"));
    condGroup->setEnabled(false);
    auto *fl = new QFormLayout(condGroup);

    auto *condCohort = new QComboBox;
    condCohort->addItem(QStringLiteral("不限"), QString());
    for (const QString &c : m_db.distinctCohorts()) condCohort->addItem(c, c);

    auto *condDept = new QComboBox;
    enableComboFilter(condDept);
    condDept->addItem(QStringLiteral("不限"), QString());
    for (const QString &d : m_db.distinctDepartments()) condDept->addItem(d, d);

    auto *condClass = new QComboBox;
    enableComboFilter(condClass);
    condClass->addItem(QStringLiteral("不限"), QString());

    auto *condGender = new QComboBox;
    condGender->addItem(QStringLiteral("不限"), QString());
    condGender->addItem(QStringLiteral("男"), QStringLiteral("男"));
    condGender->addItem(QStringLiteral("女"), QStringLiteral("女"));

    auto *condBoarding = new QComboBox;
    condBoarding->addItem(QStringLiteral("不限"), QString());
    condBoarding->addItem(QStringLiteral("走读"), QStringLiteral("走读"));
    condBoarding->addItem(QStringLiteral("住宿"), QStringLiteral("住宿"));

    fl->addRow(QStringLiteral("届数:"), condCohort);
    fl->addRow(QStringLiteral("专业部:"), condDept);
    fl->addRow(QStringLiteral("班级:"), condClass);
    fl->addRow(QStringLiteral("性别:"), condGender);
    fl->addRow(QStringLiteral("走读/住宿:"), condBoarding);
    vl->addWidget(condGroup);

    // 专业部→班级联动
    connect(condDept, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [&, condClass]{
        QString dept = condDept->currentData().toString();
        condClass->blockSignals(true);
        condClass->clear();
        condClass->addItem(QStringLiteral("不限"), QString());
        for (const QString &c : m_db.distinctClasses(dept)) condClass->addItem(c, c);
        condClass->blockSignals(false);
    });

    // 预览结果数
    auto *previewLabel = new QLabel(QStringLiteral(""));
    UiKit::setTone(previewLabel, QStringLiteral("muted"));
    vl->addWidget(previewLabel);

    // 预览按钮: 查询符合条件的数量
    auto *previewBtn = new QPushButton(QStringLiteral("预览匹配结果"));
    vl->addWidget(previewBtn);

    // 存放查询到的待删学生
    QVector<Student> matched;

    connect(rbCondition, &QRadioButton::toggled, condGroup, &QWidget::setEnabled);
    connect(previewBtn, &QPushButton::clicked, this, [&]{
        if (rbChecked->isChecked()) {
            int n = 0;
            for (int r = 0; r < m_table->rowCount(); ++r) {
                auto *chk = m_table->item(r, 0);
                if (chk && chk->checkState() == Qt::Checked) n++;
            }
            if (n == 0) {
                // 单元格级选择下统计唯一行数
                QSet<int> rows;
                for (const auto &rg : m_table->selectedRanges())
                    for (int r = rg.topRow(); r <= rg.bottomRow(); ++r)
                        rows.insert(r);
                n = rows.size();
            }
            previewLabel->setText(QStringLiteral("勾选/选中 %1 人").arg(n));
            UiKit::setTone(previewLabel, QStringLiteral("accent"));
        } else {
            QString cohort = condCohort->currentData().toString();
            QString dept = condDept->currentData().toString();
            QString cls = condClass->currentData().toString();
            QString gender = condGender->currentData().toString();
            QString boarding = condBoarding->currentData().toString();
            matched = m_db.query(QString(), cohort, dept, gender, boarding);
            // 班级需要额外过滤 (query 不支持 className 参数)
            if (!cls.isEmpty()) {
                QVector<Student> filtered;
                for (const Student &s : matched) if (s.className == cls) filtered.append(s);
                matched = filtered;
            }
            QStringList previewNames;
            for (int i = 0; i < qMin(5, matched.size()); ++i) previewNames << matched[i].name;
            previewLabel->setText(QStringLiteral("符合条件 %1 人: %2")
                .arg(matched.size())
                .arg(matched.isEmpty() ? QString() : QStringLiteral("前5: ") + previewNames.join(QStringLiteral("、"))));
            UiKit::setTone(previewLabel, matched.isEmpty()
                ? QStringLiteral("muted") : QStringLiteral("error"));
        }
    });

    auto *ok = new QPushButton(QStringLiteral("确定删除"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    UiKit::setButtonVariant(ok, QStringLiteral("danger"));
    vl->addWidget(UiKit::makeDialogFooter(ok, cancel));
    UiKit::polishDialog(&dlg);

    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, [&]{
        QVector<int> ids;
        QStringList names;

        if (rbChecked->isChecked()) {
            for (int r = 0; r < m_table->rowCount(); ++r) {
                auto *chk = m_table->item(r, 0);
                if (chk && chk->checkState() == Qt::Checked) {
                    int id = chk->data(Qt::UserRole).toInt();
                    if (id > 0) { ids.push_back(id); names.push_back(m_table->item(r, 4)->text()); }
                }
            }
            if (ids.isEmpty()) {
                // 单元格级选择下同一行可能出现在多个选中范围, 去重
                QSet<int> seen;
                for (const auto &rg : m_table->selectedRanges()) {
                    for (int r = rg.topRow(); r <= rg.bottomRow(); ++r) {
                        int id = m_table->item(r, 0)->data(Qt::UserRole).toInt();
                        if (id > 0 && !seen.contains(id)) {
                            seen.insert(id);
                            ids.push_back(id);
                            names.push_back(m_table->item(r, 4)->text());
                        }
                    }
                }
            }
            if (ids.isEmpty()) {
                QMessageBox::warning(&dlg, QStringLiteral("提示"), QStringLiteral("请先勾选或选中要删除的行"));
                return;
            }
        } else {
            if (matched.isEmpty()) {
                QMessageBox::warning(&dlg, QStringLiteral("提示"), QStringLiteral("请先点击「预览匹配结果」查看待删人员"));
                return;
            }
            for (const Student &s : matched) { ids.push_back(s.id); names.push_back(s.name); }
        }

        QString preview = names.mid(0, 10).join(QStringLiteral("、"));
        if (names.size() > 10) preview += QStringLiteral(" 等%1人").arg(names.size());
        if (QMessageBox::question(&dlg, QStringLiteral("确认删除"),
            QStringLiteral("共 %1 名学生:\n%2\n\n确定执行自动化批量删除吗？可通过 Ctrl+Z 撤回。")
                .arg(ids.size()).arg(preview)) != QMessageBox::Yes) return;

        // 自动化批量删除一次提交整组变更，对应一个历史节点。
        const int cnt = m_db.removeMany(ids);
        onRefresh();
        refreshFilters();
        logOperation(QStringLiteral("批量删除"),
                     QStringLiteral("共%1人 成功%2人: %3").arg(ids.size()).arg(cnt).arg(names.join(QStringLiteral(","))));
        QMessageBox::information(&dlg, QStringLiteral("完成"),
                                 QStringLiteral("共 %1 人, 成功删除 %2 人").arg(ids.size()).arg(cnt));
        dlg.accept();
    });

    dlg.exec();
}

// 按 id 打开学生编辑对话框 (胸卡列表右键"编辑该学生"用)
void MainWindow::editStudentById(int id, int focusField)
{
    if (id <= 0) return;
    Student src = m_db.get(id);
    if (src.id == 0) return;
    Student s = studentDialog(this, m_db, &src, focusField);
    if (s.id == -1 || s.name.isEmpty()) return;
    s.id = id;
    if (m_db.updateOne(s)) {
        if (s.photoPath != src.photoPath) scheduleFaceIndex();
        prepareFiltersForEditedStudent(s);
        m_pendingBadgeFocusId = id;
        onRefresh();
        refreshBadgeList();
        logOperation(QStringLiteral("编辑学生"),
                     QStringLiteral("id=%1 -> %2 %3 %4").arg(id).arg(s.department, s.className, s.name));
        showTempStatus(QStringLiteral("人员资料已更新"));
    } else {
        showTempStatus(QStringLiteral("人员资料更新失败：%1").arg(m_db.lastError()));
    }
}

// 批量修改选中的单元格值: 要求同一列(如同一批"姓名"或"走读/住宿"), 统一改为输入的新值
void MainWindow::batchEditCells(QTableWidget *t, bool fromBadge)
{
    QList<QTableWidgetItem*> cells;
    for (auto *it : t->selectedItems())
        if (it->column() != 0) cells.append(it);
    if (cells.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选中要修改的单元格"));
        return;
    }
    int col = cells.first()->column();
    for (auto *it : cells) {
        if (it->column() != col) {
            QMessageBox::warning(this, QStringLiteral("提示"),
                                 QStringLiteral("选中的单元格不在同一列, 无法统一批量修改。\n请只选择同一字段的多个值(如多个姓名)。"));
            return;
        }
    }
    QString colName = t->horizontalHeaderItem(col) ? t->horizontalHeaderItem(col)->text()
                                                   : QStringLiteral("该字段");
    QString newVal;
    if (!UiKit::promptText(this, QStringLiteral("批量修改"),
                           QStringLiteral("将选中 %1 个单元格的「%2」统一修改为:").arg(cells.size()).arg(colName),
                           &newVal))
        return;
    newVal = newVal.trimmed();
    // 枚举字段校验
    if (colName == QStringLiteral("性别") && !newVal.isEmpty()
        && newVal != QStringLiteral("男") && newVal != QStringLiteral("女")) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("性别只能填: 男、女，或留空"));
        return;
    }
    if (colName == QStringLiteral("走读/住宿")
        && newVal != QStringLiteral("走读") && newVal != QStringLiteral("住宿")) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("走读/住宿只能填: 走读 或 住宿"));
        return;
    }

    int cnt = 0;
    QSet<int> done;
    for (auto *it : cells) {
        int id = t->item(it->row(), 0)->data(Qt::UserRole).toInt();
        if (id <= 0 || done.contains(id)) continue;
        done.insert(id);
        Student s = m_db.get(id);
        StudentTableUtils::setStudentFieldByCol(s, col, newVal, fromBadge);
        if (m_db.updateOne(s)) cnt++;
    }
    onRefresh();
    refreshFilters();
    logOperation(QStringLiteral("批量修改单元格"),
                 QStringLiteral("字段=%1 新值=%2 成功=%3").arg(colName, newVal).arg(cnt));
    QMessageBox::information(this, QStringLiteral("完成"),
                             QStringLiteral("共 %1 个单元格, 成功修改 %2 处").arg(cells.size()).arg(cnt));
}
