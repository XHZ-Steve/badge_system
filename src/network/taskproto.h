#ifndef TASKPROTO_H
#define TASKPROTO_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QPair>
#include <QJsonObject>
#include <QJsonArray>
#include <QByteArray>

// 局域网主从机协议层: 报文构造/解析 + 打印任务数据结构 (纯 JSON, 不依赖网络模块)
namespace TaskProto {

constexpr int PROTO_VERSION = 1;
constexpr int MAX_FRAME_BYTES = 1024 * 1024; // 单行报文上限, 超长视为恶意/异常断开
constexpr int MAX_FACE_JPEG_BYTES = 256 * 1024;

// 报文类型
enum class Type {
    Hello,          // 从机→主机: 注册身份
    Welcome,        // 主机→从机: 注册成功
    AuthPending,    // 主机→从机: 需要双端核对识别码
    AuthConfirm,    // 从机→主机: 登记端已确认识别码
    AuthRejected,   // 主机→从机: 管理端拒绝连接或超时
    SyncRequest,    // 从机→主机: 上线后同步本地任务状态
    SyncStatus,     // 主机→从机: 回复各任务在主机侧的状态
    GetClasses,     // 从机→主机: 请求班级列表
    ClassesReply,   // 主机→从机
    GetDepartments, // 从机→主机: 请求专业部列表
    DepartmentsReply, // 主机→从机
    SearchStudents, // 从机→主机: 搜索学生(姓名关键字)
    StudentsReply,  // 主机→从机
    FaceMatch,
    FaceMatchReply,
    SubmitTask,     // 从机→主机: 提交打印任务
    AckTask,        // 主机→从机: 任务接收确认
    TaskStatus,     // 主机→从机: 推送任务状态(已完成等)
    PaymentConfig,  // 管理端→登记端: 同步收费标准
    Ping,           // 主机→从机: 保活
    Pong,           // 从机→主机
    Unknown
};

// 一条打印/登记任务 (主机 print_tasks 与从机本地记录同构)
struct PrintTask {
    QString taskKey;      // QUuid(去花括号), 跨库幂等唯一键
    int studentId = 0;    // 主机人员库 students.id (从机下拉选中已有学生时带上; 0=未知, 主机按姓名/班级匹配)
    QString name;         // 姓名
    QString className;    // 班级
    QString department;   // 专业部
    QString gender;       // 性别
    QString boarding;     // 走读/住宿
    QStringList accessories; // "卡片"/"卡壳"/"挂绳" 子集
    bool paid = false;        // 是否已确认付款
    QString remark;           // 登记备注
    QString reason;           // 补办/变更原因（可选）
    QString proofPath;        // 本机保存的证明图片路径
    QByteArray proofImageData; // 局域网传输用压缩图片，数据库不直接保存
    int amountCents = 0;      // 本次应收金额，单位分
    QString status;       // 主机: 待打印/已完成; 从机: 已提交/待打印/已完成
    QString source;       // 来源从机显示名(主机侧展示)
    QString slaveId;      // 提交该任务的从机标识
    QString submittedAt;  // "yyyy-MM-dd HH:mm:ss"
    QString finishedAt;   // 完成时间
    bool pickedUp = false; // 胸卡是否已被取走 (仅已完成任务使用)
    QString pickedUpAt;    // 取走时间 "yyyy-MM-dd HH:mm:ss"
};

QString typeId(Type t);
Type typeFromId(const QString &s);

// 编码为一行 (compact JSON + '\n', UTF-8); 解析失败返回空对象
QByteArray encode(const QJsonObject &obj);
QJsonObject decode(const QByteArray &line);
Type messageType(const QJsonObject &obj);

QJsonObject taskToJson(const PrintTask &t);
PrintTask taskFromJson(const QJsonObject &o);

// ---- 报文构造器 ----
QJsonObject makeHello(const QString &slaveId, const QString &slaveName, int proto);
QJsonObject makeWelcome(int proto, const QString &serverTime);
QJsonObject makeAuthPending(const QString &code, const QString &masterName);
QJsonObject makeAuthConfirm(const QString &code);
QJsonObject makeAuthRejected(const QString &reason);
// tasks: {task_key, 本地状态} 列表 (从机本地全部记录)
QJsonObject makeSyncRequest(const QVector<QPair<QString, QString>> &tasks);
// updates: [{task_key,status,finished_at}]
QJsonObject makeSyncStatus(const QJsonArray &updates);
QJsonObject makeGetClasses(int reqId, const QString &department = QString());
QJsonObject makeClassesReply(int reqId, const QStringList &classes,
                             const QJsonObject &classDepartments = QJsonObject());
QJsonObject makeGetDepartments(int reqId);
QJsonObject makeDepartmentsReply(int reqId, const QStringList &departments);
QJsonObject makeSearchStudents(int reqId, const QString &keyword,
                               const QString &className, int limit,
                               const QString &department = QString());
QJsonObject makeStudentsReply(int reqId, const QJsonArray &students);
QJsonObject makeSubmitTask(const PrintTask &t);
QJsonObject makeAckTask(const QString &taskKey, bool ok,
                        const QString &status, const QString &error = QString());
QJsonObject makeTaskStatus(const QString &taskKey, const QString &status,
                           const QString &finishedAt,
                           bool pickedUp = false,
                           const QString &pickedUpAt = QString());
QJsonObject makePaymentConfig(int cardCents, int shellCents,
                              int ropeCents, int photoCents,
                              const QString &deletePassword = QString());
QJsonObject makePing(qint64 t);
QJsonObject makePong(qint64 t);

// 便捷: 新任务默认 task_key (QUuid 去花括号) / 当前时间 "yyyy-MM-dd HH:mm:ss"
QString newTaskKey();
QString nowString();

} // namespace TaskProto

#endif
