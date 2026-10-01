#pragma once

#include "student.h"
#include <QVector>
#include <QStringList>

namespace StudentImport {

struct HeaderMap {
    int colCohort = -1;   // 届数
    int colDept = -1;     // 专业部
    int colClass = -1;    // 班级
    int colName = -1;     // 姓名 (必须有)
    int colGender = -1;   // 性别
    int colBoarding = -1; // 走读/住宿
    QVector<int> extraCols;    // 未映射到标准字段的额外列索引
    QStringList extraNames;    // 额外列名(表头, 即动态字段名)
    bool valid = false;
};

struct ParsedRows {
    HeaderMap header;
    int startRow = 0;
    QVector<Student> students;
};

QVector<QStringList> readRows(const QString &filePath, QString *error = nullptr);
ParsedRows parseRows(const QVector<QStringList> &rows);

} // namespace StudentImport
