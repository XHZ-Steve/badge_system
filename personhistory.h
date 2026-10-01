#pragma once

#include <QString>
#include <QtGlobal>

struct PersonHistoryPoint {
    qint64 id = 0;
    qint64 parentId = 0;
    QString branchId;
    QString createdAt;
    QString action;
    QString label;
    qint64 targetId = 0;
    int changeCount = 0;
    bool current = false;
};
