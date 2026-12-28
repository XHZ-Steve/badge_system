#include "mainwindow.h"
#include "studentimport.h"
#include "xlsxreader.h"
#include "accesscontrolimport.h"
#include "rosterstaging.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QMessageBox>
#include <QPushButton>
#include <QDir>

enum class RosterMatchMode { MatchOnly, ImportDirectly, MatchAndKeep, Cancelled };

static RosterMatchMode chooseRosterMatchMode(QWidget *parent, int pendingCount)
{
    QMessageBox box(QMessageBox::Question, QStringLiteral("选择花名册匹配方式"),
                    QStringLiteral("花名册暂存区现有 %1 人，请选择本次导入数据的处理方式。")
                        .arg(pendingCount), QMessageBox::NoButton, parent);
    auto *matchOnly = box.addButton(QStringLiteral("仅匹配花名册"), QMessageBox::AcceptRole);
    matchOnly->setToolTip(QStringLiteral("只补全匹配成功的暂存人员并放入待分发；导入文件中的多余人员直接舍弃"));
    auto *direct = box.addButton(QStringLiteral("不匹配导入数据"), QMessageBox::ActionRole);
    direct->setToolTip(QStringLiteral("不读取暂存区，直接导入本次文件中的人员"));
    auto *matchKeep = box.addButton(QStringLiteral("匹配并保留未匹配项"), QMessageBox::YesRole);
    matchKeep->setToolTip(QStringLiteral("匹配人员进入待分发，同时把导入文件中的其他人员加入正式库"));
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == matchOnly) return RosterMatchMode::MatchOnly;
    if (box.clickedButton() == direct) return RosterMatchMode::ImportDirectly;
    if (box.clickedButton() == matchKeep) return RosterMatchMode::MatchAndKeep;
    return RosterMatchMode::Cancelled;
}

void MainWindow::onImport()
{
    QString filter = QStringLiteral("表格文件 (*.xlsx *.csv);;Excel 文件 (*.xlsx);;CSV 文本 (*.csv)");
    QString f = QFileDialog::getOpenFileName(this, QStringLiteral("选择导入文件"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        filter);
    if (f.isEmpty()) return;
    QFileInfo fi(f);
    QString ext = fi.suffix().toLower();

    QString err;
    const QVector<QStringList> rows = StudentImport::readRows(f, &err);
    if (ext == QStringLiteral("csv") && rows.isEmpty())
        err = QStringLiteral("CSV 文件为空, 或读取失败。\n\n提示: 请用 Excel/WPS 打开后\"另存为 CSV UTF-8(逗号分隔)\"。");
    if (rows.isEmpty()) {
        QString msg;
        if (!err.isEmpty()) {
            msg = QStringLiteral("文件解析结果为空:\n\n%1\n\n").arg(err);
        } else {
            msg = QStringLiteral("文件为空或无法解析。\n\n");
        }
        msg += QStringLiteral("=== 最快解决方法（推荐 CSV 路线, 1 分钟搞定） ===\n\n");
        msg += QStringLiteral(" 1. 用 Excel 或 WPS 打开你的表格 (走读住宿.xlsx);\n");
        msg += QStringLiteral(" 2. 菜单: 文件 → 另存为 → 选择格式 \"CSV UTF-8(逗号分隔)(*.csv)\";\n");
        msg += QStringLiteral("    (如果没有这个选项就选 \"CSV(逗号分隔)\", 编码无所谓, 程序自动识别)\n");
        msg += QStringLiteral(" 3. 回到本程序, 点\"导入Excel\", 文件类型下拉选 \"CSV 文本(*.csv)\";\n");
        msg += QStringLiteral(" 4. 选择你刚另存的 .csv 文件 → 打开 → 导入成功。\n\n");
        msg += QStringLiteral("CSV 是纯文本格式, 没有任何 xlsx 兼容问题, 100% 能识别。\n");
        msg += QStringLiteral("之后你也可以用\"生成模板\"→选\"CSV 模板 (推荐)\"→直接填完就导入。");
        QMessageBox::warning(this, QStringLiteral("导入失败"), msg);
        return;
    }

    // ========== 解析层异常检测: 列数严重不足时, 不阻断, 把诊断信息附加到后续失败提示 ==========
    int maxCols = 0;
    for (const auto &r : rows) maxCols = qMax(maxCols, r.size());
    QString parsingDiagnosis;
    if (ext != QStringLiteral("csv") && (rows.size() >= 20 || maxCols <= 2 || !err.isEmpty())) {
        QStringList lines;
        if (maxCols <= 2 && rows.size() >= 10)
            lines << QStringLiteral("【注意】检测到 xlsx 解析异常: 共 %1 行, 但最大列数仅 %2 列 (正常应≥6列)。这是解析器未正确读取 xlsx 单元格结构的典型特征。")
                       .arg(rows.size()).arg(maxCols);
        if (!err.isEmpty())
            lines << err;
        parsingDiagnosis = lines.join(QStringLiteral("\n"));
    }

    const StudentImport::ParsedRows parsed = StudentImport::parseRows(rows);
    const StudentImport::HeaderMap &hm = parsed.header;
    const int startRow = parsed.startRow;
    const QVector<Student> &list = parsed.students;
    if (list.isEmpty()) {
        QString diag = QStringLiteral("未识别到任何学生数据。\n\n诊断信息:\n文件共 %1 行, 列数最多 %2 列, 表头模式=%3\n")
                           .arg(rows.size()).arg(maxCols).arg(hm.valid ? QStringLiteral("表头映射") : QStringLiteral("模糊识别"));
        diag += QStringLiteral("\n--- 前 5 行原始内容 ---\n");
        for (int i = 0; i < qMin(5, rows.size()); ++i) {
            diag += QStringLiteral("行%1: ").arg(i + 1);
            const QStringList &r = rows[i];
            if (r.isEmpty()) { diag += QStringLiteral("[空行]\n"); continue; }
            QStringList parts;
            for (int j = 0; j < r.size(); ++j) {
                QString v = r[j];
                if (v.isEmpty()) v = QStringLiteral("(空)");
                else if (v.length() > 16) v = v.left(16) + QStringLiteral("…");
                parts.append(QStringLiteral("[%1]%2").arg(j).arg(v));
            }
            diag += parts.join(" ");
            diag += QStringLiteral("\n");
        }
        if (hm.valid) {
            diag += QStringLiteral("\n表头映射结果:\n");
            auto showCol = [](int c){ return c < 0 ? QStringLiteral("未匹配") : QString::number(c); };
            diag += QStringLiteral(" 届数@列%1  专业部@列%2  班级@列%3  姓名@列%4  性别@列%5  走读住宿@列%6\n")
                       .arg(showCol(hm.colCohort)).arg(showCol(hm.colDept)).arg(showCol(hm.colClass))
                       .arg(showCol(hm.colName)).arg(showCol(hm.colGender)).arg(showCol(hm.colBoarding));
        }
        diag += QStringLiteral("\n操作建议:\n");
        diag += QStringLiteral(" 最稳妥: 点\"生成模板\"→按列复制粘贴到模板→再导入(只需2分钟)。");
        if (!parsingDiagnosis.isEmpty()) {
            diag.prepend(QStringLiteral("========= XLSX 解析诊断 (开发者定位用) =========\n%1\n=============================================\n\n")
                              .arg(parsingDiagnosis));
        }
        QMessageBox::warning(this, QStringLiteral("导入失败"), diag);
        logOperation(QStringLiteral("导入Excel失败"),
                     QStringLiteral("文件=%1 行数=%2 未识别").arg(QFileInfo(f).fileName()).arg(rows.size()));
        return;
    }

    RosterStaging staging;
    RosterReconciliation reconciliation;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    RosterMatchMode matchMode = RosterMatchMode::MatchAndKeep;
    const int pendingRosterCount = stagingReady ? staging.all().size() : 0;
    if (pendingRosterCount > 0) matchMode = chooseRosterMatchMode(this, pendingRosterCount);
    if (matchMode == RosterMatchMode::Cancelled) return;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly)
        reconciliation = staging.reconcile(list);
    else
        reconciliation.formalStudents = list;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly
        && !staging.applyReconciliation(reconciliation, f)) {
        QMessageBox::critical(this, QStringLiteral("导入失败"),
                              QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
        return;
    }
    // 匹配成功项只进入“待分发”；仅“匹配并保留未匹配项”会把多余数据直接写入正式库。
    if (matchMode == RosterMatchMode::MatchOnly)
        reconciliation.formalStudents.clear();
    else if (matchMode == RosterMatchMode::MatchAndKeep)
        reconciliation.formalStudents = reconciliation.unmatchedStudents;
    const int n = m_db.batchInsert(reconciliation.formalStudents);
    if (n != reconciliation.formalStudents.size()) {
        QMessageBox::critical(this, QStringLiteral("导入失败"),
                              QStringLiteral("写入正式数据库失败：%1").arg(m_db.lastError()));
        return;
    }
    onRefresh();
    refreshFilters();
    updateSearchHint(); // 动态刷新搜索提示(检测到新额外字段时)
    logOperation(QStringLiteral("导入Excel"),
                 QStringLiteral("文件=%1 导入=%2 总数=%3 模式=%4")
                     .arg(QFileInfo(f).fileName()).arg(n).arg(m_db.count())
                     .arg(hm.valid ? QStringLiteral("表头映射") : QStringLiteral("模糊识别")));
    QString msg = QStringLiteral("共 %1 行, 成功导入 %2 名学生").arg(rows.size() - startRow).arg(n);
    if (reconciliation.resolvedStudents > 0)
        msg += QStringLiteral("\n其中 %1 名花名册人员已补全住宿信息并进入“待分发”，请在花名册人员暂存中确认加入正式库；性别采用花名册数据。")
                   .arg(reconciliation.resolvedStudents);
    if (reconciliation.incompleteMatches > 0)
        msg += QStringLiteral("\n%1 名匹配人员缺少有效的住宿信息，仍保留在花名册暂存库中。")
                   .arg(reconciliation.incompleteMatches);
    if (reconciliation.ignoredReadyStudents > 0)
        msg += QStringLiteral("\n已跳过 %1 名处于“待分发”的人员，未改动其现有信息。")
                   .arg(reconciliation.ignoredReadyStudents);
    const int malformedRows = qMax(0, rows.size() - startRow - list.size());
    if (malformedRows > 0)
        msg += QStringLiteral("\n(%1 行被跳过: 姓名为空或整行数据异常)").arg(malformedRows);
    if (hm.valid && !hm.extraNames.isEmpty()) {
        msg += QStringLiteral("\n\n检测到额外字段: %1\n已自动纳入关键字搜索(输入该字段内容即可定位学生)。")
                   .arg(hm.extraNames.join(QStringLiteral("、")));
    }
    QMessageBox::information(this, QStringLiteral("导入成功"), msg);
}

void MainWindow::onImportAccessControl()
{
    const QString filePath = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择门禁人员数据"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStringLiteral("Excel 文件 (*.xlsx)"));
    if (filePath.isEmpty()) return;

    QString readError;
    const QVector<QStringList> rows = XlsxReader::read(filePath, &readError);
    if (rows.isEmpty()) {
        const QString detail = readError.isEmpty() ? QStringLiteral("文件为空或无法解析。") : readError;
        QMessageBox::warning(this, QStringLiteral("导入门禁数据失败"), detail);
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 读取失败=%2")
                         .arg(QFileInfo(filePath).fileName(), detail));
        return;
    }

    const AccessControlImportResult parsed = parseAccessControlRows(rows);
    if (!parsed.error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入门禁数据失败"), parsed.error);
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 原因=%2")
                         .arg(QFileInfo(filePath).fileName(), parsed.error));
        return;
    }
    if (parsed.students.isEmpty()) {
        const QString message = QStringLiteral(
            "没有识别到可导入的学生。\n\n已检查 %1 条记录，其中 %2 条为非学生，%3 条学生记录格式不完整。")
                                    .arg(parsed.sourceRows)
                                    .arg(parsed.skippedNonStudents)
                                    .arg(parsed.skippedInvalidStudents);
        QMessageBox::warning(this, QStringLiteral("导入门禁数据失败"), message);
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 学生=0 非学生=%2 无效学生=%3")
                         .arg(QFileInfo(filePath).fileName())
                         .arg(parsed.skippedNonStudents)
                         .arg(parsed.skippedInvalidStudents));
        return;
    }

    RosterStaging staging;
    RosterReconciliation reconciliation;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    RosterMatchMode matchMode = RosterMatchMode::MatchAndKeep;
    const int pendingRosterCount = stagingReady ? staging.all().size() : 0;
    if (pendingRosterCount > 0) matchMode = chooseRosterMatchMode(this, pendingRosterCount);
    if (matchMode == RosterMatchMode::Cancelled) return;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly)
        reconciliation = staging.reconcile(parsed.students);
    else
        reconciliation.formalStudents = parsed.students;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly
        && !staging.applyReconciliation(reconciliation, filePath)) {
        QMessageBox::critical(this, QStringLiteral("导入门禁数据失败"),
                              QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
        return;
    }
    if (matchMode == RosterMatchMode::MatchOnly)
        reconciliation.formalStudents.clear();
    else if (matchMode == RosterMatchMode::MatchAndKeep)
        reconciliation.formalStudents = reconciliation.unmatchedStudents;
    const int inserted = m_db.batchInsert(reconciliation.formalStudents);
    if (inserted != reconciliation.formalStudents.size()) {
        QMessageBox::critical(this, QStringLiteral("导入门禁数据失败"),
                              QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 数据库错误=%2")
                         .arg(QFileInfo(filePath).fileName(), m_db.lastError()));
        return;
    }
    onRefresh();
    refreshFilters();
    updateSearchHint();
    QString message = QStringLiteral(
        "成功导入 %1 名学生。\n\n已自动排除 %2 条教师、后勤等非学生记录；另有 %3 条学生记录因组织路径或必填字段不完整而跳过。\n人员编号已保留，可用于搜索。")
                                .arg(inserted)
                                .arg(parsed.skippedNonStudents)
                                .arg(parsed.skippedInvalidStudents);
    if (reconciliation.resolvedStudents > 0)
        message += QStringLiteral("\n\n其中 %1 名花名册人员已补全住宿信息并进入“待分发”；请在花名册人员暂存中人工确认后加入正式库。性别采用花名册数据，照片允许为空。")
                       .arg(reconciliation.resolvedStudents);
    if (reconciliation.incompleteMatches > 0)
        message += QStringLiteral("\n%1 名匹配人员仍缺少有效住宿信息，继续保留在暂存库。")
                       .arg(reconciliation.incompleteMatches);
    if (reconciliation.ignoredReadyStudents > 0)
        message += QStringLiteral("\n已跳过 %1 名处于“待分发”的人员，未改动其现有信息。")
                       .arg(reconciliation.ignoredReadyStudents);
    QMessageBox::information(this, QStringLiteral("导入门禁数据完成"), message);
    logOperation(QStringLiteral("导入门禁数据"),
                 QStringLiteral("文件=%1 导入学生=%2 排除非学生=%3 无效学生=%4")
                     .arg(QFileInfo(filePath).fileName())
                     .arg(inserted)
                     .arg(parsed.skippedNonStudents)
                     .arg(parsed.skippedInvalidStudents));
}
