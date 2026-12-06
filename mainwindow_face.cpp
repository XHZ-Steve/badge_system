#include "mainwindow.h"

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
#include <QJsonArray>
#include <QLabel>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QPainter>
#include <QVBoxLayout>
#include <QVideoSink>
#include <memory>
#include <utility>
#include <QPushButton>
#include <QStandardPaths>
#include <QStatusBar>

namespace {
struct FaceRuntime {
    QString python;
    QString script;
    QDir models;
    bool ready() const
    {
        return !python.isEmpty() && QFileInfo(script).isFile()
            && models.exists(QStringLiteral("face_detection_yunet_2023mar.onnx"))
            && models.exists(QStringLiteral("face_recognition_sface_2021dec.onnx"));
    }
    QStringList arguments(const QString &database, const QString &mode) const
    {
        return {script, database, models.absolutePath(), mode};
    }
};

FaceRuntime faceRuntime()
{
    const QDir app(QCoreApplication::applicationDirPath());
    const QString script = app.filePath(QStringLiteral("tools/face_lookup.py"));
    const QDir models(app.filePath(QStringLiteral("face-models")));
#ifdef Q_OS_WIN
    QString python = app.filePath(QStringLiteral("face-runtime/Scripts/python.exe"));
#else
    QString python = app.filePath(QStringLiteral("face-runtime/bin/python"));
#endif
    if (!QFileInfo(python).isFile())
        python = QStandardPaths::findExecutable(QStringLiteral("python"));
    return {python, script, models};
}

class FacePreview final : public QWidget {
public:
    explicit FacePreview(QWidget *parent) : QWidget(parent) { setMinimumSize(480, 320); }
    QImage frame;
    QJsonArray boxes;
    bool matched = false;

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
        for (const auto &value : boxes) {
            const auto box = value.toArray();
            if (box.size() != 4) continue;
            painter.drawRoundedRect(QRectF(area.x() + area.width() * box[0].toDouble(),
                                           area.y() + area.height() * box[1].toDouble(),
                                           area.width() * box[2].toDouble(),
                                           area.height() * box[3].toDouble()), 6, 6);
        }
    }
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

void MainWindow::registerByFace()
{
    const QString title = QStringLiteral("人脸识别");
    // IDs from a local students.db must never be submitted to a different host.
    const auto isLocal = [](const QString &host) {
        const QHostAddress address(host);
        return host.isEmpty() || host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0
            || address.isLoopback() || QNetworkInterface::allAddresses().contains(address);
    };
    if (!m_netClient || !m_netClient->isReady() || m_slaveHost.isEmpty()
        || !isLocal(m_slaveHost) || (m_masterIpEdit && !isLocal(m_masterIpEdit->text().trimmed()))) {
        QMessageBox::information(this, title, QStringLiteral("请先连接本机管理端，再使用人脸登记。"));
        return;
    }
    const QString database = QDir(m_databaseDir).filePath(QStringLiteral("students.db"));
    if (!QFileInfo(database).isFile()) {
        QMessageBox::information(this, title, QStringLiteral("当前数据目录没有管理端人员库，请先关联人员照片。"));
        return;
    }
    const auto runtime = faceRuntime();
    if (!runtime.ready()) {
        QMessageBox::information(this, title, QStringLiteral("人脸识别组件尚未安装。请按人脸登记安装说明配置后重试。"));
        return;
    }
    const auto devices = QMediaDevices::videoInputs();
    if (devices.isEmpty()) {
        QMessageBox::information(this, title, QStringLiteral("没有检测到可用摄像头。"));
        return;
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
    auto *use = buttons->addButton(QStringLiteral("填入登记表"), QDialogButtonBox::AcceptRole);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    use->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(use, &QPushButton::clicked, &dialog, &QDialog::accept);

    QProcess process;
    QVideoSink sink;
    QCamera camera(devices.at(device->currentIndex()));
    QMediaCaptureSession capture;
    capture.setCamera(&camera);
    capture.setVideoSink(&sink);
    QElapsedTimer submitted;
    QTimer expiry;
    expiry.setSingleShot(true);
    Student student;
    int streak = 0;
    bool ready = false;
    bool inFlight = false;
    bool discardFrame = false;
    QByteArray output;
    auto clearMatch = [&] {
        student = {};
        streak = 0;
        preview->boxes = {};
        preview->matched = false;
        preview->update();
        use->setEnabled(false);
    };
    connect(device, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        clearMatch();
        expiry.stop();
        discardFrame = inFlight;
        preview->frame = {};
        camera.setCameraDevice(devices.at(index));
        status->setText(QStringLiteral("等待摄像头画面…"));
        camera.start();
    });
    connect(&expiry, &QTimer::timeout, &dialog, [&] {
        clearMatch();
        status->setText(QStringLiteral("等待最新画面…"));
    });
    connect(&camera, &QCamera::errorOccurred, &dialog, [&](QCamera::Error, const QString &message) {
        clearMatch();
        status->setText(message);
    });
    connect(&process, &QProcess::errorOccurred, &dialog, [&](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        status->setText(QStringLiteral("无法启动识别，请检查 Python 环境。"));
    });
    connect(&process, &QProcess::finished, &dialog, [&] {
        expiry.stop();
        ready = false;
        clearMatch();
        if (status->text().startsWith(QStringLiteral("正在")) || process.exitCode() != 0)
            status->setText(QStringLiteral("识别组件已退出，请检查本机配置。"));
    });
    connect(&process, &QProcess::readyReadStandardOutput, &dialog, [&] {
        output += process.readAllStandardOutput();
        qsizetype end;
        while ((end = output.indexOf('\n')) >= 0) {
            const auto reply = QJsonDocument::fromJson(output.left(end)).object();
            output.remove(0, end + 1);
            if (reply.value(QStringLiteral("ready")).toBool()) {
                ready = true;
                status->setText(QStringLiteral("请面向摄像头"));
                continue;
            }
            if (!ready) {
                status->setText(reply.value(QStringLiteral("error")).toString(
                    QStringLiteral("识别组件加载失败")));
                continue;
            }
            inFlight = false;
            if (std::exchange(discardFrame, false) || !submitted.isValid()
                || submitted.elapsed() > 1000) continue;
            expiry.start(850);
            preview->boxes = reply.value(QStringLiteral("boxes")).toArray();
            const auto match = reply.value(QStringLiteral("student")).toObject();
            const int id = match.value(QStringLiteral("id")).toInt();
            streak = id > 0 ? (student.id == id ? streak + 1 : 1) : 0;
            student.id = id;
            student.name = match.value(QStringLiteral("name")).toString();
            student.department = match.value(QStringLiteral("department")).toString();
            student.className = match.value(QStringLiteral("class_name")).toString();
            student.gender = match.value(QStringLiteral("gender")).toString();
            student.boarding = match.value(QStringLiteral("boarding")).toString();
            preview->matched = streak >= 2 && !student.name.isEmpty();
            preview->update();
            use->setEnabled(preview->matched);
            status->setText(id > 0
                ? QStringLiteral("%1 · %2 · %3").arg(student.name, student.department, student.className)
                : reply.value(QStringLiteral("error")).toString(QStringLiteral("请面向摄像头")));
        }
    });
    connect(&sink, &QVideoSink::videoFrameChanged, &dialog, [&](const QVideoFrame &frame) {
        const QImage image = frame.toImage();
        if (image.isNull()) return;
        preview->frame = image;
        preview->update();
        if (!ready || inFlight || (submitted.isValid() && submitted.elapsed() < 100)) return;
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        const QImage input = qMax(image.width(), image.height()) > 640
            ? image.scaled(640, 640, Qt::KeepAspectRatio, Qt::FastTransformation) : image;
        if (!input.save(&buffer, "JPEG", 80)) return;
        const QByteArray packet = jpeg.toBase64() + '\n';
        inFlight = process.write(packet) == packet.size();
        submitted.start();
    });
    process.start(runtime.python, runtime.arguments(database, QStringLiteral("live")));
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
    if (!accepted || !m_netClient || !m_netClient->isReady()
        || !isLocal(m_slaveHost)) return;
    m_regSearchTimer.stop();
    m_activeRegSearchId = 0;
    hideRegSuggestions();
    m_regMatches = {student};
    populateRegSuggestionList();
    onRegStudentPicked(0);
}
