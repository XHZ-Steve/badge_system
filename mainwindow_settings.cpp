#include "mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPropertyAnimation>
#include <QResizeEvent>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTimer>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

// 设置页的标准折叠分组：使用三角箭头而不是勾选框，
// 折叠只影响内容可见性，不会意外禁用密码、金额等编辑控件。
class CollapsibleGroupBox : public QGroupBox
{
public:
    explicit CollapsibleGroupBox(const QString &title, QWidget *parent = nullptr)
        : QGroupBox(title, parent)
    {
        m_toggle = new QToolButton(this);
        m_toggle->setAutoRaise(true);
        m_toggle->setCheckable(true);
        m_toggle->setChecked(true);
        m_toggle->setArrowType(Qt::DownArrow);
        m_toggle->setCursor(Qt::PointingHandCursor);
        m_toggle->setToolTip(QStringLiteral("收起"));
        m_animation = new QPropertyAnimation(this, "maximumHeight", this);
        m_animation->setDuration(240);
        m_animation->setEasingCurve(QEasingCurve::InOutCubic);
        connect(m_animation, &QPropertyAnimation::finished, this, [this] {
            const bool expanded = m_toggle->isChecked();
            setContentVisible(expanded);
            if (expanded) setMaximumHeight(QWIDGETSIZE_MAX);
            updateGeometry();
        });
        connect(m_toggle, &QToolButton::toggled, this, [this](bool expanded) {
            setExpanded(expanded);
        });
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QGroupBox::resizeEvent(event);
        const int side = 22;
        m_toggle->setGeometry(qMax(4, width() - side - 8), 1, side, side);
        m_toggle->raise();
    }

private:
    void setExpanded(bool expanded)
    {
        m_toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        m_toggle->setToolTip(expanded ? QStringLiteral("收起") : QStringLiteral("展开"));
        m_animation->stop();
        const int startHeight = qMax(28, height());
        int targetHeight = 28;
        if (expanded) {
            setContentVisible(true);
            setMaximumHeight(QWIDGETSIZE_MAX);
            targetHeight = qMax(48, sizeHint().height());
        }
        setMaximumHeight(startHeight);
        m_animation->setStartValue(startHeight);
        m_animation->setEndValue(targetHeight);
        m_animation->start();
    }

    void setContentVisible(bool visible)
    {
        const auto children = findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
        for (QWidget *child : children) {
            if (child != m_toggle) child->setVisible(visible);
        }
    }

    QToolButton *m_toggle = nullptr;
    QPropertyAnimation *m_animation = nullptr;
};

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
        m_trayIcon->setToolTip(QStringLiteral("人员管理与胸卡制作 · %1")
                                   .arg(m_role == 0 ? QStringLiteral("管理端")
                                                    : QStringLiteral("登记端")));
        auto *menu = new QMenu(this);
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
    m_trayIcon->setToolTip(QStringLiteral("人员管理与胸卡制作 · %1")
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
        || m_trayEnabledCheck->isChecked() != m_trayEnabled
        || m_closeToTrayCheck->isChecked() != m_closeToTray
        || m_autoStartCheck->isChecked() != m_autoStart
        || normalizedPath(m_databaseDirEdit->text()) != normalizedPath(m_databaseDir)
        || qRound(m_cardPriceSpin->value() * 100.0) != m_cardPriceCents
        || qRound(m_shellPriceSpin->value() * 100.0) != m_shellPriceCents
        || qRound(m_ropePriceSpin->value() * 100.0) != m_ropePriceCents
        || qRound(m_photoPriceSpin->value() * 100.0) != m_photoPriceCents
        || (m_deleteTaskPasswordEdit
            && m_deleteTaskPasswordEdit->text() != m_deleteTaskPassword)
        || (m_networkPortSpin
            && m_networkPortSpin->value() != (m_role == 0 ? m_masterPort : m_slavePort));
}

void MainWindow::restoreSettingsEditors()
{
    if (!m_themeCombo) return;
    m_themeCombo->setCurrentIndex(m_themeCombo->findData(m_themeMode));
    m_backdropCombo->setCurrentIndex(m_backdropCombo->findData(m_backdropType));
    m_trayEnabledCheck->setChecked(m_trayEnabled);
    m_closeToTrayCheck->setChecked(m_closeToTray);
    m_autoStartCheck->setChecked(m_autoStart);
    m_databaseDirEdit->setText(QDir::toNativeSeparators(m_databaseDir));
    m_cardPriceSpin->setValue(m_cardPriceCents / 100.0);
    m_shellPriceSpin->setValue(m_shellPriceCents / 100.0);
    m_ropePriceSpin->setValue(m_ropePriceCents / 100.0);
    m_photoPriceSpin->setValue(m_photoPriceCents / 100.0);
    if (m_deleteTaskPasswordEdit) m_deleteTaskPasswordEdit->setText(m_deleteTaskPassword);
    if (m_networkPortSpin)
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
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
    if (m_themeMode < 0 || m_themeMode > 2) m_themeMode = 2;
    if (m_backdropType < 0 || m_backdropType > 5) m_backdropType = 0;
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
    m_databaseDir = obj.value(QStringLiteral("database_directory")).toString().trimmed();
    m_trayEnabled = obj.value(QStringLiteral("tray_enabled")).toBool(true);
    m_closeToTray = obj.value(QStringLiteral("close_to_tray")).toBool(true);
    m_autoStart = obj.value(QStringLiteral("auto_start")).toBool(false);
}

void MainWindow::saveSettings()
{
    QJsonObject obj;
    obj[QStringLiteral("theme_mode")] = m_themeMode;
    obj[QStringLiteral("backdrop_type")] = m_backdropType;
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
    obj[QStringLiteral("database_directory")] = m_databaseDir;
    obj[QStringLiteral("tray_enabled")] = m_trayEnabled;
    obj[QStringLiteral("close_to_tray")] = m_closeToTray;
    obj[QStringLiteral("auto_start")] = m_autoStart;
    QFile f(settingsFilePath());
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(obj).toJson());
} void MainWindow::applyTheme(int themeMode)
{
    bool dark = false;
    if (themeMode == 1) {
        dark = true;
    } else if (themeMode == 2) {
        // 跟随系统: 自动检测 Windows 深浅色设置
        Qt::ColorScheme cs = QGuiApplication::styleHints()->colorScheme();
        dark = (cs == Qt::ColorScheme::Dark);
    }
    // 仅在需要时切换样式, 避免每次都强制全应用 polish 造成控件重排/重叠
    if (qApp->style()->objectName() != QStringLiteral("fusion"))
        qApp->setStyle(QStringLiteral("Fusion"));

    // 透明背景(Mica/Acrylic等)下切换主题容易残留旧帧导致文字/控件重叠:
    // 先恢复不透明 -> 应用配色 -> 强制全窗口重绘 -> 再恢复透明并重设背景材质
    bool wasTranslucent = testAttribute(Qt::WA_TranslucentBackground);
    if (wasTranslucent)
        setAttribute(Qt::WA_TranslucentBackground, false);

    if (dark) {
        // VSCode 暗色风格: 以纯黑(#1e1e1e)为主
        QPalette p = qApp->style()->standardPalette();
        p.setColor(QPalette::Window, QColor(30, 30, 30));          // #1e1e1e
        p.setColor(QPalette::WindowText, QColor(212, 212, 212));   // #d4d4d4
        p.setColor(QPalette::Base, QColor(37, 37, 38));            // #252526 输入/表格底
        p.setColor(QPalette::AlternateBase, QColor(45, 45, 48));
        p.setColor(QPalette::Text, QColor(212, 212, 212));
        p.setColor(QPalette::Button, QColor(51, 51, 51));          // #333333
        p.setColor(QPalette::ButtonText, QColor(212, 212, 212));
        p.setColor(QPalette::BrightText, QColor(255, 100, 100));
        p.setColor(QPalette::Highlight, QColor(0, 122, 204));      // #007acc VSCode 蓝
        p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipBase, QColor(37, 37, 38));
        p.setColor(QPalette::ToolTipText, QColor(212, 212, 212));
        p.setColor(QPalette::PlaceholderText, QColor(128, 128, 128));
        p.setColor(QPalette::Link, QColor(79, 140, 201));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(110, 110, 110));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(110, 110, 110));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(110, 110, 110));
        qApp->setPalette(p);
        // QSS 补充细节: 仅设置结构型控件(菜单/表头/滚动条/下拉弹窗等),
        // 不再给 QLineEdit/QComboBox/QSpinBox 设置背景边框,
        // 避免 editable 下拉框/数字框的内嵌编辑框被二次套用样式导致文字与边框重叠
        qApp->setStyleSheet(QStringLiteral(
            "QTabWidget#mainWorkspaceTabs{background:#1e1e1e;}"
            "QMenuBar{background:#1e1e1e;color:#d4d4d4;}"
            "QMenuBar::item:selected{background:#3c3c3c;}"
            "QMenu{background:#252526;color:#d4d4d4;border:1px solid #3c3c3c;}"
            "QMenu::item:selected{background:#094771;}"
            "QHeaderView::section{background:#252526;color:#d4d4d4;border:none;border-right:1px solid #3c3c3c;border-bottom:1px solid #3c3c3c;}"
            "QTableWidget,QTableView{gridline-color:#3c3c3c;}"
            // 表格选中柔和色(VSCode 风格), 替代刺眼的纯蓝填充
            "QTableView::item:selected{background:#264f78;color:#ffffff;}"
            "QTableView::item:selected:!active{background:#37373d;color:#d4d4d4;}"
            // 页面容器必须填充实心背景: 透明背景(Mica/Acrylic)下若 pane 透明, 切换标签页时
            // 旧页面内容不擦除会残留堆叠(日志页在最底层/控件相互覆盖)
            "QTabWidget::pane{background:#1e1e1e;border:1px solid #3c3c3c;}"
            "QTabBar{background:#1e1e1e;}"
            "QTabBar::tab{background:#2d2d30;color:#969696;padding:6px 14px;border:none;}"
            "QTabBar::tab:selected{background:#1e1e1e;color:#ffffff;}"
            "QComboBox QAbstractItemView{background:#252526;color:#d4d4d4;selection-background-color:#094771;}"
            "QGroupBox{border:1px solid #3c3c3c;margin-top:12px;}"
            "QGroupBox::title{subcontrol-origin:margin;left:8px;padding:0 4px;color:#d4d4d4;}"
            "QScrollBar:vertical{background:#1e1e1e;width:12px;margin:0;}"
            "QScrollBar::handle:vertical{background:#3c3c3c;min-height:30px;border-radius:6px;}"
            "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}"
            "QScrollBar:horizontal{background:#1e1e1e;height:12px;margin:0;}"
            "QScrollBar::handle:horizontal{background:#3c3c3c;min-width:30px;border-radius:6px;}"
            "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{width:0;}"
            "QStatusBar{background:#007acc;color:#ffffff;}"
            "QFrame#badgeZoomOverlay{background:rgba(30,30,30,225);border:1px solid #666;border-radius:7px;}"
            "QToolTip{background:#252526;color:#d4d4d4;border:1px solid #3c3c3c;}"));
    } else {
        // VSCode 亮色风格: 以白色为主
        // 从 Fusion 标准调色板重新开始，避免暗色主题中未显式覆盖的 Mid/Dark/Shadow
        // 等角色残留在 TabBar、边框和滑块上。
        QPalette p = qApp->style()->standardPalette();
        p.setColor(QPalette::Window, QColor(255, 255, 255));
        p.setColor(QPalette::WindowText, QColor(51, 51, 51));
        p.setColor(QPalette::Base, QColor(255, 255, 255));
        p.setColor(QPalette::AlternateBase, QColor(245, 245, 245));
        p.setColor(QPalette::Text, QColor(51, 51, 51));
        p.setColor(QPalette::Button, QColor(243, 243, 243));
        p.setColor(QPalette::ButtonText, QColor(51, 51, 51));
        p.setColor(QPalette::BrightText, QColor(200, 0, 0));
        p.setColor(QPalette::Highlight, QColor(0, 122, 204));
        p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipBase, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipText, QColor(51, 51, 51));
        p.setColor(QPalette::PlaceholderText, QColor(150, 150, 150));
        p.setColor(QPalette::Link, QColor(0, 102, 204));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(160, 160, 160));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(160, 160, 160));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(160, 160, 160));
        qApp->setPalette(p);
        // 亮色: 状态栏 VSCode 蓝 + 页面容器实心白底(防止透明背景下切换标签页残留覆盖)
        //       + 表格选中柔和淡蓝
        qApp->setStyleSheet(QStringLiteral(
            "QTabWidget#mainWorkspaceTabs{background:#ffffff;}"
            "QStatusBar{background:#007acc;color:#ffffff;}"
            "QTabWidget::pane{background:#ffffff;border:1px solid #e0e0e0;}"
            "QTabBar{background:#f3f3f3;}"
            "QTabBar::tab{background:#e7e7e7;color:#555;padding:6px 14px;border:none;border-right:1px solid #d6d6d6;}"
            "QTabBar::tab:selected{background:#ffffff;color:#111;}"
            "QTabBar::tab:hover:!selected{background:#ededed;color:#222;}"
            "QMenuBar{background:#f3f3f3;color:#333;}"
            "QMenu{background:#ffffff;color:#333;border:1px solid #ccc;}"
            "QMenu::item:selected{background:#cce8ff;}"
            "QHeaderView::section{background:#f3f3f3;color:#333;border:none;border-right:1px solid #ddd;border-bottom:1px solid #ddd;}"
            "QComboBox QAbstractItemView{background:#ffffff;color:#333;selection-background-color:#cce8ff;selection-color:#111;}"
            "QGroupBox{border:1px solid #d4d4d4;margin-top:12px;}"
            "QGroupBox::title{subcontrol-origin:margin;left:8px;padding:0 4px;color:#333;}"
            "QTableView::item:selected{background:#cce8ff;color:#1a1a1a;}"
            "QTableView::item:selected:!active{background:#e8f1fa;color:#333333;}"
            "QFrame#badgeZoomOverlay{background:rgba(255,255,255,235);border:1px solid #aaa;border-radius:7px;}"));
    }

    if (m_tabs && m_tabs->tabBar()) {
        QPalette tabPalette = m_tabs->palette();
        const QColor workspaceColor = dark ? QColor(30, 30, 30) : QColor(255, 255, 255);
        tabPalette.setColor(QPalette::Window, workspaceColor);
        tabPalette.setColor(QPalette::Base, workspaceColor);
        m_tabs->setPalette(tabPalette);
        m_tabs->setAutoFillBackground(true);
        m_tabs->tabBar()->setPalette(tabPalette);
        m_tabs->tabBar()->setAutoFillBackground(true);
        m_tabs->tabBar()->style()->unpolish(m_tabs->tabBar());
        m_tabs->tabBar()->style()->polish(m_tabs->tabBar());
        m_tabs->style()->unpolish(m_tabs);
        m_tabs->style()->polish(m_tabs);
        m_tabs->tabBar()->update();
        m_tabs->update();
    }

    // 强制全窗口(含子控件)重绘, 消除切换残留/重叠
    const auto widgets = findChildren<QWidget*>();
    for (QWidget *w : widgets) w->update();
    update();

    // 同步 DWM 标题栏/边框深浅色
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    BOOL dm = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm)); // DWMWA_USE_IMMERSIVE_DARK_MODE
#endif

    // 恢复透明背景并重设窗口背景材质
    if (wasTranslucent) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        applyWindowBackdrop(m_backdropType);
    }
}

// 应用 Windows 窗口背景材质:
//   0=无  1=Mica  2=Mica Alt  3=Acrylic(亚克力)  4=Tabbed(选项卡背景)  5=自动(系统默认)
void MainWindow::applyWindowBackdrop(int type)
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    bool transparent = false;
    bool ok = true;

    // 根据当前主题选择亚克力着色(暗色=黑色着色, 亮色=白色着色)
    bool dark = (m_themeMode == 1)
        || (m_themeMode == 2 && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);

    if (type == 0) {
        // 无: DWM None
        DWORD b = 1; // DWMSBT_NONE
        DwmSetWindowAttribute(hwnd, 38, &b, sizeof(b));
    } else if (type == 5) {
        // 自动: 系统默认
        DWORD b = 0; // DWMSBT_AUTO
        DwmSetWindowAttribute(hwnd, 38, &b, sizeof(b));
    } else if (type == 1 || type == 2 || type == 4) {
        // Mica=2 / Mica Alt=3 / Tabbed=4 (DWMWA_SYSTEMBACKDROP_TYPE=38, Win11 22000+)
        DWORD b = (type == 1) ? 2 : (type == 2) ? 3 : 4;
        HRESULT hr = DwmSetWindowAttribute(hwnd, 38, &b, sizeof(b));
        if (FAILED(hr)) {
            ok = false;
        } else {
            transparent = true;
        }
    } else if (type == 3) {
        // Acrylic(亚克力): SetWindowCompositionAttribute / WCA_ACCENT_POLICY(19) / ACCENT_ENABLE_ACRYLICBLURBEHIND(4)
        // (Win10 1803+ 可用, Win11 继续支持)
        typedef struct { DWORD nAccentState; DWORD nFlags; DWORD nColor; DWORD nAnimationId; } AcrylicAccentPolicy;
        typedef struct { DWORD nAttribute; PVOID pData; ULONG ulDataSize; } AcrylicAttrData;
        typedef BOOL (WINAPI *FnSetWindowCompositionAttribute)(HWND, AcrylicAttrData*);
        HMODULE hUser = GetModuleHandleW(L"user32.dll");
        if (hUser) {
            FnSetWindowCompositionAttribute fn =
                (FnSetWindowCompositionAttribute)GetProcAddress(hUser, "SetWindowCompositionAttribute");
            if (fn) {
                // 0x00AABBGGRR: alpha 0xCC(80%) + 着色色(暗色黑/亮色白)
                AcrylicAccentPolicy policy = { 4, 2, dark ? 0xCC000000u : 0xCCFFFFFFu, 0 };
                AcrylicAttrData data = { 19, &policy, sizeof(policy) };
                if (!fn(hwnd, &data)) ok = false;
                else transparent = true;
            } else {
                ok = false;
            }
        } else {
            ok = false;
        }
    }

    setAttribute(Qt::WA_TranslucentBackground, transparent);
    if (!ok) {
        showTempStatus(QStringLiteral("当前系统不支持该背景效果(需 Windows 11 / Win10 1803+)"));
    }
    update();
#else
    Q_UNUSED(type);
#endif
}

// ========== 主从机: 角色 / 网络 ==========

// 配件列表显示文本

void MainWindow::buildSettingsPage()
{
    // ======================= TAB6 设置 =======================
    {
        auto *w = new QWidget;
        auto *vl = new QVBoxLayout(w);

        auto *grp = new CollapsibleGroupBox(QStringLiteral("外观设置"));
        auto *fl = new QFormLayout(grp);

        m_themeCombo = new QComboBox;
        m_themeCombo->addItem(QStringLiteral("亮色"), 0);
        m_themeCombo->addItem(QStringLiteral("暗色"), 1);
        m_themeCombo->addItem(QStringLiteral("跟随系统"), 2);
        fl->addRow(QStringLiteral("主题模式:"), m_themeCombo);

        m_backdropCombo = new QComboBox;
        m_backdropCombo->addItem(QStringLiteral("无"), 0);
        m_backdropCombo->addItem(QStringLiteral("Mica"), 1);
        m_backdropCombo->addItem(QStringLiteral("Mica Alt"), 2);
        m_backdropCombo->addItem(QStringLiteral("Acrylic(亚克力)"), 3);
        m_backdropCombo->addItem(QStringLiteral("Tabbed(选项卡)"), 4);
        m_backdropCombo->addItem(QStringLiteral("自动(系统默认)"), 5);
        fl->addRow(QStringLiteral("窗口背景(Windows 11):"), m_backdropCombo);
        vl->addWidget(grp);

        auto *systemGrp = new CollapsibleGroupBox(QStringLiteral("系统集成"));
        auto *systemLayout = new QVBoxLayout(systemGrp);
        m_trayEnabledCheck = new QCheckBox(QStringLiteral("启用系统托盘"));
        m_closeToTrayCheck = new QCheckBox(QStringLiteral("关闭主窗口时最小化到托盘"));
        m_autoStartCheck = new QCheckBox(QStringLiteral("登录 Windows 后自动启动（后台运行）"));
        m_trayEnabledCheck->setChecked(m_trayEnabled);
        m_closeToTrayCheck->setChecked(m_closeToTray);
        m_autoStartCheck->setChecked(m_autoStart);
        systemLayout->addWidget(m_trayEnabledCheck);
        systemLayout->addWidget(m_closeToTrayCheck);
        systemLayout->addWidget(m_autoStartCheck);
        auto *systemHint = new QLabel(QStringLiteral(
            "托盘菜单可恢复窗口、打开设置或彻底退出；开机启动时不会再次弹出角色选择。"));
        systemHint->setWordWrap(true);
        systemHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        systemLayout->addWidget(systemHint);
        vl->addWidget(systemGrp);

        auto *networkGrp = new CollapsibleGroupBox(QStringLiteral("网络设置"));
        auto *networkForm = new QFormLayout(networkGrp);
        m_networkPortSpin = new QSpinBox;
        m_networkPortSpin->setRange(1024, 65535);
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
        m_networkPortSpin->setMaximumWidth(220);
        m_networkPortSpin->setToolTip(QStringLiteral(
            "管理端与登记端必须使用相同端口；保存后会自动重启当前网络连接"));
        networkForm->addRow(QStringLiteral("局域网监听端口:"), m_networkPortSpin);
        m_settingsConnectionHost = new QWidget;
        auto *settingsConnectionLayout = new QVBoxLayout(m_settingsConnectionHost);
        settingsConnectionLayout->setContentsMargins(0, 0, 0, 0);
        m_settingsConnectionHost->hide();
        networkForm->addRow(m_settingsConnectionHost);
        m_deleteTaskPasswordEdit = new QLineEdit(m_deleteTaskPassword);
        m_deleteTaskPasswordEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        m_deleteTaskPasswordEdit->setClearButtonEnabled(true);
        m_deleteTaskPasswordEdit->setMaximumWidth(320);
        m_deleteTaskPasswordEdit->setPlaceholderText(QStringLiteral("留空则登记端删除时不验证"));
        m_deleteTaskPasswordEdit->setToolTip(QStringLiteral(
            "由管理端设置并下发；登记端删除本机任务时需要输入"));
        m_deleteTaskPasswordEdit->setEnabled(m_role == 0);
        networkForm->addRow(QStringLiteral("登记端删除密码:"), m_deleteTaskPasswordEdit);
        auto *networkHint = new QLabel(QStringLiteral(
            "管理端在此端口监听登记请求；登记端使用同一端口连接管理端。"));
        networkHint->setWordWrap(true);
        networkHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        networkForm->addRow(QString(), networkHint);
        vl->addWidget(networkGrp);

        auto *storageGrp = new CollapsibleGroupBox(QStringLiteral("数据存储"));
        auto *storageForm = new QFormLayout(storageGrp);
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
        pathLayout->addWidget(m_databaseDirEdit, 1);
        pathLayout->addWidget(browseDatabaseDirBtn);
        pathLayout->addWidget(resetDatabaseDirBtn);
        storageForm->addRow(QStringLiteral("数据库目录:"), pathRow);
        auto *storageHint = new QLabel(QStringLiteral(
            "管理端使用 students.db，登记端使用 slave.db。切换到空目录时会自动迁移当前数据库。"));
        storageHint->setWordWrap(true);
        storageHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        storageForm->addRow(QString(), storageHint);
        vl->addWidget(storageGrp);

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

        m_paymentSettingsGroup = new CollapsibleGroupBox(QStringLiteral("收费设置 · 管理端统一下发"));
        auto *paymentForm = new QFormLayout(m_paymentSettingsGroup);
        auto makePriceSpin = [](int cents) {
            auto *spin = new QDoubleSpinBox;
            spin->setRange(0.0, 999.0);
            spin->setDecimals(2);
            spin->setSingleStep(0.5);
            spin->setSuffix(QStringLiteral(" 元"));
            spin->setValue(cents / 100.0);
            spin->setMaximumWidth(220);
            return spin;
        };
        m_cardPriceSpin = makePriceSpin(m_cardPriceCents);
        m_shellPriceSpin = makePriceSpin(m_shellPriceCents);
        m_ropePriceSpin = makePriceSpin(m_ropePriceCents);
        m_photoPriceSpin = makePriceSpin(m_photoPriceCents);
        paymentForm->addRow(QStringLiteral("基础卡片:"), m_cardPriceSpin);
        paymentForm->addRow(QStringLiteral("卡壳:"), m_shellPriceSpin);
        paymentForm->addRow(QStringLiteral("挂绳:"), m_ropePriceSpin);
        paymentForm->addRow(QStringLiteral("打印照片:"), m_photoPriceSpin);
        vl->addWidget(m_paymentSettingsGroup);

        // --- 客户端角色切换 (立即生效) ---
        auto *roleGrp = new CollapsibleGroupBox(QStringLiteral("客户端角色"));
        auto *roleL = new QFormLayout(roleGrp);
        m_roleCombo = new QComboBox;
        m_roleCombo->addItem(QStringLiteral("管理端"), 0);
        m_roleCombo->addItem(QStringLiteral("登记端"), 1);
        m_roleCombo->setCurrentIndex(m_role);
        roleL->addRow(QStringLiteral("本机角色:"), m_roleCombo);
        auto *applyRoleBtn = new QPushButton(QStringLiteral("应用角色"));
        applyRoleBtn->setStyleSheet(QStringLiteral("font-weight:bold;padding:5px 18px;"));
        applyRoleBtn->setToolTip(QStringLiteral("切换后立即生效: 选项卡/数据库/网络按新角色重组"));
        roleL->addRow(applyRoleBtn);
        vl->addWidget(roleGrp);

        m_applySettingsBtn = new QPushButton(QStringLiteral("保存并应用"));
        m_applySettingsBtn->setStyleSheet(QStringLiteral("font-weight:bold;padding:6px 20px;"));
        vl->addWidget(m_applySettingsBtn, 0, Qt::AlignLeft);

        auto *tip = new QLabel(QStringLiteral(
            "说明:\n"
            " • 主题模式支持 亮色 / 暗色 / 跟随系统(自动检测 Windows 深浅色设置), 配色参考 VSCode\n"
            " • 窗口背景: Mica / Mica Alt / Acrylic(亚克力) / Tabbed 均为 Windows 11 的 DWM 材质效果\n"
            " • Acrylic 在 Windows 10 1803+ 也可用; 部分旧显卡/远程桌面下可能不显示, 可切回\"无\"\n"
            " • 数据库目录可自定义；管理端与登记端的数据文件按角色分别存储\n"
            " • 设置保存并应用后立即生效, 持久化存储在程序目录下的 settings.json"));
        tip->setWordWrap(true);
        tip->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        vl->addWidget(tip);
        vl->addStretch(1);

        m_tabs->addTab(w, QStringLiteral("设置"));
        m_tabIndexSettings = m_tabs->indexOf(w);

        // 当前值回显
        m_themeCombo->setCurrentIndex(m_themeMode);
        m_backdropCombo->setCurrentIndex(m_backdropType);
        connect(m_applySettingsBtn, &QPushButton::clicked, this, [this]{
            QString databaseError;
            if (!applyDatabaseDirectory(m_databaseDirEdit->text(), &databaseError)) {
                QMessageBox::warning(this, QStringLiteral("数据库路径切换失败"), databaseError);
                m_databaseDirEdit->setText(QDir::toNativeSeparators(m_databaseDir));
                return;
            }
            int theme = m_themeCombo->currentData().toInt();
            int bd = m_backdropCombo->currentData().toInt();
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
            m_trayEnabled = m_trayEnabledCheck->isChecked();
            m_closeToTray = m_closeToTrayCheck->isChecked();
            m_autoStart = requestedAutoStart;
            m_cardPriceCents = qRound(m_cardPriceSpin->value() * 100.0);
            m_shellPriceCents = qRound(m_shellPriceSpin->value() * 100.0);
            m_ropePriceCents = qRound(m_ropePriceSpin->value() * 100.0);
            m_photoPriceCents = qRound(m_photoPriceSpin->value() * 100.0);
            m_deleteTaskPassword = m_deleteTaskPasswordEdit->text();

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
            if (m_netServer) m_netServer->broadcast(paymentConfigMessage());
            logOperation(QStringLiteral("保存设置"),
                         QStringLiteral("主题=%1 背景=%2")
                             .arg(theme == 0 ? QStringLiteral("亮色")
                                  : theme == 1 ? QStringLiteral("暗色") : QStringLiteral("跟随系统"))
                             .arg(bd == 0 ? QStringLiteral("无")
                                  : bd == 1 ? QStringLiteral("Mica")
                                  : bd == 2 ? QStringLiteral("Mica Alt")
                                  : bd == 3 ? QStringLiteral("Acrylic")
                                  : bd == 4 ? QStringLiteral("Tabbed") : QStringLiteral("自动")));
            updateRegistrationFormState();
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
