#include "mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTimer>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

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
