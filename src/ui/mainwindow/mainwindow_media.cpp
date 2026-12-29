#include "mainwindow.h"
#include "uikit.h"

#include <QApplication>
#include <QBuffer>
#include <QCamera>
#include <QCameraDevice>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImageCapture>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegion>
#include <QScreen>
#include <QStackedWidget>
#include <QTableWidgetItem>
#include <QToolTip>
#include <QUuid>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>
#include <QtConcurrent/QtConcurrentRun>

namespace {

class MirroredCameraPreview final : public QWidget
{
public:
    explicit MirroredCameraPreview(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumSize(720, 460);
    }

    void setFrame(const QImage &frame)
    {
        m_frame = frame;
        update();
    }

    void clear()
    {
        m_frame = {};
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (m_frame.isNull()) return;
        const QSize size = m_frame.size().scaled(this->size(), Qt::KeepAspectRatio);
        const QRect area(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
        painter.save();
        painter.translate(area.left() + area.right() + 1, 0);
        painter.scale(-1.0, 1.0);
        painter.drawImage(area, m_frame);
        painter.restore();
    }

private:
    QImage m_frame;
};

} // namespace

void MainWindow::showPhotoHoverPreview(const QString &path, const QPoint &globalPos)
{
    if (!m_photoHoverPreview) return;
    const QString normalizedPath = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    const QString pathKey = normalizedPath.toLower();
#else
    const QString pathKey = normalizedPath;
#endif
    const QString cacheKey = QStringLiteral("%1|%2").arg(pathKey).arg(m_photoHoverWidth);
    m_photoHoverGlobalPos = globalPos;
    positionPhotoHoverPreview(globalPos);

    if (const QImage *cached = m_photoHoverCache.object(cacheKey)) {
        m_photoHoverPath = normalizedPath;
        m_photoHoverRequestedKey = cacheKey;
        m_photoHoverLoadTimer.stop();
        displayPhotoHoverImage(cacheKey, *cached);
        return;
    }

    // 鼠标在同一个单元格内移动时只更新浮窗位置，不反复重启解码。
    if (m_photoHoverRequestedKey == cacheKey) return;
    m_photoHoverPath = normalizedPath;
    m_photoHoverRequestedKey = cacheKey;
    m_photoHoverRenderedKey.clear();
    m_photoHoverPreview->hide(); // 不让上一张照片短暂冒充当前悬停项。
    m_photoHoverLoadTimer.start(45); // 快速掠过多行时只读取最后停留的照片。
}

void MainWindow::startPhotoHoverLoad()
{
    if (!m_photoHoverLoadWatcher || m_photoHoverRequestedKey.isEmpty()) return;
    if (m_photoHoverLoadWatcher->isRunning()) return; // 串行解码，避免磁盘和线程池拥塞。
    if (const QImage *cached = m_photoHoverCache.object(m_photoHoverRequestedKey)) {
        displayPhotoHoverImage(m_photoHoverRequestedKey, *cached);
        return;
    }

    const QString path = m_photoHoverPath;
    const int width = m_photoHoverWidth;
    m_photoHoverLoadingKey = m_photoHoverRequestedKey;
    m_photoHoverLoadWatcher->setFuture(QtConcurrent::run([path, width] {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QSize target(width, qRound(width * 1.25));
        const QSize sourceSize = reader.size();
        if (sourceSize.isValid()) {
            const QSize decodeSize = sourceSize.scaled(target, Qt::KeepAspectRatio);
            if (decodeSize.width() < sourceSize.width() || decodeSize.height() < sourceSize.height())
                reader.setScaledSize(decodeSize); // JPEG 等格式直接按预览尺寸解码，避免先读巨幅原图。
        }
        QImage image = reader.read();
        if (!image.isNull()
            && (image.width() > target.width() || image.height() > target.height()))
            image = image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    }));
}

void MainWindow::displayPhotoHoverImage(const QString &cacheKey, const QImage &image)
{
    if (!m_photoHoverPreview || image.isNull() || cacheKey != m_photoHoverRequestedKey) return;
    if (m_photoHoverRenderedKey != cacheKey) {
        m_photoHoverPreview->setPixmap(QPixmap::fromImage(image));
        m_photoHoverPreview->adjustSize();
        m_photoHoverRenderedKey = cacheKey;
    }
    positionPhotoHoverPreview(m_photoHoverGlobalPos);
    if (!m_photoHoverPreview->isVisible()) m_photoHoverPreview->show();
    m_photoHoverPreview->raise();
}

void MainWindow::positionPhotoHoverPreview(const QPoint &globalPos)
{
    if (!m_photoHoverPreview) return;
    QPoint position = globalPos + QPoint(18, 18);
    if (QScreen *screen = QGuiApplication::screenAt(globalPos)) {
        const QRect available = screen->availableGeometry();
        if (position.x() + m_photoHoverPreview->width() > available.right())
            position.setX(globalPos.x() - m_photoHoverPreview->width() - 18);
        if (position.y() + m_photoHoverPreview->height() > available.bottom())
            position.setY(globalPos.y() - m_photoHoverPreview->height() - 18);
        position.setX(qMax(available.left(), position.x()));
        position.setY(qMax(available.top(), position.y()));
    }
    m_photoHoverPreview->move(position);
}

void MainWindow::updatePhotoHoverTarget(QTableWidgetItem *item, const QPoint &globalPos)
{
    m_photoHoverGlobalPos = globalPos;
    if (item == m_hoveredPhotoItem) {
        setPhotoHoverUnderline(QApplication::keyboardModifiers().testFlag(Qt::ControlModifier));
        return;
    }
    setPhotoHoverUnderline(false);
    m_hoveredPhotoItem = item;
    setPhotoHoverUnderline(QApplication::keyboardModifiers().testFlag(Qt::ControlModifier));
    QToolTip::hideText();
    m_photoHoverHintTimer.stop();
    if (m_hoveredPhotoItem) m_photoHoverHintTimer.start(1000);
}

void MainWindow::setPhotoHoverUnderline(bool underline)
{
    if (!m_hoveredPhotoItem) return;
    QFont font = m_hoveredPhotoItem->font();
    font.setUnderline(underline);
    m_hoveredPhotoItem->setFont(font);
}

void MainWindow::hidePhotoHoverPreview()
{
    setPhotoHoverUnderline(false);
    m_hoveredPhotoItem = nullptr;
    m_photoHoverHintTimer.stop();
    QToolTip::hideText();
    if (m_photoHoverPreview) m_photoHoverPreview->hide();
    m_photoHoverLoadTimer.stop();
    m_photoHoverPath.clear();
    m_photoHoverRequestedKey.clear();
    m_photoHoverRenderedKey.clear();
}

QImage MainWindow::captureCameraImage(const QString &title, const QString &acceptText)
{
    const QList<QCameraDevice> devices = QMediaDevices::videoInputs();
    if (devices.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("本地摄像头"),
                                 QStringLiteral("没有检测到可用摄像头。请连接摄像头并允许 Windows 相机权限后重试。"));
        return {};
    }

    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(820, 650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(QStringLiteral("摄像头:")));
    auto *deviceCombo = new QComboBox;
    for (const QCameraDevice &device : devices)
        deviceCombo->addItem(device.description());
    top->addWidget(deviceCombo, 1);
    auto *stateLabel = new QLabel(QStringLiteral("正在启动摄像头…"));
    UiKit::setTone(stateLabel, QStringLiteral("muted"));
    top->addWidget(stateLabel);
    layout->addLayout(top);

    auto *stack = new QStackedWidget;
    auto *videoPreview = new MirroredCameraPreview;
    auto *photoPreview = new QLabel;
    photoPreview->setMinimumSize(720, 460);
    photoPreview->setAlignment(Qt::AlignCenter);
    UiKit::setRole(photoPreview, QStringLiteral("canvas"));
    stack->addWidget(videoPreview);
    stack->addWidget(photoPreview);
    layout->addWidget(stack, 1);

    auto *buttons = new QHBoxLayout;
    auto *captureButton = new QPushButton(QStringLiteral("拍摄"));
    auto *retryButton = new QPushButton(QStringLiteral("重拍"));
    auto *useButton = new QPushButton(acceptText);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"));
    captureButton->setEnabled(false);
    captureButton->setFixedSize(88, 88);
    captureButton->setMask(QRegion(captureButton->rect(), QRegion::Ellipse));
    captureButton->setToolTip(QStringLiteral("拍摄"));
    captureButton->setAccessibleName(QStringLiteral("拍摄照片"));
    captureButton->setCursor(Qt::PointingHandCursor);
    captureButton->setStyleSheet(QStringLiteral(
        "QPushButton{color:white;font-size:15px;font-weight:700;"
        "border:6px solid rgba(255,255,255,225);border-radius:44px;"
        "background:#007acc;padding:0;}"
        "QPushButton:hover{background:#118ad8;border-color:#ffffff;}"
        "QPushButton:pressed{background:#0062a3;border-width:9px;}"
        "QPushButton:disabled{color:rgba(255,255,255,165);background:#8997a6;"
        "border-color:rgba(255,255,255,110);}"));
    retryButton->setEnabled(false);
    useButton->setEnabled(false);
    UiKit::setButtonVariant(useButton, QStringLiteral("primary"));
    buttons->addWidget(retryButton);
    buttons->addStretch(1);
    buttons->addWidget(captureButton, 0, Qt::AlignCenter);
    buttons->addStretch(1);
    buttons->addWidget(cancelButton);
    buttons->addWidget(useButton);
    layout->addLayout(buttons);
    UiKit::polishDialog(&dialog);

    QMediaCaptureSession session(&dialog);
    QImageCapture imageCapture(&dialog);
    QVideoSink videoSink(&dialog);
    session.setVideoSink(&videoSink);
    session.setImageCapture(&imageCapture);
    QCamera *camera = nullptr;
    QImage capturedImage;

    connect(&videoSink, &QVideoSink::videoFrameChanged, &dialog,
            [stack, videoPreview](const QVideoFrame &frame) {
        if (stack->currentWidget() != videoPreview) return;
        const QImage image = frame.toImage();
        if (!image.isNull()) videoPreview->setFrame(image);
    });

    const auto startCamera = [&](int index) {
        if (camera) {
            camera->stop();
            session.setCamera(nullptr);
            camera->deleteLater();
        }
        capturedImage = QImage();
        videoPreview->clear();
        stack->setCurrentWidget(videoPreview);
        retryButton->setEnabled(false);
        useButton->setEnabled(false);
        captureButton->setEnabled(false);
        stateLabel->setText(QStringLiteral("正在启动摄像头…"));
        camera = new QCamera(devices.at(qBound(0, index, devices.size() - 1)), &dialog);
        session.setCamera(camera);
        connect(camera, &QCamera::errorOccurred, &dialog,
                [stateLabel](QCamera::Error, const QString &message) {
            stateLabel->setText(QStringLiteral("摄像头错误：%1").arg(message));
        });
        camera->start();
    };

    connect(&imageCapture, &QImageCapture::readyForCaptureChanged, &dialog,
            [captureButton, stateLabel](bool ready) {
        captureButton->setEnabled(ready);
        if (ready) stateLabel->setText(QStringLiteral("摄像头已就绪"));
    });
    connect(&imageCapture, &QImageCapture::imageCaptured, &dialog,
            [&](int, const QImage &image) {
        capturedImage = image;
        if (camera) camera->stop();
        photoPreview->setPixmap(QPixmap::fromImage(image).scaled(
            photoPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        stack->setCurrentWidget(photoPreview);
        stateLabel->setText(QStringLiteral("已拍摄，请确认清晰度"));
        captureButton->setEnabled(false);
        retryButton->setEnabled(true);
        useButton->setEnabled(true);
    });
    connect(&imageCapture, &QImageCapture::errorOccurred, &dialog,
            [stateLabel](int, QImageCapture::Error, const QString &message) {
        stateLabel->setText(QStringLiteral("拍摄失败：%1").arg(message));
    });
    connect(captureButton, &QPushButton::clicked, &dialog, [&] {
        if (imageCapture.isReadyForCapture()) imageCapture.capture();
    });
    connect(retryButton, &QPushButton::clicked, &dialog, [&] {
        startCamera(deviceCombo->currentIndex());
    });
    connect(deviceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            &dialog, startCamera);
    connect(useButton, &QPushButton::clicked, &dialog, [&] {
        if (!capturedImage.isNull()) dialog.accept();
    });
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);

    startCamera(0);
    if (dialog.exec() != QDialog::Accepted || capturedImage.isNull()) {
        if (camera) camera->stop();
        return {};
    }
    if (camera) camera->stop();
    return capturedImage;
}

void MainWindow::captureProofWithCamera()
{
    const QImage capturedImage = captureCameraImage(QStringLiteral("拍摄证明图片"),
                                                   QStringLiteral("使用照片"));
    if (capturedImage.isNull()) return;
    QImage normalized = capturedImage;
    if (normalized.width() > 1600 || normalized.height() > 1600)
        normalized = normalized.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray encoded;
    for (int quality : {84, 76, 68, 60, 52}) {
        encoded.clear();
        QBuffer buffer(&encoded);
        buffer.open(QIODevice::WriteOnly);
        if (normalized.save(&buffer, "JPG", quality) && encoded.size() <= 550 * 1024) break;
    }
    if (encoded.isEmpty() || encoded.size() > 550 * 1024) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("拍摄图片压缩后仍然过大，请调整摄像头分辨率后重试。"));
        return;
    }
    QDir proofDirectory(m_databaseDir);
    if (!proofDirectory.mkpath(QStringLiteral(".proof-inbox"))) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("无法创建证明图片收件目录。"));
        return;
    }
    const QString target = proofDirectory.filePath(QStringLiteral(".proof-inbox/camera-%1.jpg")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(encoded) != encoded.size()) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("无法保存摄像头照片：%1").arg(target));
        return;
    }
    file.close();
    deleteManagedProofImage(m_regProofEdit->text());
    m_regProofEdit->setText(QDir::cleanPath(target));
    showTempStatus(QStringLiteral("已拍摄并填入证明图片"));
}
