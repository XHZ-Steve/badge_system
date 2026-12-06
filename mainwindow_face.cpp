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
#include <QProgressDialog>
#include <QPushButton>
#include <QStandardPaths>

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
    if (python.isEmpty() || !QFileInfo(script).isFile()
        || !models.exists(QStringLiteral("face_detection_yunet_2023mar.onnx"))
        || !models.exists(QStringLiteral("face_recognition_sface_2021dec.onnx"))) {
        QMessageBox::information(this, title, QStringLiteral("人脸识别组件尚未安装。请按人脸登记安装说明配置后重试。"));
        return;
    }

    QImage image = captureCameraImage(QStringLiteral("拍摄正脸"), QStringLiteral("识别"));
    if (image.isNull()) return;
    if (qMax(image.width(), image.height()) > 960)
        image = image.scaled(960, 960, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "JPEG", 90)) {
        QMessageBox::warning(this, title, QStringLiteral("无法读取拍摄结果，请重拍。"));
        return;
    }

    QProgressDialog progress(QStringLiteral("正在更新照片索引并识别…"), QStringLiteral("取消"),
                             0, 0, this);
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(250);
    QProcess process;
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&process, &QProcess::started, &progress, [&] {
        process.write(data);
        process.closeWriteChannel();
    });
    connect(&process, &QProcess::finished, &progress, &QDialog::accept);
    connect(&process, &QProcess::errorOccurred, &progress, [&](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) progress.accept();
    });
    connect(&timeout, &QTimer::timeout, &progress, &QDialog::accept);
    QTimer::singleShot(0, &progress, [&] {
        timeout.start(600000);
        process.start(python, {script, database, models.absolutePath()});
    });
    const int result = progress.exec();
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(1000);
    }
    if (result != QDialog::Accepted || progress.wasCanceled()) return;
    if (!timeout.isActive()) {
        QMessageBox::warning(this, title, QStringLiteral("人脸索引更新超时，请检查照片目录后重试。"));
        return;
    }
    const QJsonObject reply = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    const QJsonObject match = reply.value(QStringLiteral("student")).toObject();
    Student student;
    student.id = match.value(QStringLiteral("id")).toInt();
    student.name = match.value(QStringLiteral("name")).toString();
    student.department = match.value(QStringLiteral("department")).toString();
    student.className = match.value(QStringLiteral("class_name")).toString();
    student.gender = match.value(QStringLiteral("gender")).toString();
    student.boarding = match.value(QStringLiteral("boarding")).toString();
    if (student.id <= 0 || student.name.trimmed().isEmpty()) {
        QMessageBox::information(this, title, reply.value(QStringLiteral("error")).toString(
            QStringLiteral("无法启动识别，请检查 Python 和 OpenCV 安装。")));
        return;
    }
    QMessageBox confirm(QMessageBox::Question, title,
                        QStringLiteral("使用此人员档案？\n\n%1\n%2 · %3")
                            .arg(student.name, student.department, student.className),
                        QMessageBox::Cancel, this);
    confirm.setTextFormat(Qt::PlainText);
    const auto *use = confirm.addButton(QStringLiteral("填入登记表"), QMessageBox::AcceptRole);
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.exec();
    if (confirm.clickedButton() != use) return;
    m_regSearchTimer.stop();
    m_activeRegSearchId = 0;
    hideRegSuggestions();
    m_regMatches = {student};
    populateRegSuggestionList();
    onRegStudentPicked(0);
}
