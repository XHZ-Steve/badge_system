#ifndef ROSTERIMPORTER_H
#define ROSTERIMPORTER_H

#include "student.h"
#include "xlsxreader.h"

struct RosterImportResult
{
    QVector<Student> students;
    int sheets = 0;
    int skippedRows = 0;
    QString error;
};

RosterImportResult parseRosterSheets(const QVector<XlsxSheet> &sheets,
                                     const QString &sourceFileName);

#endif
