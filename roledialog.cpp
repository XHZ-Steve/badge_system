#include "roledialog.h"
#include "networkaddresses.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

RoleDialog::RoleDialog(int &role, int masterPort, QString &slaveHost, int &slavePort,
               bool masterAvailable, bool slaveAvailable,
               QWidget *parent)
        : QDialog(parent), m_role(role), m_slaveHost(slaveHost), m_slavePort(slavePort)
    {
        setWindowTitle(QStringLiteral("选择本机角色"));
        setMinimumWidth(420);

        auto *vl = new QVBoxLayout(this);

        auto *roleGrp = new QGroupBox(QStringLiteral("角色"));
        auto *rl = new QVBoxLayout(roleGrp);
        m_rbMaster = new QRadioButton(QStringLiteral("管理端 — 接收登记信息、管理人员档案并打印胸卡"));
        m_rbSlave  = new QRadioButton(QStringLiteral("登记端 — 登记或导入学生信息并提交打印任务"));
        rl->addWidget(m_rbMaster);
        if (!masterAvailable) {
            m_rbMaster->setEnabled(false);
            auto *hint = new QLabel(QStringLiteral("管理端已在运行，本次不可重复选择"));
            hint->setStyleSheet(QStringLiteral("color:#e5484d;font-size:11px;margin-left:22px;"));
            rl->addWidget(hint);
        }
        rl->addWidget(m_rbSlave);
        if (!slaveAvailable) {
            m_rbSlave->setEnabled(false);
            auto *hint = new QLabel(QStringLiteral("登记端已在运行，本次不可重复选择"));
            hint->setStyleSheet(QStringLiteral("color:#e5484d;font-size:11px;margin-left:22px;"));
            rl->addWidget(hint);
        }
        vl->addWidget(roleGrp);

        // 主机设置: 自动显示本机 IP 供从机填写, 端口只读显示
        auto *masterGrp = new QGroupBox(QStringLiteral("管理端设置"));
        auto *ml = new QFormLayout(masterGrp);
        m_localIpLabel = new QLabel;
        m_localIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        ml->addRow(QStringLiteral("登记端连接地址"), m_localIpLabel);
        ml->addRow(QStringLiteral("端口:"), new QLabel(QStringLiteral("%1（设置中可修改）").arg(masterPort)));
        vl->addWidget(masterGrp);

        // 从机设置: 只需填写主机 IP, 端口只读显示
        auto *slaveGrp = new QGroupBox(QStringLiteral("登记端设置"));
        auto *sl = new QFormLayout(slaveGrp);
        m_hostEdit = new QLineEdit(m_slaveHost);
        m_hostEdit->setPlaceholderText(QStringLiteral("192.168.1.100:17777"));
        sl->addRow(QStringLiteral("管理端地址"), m_hostEdit);
        sl->addRow(QStringLiteral("端口:"), new QLabel(QStringLiteral("%1（设置中可修改）").arg(slavePort)));
        vl->addWidget(slaveGrp);

        auto *tip = new QLabel(QStringLiteral(
            "说明:\n"
            " • 管理端连接打印机，负责人员管理、任务审核与胸卡打印\n"
            " • 登记端用于采集信息，可部署多台，提交后自动进入管理端队列\n"
            " • 两端需使用相同端口，登记端填写管理端 IP 后即可连接\n"
            " • 两台电脑需在同一局域网, 记得放行 Windows 防火墙端口"));
        tip->setWordWrap(true);
        tip->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        vl->addWidget(tip);

        auto *btnRow = new QHBoxLayout;
        auto *okBtn = new QPushButton(QStringLiteral("确  定"));
        okBtn->setStyleSheet(QStringLiteral("font-weight:bold;padding:6px 24px;"));
        okBtn->setDefault(true);   // 回车即确认, 提升操作流畅度
        okBtn->setAutoDefault(true);
        auto *cancelBtn = new QPushButton(QStringLiteral("取消"));
        btnRow->addStretch();
        btnRow->addWidget(okBtn);
        btnRow->addWidget(cancelBtn);
        vl->addLayout(btnRow);

        // 按角色互斥启停设置组; 主机时自动刷新本机 IP
        auto syncGroups = [this, masterGrp, slaveGrp, masterPort]{
            masterGrp->setEnabled(m_rbMaster->isChecked());
            slaveGrp->setEnabled(m_rbSlave->isChecked());
            if (m_rbMaster->isChecked()) {
                const QStringList ips = localRegistrationEndpoints(masterPort);
                m_localIpLabel->setText(ips.isEmpty() ? QStringLiteral("(未检测到局域网 IP, 请检查网线/WiFi)")
                                                      : ips.join(QStringLiteral("  ")));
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
            QString host;
            int port = m_slavePort;
            if (m_rbSlave->isChecked() && !m_hostEdit->text().trimmed().isEmpty()
                && !parseRegistrationEndpoint(m_hostEdit->text(), host, port)) {
                QMessageBox::warning(this, QStringLiteral("地址无效"), QStringLiteral("请输入管理端 IP 或 IP:端口。"));
                return;
            }
            accept();
        });
        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    }

void RoleDialog::apply()
    {
        m_role = m_rbMaster->isChecked() ? 0 : 1;
        if (m_role == 1) {
            if (m_hostEdit->text().trimmed().isEmpty()) m_slaveHost.clear();
            else parseRegistrationEndpoint(m_hostEdit->text(), m_slaveHost, m_slavePort);
        }
    }
