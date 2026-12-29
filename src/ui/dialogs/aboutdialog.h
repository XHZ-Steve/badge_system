#ifndef ABOUTDIALOG_H
#define ABOUTDIALOG_H

#include <QDialog>
#include <QUrl>

class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;

class AboutDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AboutDialog(QWidget *parent = nullptr);
    ~AboutDialog() override;

private slots:
    void checkForUpdates();
    void copyVersionInfo();

private:
    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_reply = nullptr;
    QLabel *m_updateStatusLabel = nullptr;
    QLabel *m_updateDetailLabel = nullptr;
    QPushButton *m_checkUpdateBtn = nullptr;
    QPushButton *m_downloadBtn = nullptr;
    QPushButton *m_copyInfoBtn = nullptr;
    QUrl m_releaseUrl;
};

#endif // ABOUTDIALOG_H
