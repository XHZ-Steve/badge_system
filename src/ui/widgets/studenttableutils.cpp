#include "studenttableutils.h"
#include <QTableWidget>
#include <QMimeData>
#include <algorithm>

namespace StudentTableUtils {

QSet<int> checkedStudentIds(const QTableWidget *table)
{
    QSet<int> ids;
    if (!table) return ids;
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto *item = table->item(row, 0);
        if (item && item->checkState() == Qt::Checked)
            ids.insert(item->data(Qt::UserRole).toInt());
    }
    return ids;
}

int currentStudentId(const QTableWidget *table)
{
    if (!table || table->currentRow() < 0) return 0;
    const auto *item = table->item(table->currentRow(), 0);
    return item ? item->data(Qt::UserRole).toInt() : 0;
}

int rowForStudentId(const QTableWidget *table, int id)
{
    if (!table || id <= 0) return -1;
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto *item = table->item(row, 0);
        if (item && item->data(Qt::UserRole).toInt() == id) return row;
    }
    return -1;
}

namespace {
using Field = QString Student::*;
QList<Field> fields(bool badgeTable)
{
    if (badgeTable)
        return {&Student::name, &Student::className, &Student::department,
                &Student::gender, &Student::boarding};
    return {&Student::cohort, &Student::department, &Student::className,
            &Student::name, &Student::gender, &Student::boarding, &Student::photoPath};
}
} // namespace

void setStudentFieldByCol(Student &student, int column, const QString &value, bool badgeTable)
{
    const auto columns = fields(badgeTable);
    if (column > 0 && column <= columns.size()) student.*columns[column - 1] = value;
}

void fillStudentRow(QTableWidget *table, int row, const Student &student,
                    bool badgeTable, bool checked)
{
    auto *checkbox = new QTableWidgetItem;
    checkbox->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    checkbox->setFlags(checkbox->flags() | Qt::ItemIsUserCheckable);
    checkbox->setData(Qt::UserRole, student.id);
    table->setItem(row, 0, checkbox);
    const auto columns = fields(badgeTable);
    for (int c = 0; c < columns.size(); ++c)
        table->setItem(row, c + 1, new QTableWidgetItem(student.*columns[c]));
}

ClipboardData selectedCellsData(const QTableWidget *t)
{
    ClipboardData result;
    if (!t) return result;
    QList<QTableWidgetItem*> cells;
    for (auto *it : t->selectedItems())
        if (it->column() != 0 && !it->text().isEmpty()) cells.append(it);
    result.count = cells.size();
    if (cells.isEmpty()) return result;
    if (cells.size() == 1) {
        result.text = cells.first()->text();
    } else {
        // 按 行->列 组织网格
        QMap<int, QMap<int, QString>> grid;
        QList<int> rows;
        QList<int> colList;
        for (auto *it : cells) {
            grid[it->row()][it->column()] = it->text();
            if (!rows.contains(it->row())) rows.append(it->row());
            if (!colList.contains(it->column())) colList.append(it->column());
        }
        std::sort(rows.begin(), rows.end());
        std::sort(colList.begin(), colList.end());

        // 纯文本 TSV (粘贴到 Excel 可自动分列)
        QStringList tsvLines;
        for (int r : rows) {
            QStringList vals;
            for (int c : colList) vals << grid.value(r).value(c);
            tsvLines << vals.join(QStringLiteral("\t"));
        }
        // HTML 表格 (粘贴到 Excel/WPS 保留表格结构)
        QString html = QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"2\"><tr>");
        for (int c : colList) {
            QString h = t->horizontalHeaderItem(c) ? t->horizontalHeaderItem(c)->text() : QString();
            html += QStringLiteral("<th>%1</th>").arg(h.toHtmlEscaped());
        }
        html += QStringLiteral("</tr>");
        for (int r : rows) {
            html += QStringLiteral("<tr>");
            for (int c : colList)
                html += QStringLiteral("<td>%1</td>").arg(grid.value(r).value(c).toHtmlEscaped());
            html += QStringLiteral("</tr>");
        }
        html += QStringLiteral("</table>");

        result.text = tsvLines.join(QStringLiteral("\n"));
        result.html = html;
    }
    return result;
}

ClipboardData rowsData(const QTableWidget *t, bool checkedOnly)
{
    ClipboardData result;
    if (!t) return result;
    QList<int> rows;
    if (checkedOnly) {
        for (int r = 0; r < t->rowCount(); ++r) {
            auto *it = t->item(r, 0);
            if (it && it->checkState() == Qt::Checked) rows.append(r);
        }
    } else {
        for (const auto &rg : t->selectedRanges())
            for (int r = rg.topRow(); r <= rg.bottomRow(); ++r) rows.append(r);
        if (rows.isEmpty() && t->currentRow() >= 0) rows.append(t->currentRow());
    }
    // 去重 (QSet 保持唯一性, 顺序按首次出现)
    QList<int> uniq;
    QSet<int> seen;
    for (int r : rows) {
        if (!seen.contains(r)) { seen.insert(r); uniq.append(r); }
    }
    rows = uniq;
    QStringList lines;
    for (int r : rows) {
        QStringList cells;
        for (int c = 1; c < t->columnCount(); ++c) { // 跳过第0列勾选/标记
            auto *it = t->item(r, c);
            if (it) cells << it->text();
        }
        lines << cells.join(QStringLiteral("\t"));
    }
    result.count = rows.size();
    result.text = lines.join(QStringLiteral("\n"));
    return result;
}

QMimeData *createMimeData(const ClipboardData &data)
{
    auto *mime = new QMimeData;
    mime->setText(data.text);
    if (!data.html.isEmpty()) mime->setHtml(data.html);
    return mime;
}

} // namespace StudentTableUtils
