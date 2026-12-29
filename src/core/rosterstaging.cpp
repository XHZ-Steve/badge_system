#include "rosterstaging.h"

#include <QDateTime>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QRegularExpression>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
QString normalizedCohort(QString value)
{
    value = value.trimmed();
    value.remove(QRegularExpression(QStringLiteral("[届级年]$")));
    return value;
}

QString normalizedClass(QString value, const QString &cohort)
{
    value = value.trimmed();
    if (!cohort.isEmpty() && value.startsWith(cohort)) value.remove(0, cohort.size());
    return value;
}

QString identityKey(const Student &student)
{
    const QString cohort = normalizedCohort(student.cohort);
    return cohort + QChar(0x1f) + normalizedClass(student.className, cohort)
           + QChar(0x1f) + student.name.trimmed();
}

QString extrasJson(const QMap<QString, QString> &extras)
{
    QJsonObject object;
    for (auto it = extras.cbegin(); it != extras.cend(); ++it) object.insert(it.key(), it.value());
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QMap<QString, QString> extrasFromJson(const QString &json)
{
    QMap<QString, QString> result;
    const QJsonObject object = QJsonDocument::fromJson(json.toUtf8()).object();
    for (auto it = object.begin(); it != object.end(); ++it) result.insert(it.key(), it.value().toString());
    return result;
}
}

RosterStaging::RosterStaging()
    : m_connectionName(QStringLiteral("roster_staging_%1")
                           .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))
{
}

RosterStaging::~RosterStaging()
{
    close();
}

bool RosterStaging::open(const QString &path)
{
    close();
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        m_lastError = m_db.lastError().text();
        return false;
    }
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS roster_staging ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, cohort TEXT NOT NULL DEFAULT '',"
            "department TEXT NOT NULL DEFAULT '', class_name TEXT NOT NULL DEFAULT '',"
            "name TEXT NOT NULL DEFAULT '', gender TEXT NOT NULL DEFAULT '',"
            "boarding TEXT NOT NULL DEFAULT '', photo_path TEXT NOT NULL DEFAULT '',"
            "extras_json TEXT NOT NULL DEFAULT '{}', matched_source TEXT NOT NULL DEFAULT '',"
            "matched_at TEXT NOT NULL DEFAULT '',"
            "source_file TEXT NOT NULL DEFAULT '', imported_at TEXT NOT NULL DEFAULT '',"
            "UNIQUE(cohort,class_name,name))"))) {
        m_lastError = query.lastError().text();
        return false;
    }
    // 兼容既有暂存库：SQLite 不支持一次性 ADD 多列，逐列迁移。
    QSet<QString> columns;
    if (query.exec(QStringLiteral("PRAGMA table_info(roster_staging)")))
        while (query.next()) columns.insert(query.value(1).toString());
    const QVector<QPair<QString, QString>> additions = {
        {QStringLiteral("boarding"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("photo_path"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("extras_json"), QStringLiteral("TEXT NOT NULL DEFAULT '{}'")},
        {QStringLiteral("matched_source"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("matched_at"), QStringLiteral("TEXT NOT NULL DEFAULT ''")}
    };
    for (const auto &addition : additions) {
        if (columns.contains(addition.first)) continue;
        if (!query.exec(QStringLiteral("ALTER TABLE roster_staging ADD COLUMN %1 %2")
                            .arg(addition.first, addition.second))) {
            m_lastError = query.lastError().text();
            return false;
        }
    }
    query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_roster_staging_class ON roster_staging(class_name)"));
    return true;
}

void RosterStaging::close()
{
    if (m_db.isOpen()) m_db.close();
    m_db = QSqlDatabase();
    if (QSqlDatabase::contains(m_connectionName)) QSqlDatabase::removeDatabase(m_connectionName);
}

int RosterStaging::upsert(const QVector<Student> &students, const QString &sourceFile)
{
    if (students.isEmpty()) return 0;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return 0; }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO roster_staging(cohort,department,class_name,name,gender,source_file,imported_at) "
        "VALUES(?,?,?,?,?,?,?) ON CONFLICT(cohort,class_name,name) DO UPDATE SET "
        "department=excluded.department,gender=excluded.gender,source_file=excluded.source_file,"
        "imported_at=excluded.imported_at WHERE NOT ("
        "roster_staging.boarding IN ('住宿','走读') AND trim(roster_staging.cohort)<>'' "
        "AND trim(roster_staging.department)<>'' AND trim(roster_staging.class_name)<>'' "
        "AND trim(roster_staging.name)<>'' AND trim(roster_staging.gender)<>'')"));
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    int count = 0;
    for (const Student &student : students) {
        query.addBindValue(student.cohort);
        query.addBindValue(student.department);
        query.addBindValue(student.className);
        query.addBindValue(student.name);
        query.addBindValue(student.gender);
        query.addBindValue(QFileInfo(sourceFile).fileName());
        query.addBindValue(now);
        if (!query.exec()) {
            m_lastError = query.lastError().text();
            m_db.rollback();
            return 0;
        }
        ++count;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return 0; }
    return count;
}

QVector<StagedRosterStudent> RosterStaging::all() const
{
    QVector<StagedRosterStudent> result;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
            "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path,extras_json,"
            "source_file,imported_at,matched_source,matched_at "
            "FROM roster_staging ORDER BY cohort,class_name,name"))) return result;
    while (query.next()) {
        StagedRosterStudent item;
        item.id = query.value(0).toInt();
        item.student.cohort = query.value(1).toString();
        item.student.department = query.value(2).toString();
        item.student.className = query.value(3).toString();
        item.student.name = query.value(4).toString();
        item.student.gender = query.value(5).toString();
        item.student.boarding = query.value(6).toString();
        item.student.photoPath = query.value(7).toString();
        item.student.extras = extrasFromJson(query.value(8).toString());
        item.sourceFile = query.value(9).toString();
        item.importedAt = query.value(10).toString();
        item.matchedSource = query.value(11).toString();
        item.matchedAt = query.value(12).toString();
        result.append(item);
    }
    return result;
}

bool RosterStaging::updateStudents(const QMap<int, Student> &students, const QString &sourceFile)
{
    if (students.isEmpty()) return true;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE roster_staging SET boarding=?,photo_path=?,extras_json=?,matched_source=?,matched_at=? "
        "WHERE id=? AND NOT (boarding IN ('住宿','走读') AND trim(cohort)<>'' "
        "AND trim(department)<>'' AND trim(class_name)<>'' AND trim(name)<>'' AND trim(gender)<>'')"));
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    for (auto it = students.cbegin(); it != students.cend(); ++it) {
        const QString boarding = it.value().boarding.trimmed();
        query.addBindValue(boarding.isNull() ? QStringLiteral("") : boarding);
        query.addBindValue(it.value().photoPath.isNull() ? QStringLiteral("") : it.value().photoPath);
        query.addBindValue(extrasJson(it.value().extras));
        query.addBindValue(QFileInfo(sourceFile).fileName());
        query.addBindValue(now);
        query.addBindValue(it.key());
        if (!query.exec()) { m_lastError = query.lastError().text(); m_db.rollback(); return false; }
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return false; }
    return true;
}

bool RosterStaging::updatePhotoOnly(const QMap<int, QString> &photoPaths, const QString &sourceFile)
{
    if (photoPaths.isEmpty()) return true;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE roster_staging SET photo_path=?,"
        "matched_source=CASE WHEN trim(matched_source)='' THEN ? ELSE matched_source END,"
        "matched_at=CASE WHEN trim(matched_at)='' THEN ? ELSE matched_at END "
        "WHERE id=? AND trim(photo_path)=''"));
    const QString sourceName = QFileInfo(sourceFile).fileName();
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    for (auto it = photoPaths.cbegin(); it != photoPaths.cend(); ++it) {
        const QString cleanPath = it.value().trimmed();
        if (cleanPath.isEmpty()) continue;
        query.addBindValue(cleanPath);
        query.addBindValue(sourceName);
        query.addBindValue(now);
        query.addBindValue(it.key());
        if (!query.exec()) {
            m_lastError = query.lastError().text();
            m_db.rollback();
            return false;
        }
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return false; }
    return true;
}

bool RosterStaging::applyReconciliation(const RosterReconciliation &result,
                                        const QString &sourceFile)
{
    QMap<int, Student> updates;
    const int count = qMin(result.resolvedStagingIds.size(), result.matchedStudents.size());
    for (int i = 0; i < count; ++i)
        updates.insert(result.resolvedStagingIds.at(i), result.matchedStudents.at(i));
    return updateStudents(updates, sourceFile);
}

RosterReconciliation RosterStaging::reconcile(const QVector<Student> &importedStudents) const
{
    RosterReconciliation result;
    QMap<QString, StagedRosterStudent> stagedByIdentity;
    QSet<QString> readyIdentities;
    for (const StagedRosterStudent &item : all()) {
        if (item.isReady()) readyIdentities.insert(identityKey(item.student));
        else stagedByIdentity.insert(identityKey(item.student), item);
    }

    QSet<int> consumedStagingIds;
    for (const Student &imported : importedStudents) {
        const QString importedIdentity = identityKey(imported);
        if (readyIdentities.contains(importedIdentity)) {
            ++result.ignoredReadyStudents;
            continue;
        }
        const auto stagedIt = stagedByIdentity.constFind(importedIdentity);
        if (stagedIt == stagedByIdentity.cend()) {
            result.formalStudents.append(imported);
            result.unmatchedStudents.append(imported);
            continue;
        }
        const StagedRosterStudent &staged = stagedIt.value();
        if (consumedStagingIds.contains(staged.id)) continue;
        const QString boarding = imported.boarding.trimmed();
        if (boarding != QStringLiteral("住宿") && boarding != QStringLiteral("走读")) {
            ++result.incompleteMatches;
            continue;
        }

        Student merged = imported;
        merged.cohort = staged.student.cohort;
        merged.department = staged.student.department;
        merged.className = staged.student.className;
        merged.name = staged.student.name;
        // 花名册是姓名与性别的权威来源；仅在花名册确实为空时才回退后续数据。
        if (!staged.student.gender.trimmed().isEmpty())
            merged.gender = staged.student.gender;
        merged.boarding = boarding;
        // imported.photoPath 可为空，不影响人员转入正式库。
        result.formalStudents.append(merged);
        result.matchedStudents.append(merged);
        result.resolvedStagingIds.append(staged.id);
        consumedStagingIds.insert(staged.id);
        ++result.resolvedStudents;
    }
    return result;
}

bool RosterStaging::removeIds(const QVector<int> &ids)
{
    if (ids.isEmpty()) return true;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM roster_staging WHERE id=?"));
    for (int id : ids) {
        query.addBindValue(id);
        if (!query.exec()) { m_lastError = query.lastError().text(); m_db.rollback(); return false; }
    }
    return m_db.commit();
}

bool RosterStaging::removeMatching(const QVector<Student> &formalStudents)
{
    if (formalStudents.isEmpty()) return true;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "DELETE FROM roster_staging WHERE cohort=? AND name=? AND (class_name=? OR class_name=?)"));
    for (const Student &student : formalStudents) {
        const QString cohort = normalizedCohort(student.cohort);
        QString className = student.className.trimmed();
        QString prefixedClass = className;
        if (!cohort.isEmpty() && !prefixedClass.startsWith(cohort)) prefixedClass.prepend(cohort);
        query.addBindValue(cohort);
        query.addBindValue(student.name.trimmed());
        query.addBindValue(className);
        query.addBindValue(prefixedClass);
        if (!query.exec()) { m_lastError = query.lastError().text(); m_db.rollback(); return false; }
    }
    return m_db.commit();
}
