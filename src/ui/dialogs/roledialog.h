#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QRadioButton;
class MasterDiscoveryClient;
struct DiscoveredMaster;

class RoleDialog : public QDialog
{
public:
    RoleDialog(int &role, int masterPort, QString &slaveHost, int &slavePort,
               bool masterAvailable, bool slaveAvailable,
               QWidget *parent = nullptr);
    void apply();

private:
    QString selectedEndpointText() const;
    void refreshDiscoveredMasters(const QVector<DiscoveredMaster> &masters);

    int &m_role;
    QString &m_slaveHost;
    int &m_slavePort;
    QRadioButton *m_rbMaster = nullptr;
    QRadioButton *m_rbSlave = nullptr;
    QLabel *m_localIpLabel = nullptr;
    QComboBox *m_hostCombo = nullptr;
    QLabel *m_portLabel = nullptr;
    MasterDiscoveryClient *m_discovery = nullptr;
};
