#include "mainwindow.h"
#include "faceruntime.h"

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
        painter.drawImage(area, frame);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setClipRect(area);
        painter.setPen(QPen(matched ? QColor("#48df9a") : QColor("#62bfff"), 3));
        if (boxes.size() == 1) {
            painter.drawRoundedRect(QRectF(area.x() + area.width() * shownBox.x(),
                                           area.y() + area.height() * shownBox.y(),
                                           area.width() * shownBox.width(),
                                           area.height() * shownBox.height()), 6, 6);
            return;
        }
        for (const auto &value : boxes) {
            const auto box = value.toArray();
            if (box.size() != 4) continue;
            painter.drawRoundedRect(QRectF(area.x() + area.width() * box[0].toDouble(),
                                           area.y() + area.height() * box[1].toDouble(),
                                           area.width() * box[2].toDouble(),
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
    // IDs from a local students.db must never be submitted to a different host.
    if (!m_netClient || !m_netClient->isReady() || m_slaveHost.isEmpty()
        || !isLocalFaceHost(m_slaveHost) || (m_masterIpEdit && !isLocalFaceHost(m_masterIpEdit->text().trimmed()))) {
        QMessageBox::information(this, title, QStringLiteral("请先连接本机管理端，再使用人脸登记。"));
        return;
    }
    const Student student = recognizeCameraPhoto(QDir(m_databaseDir).filePath(QStringLiteral("students.db")), false);
    if (student.id <= 0 || !m_netClient || !m_netClient->isReady() || !isLocalFaceHost(m_slaveHost)) return;
    m_regSearchTimer.stop();
    m_activeRegSearchId = 0;
    hideRegSuggestions();
    m_regMatches = {student};
    populateRegSuggestionList();
    onRegStudentPicked(0);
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
    const QString title = printedPhoto ? QStringLiteral("照片识别") : QStringLiteral("人脸识别");
    const QString instruction = printedPhoto ? QStringLiteral("将照片对准摄像头，缓慢移动以避开反光")
                                            : QStringLiteral("请面向摄像头");
    if (!QFileInfo(database).isFile()) {
        QMessageBox::information(this, title, QStringLiteral("当前数据目录没有管理端人员库，请先关联人员照片。"));
        return {};
    }
    const auto runtime = faceRuntime();
    if (!runtime.ready()) {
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
    auto *still = buttons->addButton(QStringLiteral("拍照识别"), QDialogButtonBox::ActionRole);
    still->setEnabled(false);
    auto *use = buttons->addButton(printedPhoto ? QStringLiteral("选中制作") : QStringLiteral("填入登记表"),
                                   QDialogButtonBox::AcceptRole);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    use->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(use, &QPushButton::clicked, &dialog, &QDialog::accept);

    QProcess process;
    QVideoSink sink;
    QCamera camera(devices.at(device->currentIndex()));
    QImageCapture stillCapture;
    QMediaCaptureSession capture;
    capture.setCamera(&camera);
    capture.setVideoSink(&sink);
    capture.setImageCapture(&stillCapture);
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
    QImage stillImage;
    QImage capturedStill;
    QByteArray output;
    int captureRequest = -1;
    auto clearMatch = [&] {
        student = {};
        streak = 0;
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
        still->setEnabled(false);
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
        const int limit = printedPhoto ? 1280 : 960;
        const QImage input = qMax(image.width(), image.height()) > limit
            ? image.scaled(limit, limit, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
        if (!input.save(&buffer, "JPEG", printedPhoto ? 95 : 90)) return false;
        const QByteArray packet = jpeg.toBase64() + '\n';
        inFlight = process.write(packet) == packet.size();
        submitted.start();
        return inFlight;
    };
    auto updateStillButton = [&] {
        const bool canCapture = stillCapture.isReadyForCapture() || (printedPhoto && !preview->frame.isNull());
        still->setEnabled(ready && canCapture
                          && !waitingForStill && !stillInFlight);
    };
    connect(&stillCapture, &QImageCapture::readyForCaptureChanged, &dialog, updateStillButton);
    connect(still, &QPushButton::clicked, &dialog, [&] {
        const bool highResolution = stillCapture.isReadyForCapture();
        if (!highResolution && (!printedPhoto || preview->frame.isNull())) return;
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
    connect(&process, &QProcess::readyReadStandardOutput, &dialog, [&] {
        output += process.readAllStandardOutput();
        qsizetype end;
        while ((end = output.indexOf('\n')) >= 0) {
            const auto reply = QJsonDocument::fromJson(output.left(end)).object();
            output.remove(0, end + 1);
            if (reply.value(QStringLiteral("ready")).toBool()) {
                ready = true;
                showStatus(instruction);
                updateStillButton();
                continue;
            }
            if (!ready) {
                showStatus(reply.value(QStringLiteral("error")).toString(
                    QStringLiteral("识别组件加载失败")));
                continue;
            }
            inFlight = false;
            const bool fromStill = std::exchange(stillInFlight, false);
            updateStillButton();
            if (std::exchange(discardFrame, false)) {
                if (waitingForStill) sendStill();
                else stillImage = {};
                continue;
            }
            if (!submitted.isValid() || (!fromStill && submitted.elapsed() > (printedPhoto ? 2500 : 1800))) continue;
            expiry.start(fromStill ? 10000 : (printedPhoto ? 2600 : 1500));
            const auto boxes = reply.value(QStringLiteral("boxes")).toArray();
            const bool sameTrack = !fromStill
                && continuesFaceTrack(singleFaceBox(preview->boxes), singleFaceBox(boxes));
            preview->setBoxes(boxes, sameTrack);
            const auto match = reply.value(QStringLiteral("student")).toObject();
            const int id = match.value(QStringLiteral("id")).toInt();
            if (id <= 0 && sameTrack && student.id > 0 && !student.name.isEmpty()
                && (!printedPhoto || preview->matched)) {
                preview->matched = true;
                use->setEnabled(true);
                continue;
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
            if (preview->matched || (!printedPhoto && id > 0 && lastIdentity.isEmpty())) {
                lastIdentity = QStringLiteral("%1 · %2 · %3").arg(student.name, student.department, student.className);
                showStatus(lastIdentity);
            }
            else if (fromStill) {
                capturedStill = {};
                showStatus(reply.value(QStringLiteral("error")).toString(QStringLiteral("照片中未检测到人脸")));
            } else if (printedPhoto || lastIdentity.isEmpty())
                debounceStatus(preview->boxes.isEmpty() ? instruction
                    : preview->boxes.size() > 1 ? QStringLiteral("请让一人进入画面")
                    : reply.value(QStringLiteral("error")).toString(QStringLiteral("正在匹配，请保持正脸")));
        }
    });
    connect(&sink, &QVideoSink::videoFrameChanged, &dialog, [&](const QVideoFrame &frame) {
        const QImage image = frame.toImage();
        if (image.isNull() || holdStillResult) return;
        preview->frame = image;
        preview->update();
        if (printedPhoto) updateStillButton();
        if (!ready || waitingForStill || inFlight || (submitted.isValid() && submitted.elapsed() < (printedPhoto ? 220 : 100))) return;
        sendImage(image);
    });
    process.start(runtime.python, runtime.arguments(database,
        printedPhoto ? QStringLiteral("printed-photo") : QStringLiteral("live")));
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
