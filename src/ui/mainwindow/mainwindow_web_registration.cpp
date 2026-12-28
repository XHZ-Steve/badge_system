#include "mainwindow.h"
#include "faceruntime.h"
#include "mobileregistrationserver.h"
#include "registrationqrlink.h"
#include "networkaddresses.h"

#include <QFile>
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QMessageAuthenticationCode>
#include <QSaveFile>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QUuid>
#include <QHttpServer>
#include <QHttpServerConfiguration>
#include <QHttpServerRequest>
#include <QHttpServerResponse>
#include <QHttpHeaders>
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
#include <QTimer>
#include <QtConcurrentRun>
#include <QFuture>
#include <memory>

namespace {
using Code = QHttpServerResponse::StatusCode;
constexpr qsizetype maxFacePhoto = 512 * 1024;
const auto webSource = QStringLiteral("网页登记");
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

QHttpServerResponse reply(const QString &message, Code code = Code::Ok)
{
    return QHttpServerResponse(QJsonObject{{QStringLiteral("message"), message}}, code);
}

quint16 configuredPort(const char *variable, quint16 fallback)
{
    bool ok = false;
    const int port = qEnvironmentVariableIntValue(variable, &ok);
    return ok && port > 0 && port <= 65535 ? quint16(port) : fallback;
}
}

void MainWindow::updateWebRegistration()
{
    updateMobileRegistration();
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
    if (m_registrationSecret.isEmpty())
        m_registrationSecret = QUuid::createUuid().toRfc4122() + QUuid::createUuid().toRfc4122();
    const auto webPort = configuredPort("BADGE_WEB_PORT", 17894);
    const auto redirectPort = configuredPort("BADGE_WEB_REDIRECT_PORT", 17895);
    auto *server = new QHttpServer(this);
    QTcpServer *listener = new QTcpServer(server);
    const QDir tlsDir(QDir(m_databaseDir).filePath(QStringLiteral("web-tls")));
    const auto certificates = QSslCertificate::fromPath(tlsDir.filePath(QStringLiteral("certificate.pem")));
    QFile keyFile(tlsDir.filePath(QStringLiteral("key.pem")));
    const auto now = QDateTime::currentDateTimeUtc();
    const bool certificateCurrent = !certificates.isEmpty()
        && certificates.first().effectiveDate() <= now && certificates.first().expiryDate() >= now;
    bool secure = false;
    if (QSslSocket::supportsSsl() && certificateCurrent && keyFile.open(QIODevice::ReadOnly)) {
        const QSslKey key(&keyFile, QSsl::Rsa);
        if (!key.isNull()) {
            auto *tls = new QSslServer(server);
            auto configuration = QSslConfiguration::defaultConfiguration();
            configuration.setLocalCertificateChain(certificates);
            configuration.setPrivateKey(key);
            configuration.setProtocol(QSsl::TlsV1_2OrLater);
            tls->setSslConfiguration(configuration);
            delete listener;
            listener = tls;
            secure = true;
        }
    }
    QList<std::pair<QHostAddress, int>> subnets{{QHostAddress::LocalHost, 32}};
    QStringList addresses{QStringLiteral("127.0.0.1")};
    QList<QUrl> links;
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
    config.setMaximumBodySize(740 * 1024);
    config.setRateLimitPerSecond(5);
    server->setConfiguration(config);
    auto allowedHost = [addresses](const QHttpServerRequest &req) {
        const QString host = QString::fromLatin1(req.value("Host"));
        return addresses.contains(host.section(QLatin1Char(':'), 0, 0));
    };
    server->route("/", QHttpServerRequest::Method::Get, [allowedHost, secure](const QHttpServerRequest &req) {
        if (!allowedHost(req)) return QHttpServerResponse(Code::Forbidden);
        if (!secure && !req.remoteAddress().isLoopback()) {
            return QHttpServerResponse("text/html; charset=utf-8", QByteArray(
                "<!doctype html><html lang='zh-CN'><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>网页登记</title><main style='max-width:34rem;margin:12vh auto;padding:0 1rem;font:1rem system-ui'>"
                "<h1>网页登记需要 HTTPS</h1><p>已连接到管理端。请联系管理员配置并信任局域网 HTTPS 证书，"
                "然后打开管理端显示的 HTTPS 登记地址。</p></main></html>"));
        }
        QFile html(QStringLiteral(":/resources/web-registration.html"));
        if (!html.open(QIODevice::ReadOnly)) return QHttpServerResponse(Code::InternalServerError);
        return QHttpServerResponse("text/html; charset=utf-8", html.readAll());
    });
    const auto faceSlots = std::make_shared<QSemaphore>(1);
    const QByteArray secret = m_registrationSecret;
    server->route("/prices", QHttpServerRequest::Method::Get, [this, allowedHost](const QHttpServerRequest &req) {
        if (!allowedHost(req)) return QHttpServerResponse(Code::Forbidden);
        return QHttpServerResponse(remotePricesJson());
    });
    server->route("/classes", QHttpServerRequest::Method::Get, [this, allowedHost](const QHttpServerRequest &req) {
        if (!allowedHost(req)) return QHttpServerResponse(Code::Forbidden);
        return QHttpServerResponse(QJsonArray::fromStringList(m_db.distinctClasses()));
    });
    server->route("/face-match", QHttpServerRequest::Method::Post,
                  [this, allowedHost, faceSlots, secret, secure](const QHttpServerRequest &req) -> QFuture<QHttpServerResponse> {
        if (!allowedHost(req) || req.value("X-Badge-Registration") != "1")
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("请求来源无效"), Code::Forbidden));
        if (!secure && !req.remoteAddress().isLoopback())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("请使用 HTTPS 登记地址"), Code::Forbidden));
        const QByteArray image = req.body();
        const bool burst = req.value("Content-Type") == "application/json";
        bool valid = image.size() >= 3 && image.size() <= maxFacePhoto
            && req.value("Content-Type") == "image/jpeg" && image.startsWith("\xff\xd8\xff");
        if (burst) valid = isValidBurstArray(QJsonDocument::fromJson(image).array());
        if (!valid)
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("请重新拍摄照片"), Code::BadRequest));
        const auto runtime = faceRuntime();
        if (!runtime.ready())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("管理端尚未安装人脸识别组件"), Code::ServiceUnavailable));
        if (!faceSlots->tryAcquire())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("管理端正在识别，请稍后再试"), Code::ServiceUnavailable));
        const auto database = m_dbPath;
        return QtConcurrent::run([runtime, database, image, faceSlots, secret, burst] {
            const auto outcome = executeFaceMatch(runtime, database, image, faceSlots, secret, burst);
            return QHttpServerResponse(outcome.body, static_cast<Code>(outcome.statusCode));
        });
    });
    server->route("/registration", QHttpServerRequest::Method::Post,
                  [this, allowedHost, secure](const QHttpServerRequest &req) {
        if (!allowedHost(req) || req.value("X-Badge-Registration") != "1")
            return reply(QStringLiteral("请求来源无效"), Code::Forbidden);
        if (!secure && !req.remoteAddress().isLoopback())
            return reply(QStringLiteral("请使用 HTTPS 登记地址"), Code::Forbidden);
        int statusCode = 201;
        const auto body = handleRemoteRegistration(QJsonDocument::fromJson(req.body()).object(), webSource, &statusCode);
        return QHttpServerResponse(body, static_cast<Code>(statusCode));
    });
    if (!listener->listen(QHostAddress::AnyIPv4, webPort) || !server->bind(listener)) {
        delete server;
        m_webRegistrationLink->setRegistrationLinks(QStringLiteral("网页登记端口 %1 无法监听").arg(webPort));
    } else {
        m_webRegistration = server;
        const QStringList lan = localIpv4Addresses();
        const auto certified = secure ? certificates.first().subjectAlternativeNames().values(QSsl::IpAddressEntry)
                                      : QList<QString>{};
        const QStringList displayAddresses = secure ? addresses : lan;
        for (const auto &address : displayAddresses) {
            if (secure) {
                if (QHostAddress(address).isLoopback() || !certified.contains(address)) continue;
            }
            const auto url = QStringLiteral("%1://%2:%3/").arg(secure ? QStringLiteral("https") : QStringLiteral("http"), address).arg(webPort);
            links.append(QUrl(url));
        }
        QString hint = QStringLiteral("网页登记（HTTPS）");
        QStringList unmatched;
        for (const auto &address : lan)
            if (!certified.contains(address)) unmatched.append(address);
        if (!secure) {
            hint = !QSslSocket::supportsSsl() ? QStringLiteral("网页登记 · HTTPS 运行库不可用")
                : !certificates.isEmpty() && !certificateCurrent ? QStringLiteral("网页登记 · HTTPS 证书已过期或尚未生效")
                : QStringLiteral("网页登记 · 未配置有效 HTTPS 证书");
            if (!links.isEmpty()) hint += QStringLiteral("（HTTP 仅供检查连通）");
        } else if (links.isEmpty()) {
            hint = QStringLiteral("网页登记 · HTTPS 证书未覆盖当前局域网 IP");
        }
        const bool lanRegistration = secure && !links.isEmpty();
        const QString setupHint = !lanRegistration && !lan.isEmpty()
            ? QStringLiteral("　为 %1 配置 HTTPS 后可用手机登记").arg(unmatched.join(QStringLiteral("、")))
            : !lanRegistration && lan.isEmpty() ? QStringLiteral("　未检测到局域网 IP") : QString();
        if (links.isEmpty() && (!secure || certified.contains(QStringLiteral("127.0.0.1")))) {
            links.append(QUrl(QStringLiteral("%1://127.0.0.1:%2/")
                        .arg(secure ? QStringLiteral("https") : QStringLiteral("http")).arg(webPort)));
        }
        QString redirectHint;
        if (secure) {
            auto *redirect = new QHttpServer(server);
            auto *http = new QTcpServer(redirect);
            auto redirectConfig = config;
            redirectConfig.setMaximumBodySize(4096);
            redirect->setConfiguration(redirectConfig);
            redirect->route("/", QHttpServerRequest::Method::Get, [addresses, certified, webPort](const QHttpServerRequest &req) {
                const auto host = QString::fromLatin1(req.value("Host")).section(QLatin1Char(':'), 0, 0);
                if (!addresses.contains(host) || !certified.contains(host))
                    return QHttpServerResponse(Code::Forbidden);
                QHttpHeaders headers;
                headers.append(QHttpHeaders::WellKnownHeader::Location,
                               QStringLiteral("https://%1:%2/").arg(host).arg(webPort).toLatin1());
                QHttpServerResponse response(Code::TemporaryRedirect);
                response.setHeaders(std::move(headers));
                return response;
            });
            if (http->listen(QHostAddress::AnyIPv4, redirectPort) && redirect->bind(http))
                redirectHint = QStringLiteral("　HTTP 跳转端口 %1").arg(redirectPort);
            else {
                delete redirect;
                redirectHint = QStringLiteral("　HTTP 跳转端口 %1 无法监听").arg(redirectPort);
            }
        }
        m_webRegistrationLink->setRegistrationLinks(hint, links, setupHint + redirectHint, lanRegistration);
    }
    m_webRegistrationLink->show();
}

void MainWindow::confirmWebRegistrationPayment()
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
        if (task.studentId == student.id
            && (task.source == webSource || task.source == mobileSource)) {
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
    showTempStatus(source == mobileSource ? QStringLiteral("已收到手机登记") : QStringLiteral("已收到网页登记"));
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
