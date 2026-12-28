#ifndef PHOTOIMPORTER_H
#define PHOTOIMPORTER_H

#include "student.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

struct PhotoImportPlan
{
    QMap<int, QString> photoPaths;
    // 文件名后缀推断出的住宿信息。暂存花名册人员依靠此字段补全后转入正式库。
    QMap<int, QString> boardingByStudentId;
    int imageFiles = 0;
    int matchedFiles = 0;
    int unmatchedFiles = 0;
    int ambiguousFiles = 0;
    int conflictingFiles = 0;
    int matchedClassFolders = 0;
    QString error;
    QStringList unmatchedExamples;
    QStringList unmatchedPhotoPaths;
    QMap<QString, QString> inferredCohorts;
    QMap<QString, QString> inferredClasses;
};

struct PhotoReviewResult
{
    QString directory;
    int copiedFiles = 0;
    int matchedCopiedFiles = 0;
    int unmatchedCopiedFiles = 0;
    int skippedFiles = 0;
    QString error;
};

struct PhotoPackageResult
{
    QString directory;
    int exported = 0;
    int skipped = 0;
    QString error;
};

PhotoPackageResult exportPhotoPackage(const QVector<Student> &students, const QString &parentDirectory);

PhotoImportPlan buildPhotoImportPlan(const QVector<Student> &students,
                                     const QString &rootDirectory);
PhotoImportPlan buildPhotoImportPlan(const QVector<Student> &students,
                                     const QStringList &rootDirectories);
PhotoReviewResult createPhotoReviewDirectory(const QVector<Student> &students,
                                             const PhotoImportPlan &plan,
                                             const QString &cacheRoot);

#endif
