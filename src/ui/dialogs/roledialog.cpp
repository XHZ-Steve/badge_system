#include "roledialog.h"
#include "netclient.h"
#include "networkaddresses.h"
#include "uikit.h"

#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <functional>

namespace {

class RoleProbeOnClickFilter final : public QObject
{
public:
    RoleProbeOnClickFilter(QWidget *target, std::function<void()> onProbe)
        : QObject(target), m_onProbe(std::move(onProbe))
    {
        if (target) target->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonPress && m_onProbe)
            m_onProbe();
        return false;
    }

private:
    std::function<void()> m_onProbe;
};

} // namespace

RoleDialog::RoleDialog(int &role, int masterPort, QString &slaveHost, int &slavePort,
                       bool masterAvailable, bool slaveAvailable,
                       QWidget *parent)
    : QDialog(parent), m_role(role), m_slaveHost(slaveHost), m_slavePort(slavePort)
{
    setWindowTitle(QStringLiteral("选择角色"));
    setMinimumWidth(440);

    auto *vl = new QVBoxLayout(this);

    auto *roleGrp = new QGroupBox(QStringLiteral("角色"));
    auto *rl = new QVBoxLayout(roleGrp);
    m_rbMaster = new QRadioButton(QStringLiteral("管理端"));
    m_rbSlave  = new QRadioButton(QStringLiteral("登记端"));
    rl->addWidget(m_rbMaster);
    if (!masterAvailable) {
        m_rbMaster->setEnabled(false);
        auto *hint = new QLabel(QStringLiteral("管理端已在运行"));
        hint->setContentsMargins(22, 0, 0, 0);
        UiKit::setTone(hint, QStringLiteral("errorSmall"));
        rl->addWidget(hint);
    }
    rl->addWidget(m_rbSlave);
    if (!slaveAvailable) {
        m_rbSlave->setEnabled(false);
        auto *hint = new QLabel(QStringLiteral("登记端已在运行"));
        hint->setContentsMargins(22, 0, 0, 0);
        UiKit::setTone(hint, QStringLiteral("errorSmall"));
        rl->addWidget(hint);
    }
    vl->addWidget(roleGrp);

    // 主机设置: 自动显示本机 IP 供从机连接, 端口只读显示
    auto *masterGrp = new QGroupBox(QStringLiteral("管理端设置"));
    auto *ml = new QFormLayout(masterGrp);
    m_localIpLabel = new QLabel;
    m_localIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ml->addRow(QStringLiteral("登记端连接地址"), m_localIpLabel);
    ml->addRow(QStringLiteral("端口:"), new QLabel(QString::number(masterPort)));
    vl->addWidget(masterGrp);

    // 从机设置: 自动嗅探局域网管理端，也支持手动输入 IP 或 IP:端口
    auto *slaveGrp = new QGroupBox(QStringLiteral("登记端设置"));
    auto *sl = new QFormLayout(slaveGrp);
    m_hostCombo = new QComboBox(this);
    m_hostCombo->setEditable(true);
    m_hostCombo->setInsertPolicy(QComboBox::NoInsert);
    m_hostCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_hostCombo->lineEdit()->setPlaceholderText(QStringLiteral("自动嗅探管理端，或输入 IP:端口"));
    m_hostCombo->setEditText(m_slaveHost);
    sl->addRow(QStringLiteral("管理端地址"), m_hostCombo);
    m_portLabel = new QLabel(QString::number(slavePort), this);
    sl->addRow(QStringLiteral("端口:"), m_portLabel);
    vl->addWidget(slaveGrp);

    m_discovery = new MasterDiscoveryClient(this);
    connect(m_discovery, &MasterDiscoveryClient::mastersChanged,
            this, &RoleDialog::refreshDiscoveredMasters);
    auto probeNow = [this] {
        if (m_discovery && m_rbSlave->isChecked() && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH"))
            m_discovery->probeNow();
    };
    new RoleProbeOnClickFilter(m_hostCombo, probeNow);
    new RoleProbeOnClickFilter(m_hostCombo->lineEdit(), probeNow);
    connect(m_hostCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        const QString endpoint = m_hostCombo->itemData(idx).toString().trimmed();
        if (endpoint.isEmpty()) return;
        m_hostCombo->setEditText(endpoint);
        QString host;
        int port = m_slavePort;
        if (parseRegistrationEndpoint(endpoint, host, port) && m_portLabel)
            m_portLabel->setText(QString::number(port));
    });

    auto *okBtn = new QPushButton(QStringLiteral("确定"));
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"));
    vl->addWidget(UiKit::makeDialogFooter(okBtn, cancelBtn));
    UiKit::polishDialog(this);

    // 按角色互斥启停设置组与自动嗅探; 主机时自动刷新本机 IP
    auto syncGroups = [this, masterGrp, slaveGrp, masterPort] {
        const bool isMaster = m_rbMaster->isChecked();
        masterGrp->setEnabled(isMaster);
        slaveGrp->setEnabled(!isMaster);
        if (isMaster) {
            const QStringList ips = localRegistrationEndpoints(masterPort);
            m_localIpLabel->setText(ips.isEmpty() ? QStringLiteral("(未检测到局域网 IP, 请检查网线/WiFi)")
                                                  : ips.join(QStringLiteral("  ")));
            if (m_discovery) m_discovery->stop();
        } else if (m_discovery && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")) {
            m_discovery->start(2500);
        }
    };
    connect(m_rbMaster, &QRadioButton::toggled, this, syncGroups);
    connect(m_rbSlave, &QRadioButton::toggled, this, syncGroups);
    if (m_role == 0 && masterAvailable) m_rbMaster->setChecked(true);
    else if (m_role == 1 && slaveAvailable) m_rbSlave->setChecked(true);
    else if (masterAvailable) m_rbMaster->setChecked(true);
    else m_rbSlave->setChecked(true);
    syncGroups();

    connect(okBtn, &QPushButton::clicked, this, [this] {
        const QString endpoint = selectedEndpointText();
        QString host;
        int port = m_slavePort;
        if (m_rbSlave->isChecked() && !endpoint.isEmpty()
            && !parseRegistrationEndpoint(endpoint, host, port)) {
            QMessageBox::warning(this, QStringLiteral("地址无效"), QStringLiteral("请输入管理端 IP 或 IP:端口。"));
            return;
        }
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

QString RoleDialog::selectedEndpointText() const
{
    if (!m_hostCombo) return {};
    const int idx = m_hostCombo->currentIndex();
    const QString text = m_hostCombo->currentText().trimmed();
    if (idx >= 0 && text == m_hostCombo->itemText(idx)) {
        const QString data = m_hostCombo->itemData(idx).toString().trimmed();
        if (!data.isEmpty()) return data;
    }
    return text;
}

void RoleDialog::refreshDiscoveredMasters(const QVector<DiscoveredMaster> &masters)
{
    if (!m_hostCombo) return;
    const QString currentText = selectedEndpointText();
    QSignalBlocker blocker(m_hostCombo);
    m_hostCombo->clear();
    for (const DiscoveredMaster &m : masters) {
        const QString label = QStringLiteral("%1:%2  (%3)%4")
            .arg(m.host)
            .arg(m.port)
            .arg(m.name, m.requireConfirm ? QStringLiteral(" [需确认]") : QString());
        m_hostCombo->addItem(label, m.endpoint());
    }
    if (currentText.isEmpty() && !masters.isEmpty()) {
        m_hostCombo->setEditText(masters.first().endpoint());
        if (m_portLabel) m_portLabel->setText(QString::number(masters.first().port));
    } else {
        m_hostCombo->setEditText(currentText);
    }
}

void RoleDialog::apply()
{
    m_role = m_rbMaster->isChecked() ? 0 : 1;
    if (m_role == 1) {
        const QString endpoint = selectedEndpointText();
        if (endpoint.isEmpty()) m_slaveHost.clear();
        else parseRegistrationEndpoint(endpoint, m_slaveHost, m_slavePort);
    }
}
