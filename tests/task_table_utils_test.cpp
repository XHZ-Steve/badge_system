#include "tasktableutils.h"
#include <QApplication>
#include <QColor>
#include <QFileInfo>
#include <QTableWidget>
#include <iostream>

static bool require(bool ok, const char *message)
{
    if (!ok) std::cerr << "FAILED: " << message << '\n';
    return ok;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    using namespace TaskTableUtils;
    TaskProto::PrintTask task;
    task.taskKey = "task-42";
    task.studentId = 42;
    task.name = "snapshot-name";
    task.className = "snapshot-class";
    task.department = "snapshot-department";
    task.boarding = QStringLiteral("走读");
    task.accessories = {QStringLiteral("卡片"), QStringLiteral("挂绳")};
    task.reason = QStringLiteral("遗失");
    task.remark = "remark";
    task.source = "slave-1";
    task.submittedAt = "2026-10-02 12:30:00";
    Student linked;
    linked.id = 42;
    linked.name = "live-name";
    linked.department = "live-department";
    linked.className = "live-class";
    linked.boarding = QStringLiteral("住宿");
    const QStringList statuses = {QStringLiteral("已完成"), QStringLiteral("待打印"),
        QStringLiteral("待审核"), QStringLiteral("审核驳回"), QStringLiteral("已覆盖"), QString(), "unknown"};
    for (View view : {View::Management, View::Registration}) {
        const bool management = view == View::Management;
        QTableWidget table(2, management ? 13 : 12);
        for (bool paid : {false, true}) {
            for (const QString &status : statuses) {
                for (bool hasProof : {false, true}) {
                    task.paid = paid;
                    task.status = status;
                    task.proofPath = hasProof ? "C:/temp/proofs/test image.jpg" : QString();
                    fillRow(&table, 0, task, view, management, linked);
                    const QString accessories = QStringLiteral("卡片、挂绳");
                    const QString paidText = paid ? QStringLiteral("是") : QStringLiteral("否");
                    const QString proof = hasProof ? QStringLiteral("test image.jpg") : QString();
                    const QStringList expected = management
                        ? QStringList{"live-name", "live-class", "live-department", QStringLiteral("住宿"),
                                      accessories, paidText, "remark", QStringLiteral("遗失"), proof,
                                      "slave-1", status, task.submittedAt}
                        : QStringList{"snapshot-name", "snapshot-department", "snapshot-class", QStringLiteral("走读"),
                                      accessories, QStringLiteral("遗失"), proof, status, paidText,
                                      task.submittedAt, "remark"};
                    for (int c = 0; c < expected.size(); ++c)
                        if (!require(table.item(0, c + 1)->text() == expected[c], "column layout and content")) return 1;
                    if (!require(table.item(0, 0)->data(Qt::UserRole).toString() == task.taskKey
                                     && table.item(0, 1)->data(Qt::UserRole).toString() == task.taskKey
                                     && table.item(0, management ? 9 : 7)->data(Qt::UserRole).toString() == task.proofPath
                                     && table.item(0, 0)->checkState() == (management ? Qt::Checked : Qt::Unchecked)
                                     && table.item(0, 0)->flags().testFlag(Qt::ItemIsUserCheckable),
                                 "task key, proof path and checkbox metadata")) return 1;
                    const QColor color = status == QStringLiteral("已完成")
                        ? QColor(42, 170, 96, 76) : QColor(235, 143, 38, 76);
                    for (int c = 0; c < table.columnCount(); ++c)
                        if (!require(table.item(0, c)->background().color() == color, "whole-row status color")) return 1;
                    if (!management && !require(table.item(0, 8)->font().bold()
                                    && table.item(0, 9)->foreground().color()
                                        == QColor(paid ? "#32b777" : "#e99537"),
                                "registration status font and manual payment color")) return 1;
                }
            }
        }
        task.accessories.clear();
        fillRow(&table, 0, task, view);
        if (!require(table.item(0, 1)->text() == task.name && table.item(0, 5)->text() == "-"
                         && table.item(0, 0)->checkState() == Qt::Unchecked,
                     "missing linked student, empty accessories and refresh reset")) return 1;
        TaskProto::PrintTask second = task;
        second.taskKey = "task-43";
        second.name = "A";
        fillRow(&table, 1, second, view);
        table.setSortingEnabled(true);
        table.sortItems(1, Qt::AscendingOrder);
        if (!require(table.item(0, 1)->text() == "A"
                         && table.item(0, 0)->data(Qt::UserRole).toString() == "task-43"
                         && table.item(0, 1)->data(Qt::UserRole).toString() == "task-43",
                     "sorting preserves row identity")) return 1;
        task.accessories = {QStringLiteral("卡片"), QStringLiteral("挂绳")};
    }
    if (!require(task.name == "snapshot-name" && task.className == "snapshot-class"
                     && task.department == "snapshot-department" && task.boarding == QStringLiteral("走读"),
                 "display leaves task snapshot unchanged")) return 1;
    // Registration view shows 已取走 for picked-up completed tasks, 已完成 otherwise.
    {
        QTableWidget regTable(2, 12);
        TaskProto::PrintTask completedUnpicked = task;
        completedUnpicked.status = QStringLiteral("已完成");
        completedUnpicked.pickedUp = false;
        TaskProto::PrintTask completedPicked = completedUnpicked;
        completedPicked.pickedUp = true;
        fillRow(&regTable, 0, completedUnpicked, View::Registration);
        fillRow(&regTable, 1, completedPicked, View::Registration);
        if (!require(regTable.item(0, 8)->text() == QStringLiteral("已完成")
                         && regTable.item(1, 8)->text() == QStringLiteral("已取走"),
                     "registration view distinguishes picked-up completed tasks")) return 1;
    }
    std::cout << "Task table checks passed\n";
    return 0;
}
