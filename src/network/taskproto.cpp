#include "taskproto.h"

#include <QJsonDocument>
#include <QUuid>
#include <QDateTime>

namespace TaskProto {

QString typeId(Type t)
{
    switch (t) {
    case Type::Hello:          return QStringLiteral("hello");
    case Type::Welcome:        return QStringLiteral("welcome");
    case Type::AuthPending:    return QStringLiteral("auth_pending");
    case Type::AuthConfirm:    return QStringLiteral("auth_confirm");
    case Type::AuthRejected:   return QStringLiteral("auth_rejected");
    case Type::SyncRequest:    return QStringLiteral("sync_request");
    case Type::SyncStatus:     return QStringLiteral("sync_status");
    case Type::GetClasses:     return QStringLiteral("get_classes");
    case Type::ClassesReply:   return QStringLiteral("classes_reply");
    case Type::GetDepartments: return QStringLiteral("get_departments");
    case Type::DepartmentsReply: return QStringLiteral("departments_reply");
    case Type::SearchStudents: return QStringLiteral("search_students");
    case Type::StudentsReply:  return QStringLiteral("students_reply");
    case Type::FaceMatch:      return QStringLiteral("face_match");
    case Type::FaceMatchReply: return QStringLiteral("face_match_reply");
    case Type::SubmitTask:     return QStringLiteral("submit_task");
    case Type::AckTask:        return QStringLiteral("ack_task");
    case Type::TaskStatus:     return QStringLiteral("task_status");
    case Type::PaymentConfig:  return QStringLiteral("payment_config");
    case Type::Ping:           return QStringLiteral("ping");
    case Type::Pong:           return QStringLiteral("pong");
    default:                   return QString();
    }
}

Type typeFromId(const QString &s)
{
    if (s == QStringLiteral("hello"))          return Type::Hello;
    if (s == QStringLiteral("welcome"))        return Type::Welcome;
    if (s == QStringLiteral("auth_pending"))   return Type::AuthPending;
    if (s == QStringLiteral("auth_confirm"))   return Type::AuthConfirm;
    if (s == QStringLiteral("auth_rejected"))  return Type::AuthRejected;
    if (s == QStringLiteral("sync_request"))   return Type::SyncRequest;
    if (s == QStringLiteral("sync_status"))    return Type::SyncStatus;
    if (s == QStringLiteral("get_classes"))    return Type::GetClasses;
    if (s == QStringLiteral("classes_reply"))  return Type::ClassesReply;
    if (s == QStringLiteral("get_departments")) return Type::GetDepartments;
    if (s == QStringLiteral("departments_reply")) return Type::DepartmentsReply;
    if (s == QStringLiteral("search_students"))return Type::SearchStudents;
    if (s == QStringLiteral("students_reply")) return Type::StudentsReply;
    if (s == QStringLiteral("face_match"))      return Type::FaceMatch;
    if (s == QStringLiteral("face_match_reply")) return Type::FaceMatchReply;
    if (s == QStringLiteral("submit_task"))    return Type::SubmitTask;
    if (s == QStringLiteral("ack_task"))       return Type::AckTask;
    if (s == QStringLiteral("task_status"))    return Type::TaskStatus;
    if (s == QStringLiteral("payment_config")) return Type::PaymentConfig;
    if (s == QStringLiteral("ping"))           return Type::Ping;
    if (s == QStringLiteral("pong"))           return Type::Pong;
    return Type::Unknown;
}

QByteArray encode(const QJsonObject &obj)
{
    if (obj.isEmpty()) return QByteArray();
    QByteArray ba = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    ba.append('\n');
    return ba;
}

QJsonObject decode(const QByteArray &line)
{
    QByteArray ba = line;
    while (!ba.isEmpty() && (ba.endsWith('\n') || ba.endsWith('\r')))
        ba.chop(1);
    if (ba.isEmpty()) return QJsonObject();
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(ba, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return QJsonObject();
    return doc.object();
}

Type messageType(const QJsonObject &obj)
{
    return typeFromId(obj.value(QStringLiteral("type")).toString());
}

QJsonObject taskToJson(const PrintTask &t)
{
    QJsonObject o;
    o.insert(QStringLiteral("task_key"), t.taskKey);
    o.insert(QStringLiteral("student_id"), t.studentId);
    o.insert(QStringLiteral("name"), t.name);
    o.insert(QStringLiteral("class_name"), t.className);
    o.insert(QStringLiteral("department"), t.department);
    o.insert(QStringLiteral("gender"), t.gender);
    o.insert(QStringLiteral("boarding"), t.boarding);
    QJsonArray acc;
    for (const QString &a : t.accessories) acc.append(a);
    o.insert(QStringLiteral("accessories"), acc);
    o.insert(QStringLiteral("paid"), t.paid);
    o.insert(QStringLiteral("remark"), t.remark);
    o.insert(QStringLiteral("reason"), t.reason);
    if (!t.proofImageData.isEmpty())
        o.insert(QStringLiteral("proof_image"),
                 QString::fromLatin1(t.proofImageData.toBase64()));
    o.insert(QStringLiteral("amount_cents"), t.amountCents);
    o.insert(QStringLiteral("status"), t.status);
    o.insert(QStringLiteral("source"), t.source);
    o.insert(QStringLiteral("slave_id"), t.slaveId);
    o.insert(QStringLiteral("submitted_at"), t.submittedAt);
    o.insert(QStringLiteral("finished_at"), t.finishedAt);
    o.insert(QStringLiteral("picked_up"), t.pickedUp);
    o.insert(QStringLiteral("picked_up_at"), t.pickedUpAt);
    return o;
}

PrintTask taskFromJson(const QJsonObject &o)
{
    PrintTask t;
    t.taskKey = o.value(QStringLiteral("task_key")).toString();
    t.studentId = o.value(QStringLiteral("student_id")).toInt();
    t.name = o.value(QStringLiteral("name")).toString();
    t.className = o.value(QStringLiteral("class_name")).toString();
    t.department = o.value(QStringLiteral("department")).toString();
    t.gender = o.value(QStringLiteral("gender")).toString();
    t.boarding = o.value(QStringLiteral("boarding")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("accessories")).toArray())
        t.accessories.append(v.toString());
    t.paid = o.value(QStringLiteral("paid")).toBool(false);
    t.remark = o.value(QStringLiteral("remark")).toString();
    t.reason = o.value(QStringLiteral("reason")).toString();
    t.proofImageData = QByteArray::fromBase64(
        o.value(QStringLiteral("proof_image")).toString().toLatin1());
    t.amountCents = o.value(QStringLiteral("amount_cents")).toInt();
    t.status = o.value(QStringLiteral("status")).toString();
    t.source = o.value(QStringLiteral("source")).toString();
    t.slaveId = o.value(QStringLiteral("slave_id")).toString();
    t.submittedAt = o.value(QStringLiteral("submitted_at")).toString();
    t.finishedAt = o.value(QStringLiteral("finished_at")).toString();
    t.pickedUp = o.value(QStringLiteral("picked_up")).toBool(false);
    t.pickedUpAt = o.value(QStringLiteral("picked_up_at")).toString();
    return t;
}

QJsonObject makeHello(const QString &slaveId, const QString &slaveName, int proto)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::Hello));
    o.insert(QStringLiteral("proto"), proto);
    o.insert(QStringLiteral("slave_id"), slaveId);
    o.insert(QStringLiteral("slave_name"), slaveName);
    return o;
}

QJsonObject makeWelcome(int proto, const QString &serverTime)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::Welcome));
    o.insert(QStringLiteral("proto"), proto);
    o.insert(QStringLiteral("server_time"), serverTime);
    return o;
}

QJsonObject makeAuthPending(const QString &code, const QString &masterName)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::AuthPending));
    o.insert(QStringLiteral("code"), code);
    o.insert(QStringLiteral("master_name"), masterName);
    return o;
}

QJsonObject makeAuthConfirm(const QString &code)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::AuthConfirm));
    o.insert(QStringLiteral("code"), code);
    return o;
}

QJsonObject makeAuthRejected(const QString &reason)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::AuthRejected));
    o.insert(QStringLiteral("reason"), reason);
    return o;
}

QJsonObject makeSyncRequest(const QVector<QPair<QString, QString>> &tasks)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::SyncRequest));
    QJsonArray arr;
    for (const auto &p : tasks) {
        QJsonObject t;
        t.insert(QStringLiteral("task_key"), p.first);
        t.insert(QStringLiteral("status"), p.second);
        arr.append(t);
    }
    o.insert(QStringLiteral("tasks"), arr);
    return o;
}

QJsonObject makeSyncStatus(const QJsonArray &updates)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::SyncStatus));
    o.insert(QStringLiteral("updates"), updates);
    return o;
}

QJsonObject makeGetClasses(int reqId, const QString &department)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::GetClasses));
    o.insert(QStringLiteral("id"), reqId);
    if (!department.isEmpty())
        o.insert(QStringLiteral("department"), department);
    return o;
}

QJsonObject makeClassesReply(int reqId, const QStringList &classes,
                             const QJsonObject &classDepartments)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::ClassesReply));
    o.insert(QStringLiteral("id"), reqId);
    QJsonArray arr;
    for (const QString &c : classes) arr.append(c);
    o.insert(QStringLiteral("classes"), arr);
    if (!classDepartments.isEmpty())
        o.insert(QStringLiteral("class_departments"), classDepartments);
    return o;
}

QJsonObject makeGetDepartments(int reqId)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::GetDepartments));
    o.insert(QStringLiteral("id"), reqId);
    return o;
}

QJsonObject makeDepartmentsReply(int reqId, const QStringList &departments)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::DepartmentsReply));
    o.insert(QStringLiteral("id"), reqId);
    QJsonArray arr;
    for (const QString &d : departments) arr.append(d);
    o.insert(QStringLiteral("departments"), arr);
    return o;
}

QJsonObject makeSearchStudents(int reqId, const QString &keyword,
                               const QString &className, int limit,
                               const QString &department)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::SearchStudents));
    o.insert(QStringLiteral("id"), reqId);
    o.insert(QStringLiteral("keyword"), keyword);
    o.insert(QStringLiteral("class"), className);
    o.insert(QStringLiteral("department"), department);
    o.insert(QStringLiteral("limit"), limit);
    return o;
}

QJsonObject makeStudentsReply(int reqId, const QJsonArray &students)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::StudentsReply));
    o.insert(QStringLiteral("id"), reqId);
    o.insert(QStringLiteral("students"), students);
    return o;
}

QJsonObject makeSubmitTask(const PrintTask &t)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::SubmitTask));
    o.insert(QStringLiteral("task"), taskToJson(t));
    return o;
}

QJsonObject makeAckTask(const QString &taskKey, bool ok,
                        const QString &status, const QString &error)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::AckTask));
    o.insert(QStringLiteral("task_key"), taskKey);
    o.insert(QStringLiteral("ok"), ok);
    o.insert(QStringLiteral("status"), status);
    o.insert(QStringLiteral("error"), error);
    return o;
}

QJsonObject makeTaskStatus(const QString &taskKey, const QString &status,
                           const QString &finishedAt,
                           bool pickedUp,
                           const QString &pickedUpAt)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::TaskStatus));
    o.insert(QStringLiteral("task_key"), taskKey);
    o.insert(QStringLiteral("status"), status);
    o.insert(QStringLiteral("finished_at"), finishedAt);
    o.insert(QStringLiteral("picked_up"), pickedUp);
    o.insert(QStringLiteral("picked_up_at"), pickedUpAt);
    return o;
}

QJsonObject makePaymentConfig(int cardCents, int shellCents,
                              int ropeCents, int photoCents,
                              const QString &deletePassword)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::PaymentConfig));
    o.insert(QStringLiteral("card_cents"), cardCents);
    o.insert(QStringLiteral("shell_cents"), shellCents);
    o.insert(QStringLiteral("rope_cents"), ropeCents);
    o.insert(QStringLiteral("photo_cents"), photoCents);
    o.insert(QStringLiteral("delete_password"), deletePassword);
    return o;
}

QJsonObject makePing(qint64 t)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::Ping));
    o.insert(QStringLiteral("t"), t);
    return o;
}

QJsonObject makePong(qint64 t)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), typeId(Type::Pong));
    o.insert(QStringLiteral("t"), t);
    return o;
}

// 便捷: 新任务默认 task_key / 提交时间 (供从机登记侧使用)
QString newTaskKey()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString nowString()
{
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

} // namespace TaskProto
