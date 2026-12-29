#include "aboutdialog.h"
#include "backupmanager.h"
#include "uikit.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPixmap>
#include <QPushButton>
#include <QSysInfo>
#include <QTimer>
#include <QVBoxLayout>

AboutDialog::AboutDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("关于 证好办"));
    setMinimumWidth(520);
    resize(540, 400);
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    m_net = new QNetworkAccessManager(this);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(12);

    // Hero header
    auto *heroRow = new QHBoxLayout;
    heroRow->setSpacing(14);
    auto *iconLabel = new QLabel(this);
    QPixmap iconPix(QStringLiteral(":/resources/app-icon/badge-system-icon.png"));
    if (!iconPix.isNull())
        iconLabel->setPixmap(iconPix.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    iconLabel->setFixedSize(64, 64);
    iconLabel->setAlignment(Qt::AlignCenter);
    heroRow->addWidget(iconLabel, 0, Qt::AlignTop);

    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(3);
    auto *nameRow = new QHBoxLayout;
    nameRow->setSpacing(8);
    auto *nameLabel = new QLabel(QStringLiteral("证好办"), this);
    UiKit::setRole(nameLabel, QStringLiteral("title"));
    nameRow->addWidget(nameLabel);

    auto *versionLabel = new QLabel(
        QStringLiteral("v%1").arg(QString::fromLatin1(BackupManager::kAppVersion)), this);
    UiKit::setTone(versionLabel, QStringLiteral("accent"));
    versionLabel->setStyleSheet(
        QStringLiteral("padding: 2px 8px; border-radius: 9px; "
                       "background: rgba(0,122,204,0.12); font-size: 12px; font-weight: 600;"));
    nameRow->addWidget(versionLabel, 0, Qt::AlignVCenter);
    nameRow->addStretch(1);
    titleCol->addLayout(nameRow);

    auto *subtitleLabel = new QLabel(QStringLiteral("人员信息与胸卡管理系统"), this);
    subtitleLabel->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 500;"));
    titleCol->addWidget(subtitleLabel);

    auto *metaLabel = new QLabel(
        QStringLiteral("Qt %1  ·  C++17  ·  %2")
            .arg(QString::fromLatin1(QT_VERSION_STR), QSysInfo::prettyProductName()),
        this);
    UiKit::setTone(metaLabel, QStringLiteral("muted"));
    metaLabel->setStyleSheet(QStringLiteral("font-size: 11px;"));
    titleCol->addWidget(metaLabel);
    heroRow->addLayout(titleCol, 1);
    root->addLayout(heroRow);

    // Update check card
    auto *updateCard = new QFrame(this);
    UiKit::setRole(updateCard, QStringLiteral("card"));
    auto *updateLayout = new QVBoxLayout(updateCard);
    updateLayout->setContentsMargins(14, 12, 14, 12);
    updateLayout->setSpacing(6);

    auto *updateTop = new QHBoxLayout;
    updateTop->setSpacing(8);
    auto *statusCol = new QVBoxLayout;
    statusCol->setSpacing(2);
    m_updateStatusLabel = new QLabel(QStringLiteral("更新源：GitHub Releases"), updateCard);
    m_updateStatusLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
    m_updateDetailLabel = new QLabel(
        QStringLiteral("点击“检查更新”以获取最新正式版信息"), updateCard);
    UiKit::setTone(m_updateDetailLabel, QStringLiteral("muted"));
    m_updateDetailLabel->setWordWrap(true);
    statusCol->addWidget(m_updateStatusLabel);
    statusCol->addWidget(m_updateDetailLabel);
    updateTop->addLayout(statusCol, 1);

    m_downloadBtn = new QPushButton(QStringLiteral("前往下载"), updateCard);
    UiKit::setButtonVariant(m_downloadBtn, QStringLiteral("primary"));
    m_downloadBtn->hide();
    m_checkUpdateBtn = new QPushButton(QStringLiteral("检查更新"), updateCard);
    UiKit::setButtonVariant(m_checkUpdateBtn, QStringLiteral("primary"));
    updateTop->addWidget(m_downloadBtn, 0, Qt::AlignVCenter);
    updateTop->addWidget(m_checkUpdateBtn, 0, Qt::AlignVCenter);
    updateLayout->addLayout(updateTop);
    root->addWidget(updateCard);

    // Project & License card
    auto *infoCard = new QFrame(this);
    UiKit::setRole(infoCard, QStringLiteral("card"));
    auto *infoLayout = new QVBoxLayout(infoCard);
    infoLayout->setContentsMargins(14, 12, 14, 12);
    infoLayout->setSpacing(8);

    auto *form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(5);
    form->addRow(QStringLiteral("开源协议"), new QLabel(QStringLiteral("GNU General Public License v3.0 (GPL-3.0)"), infoCard));
    form->addRow(QStringLiteral("项目仓库"), new QLabel(QString::fromLatin1(BackupManager::kAppGithubRepo), infoCard));
    form->addRow(QStringLiteral("构建日期"), new QLabel(QString::fromLatin1(__DATE__), infoCard));
    infoLayout->addLayout(form);

    auto *statement = new QLabel(
        QStringLiteral("本软件完全开源免费，任何人可依据 GPL-3.0 协议自由使用与分发，反对私自闭源行为。"),
        infoCard);
    statement->setWordWrap(true);
    UiKit::setTone(statement, QStringLiteral("muted"));
    infoLayout->addWidget(statement);
    root->addWidget(infoCard);

    root->addStretch(1);

    // Footer
    auto *githubBtn = new QPushButton(QStringLiteral("GitHub 主页"), this);
    m_copyInfoBtn = new QPushButton(QStringLiteral("复制版本信息"), this);
    auto *closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    root->addWidget(UiKit::makeDialogFooter(closeBtn, nullptr, {githubBtn, m_copyInfoBtn}));

    connect(m_checkUpdateBtn, &QPushButton::clicked, this, &AboutDialog::checkForUpdates);
    connect(m_downloadBtn, &QPushButton::clicked, this, [this] {
        const QUrl url = m_releaseUrl.isValid()
            ? m_releaseUrl
            : QUrl(QString::fromLatin1(BackupManager::kAppGithubUrl) + QStringLiteral("/releases"));
        QDesktopServices::openUrl(url);
    });
    connect(githubBtn, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(BackupManager::kAppGithubUrl)));
    });
    connect(m_copyInfoBtn, &QPushButton::clicked, this, &AboutDialog::copyVersionInfo);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    UiKit::polishDialog(this, 18, 12);
}

AboutDialog::~AboutDialog()
{
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

void AboutDialog::checkForUpdates()
{
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    m_checkUpdateBtn->setEnabled(false);
    m_checkUpdateBtn->setText(QStringLiteral("检查中…"));
    m_downloadBtn->hide();
    UiKit::setTone(m_updateStatusLabel, QString());
    m_updateStatusLabel->setText(QStringLiteral("正在连接 GitHub Releases…"));
    m_updateDetailLabel->setText(QStringLiteral("正在获取最新版本信息，请稍候。"));

    QNetworkRequest req(QUrl(QString::fromLatin1(BackupManager::kAppGithubLatestReleaseApi)));
    req.setRawHeader("User-Agent",
                     QByteArray("BadgeSystem/") + QByteArray(BackupManager::kAppVersion));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(10000);

    m_reply = m_net->get(req);
    QNetworkReply *reply = m_reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (m_reply == reply) m_reply = nullptr;
        reply->deleteLater();

        m_checkUpdateBtn->setEnabled(true);
        m_checkUpdateBtn->setText(QStringLiteral("重新检查"));

        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            UiKit::setTone(m_updateStatusLabel, QStringLiteral("error"));
            if (httpStatus == 404) {
                m_updateStatusLabel->setText(QStringLiteral("暂无可用发布版本"));
                m_updateDetailLabel->setText(QStringLiteral("GitHub 仓库尚未发布正式 Release。"));
            } else if (httpStatus == 403) {
                m_updateStatusLabel->setText(QStringLiteral("检查更新受限（API 速率限制）"));
                m_updateDetailLabel->setText(QStringLiteral("请稍后重试，或直接打开 GitHub 主页查看。"));
            } else {
                m_updateStatusLabel->setText(QStringLiteral("检查更新失败"));
                m_updateDetailLabel->setText(
                    QStringLiteral("网络异常：%1").arg(reply->errorString()));
            }
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        if (!doc.isObject()) {
            UiKit::setTone(m_updateStatusLabel, QStringLiteral("error"));
            m_updateStatusLabel->setText(QStringLiteral("检查更新失败"));
            m_updateDetailLabel->setText(QStringLiteral("返回的数据格式无法解析。"));
            return;
        }

        const QJsonObject obj = doc.object();
        const QString tagName = obj.value(QStringLiteral("tag_name")).toString().trimmed();
        const QString releaseName = obj.value(QStringLiteral("name")).toString().trimmed();
        const QString htmlUrl = obj.value(QStringLiteral("html_url")).toString().trimmed();
        const QString publishedIso = obj.value(QStringLiteral("published_at")).toString().trimmed();
        const QString body = obj.value(QStringLiteral("body")).toString().trimmed();

        if (tagName.isEmpty()) {
            UiKit::setTone(m_updateStatusLabel, QStringLiteral("error"));
            m_updateStatusLabel->setText(QStringLiteral("未获取到版本号"));
            m_updateDetailLabel->setText(QStringLiteral("请访问 GitHub Releases 页面确认。"));
            return;
        }

        m_releaseUrl = QUrl(htmlUrl);
        const QString currentVer = QString::fromLatin1(BackupManager::kAppVersion);
        const int cmp = BackupManager::compareVersions(currentVer, tagName);
        const QDateTime pubDt = QDateTime::fromString(publishedIso, Qt::ISODate);
        const QString pubDate = pubDt.isValid()
            ? pubDt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd"))
            : QString();

        if (cmp < 0) {
            UiKit::setTone(m_updateStatusLabel, QStringLiteral("accent"));
            m_updateStatusLabel->setText(QStringLiteral("发现新版本 %1").arg(tagName));
            QStringList details;
            if (!releaseName.isEmpty() && releaseName != tagName)
                details.append(releaseName);
            if (!pubDate.isEmpty())
                details.append(QStringLiteral("发布于 %1").arg(pubDate));
            if (!body.isEmpty()) {
                QStringList lines = body.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                if (lines.size() > 3) lines = lines.mid(0, 3);
                QString snippet = lines.join(QStringLiteral(" ")).simplified();
                if (snippet.size() > 140) snippet = snippet.left(137) + QStringLiteral("…");
                details.append(snippet);
            }
            m_updateDetailLabel->setText(
                details.isEmpty() ? QStringLiteral("点击“前往下载”打开 GitHub Release 页面。")
                                  : details.join(QStringLiteral("\n")));
            UiKit::setButtonVariant(m_checkUpdateBtn, QString());
            m_downloadBtn->show();
        } else {
            UiKit::setTone(m_updateStatusLabel, QStringLiteral("ok"));
            m_updateStatusLabel->setText(
                QStringLiteral("当前已是最新版本 (v%1)").arg(currentVer));
            m_updateDetailLabel->setText(
                pubDate.isEmpty()
                    ? QStringLiteral("GitHub 最新版本：%1").arg(tagName)
                    : QStringLiteral("GitHub 最新版本：%1（发布于 %2）").arg(tagName, pubDate));
            UiKit::setButtonVariant(m_checkUpdateBtn, QStringLiteral("primary"));
            m_downloadBtn->hide();
        }
    });
}

void AboutDialog::copyVersionInfo()
{
    const QString info = QStringLiteral(
        "证好办人员信息管理系统 v%1\n"
        "Qt %2 / C++17\n"
        "OS: %3\n"
        "Build: %4\n"
        "Repo: %5\n"
        "License: GPL-3.0")
        .arg(QString::fromLatin1(BackupManager::kAppVersion),
             QString::fromLatin1(QT_VERSION_STR),
             QSysInfo::prettyProductName(),
             QString::fromLatin1(__DATE__),
             QString::fromLatin1(BackupManager::kAppGithubUrl));
    if (QClipboard *cb = QApplication::clipboard())
        cb->setText(info);
    m_copyInfoBtn->setText(QStringLiteral("已复制"));
    QTimer::singleShot(1500, this, [this] {
        if (m_copyInfoBtn) m_copyInfoBtn->setText(QStringLiteral("复制版本信息"));
    });
}
