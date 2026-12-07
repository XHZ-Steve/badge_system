#include "registrationqrlink.h"
#include "registrationqrprintdialog.h"

#include <QContextMenuEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QKeyEvent>
#include <QMenu>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QVBoxLayout>
#include <utility>

RegistrationQrLink::RegistrationQrLink(QWidget *parent)
    : QLabel(parent), m_popup(new QFrame(this, Qt::Tool | Qt::FramelessWindowHint)),
      m_image(new QLabel), m_address(new QLabel)
{
    setTextFormat(Qt::RichText);
    setTextInteractionFlags(Qt::TextBrowserInteraction);
    setMouseTracking(true);
    setWordWrap(true);

    m_popup->setObjectName(QStringLiteral("registrationQrPopup"));
    m_popup->setAttribute(Qt::WA_ShowWithoutActivating);
    m_popup->setAutoFillBackground(true);
    m_popup->setFrameShape(QFrame::StyledPanel);
    m_popup->setStyleSheet(QStringLiteral(
        "QFrame#registrationQrPopup { background-color: palette(window); border: 1px solid palette(mid); }"));
    auto *content = new QVBoxLayout(m_popup);
    content->setContentsMargins(12, 12, 12, 12);
    content->setSpacing(8);
    m_image->setAlignment(Qt::AlignCenter);
    m_image->setAccessibleName(QStringLiteral("网页登记二维码"));
    content->addWidget(m_image);
    m_address->setTextFormat(Qt::PlainText);
    m_address->setAlignment(Qt::AlignCenter);
    content->addWidget(m_address);
    auto *actions = new QHBoxLayout;
    auto *printButton = new QPushButton(QStringLiteral("打印二维码"));
    auto *exportButton = new QPushButton(QStringLiteral("导出 PNG"));
    actions->addWidget(printButton, 1);
    actions->addWidget(exportButton, 1);
    content->addLayout(actions);
    connect(printButton, &QPushButton::clicked, this, &RegistrationQrLink::printCode);
    connect(exportButton, &QPushButton::clicked, this, &RegistrationQrLink::exportCode);
    for (auto *widget : {static_cast<QWidget *>(m_popup), static_cast<QWidget *>(printButton),
                         static_cast<QWidget *>(exportButton)})
        widget->installEventFilter(this);

    m_openTimer.setSingleShot(true);
    m_openTimer.setInterval(220);
    m_closeTimer.setSingleShot(true);
    m_closeTimer.setInterval(300);
    connect(&m_openTimer, &QTimer::timeout, this, [this] {
        if (!m_hovered.isEmpty()) showCode(m_hovered, QCursor::pos());
    });
    connect(&m_closeTimer, &QTimer::timeout, this, [this] {
        if (!m_popup->geometry().contains(QCursor::pos())) m_popup->hide();
    });
    connect(this, &QLabel::linkHovered, this, [this](const QString &link) {
        m_hovered = QUrl(link);
        m_openTimer.stop();
        if (m_urls.contains(m_hovered)) {
            m_closeTimer.stop();
            if (!m_popup->isVisible() || m_displayed != m_hovered) m_openTimer.start();
        } else if (m_popup->isVisible()) {
            m_closeTimer.start();
        }
    });
    connect(this, &QLabel::linkActivated, this, [this](const QString &link) {
        m_openTimer.stop();
        m_popup->hide();
        QDesktopServices::openUrl(QUrl(link));
    });
}

void RegistrationQrLink::setRegistrationLinks(const QString &prefix, const QList<QUrl> &urls,
                                              const QString &suffix, bool enableQr)
{
    m_openTimer.stop();
    m_closeTimer.stop();
    m_popup->hide();
    m_hovered.clear();
    m_urls.clear();
    QStringList links;
    for (const auto &url : urls) {
        const QHostAddress address(url.host());
        if (enableQr && !address.isNull() && !address.isLoopback()) m_urls.append(url);
        const QString text = url.toString().toHtmlEscaped();
        links.append(QStringLiteral("<a href=\"%1\">%1</a>").arg(text));
    }
    setText(prefix.toHtmlEscaped() + (links.isEmpty() ? QString() : QStringLiteral("　") + links.join(QStringLiteral("　")))
            + suffix.toHtmlEscaped());
    setAccessibleDescription(m_urls.isEmpty() ? QString() : QStringLiteral("打开右键菜单可打印或导出登记二维码"));
}

bool RegistrationQrLink::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_popup && event->type() == QEvent::Enter) m_closeTimer.stop();
    if (watched == m_popup && event->type() == QEvent::Leave
        && !rect().contains(mapFromGlobal(QCursor::pos()))) {
        m_hovered.clear();
        m_closeTimer.start();
    }
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        m_popup->hide();
        window()->activateWindow();
        setFocus();
        return true;
    }
    return QLabel::eventFilter(watched, event);
}

void RegistrationQrLink::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_urls.isEmpty()) {
        QLabel::contextMenuEvent(event);
        return;
    }
    m_openTimer.stop();
    m_closeTimer.stop();
    m_popup->hide();
    const QPoint anchor = event->reason() == QContextMenuEvent::Keyboard
        ? mapToGlobal(rect().bottomLeft()) : event->globalPos();
    QMenu menu(this);
    QMenu *qrMenu = &menu;
    if (m_urls.size() > 1) qrMenu = menu.addMenu(QStringLiteral("登记二维码"));
    for (const auto &url : std::as_const(m_urls)) {
        auto *action = qrMenu->addAction(m_urls.size() == 1 ? QStringLiteral("显示登记二维码") : url.toString());
        connect(action, &QAction::triggered, this, [this, url, anchor] {
            QTimer::singleShot(0, this, [this, url, anchor] { showCode(url, anchor, true); });
        });
    }
    menu.exec(anchor);
}

void RegistrationQrLink::hideEvent(QHideEvent *event)
{
    m_openTimer.stop();
    m_closeTimer.stop();
    m_popup->hide();
    QLabel::hideEvent(event);
}

void RegistrationQrLink::showCode(const QUrl &url, const QPoint &anchor, bool keyboard)
{
    if (!isVisible() || !m_urls.contains(url)) return;
    if (!m_code || url != m_displayed) {
        m_code = encodeRegistrationQr(url);
        m_displayed = url;
        m_image->setPixmap(QPixmap::fromImage(registrationQrImage(*m_code, 216)));
        m_address->setText(url.toString());
    }
    m_popup->adjustSize();
    const auto *screen = QGuiApplication::screenAt(anchor);
    const QRect available = (screen ? screen : this->screen())->availableGeometry();
    const QSize size = m_popup->size();
    const int x = qBound(available.left(), anchor.x() - 16, qMax(available.left(), available.right() - size.width() + 1));
    const int y = anchor.y() + 14 + size.height() <= available.bottom()
        ? anchor.y() + 14 : qMax(available.top(), anchor.y() - size.height() - 10);
    m_popup->move(x, y);
    m_popup->show();
    if (keyboard) {
        m_closeTimer.stop();
        m_popup->activateWindow();
        if (auto *button = m_popup->findChild<QPushButton *>()) button->setFocus();
    }
}

void RegistrationQrLink::exportCode()
{
    if (!m_code) return;
    const QImage image = registrationQrImage(*m_code, 1200);
    m_openTimer.stop();
    m_popup->hide();
    QFileDialog dialog(window(), QStringLiteral("导出登记二维码"), QString(), QStringLiteral("PNG 图片 (*.png)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("png"));
    dialog.selectFile(QStringLiteral("登记二维码.png"));
    if (dialog.exec() != QDialog::Accepted) return;
    QSaveFile file(dialog.selectedFiles().first());
    const bool saved = file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit();
    emit operationStatus(saved ? QStringLiteral("登记二维码已导出") : QStringLiteral("二维码 PNG 保存失败"));
}

void RegistrationQrLink::printCode()
{
    if (!m_code) return;
    m_openTimer.stop();
    m_popup->hide();
    RegistrationQrPrintDialog dialog(*m_code, window());
    connect(&dialog, &RegistrationQrPrintDialog::operationStatus, this, &RegistrationQrLink::operationStatus);
    dialog.exec();
}
