#include "mainwindow.h"
#include "backupmanager.h"
#include "uikit.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QFormLayout>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QStandardPaths>
#include <memory>
#include <QVBoxLayout>
#include <QStyle>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTimer>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

QString MainWindow::defaultDatabaseDirectory()
{
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(documents).filePath(QStringLiteral("badge_system"));
}

// ========== 设置: 主题 / Windows 窗口背景 / settings.json ==========

static QString settingsFilePath()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/settings.json");
}

void MainWindow::setupSystemTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        if (m_trayEnabledCheck) {
            m_trayEnabledCheck->setChecked(false);
            m_trayEnabledCheck->setEnabled(false);
            m_trayEnabledCheck->setToolTip(QStringLiteral("当前系统未提供可用的托盘区域"));
        }
        return;
    }
    if (!m_trayIcon) {
        m_trayIcon = new QSystemTrayIcon(this);
        QIcon icon = windowIcon();
        if (icon.isNull()) icon = style()->standardIcon(QStyle::SP_ComputerIcon);
        m_trayIcon->setIcon(icon);
        m_trayIcon->setToolTip(QStringLiteral("证好办（%1）")
                                   .arg(m_role == 0 ? QStringLiteral("管理端")
                                                    : QStringLiteral("登记端")));
        auto *menu = new QMenu(this);
        menu->setObjectName(QStringLiteral("trayContextMenu"));
        UiKit::applyPopupMenuStyle(menu);
        QAction *restore = menu->addAction(QStringLiteral("显示主窗口"));
        QAction *settings = menu->addAction(QStringLiteral("打开设置"));
        menu->addSeparator();
        QAction *quit = menu->addAction(QStringLiteral("退出程序"));
        connect(restore, &QAction::triggered, this, [this] {
            showNormal(); raise(); activateWindow();
        });
        connect(settings, &QAction::triggered, this, [this] {
            showNormal();
            if (m_tabs && m_tabIndexSettings >= 0) m_tabs->setCurrentIndex(m_tabIndexSettings);
            raise(); activateWindow();
        });
        connect(quit, &QAction::triggered, this, [this] {
            m_forceQuit = true;
            if (close()) qApp->quit();
            else m_forceQuit = false;
        });
        connect(m_trayIcon, &QSystemTrayIcon::activated, this,
                [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason != QSystemTrayIcon::Trigger
                && reason != QSystemTrayIcon::DoubleClick) return;
            if (isVisible() && !isMinimized()) hide();
            else { showNormal(); raise(); activateWindow(); }
        });
        m_trayIcon->setContextMenu(menu);
    }
    applyTraySettings();
    if (m_role == 0 && m_lastPendingChangeCount > 0)
        updatePendingChangeIndicators(m_lastPendingChangeCount);
}

void MainWindow::applyTraySettings()
{
    if (!m_trayIcon && m_trayEnabled) setupSystemTray();
    if (!m_trayIcon) return;
    m_trayIcon->setToolTip(QStringLiteral("证好办（%1）")
                               .arg(m_role == 0 ? QStringLiteral("管理端")
                                                : QStringLiteral("登记端")));
    m_trayIcon->setVisible(m_trayEnabled);
}

bool MainWindow::setAutoStartEnabled(bool enabled, QString *error)
{
#ifdef Q_OS_WIN
    QSettings runKey(QStringLiteral(
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        QSettings::NativeFormat);
    const QString valueName = QStringLiteral("BadgeSystem");
    if (enabled) {
        const QString command = QStringLiteral("\"%1\" --autostart")
                                    .arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
        runKey.setValue(valueName, command);
    } else {
        runKey.remove(valueName);
    }
    runKey.sync();
    if (runKey.status() != QSettings::NoError) {
        if (error) *error = QStringLiteral("无法写入当前用户的 Windows 启动项。请检查注册表权限。");
        return false;
    }
    return true;
#else
    Q_UNUSED(enabled);
    if (error) *error = QStringLiteral("当前版本仅实现 Windows 开机自启动。");
    return false;
#endif
} bool MainWindow::settingsHaveUnsavedChanges() const
{
    if (!m_themeCombo || !m_applySettingsBtn) return false;
    const auto normalizedPath = [](const QString &path) {
        return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed())).toLower();
    };
    return m_themeCombo->currentData().toInt() != m_themeMode
        || m_backdropCombo->currentData().toInt() != m_backdropType
        || (m_animationCombo && m_animationCombo->currentData().toInt() != m_animationLevel)
        || m_trayEnabledCheck->isChecked() != m_trayEnabled
        || m_closeToTrayCheck->isChecked() != m_closeToTray
        || m_autoStartCheck->isChecked() != m_autoStart
        || normalizedPath(m_databaseDirEdit->text()) != normalizedPath(m_databaseDir)
        || (m_backupIntervalSpin && m_backupIntervalSpin->value() != m_backupIntervalHours)
        || (m_backupMaxSizeSpin && m_backupMaxSizeSpin->value() != m_backupMaxSizeMb)
        || qRound(m_cardPriceSpin->value() * 100.0) != m_cardPriceCents
        || qRound(m_shellPriceSpin->value() * 100.0) != m_shellPriceCents
        || qRound(m_ropePriceSpin->value() * 100.0) != m_ropePriceCents
        || qRound(m_photoPriceSpin->value() * 100.0) != m_photoPriceCents
        || (m_deleteTaskPasswordEdit
            && m_deleteTaskPasswordEdit->text() != m_deleteTaskPassword)
        || (m_requireClientConfirmCheck
            && m_requireClientConfirmCheck->isChecked() != m_requireClientConfirm)
        || (m_networkPortSpin
            && m_networkPortSpin->value() != (m_role == 0 ? m_masterPort : m_slavePort));
}

void MainWindow::updateSettingsSaveButtonVisibility()
{
    if (!m_applySettingsBtn) return;
    const bool dirty = settingsHaveUnsavedChanges();
    m_applySettingsBtn->setVisible(dirty);
    if (dirty) {
        m_applySettingsBtn->adjustSize();
        if (QWidget *host = m_applySettingsBtn->parentWidget()) {
            const int x = qMax(12, host->width() - m_applySettingsBtn->width() - 22);
            const int y = qMax(12, host->height() - m_applySettingsBtn->height() - 18);
            m_applySettingsBtn->move(x, y);
        }
        m_applySettingsBtn->raise();
    }
}

void MainWindow::restoreSettingsEditors()
{
    if (!m_themeCombo) return;
    m_themeCombo->setCurrentIndex(m_themeCombo->findData(m_themeMode));
    m_backdropCombo->setCurrentIndex(m_backdropCombo->findData(m_backdropType));
    if (m_animationCombo)
        m_animationCombo->setCurrentIndex(qMax(0, m_animationCombo->findData(m_animationLevel)));
    m_trayEnabledCheck->setChecked(m_trayEnabled);
    m_closeToTrayCheck->setChecked(m_closeToTray);
    m_autoStartCheck->setChecked(m_autoStart);
    m_databaseDirEdit->setText(QDir::toNativeSeparators(m_databaseDir));
    if (m_backupIntervalSpin) m_backupIntervalSpin->setValue(m_backupIntervalHours);
    if (m_backupMaxSizeSpin) m_backupMaxSizeSpin->setValue(m_backupMaxSizeMb);
    m_cardPriceSpin->setValue(m_cardPriceCents / 100.0);
    m_shellPriceSpin->setValue(m_shellPriceCents / 100.0);
    m_ropePriceSpin->setValue(m_ropePriceCents / 100.0);
    m_photoPriceSpin->setValue(m_photoPriceCents / 100.0);
    if (m_deleteTaskPasswordEdit) m_deleteTaskPasswordEdit->setText(m_deleteTaskPassword);
    if (m_requireClientConfirmCheck) m_requireClientConfirmCheck->setChecked(m_requireClientConfirm);
    if (m_networkPortSpin)
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
    updateSettingsSaveButtonVisibility();
}

bool MainWindow::confirmPendingSettings()
{
    if (!settingsHaveUnsavedChanges()) return true;
    QMessageBox box(QMessageBox::Question, QStringLiteral("设置尚未保存"),
                    QStringLiteral("设置中的项目已经修改，是否保存并应用？"),
                    QMessageBox::NoButton, this);
    QPushButton *save = box.addButton(QStringLiteral("保存并应用"), QMessageBox::AcceptRole);
    QPushButton *discard = box.addButton(QStringLiteral("放弃修改"), QMessageBox::DestructiveRole);
    box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    box.setDefaultButton(save);
    box.exec();
    if (box.clickedButton() == save) {
        m_applySettingsBtn->click();
        return !settingsHaveUnsavedChanges();
    }
    if (box.clickedButton() == discard) {
        restoreSettingsEditors();
        return true;
    }
    return false;
}

void MainWindow::loadSettings()
{
    QFile f(settingsFilePath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    if (obj.contains(QStringLiteral("theme_mode")))
        m_themeMode = obj.value(QStringLiteral("theme_mode")).toInt();
    if (obj.contains(QStringLiteral("backdrop_type")))
        m_backdropType = obj.value(QStringLiteral("backdrop_type")).toInt();
    if (obj.contains(QStringLiteral("animation_level")))
        m_animationLevel = obj.value(QStringLiteral("animation_level")).toInt();
    if (m_themeMode < 0 || m_themeMode > 2) m_themeMode = 2;
    if (m_backdropType == 4) m_backdropType = 2; // 旧 Tabbed 编号迁移为 Mica Alt (DWMSBT_TABBEDWINDOW)
    if (m_backdropType < 0 || m_backdropType > 3) m_backdropType = 0;
    if (m_animationLevel < 0 || m_animationLevel > 2) m_animationLevel = 0;
    // 主从机角色相关
    if (obj.contains(QStringLiteral("role")))
        m_role = obj.value(QStringLiteral("role")).toInt() == 1 ? 1 : 0;
    if (obj.contains(QStringLiteral("master_port")))
        m_masterPort = obj.value(QStringLiteral("master_port")).toInt();
    if (m_masterPort < 1024 || m_masterPort > 65535) m_masterPort = 17777;
    m_slaveHost = obj.value(QStringLiteral("slave_host")).toString().trimmed();
    if (obj.contains(QStringLiteral("slave_port")))
        m_slavePort = obj.value(QStringLiteral("slave_port")).toInt();
    if (m_slavePort < 1024 || m_slavePort > 65535) m_slavePort = 17777;
    m_slaveId = obj.value(QStringLiteral("slave_id")).toString();
    auto readPrice = [&obj](const char *key, int fallback) {
        const int value = obj.value(QLatin1String(key)).toInt(fallback);
        return qBound(0, value, 99900);
    };
    m_cardPriceCents = readPrice("card_price_cents", 500);
    m_shellPriceCents = readPrice("shell_price_cents", 300);
    m_ropePriceCents = readPrice("rope_price_cents", 200);
    m_photoPriceCents = readPrice("photo_price_cents", 500);
    m_deleteTaskPassword = obj.value(QStringLiteral("delete_task_password")).toString();
    m_requireClientConfirm = obj.value(QStringLiteral("require_client_confirm")).toBool(false);
    m_slaveAliases.clear();
    const QJsonObject aliasObj = obj.value(QStringLiteral("slave_aliases")).toObject();
    for (auto it = aliasObj.constBegin(); it != aliasObj.constEnd(); ++it) {
        const QString key = it.key().trimmed();
        const QString val = it.value().toString().trimmed();
        if (!key.isEmpty() && !val.isEmpty())
            m_slaveAliases.insert(key, val);
    }
    m_databaseDir = obj.value(QStringLiteral("database_directory")).toString().trimmed();
    m_backupIntervalHours = qBound(
        1,
        obj.value(QStringLiteral("backup_interval_hours")).toInt(BackupManager::kDefaultBackupIntervalHours),
        168);
    m_backupMaxSizeMb = qBound(
        10,
        obj.value(QStringLiteral("backup_max_size_mb")).toInt(BackupManager::kDefaultBackupMaxSizeMb),
        10240);
    m_trayEnabled = obj.value(QStringLiteral("tray_enabled")).toBool(true);
    m_closeToTray = obj.value(QStringLiteral("close_to_tray")).toBool(true);
    m_autoStart = obj.value(QStringLiteral("auto_start")).toBool(false);
}

void MainWindow::saveSettings()
{
    QJsonObject obj;
    obj[QStringLiteral("theme_mode")] = m_themeMode;
    obj[QStringLiteral("backdrop_type")] = m_backdropType;
    obj[QStringLiteral("animation_level")] = m_animationLevel;
    obj[QStringLiteral("role")] = m_role;
    obj[QStringLiteral("master_port")] = m_masterPort;
    obj[QStringLiteral("slave_host")] = m_slaveHost;
    obj[QStringLiteral("slave_port")] = m_slavePort;
    obj[QStringLiteral("slave_id")] = m_slaveId;
    obj[QStringLiteral("card_price_cents")] = m_cardPriceCents;
    obj[QStringLiteral("shell_price_cents")] = m_shellPriceCents;
    obj[QStringLiteral("rope_price_cents")] = m_ropePriceCents;
    obj[QStringLiteral("photo_price_cents")] = m_photoPriceCents;
    obj[QStringLiteral("delete_task_password")] = m_deleteTaskPassword;
    obj[QStringLiteral("require_client_confirm")] = m_requireClientConfirm;
    QJsonObject aliasObj;
    for (auto it = m_slaveAliases.constBegin(); it != m_slaveAliases.constEnd(); ++it) {
        if (!it.key().trimmed().isEmpty() && !it.value().trimmed().isEmpty())
            aliasObj.insert(it.key(), it.value());
    }
    obj[QStringLiteral("slave_aliases")] = aliasObj;
    obj[QStringLiteral("database_directory")] = m_databaseDir;
    obj[QStringLiteral("backup_interval_hours")] = m_backupIntervalHours;
    obj[QStringLiteral("backup_max_size_mb")] = m_backupMaxSizeMb;
    obj[QStringLiteral("tray_enabled")] = m_trayEnabled;
    obj[QStringLiteral("close_to_tray")] = m_closeToTray;
    obj[QStringLiteral("auto_start")] = m_autoStart;
    m_suppressSettingsSyncUntilMs = QDateTime::currentMSecsSinceEpoch() + 500;
    QFile f(settingsFilePath());
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(obj).toJson());
}

void MainWindow::setupSharedAppearanceSync()
{
    if (m_settingsWatcher || qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH"))
        return;
    m_settingsReloadTimer.setSingleShot(true);
    m_settingsReloadTimer.setInterval(120);
    connect(&m_settingsReloadTimer, &QTimer::timeout,
            this, &MainWindow::syncSharedAppearanceFromDisk);

    m_settingsWatcher = new QFileSystemWatcher(this);
    const QString file = settingsFilePath();
    const QString dir = QFileInfo(file).absolutePath();
    if (QFileInfo::exists(dir)) m_settingsWatcher->addPath(dir);
    if (QFileInfo::exists(file)) m_settingsWatcher->addPath(file);
    connect(m_settingsWatcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &) {
        if (QDateTime::currentMSecsSinceEpoch() < m_suppressSettingsSyncUntilMs) return;
        m_settingsReloadTimer.start();
    });
    connect(m_settingsWatcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &) {
        if (QDateTime::currentMSecsSinceEpoch() < m_suppressSettingsSyncUntilMs) return;
        const QString path = settingsFilePath();
        if (QFileInfo::exists(path) && !m_settingsWatcher->files().contains(path))
            m_settingsWatcher->addPath(path);
        m_settingsReloadTimer.start();
    });
}

void MainWindow::syncSharedAppearanceFromDisk()
{
    if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")) return;
    if (QDateTime::currentMSecsSinceEpoch() < m_suppressSettingsSyncUntilMs) return;
    const QString path = settingsFilePath();
    if (m_settingsWatcher && QFileInfo::exists(path) && !m_settingsWatcher->files().contains(path))
        m_settingsWatcher->addPath(path);

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    if (obj.isEmpty()) return;

    int nextTheme = m_themeMode;
    int nextBackdrop = m_backdropType;
    int nextAnim = m_animationLevel;
    if (obj.contains(QStringLiteral("theme_mode"))) {
        const int v = obj.value(QStringLiteral("theme_mode")).toInt();
        if (v >= 0 && v <= 2) nextTheme = v;
    }
    if (obj.contains(QStringLiteral("backdrop_type"))) {
        int v = obj.value(QStringLiteral("backdrop_type")).toInt();
        if (v == 4) v = 2;
        if (v >= 0 && v <= 3) nextBackdrop = v;
    }
    if (obj.contains(QStringLiteral("animation_level"))) {
        const int v = obj.value(QStringLiteral("animation_level")).toInt();
        if (v >= 0 && v <= 2) nextAnim = v;
    }

    const bool changed = (nextTheme != m_themeMode)
                         || (nextBackdrop != m_backdropType)
                         || (nextAnim != m_animationLevel);
    if (!changed) return;

    m_themeMode = nextTheme;
    m_backdropType = nextBackdrop;
    m_animationLevel = nextAnim;
    if (m_themeCombo) {
        QSignalBlocker blocker(m_themeCombo);
        m_themeCombo->setCurrentIndex(qMax(0, m_themeCombo->findData(m_themeMode)));
    }
    if (m_backdropCombo) {
        QSignalBlocker blocker(m_backdropCombo);
        m_backdropCombo->setCurrentIndex(qMax(0, m_backdropCombo->findData(m_backdropType)));
    }
    if (m_animationCombo) {
        QSignalBlocker blocker(m_animationCombo);
        m_animationCombo->setCurrentIndex(qMax(0, m_animationCombo->findData(m_animationLevel)));
    }
    UiKit::setAnimationLevel(static_cast<UiKit::AnimationLevel>(m_animationLevel));
    applyTheme(m_themeMode);
    applyWindowBackdrop(m_backdropType);
    updateSettingsSaveButtonVisibility();
}

void MainWindow::applyTheme(int themeMode)
{
    bool dark = false;
    if (themeMode == 1) {
        dark = true;
    } else if (themeMode == 2) {
        // 跟随系统: 自动检测 Windows 深浅色设置
        Qt::ColorScheme cs = QGuiApplication::styleHints()->colorScheme();
        dark = (cs == Qt::ColorScheme::Dark);
    }

    // 透明背景(Mica/Acrylic等)下切换主题容易残留旧帧导致文字/控件重叠:
    // 先恢复不透明 -> 应用配色 -> 强制全窗口重绘 -> 再恢复透明并重设背景材质
    bool wasTranslucent = testAttribute(Qt::WA_TranslucentBackground);
    if (wasTranslucent)
        setAttribute(Qt::WA_TranslucentBackground, false);

    const bool useTranslucent = (m_backdropType >= 1 && m_backdropType <= 3);
    UiKit::applyTheme(qApp, this, dark, useTranslucent);

    // 强制全窗口(含子控件)重绘, 消除切换残留/重叠
    const auto widgets = findChildren<QWidget *>();
    for (QWidget *w : widgets) w->update();
    update();

    // 恢复透明背景并重设窗口背景材质
    if (wasTranslucent) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        applyWindowBackdrop(m_backdropType);
    }
    updateRegistrationFullscreenButton();
}

// 应用 Windows 11 窗口背景材质 (DWMWA_SYSTEMBACKDROP_TYPE = 38):
//   0=无 (DWMSBT_NONE=1)  1=Mica (DWMSBT_MAINWINDOW=2)  2=Mica Alt (DWMSBT_TABBEDWINDOW=4)  3=Acrylic (DWMSBT_TRANSIENTWINDOW=3)
void MainWindow::applyWindowBackdrop(int type)
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    bool transparent = false;
    bool ok = true;

    DWORD backdrop = 1; // DWMSBT_NONE
    MARGINS margins = {0, 0, 0, 0};
    switch (type) {
    case 1: // Mica
        backdrop = 2;
        margins = {-1, -1, -1, -1};
        transparent = true;
        break;
    case 2: // Mica Alt (Tabbed)
        backdrop = 4;
        margins = {-1, -1, -1, -1};
        transparent = true;
        break;
    case 3: // Acrylic
        backdrop = 3;
        margins = {-1, -1, -1, -1};
        transparent = true;
        break;
    default:
        backdrop = 1;
        margins = {0, 0, 0, 0};
        transparent = false;
        break;
    }

    HRESULT hrExtend = DwmExtendFrameIntoClientArea(hwnd, &margins);
    HRESULT hrBackdrop = DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
    if (FAILED(hrExtend) || FAILED(hrBackdrop)) {
        ok = false;
        transparent = false;
    }

    const bool wasTranslucent = testAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_TranslucentBackground, transparent);
    if (wasTranslucent != transparent) {
        const bool dark = (m_themeMode == 1)
            || (m_themeMode == 2 && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
        UiKit::applyTheme(qApp, this, dark, transparent);
    }
    if (!ok) {
        showTempStatus(QStringLiteral("当前系统不支持该背景材质（需要 Windows 11 22H2+）"));
    }
    update();
#else
    Q_UNUSED(type);
#endif
}

// ========== 主从机: 角色 / 网络 ==========

// 配件列表显示文本

namespace {
class SettingsFloatingButtonFilter final : public QObject
{
public:
    SettingsFloatingButtonFilter(QWidget *host, QPushButton *btn)
        : QObject(host), m_host(host), m_btn(btn)
    {
        if (m_host) m_host->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_host
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            reposition();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void reposition()
    {
        if (!m_host || !m_btn) return;
        m_btn->adjustSize();
        const int x = qMax(12, m_host->width() - m_btn->width() - 22);
        const int y = qMax(12, m_host->height() - m_btn->height() - 18);
        m_btn->move(x, y);
        m_btn->raise();
    }

    QWidget *m_host = nullptr;
    QPushButton *m_btn = nullptr;
};
class SettingsResponsiveFilter final : public QObject
{
public:
    SettingsResponsiveFilter(QWidget *viewport, std::function<void(bool force)> relayout)
        : QObject(viewport), m_viewport(viewport), m_relayout(std::move(relayout))
    {
        if (m_viewport) m_viewport->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_viewport
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            if (m_relayout) m_relayout(false);
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget *m_viewport = nullptr;
    std::function<void(bool force)> m_relayout;
};
} // namespace

void MainWindow::buildSettingsPage()
{
    // ======================= TAB6 设置 =======================
    {
        auto *w = new QWidget;
        w->setObjectName(QStringLiteral("settingsPage"));
        auto *root = new QVBoxLayout(w);
        root->setContentsMargins(10, 8, 10, 8);
        root->setSpacing(6);

        auto *searchHost = new QWidget;
        searchHost->setObjectName(QStringLiteral("settingsSearchHost"));
        auto *searchHostLayout = new QVBoxLayout(searchHost);
        searchHostLayout->setContentsMargins(0, 0, 0, 2);
        searchHostLayout->setSpacing(0);
        m_settingsSearchEdit = new QLineEdit;
        m_settingsSearchEdit->setPlaceholderText(QStringLiteral("搜索设置…"));
        m_settingsSearchEdit->setClearButtonEnabled(true);
        searchHostLayout->addWidget(m_settingsSearchEdit);
        const int searchExpandedH = 34;
        searchHost->setMaximumHeight(searchExpandedH);
        root->addWidget(searchHost);

        auto *scrollArea = new QScrollArea;
        scrollArea->setWidgetResizable(true);
        scrollArea->setFrameShape(QFrame::NoFrame);
        auto *scrollContent = new QWidget;
        auto *cardsGrid = new QGridLayout(scrollContent);
        cardsGrid->setContentsMargins(0, 0, 4, 56);
        cardsGrid->setHorizontalSpacing(8);
        cardsGrid->setVerticalSpacing(8);
        cardsGrid->setColumnStretch(0, 1);
        cardsGrid->setColumnStretch(1, 1);
        auto *leftStack = new QWidget(scrollContent);
        auto *leftCol = new QVBoxLayout(leftStack);
        leftCol->setContentsMargins(0, 0, 0, 0);
        leftCol->setSpacing(8);
        auto *rightStack = new QWidget(scrollContent);
        auto *rightCol = new QVBoxLayout(rightStack);
        rightCol->setContentsMargins(0, 0, 0, 0);
        rightCol->setSpacing(8);
        scrollArea->setWidget(scrollContent);
        root->addWidget(scrollArea, 1);

        // 下滑时收起设置搜索框，上滑时展开
        auto *searchAnim = new QPropertyAnimation(searchHost, "maximumHeight", searchHost);
        searchAnim->setDuration(180);
        searchAnim->setEasingCurve(QEasingCurve::OutCubic);
        auto lastScrollVal = std::make_shared<int>(0);
        auto searchCollapsed = std::make_shared<bool>(false);
        connect(scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, searchHost,
                [this, searchHost, searchAnim, searchExpandedH, lastScrollVal, searchCollapsed](int val) {
                    const int delta = val - *lastScrollVal;
                    *lastScrollVal = val;
                    if (!m_settingsSearchEdit->text().trimmed().isEmpty()
                        || m_settingsSearchEdit->hasFocus()) {
                        return;
                    }
                    if (delta > 4 && val > 12 && !*searchCollapsed) {
                        *searchCollapsed = true;
                        searchAnim->stop();
                        const int dur = UiKit::scaledDuration(180, 95);
                        if (dur <= 0) { searchHost->setMaximumHeight(0); return; }
                        searchAnim->setDuration(dur);
                        searchAnim->setStartValue(searchHost->maximumHeight());
                        searchAnim->setEndValue(0);
                        searchAnim->start();
                    } else if ((delta < -4 || val <= 8) && *searchCollapsed) {
                        *searchCollapsed = false;
                        searchAnim->stop();
                        const int dur = UiKit::scaledDuration(180, 95);
                        if (dur <= 0) { searchHost->setMaximumHeight(searchExpandedH); return; }
                        searchAnim->setDuration(dur);
                        searchAnim->setStartValue(searchHost->maximumHeight());
                        searchAnim->setEndValue(searchExpandedH);
                        searchAnim->start();
                    }
                });

        QList<UiKit::CollapsibleSection *> sections;

        // 外观
        auto *appearanceSec = new UiKit::CollapsibleSection(QStringLiteral("外观"), true);
        auto *fl = new QFormLayout(appearanceSec->contentWidget());
        fl->setContentsMargins(10, 8, 10, 8);
        fl->setVerticalSpacing(6);
        fl->setHorizontalSpacing(10);

        m_themeCombo = new QComboBox;
        m_themeCombo->addItem(QStringLiteral("亮色"), 0);
        m_themeCombo->addItem(QStringLiteral("暗色"), 1);
        m_themeCombo->addItem(QStringLiteral("跟随系统"), 2);
        m_themeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        fl->addRow(QStringLiteral("主题模式"), m_themeCombo);

        m_backdropCombo = new QComboBox;
        m_backdropCombo->addItem(QStringLiteral("无"), 0);
        m_backdropCombo->addItem(QStringLiteral("Mica"), 1);
        m_backdropCombo->addItem(QStringLiteral("Mica Alt"), 2);
        m_backdropCombo->addItem(QStringLiteral("Acrylic(亚克力)"), 3);
        m_backdropCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        fl->addRow(QStringLiteral("窗口背景"), m_backdropCombo);

        m_animationCombo = new QComboBox;
        m_animationCombo->addItem(QStringLiteral("完全动画"), 0);
        m_animationCombo->addItem(QStringLiteral("更少动画"), 1);
        m_animationCombo->addItem(QStringLiteral("关闭动画"), 2);
        m_animationCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        fl->addRow(QStringLiteral("动画效果"), m_animationCombo);
        sections.append(appearanceSec);

        // 系统集成
        auto *systemSec = new UiKit::CollapsibleSection(QStringLiteral("系统集成"), true);
        auto *systemLayout = new QVBoxLayout(systemSec->contentWidget());
        systemLayout->setContentsMargins(10, 8, 10, 8);
        systemLayout->setSpacing(5);
        m_trayEnabledCheck = new QCheckBox(QStringLiteral("启用系统托盘"));
        m_closeToTrayCheck = new QCheckBox(QStringLiteral("关闭主窗口时最小化到托盘"));
        m_autoStartCheck = new QCheckBox(QStringLiteral("登录 Windows 后自动启动（后台运行）"));
        m_trayEnabledCheck->setChecked(m_trayEnabled);
        m_closeToTrayCheck->setChecked(m_closeToTray);
        m_autoStartCheck->setChecked(m_autoStart);
        systemLayout->addWidget(m_trayEnabledCheck);
        systemLayout->addWidget(m_closeToTrayCheck);
        systemLayout->addWidget(m_autoStartCheck);
        systemLayout->addStretch(1);
        sections.append(systemSec);

        // 客户端角色切换 (立即生效)
        auto *roleSec = new UiKit::CollapsibleSection(QStringLiteral("客户端角色"), true);
        auto *roleL = new QFormLayout(roleSec->contentWidget());
        roleL->setContentsMargins(10, 8, 10, 8);
        roleL->setVerticalSpacing(6);
        roleL->setHorizontalSpacing(10);
        m_roleCombo = new QComboBox;
        m_roleCombo->addItem(QStringLiteral("管理端"), 0);
        m_roleCombo->addItem(QStringLiteral("登记端"), 1);
        m_roleCombo->setCurrentIndex(m_role);
        m_roleCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *applyRoleBtn = new QPushButton(QStringLiteral("应用角色"));
        applyRoleBtn->setToolTip(QStringLiteral("切换后立即生效: 选项卡/数据库/网络按新角色重组"));
        auto *roleRow = new QHBoxLayout;
        roleRow->setContentsMargins(0, 0, 0, 0);
        roleRow->setSpacing(6);
        roleRow->addWidget(m_roleCombo, 1);
        roleRow->addWidget(applyRoleBtn);
        roleL->addRow(QStringLiteral("本机角色"), roleRow);
        sections.append(roleSec);

        // 网络
        auto *networkSec = new UiKit::CollapsibleSection(QStringLiteral("网络"), true);
        auto *networkForm = new QFormLayout(networkSec->contentWidget());
        m_settingsNetworkForm = networkForm;
        networkForm->setContentsMargins(10, 8, 10, 8);
        networkForm->setVerticalSpacing(6);
        networkForm->setHorizontalSpacing(10);
        m_networkPortSpin = new QSpinBox;
        m_networkPortSpin->setRange(1024, 65535);
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
        m_networkPortSpin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        m_networkPortSpin->setToolTip(QStringLiteral(
            "管理端与登记端必须使用相同端口；保存后会自动重启当前网络连接"));
        networkForm->addRow(QStringLiteral("局域网端口"), m_networkPortSpin);
        m_settingsConnectionHost = new QWidget;
        auto *settingsConnectionLayout = new QVBoxLayout(m_settingsConnectionHost);
        settingsConnectionLayout->setContentsMargins(0, 0, 0, 0);
        m_settingsConnectionHost->hide();
        networkForm->addRow(m_settingsConnectionHost);
        m_deleteTaskPasswordEdit = new QLineEdit(m_deleteTaskPassword);
        m_deleteTaskPasswordEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        m_deleteTaskPasswordEdit->setClearButtonEnabled(true);
        m_deleteTaskPasswordEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        m_deleteTaskPasswordEdit->setPlaceholderText(QStringLiteral("留空则登记端删除时不验证"));
        m_deleteTaskPasswordEdit->setToolTip(QStringLiteral(
            "由管理端设置并下发；登记端删除本机任务时需要输入"));
        m_deleteTaskPasswordEdit->setEnabled(m_role == 0);
        networkForm->addRow(QStringLiteral("登记端删除密码"), m_deleteTaskPasswordEdit);
        m_requireClientConfirmCheck = new QCheckBox(
            QStringLiteral("客户端连接需二次确认（双端核对识别码）"));
        m_requireClientConfirmCheck->setChecked(m_requireClientConfirm);
        m_requireClientConfirmCheck->setEnabled(m_role == 0);
        m_requireClientConfirmCheck->setToolTip(
            QStringLiteral("开启后，登记端连接管理端时双端会显示同一组识别码，双方确认后才建立连接"));
        networkForm->addRow(QString(), m_requireClientConfirmCheck);
        networkForm->setRowVisible(m_deleteTaskPasswordEdit, m_role == 0);
        networkForm->setRowVisible(m_requireClientConfirmCheck, m_role == 0);
        sections.append(networkSec);

        // 数据存储（始终置于底部横跨整行，尽量显示完整路径）
        auto *storageSec = new UiKit::CollapsibleSection(QStringLiteral("数据存储"), true);
        auto *storageForm = new QFormLayout(storageSec->contentWidget());
        storageForm->setContentsMargins(10, 8, 10, 8);
        storageForm->setVerticalSpacing(6);
        storageForm->setHorizontalSpacing(10);
        auto *pathRow = new QWidget;
        auto *pathLayout = new QHBoxLayout(pathRow);
        pathLayout->setContentsMargins(0, 0, 0, 0);
        pathLayout->setSpacing(6);
        m_databaseDirEdit = new QLineEdit(QDir::toNativeSeparators(m_databaseDir));
        m_databaseDirEdit->setObjectName(QStringLiteral("databaseDirectoryEdit"));
        m_databaseDirEdit->setPlaceholderText(QStringLiteral("选择数据库存储目录"));
        m_databaseDirEdit->setToolTip(QStringLiteral("管理端保存 students.db，登记端保存 slave.db"));
        auto *browseDatabaseDirBtn = new QPushButton(QStringLiteral("浏览…"));
        auto *resetDatabaseDirBtn = new QPushButton(QStringLiteral("恢复默认"));
        UiKit::setTabStop(browseDatabaseDirBtn, false);
        UiKit::setTabStop(resetDatabaseDirBtn, false);
        pathLayout->addWidget(m_databaseDirEdit, 1);
        pathLayout->addWidget(browseDatabaseDirBtn);
        pathLayout->addWidget(resetDatabaseDirBtn);
        storageForm->addRow(QStringLiteral("数据库目录"), pathRow);

        auto *backupRow = new QWidget;
        auto *backupLayout = new QHBoxLayout(backupRow);
        backupLayout->setContentsMargins(0, 0, 0, 0);
        backupLayout->setSpacing(8);
        backupLayout->addWidget(new QLabel(QStringLiteral("备份间隔")));
        m_backupIntervalSpin = new QSpinBox;
        m_backupIntervalSpin->setRange(1, 168);
        m_backupIntervalSpin->setSuffix(QStringLiteral(" 小时"));
        m_backupIntervalSpin->setValue(m_backupIntervalHours);
        m_backupIntervalSpin->setMinimumWidth(96);
        m_backupIntervalSpin->setToolTip(QStringLiteral("默认每 6 小时自动备份一次数据库"));
        backupLayout->addWidget(m_backupIntervalSpin);

        backupLayout->addSpacing(8);
        backupLayout->addWidget(new QLabel(QStringLiteral("大小限制")));
        m_backupMaxSizeSpin = new QSpinBox;
        m_backupMaxSizeSpin->setRange(10, 10240);
        m_backupMaxSizeSpin->setSingleStep(50);
        m_backupMaxSizeSpin->setSuffix(QStringLiteral(" MB"));
        m_backupMaxSizeSpin->setValue(m_backupMaxSizeMb);
        m_backupMaxSizeSpin->setMinimumWidth(112);
        m_backupMaxSizeSpin->setToolTip(QStringLiteral("超出上限时仅自动清理最早的自动备份，手动备份永不自动删除"));
        backupLayout->addWidget(m_backupMaxSizeSpin);

        backupLayout->addStretch(1);
        auto *manageBackupsBtn = new QPushButton(QStringLiteral("管理备份…"));
        UiKit::setTabStop(manageBackupsBtn, false);
        backupLayout->addWidget(manageBackupsBtn);
        storageForm->addRow(QStringLiteral("自动备份"), backupRow);
        sections.append(storageSec);

        connect(manageBackupsBtn, &QPushButton::clicked, this, &MainWindow::onBackupManager);

        connect(browseDatabaseDirBtn, &QPushButton::clicked, this, [this] {
            const QString start = m_databaseDirEdit->text().trimmed().isEmpty()
                ? defaultDatabaseDirectory() : m_databaseDirEdit->text().trimmed();
            const QString selected = QFileDialog::getExistingDirectory(
                this, QStringLiteral("选择数据库存储目录"), start);
            if (!selected.isEmpty()) m_databaseDirEdit->setText(QDir::toNativeSeparators(selected));
        });
        connect(resetDatabaseDirBtn, &QPushButton::clicked, this, [this] {
            m_databaseDirEdit->setText(QDir::toNativeSeparators(defaultDatabaseDirectory()));
        });

        // 收费标准
        auto *paymentSec = new UiKit::CollapsibleSection(QStringLiteral("收费标准"), true);
        paymentSec->setObjectName(QStringLiteral("paymentSettingsSection"));
        auto *paymentGrid = new QGridLayout(paymentSec->contentWidget());
        paymentGrid->setContentsMargins(10, 8, 10, 8);
        paymentGrid->setHorizontalSpacing(10);
        paymentGrid->setVerticalSpacing(6);
        paymentGrid->setColumnStretch(1, 1);
        paymentGrid->setColumnStretch(3, 1);
        auto makePriceSpin = [](int cents) {
            auto *spin = new QDoubleSpinBox;
            spin->setRange(0.0, 999.0);
            spin->setDecimals(2);
            spin->setSingleStep(0.5);
            spin->setSuffix(QStringLiteral(" 元"));
            spin->setValue(cents / 100.0);
            spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            return spin;
        };
        m_cardPriceSpin = makePriceSpin(m_cardPriceCents);
        m_shellPriceSpin = makePriceSpin(m_shellPriceCents);
        m_ropePriceSpin = makePriceSpin(m_ropePriceCents);
        m_photoPriceSpin = makePriceSpin(m_photoPriceCents);
        paymentGrid->addWidget(new QLabel(QStringLiteral("基础卡片")), 0, 0);
        paymentGrid->addWidget(m_cardPriceSpin, 0, 1);
        paymentGrid->addWidget(new QLabel(QStringLiteral("卡壳")), 0, 2);
        paymentGrid->addWidget(m_shellPriceSpin, 0, 3);
        paymentGrid->addWidget(new QLabel(QStringLiteral("挂绳")), 1, 0);
        paymentGrid->addWidget(m_ropePriceSpin, 1, 1);
        paymentGrid->addWidget(new QLabel(QStringLiteral("打印照片")), 1, 2);
        paymentGrid->addWidget(m_photoPriceSpin, 1, 3);
        paymentGrid->setRowStretch(2, 1);
        sections.append(paymentSec);

        // 自适应排版：默认单列纵向；宽屏（>=1300px）自动切换双列，数据存储始终横跨底部整行
        auto lastWide = std::make_shared<int>(-1);
        auto lastRole = std::make_shared<int>(-1);
        auto relayoutSettings = [this, scrollArea, cardsGrid, leftStack, leftCol, rightStack, rightCol,
                                 appearanceSec, systemSec, roleSec, networkSec, paymentSec, storageSec,
                                 sections, lastWide, lastRole](bool force) {
            const int vpW = scrollArea->viewport() ? scrollArea->viewport()->width() : width();
            const bool wide = vpW >= 1300;
            if (!force && *lastWide == (wide ? 1 : 0) && *lastRole == m_role)
                return;
            *lastWide = wide ? 1 : 0;
            *lastRole = m_role;

            auto clearLayoutItems = [](QLayout *layout) {
                while (QLayoutItem *item = layout->takeAt(0))
                    delete item;
            };
            clearLayoutItems(leftCol);
            clearLayoutItems(rightCol);
            clearLayoutItems(cardsGrid);

            for (UiKit::CollapsibleSection *sec : sections)
                sec->setStretchable(false);

            if (wide) {
                auto *leftBottom = (m_role == 0) ? roleSec : systemSec;
                auto *rightBottom = (m_role == 0) ? paymentSec : roleSec;
                leftBottom->setStretchable(true);
                rightBottom->setStretchable(true);

                leftCol->addWidget(appearanceSec, 0);
                leftCol->addWidget(systemSec, m_role == 0 ? 0 : 1);
                if (m_role == 0) leftCol->addWidget(roleSec, 1);

                rightCol->addWidget(networkSec, 0);
                if (m_role == 0) rightCol->addWidget(paymentSec, 1);
                else rightCol->addWidget(roleSec, 1);

                leftStack->show();
                rightStack->show();
                cardsGrid->addWidget(leftStack, 0, 0);
                cardsGrid->addWidget(rightStack, 0, 1);
                cardsGrid->addWidget(storageSec, 1, 0, 1, 2);
                cardsGrid->setRowStretch(0, 0);
                cardsGrid->setRowStretch(1, 0);
                cardsGrid->setRowStretch(2, 1);
            } else {
                leftStack->hide();
                rightStack->hide();
                int row = 0;
                cardsGrid->addWidget(appearanceSec, row++, 0, 1, 2);
                cardsGrid->addWidget(networkSec, row++, 0, 1, 2);
                cardsGrid->addWidget(systemSec, row++, 0, 1, 2);
                if (m_role == 0) cardsGrid->addWidget(paymentSec, row++, 0, 1, 2);
                cardsGrid->addWidget(roleSec, row++, 0, 1, 2);
                cardsGrid->addWidget(storageSec, row++, 0, 1, 2);
                cardsGrid->setRowStretch(0, 0);
                cardsGrid->setRowStretch(1, 0);
                cardsGrid->setRowStretch(2, 0);
                cardsGrid->setRowStretch(row, 1);
            }
            cardsGrid->activate();
        };
        m_relayoutSettings = [relayoutSettings] { relayoutSettings(true); };
        new SettingsResponsiveFilter(scrollArea->viewport(), relayoutSettings);
        relayoutSettings(true);

        // VSCode 风格设置搜索：实时筛选分组并在命中时自动展开
        connect(m_settingsSearchEdit, &QLineEdit::textChanged, this,
                [this, sections, paymentSec](const QString &query) {
            const QString q = query.trimmed();
            for (UiKit::CollapsibleSection *sec : sections) {
                if (sec == paymentSec && m_role != 0) {
                    sec->setVisible(false);
                    continue;
                }
                const bool matched = sec->matchesFilter(q);
                sec->setVisible(matched);
                if (matched && !q.isEmpty())
                    sec->setExpanded(true);
            }
        });

        // 悬浮“保存并应用”按钮（仅在存在未保存更改时显示，无底部页脚面板）
        m_applySettingsBtn = new QPushButton(QStringLiteral("保存并应用"), w);
        m_applySettingsBtn->setObjectName(QStringLiteral("settingsFloatingSaveBtn"));
        UiKit::setButtonVariant(m_applySettingsBtn, QStringLiteral("primary"));
        auto *saveShadow = new QGraphicsDropShadowEffect(m_applySettingsBtn);
        saveShadow->setBlurRadius(16);
        saveShadow->setOffset(0, 3);
        saveShadow->setColor(QColor(0, 0, 0, 80));
        m_applySettingsBtn->setGraphicsEffect(saveShadow);
        m_applySettingsBtn->hide();
        new SettingsFloatingButtonFilter(w, m_applySettingsBtn);

        m_tabs->addTab(w, QStringLiteral("设置"));
        m_tabIndexSettings = m_tabs->indexOf(w);

        // 当前值回显
        m_themeCombo->setCurrentIndex(qMax(0, m_themeCombo->findData(m_themeMode)));
        m_backdropCombo->setCurrentIndex(qMax(0, m_backdropCombo->findData(m_backdropType)));
        m_animationCombo->setCurrentIndex(qMax(0, m_animationCombo->findData(m_animationLevel)));

        const auto onSettingEdited = [this] { updateSettingsSaveButtonVisibility(); };
        connect(m_themeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, onSettingEdited);
        connect(m_backdropCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, onSettingEdited);
        connect(m_animationCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, onSettingEdited);
        connect(m_trayEnabledCheck, &QCheckBox::toggled, this, onSettingEdited);
        connect(m_closeToTrayCheck, &QCheckBox::toggled, this, onSettingEdited);
        connect(m_autoStartCheck, &QCheckBox::toggled, this, onSettingEdited);
        connect(m_networkPortSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, onSettingEdited);
        connect(m_deleteTaskPasswordEdit, &QLineEdit::textChanged, this, onSettingEdited);
        connect(m_requireClientConfirmCheck, &QCheckBox::toggled, this, onSettingEdited);
        connect(m_databaseDirEdit, &QLineEdit::textChanged, this, onSettingEdited);
        connect(m_backupIntervalSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, onSettingEdited);
        connect(m_backupMaxSizeSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, onSettingEdited);
        connect(m_cardPriceSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, onSettingEdited);
        connect(m_shellPriceSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, onSettingEdited);
        connect(m_ropePriceSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, onSettingEdited);
        connect(m_photoPriceSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, onSettingEdited);

        updateSettingsSaveButtonVisibility();

        if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_SETTINGS_DIRTY")) {
            QTimer::singleShot(300, this, [this] {
                if (m_trayEnabledCheck) m_trayEnabledCheck->toggle();
            });
        }
        connect(m_applySettingsBtn, &QPushButton::clicked, this, [this]{
            QString databaseError;
            if (!applyDatabaseDirectory(m_databaseDirEdit->text(), &databaseError)) {
                QMessageBox::warning(this, QStringLiteral("数据库路径切换失败"), databaseError);
                m_databaseDirEdit->setText(QDir::toNativeSeparators(m_databaseDir));
                return;
            }
            int theme = m_themeCombo->currentData().toInt();
            int bd = m_backdropCombo->currentData().toInt();
            int animLevel = m_animationCombo->currentData().toInt();
            const bool requestedAutoStart = m_autoStartCheck->isChecked();
            const int requestedPort = m_networkPortSpin->value();
            QString autoStartError;
            if (!setAutoStartEnabled(requestedAutoStart, &autoStartError)) {
                QMessageBox::warning(this, QStringLiteral("开机自启动设置失败"), autoStartError);
                m_autoStartCheck->setChecked(m_autoStart);
                return;
            }
            m_themeMode = theme;
            m_backdropType = bd;
            m_animationLevel = animLevel;
            UiKit::setAnimationLevel(static_cast<UiKit::AnimationLevel>(m_animationLevel));
            m_trayEnabled = m_trayEnabledCheck->isChecked();
            m_closeToTray = m_closeToTrayCheck->isChecked();
            m_autoStart = requestedAutoStart;
            if (m_backupIntervalSpin) m_backupIntervalHours = m_backupIntervalSpin->value();
            if (m_backupMaxSizeSpin) m_backupMaxSizeMb = m_backupMaxSizeSpin->value();
            m_cardPriceCents = qRound(m_cardPriceSpin->value() * 100.0);
            m_shellPriceCents = qRound(m_shellPriceSpin->value() * 100.0);
            m_ropePriceCents = qRound(m_ropePriceSpin->value() * 100.0);
            m_photoPriceCents = qRound(m_photoPriceSpin->value() * 100.0);
            m_deleteTaskPassword = m_deleteTaskPasswordEdit->text();
            m_requireClientConfirm = m_requireClientConfirmCheck->isChecked();
            if (m_netServer)
                m_netServer->setRequireClientConfirmation(m_requireClientConfirm);

            const int previousPort = m_role == 0 ? m_masterPort : m_slavePort;
            const bool portChanged = requestedPort != previousPort
                                     || m_masterPort != m_slavePort;
            m_masterPort = requestedPort;
            m_slavePort = requestedPort;
            if (portChanged && m_role == 0 && m_netServer) {
                const bool wasListening = m_netServer->isListening();
                m_netServer->stop();
                if (wasListening && !m_netServer->start(m_masterPort)) {
                    m_masterPort = previousPort;
                    m_slavePort = previousPort;
                    m_networkPortSpin->setValue(previousPort);
                    m_netServer->start(previousPort);
                    updateListenUi();
                    QMessageBox::warning(this, QStringLiteral("监听端口设置失败"),
                                         QStringLiteral("端口 %1 无法监听，已恢复为 %2。")
                                             .arg(requestedPort).arg(previousPort));
                    return;
                }
                updateListenUi();
            } else if (portChanged && m_role == 1 && m_netClient) {
                m_netClient->disconnectFromServer();
                m_netClient->setServer(m_slaveHost, m_slavePort);
                if (!m_slaveHost.isEmpty()) m_netClient->connectToServer();
                updateConnectUi();
            }
            if (m_connectionPortLabel)
                m_connectionPortLabel->setText(QStringLiteral("端口: %1").arg(m_slavePort));
            applyTheme(theme);
            applyWindowBackdrop(bd);
            applyTraySettings();
            saveSettings();
            if (!m_dbPath.isEmpty()) {
                const QString backupDir = QDir(QFileInfo(m_dbPath).absolutePath())
                                              .filePath(QStringLiteral(".backups"));
                const QString dbBase = QFileInfo(m_dbPath).completeBaseName();
                BackupManager::pruneAutoBackups(
                    backupDir, dbBase, qint64(m_backupMaxSizeMb) * 1024LL * 1024LL);
                ensureScheduledDatabaseBackup();
            }
            if (m_netServer) m_netServer->broadcast(paymentConfigMessage());
            logOperation(QStringLiteral("保存设置"),
                         QStringLiteral("主题=%1 背景=%2")
                             .arg(theme == 0 ? QStringLiteral("亮色")
                                  : theme == 1 ? QStringLiteral("暗色") : QStringLiteral("跟随系统"))
                             .arg(bd == 0 ? QStringLiteral("无")
                                  : bd == 1 ? QStringLiteral("Mica")
                                  : bd == 2 ? QStringLiteral("Mica Alt")
                                  : QStringLiteral("Acrylic")));
            updateRegistrationFormState();
            updateSettingsSaveButtonVisibility();
            showTempStatus(QStringLiteral("设置已保存并应用"));
        });
        connect(applyRoleBtn, &QPushButton::clicked, this, [this]{
            int newRole = m_roleCombo->currentData().toInt();
            if (newRole == m_role) {
                showTempStatus(QStringLiteral("当前已是该角色"));
                return;
            }
            applyRole(newRole);
            if (m_role != newRole) return;
            logOperation(QStringLiteral("切换角色"),
                          newRole == 0 ? QStringLiteral("登记端 → 管理端") : QStringLiteral("管理端 → 登记端"));
            showTempStatus(newRole == 0 ? QStringLiteral("已切换为管理端") :
                                          QStringLiteral("已切换为登记端"));
        });
    }

}
