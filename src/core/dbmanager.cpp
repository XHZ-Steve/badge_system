#include "dbmanager.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>
#include <QThread>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QUuid>
#include <QSet>
#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <numeric>

// null QString 绑定到 NOT NULL 列时, QSQLITE 驱动会将其视为 NULL 导致约束失败;
// 统一把 null 归一化为空字符串, 保证字段缺失时也能正常写入
static QString nn(const QString &s)
{
    return s.isNull() ? QStringLiteral("") : s;
}

// 关键字分词: 按空白(空格/制表/换行)分割为多个词
static QStringList splitTerms(const QString &keyword)
{
    return keyword.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
}

static bool execSql(QSqlDatabase &db, const QString &sql, QString *error = nullptr)
{
    QSqlQuery query(db);
    if (query.exec(sql)) return true;
    if (error) *error = query.lastError().text();
    return false;
}

// 读取表的列名列表; 表不存在返回空列表
static QStringList tableColumns(QSqlDatabase &db, const QString &table)
{
    QStringList cols;
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) return cols;
    while (q.next()) cols << q.value(1).toString();
    return cols;
}

// 旧库缺列迁移: 早期版本创建的表缺后来新增的列时, CREATE TABLE IF NOT EXISTS
// 不会补列, 会导致 INSERT/SELECT 全部静默失败 (登记/任务两边都看不到数据)。
// 这里逐列检查, 缺则 ALTER TABLE ADD COLUMN 补齐。
static void ensureColumns(QSqlDatabase &db, const QString &table,
                          const QVector<QPair<QString, QString>> &cols)
{
    const QStringList have = tableColumns(db, table);
    if (have.isEmpty()) return; // 表不存在: 由 CREATE TABLE 负责创建
    QSqlQuery q(db);
    for (const auto &c : cols) {
        if (!have.contains(c.first, Qt::CaseInsensitive))
            q.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 %3").arg(table, c.first, c.second));
    }
}

struct RecordedStudentChange {
    int studentId = 0;
    bool hasBefore = false;
    Student before;
    bool hasAfter = false;
    Student after;
};

static Student historyStudent(QSqlDatabase &db, int id);
static bool appendPersonHistory(QSqlDatabase &db, const QString &action,
                                const QString &label,
                                const QVector<RecordedStudentChange> &changes,
                                QString *error, qint64 parentOverride = -1,
                                const QString &branchOverride = QString(),
                                qint64 targetId = 0);
static bool ensurePersonHistoryBaseline(QSqlDatabase &db, QString *error);

DbManager::DbManager(QObject *parent) : QObject(parent)
{
}

DbManager::~DbManager()
{
    close();
}

bool DbManager::open(const QString &path)
{
    if (m_db.isOpen()) m_db.close();
    m_redoHistory.clear();
    m_db = QSqlDatabase::addDatabase("QSQLITE", "badgesys_conn");
    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        m_lastError = m_db.lastError().text();
        return false;
    }
    execSql(m_db, QStringLiteral("PRAGMA foreign_keys = ON;"));
    execSql(m_db, QStringLiteral("PRAGMA synchronous = NORMAL;"));
    return true;
}

void DbManager::close()
{
    m_redoHistory.clear();
    if (m_db.isOpen()) m_db.close();
    QString cn = m_db.connectionName();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(cn);
}

bool DbManager::initSchema()
{
    QSqlQuery q(m_db);
    bool ok = q.exec(
        "CREATE TABLE IF NOT EXISTS students ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "cohort TEXT NOT NULL DEFAULT '',"
        "department TEXT NOT NULL DEFAULT '',"
        "class_name TEXT NOT NULL DEFAULT '',"
        "name TEXT NOT NULL DEFAULT '',"
        "gender TEXT NOT NULL DEFAULT '',"
        "boarding TEXT NOT NULL DEFAULT '',"
        "photo_path TEXT NOT NULL DEFAULT ''"
        ");");
    if (!ok) { m_lastError = q.lastError().text(); return false; }
    q.exec("CREATE INDEX IF NOT EXISTS idx_students_dept ON students(department);");
    q.exec("CREATE INDEX IF NOT EXISTS idx_students_class ON students(class_name);");
    q.exec("CREATE INDEX IF NOT EXISTS idx_students_name ON students(name);");
    // 额外字段表: 存储导入表格中的自定义表头列 (如 学号/电话等)
    ok = q.exec(
        "CREATE TABLE IF NOT EXISTS student_extra ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "student_id INTEGER NOT NULL,"
        "field_name TEXT NOT NULL,"
        "field_value TEXT NOT NULL DEFAULT ''"
        ");");
    if (!ok) { m_lastError = q.lastError().text(); return false; }
    q.exec("CREATE INDEX IF NOT EXISTS idx_extra_student ON student_extra(student_id);");
    q.exec("CREATE INDEX IF NOT EXISTS idx_extra_name ON student_extra(field_name);");

    // 打印任务表 (主机/从机库同构; 从机额外使用 "已提交" 状态)
    ok = q.exec(
        "CREATE TABLE IF NOT EXISTS print_tasks ("
        "task_key TEXT PRIMARY KEY,"
        "name TEXT NOT NULL DEFAULT '',"
        "class_name TEXT NOT NULL DEFAULT '',"
        "department TEXT NOT NULL DEFAULT '',"
        "gender TEXT NOT NULL DEFAULT '',"
        "boarding TEXT NOT NULL DEFAULT '',"
        "accessories TEXT NOT NULL DEFAULT '',"
        "paid INTEGER NOT NULL DEFAULT 0,"
        "remark TEXT NOT NULL DEFAULT '',"
        "reason TEXT NOT NULL DEFAULT '',"
        "proof_path TEXT NOT NULL DEFAULT '',"
        "amount_cents INTEGER NOT NULL DEFAULT 0,"
        "status TEXT NOT NULL DEFAULT '待打印',"
        "source TEXT NOT NULL DEFAULT '',"
        "slave_id TEXT NOT NULL DEFAULT '',"
        "submitted_at TEXT NOT NULL DEFAULT '',"
        "finished_at TEXT NOT NULL DEFAULT '',"
        "student_id INTEGER NOT NULL DEFAULT 0,"
        "picked_up INTEGER NOT NULL DEFAULT 0,"
        "picked_up_at TEXT NOT NULL DEFAULT ''"
        ");");
    if (!ok) { m_lastError = q.lastError().text(); return false; }
    q.exec("CREATE INDEX IF NOT EXISTS idx_print_tasks_status ON print_tasks(status);");
    q.exec("CREATE INDEX IF NOT EXISTS idx_print_tasks_class ON print_tasks(class_name);");

    // 兼容旧版数据库: 补齐后期新增的列 (无则跳过, 表已存在时 CREATE TABLE 不生效)
    ensureColumns(m_db, QStringLiteral("students"), {
        {QStringLiteral("cohort"),      QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("department"),  QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("class_name"),  QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("gender"),      QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("boarding"),    QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("photo_path"),  QStringLiteral("TEXT NOT NULL DEFAULT ''")},
    });
    ensureColumns(m_db, QStringLiteral("print_tasks"), {
        {QStringLiteral("name"),         QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("class_name"),   QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("department"),   QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("gender"),       QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("boarding"),     QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("accessories"),  QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("paid"),         QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("remark"),       QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("reason"),       QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("proof_path"),   QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("amount_cents"), QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("source"),       QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("slave_id"),     QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("submitted_at"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("finished_at"),  QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("student_id"),   QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("picked_up"),    QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("picked_up_at"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
    });
    // 旧任务没有保存人员 ID：仅对姓名、班级和专业部能够唯一定位的记录自动补链。
    q.exec(QStringLiteral(
        "UPDATE print_tasks SET student_id=(SELECT s.id FROM students s "
        "WHERE s.name=print_tasks.name "
        "AND (print_tasks.class_name='' OR s.class_name=print_tasks.class_name) "
        "AND (print_tasks.department='' OR s.department=print_tasks.department) LIMIT 1) "
        "WHERE student_id=0 AND 1=(SELECT COUNT(*) FROM students s "
        "WHERE s.name=print_tasks.name "
        "AND (print_tasks.class_name='' OR s.class_name=print_tasks.class_name) "
        "AND (print_tasks.department='' OR s.department=print_tasks.department))"));
    // 付款功能上线前已存在的任务没有金额与付款字段，但它们已经进入过原打印流程。
    // 将这些历史记录视为已付款，避免升级后出现“已提交/已完成但未付款”的矛盾状态。
    q.exec(QStringLiteral(
        "UPDATE print_tasks SET paid=1 "
        "WHERE paid=0 AND amount_cents=0 AND status<>'待付款'"));

    ok = q.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS person_history_ops ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,parent_id INTEGER,branch_id TEXT NOT NULL,"
        "created_at TEXT NOT NULL,action TEXT NOT NULL,label TEXT NOT NULL DEFAULT '',"
        "target_id INTEGER NOT NULL DEFAULT 0,merged_count INTEGER NOT NULL DEFAULT 1,"
        "hidden INTEGER NOT NULL DEFAULT 0)"));
    if (!ok) { m_lastError = q.lastError().text(); return false; }
    ensureColumns(m_db, QStringLiteral("person_history_ops"), {
        {QStringLiteral("merged_count"), QStringLiteral("INTEGER NOT NULL DEFAULT 1")},
        {QStringLiteral("hidden"), QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
    });
    ok = q.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS person_history_changes ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,operation_id INTEGER NOT NULL,student_id INTEGER NOT NULL,"
        "before_blob BLOB,after_blob BLOB)"));
    if (!ok) { m_lastError = q.lastError().text(); return false; }
    q.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_person_history_parent ON person_history_ops(parent_id)"));
    q.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_person_history_changes_op ON person_history_changes(operation_id)"));
    ok = q.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS person_history_meta (key TEXT PRIMARY KEY,value TEXT NOT NULL DEFAULT '')"));
    if (!ok) { m_lastError = q.lastError().text(); return false; }
    if (!ensurePersonHistoryBaseline(m_db, &m_lastError)) return false;
    return true;
}

// 写入一名学生的额外字段 (需在已开启事务或自动提交模式下调用)
static bool insertExtras(QSqlDatabase &db, int studentId,
                         const QMap<QString, QString> &extras, QString *error = nullptr)
{
    if (extras.isEmpty()) return true;
    QSqlQuery q(db);
    q.prepare("INSERT INTO student_extra(student_id, field_name, field_value) VALUES(?,?,?)");
    for (auto it = extras.constBegin(); it != extras.constEnd(); ++it) {
        QString v = it.value();
        if (v.isNull()) v = QString();
        q.addBindValue(studentId);
        q.addBindValue(it.key());
        q.addBindValue(v);
        if (!q.exec()) {
            if (error) *error = q.lastError().text();
            return false;
        }
    }
    return true;
}

static Student historyStudent(QSqlDatabase &db, int id)
{
    Student student;
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path FROM students WHERE id=?"));
    query.addBindValue(id);
    if (!query.exec() || !query.next()) return student;
    student.id = query.value(0).toInt();
    student.cohort = query.value(1).toString();
    student.department = query.value(2).toString();
    student.className = query.value(3).toString();
    student.name = query.value(4).toString();
    student.gender = query.value(5).toString();
    student.boarding = query.value(6).toString();
    student.photoPath = query.value(7).toString();
    QSqlQuery extras(db);
    extras.prepare(QStringLiteral("SELECT field_name,field_value FROM student_extra WHERE student_id=?"));
    extras.addBindValue(id);
    if (extras.exec()) while (extras.next())
        student.extras.insert(extras.value(0).toString(), extras.value(1).toString());
    return student;
}

static QByteArray historyBlob(const Student &student)
{
    QJsonObject object;
    object[QStringLiteral("id")] = student.id;
    object[QStringLiteral("cohort")] = student.cohort;
    object[QStringLiteral("department")] = student.department;
    object[QStringLiteral("class")] = student.className;
    object[QStringLiteral("name")] = student.name;
    object[QStringLiteral("gender")] = student.gender;
    object[QStringLiteral("boarding")] = student.boarding;
    object[QStringLiteral("photo")] = student.photoPath;
    QJsonObject extras;
    for (auto it = student.extras.cbegin(); it != student.extras.cend(); ++it)
        extras[it.key()] = it.value();
    object[QStringLiteral("extras")] = extras;
    return qCompress(QJsonDocument(object).toJson(QJsonDocument::Compact), 9);
}

static Student studentFromHistoryBlob(const QByteArray &blob)
{
    Student student;
    const QJsonObject object = QJsonDocument::fromJson(qUncompress(blob)).object();
    student.id = object.value(QStringLiteral("id")).toInt();
    student.cohort = object.value(QStringLiteral("cohort")).toString();
    student.department = object.value(QStringLiteral("department")).toString();
    student.className = object.value(QStringLiteral("class")).toString();
    student.name = object.value(QStringLiteral("name")).toString();
    student.gender = object.value(QStringLiteral("gender")).toString();
    student.boarding = object.value(QStringLiteral("boarding")).toString();
    student.photoPath = object.value(QStringLiteral("photo")).toString();
    const QJsonObject extras = object.value(QStringLiteral("extras")).toObject();
    for (auto it = extras.begin(); it != extras.end(); ++it)
        student.extras.insert(it.key(), it.value().toString());
    return student;
}

static qint64 currentHistoryHead(QSqlDatabase &db)
{
    QSqlQuery query(db);
    query.exec(QStringLiteral("SELECT value FROM person_history_meta WHERE key='current_head'"));
    return query.next() ? query.value(0).toLongLong() : 0;
}

static bool appendPersonHistory(QSqlDatabase &db, const QString &action,
                                const QString &label,
                                const QVector<RecordedStudentChange> &changes,
                                QString *error, qint64 parentOverride,
                                const QString &branchOverride, qint64 targetId)
{
    const qint64 parentId = parentOverride >= 0 ? parentOverride : currentHistoryHead(db);
    QString branchId = branchOverride;
    if (branchId.isEmpty() && parentId > 0) {
        QSqlQuery parent(db);
        parent.prepare(QStringLiteral("SELECT branch_id FROM person_history_ops WHERE id=?"));
        parent.addBindValue(parentId);
        if (parent.exec() && parent.next()) branchId = parent.value(0).toString();
    }
    // 撤销后再编辑会从旧节点长出新支线，不能继续冒用已有后续的支线编号。
    if (parentOverride < 0 && branchOverride.isEmpty() && parentId > 0) {
        QSqlQuery child(db);
        child.prepare(QStringLiteral(
            "SELECT 1 FROM person_history_ops WHERE parent_id=? AND hidden=0 LIMIT 1"));
        child.addBindValue(parentId);
        if (child.exec() && child.next())
            branchId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    if (branchId.isEmpty()) branchId = QUuid::createUuid().toString(QUuid::WithoutBraces);

    const QDateTime now = QDateTime::currentDateTime();
    QSqlQuery operation(db);
    operation.prepare(QStringLiteral(
        "INSERT INTO person_history_ops(parent_id,branch_id,created_at,action,label,target_id,merged_count) VALUES(?,?,?,?,?,?,1)"));
    operation.addBindValue(parentId > 0 ? QVariant(parentId) : QVariant());
    operation.addBindValue(branchId);
    operation.addBindValue(now.toString(Qt::ISODateWithMs));
    operation.addBindValue(action);
    operation.addBindValue(label);
    operation.addBindValue(targetId);
    if (!operation.exec()) { if (error) *error = operation.lastError().text(); return false; }
    const qint64 operationId = operation.lastInsertId().toLongLong();

    QSqlQuery changeQuery(db);
    changeQuery.prepare(QStringLiteral(
        "INSERT INTO person_history_changes(operation_id,student_id,before_blob,after_blob) VALUES(?,?,?,?)"));
    for (const RecordedStudentChange &change : changes) {
        changeQuery.addBindValue(operationId);
        changeQuery.addBindValue(change.studentId);
        changeQuery.addBindValue(change.hasBefore ? QVariant(historyBlob(change.before)) : QVariant());
        changeQuery.addBindValue(change.hasAfter ? QVariant(historyBlob(change.after)) : QVariant());
        if (!changeQuery.exec()) { if (error) *error = changeQuery.lastError().text(); return false; }
    }
    QSqlQuery head(db);
    head.prepare(QStringLiteral(
        "INSERT INTO person_history_meta(key,value) VALUES('current_head',?) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value"));
    head.addBindValue(QString::number(operationId));
    if (!head.exec()) { if (error) *error = head.lastError().text(); return false; }
    return true;
}

static bool ensurePersonHistoryBaseline(QSqlDatabase &db, QString *error)
{
    QSqlQuery count(db);
    if (!count.exec(QStringLiteral("SELECT COUNT(*) FROM person_history_ops")) || !count.next()) {
        if (error) *error = count.lastError().text();
        return false;
    }
    if (count.value(0).toInt() > 0) return true;
    if (!db.transaction()) { if (error) *error = db.lastError().text(); return false; }
    QVector<RecordedStudentChange> changes;
    QSqlQuery ids(QStringLiteral("SELECT id FROM students ORDER BY id"), db);
    while (ids.next()) {
        RecordedStudentChange change;
        change.studentId = ids.value(0).toInt();
        change.hasAfter = true;
        change.after = historyStudent(db, change.studentId);
        changes.append(change);
    }
    if (!appendPersonHistory(db, QStringLiteral("baseline"), QStringLiteral("启用还原点系统"),
                             changes, error, 0, QUuid::createUuid().toString(QUuid::WithoutBraces))) {
        db.rollback();
        return false;
    }
    if (!db.commit()) { if (error) *error = db.lastError().text(); return false; }
    return true;
}

int DbManager::batchInsert(const QVector<Student> &list)
{
    if (list.isEmpty()) return 0;
    if (!m_db.transaction()) {
        m_lastError = m_db.lastError().text();
        return 0;
    }
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO students(cohort,department,class_name,name,gender,boarding,photo_path)"
              " VALUES(?,?,?,?,?,?,?)");
    int cnt = 0;
    QVector<RecordedStudentChange> historyChanges;
    for (const auto &s : list) {
        q.addBindValue(nn(s.cohort));
        q.addBindValue(nn(s.department));
        q.addBindValue(nn(s.className));
        q.addBindValue(nn(s.name));
        q.addBindValue(nn(s.gender));
        q.addBindValue(nn(s.boarding));
        q.addBindValue(nn(s.photoPath));
        if (q.exec()) {
            QString extrasError;
            if (!insertExtras(m_db, q.lastInsertId().toInt(), s.extras, &extrasError)) {
                m_lastError = extrasError;
                m_db.rollback();
                return 0;
            }
            RecordedStudentChange change;
            change.studentId = q.lastInsertId().toInt();
            change.hasAfter = true;
            change.after = s;
            change.after.id = change.studentId;
            historyChanges.append(change);
            ++cnt;
        } else {
            m_lastError = q.lastError().text();
            m_db.rollback();
            return 0;
        }
    }
    if (!appendPersonHistory(m_db, QStringLiteral("insert"),
                             QStringLiteral("批量新增 %1 人").arg(cnt),
                             historyChanges, &m_lastError)) {
        m_db.rollback();
        return 0;
    }
    if (!m_db.commit()) {
        m_lastError = m_db.lastError().text();
        m_db.rollback();
        return 0;
    }
    return cnt;
}

bool DbManager::batchUpsert(const QVector<Student> &toInsert,
                            const QVector<Student> &toUpdate,
                            const QString &historyLabel)
{
    if (toInsert.isEmpty() && toUpdate.isEmpty()) return true;
    if (!m_db.transaction()) {
        m_lastError = m_db.lastError().text();
        return false;
    }
    QVector<RecordedStudentChange> historyChanges;
    historyChanges.reserve(toInsert.size() + toUpdate.size());

    if (!toInsert.isEmpty()) {
        QSqlQuery q(m_db);
        q.prepare("INSERT INTO students(cohort,department,class_name,name,gender,boarding,photo_path)"
                  " VALUES(?,?,?,?,?,?,?)");
        for (const auto &s : toInsert) {
            q.addBindValue(nn(s.cohort));
            q.addBindValue(nn(s.department));
            q.addBindValue(nn(s.className));
            q.addBindValue(nn(s.name));
            q.addBindValue(nn(s.gender));
            q.addBindValue(nn(s.boarding));
            q.addBindValue(nn(s.photoPath));
            if (!q.exec()) {
                m_lastError = q.lastError().text();
                m_db.rollback();
                return false;
            }
            const int newId = q.lastInsertId().toInt();
            QString extrasError;
            if (!insertExtras(m_db, newId, s.extras, &extrasError)) {
                m_lastError = extrasError;
                m_db.rollback();
                return false;
            }
            RecordedStudentChange change;
            change.studentId = newId;
            change.hasAfter = true;
            change.after = s;
            change.after.id = newId;
            historyChanges.append(change);
        }
    }

    if (!toUpdate.isEmpty()) {
        QSqlQuery qu(m_db);
        qu.prepare("UPDATE students SET cohort=?,department=?,class_name=?,name=?,"
                   "gender=?,boarding=?,photo_path=? WHERE id=?");
        QSqlQuery de(m_db);
        de.prepare("DELETE FROM student_extra WHERE student_id=?");
        for (const auto &s : toUpdate) {
            if (s.id <= 0) continue;
            const Student before = historyStudent(m_db, s.id);
            qu.addBindValue(nn(s.cohort));
            qu.addBindValue(nn(s.department));
            qu.addBindValue(nn(s.className));
            qu.addBindValue(nn(s.name));
            qu.addBindValue(nn(s.gender));
            qu.addBindValue(nn(s.boarding));
            qu.addBindValue(nn(s.photoPath));
            qu.addBindValue(s.id);
            if (!qu.exec()) {
                m_lastError = qu.lastError().text();
                m_db.rollback();
                return false;
            }
            de.addBindValue(s.id);
            if (!de.exec()) {
                m_lastError = de.lastError().text();
                m_db.rollback();
                return false;
            }
            QString extrasError;
            if (!insertExtras(m_db, s.id, s.extras, &extrasError)) {
                m_lastError = extrasError;
                m_db.rollback();
                return false;
            }
            RecordedStudentChange change;
            change.studentId = s.id;
            change.hasBefore = before.id > 0;
            change.before = before;
            change.hasAfter = true;
            change.after = s;
            change.after.id = s.id;
            historyChanges.append(change);
        }
    }

    const QString label = historyLabel.trimmed().isEmpty()
        ? QStringLiteral("导入人员：新增 %1 · 更新 %2").arg(toInsert.size()).arg(toUpdate.size())
        : historyLabel.trimmed();
    if (!appendPersonHistory(m_db, QStringLiteral("import"), label, historyChanges, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) {
        m_lastError = m_db.lastError().text();
        m_db.rollback();
        return false;
    }
    return true;
}

bool DbManager::insertOne(const Student &s)
{
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO students(cohort,department,class_name,name,gender,boarding,photo_path)"
              " VALUES(?,?,?,?,?,?,?)");
    q.addBindValue(nn(s.cohort));
    q.addBindValue(nn(s.department));
    q.addBindValue(nn(s.className));
    q.addBindValue(nn(s.name));
    q.addBindValue(nn(s.gender));
    q.addBindValue(nn(s.boarding));
    q.addBindValue(nn(s.photoPath));
    if (!q.exec()) { m_lastError = q.lastError().text(); m_db.rollback(); return false; }
    if (!insertExtras(m_db, q.lastInsertId().toInt(), s.extras, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    RecordedStudentChange change;
    change.studentId = q.lastInsertId().toInt();
    change.hasAfter = true;
    change.after = s;
    change.after.id = change.studentId;
    if (!appendPersonHistory(m_db, QStringLiteral("insert"),
                             QStringLiteral("新增人员：%1").arg(s.name),
                             {change}, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); m_db.rollback(); return false; }
    return true;
}

bool DbManager::updateOne(const Student &s)
{
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    const Student before = historyStudent(m_db, s.id);
    QSqlQuery q(m_db);
    q.prepare("UPDATE students SET cohort=?,department=?,class_name=?,name=?,"
              "gender=?,boarding=?,photo_path=? WHERE id=?");
    q.addBindValue(nn(s.cohort));
    q.addBindValue(nn(s.department));
    q.addBindValue(nn(s.className));
    q.addBindValue(nn(s.name));
    q.addBindValue(nn(s.gender));
    q.addBindValue(nn(s.boarding));
    q.addBindValue(nn(s.photoPath));
    q.addBindValue(s.id);
    if (!q.exec()) { m_lastError = q.lastError().text(); m_db.rollback(); return false; }
    // 额外字段: 先删后插, 保证与最新数据一致
    QSqlQuery de(m_db);
    de.prepare("DELETE FROM student_extra WHERE student_id=?");
    de.addBindValue(s.id);
    if (!de.exec()) { m_lastError = de.lastError().text(); m_db.rollback(); return false; }
    if (!insertExtras(m_db, s.id, s.extras, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    RecordedStudentChange change;
    change.studentId = s.id;
    change.hasBefore = before.id > 0;
    change.before = before;
    change.hasAfter = true;
    change.after = s;
    change.after.id = s.id;
    if (!appendPersonHistory(m_db, QStringLiteral("update"),
                             QStringLiteral("修改人员：%1").arg(change.after.name),
                             {change}, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); m_db.rollback(); return false; }
    return true;
}

bool DbManager::updatePhotoPaths(const QMap<int, QString> &photoPaths)
{
    return updatePhotoData(photoPaths, {});
}

bool DbManager::updatePhotoData(const QMap<int, QString> &photoPaths,
                                const QMap<int, QString> &boardingByStudentId)
{
    if (photoPaths.isEmpty()) return true;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE students SET photo_path=?, boarding=CASE WHEN boarding='' AND ?<>'' THEN ? ELSE boarding END WHERE id=?"));
    QVector<RecordedStudentChange> historyChanges;
    for (auto it = photoPaths.cbegin(); it != photoPaths.cend(); ++it) {
        RecordedStudentChange change;
        change.studentId = it.key();
        change.before = historyStudent(m_db, it.key());
        change.hasBefore = change.before.id > 0;
        const QString boarding = boardingByStudentId.value(it.key()).trimmed();
        query.addBindValue(it.value());
        query.addBindValue(boarding);
        query.addBindValue(boarding);
        query.addBindValue(it.key());
        if (!query.exec()) {
            m_lastError = query.lastError().text();
            m_db.rollback();
            return false;
        }
        change.after = historyStudent(m_db, it.key());
        change.hasAfter = change.after.id > 0;
        historyChanges.append(change);
    }
    if (!appendPersonHistory(m_db, QStringLiteral("photo"),
                             QStringLiteral("更新 %1 人的照片或住宿信息").arg(historyChanges.size()),
                             historyChanges, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) {
        m_lastError = m_db.lastError().text();
        m_db.rollback();
        return false;
    }
    return true;
}

bool DbManager::removeOne(int id)
{
    return removeMany({id}) == 1;
}

int DbManager::removeMany(const QVector<int> &ids)
{
    if (ids.isEmpty()) return 0;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QVector<RecordedStudentChange> changes;
    QSqlQuery de(m_db);
    de.prepare("DELETE FROM student_extra WHERE student_id=?");
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM students WHERE id=?");
    int removed = 0;
    for (int id : ids) {
        const Student before = historyStudent(m_db, id);
        if (before.id <= 0) continue;
        de.addBindValue(id);
        if (!de.exec()) { m_lastError = de.lastError().text(); m_db.rollback(); return 0; }
        q.addBindValue(id);
        if (!q.exec()) { m_lastError = q.lastError().text(); m_db.rollback(); return 0; }
        RecordedStudentChange change;
        change.studentId = id;
        change.hasBefore = true;
        change.before = before;
        changes.append(change);
        ++removed;
    }
    if (removed == 0) { m_db.rollback(); return 0; }
    if (!appendPersonHistory(m_db, QStringLiteral("delete"),
                             removed == 1
                                 ? QStringLiteral("删除人员：%1").arg(changes.first().before.name)
                                 : QStringLiteral("批量删除 %1 人").arg(removed),
                             changes, &m_lastError)) {
        m_db.rollback();
        return 0;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); m_db.rollback(); return 0; }
    return removed;
}

namespace {

QMap<int, Student> currentStudentState(QSqlDatabase &db)
{
    QMap<int, Student> state;
    QSqlQuery query(QStringLiteral("SELECT id FROM students ORDER BY id"), db);
    while (query.next()) {
        const Student student = historyStudent(db, query.value(0).toInt());
        state.insert(student.id, student);
    }
    return state;
}

QVector<qint64> historyPath(QSqlDatabase &db, qint64 operationId)
{
    QVector<qint64> path;
    QSet<qint64> visited;
    while (operationId > 0 && !visited.contains(operationId)) {
        visited.insert(operationId);
        path.prepend(operationId);
        QSqlQuery query(db);
        query.prepare(QStringLiteral("SELECT parent_id FROM person_history_ops WHERE id=?"));
        query.addBindValue(operationId);
        if (!query.exec() || !query.next()) return {};
        operationId = query.value(0).toLongLong();
    }
    return path;
}

void applyHistoryOperation(QSqlDatabase &db, qint64 operationId,
                           QMap<int, Student> *state)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT student_id,before_blob,after_blob FROM person_history_changes "
        "WHERE operation_id=? ORDER BY id"));
    query.addBindValue(operationId);
    if (!query.exec()) return;
    while (query.next()) {
        const int id = query.value(0).toInt();
        const QByteArray beforeBlob = query.value(1).toByteArray();
        const QByteArray afterBlob = query.value(2).toByteArray();
        if (beforeBlob.isEmpty()) {
            if (!afterBlob.isEmpty()) state->insert(id, studentFromHistoryBlob(afterBlob));
            continue;
        }
        if (afterBlob.isEmpty()) {
            state->remove(id);
            continue;
        }
        if (!state->contains(id)) continue;
        const Student before = studentFromHistoryBlob(beforeBlob);
        const Student after = studentFromHistoryBlob(afterBlob);
        Student current = state->value(id);
        if (before.cohort != after.cohort) current.cohort = after.cohort;
        if (before.department != after.department) current.department = after.department;
        if (before.className != after.className) current.className = after.className;
        if (before.name != after.name) current.name = after.name;
        if (before.gender != after.gender) current.gender = after.gender;
        if (before.boarding != after.boarding) current.boarding = after.boarding;
        if (before.photoPath != after.photoPath) current.photoPath = after.photoPath;
        if (before.extras != after.extras) current.extras = after.extras;
        state->insert(id, current);
    }
}

QMap<int, Student> stateAtHistoryPoint(QSqlDatabase &db, qint64 operationId)
{
    QMap<int, Student> state;
    const QVector<qint64> path = historyPath(db, operationId);
    for (qint64 id : path) applyHistoryOperation(db, id, &state);
    return state;
}

bool sameStudent(const Student &left, const Student &right)
{
    return left.id == right.id && left.cohort == right.cohort
           && left.department == right.department && left.className == right.className
           && left.name == right.name && left.gender == right.gender
           && left.boarding == right.boarding && left.photoPath == right.photoPath
           && left.extras == right.extras;
}

QVector<RecordedStudentChange> stateDifference(const QMap<int, Student> &before,
                                                const QMap<int, Student> &after)
{
    QVector<RecordedStudentChange> changes;
    QSet<int> ids;
    for (auto it = before.cbegin(); it != before.cend(); ++it) ids.insert(it.key());
    for (auto it = after.cbegin(); it != after.cend(); ++it) ids.insert(it.key());
    for (int id : ids) {
        if (before.contains(id) && after.contains(id) && sameStudent(before.value(id), after.value(id)))
            continue;
        RecordedStudentChange change;
        change.studentId = id;
        change.hasBefore = before.contains(id);
        if (change.hasBefore) change.before = before.value(id);
        change.hasAfter = after.contains(id);
        if (change.hasAfter) change.after = after.value(id);
        changes.append(change);
    }
    return changes;
}

bool replaceStudentState(QSqlDatabase &db, const QMap<int, Student> &state, QString *error)
{
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("DELETE FROM student_extra"))
        || !query.exec(QStringLiteral("DELETE FROM students"))) {
        if (error) *error = query.lastError().text();
        return false;
    }
    query.prepare(QStringLiteral(
        "INSERT INTO students(id,cohort,department,class_name,name,gender,boarding,photo_path) "
        "VALUES(?,?,?,?,?,?,?,?)"));
    for (const Student &student : state) {
        query.addBindValue(student.id);
        query.addBindValue(nn(student.cohort));
        query.addBindValue(nn(student.department));
        query.addBindValue(nn(student.className));
        query.addBindValue(nn(student.name));
        query.addBindValue(nn(student.gender));
        query.addBindValue(nn(student.boarding));
        query.addBindValue(nn(student.photoPath));
        if (!query.exec() || !insertExtras(db, student.id, student.extras, error)) {
            if (error && error->isEmpty()) *error = query.lastError().text();
            return false;
        }
    }
    return true;
}

bool deleteHistoryOperations(QSqlDatabase &db, QSet<qint64> deleteIds, QString *error)
{
    QMap<qint64, QString> actions;
    QSqlQuery all(db);
    all.exec(QStringLiteral("SELECT id,action FROM person_history_ops"));
    while (all.next()) actions.insert(all.value(0).toLongLong(), all.value(1).toString());
    for (auto it = deleteIds.begin(); it != deleteIds.end();) {
        if (!actions.contains(*it) || actions.value(*it) == QStringLiteral("baseline"))
            it = deleteIds.erase(it);
        else
            ++it;
    }
    if (deleteIds.isEmpty()) {
        if (error) *error = QStringLiteral("初始完整基线不能删除。");
        return false;
    }
    if (!db.transaction()) { if (error) *error = db.lastError().text(); return false; }
    QSqlQuery hide(db);
    hide.prepare(QStringLiteral("UPDATE person_history_ops SET hidden=1 WHERE id=?"));
    for (qint64 id : deleteIds) {
        hide.addBindValue(id);
        if (!hide.exec()) { if (error) *error = hide.lastError().text(); db.rollback(); return false; }
    }
    if (!db.commit()) { if (error) *error = db.lastError().text(); return false; }
    return true;
}

} // namespace

QVector<PersonHistoryPoint> DbManager::personHistory() const
{
    QVector<PersonHistoryPoint> result;
    QVector<PersonHistoryPoint> allPoints;
    QMap<qint64, bool> hidden;
    QMap<qint64, qint64> parents;
    const qint64 head = currentHistoryHead(const_cast<QSqlDatabase &>(m_db));
    QSqlQuery query(m_db);
    query.exec(QStringLiteral(
        "SELECT o.id,COALESCE(o.parent_id,0),o.branch_id,o.created_at,o.action,o.label,o.target_id,"
        "COUNT(c.id),COALESCE(o.hidden,0) FROM person_history_ops o "
        "LEFT JOIN person_history_changes c ON c.operation_id=o.id "
        "GROUP BY o.id ORDER BY o.id"));
    while (query.next()) {
        PersonHistoryPoint point;
        point.id = query.value(0).toLongLong();
        point.parentId = query.value(1).toLongLong();
        point.branchId = query.value(2).toString();
        point.createdAt = query.value(3).toString();
        point.action = query.value(4).toString();
        point.label = query.value(5).toString();
        point.targetId = query.value(6).toLongLong();
        point.changeCount = query.value(7).toInt();
        point.current = point.id == head;
        hidden.insert(point.id, query.value(8).toBool());
        parents.insert(point.id, point.parentId);
        allPoints.append(point);
    }
    for (PersonHistoryPoint point : std::as_const(allPoints)) {
        if (hidden.value(point.id)) continue;
        QSet<qint64> guard;
        while (point.parentId > 0 && hidden.value(point.parentId) && !guard.contains(point.parentId)) {
            guard.insert(point.parentId);
            point.parentId = parents.value(point.parentId);
        }
        result.prepend(point);
    }
    return result;
}

bool DbManager::restorePersonHistory(qint64 operationId)
{
    QSqlQuery visible(m_db);
    visible.prepare(QStringLiteral("SELECT hidden FROM person_history_ops WHERE id=?"));
    visible.addBindValue(operationId);
    if (!visible.exec() || !visible.next() || visible.value(0).toBool()) {
        m_lastError = QStringLiteral("选择的还原点已删除或不存在。");
        return false;
    }
    if (historyPath(m_db, operationId).isEmpty()) {
        m_lastError = QStringLiteral("选择的还原点不存在。");
        return false;
    }
    const QMap<int, Student> targetState = stateAtHistoryPoint(m_db, operationId);
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    if (!replaceStudentState(m_db, targetState, &m_lastError)
        || !appendPersonHistory(m_db, QStringLiteral("restore"),
                                QStringLiteral("从还原点 #%1 创建新支线").arg(operationId),
                                {}, &m_lastError, operationId,
                                QUuid::createUuid().toString(QUuid::WithoutBraces), operationId)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return false; }
    return true;
}

bool DbManager::revertPersonHistory(qint64 operationId)
{
    QSqlQuery visible(m_db);
    visible.prepare(QStringLiteral("SELECT hidden FROM person_history_ops WHERE id=?"));
    visible.addBindValue(operationId);
    if (!visible.exec() || !visible.next() || visible.value(0).toBool()) {
        m_lastError = QStringLiteral("选择的节点已删除或不存在。");
        return false;
    }
    const qint64 head = currentHistoryHead(m_db);
    const QVector<qint64> path = historyPath(m_db, head);
    if (!path.contains(operationId)) {
        m_lastError = QStringLiteral("只能撤回当前支线中的操作；可先还原到其他支线的时间点。");
        return false;
    }
    QMap<int, Student> replayed;
    for (qint64 id : path) if (id != operationId) applyHistoryOperation(m_db, id, &replayed);
    const QMap<int, Student> current = currentStudentState(m_db);
    const QVector<RecordedStudentChange> changes = stateDifference(current, replayed);
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    if (!replaceStudentState(m_db, replayed, &m_lastError)
        || !appendPersonHistory(m_db, QStringLiteral("revert"),
                                QStringLiteral("撤回操作 #%1 并合并后续时间线").arg(operationId),
                                changes, &m_lastError, -1, QString(), operationId)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return false; }
    return true;
}

bool DbManager::undoPersonHistory()
{
    const qint64 head = currentHistoryHead(m_db);
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT COALESCE(parent_id,0),action FROM person_history_ops WHERE id=?"));
    query.addBindValue(head);
    if (!query.exec() || !query.next()) {
        m_lastError = QStringLiteral("没有可撤回的人员操作。");
        return false;
    }
    const qint64 parentId = query.value(0).toLongLong();
    if (parentId <= 0 || query.value(1).toString() == QStringLiteral("baseline")) {
        m_lastError = QStringLiteral("已经到达最早的人员状态。");
        return false;
    }
    const QMap<int, Student> targetState = stateAtHistoryPoint(m_db, parentId);
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery updateHead(m_db);
    updateHead.prepare(QStringLiteral(
        "UPDATE person_history_meta SET value=? WHERE key='current_head'"));
    updateHead.addBindValue(QString::number(parentId));
    if (!replaceStudentState(m_db, targetState, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    if (!updateHead.exec()) {
        m_lastError = updateHead.lastError().text();
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return false; }
    m_redoHistory.append(head);
    return true;
}

bool DbManager::redoPersonHistory()
{
    if (m_redoHistory.isEmpty()) {
        m_lastError = QStringLiteral("没有可恢复的人员操作。");
        return false;
    }
    const qint64 targetId = m_redoHistory.last();
    const qint64 head = currentHistoryHead(m_db);
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT COALESCE(parent_id,0),COALESCE(hidden,0) FROM person_history_ops WHERE id=?"));
    query.addBindValue(targetId);
    if (!query.exec() || !query.next() || query.value(1).toBool()
        || query.value(0).toLongLong() != head) {
        m_redoHistory.clear();
        m_lastError = QStringLiteral("时间线已发生新变化，无法继续恢复。");
        return false;
    }
    const QMap<int, Student> targetState = stateAtHistoryPoint(m_db, targetId);
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery updateHead(m_db);
    updateHead.prepare(QStringLiteral(
        "UPDATE person_history_meta SET value=? WHERE key='current_head'"));
    updateHead.addBindValue(QString::number(targetId));
    if (!replaceStudentState(m_db, targetState, &m_lastError)) {
        m_db.rollback();
        return false;
    }
    if (!updateHead.exec()) {
        m_lastError = updateHead.lastError().text();
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) { m_lastError = m_db.lastError().text(); return false; }
    m_redoHistory.removeLast();
    return true;
}

bool DbManager::deletePersonHistoryNode(qint64 operationId)
{
    return deleteHistoryOperations(m_db, {operationId}, &m_lastError);
}

bool DbManager::deletePersonHistoryTo(qint64 operationId)
{
    QSqlQuery selected(m_db);
    selected.prepare(QStringLiteral("SELECT branch_id,action FROM person_history_ops WHERE id=? AND hidden=0"));
    selected.addBindValue(operationId);
    if (!selected.exec() || !selected.next()) { m_lastError = QStringLiteral("节点不存在。"); return false; }
    if (selected.value(1).toString() == QStringLiteral("baseline")) {
        m_lastError = QStringLiteral("初始完整基线不能删除。");
        return false;
    }
    const QString branch = selected.value(0).toString();
    QSet<qint64> ids;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT id FROM person_history_ops WHERE branch_id=? AND hidden=0"));
    query.addBindValue(branch);
    QVector<qint64> candidates;
    if (query.exec()) while (query.next()) candidates.append(query.value(0).toLongLong());
    for (const qint64 candidate : std::as_const(candidates)) {
        if (historyPath(m_db, candidate).contains(operationId)) ids.insert(candidate);
    }
    return deleteHistoryOperations(m_db, ids, &m_lastError);
}

bool DbManager::deletePersonHistorySubtree(qint64 operationId)
{
    QSqlQuery selected(m_db);
    selected.prepare(QStringLiteral(
        "SELECT action,hidden FROM person_history_ops WHERE id=?"));
    selected.addBindValue(operationId);
    if (!selected.exec() || !selected.next() || selected.value(1).toBool()) {
        m_lastError = QStringLiteral("节点不存在或已删除。");
        return false;
    }
    if (selected.value(0).toString() == QStringLiteral("baseline")) {
        m_lastError = QStringLiteral("初始完整基线不能删除。");
        return false;
    }

    QMultiMap<qint64, qint64> children;
    QSet<qint64> visibleIds;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
            "SELECT id,COALESCE(parent_id,0),hidden FROM person_history_ops"))) {
        m_lastError = query.lastError().text();
        return false;
    }
    while (query.next()) {
        const qint64 id = query.value(0).toLongLong();
        children.insert(query.value(1).toLongLong(), id);
        if (!query.value(2).toBool()) visibleIds.insert(id);
    }

    QSet<qint64> ids;
    QVector<qint64> pending = {operationId};
    QSet<qint64> visited;
    while (!pending.isEmpty()) {
        const qint64 id = pending.takeLast();
        if (visited.contains(id)) continue;
        visited.insert(id);
        if (visibleIds.contains(id)) ids.insert(id);
        const QList<qint64> descendants = children.values(id);
        for (qint64 child : descendants) pending.append(child);
    }
    return deleteHistoryOperations(m_db, ids, &m_lastError);
}

bool DbManager::deletePersonHistoryBranch(const QString &branchId)
{
    QSet<qint64> ids;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT id FROM person_history_ops WHERE branch_id=? AND action<>'baseline' AND hidden=0"));
    query.addBindValue(branchId);
    if (query.exec()) while (query.next()) ids.insert(query.value(0).toLongLong());
    return deleteHistoryOperations(m_db, ids, &m_lastError);
}

bool DbManager::createFullBackup(const QString &targetPath)
{
    QString escaped = QDir::fromNativeSeparators(QFileInfo(targetPath).absoluteFilePath());
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("VACUUM INTO '%1'").arg(escaped))) {
        m_lastError = query.lastError().text();
        return false;
    }
    return true;
}

QMap<QString, QString> DbManager::extrasOf(int studentId) const
{
    QMap<QString, QString> out;
    QSqlQuery q(m_db);
    q.prepare("SELECT field_name, field_value FROM student_extra WHERE student_id=?");
    q.addBindValue(studentId);
    if (q.exec()) {
        while (q.next())
            out.insert(q.value(0).toString(), q.value(1).toString());
    }
    return out;
}

QStringList DbManager::extraFields() const
{
    QStringList out;
    QSqlQuery q("SELECT DISTINCT field_name FROM student_extra WHERE field_value<>'' ORDER BY field_name", m_db);
    while (q.next()) out << q.value(0).toString();
    return out;
}

Student DbManager::get(int id) const
{
    Student s;
    QSqlQuery q(m_db);
    q.prepare("SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
              " FROM students WHERE id=?");
    q.addBindValue(id);
    if (q.exec() && q.next()) {
        s.id = q.value(0).toInt();
        s.cohort = q.value(1).toString();
        s.department = q.value(2).toString();
        s.className = q.value(3).toString();
        s.name = q.value(4).toString();
        s.gender = q.value(5).toString();
        s.boarding = q.value(6).toString();
        s.photoPath = q.value(7).toString();
    }
    return s;
}

QVector<Student> DbManager::getAll() const
{
    return query(QString());
}

QVector<Student> DbManager::query(const QString &keyword, const QString &cohort,
                                  const QString &department, const QString &gender,
                                  const QString &boarding, int maxResults) const
{
    QString sql = "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
                  " FROM students WHERE 1=1";
    QVariantList binds;
    if (!keyword.isEmpty()) {
        // 空格分隔的多词: 每个词都必须匹配 姓名/班级/专业部/额外字段 之一 (AND 组合)
        QStringList terms = splitTerms(keyword);
        for (const QString &t : terms) {
            sql += " AND (name LIKE ? OR class_name LIKE ? OR department LIKE ?"
                   " OR EXISTS (SELECT 1 FROM student_extra e WHERE e.student_id=students.id AND e.field_value LIKE ?))";
            QString k = "%" + t + "%";
            binds << k << k << k << k;
        }
    }
    if (!cohort.isEmpty()) { sql += " AND cohort=?"; binds << cohort; }
    if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
    if (gender == QStringLiteral("__EMPTY__")) { sql += " AND trim(gender)=''"; }
    else if (!gender.isEmpty()) { sql += " AND gender=?"; binds << gender; }
    if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
    sql += " ORDER BY department,class_name,name";
    if (maxResults > 0) sql += QStringLiteral(" LIMIT %1").arg(maxResults);
    QSqlQuery q(m_db);
    q.prepare(sql);
    for (const auto &v : binds) q.addBindValue(v);
    QVector<Student> out;
    if (!q.exec()) return out;
    while (q.next()) {
        Student s;
        s.id = q.value(0).toInt();
        s.cohort = q.value(1).toString();
        s.department = q.value(2).toString();
        s.className = q.value(3).toString();
        s.name = q.value(4).toString();
        s.gender = q.value(5).toString();
        s.boarding = q.value(6).toString();
        s.photoPath = q.value(7).toString();
        out.append(s);
    }
    return out;
}

QStringList DbManager::distinctCohorts() const
{
    QStringList out;
    QSqlQuery q("SELECT DISTINCT cohort FROM students WHERE cohort<>'' ORDER BY cohort", m_db);
    while (q.next()) out << q.value(0).toString();
    return out;
}

QStringList DbManager::distinctDepartments() const
{
    QStringList out;
    QSqlQuery q("SELECT DISTINCT department FROM students WHERE department<>'' ORDER BY department", m_db);
    while (q.next()) out << q.value(0).toString();
    return out;
}

QStringList DbManager::distinctClasses(const QString &department) const
{
    QStringList out;
    QSqlQuery q(m_db);
    QString sql = "SELECT DISTINCT class_name FROM students WHERE class_name<>''";
    QVariantList binds;
    if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
    sql += " ORDER BY class_name";
    q.prepare(sql);
    for (const auto &v : binds) q.addBindValue(v);
    if (q.exec()) while (q.next()) out << q.value(0).toString();
    return out;
}

QStringList DbManager::distinctNames(const QString &department, const QString &className,
                                     const QString &boarding) const
{
    QStringList out;
    QSqlQuery q(m_db);
    QString sql = "SELECT DISTINCT name FROM students WHERE name<>''";
    QVariantList binds;
    if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
    if (!className.isEmpty()) { sql += " AND class_name=?"; binds << className; }
    if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
    sql += " ORDER BY name";
    q.prepare(sql);
    for (const auto &v : binds) q.addBindValue(v);
    if (q.exec()) while (q.next()) out << q.value(0).toString();
    return out;
}

QVector<Student> DbManager::filterByDeptClassBoarding(const QString &department,
                                                      const QString &className,
                                                      const QString &boarding) const
{
    QString sql = "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
                  " FROM students WHERE 1=1";
    QVariantList binds;
    if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
    if (!className.isEmpty()) { sql += " AND class_name=?"; binds << className; }
    if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
    sql += " ORDER BY department,class_name,name";
    QSqlQuery q(m_db);
    q.prepare(sql);
    for (const auto &v : binds) q.addBindValue(v);
    QVector<Student> out;
    if (!q.exec()) return out;
    while (q.next()) {
        Student s;
        s.id = q.value(0).toInt();
        s.cohort = q.value(1).toString();
        s.department = q.value(2).toString();
        s.className = q.value(3).toString();
        s.name = q.value(4).toString();
        s.gender = q.value(5).toString();
        s.boarding = q.value(6).toString();
        s.photoPath = q.value(7).toString();
        out.append(s);
    }
    return out;
}

int DbManager::count() const
{
    QSqlQuery q("SELECT COUNT(*) FROM students", m_db);
    if (q.exec() && q.next()) return q.value(0).toInt();
    return 0;
}

QVector<Student> DbManager::filterByDeptClassBoardingKeyword(const QString &department,
                                                             const QString &className,
                                                             const QString &boarding,
                                                             const QString &keyword) const
{
    QString sql = "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
                  " FROM students WHERE 1=1";
    QVariantList binds;
    if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
    if (!className.isEmpty()) { sql += " AND class_name=?"; binds << className; }
    if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
    if (!keyword.isEmpty()) {
        sql += " AND (name LIKE ? OR class_name LIKE ? OR department LIKE ?)";
        QString k = "%" + keyword + "%";
        binds << k << k << k;
    }
    sql += " ORDER BY department,class_name,name";
    QSqlQuery q(m_db);
    q.prepare(sql);
    for (const auto &v : binds) q.addBindValue(v);
    QVector<Student> out;
    if (!q.exec()) return out;
    while (q.next()) {
        Student s;
        s.id = q.value(0).toInt();
        s.cohort = q.value(1).toString();
        s.department = q.value(2).toString();
        s.className = q.value(3).toString();
        s.name = q.value(4).toString();
        s.gender = q.value(5).toString();
        s.boarding = q.value(6).toString();
        s.photoPath = q.value(7).toString();
        out.append(s);
    }
    return out;
}

// 后台线程专用查询: 独立连接 + 空格多词组合 + 按匹配度排序(最符合在前)
QVector<Student> DbManager::queryBackground(const QString &dbPath,
                                            const QString &department,
                                            const QString &className,
                                            const QString &boarding,
                                            const QString &keyword,
                                            const QString &name)
{
    QVector<Student> out;
    // 连接名按线程唯一, 避免多个后台查询并发冲突
    const QString connName = QStringLiteral("bg_conn_%1")
        .arg(quintptr(QThread::currentThreadId()));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
        db.setDatabaseName(dbPath);
        if (!db.open()) return out;
        execSql(db, QStringLiteral("PRAGMA busy_timeout = 3000;"));

        QStringList terms = splitTerms(keyword);
        QString sql = "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
                      " FROM students WHERE 1=1";
        QVariantList binds;
        if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
        if (!className.isEmpty()) { sql += " AND class_name=?"; binds << className; }
        if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
        // 空格分隔多词: 每词都必须命中 姓名/班级/专业部/额外字段 之一 (如 "计 张" = 班级含"计" 且 姓名含"张")
        for (const QString &t : terms) {
            sql += " AND (name LIKE ? OR class_name LIKE ? OR department LIKE ?"
                   " OR EXISTS (SELECT 1 FROM student_extra e WHERE e.student_id=students.id AND e.field_value LIKE ?))";
            QString k = "%" + t + "%";
            binds << k << k << k << k;
        }
        // 姓名下拉精确筛选
        if (!name.isEmpty()) { sql += " AND name=?"; binds << name; }
        // 结果上限: 单字符(如"2")可能命中数万条, 限制返回量避免卡顿
        sql += " LIMIT 5000";

        QSqlQuery q(db);
        q.prepare(sql);
        for (const auto &v : binds) q.addBindValue(v);
        if (q.exec()) {
            while (q.next()) {
                Student s;
                s.id = q.value(0).toInt();
                s.cohort = q.value(1).toString();
                s.department = q.value(2).toString();
                s.className = q.value(3).toString();
                s.name = q.value(4).toString();
                s.gender = q.value(5).toString();
                s.boarding = q.value(6).toString();
                s.photoPath = q.value(7).toString();
                out.append(s);
            }
        }

        // 按"最符合"排序: 姓名命中3分/班级2分/专业部1分/额外字段1分, 多词累计, 稳定降序
        if (out.size() > 1 && !terms.isEmpty()) {
            // 批量加载这些学生的额外字段值, 避免逐条查询;
            // 结果过多(如输入单个数字"1"命中数千人)时跳过, 防止超大 IN 列表导致查询卡死
            QMap<int, QStringList> extraVals;
            if (out.size() <= 2000) {
                QStringList ids;
                for (const Student &s : out) ids << QString::number(s.id);
                QSqlQuery q2(db);
                q2.prepare("SELECT student_id, field_value FROM student_extra WHERE student_id IN ("
                           + ids.join(QStringLiteral(",")) + ")");
                if (q2.exec()) {
                    while (q2.next())
                        extraVals[q2.value(0).toInt()].append(q2.value(1).toString());
                }
            }
            QVector<int> scores(out.size(), 0);
            for (int i = 0; i < out.size(); ++i) {
                const Student &s = out[i];
                for (const QString &t : terms) {
                    if (s.name.contains(t)) scores[i] += 3;
                    if (s.className.contains(t)) scores[i] += 2;
                    if (s.department.contains(t)) scores[i] += 1;
                    for (const QString &v : extraVals.value(s.id))
                        if (v.contains(t)) scores[i] += 1;
                }
            }
            QVector<int> idx(out.size());
            std::iota(idx.begin(), idx.end(), 0);
            std::stable_sort(idx.begin(), idx.end(),
                             [&](int a, int b){ return scores[a] > scores[b]; });
            QVector<Student> sorted;
            sorted.reserve(out.size());
            for (int i : idx) sorted.append(out[i]);
            out = sorted;
        }

        db.close();
    }
    QSqlDatabase::removeDatabase(connName);
    return out;
}

// 后台线程专用 distinct 班级查询(独立连接), 胸卡筛选下拉级联用
QStringList DbManager::distinctClassesBackground(const QString &dbPath, const QString &department)
{
    QStringList out;
    const QString connName = QStringLiteral("bg_conn_%1")
        .arg(quintptr(QThread::currentThreadId()));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
        db.setDatabaseName(dbPath);
        if (!db.open()) return out;
        execSql(db, QStringLiteral("PRAGMA busy_timeout = 3000;"));
        QSqlQuery q(db);
        QString sql = "SELECT DISTINCT class_name FROM students WHERE class_name<>''";
        QVariantList binds;
        if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
        sql += " ORDER BY class_name";
        q.prepare(sql);
        for (const auto &v : binds) q.addBindValue(v);
        if (q.exec()) while (q.next()) out << q.value(0).toString();
        db.close();
    }
    QSqlDatabase::removeDatabase(connName);
    return out;
}

// 后台线程专用 distinct 姓名查询(独立连接), 胸卡筛选下拉级联用
QStringList DbManager::distinctNamesBackground(const QString &dbPath,
                                               const QString &department,
                                               const QString &className,
                                               const QString &boarding)
{
    QStringList out;
    const QString connName = QStringLiteral("bg_conn_%1")
        .arg(quintptr(QThread::currentThreadId()));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
        db.setDatabaseName(dbPath);
        if (!db.open()) return out;
        execSql(db, QStringLiteral("PRAGMA busy_timeout = 3000;"));
        QSqlQuery q(db);
        QString sql = "SELECT DISTINCT name FROM students WHERE name<>''";
        QVariantList binds;
        if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
        if (!className.isEmpty()) { sql += " AND class_name=?"; binds << className; }
        if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
        sql += " ORDER BY name";
        q.prepare(sql);
        for (const auto &v : binds) q.addBindValue(v);
        if (q.exec()) while (q.next()) out << q.value(0).toString();
        db.close();
    }
    QSqlDatabase::removeDatabase(connName);
    return out;
}

// 后台线程专用过滤查询(人员管理页): 独立连接 + 多词 + 届数/部门/性别/住宿筛选
QVector<Student> DbManager::queryBackgroundFiltered(const QString &dbPath,
                                                    const QString &keyword,
                                                    const QString &cohort,
                                                    const QString &department,
                                                    const QString &gender,
                                                    const QString &boarding)
{
    QVector<Student> out;
    const QString connName = QStringLiteral("bg_conn_%1")
        .arg(quintptr(QThread::currentThreadId()));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
        db.setDatabaseName(dbPath);
        if (!db.open()) return out;
        execSql(db, QStringLiteral("PRAGMA busy_timeout = 3000;"));

        QStringList terms = splitTerms(keyword);
        QString sql = "SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
                      " FROM students WHERE 1=1";
        QVariantList binds;
        for (const QString &t : terms) {
            sql += " AND (name LIKE ? OR class_name LIKE ? OR department LIKE ?"
                   " OR EXISTS (SELECT 1 FROM student_extra e WHERE e.student_id=students.id AND e.field_value LIKE ?))";
            QString k = "%" + t + "%";
            binds << k << k << k << k;
        }
        if (!cohort.isEmpty()) { sql += " AND cohort=?"; binds << cohort; }
        if (!department.isEmpty()) { sql += " AND department=?"; binds << department; }
        if (gender == QStringLiteral("__EMPTY__")) { sql += " AND trim(gender)=''"; }
    else if (!gender.isEmpty()) { sql += " AND gender=?"; binds << gender; }
        if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
        sql += " ORDER BY department,class_name,name LIMIT 3000";

        QSqlQuery q(db);
        q.prepare(sql);
        for (const auto &v : binds) q.addBindValue(v);
        if (q.exec()) {
            while (q.next()) {
                Student s;
                s.id = q.value(0).toInt();
                s.cohort = q.value(1).toString();
                s.department = q.value(2).toString();
                s.className = q.value(3).toString();
                s.name = q.value(4).toString();
                s.gender = q.value(5).toString();
                s.boarding = q.value(6).toString();
                s.photoPath = q.value(7).toString();
                out.append(s);
            }
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(connName);
    return out;
}

// ========== 打印任务表 (print_tasks) ==========

TaskProto::PrintTask DbManager::printTaskFromQuery(QSqlQuery &q)
{
    TaskProto::PrintTask t;
    t.taskKey = q.value(0).toString();
    t.name = q.value(1).toString();
    t.className = q.value(2).toString();
    t.department = q.value(3).toString();
    t.gender = q.value(4).toString();
    t.boarding = q.value(5).toString();
    QString acc = q.value(6).toString();
    if (!acc.isEmpty())
        t.accessories = acc.split(',', Qt::SkipEmptyParts);
    t.status = q.value(7).toString();
    t.source = q.value(8).toString();
    t.slaveId = q.value(9).toString();
    t.submittedAt = q.value(10).toString();
    t.finishedAt = q.value(11).toString();
    t.paid = q.value(12).toInt() != 0;
    t.remark = q.value(13).toString();
    t.reason = q.value(14).toString();
    t.proofPath = q.value(15).toString();
    t.amountCents = q.value(16).toInt();
    t.studentId = q.value(17).toInt();
    t.pickedUp = q.value(18).toInt() != 0;
    t.pickedUpAt = q.value(19).toString();
    return t;
}

static const char *kTaskColumns =
    "task_key,name,class_name,department,gender,boarding,accessories,"
    "status,source,slave_id,submitted_at,finished_at,paid,remark,reason,proof_path,amount_cents,student_id,"
    "picked_up,picked_up_at";

bool DbManager::upsertPrintTask(const TaskProto::PrintTask &t)
{
    if (t.taskKey.isEmpty()) { m_lastError = QStringLiteral("task_key 为空"); return false; }
    QString acc = t.accessories.join(QStringLiteral(","));
    // 同一记录确认付款时推进状态，其余重发保留已有状态、完成时间和取走状态。
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO print_tasks(%1) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
        " ON CONFLICT(task_key) DO UPDATE SET"
        " status=CASE WHEN print_tasks.paid=0 AND print_tasks.status='待付款' AND excluded.paid=1"
        " THEN excluded.status ELSE print_tasks.status END,"
        " name=excluded.name, class_name=excluded.class_name,"
        " department=excluded.department, gender=excluded.gender,"
        " boarding=excluded.boarding, accessories=excluded.accessories,"
        " paid=excluded.paid, remark=excluded.remark, reason=excluded.reason,"
        " proof_path=excluded.proof_path, amount_cents=excluded.amount_cents,"
        " student_id=excluded.student_id,"
        " source=excluded.source, slave_id=excluded.slave_id,"
        " submitted_at=excluded.submitted_at").arg(kTaskColumns));
    q.addBindValue(t.taskKey);
    q.addBindValue(nn(t.name));
    q.addBindValue(nn(t.className));
    q.addBindValue(nn(t.department));
    q.addBindValue(nn(t.gender));
    q.addBindValue(nn(t.boarding));
    q.addBindValue(nn(acc)); // 不勾配件时 join() 返回 null QString, 必须包 nn() 否则绑成 SQL NULL 违反 NOT NULL
    q.addBindValue(nn(t.status).isEmpty() ? QStringLiteral("待打印") : nn(t.status));
    q.addBindValue(nn(t.source));
    q.addBindValue(nn(t.slaveId));
    q.addBindValue(nn(t.submittedAt));
    q.addBindValue(nn(t.finishedAt));
    q.addBindValue(t.paid ? 1 : 0);
    q.addBindValue(nn(t.remark));
    q.addBindValue(nn(t.reason));
    q.addBindValue(nn(t.proofPath));
    q.addBindValue(qMax(0, t.amountCents));
    q.addBindValue(qMax(0, t.studentId));
    q.addBindValue(t.pickedUp ? 1 : 0);
    q.addBindValue(nn(t.pickedUpAt));
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return true;
}

bool DbManager::updatePrintTaskStatus(const QString &taskKey, const QString &status,
                                      const QString &finishedAt)
{
    QSqlQuery q(m_db);
    q.prepare("UPDATE print_tasks SET status=?, finished_at=? WHERE task_key=?");
    q.addBindValue(status);
    q.addBindValue(nn(finishedAt));
    q.addBindValue(taskKey);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return q.numRowsAffected() > 0;
}

bool DbManager::updatePrintTaskPickup(const QString &taskKey, bool pickedUp,
                                      const QString &pickedUpAt)
{
    QSqlQuery q(m_db);
    q.prepare("UPDATE print_tasks SET picked_up=?, picked_up_at=? WHERE task_key=?");
    q.addBindValue(pickedUp ? 1 : 0);
    q.addBindValue(pickedUp ? nn(pickedUpAt) : QStringLiteral(""));
    q.addBindValue(taskKey);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return q.numRowsAffected() > 0;
}

QVector<TaskProto::PrintTask> DbManager::printTasks(const QString &status,
                                                    const QString &boarding,
                                                    const QString &keyword) const
{
    QVector<TaskProto::PrintTask> out;
    QString sql = QStringLiteral("SELECT %1 FROM print_tasks WHERE 1=1").arg(kTaskColumns);
    QVariantList binds;
    if (!status.isEmpty()) { sql += " AND status=?"; binds << status; }
    if (!boarding.isEmpty()) { sql += " AND boarding=?"; binds << boarding; }
    if (!keyword.isEmpty()) {
        sql += " AND (name LIKE ? OR class_name LIKE ? OR source LIKE ?)";
        QString k = "%" + keyword + "%";
        binds << k << k << k;
    }
    sql += " ORDER BY submitted_at DESC, rowid DESC";
    QSqlQuery q(m_db);
    q.prepare(sql);
    for (const auto &v : binds) q.addBindValue(v);
    if (!q.exec()) return out;
    while (q.next())
        out.append(printTaskFromQuery(q));
    return out;
}

TaskProto::PrintTask DbManager::printTask(const QString &taskKey) const
{
    TaskProto::PrintTask t;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT %1 FROM print_tasks WHERE task_key=?").arg(kTaskColumns));
    q.addBindValue(taskKey);
    if (q.exec() && q.next())
        t = printTaskFromQuery(q);
    return t;
}

bool DbManager::deletePrintTask(const QString &taskKey)
{
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM print_tasks WHERE task_key=?");
    q.addBindValue(taskKey);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return q.numRowsAffected() > 0;
}

QVector<Student> DbManager::findStudentsByName(const QString &name) const
{
    QVector<Student> out;
    QSqlQuery q(m_db);
    q.prepare("SELECT id,cohort,department,class_name,name,gender,boarding,photo_path"
              " FROM students WHERE name=? ORDER BY department,class_name");
    q.addBindValue(name);
    if (!q.exec()) return out;
    while (q.next()) {
        Student s;
        s.id = q.value(0).toInt();
        s.cohort = q.value(1).toString();
        s.department = q.value(2).toString();
        s.className = q.value(3).toString();
        s.name = q.value(4).toString();
        s.gender = q.value(5).toString();
        s.boarding = q.value(6).toString();
        s.photoPath = q.value(7).toString();
        out.append(s);
    }
    return out;
}
