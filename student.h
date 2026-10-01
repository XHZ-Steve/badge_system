#pragma once

#include <QString>
#include <QMap>

struct Student {
    int id = 0;
    QString cohort;      // 届数
    QString department;  // 专业部
    QString className;   // 班级
    QString name;        // 姓名
    QString gender;      // 性别
    QString boarding;    // 走读/住宿
    QString photoPath;   // 照片路径
    // 额外字段(导入表格中的自定义表头列, 如 学号/电话/民族等), 可参与关键字搜索
    QMap<QString, QString> extras;
};
