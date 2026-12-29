#include "mainwindow.h"
#include "faceruntime.h"
#include "mobileregistrationserver.h"

#include <QFile>
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QMessageAuthenticationCode>
#include <QSaveFile>
#include <QUuid>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageBox>
#include <QProcess>
#include <QSemaphore>
#include <QSqlQuery>
#include <QTableWidget>
#include <QTimer>
#include <QtConcurrentRun>
#include <memory>

namespace {
constexpr qsizetype maxFacePhoto = 512 * 1024;
const auto mobileSource = QStringLiteral("手机登记");
const auto pendingPayment = QStringLiteral("待付款");

QByteArray sign(const QByteArray &payload, const QByteArray &secret)
{
    return QMessageAuthenticationCode::hash(payload, secret, QCryptographicHash::Sha256).toHex();
}

struct FaceMatchOutcome {
    int statusCode = 200;
    QJsonObject body;
};

bool isValidBurstArray(const QJsonArray &frames)
{
    if (frames.size() != 3 && frames.size() != 5) return false;
    const qsizetype frameLimit = frames.size() == 5 ? 100 * 1024 : 170 * 1024;
    for (const auto &frame : frames) {
        const auto jpg = QByteArray::fromBase64Encoding(
            frame.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!jpg || jpg.decoded.size() > frameLimit || !jpg.decoded.startsWith("\xff\xd8\xff"))
            return false;
    }
    return true;
}

FaceMatchOutcome executeFaceMatch(const FaceRuntime &runtime, const QString &database,
                                  const QByteArray &image, const std::shared_ptr<QSemaphore> &faceSlots,
                                  const QByteArray &secret, bool burst)
{
    const QSemaphoreReleaser release(*faceSlots);
    QProcess process;
    process.start(runtime.python, runtime.arguments(database, burst ? QStringLiteral("web-burst") : QStringLiteral("web")));
    if (!process.waitForStarted(2000)) {
        return {503, QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("管理端无法启动识别组件")}}};
    }
    process.write(image);
    process.closeWriteChannel();
    if (!process.waitForFinished(8000)) {
        process.kill();
        process.waitForFinished(1000);
        return {503, QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("识别超时，请重试")}}};
    }
    const auto result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    const auto student = result.value(QStringLiteral("student")).toObject();
    if (student.value(QStringLiteral("id")).toInt() <= 0) {
        return {400, QJsonObject{
            {QStringLiteral("ok"), false},
            {QStringLiteral("message"), result.value(QStringLiteral("error")).toString(QStringLiteral("未能识别人脸"))},
            {QStringLiteral("retry"), result.value(QStringLiteral("retry")).toBool()}
        }};
    }
    const QByteArray identity = QByteArray::number(student.value(QStringLiteral("id")).toInt())
        + ':' + QByteArray::number(QDateTime::currentSecsSinceEpoch() + 600);
    const QByteArray token = identity + ':' + sign(identity + database.toUtf8(), secret);
    return {200, QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("name"), student.value(QStringLiteral("name"))},
        {QStringLiteral("className"), student.value(QStringLiteral("class_name"))},
        {QStringLiteral("department"), student.value(QStringLiteral("department"))},
        {QStringLiteral("token"), QString::fromLatin1(token)}
    }};
}

quint16 configuredPort(const char *variable, quint16 fallback)
{
    bool ok = false;
    const int port = qEnvironmentVariableIntValue(variable, &ok);
    return ok && port > 0 && port <= 65535 ? quint16(port) : fallback;
}
}

void MainWindow::confirmPendingPayment()
{
    if (m_role != 0 || !m_pendingPaymentTable) return;
    const auto *item = m_pendingPaymentTable->item(m_pendingPaymentTable->currentRow(), 0);
    if (!item) return;
    auto task = m_db.printTask(item->data(Qt::UserRole).toString());
    if (task.status != pendingPayment || task.paid) {
        showTempStatus(QStringLiteral("请选择一条待付款登记"));
        return;
    }
    if (showPaymentDialog(task) != 1) return;
    task = m_db.printTask(task.taskKey);
    if (m_role != 0 || task.status != pendingPayment || task.paid) return;
    const bool linked = m_db.get(task.studentId).id > 0;
    const bool change = task.reason == QStringLiteral("更改住宿/走读") || task.reason == QStringLiteral("更换班级");
    if (change && !QFile::exists(task.proofPath)) {
        QMessageBox::warning(this, QStringLiteral("确认付款"), QStringLiteral("证明照片缺失，请核对后重新登记。"));
        return;
    }
    QSqlQuery update(m_db.database());
    const QString status = !linked ? QStringLiteral("待关联")
                                  : change ? QStringLiteral("待审核") : QStringLiteral("待打印");
    update.prepare(QStringLiteral("UPDATE print_tasks SET paid=1, status=? WHERE task_key=? AND status=? AND paid=0"));
    update.addBindValue(status);
    update.addBindValue(task.taskKey);
    update.addBindValue(pendingPayment);
    if (!update.exec() || update.numRowsAffected() != 1) {
        QMessageBox::warning(this, QStringLiteral("确认付款"), QStringLiteral("付款状态保存失败"));
        return;
    }
    if (m_netServer && !task.slaveId.isEmpty()) {
        auto reply = TaskProto::makeTaskStatus(task.taskKey, status, QString());
        reply.insert(QStringLiteral("paid"), true);
        m_netServer->pushToSlave(task.slaveId, reply);
    }
    logOperation(QStringLiteral("确认登记付款"), task.name);
    refreshPrintTasks();
    showTempStatus(QStringLiteral("登记付款状态已更新"));
    if (!linked) {
        ConflictItem pending;
        pending.task = m_db.printTask(task.taskKey);
        pending.candidates = m_db.findStudentsByName(task.name);
        pending.type = pending.candidates.isEmpty() ? 1 : 2;
        m_conflictQueue.append(pending);
        processNextConflict();
    }
}

void MainWindow::refreshPendingPayments()
{
    if (!m_pendingPaymentTable) return;
    const auto *current = m_pendingPaymentTable->item(m_pendingPaymentTable->currentRow(), 0);
    const QString selected = current ? current->data(Qt::UserRole).toString() : QString();
    const auto tasks = m_db.printTasks(pendingPayment);
    m_pendingPaymentTable->setRowCount(tasks.size());
    for (int row = 0; row < tasks.size(); ++row) {
        const auto &task = tasks[row];
        const QStringList cells{task.name, task.className, task.reason, task.accessories.join(QStringLiteral("、")),
            QStringLiteral("¥%1").arg(task.amountCents / 100.0, 0, 'f', 2), task.source, task.submittedAt,
            task.proofPath.isEmpty() ? QString() : QStringLiteral("查看证明")};
        for (int column = 0; column < cells.size(); ++column) {
            auto *item = new QTableWidgetItem(cells[column]);
            if (column == 0) item->setData(Qt::UserRole, task.taskKey);
            if (column == 7) item->setData(Qt::UserRole, task.proofPath);
            m_pendingPaymentTable->setItem(row, column, item);
        }
        if (task.taskKey == selected) m_pendingPaymentTable->selectRow(row);
    }
    updateTaskTabToolTips();
}

QJsonObject MainWindow::remotePricesJson() const
{
    return QJsonObject{
        {QStringLiteral("card"), m_cardPriceCents},
        {QStringLiteral("shell"), m_shellPriceCents},
        {QStringLiteral("rope"), m_ropePriceCents},
        {QStringLiteral("photo"), m_photoPriceCents}
    };
}

QJsonObject MainWindow::handleRemoteRegistration(const QJsonObject &fields, const QString &source, int *statusCode)
{
    auto fail = [statusCode](const QString &msg, int code) {
        if (statusCode) *statusCode = code;
        return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), msg}};
    };
    const auto token = fields.value(QStringLiteral("token")).toString().toLatin1().split(':');
    if (token.size() != 3 || token[1].toLongLong() < QDateTime::currentSecsSinceEpoch()
        || token[2] != sign(token[0] + ':' + token[1] + m_dbPath.toUtf8(), m_registrationSecret)) {
        return fail(QStringLiteral("识别已过期，请重新识别人脸"), 400);
    }
    const auto student = m_db.get(token[0].toInt());
    if (student.id <= 0) return fail(QStringLiteral("人员档案已不存在"), 400);
    const auto note = fields.value(QStringLiteral("note")).toString().trimmed();
    const auto reason = fields.value(QStringLiteral("reason")).toString();
    const bool boardingChange = reason == QStringLiteral("更改住宿/走读");
    const bool classChange = reason == QStringLiteral("更换班级");
    if (note.size() > 200 || (!boardingChange && !classChange && reason != QStringLiteral("损坏或丢失")))
        return fail(QStringLiteral("请检查登记原因和备注"), 400);
    for (const auto &task : m_db.printTasks(pendingPayment)) {
        if (task.studentId == student.id && task.source == mobileSource) {
            if (statusCode) *statusCode = 200;
            return QJsonObject{{QStringLiteral("ok"), true},
                               {QStringLiteral("message"), QStringLiteral("已有待付款登记，请到管理端确认。")}};
        }
    }
    TaskProto::PrintTask task;
    task.taskKey = TaskProto::newTaskKey();
    task.studentId = student.id;
    task.name = student.name;
    task.className = student.className;
    task.department = student.department;
    task.gender = student.gender;
    task.boarding = student.boarding;
    task.accessories = {QStringLiteral("卡片")};
    for (const auto &option : {QStringLiteral("卡壳"), QStringLiteral("挂绳"), QStringLiteral("打印照片")}) {
        if (fields.value(QStringLiteral("accessories")).toArray().contains(option))
            task.accessories.append(option);
    }
    task.amountCents = paymentAmountCents(task.accessories);
    task.reason = reason;
    if (boardingChange) {
        task.boarding = fields.value(QStringLiteral("boarding")).toString();
        if (task.boarding == student.boarding
            || (task.boarding != QStringLiteral("走读") && task.boarding != QStringLiteral("住宿"))) {
            return fail(QStringLiteral("请选择变更后的住宿类型"), 400);
        }
    }
    if (classChange) {
        task.className = fields.value(QStringLiteral("newClass")).toString().trimmed();
        if (task.className == student.className || !m_db.distinctClasses().contains(task.className))
            return fail(QStringLiteral("请输入人员库中已有的新班级"), 400);
        const auto departments = m_db.distinctDepartments();
        QStringList matches;
        for (const auto &department : departments)
            if (m_db.distinctClasses(department).contains(task.className)) matches.append(department);
        if (matches.size() == 1) task.department = matches.first();
        else if (!matches.contains(student.department))
            return fail(QStringLiteral("新班级对应多个专业部，请到管理端登记"), 400);
    }
    if (boardingChange || classChange) {
        const auto proof = QByteArray::fromBase64Encoding(
            fields.value(QStringLiteral("proof")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!proof || proof.decoded.size() > maxFacePhoto)
            return fail(QStringLiteral("请拍摄有效的证明照片"), 400);
        QBuffer input;
        input.setData(proof.decoded);
        input.open(QIODevice::ReadOnly);
        QImageReader reader(&input, "jpeg");
        const auto size = reader.size();
        if (!size.isValid() || size.width() > 1600 || size.height() > 1600 || reader.read().isNull())
            return fail(QStringLiteral("请拍摄有效的证明照片"), 400);
        QDir dir(m_databaseDir);
        if (!dir.mkpath(QStringLiteral(".proofs")))
            return fail(QStringLiteral("无法创建证明目录"), 500);
        task.proofPath = dir.filePath(QStringLiteral(".proofs/%1.jpg").arg(task.taskKey));
        QSaveFile file(task.proofPath);
        if (!file.open(QIODevice::WriteOnly) || file.write(proof.decoded) != proof.decoded.size() || !file.commit())
            return fail(QStringLiteral("证明保存失败"), 500);
    }
    task.remark = note;
    task.status = pendingPayment;
    task.source = source;
    task.submittedAt = TaskProto::nowString();
    if (!m_db.upsertPrintTask(task)) {
        if (!task.proofPath.isEmpty()) QFile::remove(task.proofPath);
        return fail(QStringLiteral("登记保存失败，请稍后重试"), 500);
    }
    refreshPrintTasks();
    logOperation(source, task.name);
    showTempStatus(QStringLiteral("已收到手机登记"));
    if (statusCode) *statusCode = 201;
    return QJsonObject{{QStringLiteral("ok"), true},
                       {QStringLiteral("message"), QStringLiteral("登记已提交，请到管理端确认付款。")}};
}

void MainWindow::updateMobileRegistration()
{
    const bool enabled = m_role == 0 && m_netServer && m_netServer->isListening()
        && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH");
    if (!enabled) {
        if (m_mobileRegistration) {
            m_mobileRegistration->stop();
            m_mobileRegistration->deleteLater();
            m_mobileRegistration = nullptr;
        }
        return;
    }
    if (m_mobileRegistration) return;
    if (m_registrationSecret.isEmpty())
        m_registrationSecret = QUuid::createUuid().toRfc4122() + QUuid::createUuid().toRfc4122();

    auto *server = new MobileRegistrationServer(this);
    const auto faceSlots = std::make_shared<QSemaphore>(1);
    const QByteArray secret = m_registrationSecret;

    struct LiveSession {
        QProcess *process = nullptr;
        QTimer *idleTimer = nullptr;
        QByteArray stdoutBuf;
        QByteArray queuedFrame;
        bool ready = false;
        bool busy = false;
        MobileRegistrationServer::Responder pendingRespond;

        void stop()
        {
            if (idleTimer) idleTimer->stop();
            if (process) {
                process->disconnect();
                process->kill();
                process->waitForFinished(500);
                process->deleteLater();
                process = nullptr;
            }
            stdoutBuf.clear();
            queuedFrame.clear();
            ready = false;
            busy = false;
            if (pendingRespond) {
                auto cb = std::move(pendingRespond);
                cb(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("实时识别已停止")}});
            }
        }
    };
    const auto liveSession = std::make_shared<LiveSession>();
    liveSession->idleTimer = new QTimer(server);
    liveSession->idleTimer->setSingleShot(true);
    connect(liveSession->idleTimer, &QTimer::timeout, server, [liveSession] { liveSession->stop(); });
    connect(server, &QObject::destroyed, [liveSession] { liveSession->stop(); });

    server->setRequestHandler([this, server, faceSlots, secret, liveSession](
                                  const QJsonObject &req,
                                  MobileRegistrationServer::Responder respond) {
        const QString op = req.value(QStringLiteral("op")).toString();
        if (op == QStringLiteral("get_config")) {
            respond(QJsonObject{
                {QStringLiteral("ok"), true},
                {QStringLiteral("prices"), remotePricesJson()},
                {QStringLiteral("classes"), QJsonArray::fromStringList(m_db.distinctClasses())}
            });
            return;
        }
        if (op == QStringLiteral("face_live")) {
            const QByteArray b64 = req.value(QStringLiteral("image")).toString().toLatin1();
            const auto jpg = QByteArray::fromBase64Encoding(b64, QByteArray::AbortOnBase64DecodingErrors);
            if (!jpg || jpg.decoded.size() < 3 || jpg.decoded.size() > 200 * 1024
                || !jpg.decoded.startsWith("\xff\xd8\xff")) {
                respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("画面无效")}});
                return;
            }
            const auto runtime = faceRuntime();
            if (!runtime.ready()) {
                respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("管理端尚未安装人脸识别组件")}});
                return;
            }
            if (liveSession->busy) {
                respond(QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("busy"), true}});
                return;
            }
            liveSession->idleTimer->start(20000);
            if (!liveSession->process || liveSession->process->state() == QProcess::NotRunning) {
                liveSession->stop();
                auto *proc = new QProcess(server);
                liveSession->process = proc;
                const QString database = m_dbPath;
                connect(proc, &QProcess::readyReadStandardOutput, server, [liveSession, database, secret] {
                    if (!liveSession->process) return;
                    liveSession->stdoutBuf.append(liveSession->process->readAllStandardOutput());
                    while (true) {
                        const qsizetype nl = liveSession->stdoutBuf.indexOf('\n');
                        if (nl < 0) break;
                        const QByteArray line = liveSession->stdoutBuf.left(nl).trimmed();
                        liveSession->stdoutBuf.remove(0, nl + 1);
                        if (line.isEmpty()) continue;
                        const auto obj = QJsonDocument::fromJson(line).object();
                        if (obj.value(QStringLiteral("ready")).toBool()) {
                            liveSession->ready = true;
                            if (!liveSession->queuedFrame.isEmpty() && liveSession->process) {
                                liveSession->process->write(liveSession->queuedFrame + '\n');
                                liveSession->queuedFrame.clear();
                            }
                            continue;
                        }
                        liveSession->busy = false;
                        if (!liveSession->pendingRespond) continue;
                        auto cb = std::move(liveSession->pendingRespond);
                        QJsonObject replyObj{
                            {QStringLiteral("ok"), true},
                            {QStringLiteral("boxes"), obj.value(QStringLiteral("boxes")).toArray()},
                            {QStringLiteral("matched"), false}
                        };
                        if (obj.contains(QStringLiteral("error")))
                            replyObj.insert(QStringLiteral("message"), obj.value(QStringLiteral("error")).toString());
                        const auto student = obj.value(QStringLiteral("student")).toObject();
                        if (student.value(QStringLiteral("id")).toInt() > 0) {
                            const QByteArray identity = QByteArray::number(student.value(QStringLiteral("id")).toInt())
                                + ':' + QByteArray::number(QDateTime::currentSecsSinceEpoch() + 600);
                            const QByteArray token = identity + ':' + sign(identity + database.toUtf8(), secret);
                            replyObj.insert(QStringLiteral("matched"), true);
                            replyObj.insert(QStringLiteral("name"), student.value(QStringLiteral("name")));
                            replyObj.insert(QStringLiteral("className"), student.value(QStringLiteral("class_name")));
                            replyObj.insert(QStringLiteral("department"), student.value(QStringLiteral("department")));
                            replyObj.insert(QStringLiteral("token"), QString::fromLatin1(token));
                        }
                        cb(replyObj);
                    }
                });
                connect(proc, &QProcess::finished, server, [liveSession] {
                    liveSession->ready = false;
                    liveSession->busy = false;
                    if (liveSession->pendingRespond) {
                        auto cb = std::move(liveSession->pendingRespond);
                        cb(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("实时识别进程已退出")}});
                    }
                });
                proc->start(runtime.python, runtime.arguments(database, QStringLiteral("live")));
                if (!proc->waitForStarted(2000)) {
                    liveSession->stop();
                    respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("管理端无法启动实时识别")}});
                    return;
                }
            }
            liveSession->busy = true;
            liveSession->pendingRespond = std::move(respond);
            if (liveSession->ready) {
                liveSession->process->write(b64 + '\n');
            } else {
                liveSession->queuedFrame = b64;
            }
            return;
        }
        if (op == QStringLiteral("face_match")) {
            const auto frames = req.value(QStringLiteral("frames")).toArray();
            const bool burst = !frames.isEmpty();
            QByteArray image;
            bool valid = false;
            if (burst) {
                valid = isValidBurstArray(frames);
                if (valid) image = QJsonDocument(frames).toJson(QJsonDocument::Compact);
            } else {
                const auto jpg = QByteArray::fromBase64Encoding(
                    req.value(QStringLiteral("image")).toString().toLatin1(),
                    QByteArray::AbortOnBase64DecodingErrors);
                valid = jpg && jpg.decoded.size() >= 3 && jpg.decoded.size() <= maxFacePhoto
                    && jpg.decoded.startsWith("\xff\xd8\xff");
                if (valid) image = jpg.decoded;
            }
            if (!valid) {
                respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("请重新拍摄照片")}});
                return;
            }
            const auto runtime = faceRuntime();
            if (!runtime.ready()) {
                respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("管理端尚未安装人脸识别组件")}});
                return;
            }
            if (!faceSlots->tryAcquire()) {
                respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("管理端正在识别，请稍后再试")}});
                return;
            }
            const QString database = m_dbPath;
            QtConcurrent::run([runtime, database, image, faceSlots, secret, burst] {
                return executeFaceMatch(runtime, database, image, faceSlots, secret, burst);
            }).then(this, [respond](const FaceMatchOutcome &outcome) {
                respond(outcome.body);
            });
            return;
        }
        if (op == QStringLiteral("submit_registration")) {
            respond(handleRemoteRegistration(req, mobileSource));
            return;
        }
        respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("未知操作")}});
    });

    const quint16 port = configuredPort("BADGE_MOBILE_PORT", MobileRegistrationServer::PreferredTcpPort);
    if (!server->start(m_slaveId.isEmpty() ? QStringLiteral("master") : m_slaveId,
                       QStringLiteral("胸卡管理端"), port)) {
        showTempStatus(server->lastError());
        server->deleteLater();
        return;
    }
    m_mobileRegistration = server;
}
