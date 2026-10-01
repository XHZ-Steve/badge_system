#pragma once

#include "dbmanager.h"
#include <QSet>

class QTableWidget;
class QMimeData;

namespace StudentTableUtils {

struct ClipboardData {
    int count = 0;
    QString text;
    QString html;
};

QSet<int> checkedStudentIds(const QTableWidget *table);
int currentStudentId(const QTableWidget *table);
int rowForStudentId(const QTableWidget *table, int id);
void setStudentFieldByCol(Student &student, int column, const QString &value, bool badgeTable);
void fillStudentRow(QTableWidget *table, int row, const Student &student,
                    bool badgeTable, bool checked = false);
ClipboardData selectedCellsData(const QTableWidget *table);
ClipboardData rowsData(const QTableWidget *table, bool checkedOnly);
// Caller transfers ownership to QClipboard or deletes the returned object.
QMimeData *createMimeData(const ClipboardData &data);

} // namespace StudentTableUtils
