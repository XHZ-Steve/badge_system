#pragma once

#include <QLabel>
#include <QTimer>
#include <QUrl>
#include <optional>
#include "registrationqr.h"

class QFrame;

class RegistrationQrLink : public QLabel
{
    Q_OBJECT
public:
    explicit RegistrationQrLink(QWidget *parent = nullptr);
    void setRegistrationLinks(const QString &prefix, const QList<QUrl> &urls = {}, const QString &suffix = {},
                              bool enableQr = true);

signals:
    void operationStatus(const QString &message);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void showCode(const QUrl &url, const QPoint &anchor, bool keyboard = false);
    void exportCode();
    void printCode();

    QList<QUrl> m_urls;
    QUrl m_hovered;
    QUrl m_displayed;
    std::optional<RegistrationQr> m_code;
    QFrame *m_popup;
    QLabel *m_image;
    QLabel *m_address;
    QTimer m_openTimer;
    QTimer m_closeTimer;
};
