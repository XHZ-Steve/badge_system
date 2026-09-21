#ifndef DBMANAGER_H
#define DBMANAGER_H

#include <QObject>
#include <QString>
#include <QVector>
#include <QMap>
#include <QSqlDatabase>
#include "taskproto.h"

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

class DbManager : public QObject
{
    Q_OBJECT
public:
    explicit DbManager(QObject *parent = nullptr);
    ~DbManager();

    bool open(const QString &path);
    bool initSchema();
    void close();

    int batchInsert(const QVector<Student> &list);
    bool insertOne(const Student &s);
    bool updateOne(const Student &s);
    bool updatePhotoPaths(const QMap<int, QString> &photoPaths);
    bool updatePhotoData(const QMap<int, QString> &photoPaths,
                         const QMap<int, QString> &boardingByStudentId);
    bool removeOne(int id);
    int removeMany(const QVector<int> &ids);
    Student get(int id) const;

    QVector<Student> getAll() const;
    // 关键字支持空格分隔的多词组合(如 "计 张" = 班级含"计"且姓名含"张"), 每词匹配 姓名/班级/专业部/额外字段
    // maxResults>0 时限制返回条数(防止单字符命中海量结果导致界面卡死)
    QVector<Student> query(const QString &keyword,
                           const QString &cohort = QString(),
                           const QString &department = QString(),
                           const QString &gender = QString(),
                           const QString &boarding = QString(),
                           int maxResults = 0) const;

    QStringList distinctCohorts() const;
    QStringList distinctDepartments() const;
    QStringList distinctClasses(const QString &department = QString()) const;
    QStringList distinctNames(const QString &department = QString(),
                              const QString &className = QString(),
                              const QString &boarding = QString()) const;
    QVector<Student> filterByDeptClassBoarding(const QString &department,
                                               const QString &className,
                                               const QString &boarding) const;
    // 在部门/班级/住宿筛选基础上, 追加姓名/班级/部门关键字模糊匹配
    QVector<Student> filterByDeptClassBoardingKeyword(const QString &department,
                                                      const QString &className,
                                                      const QString &boarding,
                                                      const QString &keyword) const;

    // 后台线程专用查询: 在调用线程内打开独立 SQLite 连接(主线程的 QSqlDatabase 不能跨线程使用),
    // 支持空格分隔多词组合搜索, 并按"最符合"排序(姓名命中3分/班级2分/专业部1分/额外字段1分, 多词累计, 高分在前)
    static QVector<Student> queryBackground(const QString &dbPath,
                                            const QString &department,
                                            const QString &className,
                                            const QString &boarding,
                                            const QString &keyword,
                                            const QString &name);

    // 后台线程专用过滤查询(人员管理页用): 独立连接 + 多词 + 届数/部门/性别/住宿筛选, 按部门/班级/姓名排序并限制条数
    static QVector<Student> queryBackgroundFiltered(const QString &dbPath,
                                                    const QString &keyword,
                                                    const QString &cohort,
                                                    const QString &department,
                                                    const QString &gender,
                                                    const QString &boarding);

    // 后台线程专用 distinct 查询(胸卡筛选下拉级联用), 避免大数据量下同步扫描卡死界面
    static QStringList distinctClassesBackground(const QString &dbPath, const QString &department);
    static QStringList distinctNamesBackground(const QString &dbPath,
                                               const QString &department,
                                               const QString &className,
                                               const QString &boarding);

    int count() const;
    QString lastError() const { return m_lastError; }
    QSqlDatabase database() const { return m_db; }

    QVector<PersonHistoryPoint> personHistory() const;
    bool restorePersonHistory(qint64 operationId); // 从时间点创建新支线
    bool revertPersonHistory(qint64 operationId);  // 移除一次操作并重放其后时间线
    bool undoPersonHistory();
    bool redoPersonHistory();
    bool deletePersonHistoryNode(qint64 operationId);
    bool deletePersonHistoryTo(qint64 operationId);
    bool deletePersonHistorySubtree(qint64 operationId);
    bool deletePersonHistoryBranch(const QString &branchId);
    bool createFullBackup(const QString &targetPath);

    // 额外字段(自定义表头列)支持
    QMap<QString, QString> extrasOf(int studentId) const;
    QStringList extraFields() const;  // 所有非空额外字段名(去重)

    // ===== 打印任务表 (主机 students.db / 从机 slave.db 同构) =====
    // 按 task_key 幂等写入: 已存在→只更新信息字段(保留 status/finished_at); 不存在→插入(带 t.status)
    bool upsertPrintTask(const TaskProto::PrintTask &t);
    bool updatePrintTaskStatus(const QString &taskKey, const QString &status,
                               const QString &finishedAt = QString());
    // 按 状态/走读住宿/关键字 过滤; 关键字匹配 姓名/班级/来源; 空参数=不过滤
    QVector<TaskProto::PrintTask> printTasks(const QString &status = QString(),
                                             const QString &boarding = QString(),
                                             const QString &keyword = QString()) const;
    TaskProto::PrintTask printTask(const QString &taskKey) const;
    bool deletePrintTask(const QString &taskKey);
    // 冲突比对用: 姓名精确匹配
    QVector<Student> findStudentsByName(const QString &name) const;

private:
    static TaskProto::PrintTask printTaskFromQuery(QSqlQuery &q);

    QSqlDatabase m_db;
    QVector<qint64> m_redoHistory;
    QString m_lastError;
};

#endif
