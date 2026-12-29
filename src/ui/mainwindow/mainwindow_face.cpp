#include "mainwindow.h"
#include "faceruntime.h"
#include "uikit.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QProcess>
#include <QProgressBar>
#include <QCamera>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QImageCapture>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QLabel>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QPainter>
#include <QVBoxLayout>
#include <QVideoSink>
#include <QVariantAnimation>
#include <memory>
#include <utility>
#include <QPushButton>
#include <QStandardPaths>
#include <QStatusBar>
#include <QUuid>

bool FaceRuntime::ready() const
{
    return !python.isEmpty() && QFileInfo(script).isFile()
        && models.exists(QStringLiteral("face_detection_yunet_2023mar.onnx"))
        && models.exists(QStringLiteral("face_recognition_sface_2021dec.onnx"));
}

QStringList FaceRuntime::arguments(const QString &database, const QString &mode) const
{
    return {script, database, models.absolutePath(), mode};
}

FaceRuntime faceRuntime()
{
    const QDir app(QCoreApplication::applicationDirPath());
    const QString script = app.filePath(QStringLiteral("tools/face_lookup.py"));
    const QDir models(app.filePath(QStringLiteral("face-models")));
#ifdef Q_OS_WIN
    QString python = app.filePath(QStringLiteral("face-runtime/python.exe"));
    if (!QFileInfo(python).isFile())
        python = app.filePath(QStringLiteral("face-runtime/Scripts/python.exe"));
#else
    QString python = app.filePath(QStringLiteral("face-runtime/bin/python"));
#endif
    if (!QFileInfo(python).isFile())
        python = QStandardPaths::findExecutable(QStringLiteral("python"));
    return {python, script, models};
}

namespace {
QRectF singleFaceBox(const QJsonArray &boxes)
{
    if (boxes.size() != 1) return {};
    const auto box = boxes.first().toArray();
    if (box.size() != 4) return {};
    return QRectF(box[0].toDouble(), box[1].toDouble(), box[2].toDouble(), box[3].toDouble());
}

bool continuesFaceTrack(const QRectF &previous, const QRectF &current)
{
    const QRectF overlap = previous.intersected(current);
    if (overlap.isEmpty()) return false;
    const qreal intersection = overlap.width() * overlap.height();
    const qreal combined = previous.width() * previous.height()
        + current.width() * current.height() - intersection;
    return intersection >= combined * 0.30;
}

class FacePreview final : public QWidget {
public:
    explicit FacePreview(QWidget *parent) : QWidget(parent)
    {
        setMinimumSize(480, 320);
        motion.setDuration(120);
        motion.setEasingCurve(QEasingCurve::OutCubic);
        connect(&motion, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            shownBox = value.toRectF();
            update();
        });
    }
    QImage frame;
    QJsonArray boxes;
    bool matched = false;
    void setBoxes(const QJsonArray &value, bool animate = true)
    {
        motion.stop();
        const QRectF target = singleFaceBox(value);
        if (!target.isEmpty()) {
            if (animate && boxes.size() == 1 && shownBox.intersects(target)) {
                motion.setStartValue(shownBox);
                motion.setEndValue(target);
                motion.start();
            } else shownBox = target;
        } else shownBox = {};
        boxes = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (frame.isNull()) return;
        const QSize size = frame.size().scaled(this->size(), Qt::KeepAspectRatio);
        const QRect area(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
        painter.save();
        painter.translate(area.left() + area.right() + 1, 0);
        painter.scale(-1.0, 1.0);
        painter.drawImage(area, frame);
        painter.restore();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setClipRect(area);
        painter.setPen(QPen(matched ? QColor("#48df9a") : QColor("#62bfff"), 3));
        if (boxes.size() == 1) {
            const qreal mx = 1.0 - shownBox.x() - shownBox.width();
            painter.drawRoundedRect(QRectF(area.x() + area.width() * mx,
                                           area.y() + area.height() * shownBox.y(),
                                           area.width() * shownBox.width(),
                                           area.height() * shownBox.height()), 6, 6);
            return;
        }
        for (const auto &value : boxes) {
            const auto box = value.toArray();
            if (box.size() != 4) continue;
            const qreal bw = box[2].toDouble();
            const qreal mx = 1.0 - box[0].toDouble() - bw;
            painter.drawRoundedRect(QRectF(area.x() + area.width() * mx,
                                           area.y() + area.height() * box[1].toDouble(),
                                           area.width() * bw,
                                           area.height() * box[3].toDouble()), 6, 6);
        }
    }
private:
    QVariantAnimation motion;
    QRectF shownBox;
};
} // namespace

void MainWindow::scheduleFaceIndex()
{
    if (m_role != 0 || qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")) return;
    m_faceIndexPending = true;
    if (m_faceIndexProcess) return;
    const auto runtime = faceRuntime();
    if (!runtime.ready() || !QFileInfo(m_dbPath).isFile()) return;
    m_faceIndexPending = false;
    auto *process = new QProcess(this);
    m_faceIndexProcess = process;
    auto *bar = new QProgressBar(statusBar());
    bar->setAccessibleName(QStringLiteral("人脸索引进度"));
    bar->setRange(0, 0);
    bar->setMinimumWidth(160);
    statusBar()->addPermanentWidget(bar);
    bar->hide();
    // Avoid flashing a progress indicator when all entries are already cached.
    QTimer::singleShot(200, process, [bar, process] {
        if (process->state() != QProcess::NotRunning) bar->show();
    });
    const auto completed = std::make_shared<bool>(false);
    connect(process, &QProcess::readyReadStandardOutput, bar, [process, bar, completed] {
        while (process->canReadLine()) {
            const auto reply = QJsonDocument::fromJson(process->readLine()).object();
            if (reply.contains(QStringLiteral("indexed"))) *completed = true;
            if (!reply.contains(QStringLiteral("progress"))) continue;
            const int total = reply.value(QStringLiteral("total")).toInt();
            const int done = reply.value(QStringLiteral("progress")).toInt();
            bar->setRange(0, qMax(1, total));
            bar->setValue(done);
            bar->setFormat(QStringLiteral("人脸索引 %1/%2").arg(done).arg(total));
            bar->setToolTip(QStringLiteral("复用 %1 · 重新处理 %2 · 跳过 %3")
                                .arg(reply.value(QStringLiteral("reused")).toInt())
                                .arg(reply.value(QStringLiteral("processed")).toInt())
                                .arg(reply.value(QStringLiteral("skipped")).toInt()));
        }
    });
    connect(process, &QProcess::readyReadStandardError, bar, [process] {
        process->readAllStandardError();
    });
    auto finished = [this, process, bar, completed] {
        if (m_faceIndexProcess != process) return;
        m_faceIndexProcess = nullptr;
        bar->hide();
        bar->deleteLater();
        process->deleteLater();
        if (m_faceIndexPending) scheduleFaceIndex();
        else if (!*completed && m_role == 0)
            showTempStatus(QStringLiteral("人脸索引更新失败，请检查识别组件和数据库目录权限。"));
    };
    connect(process, &QProcess::finished, this, finished);
    connect(process, &QProcess::errorOccurred, this, [finished](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finished();
    });
    process->start(runtime.python, runtime.arguments(m_dbPath, QStringLiteral("index")));
}

static bool isLocalFaceHost(const QString &host)
{
    const QHostAddress address(host);
    return host.isEmpty() || host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0
        || address.isLoopback() || QNetworkInterface::allAddresses().contains(address);
}

void MainWindow::registerByFace()
{
    const QString title = QStringLiteral("人脸识别");
    if (!m_netClient || !m_netClient->isReady()) {
        QMessageBox::information(this, title, QStringLiteral("请先连接管理端，再使用人脸登记。"));
        return;
    }
    const QString host = m_netClient->host();
    const quint16 port = m_netClient->port();
    const QString localDatabase = QDir(m_databaseDir).filePath(QStringLiteral("students.db"));
    const bool useLocal = isLocalFaceHost(host) && QFileInfo(localDatabase).isFile() && faceRuntime().ready();
    const Student student = recognizeCameraPhoto(useLocal ? localDatabase : QString(), false);
    if (student.id <= 0 || !m_netClient || !m_netClient->isReady()
        || m_netClient->host() != host || m_netClient->port() != port) return;
    m_regSearchTimer.stop();
    m_activeRegSearchId = 0;
    hideRegSuggestions();
    m_regMatches = {student};
    populateRegSuggestionList();
    onRegStudentPicked(0);
    showTempStatus(QStringLiteral("已通过人脸识别自动填入：%1").arg(student.name));
}

void MainWindow::handleRemoteFaceMatch(const QString &slaveId, const QJsonObject &message)
{
    const QString request = message.value(QStringLiteral("request")).toString();
    if (m_role != 0 || QUuid(request).isNull() || !m_netServer) return;
    const auto connection = m_netServer->slaveConnection(slaveId);
    const QString database = m_dbPath;
    const auto reply = [this, slaveId, connection, request, database](QJsonObject result) {
        if (!connection || m_role != 0 || database != m_dbPath || !m_netServer
            || m_netServer->slaveConnection(slaveId) != connection) return;
        result.insert(QStringLiteral("type"), TaskProto::typeId(TaskProto::Type::FaceMatchReply));
        result.insert(QStringLiteral("request"), request);
        m_netServer->pushToSlave(slaveId, result);
    };
    const auto fail = [&reply](const QString &error) { reply({{QStringLiteral("error"), error}}); };
    if (!connection) return;
    const QHostAddress peer = connection->peerAddress();
    bool localPeer = peer.isLoopback();
    for (const auto &interface : QNetworkInterface::allInterfaces()) {
        if (!interface.flags().testFlag(QNetworkInterface::IsUp)) continue;
        for (const auto &entry : interface.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && entry.prefixLength() > 0
                && peer.isInSubnet(entry.ip(), entry.prefixLength()))
                localPeer = true;
    }
    if (!localPeer) {
        fail(QStringLiteral("远程人脸识别仅对同一局域网开放"));
        return;
    }
    if (m_remoteFaceBusy) {
        fail(QStringLiteral("管理端正在识别，请稍候"));
        return;
    }
    const QString encoded = message.value(QStringLiteral("jpeg")).toString();
    if (encoded.size() > ((TaskProto::MAX_FACE_JPEG_BYTES + 2) / 3) * 4) {
        fail(QStringLiteral("识别照片过大"));
        return;
    }
    const auto jpeg = QByteArray::fromBase64Encoding(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    QBuffer image;
    if (jpeg) image.setData(jpeg.decoded);
    image.open(QIODevice::ReadOnly);
    QImageReader reader(&image, "jpeg");
    const QSize dimensions = reader.size();
    if (!jpeg || jpeg.decoded.size() > TaskProto::MAX_FACE_JPEG_BYTES || !dimensions.isValid()
        || dimensions.width() > 1280 || dimensions.height() > 1280) {
        fail(QStringLiteral("无法读取识别照片"));
        return;
    }
    const auto runtime = faceRuntime();
    if (!runtime.ready()) {
        fail(QStringLiteral("管理端尚未安装人脸识别组件"));
        return;
    }
    m_remoteFaceBusy = true;
    auto *worker = new QProcess(this);
    auto *timeout = new QTimer(worker);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, worker, [worker] {
        worker->setProperty("faceTimeout", true);
        worker->kill();
    });
    connect(worker, &QProcess::started, this, [worker, data = jpeg.decoded] {
        worker->write(data.toBase64() + '\n');
        worker->closeWriteChannel();
    });
    connect(worker, &QProcess::errorOccurred, this, [this, worker, reply](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        m_remoteFaceBusy = false;
        worker->deleteLater();
        reply({{QStringLiteral("error"), QStringLiteral("管理端无法启动识别组件")}});
    });
    connect(worker, &QProcess::finished, this, [this, worker, reply](int, QProcess::ExitStatus) {
        m_remoteFaceBusy = false;
        QJsonObject result;
        for (const auto &line : worker->readAllStandardOutput().split('\n')) {
            const auto object = QJsonDocument::fromJson(line).object();
            if (!object.isEmpty() && !object.value(QStringLiteral("ready")).toBool()) result = object;
        }
        if (result.isEmpty())
            result.insert(QStringLiteral("error"), worker->property("faceTimeout").toBool()
                ? QStringLiteral("管理端识别超时") : QStringLiteral("管理端识别组件未返回结果"));
        worker->deleteLater();
        reply(result);
    });
    timeout->start(5000);
    worker->start(runtime.python, runtime.arguments(database, QStringLiteral("live")));
}

void MainWindow::makeBadgeByPhoto()
{
    if (m_role != 0) return;
    const QString database = m_dbPath;
    scheduleFaceIndex();
    const Student match = recognizeCameraPhoto(database, true);
    if (match.id <= 0 || m_role != 0 || m_dbPath != database) return;
    const Student student = m_db.get(match.id);
    if (student.id <= 0 || student.photoPath != match.photoPath) {
        showTempStatus(QStringLiteral("人员档案已变更，请重新识别"));
        return;
    }
    selectRecognizedBadge(student);
}

Student MainWindow::recognizeCameraPhoto(const QString &database, bool printedPhoto)
{
    const bool remote = database.isEmpty();
    const QString title = printedPhoto ? QStringLiteral("照片识别") : QStringLiteral("人脸识别");
    const QString instruction = printedPhoto ? QStringLiteral("将照片对准摄像头，缓慢移动以避开反光")
                                            : QStringLiteral("请面向摄像头");
    if (!remote && !QFileInfo(database).isFile()) {
        QMessageBox::information(this, title, QStringLiteral("当前数据目录没有管理端人员库，请先关联人员照片。"));
        return {};
    }
    const auto runtime = remote ? FaceRuntime{} : faceRuntime();
    if (!remote && !runtime.ready()) {
        QMessageBox::information(this, title, QStringLiteral("人脸识别组件尚未安装。请按人脸登记安装说明配置后重试。"));
        return {};
    }
    const auto devices = QMediaDevices::videoInputs();
    if (devices.isEmpty()) {
        QMessageBox::information(this, title, QStringLiteral("没有检测到可用摄像头。"));
        return {};
    }

    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(720, 570);
    auto *layout = new QVBoxLayout(&dialog);
    auto *device = new QComboBox(&dialog);
    device->setAccessibleName(QStringLiteral("摄像头"));
    for (const auto &item : devices) device->addItem(item.description());
    const auto defaultDevice = QMediaDevices::defaultVideoInput();
    const int deviceIndex = devices.indexOf(defaultDevice);
    device->setCurrentIndex(qMax(0, deviceIndex));
    if (devices.size() > 1) layout->addWidget(device);
    else device->hide();
    auto *preview = new FacePreview(&dialog);
    layout->addWidget(preview, 1);
    auto *status = new QLabel(QStringLiteral("正在启动摄像头与识别…"), &dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    QPushButton *still = nullptr;
    if (printedPhoto) {
        still = buttons->addButton(QStringLiteral("拍照识别"), QDialogButtonBox::ActionRole);
        still->setEnabled(false);
    }
    auto *use = buttons->addButton(printedPhoto ? QStringLiteral("选中制作") : QStringLiteral("填入信息"),
                                   QDialogButtonBox::AcceptRole);
    UiKit::setButtonVariant(use, QStringLiteral("primary"));
    if (remote) {
        auto *remoteInfo = new QLabel(QStringLiteral("远程识别"));
        remoteInfo->setToolTip(QStringLiteral("摄像头抽样画面经未加密的局域网连接发送给 %1:%2")
                                  .arg(m_netClient->host()).arg(m_netClient->port()));
        auto *footer = new QHBoxLayout;
        footer->addWidget(remoteInfo);
        footer->addWidget(buttons, 1);
        layout->addLayout(footer);
    } else {
        layout->addWidget(buttons);
    }
    UiKit::polishDialog(&dialog);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    use->setEnabled(false);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(use, &QPushButton::clicked, &dialog, &QDialog::accept);

    QProcess process;
    QVideoSink sink;
    QCamera camera(devices.at(device->currentIndex()));
    QImageCapture stillCapture;
    QMediaCaptureSession capture;
    capture.setCamera(&camera);
    capture.setVideoSink(&sink);
    if (still) capture.setImageCapture(&stillCapture);
    QElapsedTimer submitted;
    QTimer expiry;
    expiry.setSingleShot(true);
    QTimer statusDelay;
    statusDelay.setSingleShot(true);
    QString pendingStatus;
    const auto showStatus = [&](const QString &message) {
        statusDelay.stop();
        pendingStatus.clear();
        if (status->text() != message) status->setText(message);
    };
    const auto debounceStatus = [&](const QString &message) {
        if (message == status->text()) {
            statusDelay.stop();
            pendingStatus.clear();
        } else if (pendingStatus != message) {
            pendingStatus = message;
            statusDelay.start(650);
        }
    };
    connect(&statusDelay, &QTimer::timeout, &dialog, [&] {
        const QString message = pendingStatus;
        showStatus(message);
    });
    Student student;
    QString lastIdentity;
    int streak = 0;
    bool ready = false;
    bool inFlight = false;
    bool discardFrame = false;
    bool waitingForStill = false;
    bool stillInFlight = false;
    bool holdStillResult = false;
    bool autoAcceptScheduled = false;
    QString remoteRequest;
    QTimer remoteTimeout;
    remoteTimeout.setSingleShot(true);
    QImage stillImage;
    QImage capturedStill;
    QByteArray output;
    int captureRequest = -1;
    auto clearMatch = [&] {
        student = {};
        streak = 0;
        autoAcceptScheduled = false;
        preview->setBoxes({});
        preview->matched = false;
        preview->update();
        use->setEnabled(false);
    };
    connect(device, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        clearMatch();
        expiry.stop();
        discardFrame = inFlight;
        waitingForStill = false;
        captureRequest = -1;
        holdStillResult = false;
        autoAcceptScheduled = false;
        stillImage = {};
        capturedStill = {};
        preview->frame = {};
        lastIdentity.clear();
        camera.setCameraDevice(devices.at(index));
        showStatus(QStringLiteral("等待摄像头画面…"));
        camera.start();
    });
    connect(&expiry, &QTimer::timeout, &dialog, [&] {
        holdStillResult = false;
        clearMatch();
        if (printedPhoto || lastIdentity.isEmpty()) debounceStatus(instruction);
    });
    connect(&camera, &QCamera::errorOccurred, &dialog, [&](QCamera::Error, const QString &message) {
        clearMatch();
        showStatus(message);
    });
    connect(&process, &QProcess::errorOccurred, &dialog, [&](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        showStatus(QStringLiteral("无法启动识别，请检查 Python 环境。"));
    });
    connect(&process, &QProcess::finished, &dialog, [&] {
        expiry.stop();
        ready = false;
        if (still) still->setEnabled(false);
        clearMatch();
        if (status->text().startsWith(QStringLiteral("正在")) || process.exitCode() != 0) {
            const auto error = process.readAllStandardError();
            if (error.contains("No Python at") || error.contains("Unable to create process"))
                showStatus(QStringLiteral("此识别环境依赖原电脑上的 Python，请使用新版便携包。"));
            else if (error.contains("DLL load failed") || error.contains("ModuleNotFoundError"))
                showStatus(QStringLiteral("人脸识别运行库缺失，请完整解压便携包。"));
            else
                showStatus(QStringLiteral("识别组件已退出，请检查运行库和模型文件。"));
        }
    });
    auto sendImage = [&](const QImage &image) {
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        const int limit = printedPhoto ? 1280 : remote ? 720 : 960;
        const QImage input = qMax(image.width(), image.height()) > limit
            ? image.scaled(limit, limit, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
        if (!input.save(&buffer, "JPEG", printedPhoto ? 95 : remote ? 80 : 90)) return false;
        if (remote) {
            remoteRequest = QUuid::createUuid().toString(QUuid::WithoutBraces);
            inFlight = m_netClient->requestFaceMatch(remoteRequest, jpeg);
            if (inFlight) remoteTimeout.start(6500);
        } else {
            const QByteArray packet = jpeg.toBase64() + '\n';
            inFlight = process.write(packet) == packet.size();
        }
        submitted.start();
        return inFlight;
    };
    auto updateStillButton = [&] {
        if (!still) return;
        const bool canCapture = stillCapture.isReadyForCapture() || !preview->frame.isNull();
        still->setEnabled(ready && canCapture
                          && !waitingForStill && !stillInFlight);
    };
    connect(&stillCapture, &QImageCapture::readyForCaptureChanged, &dialog, updateStillButton);
    if (still) connect(still, &QPushButton::clicked, &dialog, [&] {
        const bool highResolution = stillCapture.isReadyForCapture();
        if (!highResolution && preview->frame.isNull()) return;
        clearMatch();
        expiry.stop();
        holdStillResult = false;
        lastIdentity.clear();
        waitingForStill = true;
        discardFrame = inFlight;
        updateStillButton();
        showStatus(QStringLiteral("正在拍照识别…"));
        if (!highResolution) {
            waitingForStill = false;
            capturedStill = preview->frame;
            stillInFlight = sendImage(capturedStill);
            updateStillButton();
            if (!stillInFlight) showStatus(QStringLiteral("无法读取摄像头画面，请重试"));
            return;
        }
        captureRequest = stillCapture.capture();
        if (captureRequest < 0) {
            waitingForStill = false;
            updateStillButton();
            showStatus(QStringLiteral("拍摄失败，请重试"));
        }
    });
    auto sendStill = [&] {
        if (inFlight || stillImage.isNull()) return;
        waitingForStill = false;
        capturedStill = std::exchange(stillImage, QImage{});
        stillInFlight = sendImage(capturedStill);
        updateStillButton();
        if (!stillInFlight) showStatus(QStringLiteral("无法读取拍摄结果，请重试"));
    };
    connect(&stillCapture, &QImageCapture::imageCaptured, &dialog, [&](int request, const QImage &image) {
        if (!waitingForStill || request != captureRequest) return;
        captureRequest = -1;
        stillImage = image;
        sendStill();
    });
    connect(&stillCapture, &QImageCapture::errorOccurred, &dialog,
            [&](int request, QImageCapture::Error, const QString &message) {
        if (request != captureRequest) return;
        captureRequest = -1;
        waitingForStill = false;
        updateStillButton();
        showStatus(message);
    });
    const auto handleReply = [&](const QJsonObject &reply) {
        if (reply.value(QStringLiteral("ready")).toBool()) {
            ready = true;
            showStatus(instruction);
            updateStillButton();
            return;
        }
        if (!ready) {
            showStatus(reply.value(QStringLiteral("error")).toString(
                QStringLiteral("识别组件加载失败")));
            return;
        }
        inFlight = false;
        const bool fromStill = std::exchange(stillInFlight, false);
        updateStillButton();
        if (autoAcceptScheduled) return;
        if (std::exchange(discardFrame, false)) {
            if (waitingForStill) sendStill();
            else stillImage = {};
            return;
        }
        if (!submitted.isValid() || (!remote && !fromStill && submitted.elapsed() > (printedPhoto ? 2500 : 1800))) return;
        expiry.start(fromStill ? 10000 : remote ? 5000 : (printedPhoto ? 2600 : 1500));
        const auto boxes = reply.value(QStringLiteral("boxes")).toArray();
        const bool sameTrack = !fromStill
            && continuesFaceTrack(singleFaceBox(preview->boxes), singleFaceBox(boxes));
        preview->setBoxes(boxes, sameTrack);
        const auto match = reply.value(QStringLiteral("student")).toObject();
        const int id = match.value(QStringLiteral("id")).toInt();
        const auto scheduleAutoAccept = [&] {
            if (printedPhoto || autoAcceptScheduled || student.id <= 0 || student.name.isEmpty())
                return;
            autoAcceptScheduled = true;
            expiry.start(2500);
            lastIdentity = QStringLiteral("%1 · %2 · %3").arg(student.name, student.department, student.className);
            showStatus(QStringLiteral("已识别：%1，正在自动填入…").arg(lastIdentity));
            QTimer::singleShot(320, &dialog, [&] {
                if (dialog.isVisible() && autoAcceptScheduled && preview->matched && student.id > 0)
                    dialog.accept();
            });
        };
        if (id <= 0 && sameTrack && student.id > 0 && !student.name.isEmpty()
            && (!printedPhoto || preview->matched)) {
            preview->matched = true;
            use->setEnabled(true);
            scheduleAutoAccept();
            return;
        }
        streak = id > 0 ? (fromStill ? 2 : sameTrack && student.id == id ? qMin(2, streak + 1) : 1) : 0;
        student.id = id;
        student.name = match.value(QStringLiteral("name")).toString();
        student.department = match.value(QStringLiteral("department")).toString();
        student.className = match.value(QStringLiteral("class_name")).toString();
        student.gender = match.value(QStringLiteral("gender")).toString();
        student.boarding = match.value(QStringLiteral("boarding")).toString();
        student.photoPath = match.value(QStringLiteral("photo_path")).toString();
        preview->matched = streak >= 2 && !student.name.isEmpty();
        if (fromStill && preview->matched) {
            holdStillResult = true;
            preview->frame = std::exchange(capturedStill, QImage{});
        }
        preview->update();
        use->setEnabled(preview->matched);
        if (!printedPhoto && preview->matched && student.id > 0) {
            scheduleAutoAccept();
            return;
        }
        if (preview->matched || (!printedPhoto && id > 0 && lastIdentity.isEmpty())) {
            lastIdentity = QStringLiteral("%1 · %2 · %3").arg(student.name, student.department, student.className);
            showStatus(lastIdentity);
        }
        else if (fromStill) {
            capturedStill = {};
            showStatus(reply.value(QStringLiteral("error")).toString(QStringLiteral("照片中未检测到人脸")));
        } else if (remote || printedPhoto || lastIdentity.isEmpty())
            debounceStatus(preview->boxes.isEmpty() ? reply.value(QStringLiteral("error")).toString(instruction)
                : preview->boxes.size() > 1 ? QStringLiteral("请让一人进入画面")
                : reply.value(QStringLiteral("error")).toString(QStringLiteral("正在匹配，请保持正脸")));
    };
    connect(&process, &QProcess::readyReadStandardOutput, &dialog, [&] {
        output += process.readAllStandardOutput();
        qsizetype end;
        while ((end = output.indexOf('\n')) >= 0) {
            handleReply(QJsonDocument::fromJson(output.left(end)).object());
            output.remove(0, end + 1);
        }
    });
    connect(&sink, &QVideoSink::videoFrameChanged, &dialog, [&](const QVideoFrame &frame) {
        const QImage image = frame.toImage();
        if (image.isNull() || holdStillResult) return;
        preview->frame = image;
        preview->update();
        if (printedPhoto) updateStillButton();
        if (autoAcceptScheduled || !ready || waitingForStill || inFlight || (submitted.isValid() && submitted.elapsed() < (remote ? 500 : printedPhoto ? 220 : 100))) return;
        sendImage(image);
    });
    if (remote) {
        ready = true;
        showStatus(instruction);
        connect(m_netClient, &NetClient::messageReceived, &dialog, [&](const QJsonObject &reply) {
            if (!inFlight || TaskProto::messageType(reply) != TaskProto::Type::FaceMatchReply
                || reply.value(QStringLiteral("request")).toString() != remoteRequest) return;
            remoteTimeout.stop();
            handleReply(reply);
        });
        connect(m_netClient, &NetClient::readyChanged, &dialog, [&](bool connected) {
            if (connected) return;
            clearMatch();
            showTempStatus(QStringLiteral("管理端连接断开，远程识别已结束"));
            dialog.reject();
        });
        connect(&remoteTimeout, &QTimer::timeout, &dialog, [&] {
            ready = false;
            inFlight = false;
            clearMatch();
            updateStillButton();
            showStatus(QStringLiteral("管理端未回复，请确认两端已更新后重新打开识别"));
        });
    } else {
        process.start(runtime.python, runtime.arguments(database,
            printedPhoto ? QStringLiteral("printed-photo") : QStringLiteral("live")));
    }
    camera.start();
    const int result = dialog.exec();
    const bool accepted = result == QDialog::Accepted && use->isEnabled() && expiry.isActive();
    disconnect(&process, nullptr, &dialog, nullptr);
    disconnect(&sink, nullptr, &dialog, nullptr);
    disconnect(&camera, nullptr, &dialog, nullptr);
    camera.stop();
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(500);
    }
    return accepted ? student : Student{};
}
