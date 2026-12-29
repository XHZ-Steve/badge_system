#pragma once

#include "rosterstaging.h"
#include "student.h"
#include "xlsxreader.h"

#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace TableImport {

enum class TableFormat {
    Auto,
    StandardTable,
    AccessControl,
    Roster
};

enum class DuplicateStrategy {
    FillEmpty,
    SkipExisting,
    OverwriteExisting
};

enum class RowAction {
    Insert,
    Update,
    SkipDuplicate,
    StageResolve
};

struct LoadedWorkbook {
    QString filePath;
    QString fileName;
    QVector<XlsxSheet> sheets;
    TableFormat detectedFormat = TableFormat::StandardTable;
    QString error;
};

struct ParsedTable {
    TableFormat format = TableFormat::StandardTable;
    QVector<Student> students;
    int sourceRows = 0;
    int skippedNonStudents = 0;
    int skippedInvalid = 0;
    QStringList extraFields;
    QString error;
};

struct PlannedRow {
    RowAction action = RowAction::Insert;
    Student student;
    int existingId = 0;
    QString detail;
};

struct ImportPlan {
    QVector<PlannedRow> rows;
    QVector<Student> toInsert;
    QVector<Student> toUpdate;
    int insertCount = 0;
    int updateCount = 0;
    int skipCount = 0;
    int inFileDuplicateCount = 0;
    RosterReconciliation stagingReconciliation;
};

QString formatDisplayName(TableFormat format);
LoadedWorkbook loadWorkbook(const QString &filePath);
ParsedTable parseWorkbook(const LoadedWorkbook &wb,
                          TableFormat format,
                          const QSet<int> &selectedSheetIndices = {});
ImportPlan planImport(const QVector<Student> &incoming,
                      const QVector<Student> &existingFormal,
                      const QMap<int, QMap<QString, QString>> &existingExtras,
                      DuplicateStrategy strategy,
                      const RosterStaging *staging = nullptr,
                      bool reconcileStaging = false,
                      bool stagingOnly = false);

} // namespace TableImport
