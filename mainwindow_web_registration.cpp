#include "mainwindow.h"
#include "faceruntime.h"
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
#include <QtConcurrentRun>
#include <QFuture>
#include <memory>

namespace {
using Code = QHttpServerResponse::StatusCode;
constexpr qsizetype maxFacePhoto = 512 * 1024;
const auto webSource = QStringLiteral("网页登记");
const auto pendingPayment = QStringLiteral("待付款");

QHttpServerResponse reply(const QString &message, Code code = Code::Ok)
{
    return QHttpServerResponse(QJsonObject{{QStringLiteral("message"), message}}, code);
}

QByteArray sign(const QByteArray &payload, const QByteArray &secret)
{
    return QMessageAuthenticationCode::hash(payload, secret, QCryptographicHash::Sha256).toHex();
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
    const QByteArray secret = QUuid::createUuid().toRfc4122() + QUuid::createUuid().toRfc4122();
    server->route("/prices", QHttpServerRequest::Method::Get, [this, allowedHost](const QHttpServerRequest &req) {
        if (!allowedHost(req)) return QHttpServerResponse(Code::Forbidden);
        return QHttpServerResponse(QJsonObject{{QStringLiteral("card"), m_cardPriceCents},
            {QStringLiteral("shell"), m_shellPriceCents}, {QStringLiteral("rope"), m_ropePriceCents},
            {QStringLiteral("photo"), m_photoPriceCents}});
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
        if (burst) {
            const auto frames = QJsonDocument::fromJson(image).array();
            valid = frames.size() == 3 || frames.size() == 5;
            const qsizetype frameLimit = frames.size() == 5 ? 100 * 1024 : 170 * 1024;
            for (const auto &frame : frames) {
                const auto jpg = QByteArray::fromBase64Encoding(frame.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
                valid = valid && jpg && jpg.decoded.size() <= frameLimit && jpg.decoded.startsWith("\xff\xd8\xff");
            }
        }
        if (!valid)
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("请重新拍摄照片"), Code::BadRequest));
        const auto runtime = faceRuntime();
        if (!runtime.ready())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("管理端尚未安装人脸识别组件"), Code::ServiceUnavailable));
        if (!faceSlots->tryAcquire())
            return QtFuture::makeReadyValueFuture(reply(QStringLiteral("管理端正在识别，请稍后再试"), Code::ServiceUnavailable));
        const auto database = m_dbPath;
        return QtConcurrent::run([runtime, database, image, faceSlots, secret, burst] {
            const QSemaphoreReleaser release(*faceSlots);
            QProcess process;
            process.start(runtime.python, runtime.arguments(database, burst ? QStringLiteral("web-burst") : QStringLiteral("web")));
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
                return QHttpServerResponse(QJsonObject{
                    {QStringLiteral("message"), result.value(QStringLiteral("error")).toString(QStringLiteral("未能识别人脸"))},
                    {QStringLiteral("retry"), result.value(QStringLiteral("retry")).toBool()}
                }, Code::BadRequest);
            const QByteArray identity = QByteArray::number(student.value(QStringLiteral("id")).toInt())
                + ':' + QByteArray::number(QDateTime::currentSecsSinceEpoch() + 600);
            const QByteArray token = identity + ':' + sign(identity + database.toUtf8(), secret);
            return QHttpServerResponse(QJsonObject{
                {QStringLiteral("name"), student.value(QStringLiteral("name"))},
                {QStringLiteral("className"), student.value(QStringLiteral("class_name"))},
                {QStringLiteral("department"), student.value(QStringLiteral("department"))},
                {QStringLiteral("token"), QString::fromLatin1(token)}
            });
        });
    });
    server->route("/registration", QHttpServerRequest::Method::Post,
                  [this, allowedHost, secret, secure](const QHttpServerRequest &req) {
        if (!allowedHost(req) || req.value("X-Badge-Registration") != "1")
            return reply(QStringLiteral("请求来源无效"), Code::Forbidden);
        if (!secure && !req.remoteAddress().isLoopback())
            return reply(QStringLiteral("请使用 HTTPS 登记地址"), Code::Forbidden);
        const auto fields = QJsonDocument::fromJson(req.body()).object();
        const auto token = fields.value(QStringLiteral("token")).toString().toLatin1().split(':');
        if (token.size() != 3 || token[1].toLongLong() < QDateTime::currentSecsSinceEpoch()
            || token[2] != sign(token[0] + ':' + token[1] + m_dbPath.toUtf8(), secret))
            return reply(QStringLiteral("识别已过期，请重新识别人脸"), Code::BadRequest);
        const auto student = m_db.get(token[0].toInt());
        if (student.id <= 0) return reply(QStringLiteral("人员档案已不存在"), Code::BadRequest);
        const auto note = fields.value(QStringLiteral("note")).toString().trimmed();
        const auto reason = fields.value(QStringLiteral("reason")).toString();
        const bool boardingChange = reason == QStringLiteral("更改住宿/走读");
        const bool classChange = reason == QStringLiteral("更换班级");
        if (note.size() > 200 || (!boardingChange && !classChange && reason != QStringLiteral("损坏或丢失")))
            return reply(QStringLiteral("请检查登记原因和备注"), Code::BadRequest);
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
        task.reason = reason;
        if (boardingChange) {
            task.boarding = fields.value(QStringLiteral("boarding")).toString();
            if (task.boarding == student.boarding || (task.boarding != QStringLiteral("走读")
                && task.boarding != QStringLiteral("住宿")))
                return reply(QStringLiteral("请选择变更后的住宿类型"), Code::BadRequest);
        }
        if (classChange) {
            task.className = fields.value(QStringLiteral("newClass")).toString().trimmed();
            if (task.className == student.className || !m_db.distinctClasses().contains(task.className))
                return reply(QStringLiteral("请输入人员库中已有的新班级"), Code::BadRequest);
            const auto departments = m_db.distinctDepartments();
            QStringList matches;
            for (const auto &department : departments)
                if (m_db.distinctClasses(department).contains(task.className)) matches.append(department);
            if (matches.size() == 1) task.department = matches.first();
            else if (!matches.contains(student.department))
                return reply(QStringLiteral("新班级对应多个专业部，请到管理端登记"), Code::BadRequest);
        }
        if (boardingChange || classChange) {
            const auto proof = QByteArray::fromBase64Encoding(
                fields.value(QStringLiteral("proof")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
            if (!proof || proof.decoded.size() > maxFacePhoto)
                return reply(QStringLiteral("请拍摄有效的证明照片"), Code::BadRequest);
            QBuffer input;
            input.setData(proof.decoded);
            input.open(QIODevice::ReadOnly);
            QImageReader reader(&input, "jpeg");
            const auto size = reader.size();
            if (!size.isValid() || size.width() > 1600 || size.height() > 1600 || reader.read().isNull())
                return reply(QStringLiteral("请拍摄有效的证明照片"), Code::BadRequest);
            QDir dir(m_databaseDir);
            if (!dir.mkpath(QStringLiteral(".proofs")))
                return reply(QStringLiteral("无法创建证明目录"), Code::InternalServerError);
            task.proofPath = dir.filePath(QStringLiteral(".proofs/%1.jpg").arg(task.taskKey));
            QSaveFile file(task.proofPath);
            if (!file.open(QIODevice::WriteOnly) || file.write(proof.decoded) != proof.decoded.size() || !file.commit())
                return reply(QStringLiteral("证明保存失败"), Code::InternalServerError);
        }
        task.remark = note;
        task.status = pendingPayment;
        task.source = webSource;
        task.submittedAt = TaskProto::nowString();
        if (!m_db.upsertPrintTask(task)) {
            if (!task.proofPath.isEmpty()) QFile::remove(task.proofPath);
            return reply(QStringLiteral("登记保存失败，请稍后重试"), Code::InternalServerError);
        }
        refreshPrintTasks();
        logOperation(webSource, task.name);
        showTempStatus(QStringLiteral("已收到网页登记"));
        return reply(QStringLiteral("登记已提交，请到管理端确认付款。"), Code::Created);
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
