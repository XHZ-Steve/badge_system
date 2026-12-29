#include "tasktableutils.h"

#include <QColor>
#include <QFileInfo>
#include <QTableWidget>

namespace TaskTableUtils {

QString accessoriesText(const QStringList &accessories)
{
    return accessories.isEmpty() ? QStringLiteral("-") : accessories.join(QStringLiteral("、"));
}

void fillRow(QTableWidget *table, int row, const TaskProto::PrintTask &task,
             View view, bool checked, const Student &linked)
{
    const bool management = view == View::Management;
    const bool useLinked = management && linked.id > 0;
    const QString name = useLinked ? linked.name : task.name;
    const QString department = useLinked ? linked.department : task.department;
    const QString className = useLinked ? linked.className : task.className;
    const QString boarding = useLinked ? linked.boarding : task.boarding;
    const QString accessories = accessoriesText(task.accessories);
    const QString paid = task.paid ? QStringLiteral("是") : QStringLiteral("否");
    const QString proof = task.proofPath.isEmpty() ? QString() : QFileInfo(task.proofPath).fileName();
    const QString statusText = (!management && task.status == QStringLiteral("已完成") && task.pickedUp)
        ? QStringLiteral("已取走") : task.status;
    const QStringList columns = management
        ? QStringList{name, className, department, boarding, accessories, paid, task.remark,
                      task.reason, proof, task.source, task.status, task.submittedAt}
        : QStringList{name, department, className, boarding, accessories, task.reason,
                      proof, statusText, paid, task.submittedAt, task.remark};
    auto *checkbox = new QTableWidgetItem;
    checkbox->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    checkbox->setFlags(checkbox->flags() | Qt::ItemIsUserCheckable);
    checkbox->setData(Qt::UserRole, task.taskKey);
    table->setItem(row, 0, checkbox);
    const int proofColumn = management ? 9 : 7;
    const int statusColumn = management ? 11 : 8;
    for (int c = 0; c < columns.size(); ++c) {
        const int column = c + 1;
        auto *item = new QTableWidgetItem(columns[c]);
        if (column == 1) item->setData(Qt::UserRole, task.taskKey);
        if (column == proofColumn) item->setData(Qt::UserRole, task.proofPath);
        if (!management && column == statusColumn) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
        }
        if (!management && column == 9)
            item->setForeground(QColor(task.paid ? QStringLiteral("#32b777") : QStringLiteral("#e99537")));
        table->setItem(row, column, item);
    }
    const QColor color = task.status == QStringLiteral("已完成")
        ? QColor(42, 170, 96, 76) : QColor(235, 143, 38, 76);
    for (int column = 0; column < table->columnCount(); ++column)
        if (auto *item = table->item(row, column)) item->setBackground(color);
}

} // namespace TaskTableUtils
