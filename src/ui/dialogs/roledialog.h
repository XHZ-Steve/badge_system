#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QRadioButton;

class RoleDialog : public QDialog
{
public:
    RoleDialog(int &role, int masterPort, QString &slaveHost, int &slavePort,
               bool masterAvailable, bool slaveAvailable,
               QWidget *parent = nullptr);
    void apply();

private:
    int &m_role;
    QString &m_slaveHost;
    int &m_slavePort;
    QRadioButton *m_rbMaster = nullptr;
    QRadioButton *m_rbSlave = nullptr;
    QLabel *m_localIpLabel = nullptr;
    QLineEdit *m_hostEdit = nullptr;
};
