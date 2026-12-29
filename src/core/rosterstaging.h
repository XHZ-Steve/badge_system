#ifndef ROSTERSTAGING_H
#define ROSTERSTAGING_H

#include "student.h"
#include <QVector>

#include <QSqlDatabase>

struct StagedRosterStudent
{
    int id = 0;
    Student student;
    QString sourceFile;
    QString importedAt;
    QString matchedSource;
    QString matchedAt;

    bool isReady() const
    {
        const QString value = student.boarding.trimmed();
        const bool boardingReady = value == QStringLiteral("住宿") || value == QStringLiteral("走读");
        return boardingReady && !student.cohort.trimmed().isEmpty()
               && !student.department.trimmed().isEmpty()
               && !student.className.trimmed().isEmpty()
               && !student.name.trimmed().isEmpty()
               && !student.gender.trimmed().isEmpty();
    }
};

struct RosterReconciliation
{
    QVector<Student> formalStudents;
    QVector<Student> matchedStudents;
    QVector<Student> unmatchedStudents;
    QVector<int> resolvedStagingIds;
    int resolvedStudents = 0;
    int incompleteMatches = 0;
    int ignoredReadyStudents = 0;
};

class RosterStaging
{
public:
    RosterStaging();
    ~RosterStaging();

    bool open(const QString &path);
    void close();
    int upsert(const QVector<Student> &students, const QString &sourceFile);
    QVector<StagedRosterStudent> all() const;
    // 将带住宿信息的 Excel/门禁人员与花名册暂存人员合并。
    // 身份与性别以花名册为准，住宿/照片/额外字段来自后续导入。
    RosterReconciliation reconcile(const QVector<Student> &importedStudents) const;
    // 将匹配结果留在暂存库中。补全住宿信息后进入“待分发”，不会自动写入正式库。
    bool applyReconciliation(const RosterReconciliation &result, const QString &sourceFile);
    // 照片匹配等场景按暂存 ID 更新补全信息。
    bool updateStudents(const QMap<int, Student> &students, const QString &sourceFile);
    // 仅为暂存人员（含已进入“待分发”的人员）补充空照片路径，不改动身份/性别/住宿字段。
    bool updatePhotoOnly(const QMap<int, QString> &photoPaths, const QString &sourceFile);
    bool removeIds(const QVector<int> &ids);
    bool removeMatching(const QVector<Student> &formalStudents);
    QString lastError() const { return m_lastError; }

private:
    QSqlDatabase m_db;
    QString m_connectionName;
    QString m_lastError;
};

#endif
