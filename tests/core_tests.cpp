#include "dbmanager.h"
#include "taskproto.h"
#include "accesscontrolimport.h"
#include "xlsxreader.h"
#include "photoimporter.h"
#include "rosterimporter.h"
#include "rosterstaging.h"
#include "badgemaker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QSet>
#include <QSqlQuery>

#include <iostream>

namespace {

bool require(bool condition, const char *message)
{
    if (condition) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}

bool testProtocolRoundTrip()
{
    TaskProto::PrintTask source;
    source.taskKey = QStringLiteral("task-1");
    source.studentId = 42;
    source.name = QStringLiteral("张三");
    source.className = QStringLiteral("计算机一班");
    source.accessories = {QStringLiteral("卡片"), QStringLiteral("挂绳"), QStringLiteral("打印照片")};
    source.paid = true;
    source.remark = QStringLiteral("请加急");
    source.reason = QStringLiteral("更换班级");
    source.proofImageData = QByteArray("proof-bytes");
    source.amountCents = 1200;

    const QByteArray frame = TaskProto::encode(TaskProto::makeSubmitTask(source));
    if (!require(frame.endsWith('\n'), "protocol frame must be newline terminated")) return false;
    const QJsonObject decoded = TaskProto::decode(frame);
    if (!require(TaskProto::messageType(decoded) == TaskProto::Type::SubmitTask,
                 "message type must survive encoding")) return false;
    const auto restored = TaskProto::taskFromJson(decoded.value(QStringLiteral("task")).toObject());
    if (!require(restored.taskKey == source.taskKey && restored.studentId == source.studentId
                     && restored.name == source.name && restored.accessories == source.accessories
                     && restored.paid == source.paid && restored.remark == source.remark
                     && restored.reason == source.reason
                     && restored.proofImageData == source.proofImageData
                     && restored.amountCents == source.amountCents,
                 "print task must survive JSON round trip")) return false;
    const QJsonObject prices = TaskProto::makePaymentConfig(500, 300, 200, 500);
    if (!require(TaskProto::messageType(prices) == TaskProto::Type::PaymentConfig
                     && prices.value(QStringLiteral("photo_cents")).toInt() == 500,
                 "payment config must carry management prices")) return false;
    QJsonObject classDepartments;
    classDepartments.insert(QStringLiteral("26计算机"), QStringLiteral("信息技术部"));
    const QJsonObject classes = TaskProto::makeClassesReply(
        7, {QStringLiteral("26计算机")}, classDepartments);
    return require(classes.value(QStringLiteral("class_departments")).toObject()
                           .value(QStringLiteral("26计算机")).toString()
                       == QStringLiteral("信息技术部"),
                   "class candidates must carry their unambiguous department");
}

bool testDatabaseCrud()
{
    QTemporaryDir temp;
    if (!require(temp.isValid(), "temporary directory must be available")) return false;

    DbManager db;
    if (!require(db.open(QDir(temp.path()).filePath(QStringLiteral("test.db"))),
                 "database must open")) return false;
    if (!require(db.initSchema(), "schema must initialize")) return false;

    Student student;
    student.name = QStringLiteral("李四");
    student.department = QStringLiteral("信息部");
    student.className = QStringLiteral("计算机二班");
    student.extras.insert(QStringLiteral("学号"), QStringLiteral("20260001"));
    if (!require(db.insertOne(student), "student with extra fields must insert atomically")) return false;

    const auto rows = db.getAll();
    if (!require(rows.size() == 1 && db.extrasOf(rows.first().id) == student.extras,
                 "inserted student and extras must be readable")) return false;
    if (!require(db.distinctDepartments().contains(student.department)
                     && db.distinctClasses(student.department).contains(student.className)
                     && db.distinctNames(student.department, student.className, QString()).contains(student.name),
                 "badge filter candidates must reflect the current database scope")) return false;

    Student updated = rows.first();
    updated.name = QStringLiteral("王五");
    updated.extras.insert(QStringLiteral("电话"), QStringLiteral("123"));
    if (!require(db.updateOne(updated), "student update must commit")) return false;
    if (!require(db.get(updated.id).name == updated.name
                     && db.extrasOf(updated.id) == updated.extras,
                  "student and extras must update together")) return false;
    const QString importedPhoto = QDir(temp.path()).filePath(QStringLiteral("student.jpg"));
    if (!require(db.updatePhotoPaths({{updated.id, importedPhoto}})
                     && db.get(updated.id).photoPath == importedPhoto,
                 "photo paths must update in one database operation")) return false;

    TaskProto::PrintTask payment;
    payment.taskKey = QStringLiteral("payment-task");
    payment.studentId = updated.id;
    payment.name = updated.name;
    payment.className = updated.className;
    payment.accessories = {QStringLiteral("卡片"), QStringLiteral("卡壳")};
    payment.paid = false;
    payment.remark = QStringLiteral("稍后付款");
    payment.reason = QStringLiteral("更改住宿/走读");
    payment.proofPath = QDir(temp.path()).filePath(QStringLiteral("proof.jpg"));
    payment.amountCents = 800;
    payment.status = QStringLiteral("待付款");
    if (!require(db.upsertPrintTask(payment), "unpaid task must be stored locally")) return false;
    auto storedPayment = db.printTask(payment.taskKey);
    if (!require(!storedPayment.paid && storedPayment.remark == payment.remark
                     && storedPayment.studentId == updated.id
                     && storedPayment.reason == payment.reason
                     && storedPayment.proofPath == payment.proofPath
                     && storedPayment.amountCents == payment.amountCents,
                 "payment fields must survive database round trip")) return false;
    payment.paid = true;
    payment.remark = QStringLiteral("已扫码");
    payment.status = QStringLiteral("已提交");
    if (!require(db.upsertPrintTask(payment)
                     && db.updatePrintTaskStatus(payment.taskKey, payment.status),
                 "unpaid task must be upgradable after payment")) return false;
    storedPayment = db.printTask(payment.taskKey);
    if (!require(storedPayment.paid && storedPayment.remark == payment.remark
                     && storedPayment.status == payment.status,
                 "paid task state must be persisted")) return false;

    if (!require(db.removeOne(updated.id), "student delete must commit")) return false;
    return require(db.count() == 0, "deleted student must no longer exist");
}

bool testAccessControlImport()
{
    QVector<QStringList> rows = {
        {QStringLiteral("*人员编号"), QStringLiteral("*组织名称"),
         QStringLiteral("*人员名称"), QStringLiteral("*性别")},
        {QStringLiteral("'001002"),
         QStringLiteral("'华姿中专/25级学生/信息技术部/GZ电子/住宿"),
         QStringLiteral("张三"), QStringLiteral("1")},
        {QStringLiteral("000002"), QStringLiteral("华姿中专/教师"),
         QStringLiteral("李老师"), QStringLiteral("2")},
        {QStringLiteral("000003"), QStringLiteral("华姿中专/食堂"),
         QStringLiteral("王师傅"), QStringLiteral("1")},
        {QStringLiteral("000005"),
         QStringLiteral("华姿中专/26级学生/现代农业部/26园艺/走读"),
         QStringLiteral("钱七"), QStringLiteral("2")},
        {QStringLiteral("000004"),
         QStringLiteral("华姿中专/26级学生/现代农业部/26园艺"),
         QStringLiteral("赵六"), QStringLiteral("2")}
    };
    const AccessControlImportResult parsed = parseAccessControlRows(rows);
    if (!require(parsed.error.isEmpty(), "access-control headers must be recognized")) return false;
    if (!require(parsed.sourceRows == 5 && parsed.students.size() == 2
                     && parsed.skippedNonStudents == 2 && parsed.skippedInvalidStudents == 1,
                 "access-control import must retain students and reject staff or malformed rows")) return false;
    const Student &student = parsed.students.first();
    return require(student.cohort == QStringLiteral("25")
                       && student.department == QStringLiteral("信息技术部")
                       && student.className == QStringLiteral("25GZ电子")
                       && student.name == QStringLiteral("张三")
                       && student.gender == QStringLiteral("男")
                       && student.boarding == QStringLiteral("住宿")
                       && student.extras.value(QStringLiteral("人员编号")) == QStringLiteral("001002")
                       && parsed.students.at(1).className == QStringLiteral("26园艺"),
                   "access-control student fields must map into database fields");
}

bool testPersonHistoryBranchesAndRevert()
{
    QTemporaryDir temp;
    DbManager db;
    if (!require(db.open(QDir(temp.path()).filePath(QStringLiteral("history.db")))
                     && db.initSchema(), "history database must initialize")) return false;
    if (!require(db.personHistory().size() == 1
                     && db.personHistory().first().action == QStringLiteral("baseline"),
                 "history must start with one complete baseline")) return false;
    auto expireMergeWindow = [&db]() {
        QSqlQuery query(db.database());
        return query.exec(QStringLiteral(
            "UPDATE person_history_ops SET created_at='2000-01-01T00:00:00.000' "
            "WHERE id=(SELECT CAST(value AS INTEGER) FROM person_history_meta WHERE key='current_head')"));
    };

    Student first;
    first.cohort = QStringLiteral("26");
    first.className = QStringLiteral("26计算机");
    first.name = QStringLiteral("张三");
    first.gender = QStringLiteral("男");
    if (!require(db.insertOne(first), "history fixture insert must succeed")) return false;
    if (!require(expireMergeWindow(), "history merge window must be adjustable in fixture")) return false;
    const int firstId = db.getAll().first().id;
    const qint64 insertPoint = db.personHistory().first().id;
    Student edited = db.get(firstId);
    edited.name = QStringLiteral("张三改");
    edited.extras.insert(QStringLiteral("备注"), QStringLiteral("后续修改"));
    if (!require(db.updateOne(edited), "history fixture update must succeed")) return false;
    if (!require(expireMergeWindow(), "history fixture update must become a separate node")) return false;
    const qint64 updatePoint = db.personHistory().first().id;
    Student second;
    second.name = QStringLiteral("李四");
    if (!require(db.insertOne(second), "later history insert must succeed")) return false;

    if (!require(db.revertPersonHistory(updatePoint), "one operation must be revertible")) return false;
    const QVector<Student> afterRevert = db.getAll();
    bool foundOriginal = false;
    bool foundLater = false;
    for (const Student &student : afterRevert) {
        if (student.id == firstId && student.name == QStringLiteral("张三")
            && db.extrasOf(firstId).isEmpty()) foundOriginal = true;
        if (student.name == QStringLiteral("李四")) foundLater = true;
    }
    if (!require(foundOriginal && foundLater && db.personHistory().size() == 5,
                 "revert must remove one edit, replay later work and preserve old timeline")) return false;

    const QString oldBranch = db.personHistory().first().branchId;
    if (!require(db.restorePersonHistory(insertPoint), "restore point must create a branch")) return false;
    const QVector<Student> restored = db.getAll();
    const QVector<PersonHistoryPoint> points = db.personHistory();
    if (!require(restored.size() == 1 && restored.first().name == QStringLiteral("张三")
                     && points.first().current && points.first().branchId != oldBranch
                     && points.size() == 6,
                 "restoring must fork without deleting the previous timeline")) return false;

    Student branchStudent;
    branchStudent.name = QStringLiteral("支线保留人员");
    if (!require(db.insertOne(branchStudent), "branch fixture insert must succeed")) return false;
    const QString retainedBranch = db.personHistory().first().branchId;
    if (!require(db.deletePersonHistoryBranch(oldBranch), "parent branch must be deletable")) return false;
    const QVector<Student> afterBranchDelete = db.getAll();
    bool retainedBranchStudent = false;
    for (const Student &student : afterBranchDelete)
        if (student.name == QStringLiteral("支线保留人员")) retainedBranchStudent = true;
    bool retainedBranchExists = false;
    for (const PersonHistoryPoint &point : db.personHistory())
        if (point.branchId == retainedBranch) retainedBranchExists = true;
    if (!require(afterBranchDelete.size() == 2 && retainedBranchStudent && retainedBranchExists,
                 "deleting a parent timeline must preserve child branch data and nodes")) return false;
    if (!require(!db.restorePersonHistory(updatePoint) && db.getAll().size() == 2,
                 "deleted history nodes must be unselectable without changing current data")) return false;
    if (!require(db.deletePersonHistoryBranch(retainedBranch) && db.getAll().size() == 2,
                 "deleting the current branch must never rewrite current personnel data")) return false;
    for (const PersonHistoryPoint &point : db.personHistory())
        if (!require(point.branchId != retainedBranch,
                     "deleted current branch must disappear from restore-point selection")) return false;

    const QString backup = QDir(temp.path()).filePath(QStringLiteral("full-backup.db"));
    return require(db.createFullBackup(backup) && QFileInfo(backup).size() > 0,
                   "full SQLite backup must be created online");
}

bool testPersonHistoryIndependentOperations()
{
    QTemporaryDir temp;
    DbManager db;
    if (!require(db.open(QDir(temp.path()).filePath(QStringLiteral("merge.db")))
                     && db.initSchema(), "merge history database must initialize")) return false;
    const qint64 baseline = db.personHistory().first().id;
    Student first;
    first.name = QStringLiteral("连续修改甲");
    Student second;
    second.name = QStringLiteral("连续修改乙");
    if (!require(db.insertOne(first) && db.insertOne(second),
                 "rapid inserts must succeed")) return false;
    Student edited = db.getAll().first();
    edited.name = QStringLiteral("连续修改甲改");
    if (!require(db.updateOne(edited), "rapid update must succeed")) return false;
    const QVector<PersonHistoryPoint> independent = db.personHistory();
    if (!require(independent.size() == 4 && independent.first().action == QStringLiteral("update"),
                 "rapid manual operations must remain independent history nodes")) return false;
    const qint64 latestPoint = independent.first().id;
    if (!require(db.undoPersonHistory(), "global undo must move to the previous person state")) return false;
    bool originalRestored = false;
    for (const Student &student : db.getAll())
        if (student.name == QStringLiteral("连续修改甲")) originalRestored = true;
    if (!require(originalRestored && db.redoPersonHistory(),
                 "global redo must restore the undone person state")) return false;
    if (!require(db.restorePersonHistory(baseline) && db.getAll().isEmpty(),
                 "merged node must restore cleanly to its original state")) return false;
    if (!require(db.restorePersonHistory(latestPoint) && db.getAll().size() == 2,
                 "latest independent node must retain the final state of every rapid change")) return false;
    bool editedRetained = false;
    for (const Student &student : db.getAll())
        if (student.name == QStringLiteral("连续修改甲改")) editedRetained = true;
    if (!require(editedRetained, "independent history must retain the latest value")) return false;

    QVector<int> manualIds;
    for (const Student &student : db.getAll()) manualIds.append(student.id);
    const int beforeManual = db.personHistory().size();
    for (int id : std::as_const(manualIds))
        if (!require(db.removeOne(id), "manual delete must succeed")) return false;
    if (!require(db.personHistory().size() == beforeManual + manualIds.size(),
                 "each manual delete must retain its own history node")) return false;

    Student batchA; batchA.name = QStringLiteral("自动批量甲");
    Student batchB; batchB.name = QStringLiteral("自动批量乙");
    if (!require(db.insertOne(batchA) && db.insertOne(batchB),
                 "batch delete fixtures must be created")) return false;
    QVector<int> batchIds;
    for (const Student &student : db.getAll()) batchIds.append(student.id);
    const int beforeBatch = db.personHistory().size();
    return require(db.removeMany(batchIds) == batchIds.size()
                       && db.personHistory().size() == beforeBatch + 1,
                   "automated batch delete must create exactly one history node");
}

bool testPersonHistorySubtreeDelete()
{
    QTemporaryDir temp;
    DbManager db;
    if (!require(db.open(QDir(temp.path()).filePath(QStringLiteral("history-subtree.db")))
                     && db.initSchema(), "subtree history database must initialize")) return false;
    const qint64 baseline = db.personHistory().first().id;
    Student oldBranchStudent;
    oldBranchStudent.name = QStringLiteral("旧支线");
    if (!require(db.insertOne(oldBranchStudent), "old branch node must be created")) return false;
    const qint64 oldBranchPoint = db.personHistory().first().id;
    if (!require(db.restorePersonHistory(baseline), "subtree fixture must fork")) return false;
    const qint64 forkRoot = db.personHistory().first().id;
    Student descendant;
    descendant.name = QStringLiteral("子支线当前数据");
    if (!require(db.insertOne(descendant), "subtree descendant must be created")) return false;
    const qint64 descendantPoint = db.personHistory().first().id;

    if (!require(db.deletePersonHistorySubtree(forkRoot),
                 "a history subtree must be deletable")) return false;
    bool oldBranchStillVisible = false;
    bool subtreeStillVisible = false;
    for (const PersonHistoryPoint &point : db.personHistory()) {
        if (point.id == oldBranchPoint) oldBranchStillVisible = true;
        if (point.id == forkRoot || point.id == descendantPoint) subtreeStillVisible = true;
    }
    return require(oldBranchStillVisible && !subtreeStillVisible
                       && db.getAll().size() == 1
                       && db.getAll().first().name == QStringLiteral("子支线当前数据")
                       && !db.restorePersonHistory(descendantPoint),
                   "subtree deletion must hide every descendant while preserving sibling branches and data");
}

bool testAccessControlSampleWorkbook()
{
    const QString path = QDir(QString::fromUtf8(BADGE_SYSTEM_SOURCE_DIR))
                             .filePath(QStringLiteral("resources/人员信息文件示例.xlsx"));
    QString error;
    const QVector<QStringList> rows = XlsxReader::read(path, &error);
    if (!require(!rows.isEmpty() && error.isEmpty(), "sample access-control workbook must parse")) {
        std::cerr << error.toStdString() << '\n';
        return false;
    }
    const AccessControlImportResult parsed = parseAccessControlRows(rows);
    return require(parsed.error.isEmpty() && parsed.sourceRows == 2481
                       && parsed.students.size() == 2087
                       && parsed.skippedNonStudents == 394
                       && parsed.skippedInvalidStudents == 0,
                   "sample workbook must import exactly its student records");
}

bool testPhotoImportSamples()
{
    QVector<Student> students;
    Student accounting;
    accounting.id = 101;
    accounting.cohort = QStringLiteral("26");
    accounting.className = QStringLiteral("高考会计");
    accounting.name = QStringLiteral("何梦瑶");
    accounting.boarding = QStringLiteral("走读");
    students.append(accounting);
    Student wrongCohort = accounting;
    wrongCohort.id = 103;
    wrongCohort.cohort = QStringLiteral("25");
    students.append(wrongCohort);
    Student vehicle;
    vehicle.id = 102;
    vehicle.cohort = QStringLiteral("26");
    vehicle.className = QStringLiteral("汽修");
    vehicle.name = QStringLiteral("陈梓翔");
    vehicle.boarding = QStringLiteral("住宿");
    students.append(vehicle);

    const QString root = QDir(QString::fromUtf8(BADGE_SYSTEM_SOURCE_DIR))
                             .filePath(QStringLiteral("resources/images"));
    const PhotoImportPlan plan = buildPhotoImportPlan(students, root);
    if (!require(plan.error.isEmpty() && plan.photoPaths.size() == 2
                     && plan.photoPaths.value(101).endsWith(QStringLiteral("何梦瑶-走读.jpg"))
                     && plan.photoPaths.value(102).endsWith(QStringLiteral("陈梓翔-住宿.jpg"))
                     && !plan.photoPaths.contains(103),
                 "sample image folders must match class, name and boarding status")) return false;
    const PhotoImportPlan multiRootPlan = buildPhotoImportPlan(
        students, QStringList{QDir(root).filePath(QStringLiteral("1-4-26高考会计")),
                              QDir(root).filePath(QStringLiteral("3-4-26汽修"))});
    if (!require(multiRootPlan.error.isEmpty() && multiRootPlan.photoPaths.contains(101)
                     && multiRootPlan.photoPaths.contains(102),
                 "multiple independently selected photo folders must be scanned together")) return false;
    const PhotoImportPlan directFolderPlan = buildPhotoImportPlan(
        {accounting}, QDir(root).filePath(QStringLiteral("1-4-26高考会计")));
    if (!require(directFolderPlan.photoPaths.contains(accounting.id),
                 "selecting a class folder directly must still recognize its class name")) return false;
    QTemporaryDir boardingFoldersRoot;
    QDir boardingFolders(boardingFoldersRoot.path());
    boardingFolders.mkpath(QStringLiteral("1-4-26高考会计/住宿"));
    const QString sourcePhoto = plan.photoPaths.value(accounting.id);
    const QString nestedPhoto = boardingFolders.filePath(
        QStringLiteral("1-4-26高考会计/住宿/何梦瑶.jpg"));
    if (!require(QFile::copy(sourcePhoto, nestedPhoto),
                 "boarding-folder fixture must copy")) return false;
    Student stagedAccounting = accounting;
    stagedAccounting.id = 104;
    stagedAccounting.boarding.clear();
    const PhotoImportPlan boardingFolderPlan = buildPhotoImportPlan(
        {stagedAccounting}, boardingFoldersRoot.path());
    if (!require(boardingFolderPlan.photoPaths.contains(stagedAccounting.id)
                     && boardingFolderPlan.boardingByStudentId.value(stagedAccounting.id)
                            == QStringLiteral("住宿"),
                 "a 住宿/走读 subfolder must provide boarding when the filename is only a name"))
        return false;

    const QString conflictPhoto = boardingFolders.filePath(
        QStringLiteral("1-4-26高考会计/住宿/何梦瑶-走读.jpg"));
    if (!require(QFile::copy(sourcePhoto, conflictPhoto),
                 "boarding-conflict fixture must copy")) return false;
    const PhotoImportPlan conflictPlan = buildPhotoImportPlan(
        {stagedAccounting}, boardingFoldersRoot.path());
    if (!require(conflictPlan.conflictingFiles == 1,
                 "conflicting filename and folder boarding must be reported instead of guessed"))
        return false;
    QTemporaryDir wrongCohortRoot;
    QDir wrongRoot(wrongCohortRoot.path());
    wrongRoot.mkpath(QStringLiteral("1-2-27高考会计"));
    const QString wrongCohortPhoto = wrongRoot.filePath(
        QStringLiteral("1-2-27高考会计/何梦瑶-走读.jpg"));
    if (!require(QFile::copy(plan.photoPaths.value(accounting.id), wrongCohortPhoto),
                 "cohort mismatch fixture must copy")) return false;
    const PhotoImportPlan wrongCohortPlan = buildPhotoImportPlan({accounting}, wrongRoot.path());
    if (!require(wrongCohortPlan.photoPaths.isEmpty()
                     && wrongCohortPlan.unmatchedPhotoPaths.size() == 1,
                 "an unknown folder cohort must not fall back to another cohort")) return false;
    QTemporaryDir packageParent;
    Student synthetic = accounting;
    synthetic.name = QStringLiteral("测试人员");
    synthetic.photoPath = plan.photoPaths.value(accounting.id);
    Student second = synthetic;
    second.id = 102;
    second.cohort = QStringLiteral("25");
    second.className = QStringLiteral("27汽修");
    second.boarding = QStringLiteral("住宿");
    Student invalid = synthetic;
    invalid.id = 104;
    invalid.name = QStringLiteral("不可/导出");
    const QVector<Student> packageStudents{synthetic, second, invalid};
    const auto package = exportPhotoPackage(packageStudents, packageParent.path());
    const auto reimported = buildPhotoImportPlan(packageStudents, package.directory);
    if (!require(package.error.isEmpty() && package.exported == 2 && package.skipped == 1
                     && reimported.photoPaths.size() == 2
                     && reimported.photoPaths.value(synthetic.id).endsWith(QStringLiteral("26/高考会计/测试人员-走读.jpg"))
                     && reimported.photoPaths.value(second.id).endsWith(QStringLiteral("25/27汽修/测试人员-住宿.jpg"))
                     && reimported.boardingByStudentId.value(second.id) == second.boarding,
                 "the standard photo package must round-trip with cohort, class, name and boarding")) return false;
    const QDir legacy(packageParent.filePath(QStringLiteral("旧版图片包")));
    const QString legacyFolder = QStringLiteral("25届-27汽修");
    if (!require(legacy.mkpath(legacyFolder)
                     && QFile::copy(second.photoPath, legacy.filePath(legacyFolder + QStringLiteral("/测试人员-住宿.jpg")))
                     && buildPhotoImportPlan(packageStudents, legacy.absolutePath()).photoPaths.contains(second.id),
                 "previous exports must remain importable")) return false;
    Student duplicate = synthetic;
    duplicate.id = 105;
    duplicate.photoPath.clear();
    const auto duplicatePackage = exportPhotoPackage({synthetic, duplicate}, packageParent.path());
    if (!require(duplicatePackage.exported == 0 && duplicatePackage.skipped == 1
                     && duplicatePackage.directory.isEmpty() && !duplicatePackage.error.isEmpty(),
                 "ambiguous photos must not be published to an importable folder")) return false;
    QTemporaryDir reviewCache;
    const PhotoReviewResult review = createPhotoReviewDirectory(students, plan,
                                                                reviewCache.path());
    const QDir matched(QDir(review.directory).filePath(QStringLiteral("已匹配")));
    const QDir unmatched(QDir(review.directory).filePath(QStringLiteral("未匹配")));
    return require(review.error.isEmpty() && review.matchedCopiedFiles == 2
                       && matched.exists() && unmatched.exists()
                       && QFileInfo(matched.filePath(
                                        QStringLiteral("26届-高考会计-何梦瑶-走读.jpg"))).exists()
                       && QFileInfo(matched.filePath(
                                        QStringLiteral("26届-汽修-陈梓翔-住宿.jpg"))).exists()
                       && !unmatched.entryList(QDir::Files).isEmpty(),
                   "review cache must copy and rename matched photos");
}

bool testPrintRenderingExcludesPhoto()
{
    QTemporaryDir temp;
    const QString photoPath = QDir(temp.path()).filePath(QStringLiteral("student.png"));
    QImage photo(40, 40, QImage::Format_ARGB32);
    photo.fill(QColor(220, 20, 20));
    if (!require(photo.save(photoPath), "print-render fixture photo must save")) return false;

    BadgeMaker maker;
    BadgeLayout layout = maker.layout();
    layout.cardSizeMm = QSizeF(85.6, 54);
    layout.canvasW = 100;
    layout.canvasH = 100;
    layout.photoX = 20;
    layout.photoY = 20;
    layout.photoW = 40;
    layout.photoH = 40;
    maker.setLayout(layout);
    Student student;
    student.photoPath = photoPath;
    QList<BadgeElementBounds> bounds;
    const QImage layoutPreview = maker.makeBadge(student, QString(), false, true, &bounds);
    const QImage printPreview = maker.makeBadge(student, QString(), false, false);
    const QPoint sample(layoutPreview.width() * 0.4, layoutPreview.height() * 0.4);
    if (!require(layoutPreview.pixelColor(sample).green() < 40
                     && printPreview.pixelColor(sample) == QColor(Qt::white)
                     && bounds.size() == 1 && bounds.first().rect == QRect(20, 20, 40, 40),
                 "photo renders at its layout position only when enabled")) return false;

    QImage scan(10, 40, QImage::Format_RGB32);
    scan.fill(Qt::blue);
    for (int y = 0; y < scan.height(); ++y)
        for (int x = 0; x < scan.width() / 2; ++x)
            scan.setPixelColor(x, y, Qt::red);
    maker.setTemplateImage(scan);
    const QImage card = maker.makeBadge(Student{});
    return require(card.size() == BadgeCardSize::rasterSize(layout.cardSizeMm)
                       && card.pixelColor(0, 0) == QColor(Qt::red)
                       && card.pixelColor(card.width() - 1, card.height() - 1) == QColor(Qt::blue),
                   "a mismatched scan fills the whole landscape card without cropping");
}

bool testRosterImportAndStaging(bool includeLegacyXls = true)
{
    const QString root = QDir(QString::fromUtf8(BADGE_SYSTEM_SOURCE_DIR))
                             .filePath(QStringLiteral("resources/花名册"));
    const QStringList files = QDir(root).entryList(
        includeLegacyXls ? QStringList{QStringLiteral("*.xlsx"), QStringLiteral("*.xls")}
                         : QStringList{QStringLiteral("*.xlsx")}, QDir::Files);
    int totalStudents = 0;
    int totalSheets = 0;
    QSet<QString> rosterDepartments;
    for (const QString &file : files) {
        QString error;
        const QVector<XlsxSheet> sheets = XlsxReader::readAllSheets(QDir(root).filePath(file), &error);
        if (!require(error.isEmpty() && !sheets.isEmpty(), "all roster workbook sheets must parse")) {
            std::cerr << file.toStdString() << ": " << error.toStdString() << '\n';
            return false;
        }
        const RosterImportResult parsed = parseRosterSheets(sheets, file);
        if (!require(parsed.error.isEmpty() && !parsed.students.isEmpty(),
                     "roster sheets must recognize their students")) return false;
        for (const Student &student : parsed.students) {
            if (!require(student.cohort.size() == 2 && student.className.startsWith(student.cohort)
                             && !student.department.isEmpty() && student.boarding.isEmpty(),
                         "roster records must have identity fields but no invented boarding")) return false;
            rosterDepartments.insert(student.department);
        }
        totalStudents += parsed.students.size();
        totalSheets += parsed.sheets;
    }
    if (!require(files.size() == (includeLegacyXls ? 4 : 3)
                     && totalSheets > (includeLegacyXls ? 35 : 20)
                     && totalStudents > (includeLegacyXls ? 1200 : 700),
                 "all supplied roster workbooks and class sheets must be covered")) return false;
    if (!require((!includeLegacyXls || rosterDepartments.contains(QStringLiteral("汽车工程部")))
                      && rosterDepartments.contains(QStringLiteral("职教高考部"))
                     && !rosterDepartments.contains(QStringLiteral("汽修工程专业部"))
                     && !rosterDepartments.contains(QStringLiteral("职教高考专业部")),
                 "legacy roster department names must normalize during import")) return false;

    QTemporaryDir temp;
    RosterStaging staging;
    if (!require(staging.open(QDir(temp.path()).filePath(QStringLiteral("roster_staging.db"))),
                 "roster staging database must open")) return false;
    Student pending;
    pending.cohort = QStringLiteral("26");
    pending.department = QStringLiteral("信息技术部");
    pending.className = QStringLiteral("26计算机");
    pending.name = QStringLiteral("测试学生");
    pending.gender = QStringLiteral("男");
    if (!require(staging.upsert({pending}, QStringLiteral("花名册.xlsx")) == 1
                     && staging.upsert({pending}, QStringLiteral("花名册.xlsx")) == 1
                     && staging.all().size() == 1,
                 "staging upsert must persist without duplicating a roster person")) return false;

    Student accessControl = pending;
    accessControl.className = QStringLiteral("计算机"); // 后续导入允许班级不重复携带届数
    accessControl.gender = QStringLiteral("女");       // 与花名册冲突时必须以花名册为准
    accessControl.boarding = QStringLiteral("住宿");
    accessControl.photoPath.clear();
    accessControl.extras.insert(QStringLiteral("人员编号"), QStringLiteral("0001"));
    const RosterReconciliation reconciled = staging.reconcile({accessControl});
    if (!require(reconciled.resolvedStudents == 1
                     && reconciled.resolvedStagingIds.size() == 1
                     && reconciled.formalStudents.size() == 1
                     && reconciled.formalStudents.first().gender == pending.gender
                     && reconciled.formalStudents.first().boarding == QStringLiteral("住宿")
                     && reconciled.formalStudents.first().photoPath.isEmpty()
                     && reconciled.formalStudents.first().extras.value(QStringLiteral("人员编号"))
                            == QStringLiteral("0001"),
                 "door/access data must fill boarding while roster gender wins and photo may stay empty"))
        return false;
    if (!staging.applyReconciliation(reconciled, QStringLiteral("门禁数据.xlsx"))) {
        std::cerr << "FAILED: matched roster data must be persisted into staging: "
                  << staging.lastError().toStdString() << '\n';
        return false;
    }
    const QVector<StagedRosterStudent> readyItems = staging.all();
    if (!require(readyItems.size() == 1 && readyItems.first().isReady()
                     && readyItems.first().student.gender == pending.gender
                     && readyItems.first().student.boarding == QStringLiteral("住宿")
                     && readyItems.first().matchedSource == QStringLiteral("门禁数据.xlsx"),
                 "a completed roster person must remain staged in the ready-to-distribute state"))
        return false;
    Student changedRoster = pending;
    changedRoster.gender = QStringLiteral("女");
    if (!require(staging.upsert({changedRoster}, QStringLiteral("重复花名册.xlsx")) == 1
                     && staging.all().first().student.gender == pending.gender
                     && staging.all().first().sourceFile == QStringLiteral("花名册.xlsx"),
                 "reimporting a roster must not overwrite a ready-to-distribute person"))
        return false;
    Student incomplete = accessControl;
    incomplete.boarding.clear();
    const RosterReconciliation unresolved = staging.reconcile({incomplete});
    if (!require(unresolved.formalStudents.isEmpty() && unresolved.resolvedStagingIds.isEmpty()
                     && unresolved.incompleteMatches == 0 && unresolved.ignoredReadyStudents == 1
                     && staging.all().size() == 1,
                 "later matching imports must ignore a ready-to-distribute person")) return false;

    Student photoCandidate = pending;
    photoCandidate.id = -staging.all().first().id;
    QTemporaryDir photoRoot;
    QDir(photoRoot.path()).mkpath(QStringLiteral("1-2-26计算机"));
    const QString imagePath = QDir(photoRoot.path()).filePath(
        QStringLiteral("1-2-26计算机/测试学生-住宿.jpg"));
    QFile image(imagePath);
    if (!require(image.open(QIODevice::WriteOnly), "temporary roster photo must be writable")) return false;
    image.write("fixture");
    image.close();
    const PhotoImportPlan plan = buildPhotoImportPlan({photoCandidate}, photoRoot.path());
    if (!require(plan.photoPaths.contains(photoCandidate.id)
                     && plan.boardingByStudentId.value(photoCandidate.id) == QStringLiteral("住宿"),
                 "photo matching must infer boarding for a staged roster person")) return false;
    return require(staging.removeIds(reconciled.resolvedStagingIds) && staging.all().isEmpty(),
                   "manual distribution must remove only its matching staging record");
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const bool unitOnly = app.arguments().contains(QStringLiteral("--unit-only"));
    const bool xlsxSamples = app.arguments().contains(QStringLiteral("--xlsx-samples"));
    if (xlsxSamples)
        return testAccessControlSampleWorkbook() && testRosterImportAndStaging(false) ? 0 : 1;
    const bool ok = testProtocolRoundTrip() && testDatabaseCrud() && testAccessControlImport()
                    && testPersonHistoryBranchesAndRevert()
                    && testPersonHistoryIndependentOperations()
                    && testPersonHistorySubtreeDelete()
                    && (unitOnly || (testAccessControlSampleWorkbook()
                                     && testRosterImportAndStaging()));
    const bool photosOk = (unitOnly || testPhotoImportSamples())
                          && testPrintRenderingExcludesPhoto();
    if (ok && photosOk) std::cout << "All core tests passed\n";
    return ok && photosOk ? 0 : 1;
}
