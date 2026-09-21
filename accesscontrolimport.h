#ifndef ACCESSCONTROLIMPORT_H
#define ACCESSCONTROLIMPORT_H

#include "dbmanager.h"

#include <QString>
#include <QStringList>
#include <QVector>

struct AccessControlImportResult
{
    QVector<Student> students;
    int sourceRows = 0;
    int skippedNonStudents = 0;
    int skippedInvalidStudents = 0;
    QString error;
};

// 解析门禁系统导出的人员表。仅接受组织路径中形如
// “xx级学生/专业部/班级/走读或住宿”的记录，其他校内人员一律排除。
AccessControlImportResult parseAccessControlRows(const QVector<QStringList> &rows);

#endif
