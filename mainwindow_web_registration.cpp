#include "mainwindow.h"
#include "faceruntime.h"

#include <QFile>
#include <QHttpServer>
#include <QHttpServerConfiguration>
#include <QHttpServerRequest>
#include <QHttpServerResponse>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QSemaphore>
#include <QNetworkInterface>
#include <QSqlQuery>
#include <QTableWidget>
#include <QTcpServer>
#include <QtConcurrentRun>
#include <QFuture>
#include <memory>

namespace {
using Code = QHttpServerResponse::StatusCode;
constexpr quint16 webPort = 17894;
constexpr qsizetype maxFacePhoto = 512 * 1024;
const auto webSource = QStringLiteral("网页登记");
const auto pendingPayment = QStringLiteral("待付款");

QHttpServerResponse reply(const QString &message, Code code = Code::Ok)
{
    return QHttpServerResponse(QJsonObject{{QStringLiteral("message"), message}}, code);
}
}

void MainWindow::updateWebRegistration()
{
    if (!m_webRegistrationLink) return;
    const bool enabled = m_role == 0 && m_netServer && m_netServer->isListening()
        && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH");
    if (!enabled) {
        delete m_webRegistration;
        m_webRegistration = nullptr;
        m_webRegistrationLink->hide();
        return;
    }
    if (m_webRegistration) return;
    auto *server = new QHttpServer(this);
    auto *listener = new QTcpServer(server);
    QList<std::pair<QHostAddress, int>> subnets{{QHostAddress::LocalHost, 32}};
    QStringList addresses{QStringLiteral("127.0.0.1")};
    QStringList links;
    for (const auto &interface : QNetworkInterface::allInterfaces()) {
        if (!(interface.flags() & QNetworkInterface::IsUp)
            || (interface.flags() & QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : interface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.prefixLength() <= 0)
                continue;
            subnets.append({entry.ip(), entry.prefixLength()});
            addresses.append(entry.ip().toString());
        }
    }
    QHttpServerConfiguration config;
    config.setWhitelist(subnets);
    config.setMaximumBodySize(maxFacePhoto);
    config.setRateLimitPerSecond(5);
    server->setConfiguration(config);
    auto allowedHost = [addresses](const QHttpServerRequest &req) {
        const QString host = QString::fromLatin1(req.value("Host"));
        return addresses.contains(host.section(QLatin1Char(':'), 0, 0));
    };
    server->route("/", QHttpServerRequest::Method::Get, [allowedHost](const QHttpServerRequest &req) {
        if (!allowedHost(req)) return QHttpServerResponse(Code::Forbidden);
        QFile html(QStringLiteral(":/resources/web-registration.html"));
        if (!html.open(QIODevice::ReadOnly)) return QHttpServerResponse(Code::InternalServerError);
        return QHttpServerResponse("text/html; charset=utf-8", html.readAll());
    });
    const auto faceSlots = std::make_shared<QSemaphore>(1);
    server->route("/face-match", QHttpServerRequest::Method::Post,
                  [this, allowedHost, faceSlots](const QHttpServerRequest &req) -> QFuture<QHttpServerResponse> {
        if (!allowedHost(req) || req.value("X-Badge-Registration") != "1")
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("请求来源无效"), Code::Forbidden));
        const QByteArray image = req.body();
        if (image.size() < 3 || image.size() > maxFacePhoto
            || req.value("Content-Type") != "image/jpeg" || !image.startsWith("\xff\xd8\xff"))
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("请重新拍摄照片"), Code::BadRequest));
        const auto runtime = faceRuntime();
        if (!runtime.ready())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("管理端尚未安装人脸识别组件"), Code::ServiceUnavailable));
        if (!faceSlots->tryAcquire())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("管理端正在识别，请稍后再试"), Code::ServiceUnavailable));
        const auto database = m_dbPath;
        return QtConcurrent::run([runtime, database, image, faceSlots] {
            const QSemaphoreReleaser release(*faceSlots);
            QProcess process;
            process.start(runtime.python, runtime.arguments(database, QStringLiteral("web")));
            if (!process.waitForStarted(2000))
                return reply(QStringLiteral("管理端无法启动识别组件"), Code::ServiceUnavailable);
            process.write(image);
            process.closeWriteChannel();
            if (!process.waitForFinished(8000)) {
                process.kill();
                process.waitForFinished(1000);
                return reply(QStringLiteral("识别超时，请重试"), Code::ServiceUnavailable);
            }
            const auto result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
            const auto student = result.value(QStringLiteral("student")).toObject();
            if (student.value(QStringLiteral("id")).toInt() <= 0)
                return reply(result.value(QStringLiteral("error")).toString(QStringLiteral("未能识别人脸")), Code::BadRequest);
            return QHttpServerResponse(QJsonObject{
                {QStringLiteral("name"), student.value(QStringLiteral("name"))},
                {QStringLiteral("className"), student.value(QStringLiteral("class_name"))},
                {QStringLiteral("department"), student.value(QStringLiteral("department"))}
            });
        });
    });
    server->route("/registration", QHttpServerRequest::Method::Post,
                  [this, allowedHost](const QHttpServerRequest &req) {
        if (!allowedHost(req) || req.value("X-Badge-Registration") != "1")
            return reply(QStringLiteral("请求来源无效"), Code::Forbidden);
        if (req.body().size() > 4096)
            return reply(QStringLiteral("登记内容过长"), Code::BadRequest);
        const auto fields = QJsonDocument::fromJson(req.body()).object();
        const auto name = fields.value(QStringLiteral("name")).toString().trimmed();
        const auto className = fields.value(QStringLiteral("className")).toString().trimmed();
        const auto department = fields.value(QStringLiteral("department")).toString().trimmed();
        const auto note = fields.value(QStringLiteral("note")).toString().trimmed();
        if (name.isEmpty() || name.size() > 60 || className.isEmpty() || className.size() > 80
            || department.size() > 80 || note.size() > 200)
            return reply(QStringLiteral("请检查姓名、班级和备注"), Code::BadRequest);
        QVector<Student> candidates;
        for (const auto &student : m_db.findStudentsByName(name)) {
            if (student.className == className && (department.isEmpty() || department == student.department))
                candidates.append(student);
        }
        if (candidates.size() != 1)
            return reply(QStringLiteral("无法确认唯一档案，请核对姓名、班级和专业部"), Code::BadRequest);
        const auto &student = candidates.first();
        for (const auto &task : m_db.printTasks(pendingPayment)) {
            if (task.studentId == student.id && task.source == webSource)
                return reply(QStringLiteral("已有待付款登记，请到管理端确认。"));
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
        for (const auto &option : {QStringLiteral("卡壳"), QStringLiteral("挂绳"), QStringLiteral("打印照片")})
            if (fields.value(QStringLiteral("accessories")).toArray().contains(option))
                task.accessories.append(option);
        task.amountCents = paymentAmountCents(task.accessories);
        task.reason = QStringLiteral("损坏或丢失");
        task.remark = note;
        task.status = pendingPayment;
        task.source = webSource;
        task.submittedAt = TaskProto::nowString();
        if (!m_db.upsertPrintTask(task))
            return reply(QStringLiteral("登记保存失败，请稍后重试"), Code::InternalServerError);
        refreshPrintTasks();
        logOperation(webSource, task.name);
        return reply(QStringLiteral("登记已提交，请到管理端确认付款。"), Code::Created);
    });
    if (!listener->listen(QHostAddress::AnyIPv4, webPort) || !server->bind(listener)) {
        delete server;
        m_webRegistrationLink->setText(QStringLiteral("网页登记端口 %1 无法监听").arg(webPort));
    } else {
        m_webRegistration = server;
        for (const auto &address : addresses) {
            const auto url = QStringLiteral("http://%1:%2/").arg(address).arg(webPort);
            links.append(QStringLiteral("<a href=\"%1\">%1</a>").arg(url));
        }
        m_webRegistrationLink->setText(QStringLiteral("网页登记　%1").arg(links.join(QStringLiteral("　"))));
    }
    m_webRegistrationLink->show();
}

void MainWindow::confirmWebRegistrationPayment()
{
    if (m_role != 0 || !m_taskTable) return;
    const auto *item = m_taskTable->item(m_taskTable->currentRow(), 1);
    if (!item) return;
    auto task = m_db.printTask(item->data(Qt::UserRole).toString());
    if (task.status != pendingPayment || task.source != webSource) {
        showTempStatus(QStringLiteral("请选择一条待付款的网页登记"));
        return;
    }
    if (showPaymentDialog(task) != 1) return;
    task = m_db.printTask(task.taskKey);
    if (m_role != 0 || task.status != pendingPayment || task.source != webSource) return;
    if (m_db.get(task.studentId).id <= 0) {
        QMessageBox::warning(this, webSource, QStringLiteral("人员档案已不存在，请核对登记记录。"));
        return;
    }
    QSqlQuery update(m_db.database());
    update.prepare(QStringLiteral("UPDATE print_tasks SET paid=1, status=? WHERE task_key=? AND status=? AND source=?"));
    update.addBindValue(QStringLiteral("待打印"));
    update.addBindValue(task.taskKey);
    update.addBindValue(pendingPayment);
    update.addBindValue(webSource);
    if (!update.exec() || update.numRowsAffected() != 1) {
        QMessageBox::warning(this, webSource, QStringLiteral("付款状态保存失败"));
        return;
    }
    logOperation(QStringLiteral("确认网页登记付款"), task.name);
    refreshPrintTasks();
}
