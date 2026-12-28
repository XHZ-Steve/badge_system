#pragma once

#include "student.h"
#include "taskproto.h"

class QTableWidget;

namespace TaskTableUtils {

enum class View { Management, Registration };
QString accessoriesText(const QStringList &accessories);
void fillRow(QTableWidget *table, int row, const TaskProto::PrintTask &task,
             View view, bool checked = false, const Student &linked = Student{});

} // namespace TaskTableUtils
