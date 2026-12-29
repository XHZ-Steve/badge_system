#include "mainwindow.h"
#include "aboutdialog.h"
#include "backupmanager.h"
#include "uikit.h"
#include "commandpalette.h"
#include "operationlogview.h"
#include "tasktableutils.h"
#include "studenttableutils.h"
#include "studentimport.h"
#include "studentdialog.h"
#include "badgepreviewwidgets.h"
#include "badgetaglineedit.h"
#include "combofilter.h"
#include "printpreviewdialog.h"
#include "badgeprintgeometry.h"
#include "roledialog.h"
#include "networkaddresses.h"
#include "xlsxreader.h"
#include "accesscontrolimport.h"
#include "photoimporter.h"
#include "rosterimporter.h"
#include "rosterstaging.h"
#include "proofuploadserver.h"
#include "tableheaderbehavior.h"
#include "tablestatusdelegate.h"

#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QFrame>
#include <QSpinBox>
#include <QSlider>
#include <QGraphicsOpacityEffect>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsPathItem>
#include <QGraphicsTextItem>
#include <QProgressDialog>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QPlainTextEdit>
#include <QCheckBox>
#include <QTabWidget>
#include <QTabBar>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QMessageBox>
#include <QDateTime>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStandardPaths>
#include <QSettings>
#include <QStatusBar>
#include <QImage>
#include <QImageReader>
#include <QHostAddress>
#include <QHostInfo>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegion>
#include <QTableWidgetItem>
#include <QStyledItemDelegate>
#include <QHeaderView>
#include <QDateTime>
#include <QSqlQuery>
#include <QSqlError>
#include <QRadioButton>
#include <QButtonGroup>
#include <QPrinter>
#include <QPrintDialog>
#include <QPrinterInfo>
#include <QPageSize>
#include <QPageLayout>
#include <QFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QBuffer>
#include <QTextStream>
#include <QCloseEvent>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QScrollArea>
#include <QMenu>
#include <QMenuBar>
#include <QAction>
#include <QSystemTrayIcon>
#include <QLockFile>
#include <QMediaDevices>
#include <QCamera>
#include <QImageCapture>
#include <QMediaCaptureSession>
#include <QVideoWidget>
#include <QStackedWidget>
#include <QToolButton>
#include <QToolTip>
#include <QShortcut>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QTimer>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QProcess>
#include <QUrl>
#include <QItemSelectionModel>
#include <QSet>
#include <QtConcurrent>
#include <QFutureWatcher>
#include <QEvent>
#include <QCompleter>
#include <QAbstractItemModel>
#include <QMimeData>
#include <QStyleHints>
#include <QStyleFactory>
#include <QScreen>
#include <QSizePolicy>
#include <QPalette>
#include <QColor>
#include <QPointer>
#include <QListWidget>
#include <QTreeWidget>
#include <QSignalBlocker>
#include <QNetworkInterface>
#include <QHostInfo>
#include <QUuid>
#include <functional>
#include <cmath>
#include <limits>
#include <array>
#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif
#include <numeric>
#include <zlib.h>

namespace {
bool reasonRequiresProof(const QString &reason);
QString proofStorageKey(const QString &taskKey);
QByteArray normalizedProofImage(const QString &path, QString *error);
bool prepareRegistrationProof(TaskProto::PrintTask *task, const QString &databaseDir,
                              QString *error);
}

namespace {

static QString roleInstanceLockPath(int role)
{
    const QString fileName = role == 0
        ? QStringLiteral("BadgeSystem-management.lock")
        : QStringLiteral("BadgeSystem-registration.lock");
    return QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath(fileName);
}

static bool roleInstanceIsRunning(int role)
{
    QLockFile probe(roleInstanceLockPath(role));
    if (!probe.tryLock(0)) return true;
    probe.unlock();
    return false;
}

static QString databasePathForRole(const QString &directory, int role)
{
    return QDir(directory).filePath(role == 0 ? QStringLiteral("students.db")
                                               : QStringLiteral("slave.db"));
}

} // anonymous namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    m_statusResetTimer.setSingleShot(true);
    m_statusResetTimer.setInterval(3000);
    connect(&m_statusResetTimer, &QTimer::timeout, this, &MainWindow::updateTabStatus);
    resize(1240, 780);
    setWindowTitle(QStringLiteral("证好办"));
    m_startedFromAutoStart = QCoreApplication::arguments().contains(QStringLiteral("--autostart"));

    loadSettings(); // 先读取设置, 供角色对话框/设置页回显

    const bool uiPreview = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH");
    m_instanceGuardEnabled = !uiPreview;
    if (uiPreview) {
        if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_WIDE"))
            resize(1480, 820);
        const QString previewDbDir = qEnvironmentVariable("BADGE_UI_PREVIEW_DB_DIR").trimmed();
        m_databaseDir = previewDbDir.isEmpty()
            ? QFileInfo(qEnvironmentVariable("BADGE_UI_PREVIEW_PATH")).absolutePath()
            : previewDbDir;
        m_role = qEnvironmentVariable("BADGE_UI_PREVIEW_ROLE").compare(
                     QStringLiteral("management"), Qt::CaseInsensitive) == 0 ? 0 : 1;
        m_themeMode = qEnvironmentVariable("BADGE_UI_PREVIEW_THEME").compare(
                          QStringLiteral("light"), Qt::CaseInsensitive) == 0 ? 0 : 1;
        m_backdropType = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BACKDROP")
            ? qBound(0, qEnvironmentVariableIntValue("BADGE_UI_PREVIEW_BACKDROP"), 5)
            : 0;
        m_slaveHost.clear(); // UI 截图不对局域网主机发起连接
    }

    // 启动角色选择弹窗之前先应用已保存的主题，保证启动框与设置主题一致。
    applyTheme(m_themeMode);

    bool masterAvailable = true;
    bool registrationAvailable = true;
    if (m_instanceGuardEnabled) {
        masterAvailable = !roleInstanceIsRunning(0);
        registrationAvailable = !roleInstanceIsRunning(1);
        if (!masterAvailable && !registrationAvailable) {
            QMessageBox::warning(nullptr, QStringLiteral("无法启动"),
                                 QStringLiteral("管理端与登记端均已在运行，本次启动已取消。"));
            m_startupAllowed = false;
            return;
        }
    }

    // 启动角色选择: 管理端 / 登记端；BADGE_UI_ROLE_TEST 仅供冷启动回归验收，
    // 自动确认真实角色弹窗后继续构建完整主界面。
    const bool roleStartupTest = qEnvironmentVariableIsSet("BADGE_UI_ROLE_TEST");
    if ((!uiPreview || roleStartupTest) && !m_startedFromAutoStart) {
        RoleDialog dlg(m_role, m_masterPort, m_slaveHost, m_slavePort,
                       masterAvailable, registrationAvailable, this);
        if (roleStartupTest)
            QTimer::singleShot(80, &dlg, &QDialog::accept);
        if (dlg.exec() != QDialog::Accepted) {
            m_startupAllowed = false;
            return;
        }
        dlg.apply();
    }
    if (m_instanceGuardEnabled && !acquireRoleInstanceLock(m_role)) {
        QMessageBox::warning(nullptr, QStringLiteral("角色已在运行"),
                             QStringLiteral("%1刚刚由另一个进程启动，本次启动已取消。")
                                 .arg(m_role == 0 ? QStringLiteral("管理端")
                                                  : QStringLiteral("登记端")));
        m_startupAllowed = false;
        return;
    }
    if (m_slaveId.isEmpty())
        m_slaveId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_slaveName = QHostInfo::localHostName();
    if (m_slaveName.isEmpty()) m_slaveName = QStringLiteral("登记端");

    // 角色决定数据库文件: 主机 students.db / 从机 slave.db
    QString dbDir = m_databaseDir.trimmed();
    if (dbDir.isEmpty()) dbDir = defaultDatabaseDirectory();
    dbDir = QDir::cleanPath(QFileInfo(dbDir).absoluteFilePath());
    if (!QDir().mkpath(dbDir)) {
        QMessageBox::warning(nullptr, QStringLiteral("数据库目录不可用"),
                             QStringLiteral("无法创建数据库目录：\n%1\n\n已回退到默认目录。")
                                 .arg(dbDir));
        dbDir = defaultDatabaseDirectory();
        QDir().mkpath(dbDir);
    }
    m_databaseDir = dbDir;
    QString dbPath = databasePathForRole(dbDir, m_role);
    if (!m_db.open(dbPath)) {
        QMessageBox::critical(nullptr, QStringLiteral("错误"),
                              QStringLiteral("数据库打开失败: %1").arg(m_db.lastError()));
        m_startupAllowed = false;
        return;
    }
    if (!m_db.initSchema()) {
        QMessageBox::critical(nullptr, QStringLiteral("错误"),
                              QStringLiteral("数据库初始化失败: %1").arg(m_db.lastError()));
        m_db.close();
        m_startupAllowed = false;
        return;
    }
    m_dbPath = dbPath;

    buildUi();
    onRefresh();
    refreshFilters();
    updateStatus();
    ensureScheduledDatabaseBackup();
    auto *backupTimer = new QTimer(this);
    backupTimer->setInterval(5 * 60 * 1000); // 每 5 分钟检查一次是否达到设定的自动备份间隔
    connect(backupTimer, &QTimer::timeout, this, &MainWindow::ensureScheduledDatabaseBackup);
    backupTimer->start();

    // 加载历史操作日志 (最多保留最近 5000 条)
    {
        QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        QString logPath = QDir(docDir).filePath(QStringLiteral("badge_system/operation_log.txt"));
        QFile f(logPath);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QStringList all = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
            m_logView->setLines(all);
        }
    }

    logOperation(QStringLiteral("系统启动"), QStringLiteral("数据库: %1").arg(dbPath));

    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(150);
    connect(&m_previewTimer, &QTimer::timeout, this, &MainWindow::doAutoPreview);

    // 关键字搜索防抖: 停止输入片刻后再刷新, 避免每个字符都全量重建表格
    m_badgeSearchTimer.setSingleShot(true);
    m_badgeSearchTimer.setInterval(200);
    connect(&m_badgeSearchTimer, &QTimer::timeout, this, &MainWindow::refreshBadgeList);
    m_personSearchTimer.setSingleShot(true);
    m_personSearchTimer.setInterval(250);
    connect(&m_personSearchTimer, &QTimer::timeout, this, &MainWindow::onRefresh);

    // 从机姓名搜索防抖
    m_regSearchTimer.setSingleShot(true);
    m_regSearchTimer.setInterval(250);
    connect(&m_regSearchTimer, &QTimer::timeout, this, &MainWindow::doRegSearch);

    restoreWorkingLayout();

    // 应用已保存的外观设置 (动画预设 + 主题 + Windows 窗口背景)
    UiKit::setAnimationLevel(static_cast<UiKit::AnimationLevel>(m_animationLevel));
    applyTheme(m_themeMode);
    applyWindowBackdrop(m_backdropType);
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_THEME_SWITCH")) {
        const int alternateTheme = m_themeMode == 1 ? 0 : 1;
        applyTheme(alternateTheme);
        applyTheme(m_themeMode);
    }

    // 主从机角色: Tab 可见性 + 网络启停 + 角色相关刷新 (内部会 saveSettings)
    applyRole(m_role);
    if (!uiPreview) {
        setupSharedAppearanceSync();
        setupSystemTray();
        if (m_startedFromAutoStart && m_trayEnabled && m_trayIcon && m_trayIcon->isVisible())
            QTimer::singleShot(0, this, &QWidget::hide);
    }

    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_SETTINGS"))
        m_tabs->setCurrentIndex(m_tabIndexSettings);
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BADGE"))
        m_tabs->setCurrentIndex(1);
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_TASK") && m_tabIndexTask >= 0)
        m_tabs->setCurrentIndex(m_tabIndexTask);
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_LOG") && m_logView)
        m_tabs->setCurrentWidget(m_logView);
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_CHANGE_REQUESTS")
        && m_tabIndexTask >= 0 && m_taskListsTabs) {
        m_tabs->setCurrentIndex(m_tabIndexTask);
        m_taskListsTabs->setCurrentIndex(2);
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_TABLE_SELECTION")
        && m_tabIndexTask >= 0) {
        TaskProto::PrintTask pending;
        pending.taskKey = QStringLiteral("ui-preview-selection-pending");
        pending.name = QStringLiteral("选中态测试·待完成");
        pending.department = QStringLiteral("信息技术部");
        pending.className = QStringLiteral("26计算机");
        pending.boarding = QStringLiteral("走读");
        pending.status = QStringLiteral("待打印");
        pending.submittedAt = TaskProto::nowString();
        pending.source = QStringLiteral("UI 验收");
        TaskProto::PrintTask finished = pending;
        finished.taskKey = QStringLiteral("ui-preview-selection-finished");
        finished.name = QStringLiteral("选中态测试·已完成");
        finished.status = QStringLiteral("已完成");
        finished.finishedAt = TaskProto::nowString();
        m_db.upsertPrintTask(pending);
        m_db.upsertPrintTask(finished);
        m_tabs->setCurrentIndex(m_tabIndexTask);
        refreshPrintTasks();
        QTimer::singleShot(100, this, [this] {
            if (!m_taskTable || m_taskTable->rowCount() == 0) return;
            m_taskTable->selectRow(0);
            if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_TABLE_SELECTION_INACTIVE"))
                m_taskSearchEdit->setFocus();
            else
                m_taskTable->setFocus();
        });
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BADGE_TAG")) {
        if (m_badgeDeptCombo->count() > 0) {
            const QString value = m_badgeDeptCombo->itemData(0).toString();
            if (auto *tag = comboTagEdit(m_badgeDeptCombo)) tag->addTag(value);
        }
        if (m_badgeClassCombo->count() > 0) {
            const QString first = m_badgeClassCombo->itemData(0).toString();
            const QString second = m_badgeClassCombo->count() > 1
                ? m_badgeClassCombo->itemData(1).toString() : QString();
            if (auto *tag = comboTagEdit(m_badgeClassCombo)) {
                tag->addTag(first);
                tag->addTag(second);
            }
        }
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BADGE_KEYS")) {
        if (auto *tag = comboTagEdit(m_badgeClassCombo)) tag->clearTags(false);
        m_badgeClassCombo->setCurrentIndex(-1);
        m_badgeClassCombo->clearEditText();
        m_badgeClassCombo->lineEdit()->setFocus();
        QTimer::singleShot(120, this, [this] {
            QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
            QApplication::sendEvent(m_badgeClassCombo->lineEdit(), &down);
        });
        const bool useTab = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BADGE_KEYS_TAB");
        QTimer::singleShot(240, this, [this, useTab] {
            QKeyEvent confirm(QEvent::KeyPress, useTab ? Qt::Key_Tab : Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(m_badgeClassCombo->lineEdit(), &confirm);
        });
    }

    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_SHOW_SUGGESTIONS")) {
        m_regNameEdit->setText(QStringLiteral("张"));
        m_regMatches = {
            {101, QString(), QStringLiteral("信息技术部"), QStringLiteral("25计算机1班"), QStringLiteral("张三"), QStringLiteral("男"), QStringLiteral("住宿"), QString()},
            {102, QString(), QStringLiteral("信息技术部"), QStringLiteral("25计算机2班"), QStringLiteral("张晓雨"), QStringLiteral("女"), QStringLiteral("走读"), QString()},
            {103, QString(), QStringLiteral("智能制造部"), QStringLiteral("24机电1班"), QStringLiteral("张伟"), QStringLiteral("男"), QStringLiteral("住宿"), QString()}
        };
        populateRegSuggestionList();
        m_regSuggestionList->setCurrentRow(0);
        m_regSearchHint->setText(QStringLiteral("找到 3 个候选  ·  ↑↓ 选择，Enter 确认，Esc 关闭"));
        m_regSearchHint->setVisible(true);
        QTimer::singleShot(0, this, &MainWindow::showRegSuggestions);
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_REG_PROOF")
        && m_regReasonCombo) {
        m_regReasonCombo->setCurrentIndex(2);
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_REG_CLASS_CHANGE")
        && m_regReasonCombo) {
        m_regReasonCombo->setCurrentIndex(3);
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PAYMENT")) {
        QTimer::singleShot(100, this, [this]{
            TaskProto::PrintTask task;
            task.name = QStringLiteral("张三");
            task.className = QStringLiteral("25计算机1班");
            task.accessories = {QStringLiteral("卡片"), QStringLiteral("卡壳"),
                                QStringLiteral("打印照片")};
            task.amountCents = paymentAmountCents(task.accessories);
            showPaymentDialog(task);
        });
    }
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_ROSTER"))
        QTimer::singleShot(100, this, [this] { onImportRoster(); });
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY")) {
        QTimer::singleShot(100, this, [this] {
            // 仅在隔离的 UI 截图库中生成分支样例，便于自动验收连线与布局。
            if (m_db.personHistory().size() == 1) {
                Student first;
                first.cohort = QStringLiteral("26");
                first.className = QStringLiteral("26计算机");
                first.name = QStringLiteral("分支样例甲");
                m_db.insertOne(first);
                const qint64 forkPoint = m_db.personHistory().first().id;
                first = m_db.get(m_db.getAll().first().id);
                first.boarding = QStringLiteral("住宿");
                m_db.updateOne(first);
                Student second;
                second.name = QStringLiteral("原时间线样例");
                m_db.insertOne(second);
                m_db.restorePersonHistory(forkPoint);
                Student branched;
                branched.name = QStringLiteral("新支线样例");
                m_db.insertOne(branched);
            }
            onRestorePoints();
        });
    }
}

MainWindow::~MainWindow()
{
    // 兜底: 若 closeEvent 未被调用 (如父对象直接 destroy), 也确保退出日志写入
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (!(qGuiApp && qGuiApp->isSavingSession()) && !confirmPendingSettings()) {
        e->ignore();
        return;
    }
    if (!m_forceQuit && !(qGuiApp && qGuiApp->isSavingSession()) && m_trayEnabled && m_closeToTray
        && m_trayIcon && m_trayIcon->isVisible()) {
        hide();
        e->ignore();
        if (!m_trayHintShown) {
            m_trayIcon->showMessage(QStringLiteral("证好办"),
                                    QStringLiteral("程序仍在后台运行，可从系统托盘恢复或退出。"),
                                    QSystemTrayIcon::Information, 3000);
            m_trayHintShown = true;
        }
        return;
    }
    // 停止网络, 保存角色相关设置
    if (m_netServer) m_netServer->stop();
    if (m_netClient) m_netClient->disconnectFromServer();
    if (m_proofUploadServer) m_proofUploadServer->stop();
    if (m_badgePreview && m_badgePreview->isDragging()) m_badgePreview->clearFocus();
    m_layoutSaveTimer.stop();
    saveWorkingLayout();
    saveSettings();
    logOperation(QStringLiteral("系统退出"));
    QMainWindow::closeEvent(e);
}

void MainWindow::updateRegistrationFullscreenButton()
{
    if (!m_regFullscreenBtn) return;
    const bool dark = UiKit::isDarkPalette(this);
    const bool fs = isFullScreen();
    const QString iconPath = fs
        ? (dark ? QStringLiteral(":/resources/ui/minimize-dark.svg")
                : QStringLiteral(":/resources/ui/minimize-light.svg"))
        : (dark ? QStringLiteral(":/resources/ui/maximize-dark.svg")
                : QStringLiteral(":/resources/ui/maximize-light.svg"));
    m_regFullscreenBtn->setIcon(QIcon(iconPath));
    m_regFullscreenBtn->setText(QString());
    m_regFullscreenBtn->setToolTip(fs ? QStringLiteral("退出全屏 (Esc)")
                                      : QStringLiteral("全屏登记 (F11)"));
}

void MainWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F11 && m_role == 1 && m_tabs
        && m_tabs->currentIndex() == m_tabIndexReg) {
        if (isFullScreen()) showNormal();
        else showFullScreen();
        updateRegistrationFullscreenButton();
        e->accept();
        return;
    }
    if (e->key() == Qt::Key_Escape && isFullScreen()) {
        showNormal();
        updateRegistrationFullscreenButton();
        e->accept();
        return;
    }
    QMainWindow::keyPressEvent(e);
}

// 表格滑动交互:
//  - 左键起点在"勾选列": 滑动切换勾选 —— 不论上下, 滑过(新经过)的行切换当前勾选状态;
//    方向折回时, 折回点那一行额外切换一次(抵消去程切换, 恢复原状态)。
//  - 左键起点在其他列: 不启动勾选滑动, 交给 Qt 原生框选单元格值。
//  - 右键: 只触发右键菜单, 不改变任何选择状态。
bool MainWindow::eventFilter(QObject *obj, QEvent *ev)
{
    // Ctrl+Tab / Ctrl+Shift+Tab 循环切换可见标签页
    if (ev->type() == QEvent::KeyPress && m_tabs && isActiveWindow()) {
        auto *ke = static_cast<QKeyEvent *>(ev);
        const bool isTab = (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab);
        if (isTab && ke->modifiers().testFlag(Qt::ControlModifier)) {
            QVector<int> visible;
            for (int i = 0; i < m_tabs->count(); ++i) {
                if (m_tabs->isTabVisible(i)) visible.append(i);
            }
            if (visible.size() > 1) {
                const int curPos = visible.indexOf(m_tabs->currentIndex());
                const bool backwards = (ke->key() == Qt::Key_Backtab)
                                       || ke->modifiers().testFlag(Qt::ShiftModifier);
                const int nextPos = curPos < 0 ? 0
                    : (curPos + (backwards ? -1 : 1) + visible.size()) % visible.size();
                m_tabs->setCurrentIndex(visible.at(nextPos));
                return true;
            }
        }
    }

    // 从机姓名候选浮层: 输入框始终保留用户原文,只在确认时回填纯姓名。
    // 不再依赖 QCompleter 的私有槽和代理模型索引映射。
    if (obj == m_regNameEdit && ev->type() == QEvent::FocusOut) {
        hideRegSuggestions();
    }
    if (obj == m_regNameEdit && ev->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent*>(ev);
        const int count = m_regSuggestionList ? m_regSuggestionList->count() : 0;
        const bool visible = m_regSuggestionPopup && m_regSuggestionPopup->isVisible();

        if (ke->key() == Qt::Key_Escape && visible) {
            hideRegSuggestions();
            return true;
        }
        if ((ke->key() == Qt::Key_Down || ke->key() == Qt::Key_Up) && count > 0) {
            if (!visible) showRegSuggestions();
            int row = m_regSuggestionList->currentRow();
            if (row < 0) row = ke->key() == Qt::Key_Down ? 0 : count - 1;
            else if (ke->key() == Qt::Key_Down) row = (row + 1) % count;
            else row = (row - 1 + count) % count;
            m_regSuggestionList->setCurrentRow(row);
            m_regSuggestionList->scrollToItem(m_regSuggestionList->item(row));
            return true;
        }
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter
             || ke->key() == Qt::Key_Tab) && visible && count > 0) {
            const int row = m_regSuggestionList->currentRow() >= 0
                ? m_regSuggestionList->currentRow() : 0;
            onRegStudentPicked(row);
            hideRegSuggestions();
            // Tab 继续交给 Qt 切换焦点; Enter 只确认候选,不同时提交表单。
            return ke->key() != Qt::Key_Tab;
        }
    }

    if ((obj == m_table || (m_table && obj == m_table->viewport()))
        && (ev->type() == QEvent::KeyPress || ev->type() == QEvent::KeyRelease)) {
        auto *keyEvent = static_cast<QKeyEvent *>(ev);
        if (keyEvent->key() == Qt::Key_Control) {
            const bool pressed = ev->type() == QEvent::KeyPress;
            setPhotoHoverUnderline(pressed);
            QToolTip::hideText();
            m_photoHoverHintTimer.stop();
            if (!pressed && m_hoveredPhotoItem) m_photoHoverHintTimer.start(1000);
        }
    }

    // 管理端审核列表的证明图片沿用异步悬浮预览，避免在主线程同步解码大图。
    if (m_changeRequestTable && obj == m_changeRequestTable->viewport()) {
        if (ev->type() == QEvent::MouseMove) {
            auto *mouseEvent = static_cast<QMouseEvent *>(ev);
            const int row = m_changeRequestTable->rowAt(mouseEvent->pos().y());
            const int column = m_changeRequestTable->columnAt(mouseEvent->pos().x());
            const auto *item = row >= 0 && column == 8
                ? m_changeRequestTable->item(row, 8) : nullptr;
            const QString path = item ? item->data(Qt::UserRole).toString() : QString();
            if (!path.isEmpty())
                showPhotoHoverPreview(
                    path, m_changeRequestTable->viewport()->mapToGlobal(mouseEvent->pos()));
            else
                hidePhotoHoverPreview();
        } else if (ev->type() == QEvent::Leave) {
            hidePhotoHoverPreview();
        }
    }

    QTableWidget *t = nullptr;
    if (m_table && obj == m_table->viewport()) t = m_table;
    else if (m_badgeTable && obj == m_badgeTable->viewport()) t = m_badgeTable;
    else if (m_taskTable && obj == m_taskTable->viewport()) t = m_taskTable;
    else if (m_pickupTable && obj == m_pickupTable->viewport()) t = m_pickupTable;
    else if (m_completedTable && obj == m_completedTable->viewport()) t = m_completedTable;
    else if (m_regTable && obj == m_regTable->viewport()) t = m_regTable;

    if (t) {
        if ((t == m_taskTable || t == m_regTable) && ev->type() == QEvent::MouseMove) {
            auto *mouseEvent = static_cast<QMouseEvent *>(ev);
            const int row = t->rowAt(mouseEvent->pos().y());
            const int column = t->columnAt(mouseEvent->pos().x());
            const int proofColumn = t == m_regTable ? 7 : 9;
            const auto *item = row >= 0 && column == proofColumn
                ? t->item(row, proofColumn) : nullptr;
            const QString path = item ? item->data(Qt::UserRole).toString() : QString();
            if (!path.isEmpty())
                showPhotoHoverPreview(path, t->viewport()->mapToGlobal(mouseEvent->pos()));
            else
                hidePhotoHoverPreview();
        } else if ((t == m_taskTable || t == m_regTable) && ev->type() == QEvent::Leave) {
            hidePhotoHoverPreview();
        }
        if (t == m_table && ev->type() == QEvent::MouseButtonPress) {
            auto *mouseEvent = static_cast<QMouseEvent *>(ev);
            const int row = m_table->rowAt(mouseEvent->pos().y());
            const int column = m_table->columnAt(mouseEvent->pos().x());
            const auto *item = row >= 0 && column == 7 ? m_table->item(row, 7) : nullptr;
            const QString path = item ? item->text().trimmed() : QString();
            if (mouseEvent->button() == Qt::LeftButton
                && mouseEvent->modifiers().testFlag(Qt::ControlModifier)
                && QFileInfo::exists(path)) {
#ifdef Q_OS_WIN
                QProcess::startDetached(QStringLiteral("explorer.exe"),
                                        {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
#else
                QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
                return true;
            }
        }
        if (t == m_table && ev->type() == QEvent::Wheel) {
            auto *wheelEvent = static_cast<QWheelEvent *>(ev);
            const QPoint position = wheelEvent->position().toPoint();
            const int row = m_table->rowAt(position.y());
            const int column = m_table->columnAt(position.x());
            const auto *item = row >= 0 && column == 7 ? m_table->item(row, 7) : nullptr;
            const QString path = item ? item->text().trimmed() : QString();
            if (wheelEvent->modifiers().testFlag(Qt::ControlModifier)
                && !path.isEmpty()) {
                const int direction = wheelEvent->angleDelta().y() >= 0 ? 1 : -1;
                m_photoHoverWidth = qBound(120, m_photoHoverWidth + direction * 40, 640);
                m_photoHoverRenderedKey.clear();
                showPhotoHoverPreview(path, m_table->viewport()->mapToGlobal(position));
                return true;
            }
        }
        if (t == m_table && ev->type() == QEvent::MouseMove) {
            auto *mouseEvent = static_cast<QMouseEvent *>(ev);
            const int row = m_table->rowAt(mouseEvent->pos().y());
            const int column = m_table->columnAt(mouseEvent->pos().x());
            const auto *item = row >= 0 && column == 7 ? m_table->item(row, 7) : nullptr;
            const QString path = item ? item->text().trimmed() : QString();
            if (!path.isEmpty()) {
                updatePhotoHoverTarget(const_cast<QTableWidgetItem *>(item),
                                       m_table->viewport()->mapToGlobal(mouseEvent->pos()));
                showPhotoHoverPreview(path, m_table->viewport()->mapToGlobal(mouseEvent->pos()));
            } else {
                hidePhotoHoverPreview();
            }
        } else if (t == m_table && ev->type() == QEvent::Leave) {
            hidePhotoHoverPreview();
        }
        // 切换某行勾选状态
        auto toggleRow = [](QTableWidget *tb, int r) {
            auto *it = tb->item(r, 0);
            if (it) it->setCheckState(it->checkState() == Qt::Checked
                                      ? Qt::Unchecked : Qt::Checked);
        };
        switch (ev->type()) {
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent*>(ev);
            int row = t->rowAt(me->pos().y());
            int col = t->columnAt(me->pos().x());
            if (row >= 0) {
                if (me->button() == Qt::LeftButton && t == m_table) {
                    if (col == 0) {
                        const Qt::KeyboardModifiers mods = me->modifiers();
                        if (mods.testFlag(Qt::ShiftModifier)) {
                            const int anchor = (m_personCheckAnchorRow >= 0 && m_personCheckAnchorRow < m_table->rowCount())
                                ? m_personCheckAnchorRow
                                : (m_table->currentRow() >= 0 ? m_table->currentRow() : row);
                            const int lo = qMin(anchor, row);
                            const int hi = qMax(anchor, row);
                            const bool keepOthers = mods.testFlag(Qt::ControlModifier);
                            {
                                QSignalBlocker blocker(m_table);
                                for (int r = 0; r < m_table->rowCount(); ++r) {
                                    auto *it = m_table->item(r, 0);
                                    if (!it) continue;
                                    if (r >= lo && r <= hi)
                                        it->setCheckState(Qt::Checked);
                                    else if (!keepOthers)
                                        it->setCheckState(Qt::Unchecked);
                                }
                            }
                            if (m_personCheckAnchorRow < 0)
                                m_personCheckAnchorRow = anchor;
                        } else if (mods.testFlag(Qt::ControlModifier)) {
                            m_dragCheckBaseline.resize(m_table->rowCount());
                            for (int r = 0; r < m_table->rowCount(); ++r) {
                                auto *it = m_table->item(r, 0);
                                m_dragCheckBaseline[r] = it ? it->checkState() : Qt::Unchecked;
                            }
                            m_dragCheckTargetState = (m_dragCheckBaseline[row] == Qt::Checked)
                                ? Qt::Unchecked : Qt::Checked;
                            {
                                QSignalBlocker blocker(m_table);
                                if (auto *it = m_table->item(row, 0))
                                    it->setCheckState(m_dragCheckTargetState);
                            }
                            m_personCheckAnchorRow = row;
                            m_dragCheckActive = true;
                            m_dragCheckTable = m_table;
                            m_dragCheckStartRow = row;
                            m_dragCheckLastRow = row;
                            m_dragCheckPrevDir = 0;
                            m_dragCheckPreserveBaseline = true;
                        } else {
                            int checkedCount = 0;
                            bool wasChecked = false;
                            for (int r = 0; r < m_table->rowCount(); ++r) {
                                auto *it = m_table->item(r, 0);
                                if (it && it->checkState() == Qt::Checked) {
                                    ++checkedCount;
                                    if (r == row) wasChecked = true;
                                }
                            }
                            {
                                QSignalBlocker blocker(m_table);
                                if (checkedCount == 1 && wasChecked) {
                                    if (auto *it = m_table->item(row, 0))
                                        it->setCheckState(Qt::Unchecked);
                                } else {
                                    for (int r = 0; r < m_table->rowCount(); ++r) {
                                        if (auto *it = m_table->item(r, 0))
                                            it->setCheckState(r == row ? Qt::Checked : Qt::Unchecked);
                                    }
                                }
                            }
                            m_personCheckAnchorRow = row;
                            m_dragCheckActive = true;
                            m_dragCheckTable = m_table;
                            m_dragCheckStartRow = row;
                            m_dragCheckLastRow = row;
                            m_dragCheckPrevDir = 0;
                            m_dragCheckPreserveBaseline = false;
                            m_dragCheckTargetState = Qt::Checked;
                            m_dragCheckBaseline.clear();
                        }
                        m_table->setCurrentCell(row, 0);
                        updateTabStatus();
                        return true;
                    } else if (!me->modifiers().testFlag(Qt::ShiftModifier)) {
                        m_personCheckAnchorRow = row;
                    }
                } else if (me->button() == Qt::LeftButton && col == 0) {
                    // 仅起点在勾选列时启动滑动切换
                    m_dragCheckActive = true;
                    m_dragCheckTable = t;
                    m_dragCheckStartRow = row;
                    m_dragCheckLastRow = row;
                    m_dragCheckPrevDir = 0;
                } else if (me->button() == Qt::RightButton) {
                    // 右键: 仅设置当前行(供编辑/删除定位), 不改变任何选择
                    t->setCurrentCell(row, col);
                }
            }
            break;
        }
        case QEvent::MouseMove: {
            if (m_dragCheckActive && obj == m_dragCheckTable->viewport()) {
                auto *me = static_cast<QMouseEvent*>(ev);
                int row = t->rowAt(me->pos().y());
                if (m_dragCheckTable == m_table) {
                    if (row >= 0 && row != m_dragCheckLastRow) {
                        const int lo = qMin(m_dragCheckStartRow, row);
                        const int hi = qMax(m_dragCheckStartRow, row);
                        {
                            QSignalBlocker blocker(m_table);
                            if (m_dragCheckPreserveBaseline) {
                                for (int r = 0; r < m_table->rowCount(); ++r) {
                                    if (auto *it = m_table->item(r, 0)) {
                                        const Qt::CheckState base = (r < m_dragCheckBaseline.size())
                                            ? m_dragCheckBaseline[r] : Qt::Unchecked;
                                        it->setCheckState((r >= lo && r <= hi) ? m_dragCheckTargetState : base);
                                    }
                                }
                            } else {
                                for (int r = 0; r < m_table->rowCount(); ++r) {
                                    if (auto *it = m_table->item(r, 0))
                                        it->setCheckState((r >= lo && r <= hi) ? Qt::Checked : Qt::Unchecked);
                                }
                            }
                        }
                        m_dragCheckLastRow = row;
                        updateTabStatus();
                    }
                    return true;
                }
                if (row >= 0 && row != m_dragCheckLastRow) {
                    // 首次真正移动: 切换起点(起点是滑过的第一个元素)
                    if (m_dragCheckLastRow == m_dragCheckStartRow)
                        toggleRow(t, m_dragCheckStartRow);
                    if (row > m_dragCheckLastRow) {
                        // 向下: 方向折回时折回点额外切换一次
                        if (m_dragCheckPrevDir == 2) toggleRow(t, m_dragCheckLastRow);
                        for (int r = m_dragCheckLastRow + 1; r <= row; ++r)
                            toggleRow(t, r);
                        m_dragCheckPrevDir = 1;
                    } else {
                        // 向上: 方向折回时折回点额外切换一次
                        if (m_dragCheckPrevDir == 1) toggleRow(t, m_dragCheckLastRow);
                        for (int r = row; r < m_dragCheckLastRow; ++r)
                            toggleRow(t, r);
                        m_dragCheckPrevDir = 2;
                    }
                    m_dragCheckLastRow = row;
                }
            }
            break;
        }
        case QEvent::MouseButtonRelease: {
            if (obj == (m_dragCheckTable ? m_dragCheckTable->viewport() : nullptr)) {
                m_dragCheckActive = false;
                m_dragCheckTable = nullptr;
                m_dragCheckPrevDir = 0;
                m_dragCheckPreserveBaseline = false;
                m_dragCheckBaseline.clear();
            }
            break;
        }
        default:
            break;
        }
    }
    return QMainWindow::eventFilter(obj, ev);
}

// ========== 辅助 ==========

void MainWindow::logOperation(const QString &op, const QString &detail)
{
    if (!m_logView) return;
    QString time = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QString line;
    if (detail.isEmpty())
        line = QStringLiteral("[%1] %2").arg(time, op);
    else
        line = QStringLiteral("[%1] %2 - %3").arg(time, op, detail);
    m_logView->appendLine(line);

    // 持久化到文件 (追加模式)
    QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString logPath = QDir(docDir).filePath(QStringLiteral("badge_system/operation_log.txt"));
    QDir().mkpath(QFileInfo(logPath).absolutePath());
    QFile f(logPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << line << '\n';
        ts.flush();
    }
}

void MainWindow::updateStatus()
{
    updateTabStatus();
}

// 按当前选项卡显示常驻状态栏信息(勾选数实时统计)
void MainWindow::updateTabStatus()
{
    if (m_statusResetTimer.isActive()) return;
    statusBar()->clearMessage();
    const int idx = m_tabs ? m_tabs->currentIndex() : 0;
    if (idx == 0) {
        statusBar()->showMessage(QStringLiteral("人员管理: 共 %1 名学生").arg(m_db.count()));
    } else if (idx == 1) {
        int checked = 0;
        for (int r = 0; r < m_badgeTable->rowCount(); ++r) {
            auto *it = m_badgeTable->item(r, 0);
            if (it && it->checkState() == Qt::Checked) ++checked;
        }
        statusBar()->showMessage(QStringLiteral("胸卡制作: 当前列表 %1 人, 已勾选 %2 人")
                                     .arg(m_badgeTable->rowCount()).arg(checked));
    } else if (idx == m_tabIndexTask) {
        int pending = 0, unpaid = 0, pickup = 0, completed = 0;
        const auto tasks = m_db.printTasks();
        for (const auto &t : tasks) {
            if (t.status == QStringLiteral("待付款")) ++unpaid;
            else if (t.status == QStringLiteral("已完成")) {
                if (t.pickedUp) ++completed;
                else ++pickup;
            } else if (t.status == QStringLiteral("待打印")) {
                ++pending;
            }
        }
        statusBar()->showMessage(QStringLiteral("待制作 %1  待付款 %2  待取走 %3  已完成 %4")
                                     .arg(pending).arg(unpaid).arg(pickup).arg(completed));
    } else if (idx == m_tabIndexReg) {
        statusBar()->showMessage(QStringLiteral("登记"));
    } else if (idx == m_tabIndexRegRecords) {
        statusBar()->showMessage(QStringLiteral("登记记录"));
    } else if (idx == m_tabIndexSettings) {
        statusBar()->showMessage(QStringLiteral("设置"));
    } else if (m_tabs && m_tabs->widget(idx) == m_logView) {
        statusBar()->showMessage(QStringLiteral("操作日志"));
    }
    updateStatusBarItems();
}

// 临时提示: 显示 msg, 3 秒后自动恢复当前页常驻信息
void MainWindow::showTempStatus(const QString &msg)
{
    statusBar()->showMessage(msg);
    m_statusResetTimer.start();
}

void MainWindow::showPrintSettingsSaveResult(bool success)
{
    showTempStatus(success ? QStringLiteral("打印设置已自动保存") : QStringLiteral("打印设置保存失败"));
}

void MainWindow::buildUi()
{
    m_tabs = new QTabWidget;
    m_tabs->setObjectName(QStringLiteral("mainWorkspaceTabs"));
    // Mica/Acrylic 会让顶层窗口透明；标签栏右侧的空白区域必须由 QTabWidget
    // 自己绘制实色背景，否则亮暗主题切换后会露出上一帧的白色后备缓冲。
    m_tabs->setAttribute(Qt::WA_StyledBackground, true);
    setCentralWidget(m_tabs);
    UiKit::installAnimatedTabWidget(m_tabs);
    buildPersonnelPage();

    buildBadgePage();

    buildPrintTaskPage();

    buildRegistrationPage();

    // ======================= TAB5 操作日志 =======================
    {
        m_logView = new OperationLogView;
        m_tabs->addTab(m_logView, QStringLiteral("操作日志"));
    }

    buildSettingsPage();

    // 桌面工具软件式主菜单：原“更多”功能按工作流重新归类。
    auto makeMenuAction = [this](QMenu *menu, const QString &text,
                                 const QKeySequence &shortcut,
                                 const std::function<void()> &handler) {
        QAction *action = menu->addAction(text);
        if (!shortcut.isEmpty()) action->setShortcut(shortcut);
        action->setShortcutContext(Qt::ApplicationShortcut);
        connect(action, &QAction::triggered, this, [handler] { handler(); });
        return action;
    };
    auto requireManagement = [this](const std::function<void()> &handler) {
        return [this, handler] {
            if (m_role != 0) {
                showTempStatus(QStringLiteral("此功能仅在管理端可用"));
                return;
            }
            handler();
        };
    };
    QMenuBar *appMenuBar = menuBar();
    appMenuBar->clear();

    QMenu *fileMenu = appMenuBar->addMenu(QStringLiteral("文件"));
    makeMenuAction(fileMenu, QStringLiteral("导入人员表格…"), QKeySequence(QStringLiteral("Ctrl+Shift+I")),
                   requireManagement([this] { onImport(); }));
    makeMenuAction(fileMenu, QStringLiteral("导入人员照片…"), {},
                   requireManagement([this] { onImportPhotos(); }));
    makeMenuAction(fileMenu, QStringLiteral("导入数据库…"), {},
                   requireManagement([this] { onImportDb(); }));
    fileMenu->addSeparator();
    makeMenuAction(fileMenu, QStringLiteral("导出 Excel…"), QKeySequence(QStringLiteral("Ctrl+Shift+E")),
                   requireManagement([this] { onExportExcel(); }));
    makeMenuAction(fileMenu, QStringLiteral("导出标准图片包…"), {},
                   requireManagement([this] { onExportPhotoPackage(); }));
    makeMenuAction(fileMenu, QStringLiteral("导出数据库…"), {},
                   requireManagement([this] { onExportDb(); }));
    fileMenu->addSeparator();
    makeMenuAction(fileMenu, QStringLiteral("退出"), QKeySequence::Quit, [this] { close(); });

    QMenu *editMenu = appMenuBar->addMenu(QStringLiteral("编辑"));
    auto *undoAction = makeMenuAction(editMenu, QStringLiteral("撤销"), {},
                                     [this] { applyContextUndo(false); });
    undoAction->setShortcuts(QKeySequence::Undo);
    auto *redoAction = makeMenuAction(editMenu, QStringLiteral("重做"), {},
                                     [this] { applyContextUndo(true); });
    redoAction->setShortcuts(QKeySequence::Redo);
    editMenu->addSeparator();
    makeMenuAction(editMenu, QStringLiteral("添加人员…"), QKeySequence(QStringLiteral("Ctrl+N")),
                   requireManagement([this] { onAdd(); }));
    makeMenuAction(editMenu, QStringLiteral("编辑当前人员…"), QKeySequence(QStringLiteral("Ctrl+E")),
                   requireManagement([this] { onEdit(); }));
    makeMenuAction(editMenu, QStringLiteral("删除勾选人员…"), QKeySequence::Delete,
                   requireManagement([this] { onDelete(); }));
    makeMenuAction(editMenu, QStringLiteral("批量删除…"),
                   QKeySequence(QStringLiteral("Ctrl+Shift+Delete")),
                   requireManagement([this] { onBatchDelete(); }));

    QMenu *viewAppMenu = appMenuBar->addMenu(QStringLiteral("视图"));
    makeMenuAction(viewAppMenu, QStringLiteral("命令面板…"),
                   QKeySequence(QStringLiteral("Ctrl+Shift+P")),
                   [this] { if (m_commandPalette) m_commandPalette->togglePalette(); });
    viewAppMenu->addSeparator();
    makeMenuAction(viewAppMenu, QStringLiteral("刷新当前数据"), QKeySequence::Refresh,
                   requireManagement([this] {
                       m_reportDataRefresh = true;
                       onRefresh();
                       refreshFilters();
                       refreshPrintTasks();
                   }));
    makeMenuAction(viewAppMenu, QStringLiteral("聚焦搜索框"), QKeySequence::Find, [this] {
        if (m_tabs->currentIndex() == 0 && m_searchEdit) m_searchEdit->setFocus();
        else if (m_tabs->currentIndex() == 1 && m_badgeSearchEdit) m_badgeSearchEdit->setFocus();
        else if (m_tabs->currentIndex() == m_tabIndexTask && m_taskSearchEdit) m_taskSearchEdit->setFocus();
        else if (m_tabs->currentWidget() == m_logView && m_logView) m_logView->focusSearch();
        else if (m_tabs->currentIndex() == m_tabIndexSettings && m_settingsSearchEdit) {
            if (auto *host = findChild<QWidget *>(QStringLiteral("settingsSearchHost")))
                host->setMaximumHeight(42);
            m_settingsSearchEdit->setFocus();
            m_settingsSearchEdit->selectAll();
        }
    });
    viewAppMenu->addSeparator();
    const auto showTab = [this](int index) {
        if (index >= 0 && index < m_tabs->count() && m_tabs->isTabVisible(index))
            m_tabs->setCurrentIndex(index);
    };
    makeMenuAction(viewAppMenu, QStringLiteral("人员管理"), QKeySequence(QStringLiteral("Ctrl+1")),
                   [showTab] { showTab(0); });
    makeMenuAction(viewAppMenu, QStringLiteral("胸卡制作"), QKeySequence(QStringLiteral("Ctrl+2")),
                   [showTab] { showTab(1); });
    makeMenuAction(viewAppMenu, QStringLiteral("打印任务"), QKeySequence(QStringLiteral("Ctrl+3")),
                   [this, showTab] { showTab(m_tabIndexTask); });
    makeMenuAction(viewAppMenu, QStringLiteral("操作日志"), QKeySequence(QStringLiteral("Ctrl+4")),
                   [showTab] { showTab(4); });

    QMenu *dataMenu = appMenuBar->addMenu(QStringLiteral("数据"));
    makeMenuAction(dataMenu, QStringLiteral("花名册暂存区…"), {},
                   requireManagement([this] { onImportRoster(); }));
    makeMenuAction(dataMenu, QStringLiteral("重定位照片路径…"), {},
                   requireManagement([this] { onRelocatePhotoPaths(); }));
    makeMenuAction(dataMenu, QStringLiteral("生成导入模板…"),
                   QKeySequence(QStringLiteral("Ctrl+Shift+T")),
                   requireManagement([this] { onGenerateTemplate(); }));
    dataMenu->addSeparator();
    makeMenuAction(dataMenu, QStringLiteral("自定义排序…"), {},
                   requireManagement([this] { onCustomSort(); }));
    makeMenuAction(dataMenu, QStringLiteral("数据库备份…"), {},
                   requireManagement([this] { onBackupManager(); }));
    makeMenuAction(dataMenu, QStringLiteral("人员还原点…"),
                   QKeySequence(QStringLiteral("Ctrl+Alt+Z")),
                   requireManagement([this] { onRestorePoints(); }));

    QMenu *toolsMenu = appMenuBar->addMenu(QStringLiteral("工具"));
    makeMenuAction(toolsMenu, QStringLiteral("制作胸卡"),
                   QKeySequence(QStringLiteral("Ctrl+M")),
                   requireManagement([this] { onMakeBadge(); }));
    makeMenuAction(toolsMenu, QStringLiteral("设置…"), QKeySequence(QStringLiteral("Ctrl+,")),
                   [this] { m_tabs->setCurrentIndex(m_tabs->count() - 1); });

    QMenu *helpMenu = appMenuBar->addMenu(QStringLiteral("帮助"));
    m_managementMenus = {fileMenu, editMenu, viewAppMenu, dataMenu, toolsMenu};
    makeMenuAction(helpMenu, QStringLiteral("快捷键说明"), {}, [this] {
        const QString text = (m_role == 0)
            ? QStringLiteral("Ctrl+Shift+P / F1  打开命令面板\n"
                             "Ctrl+Z  撤销最近本地操作\nCtrl+Y  重做最近本地操作\n"
                             "Ctrl+Shift+I / Ctrl+Shift+E  导入人员表格 / 导出 Excel\n"
                             "Ctrl+N / Ctrl+E / Delete  添加 / 编辑 / 删除\n"
                             "F5  刷新数据\nCtrl+F  聚焦当前页面搜索框\n"
                             "Ctrl+1～4  切换主要工作区\nCtrl+,  打开设置\n"
                             "Ctrl+滚轮  调整任意表格视图大小")
            : QStringLiteral("F11 / Esc  进入 / 退出全屏登记\n"
                             "Ctrl+Shift+P / F1  打开命令面板\n"
                             "Ctrl+F  聚焦搜索框\n"
                             "Ctrl+,  打开设置\n"
                             "Ctrl+滚轮  调整任意表格视图大小");
        QMessageBox::information(this, QStringLiteral("快捷键说明"), text);
    });
    makeMenuAction(helpMenu, QStringLiteral("关于"), {}, [this] {
        AboutDialog dlg(this);
        dlg.exec();
    });

    // 命令面板（Ctrl+Shift+P 由视图菜单动作绑定，F1 通过 QShortcut 绑定）
    m_commandPalette = new CommandPalette(this);
    registerCommands();
    auto *f1PaletteShortcut = new QShortcut(QKeySequence(Qt::Key_F1), this);
    f1PaletteShortcut->setContext(Qt::ApplicationShortcut);
    connect(f1PaletteShortcut, &QShortcut::activated, m_commandPalette, &CommandPalette::togglePalette);

    // VSCode 风格右侧常驻状态栏按钮
    statusBar()->setContentsMargins(0, 0, 0, 0);
    auto makeStatusButton = [this](const QString &text, const QString &tooltip) {
        auto *btn = new QToolButton(statusBar());
        btn->setText(text);
        btn->setToolTip(tooltip);
        btn->setAutoRaise(true);
        btn->setFixedHeight(20);
        btn->setCursor(Qt::PointingHandCursor);
        UiKit::setRole(btn, QStringLiteral("statusButton"));
        statusBar()->addPermanentWidget(btn);
        return btn;
    };
    m_statusNetBtn = makeStatusButton(QString(), QString());
    connect(m_statusNetBtn, &QToolButton::clicked, this, [this] {
        if (m_role == 0) {
            onListenToggled();
        } else if (m_tabs && m_tabIndexSettings >= 0) {
            m_tabs->setCurrentIndex(m_tabIndexSettings);
        }
    });
    m_statusRoleBtn = makeStatusButton(QString(), QStringLiteral("点击前往设置切换角色"));
    connect(m_statusRoleBtn, &QToolButton::clicked, this, [this] {
        if (m_tabs && m_tabIndexSettings >= 0)
            m_tabs->setCurrentIndex(m_tabIndexSettings);
    });
    m_statusCmdBtn = makeStatusButton(QStringLiteral("命令面板 Ctrl+Shift+P"),
                                      QStringLiteral("打开命令面板 (Ctrl+Shift+P 或 F1)"));
    connect(m_statusCmdBtn, &QToolButton::clicked, this, [this] {
        if (m_commandPalette) m_commandPalette->togglePalette();
    });
    updateStatusBarItems();
    UiKit::optimizeTabChain(this);
    if (qApp) qApp->installEventFilter(this);

    // Tab 切换时: 离开设置页先处理未保存修改，再刷新目标页。
    m_lastTabIndex = m_tabs->currentIndex();
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index){
        if (m_settingsTabChangeGuard) return;
        if (m_lastTabIndex == m_tabIndexSettings && index != m_tabIndexSettings
            && !confirmPendingSettings()) {
            m_settingsTabChangeGuard = true;
            m_tabs->setCurrentIndex(m_tabIndexSettings);
            m_settingsTabChangeGuard = false;
            return;
        }
        m_lastTabIndex = index;
        if (index == 1) {
            refreshBadgeList();
            if (m_badgePreview) m_badgePreview->playEnterAnimation();
        }
        if (index == m_tabIndexTask) {
            updateTaskPreview();
            if (m_taskPreviewLabel && m_taskPreviewLabel->isVisible())
                m_taskPreviewLabel->playEnterAnimation();
        }
        if (m_tabs->widget(index) == m_logView && m_logView)
            QTimer::singleShot(0, m_logView, &OperationLogView::playEnterAnimation);
        m_tabs->update();
        QTimer::singleShot(0, this, [this]{ m_tabs->update(); update(); });
        updateTabStatus();
    });
}

void MainWindow::updateStatusBarItems()
{
    if (m_statusNetBtn) {
        if (m_role == 0) {
            const bool listening = m_netServer && m_netServer->isListening();
            m_statusNetBtn->setText(listening
                ? QStringLiteral("● 监听中 :%1").arg(m_masterPort)
                : QStringLiteral("○ 未监听"));
            m_statusNetBtn->setToolTip(listening
                ? QStringLiteral("点击停止监听")
                : QStringLiteral("点击开始监听"));
        } else {
            const bool up = m_netClient && m_netClient->isReady();
            const bool connecting = m_netClient
                && (m_netClient->isConnecting() || m_netClient->isReconnectScheduled());
            if (up) {
                m_statusNetBtn->setText(QStringLiteral("● 已连接 %1:%2").arg(m_slaveHost).arg(m_slavePort));
            } else if (connecting) {
                m_statusNetBtn->setText(QStringLiteral("◌ 连接中…"));
            } else {
                m_statusNetBtn->setText(QStringLiteral("○ 未连接"));
            }
            m_statusNetBtn->setToolTip(QStringLiteral("点击前往设置管理连接"));
        }
    }
    if (m_statusRoleBtn) {
        m_statusRoleBtn->setText(m_role == 0 ? QStringLiteral("管理端") : QStringLiteral("登记端"));
    }
}

void MainWindow::registerCommands()
{
    if (!m_commandPalette) return;

    const auto isMaster = [this] { return m_role == 0; };
    const auto isSlave = [this] { return m_role == 1; };
    const auto always = [] { return true; };
    const auto switchTab = [this](int index) {
        if (m_tabs && index >= 0 && index < m_tabs->count() && m_tabs->isTabVisible(index))
            m_tabs->setCurrentIndex(index);
    };
    const auto applyThemeMode = [this](int mode) {
        m_themeMode = mode;
        if (m_themeCombo) {
            const int idx = m_themeCombo->findData(mode);
            if (idx >= 0) m_themeCombo->setCurrentIndex(idx);
        }
        applyTheme(mode);
        applyWindowBackdrop(m_backdropType);
        saveSettings();
    };

    QVector<CommandEntry> commands;
    // 导航
    commands.append({QStringLiteral("导航"), QStringLiteral("人员管理"), QStringLiteral("Ctrl+1"),
                     QStringLiteral("personnel renyuan"), isMaster, [switchTab] { switchTab(0); }});
    commands.append({QStringLiteral("导航"), QStringLiteral("胸卡制作"), QStringLiteral("Ctrl+2"),
                     QStringLiteral("badge xiongka"), isMaster, [switchTab] { switchTab(1); }});
    commands.append({QStringLiteral("导航"), QStringLiteral("打印任务"), QStringLiteral("Ctrl+3"),
                     QStringLiteral("task print dayin"), isMaster, [this, switchTab] { switchTab(m_tabIndexTask); }});
    commands.append({QStringLiteral("导航"), QStringLiteral("登记"), QString(),
                     QStringLiteral("register dengji"), isSlave, [this, switchTab] { switchTab(m_tabIndexReg); }});
    commands.append({QStringLiteral("导航"), QStringLiteral("登记记录"), QString(),
                     QStringLiteral("records jilu"), isSlave, [this, switchTab] { switchTab(m_tabIndexRegRecords); }});
    commands.append({QStringLiteral("导航"), QStringLiteral("操作日志"), QStringLiteral("Ctrl+4"),
                     QStringLiteral("log rizhi"), always, [switchTab] { switchTab(4); }});
    commands.append({QStringLiteral("导航"), QStringLiteral("设置"), QStringLiteral("Ctrl+,"),
                     QStringLiteral("settings shezhi"), always, [this, switchTab] { switchTab(m_tabIndexSettings); }});

    // 人员
    commands.append({QStringLiteral("人员"), QStringLiteral("添加人员"), QStringLiteral("Ctrl+N"),
                     QStringLiteral("add tianjia"), isMaster, [this] { onAdd(); }});
    commands.append({QStringLiteral("人员"), QStringLiteral("编辑当前人员"), QStringLiteral("Ctrl+E"),
                     QStringLiteral("edit bianji"), isMaster, [this] { onEdit(); }});
    commands.append({QStringLiteral("人员"), QStringLiteral("删除勾选人员"), QStringLiteral("Delete"),
                     QStringLiteral("delete shanchu"), isMaster, [this] { onDelete(); }});
    commands.append({QStringLiteral("人员"), QStringLiteral("批量删除"), QStringLiteral("Ctrl+Shift+Delete"),
                     QStringLiteral("batch delete piliang"), isMaster, [this] { onBatchDelete(); }});
    commands.append({QStringLiteral("人员"), QStringLiteral("自定义排序"), QString(),
                     QStringLiteral("sort paixu"), isMaster, [this] { onCustomSort(); }});
    commands.append({QStringLiteral("人员"), QStringLiteral("人员还原点"), QStringLiteral("Ctrl+Alt+Z"),
                     QStringLiteral("restore history huanyuan"), isMaster, [this] { onRestorePoints(); }});

    // 数据
    commands.append({QStringLiteral("数据"), QStringLiteral("导入人员表格（Excel/CSV/门禁/花名册）"), QStringLiteral("Ctrl+Shift+I"),
                     QStringLiteral("import excel csv access control menjin roster huamingce daoru"), isMaster, [this] { onImport(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("导出 Excel"), QStringLiteral("Ctrl+Shift+E"),
                     QStringLiteral("export excel daochu"), isMaster, [this] { onExportExcel(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("花名册暂存区"), QString(),
                     QStringLiteral("roster staging huamingce zancun"), isMaster, [this] { onImportRoster(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("导入人员照片（匹配/追加）"), QString(),
                     QStringLiteral("photo image tupian zhaopian pipei zhuijia"), isMaster, [this] { onImportPhotos(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("重定位照片路径"), QString(),
                     QStringLiteral("photo relocate repair path chongdingwei zhaopian"), isMaster, [this] { onRelocatePhotoPaths(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("导出标准图片包"), QString(),
                     QStringLiteral("export photo tupianbao"), isMaster, [this] { onExportPhotoPackage(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("生成导入模板"), QStringLiteral("Ctrl+Shift+T"),
                     QStringLiteral("template moban"), isMaster, [this] { onGenerateTemplate(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("导入数据库（合并/替换）"), QString(),
                     QStringLiteral("import merge db shujuku"), isMaster, [this] { onImportDb(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("导出数据库"), QString(),
                     QStringLiteral("export db shujuku"), isMaster, [this] { onExportDb(); }});
    commands.append({QStringLiteral("数据"), QStringLiteral("数据库备份管理"), QString(),
                     QStringLiteral("backup restore rollback beifen huigun"), isMaster, [this] { onBackupManager(); }});
    commands.append({QStringLiteral("帮助"), QStringLiteral("关于 / 检查更新"), QString(),
                     QStringLiteral("about update github banben gengxin"), always, [this] {
                         AboutDialog dlg(this);
                         dlg.exec();
                     }});

    // 胸卡/任务
    commands.append({QStringLiteral("胸卡/任务"), QStringLiteral("制作胸卡"), QStringLiteral("Ctrl+M"),
                     QStringLiteral("make badge zhizuo"), isMaster, [this] { onMakeBadge(); }});
    commands.append({QStringLiteral("胸卡/任务"), QStringLiteral("导出选中胸卡"), QString(),
                     QStringLiteral("export badge daochu"), isMaster, [this] { onExportSingle(); }});
    commands.append({QStringLiteral("胸卡/任务"), QStringLiteral("打印"), QString(),
                     QStringLiteral("print dayin"), isMaster, [this] {
                         if (m_tabs && m_tabs->currentIndex() == m_tabIndexTask)
                             onPrintSelectedTasks();
                         else
                             onPrint();
                     }});
    commands.append({QStringLiteral("胸卡/任务"), QStringLiteral("切换监听状态"), QString(),
                     QStringLiteral("listen server jianting"), isMaster, [this] { onListenToggled(); }});
    commands.append({QStringLiteral("胸卡/任务"), QStringLiteral("刷新数据"), QStringLiteral("F5"),
                     QStringLiteral("refresh shuaxin"), always, [this] {
                         if (m_role == 0) {
                             m_reportDataRefresh = true;
                             onRefresh();
                             refreshFilters();
                             refreshPrintTasks();
                         } else {
                             refreshRegRecords();
                         }
                     }});

    // 视图/主题
    commands.append({QStringLiteral("视图/主题"), QStringLiteral("聚焦搜索框"), QStringLiteral("Ctrl+F"),
                     QStringLiteral("search focus sousuo"), always, [this] {
                         if (!m_tabs) return;
                         if (m_tabs->currentIndex() == 0 && m_searchEdit) m_searchEdit->setFocus();
                         else if (m_tabs->currentIndex() == 1 && m_badgeSearchEdit) m_badgeSearchEdit->setFocus();
                         else if (m_tabs->currentIndex() == m_tabIndexTask && m_taskSearchEdit) m_taskSearchEdit->setFocus();
                         else if (m_tabs->currentIndex() == m_tabIndexSettings && m_settingsSearchEdit) m_settingsSearchEdit->setFocus();
                         else if (m_tabs->currentIndex() == m_tabIndexReg && m_regNameEdit) m_regNameEdit->setFocus();
                     }});
    commands.append({QStringLiteral("视图/主题"), QStringLiteral("切换亮色主题"), QString(),
                     QStringLiteral("theme light liangse"), always, [applyThemeMode] { applyThemeMode(0); }});
    commands.append({QStringLiteral("视图/主题"), QStringLiteral("切换暗色主题"), QString(),
                     QStringLiteral("theme dark anse"), always, [applyThemeMode] { applyThemeMode(1); }});
    commands.append({QStringLiteral("视图/主题"), QStringLiteral("切换跟随系统"), QString(),
                     QStringLiteral("theme system gensui"), always, [applyThemeMode] { applyThemeMode(2); }});
    commands.append({QStringLiteral("视图/主题"), QStringLiteral("全屏登记"), QStringLiteral("F11"),
                     QStringLiteral("fullscreen quanping"), isSlave, [this] {
                         if (m_tabs && m_tabIndexReg >= 0) m_tabs->setCurrentIndex(m_tabIndexReg);
                         if (isFullScreen()) showNormal();
                         else showFullScreen();
                         updateRegistrationFullscreenButton();
                     }});

    m_commandPalette->setCommands(commands);
}

// ========== TAB1 人员管理 ==========
void MainWindow::recordTaskUndo(const QString &label,
                                const QVector<TaskProto::PrintTask> &before,
                                const QVector<TaskProto::PrintTask> &after,
                                bool includesPersonHistory)
{
    TaskUndoCommand command;
    command.label = label;
    command.before = before;
    command.after = after;
    command.timestamp = QDateTime::currentMSecsSinceEpoch();
    command.includesPersonHistory = includesPersonHistory;
    const auto captureProofs = [&command](const QVector<TaskProto::PrintTask> &tasks) {
        for (const TaskProto::PrintTask &task : tasks) {
            const QString path = QDir::cleanPath(task.proofPath);
            if (path.isEmpty() || command.proofData.contains(path)) continue;
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) command.proofData.insert(path, file.readAll());
        }
    };
    captureProofs(before);
    captureProofs(after);
    m_taskUndoStack.append(command);
    if (m_taskUndoStack.size() > 100) m_taskUndoStack.removeFirst();
    m_taskRedoStack.clear();
    m_redoDomainOrder.clear();
}

bool MainWindow::applyTaskUndoState(const QVector<TaskProto::PrintTask> &target,
                                    const QVector<TaskProto::PrintTask> &opposite,
                                    const QMap<QString, QByteArray> &proofData)
{
    QMap<QString, TaskProto::PrintTask> targetByKey;
    QMap<QString, TaskProto::PrintTask> oppositeByKey;
    for (const auto &task : target) targetByKey.insert(task.taskKey, task);
    for (const auto &task : opposite) oppositeByKey.insert(task.taskKey, task);

    bool ok = true;
    for (auto it = oppositeByKey.cbegin(); it != oppositeByKey.cend(); ++it) {
        if (targetByKey.contains(it.key())) continue;
        const TaskProto::PrintTask existing = m_db.printTask(it.key());
        if (!existing.taskKey.isEmpty() && !m_db.deletePrintTask(it.key())) ok = false;
        deleteManagedProofImage(existing.proofPath);
    }
    for (auto it = targetByKey.cbegin(); it != targetByKey.cend(); ++it) {
        const TaskProto::PrintTask &task = it.value();
        if (!task.proofPath.isEmpty() && proofData.contains(QDir::cleanPath(task.proofPath))
            && !QFileInfo::exists(task.proofPath)) {
            QDir().mkpath(QFileInfo(task.proofPath).absolutePath());
            QSaveFile proof(task.proofPath);
            const QByteArray data = proofData.value(QDir::cleanPath(task.proofPath));
            if (!proof.open(QIODevice::WriteOnly) || proof.write(data) != data.size()
                || !proof.commit())
                ok = false;
        }
        if (!m_db.upsertPrintTask(task)
            || !m_db.updatePrintTaskStatus(task.taskKey, task.status, task.finishedAt)
            || !m_db.updatePrintTaskPickup(task.taskKey, task.pickedUp, task.pickedUpAt))
            ok = false;
    }
    return ok;
}

qint64 MainWindow::currentPersonHistoryTime(bool *canUndo) const
{
    if (canUndo) *canUndo = false;
    for (const PersonHistoryPoint &point : m_db.personHistory()) {
        if (!point.current) continue;
        if (canUndo) *canUndo = point.parentId > 0 && point.action != QStringLiteral("baseline");
        QDateTime time = QDateTime::fromString(point.createdAt, Qt::ISODateWithMs);
        if (!time.isValid()) time = QDateTime::fromString(point.createdAt, Qt::ISODate);
        return time.isValid() ? time.toMSecsSinceEpoch() : 0;
    }
    return 0;
}

void MainWindow::refreshAfterLocalUndo()
{
    onRefresh();
    refreshFilters();
    refreshBadgeList();
    refreshPrintTasks();
    refreshRegRecords();
    updateStatus();
}

void MainWindow::invalidatePersonCoupledTaskUndo()
{
    // 手动操作还原点会改变人员时间线的父子关系。只丢弃依赖该时间线的复合命令，
    // 纯打印/登记任务命令仍可撤销；统一重做顺序必须清空以免引用失效命令。
    m_taskUndoStack.erase(std::remove_if(m_taskUndoStack.begin(), m_taskUndoStack.end(),
                                         [](const TaskUndoCommand &command) {
                                             return command.includesPersonHistory;
                                         }),
                          m_taskUndoStack.end());
    m_taskRedoStack.erase(std::remove_if(m_taskRedoStack.begin(), m_taskRedoStack.end(),
                                         [](const TaskUndoCommand &command) {
                                             return command.includesPersonHistory;
                                         }),
                          m_taskRedoStack.end());
    m_redoDomainOrder.clear();
}

void MainWindow::onUndoPersonnel()
{
    bool canUndoPerson = false;
    const qint64 personTime = m_role == 0 ? currentPersonHistoryTime(&canUndoPerson) : 0;
    const bool undoTask = !m_taskUndoStack.isEmpty()
        && (!canUndoPerson || m_taskUndoStack.constLast().timestamp >= personTime);
    if (undoTask) {
        const TaskUndoCommand command = m_taskUndoStack.takeLast();
        bool ok = !command.includesPersonHistory || m_db.undoPersonHistory();
        if (ok && !applyTaskUndoState(command.before, command.after, command.proofData)) {
            if (command.includesPersonHistory) m_db.redoPersonHistory();
            ok = false;
        }
        if (!ok) {
            m_taskUndoStack.append(command);
            showTempStatus(QStringLiteral("撤销失败：%1").arg(m_db.lastError()));
            return;
        }
        m_taskRedoStack.append(command);
        m_redoDomainOrder.append(1);
        refreshAfterLocalUndo();
        showTempStatus(QStringLiteral("已撤销：%1（Ctrl+Y 重做）").arg(command.label));
        logOperation(QStringLiteral("撤销本地任务操作"), command.label);
        return;
    }
    if (m_role == 0 && canUndoPerson && m_db.undoPersonHistory()) {
        m_redoDomainOrder.append(0);
        refreshAfterLocalUndo();
        showTempStatus(QStringLiteral("已撤销上一次人员操作（Ctrl+Y 重做）"));
        logOperation(QStringLiteral("快捷键撤销人员操作"));
        return;
    }
    showTempStatus(QStringLiteral("没有可撤销的本地操作"));
}

void MainWindow::onRedoPersonnel()
{
    if (m_redoDomainOrder.isEmpty()) {
        showTempStatus(QStringLiteral("没有可重做的本地操作"));
        return;
    }
    const int domain = m_redoDomainOrder.takeLast();
    if (domain == 1 && !m_taskRedoStack.isEmpty()) {
        const TaskUndoCommand command = m_taskRedoStack.takeLast();
        bool ok = !command.includesPersonHistory || m_db.redoPersonHistory();
        if (ok && !applyTaskUndoState(command.after, command.before, command.proofData)) {
            if (command.includesPersonHistory) m_db.undoPersonHistory();
            ok = false;
        }
        if (!ok) {
            m_taskRedoStack.append(command);
            m_redoDomainOrder.append(domain);
            showTempStatus(QStringLiteral("重做失败：%1").arg(m_db.lastError()));
            return;
        }
        m_taskUndoStack.append(command);
        refreshAfterLocalUndo();
        showTempStatus(QStringLiteral("已重做：%1").arg(command.label));
        logOperation(QStringLiteral("重做本地任务操作"), command.label);
        return;
    }
    if (domain == 0 && m_role == 0 && m_db.redoPersonHistory()) {
        refreshAfterLocalUndo();
        showTempStatus(QStringLiteral("已重做人员操作"));
        logOperation(QStringLiteral("快捷键重做人员操作"));
        return;
    }
    showTempStatus(QStringLiteral("时间线已变化，该操作无法重做"));
}

// 后台搜索结果落地到胸卡列表
void MainWindow::applyBadgeList(const QVector<Student> &list)
{
    const int photoId = m_pendingPhotoBadgeId;
    m_pendingPhotoBadgeId = 0;
    const QSet<int> checkedIds = photoId > 0 ? QSet<int>{photoId}
                                            : StudentTableUtils::checkedStudentIds(m_badgeTable);
    const int activeId = StudentTableUtils::currentStudentId(m_badgeTable);
    const bool sortingWasEnabled = m_badgeTable->isSortingEnabled();
    const int sortSection = m_badgeTable->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder sortOrder = m_badgeTable->horizontalHeader()->sortIndicatorOrder();
    // 结果显示上限: 避免输入单个字符(如"1")命中数千人时重建超大表格卡死界面
    const int MAX_ROWS = 2000;
    const int shown = qMin(list.size(), MAX_ROWS);

    // 关键性能保护: 表头 ResizeToContents 模式下, 表格可见时逐项 setItem 会触发
    // O(n^2) 的列宽重算(每次 setItem 全表扫描), 填充期间先临时改为 Fixed, 完成后再恢复
    auto *hdr = m_badgeTable->horizontalHeader();
    QVector<int> resizeCols;
    for (int c = 0; c < m_badgeTable->columnCount(); ++c) {
        if (hdr->sectionResizeMode(c) == QHeaderView::ResizeToContents) {
            resizeCols.append(c);
            hdr->setSectionResizeMode(c, QHeaderView::Fixed);
        }
    }

    // 重建行时临时屏蔽信号, 避免 setItem/setCheckState 触发 itemChanged 进而 autoPreview 抢跑
    m_badgeTable->blockSignals(true);
    m_badgeTable->setSortingEnabled(false);
    m_badgeTable->setRowCount(shown);
    for (int i = 0; i < shown; ++i) {
        StudentTableUtils::fillStudentRow(m_badgeTable, i, list[i], true);
        if (checkedIds.contains(list[i].id))
            m_badgeTable->item(i, 0)->setCheckState(Qt::Checked);
    }
    // 人员→胸卡联动: 列表刷新完成后按姓名自动勾选目标学生
    if (!m_pendingBadgeNames.isEmpty()) {
        int checkedCnt = 0;
        for (int i = 0; i < shown; ++i) {
            if (m_pendingBadgeNames.contains(list[i].name)) {
                m_badgeTable->item(i, 0)->setCheckState(Qt::Checked);
                ++checkedCnt;
            }
        }
        m_pendingBadgeNames.clear();
        if (checkedCnt > 0)
            showTempStatus(QStringLiteral("已发送 %1 人到胸卡制作页并自动勾选, 可直接预览/导出/打印")
                               .arg(checkedCnt));
    }
    // 指定姓名时列表通常只有 1 条, 自动打勾便于直接导出
    if (photoId == 0 && !comboFilterValue(m_badgeNameCombo, QString()).isEmpty() && list.size() == 1)
        m_badgeTable->item(0, 0)->setCheckState(Qt::Checked);
    // 填充完成后恢复 ResizeToContents, 一次性重算列宽
    for (int c : resizeCols)
        hdr->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    if (sortingWasEnabled) {
        m_badgeTable->setSortingEnabled(true);
        if (sortSection >= 0) m_badgeTable->sortItems(sortSection, sortOrder);
    }
    m_badgeTable->blockSignals(false);
    // 刷新后仍定位原学生；原学生不在当前筛选结果时才回退到第一行。
    const int focusId = photoId > 0 ? photoId : m_pendingBadgeFocusId > 0 ? m_pendingBadgeFocusId : activeId;
    const int activeRow = StudentTableUtils::rowForStudentId(m_badgeTable, focusId);
    m_pendingBadgeFocusId = 0;
    if (activeRow >= 0)
    {
        m_badgeTable->setCurrentCell(activeRow, qMax(1, m_badgeTable->currentColumn()));
        m_badgeTable->scrollToItem(m_badgeTable->item(activeRow, 1),
                                   QAbstractItemView::PositionAtCenter);
    }
    else if (shown > 0)
        m_badgeTable->setCurrentCell(0, 1);
    if (list.size() > MAX_ROWS)
        showTempStatus(QStringLiteral("匹配 %1 人, 仅显示前 %2 条, 请输入更精确的关键字")
                           .arg(list.size()).arg(MAX_ROWS));
    if (m_tabs && m_tabs->currentIndex() == 1)
        updateTabStatus(); // 勾选数刷新到状态栏
    updateBadgeEditButton();
    autoPreview();
    if (photoId > 0) {
        if (activeRow >= 0) {
            m_badgeTable->setFocus();
            showTempStatus(QStringLiteral("已勾选识别到的人员，可预览、导出或打印"));
        } else {
            showTempStatus(QStringLiteral("未能在胸卡列表中定位识别到的人员"));
        }
    }
}

void MainWindow::onBadgeSelectionChanged()
{
    updateBadgeEditButton();
    autoPreview();
}

void MainWindow::autoPreview()
{
    m_previewTimer.start();
}

void MainWindow::doAutoPreview()
{
    Student s = currentSelectedStudent();
    if (s.id == 0) return;
    const int gen = ++m_previewGeneration;
    const QString photoDir = m_photoDirEdit->text().trimmed();
    // 值拷贝布局/模板/背景模式, 后台线程使用独立 BadgeMaker 实例, 完全避免共享状态
    const BadgeLayout L = m_maker.layout();
    const QImage tmpl = m_maker.templateImage();
    const int bgMode = m_maker.bgMode();
    auto *watcher = new QFutureWatcher<BadgePreviewImage>(this);
    connect(watcher, &QFutureWatcher<BadgePreviewImage>::finished, this,
            [this, watcher, gen]() {
                const auto preview = watcher->result();
                watcher->deleteLater();
                if (gen != m_previewGeneration) return; // 过期预览丢弃
                showBadgePreview(preview);
            });
    watcher->setFuture(QtConcurrent::run([s, photoDir, L, tmpl, bgMode]() {
        BadgeMaker maker;
        maker.setTemplateImage(tmpl);
        maker.setLayout(L);
        maker.setBgMode(bgMode);
        BadgePreviewImage preview;
        preview.layoutCoordinates = QSize(L.canvasW, L.canvasH);
        preview.image = maker.makeBadge(s, photoDir, true, true, &preview.elements);
        return preview;
    }));
}

void MainWindow::onBrowsePhotoDir()
{
    QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("选择照片目录"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    if (!d.isEmpty()) {
        m_photoDirEdit->setText(d);
        logOperation(QStringLiteral("设置照片目录"), d);
        showTempStatus(QStringLiteral("照片目录已更新"));
    }
}

void MainWindow::onLayoutChanged()
{
    BadgeLayout L = m_maker.layout();
    L.photoX = m_photoXEdit->value();  L.photoY = m_photoYEdit->value();
    L.photoW = m_photoWEdit->value();  L.photoH = m_photoHEdit->value();
    L.deptX  = m_deptXEdit->value();   L.deptY  = m_deptYEdit->value();
    L.classX = m_classXEdit->value();  L.classY = m_classYEdit->value();
    L.nameX  = m_nameXEdit->value();   L.nameY  = m_nameYEdit->value();
    L.deptSize  = m_deptSizeEdit->value();
    L.nameSize  = m_nameSizeEdit->value();
    L.classSize = m_classSizeEdit->value();
    m_maker.setLayout(L);
    autoPreview();
    updateTaskPreview(); // 版面变更时同步刷新打印任务页右侧预览
}

Student MainWindow::currentSelectedStudent() const
{
    for (int i = 0; i < m_badgeTable->rowCount(); ++i) {
        auto *item = m_badgeTable->item(i, 0);
        if (item && item->checkState() == Qt::Checked) {
            int id = item->data(Qt::UserRole).toInt();
            return m_db.get(id);
        }
    }
    // 否则取当前选中行
    int r = m_badgeTable->currentRow();
    if (r >= 0) {
        int id = m_badgeTable->item(r, 0)->data(Qt::UserRole).toInt();
        return m_db.get(id);
    }
    return Student();
}

QVector<Student> MainWindow::selectedBadgeStudents() const
{
    QVector<Student> out;
    for (int i = 0; i < m_badgeTable->rowCount(); ++i) {
        auto *item = m_badgeTable->item(i, 0);
        if (item && item->checkState() == Qt::Checked) {
            int id = item->data(Qt::UserRole).toInt();
            Student s = m_db.get(id);
            if (s.id > 0) out.append(s);
        }
    }
    return out;
}

void MainWindow::updateBadgeEditButton()
{
    if (!m_batchEditBtn || !m_badgeTable) return;
    const int checkedCount = StudentTableUtils::checkedStudentIds(m_badgeTable).size();
    const bool batch = checkedCount > 1;
    m_batchEditBtn->setText(batch ? QStringLiteral("批量修改")
                                   : QStringLiteral("编辑学生"));
    m_batchEditBtn->setToolTip(batch
        ? QStringLiteral("批量修改已勾选学生的班级、专业部或住宿类型")
        : QStringLiteral("编辑唯一勾选的学生；未勾选时编辑当前行"));
    m_batchEditBtn->setEnabled(checkedCount > 0 || StudentTableUtils::currentStudentId(m_badgeTable) > 0);
}

void MainWindow::loadBadgePreview(const Student &s)
{
    // 同步合成(用户主动点击"预览选中"时), 显示逻辑与异步预览共用
    BadgePreviewImage preview;
    preview.layoutCoordinates = QSize(m_maker.layout().canvasW, m_maker.layout().canvasH);
    preview.image = m_maker.makeBadge(s, m_photoDirEdit->text().trimmed(), true, true, &preview.elements);
    showBadgePreview(preview);
}

// 胸卡制作页与打印任务页共用同一套预览缩放逻辑。
static void showScaledBadgePreview(QLabel *label, const QImage &img,
                                   int fallbackWidth, int fallbackHeight, int zoomPercent = 100)
{
    if (!label || img.isNull()) return;
    QWidget *parent = label->parentWidget();
    while (parent && !qobject_cast<QScrollArea *>(parent)) parent = parent->parentWidget();
    int availW = fallbackWidth, availH = fallbackHeight;
    int vpW = 0, vpH = 0;
    const bool isBadgeCanvas = (label->objectName() == QStringLiteral("badgeCanvasPreview"));
    if (auto *scroll = qobject_cast<QScrollArea *>(parent)) {
        vpW = scroll->viewport()->width();
        vpH = scroll->viewport()->height();
        const int margin = isBadgeCanvas ? 4 : 4;
        availW = vpW - margin;
        availH = vpH - margin;
    }
    if (availW < 50) availW = fallbackWidth;
    if (availH < 50) availH = fallbackHeight;
    const QSize fitSize = img.size().scaled(availW, availH, Qt::KeepAspectRatio);
    const QSize displaySize(qMax(1, fitSize.width() * zoomPercent / 100),
                            qMax(1, fitSize.height() * zoomPercent / 100));
    label->setPixmap(QPixmap::fromImage(img).scaled(displaySize, Qt::KeepAspectRatio,
                                                     Qt::SmoothTransformation));
    if (isBadgeCanvas) {
        // 胸卡制作预览画布至少铺满视口，100% 缩放时不触发多余滚动条，小于 100% 时依然保持全白无灰底。
        const int targetW = (zoomPercent <= 100 && displaySize.width() <= vpW)
            ? vpW : qMax(displaySize.width(), vpW);
        const int targetH = (zoomPercent <= 100 && displaySize.height() <= vpH)
            ? vpH : qMax(displaySize.height(), vpH);
        label->resize(targetW, targetH);
    } else {
        label->resize(displaySize);
    }
}

void MainWindow::showBadgePreview(const BadgePreviewImage &preview)
{
    if (preview.image.isNull()) return;
    m_badgePreviewSource = preview.image;
    refreshBadgePreviewZoom();
    if (m_badgeZoomOverlay) m_badgeZoomOverlay->bringToFront();
    m_badgePreview->setCanvasElements(preview.elements, preview.layoutCoordinates);
}

void MainWindow::refreshBadgePreviewZoom()
{
    if (m_badgePreviewSource.isNull()) return;
    // 缩放只重采样已生成的预览图，不再等待后台重新制卡；拖动和点击动画逐帧可见。
    showScaledBadgePreview(m_badgePreview, m_badgePreviewSource,
                           500, 740, m_badgePreviewZoom);
    if (m_badgeZoomOverlay) m_badgeZoomOverlay->bringToFront();
    if (QWidget *vp = m_badgePreview ? m_badgePreview->parentWidget() : nullptr)
        vp->update();
    if (auto *clip = findChild<QWidget *>(QStringLiteral("badgeLayoutOverlayClip"))) {
        if (clip->isVisible()) {
            clip->raise();
            clip->update();
        }
    }
}

void MainWindow::onBatchEdit()
{
    auto list = selectedBadgeStudents();
    if (list.size() <= 1) {
        const int id = list.size() == 1 ? list.first().id : StudentTableUtils::currentStudentId(m_badgeTable);
        if (id <= 0) {
            QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择要编辑的学生"));
            return;
        }
        editStudentById(id);
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("批量修改 (%1 人)").arg(list.size()));
    dlg.resize(380, 220);
    auto *root = new QVBoxLayout(&dlg);
    auto *fl = new QFormLayout;

    // 新班级: 从已有班级中选择(支持输入过滤)
    auto *classCombo = new QComboBox;
    classCombo->setMinimumWidth(200);
    enableComboFilter(classCombo);
    classCombo->addItem(QStringLiteral("不修改"), QString());
    for (const QString &c : m_db.distinctClasses())
        classCombo->addItem(c, c);

    // 选择班级后显示对应专业部
    auto *deptLabel = new QLabel(QStringLiteral("（专业部将自动匹配）"));
    UiKit::setTone(deptLabel, QStringLiteral("muted"));

    auto *boardingCombo = new QComboBox;
    boardingCombo->addItem(QStringLiteral("不修改"), QString());
    boardingCombo->addItem(QStringLiteral("走读"), QStringLiteral("走读"));
    boardingCombo->addItem(QStringLiteral("住宿"), QStringLiteral("住宿"));

    fl->addRow(QStringLiteral("新班级:"), classCombo);
    fl->addRow(QStringLiteral("对应专业部:"), deptLabel);
    fl->addRow(QStringLiteral("新住宿类型:"), boardingCombo);
    root->addLayout(fl);

    // 选择班级时查询对应专业部
    connect(classCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&, deptLabel]{
        QString cls = classCombo->currentData().toString();
        if (cls.isEmpty()) {
            deptLabel->setText(QStringLiteral("（专业部将自动匹配）"));
            UiKit::setTone(deptLabel, QStringLiteral("muted"));
            return;
        }
        // 查询该班级对应的专业部
        QSqlQuery q(m_db.database());
        q.prepare(QStringLiteral("SELECT DISTINCT department FROM students WHERE class_name=? AND department<>''"));
        q.addBindValue(cls);
        QStringList depts;
        if (q.exec()) while (q.next()) depts << q.value(0).toString();
        if (depts.size() == 1) {
            deptLabel->setText(depts[0]);
            UiKit::setTone(deptLabel, QStringLiteral("ok"));
        } else if (depts.size() > 1) {
            deptLabel->setText(depts.join(QStringLiteral(" / ")));
            UiKit::setTone(deptLabel, QStringLiteral("warn"));
        } else {
            deptLabel->setText(QStringLiteral("（无对应专业部）"));
            UiKit::setTone(deptLabel, QStringLiteral("error"));
        }
    });

    auto *ok = new QPushButton(QStringLiteral("确定"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    root->addWidget(UiKit::makeDialogFooter(ok, cancel));
    UiKit::polishDialog(&dlg);

    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, &dlg, [&]{
        if (classCombo->currentData().isNull() && boardingCombo->currentData().toString().isEmpty()) {
            QMessageBox::warning(&dlg, QStringLiteral("提示"), QStringLiteral("请至少选择一项修改"));
            return;
        }
        dlg.accept();
    });

    if (dlg.exec() != QDialog::Accepted) return;

    QString newClass = classCombo->currentData().toString();
    QString newBoarding = boardingCombo->currentData().toString();
    QString newDept;
    if (!newClass.isEmpty()) {
        QSqlQuery q(m_db.database());
        q.prepare(QStringLiteral("SELECT DISTINCT department FROM students WHERE class_name=? AND department<>''"));
        q.addBindValue(newClass);
        if (q.exec() && q.next()) newDept = q.value(0).toString();
    }

    int cnt = 0;
    for (const Student &s : list) {
        Student updated = s;
        if (!newClass.isEmpty()) {
            updated.className = newClass;
            if (!newDept.isEmpty()) updated.department = newDept;
        }
        if (!newBoarding.isEmpty()) updated.boarding = newBoarding;
        if (m_db.updateOne(updated)) cnt++;
    }

    QString detail = QStringLiteral("选中=%1 成功=%2").arg(list.size()).arg(cnt);
    if (!newClass.isEmpty()) detail += QStringLiteral(" 班级→%1 专业部→%2").arg(newClass, newDept.isEmpty() ? QStringLiteral("不变") : newDept);
    if (!newBoarding.isEmpty()) detail += QStringLiteral(" 住宿→%1").arg(newBoarding);
    logOperation(QStringLiteral("批量修改"), detail);

    refreshFilters();
    onRefresh();
    QMessageBox::information(this, QStringLiteral("完成"),
                             QStringLiteral("共 %1 人, 成功修改 %2 人").arg(list.size()).arg(cnt));
}

void MainWindow::onExportSingle()
{
    auto list = selectedBadgeStudents();
    if (list.isEmpty()) { QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先勾选要导出的学生")); return; }
    QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择导出目录"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    if (dir.isEmpty()) return;
    int cnt = 0;
    for (const Student &s : list) {
        Student outputStudent = s;
        outputStudent.photoPath.clear();
        QImage img = m_maker.makeBadge(outputStudent, QString(), false, false);
        QString fname = QStringLiteral("%1_%2_%3.png").arg(s.department, s.className, s.name);
        fname.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
        QString path = QDir(dir).filePath(fname);
        if (img.save(path, "PNG")) cnt++;
    }
    logOperation(QStringLiteral("导出选中胸卡"),
                 QStringLiteral("目录=%1 选中=%2 成功=%3").arg(dir).arg(list.size()).arg(cnt));
    QMessageBox::information(this, QStringLiteral("完成"),
                             QStringLiteral("共 %1 张胸卡, 成功导出 %2 张").arg(list.size()).arg(cnt));
}

namespace {

QString printLogValue(QString value)
{
    value.replace(QLatin1Char('\r'), QLatin1Char(' '));
    value.replace(QLatin1Char('\n'), QLatin1Char(' '));
    value.replace(QLatin1Char(';'), QChar(0xff1b));
    return value.trimmed().isEmpty() ? QStringLiteral("未填写") : value.trimmed();
}

QString studentPrintDetails(const QVector<Student> &students)
{
    QStringList details;
    for (int i = 0; i < students.size(); ++i) {
        const Student &s = students.at(i);
        details.append(QStringLiteral("[%1]ID=%2,届数=%3,专业部=%4,班级=%5,姓名=%6,性别=%7,类型=%8")
                           .arg(i + 1).arg(s.id)
                           .arg(printLogValue(s.cohort), printLogValue(s.department),
                                printLogValue(s.className), printLogValue(s.name),
                                printLogValue(s.gender), printLogValue(s.boarding)));
    }
    return details.join(QStringLiteral("；"));
}

QString taskPrintDetails(const QVector<TaskProto::PrintTask> &tasks)
{
    QStringList details;
    for (int i = 0; i < tasks.size(); ++i) {
        const TaskProto::PrintTask &t = tasks.at(i);
        details.append(QStringLiteral(
            "[%1]任务=%2,人员ID=%3,专业部=%4,班级=%5,姓名=%6,性别=%7,类型=%8,付款=%9,金额=¥%10,配件=%11,备注=%12,来源=%13")
                           .arg(i + 1)
                           .arg(printLogValue(t.taskKey)).arg(t.studentId)
                           .arg(printLogValue(t.department), printLogValue(t.className),
                                printLogValue(t.name), printLogValue(t.gender),
                                printLogValue(t.boarding), t.paid ? QStringLiteral("是")
                                                                  : QStringLiteral("否"))
                           .arg(t.amountCents / 100.0, 0, 'f', 2)
                           .arg(printLogValue(t.accessories.join(QStringLiteral("+"))),
                                printLogValue(t.remark), printLogValue(t.source)));
    }
    return details.join(QStringLiteral("；"));
}

} // namespace

void MainWindow::onPrint()
{
    auto list = selectedBadgeStudents();
    if (list.isEmpty()) {
        Student s = currentSelectedStudent();
        if (s.id == 0) {
            QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先勾选或选中要打印的学生"));
            return;
        }
        list.append(s);
    }

    QVector<QImage> images;
    QStringList names;
    for (const Student &s : list) {
        Student printStudent = s;
        printStudent.photoPath.clear();
        QImage img = m_maker.makeBadge(printStudent, QString(), false, false);
        if (!img.isNull()) {
            images.append(img);
            names.append(s.name);
        }
    }
    if (images.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("无法生成胸卡图片"));
        return;
    }

    // 弹出 A4 打印预览二级界面, 用户可拖拽调整位置 + 选择打印机
    PrintPreviewDialog dlg(images, names, m_maker.layout().cardSizeMm, this);
    connect(&dlg, &PrintPreviewDialog::settingsSaveFinished, this, &MainWindow::showPrintSettingsSaveResult);
    if (dlg.exec() != QDialog::Accepted) return;

    // 使用用户在预览中设置的偏移量和打印机
    qreal offXmm = dlg.offsetXMm();
    qreal offYmm = dlg.offsetYMm();
    QString printerName = dlg.printerName();
    int copies = dlg.copies();

    QString err;
    if (!sendBadgesToPrinter(images, printerName, copies, offXmm, offYmm, dlg.cardSizeMm(), &err)) {
        QMessageBox::warning(this, QStringLiteral("错误"), err);
        logOperation(QStringLiteral("打印胸卡失败"),
                     QStringLiteral("打印机=%1 份数=%2 错误=%3 人员明细=%4")
                         .arg(printLogValue(printerName)).arg(copies)
                         .arg(printLogValue(err), studentPrintDetails(list)));
        return;
    }

    int total = images.size() * copies;
    logOperation(QStringLiteral("打印胸卡"),
                 QStringLiteral("共%1张(打印机:%2 份数:%3 位置:X=%4mm Y=%5mm) 人员明细=%6")
                     .arg(total).arg(printerName).arg(copies)
                     .arg(offXmm, 0, 'f', 1).arg(offYmm, 0, 'f', 1)
                     .arg(studentPrintDetails(list)));
    QMessageBox::information(this, QStringLiteral("完成"),
                             QStringLiteral("已发送 %1 张胸卡到打印机 \"%2\"").arg(total).arg(printerName));
}

// 公共打印函数: A4 竖版 300dpi, 每张胸卡一页 (70.1 x 105.1 mm)
bool MainWindow::sendBadgesToPrinter(const QVector<QImage> &images,
                                     const QString &printerName, int copies,
                                     qreal offXmm, qreal offYmm, const QSizeF &cardSize, QString *err)
{
    if (printerName.isEmpty() || printerName == QStringLiteral("(未检测到打印机)")) {
        if (err) *err = QStringLiteral("未检测到可用打印机, 请先安装打印机驱动。");
        return false;
    }
    // 直接创建 QPrinter, 不弹系统打印对话框
    QPrinter printer(QPrinter::HighResolution);
    BadgePrintGeometry::configure(printer, printerName);
    const QPointF offset(offXmm, offYmm);
    printer.setCopyCount(copies);

    QPainter p(&printer);
    if (!p.isActive()) {
        if (err) *err = QStringLiteral("打印机 \"%1\" 无法启动打印任务").arg(printerName);
        return false;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF card = BadgePrintGeometry::deviceRect(offset, cardSize, printer.resolution());
    for (int i = 0; i < images.size(); ++i) {
        if (i > 0 && !printer.newPage()) {
            if (err) *err = QStringLiteral("打印机无法开始下一页");
            return false;
        }
        p.drawImage(card, images[i]);
    }
    const bool ended = p.end();
    if (!ended && err) *err = QStringLiteral("打印任务结束失败");
    return ended;
}

// ========== 功能联动 + 右键菜单 + 关键字搜索 ==========

// 人员管理 -> 胸卡制作: 把勾选/选中的学生发送到 Tab2 并自动勾选
void MainWindow::onMakeBadge()
{
    QVector<int> ids;
    QStringList names;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto *chk = m_table->item(r, 0);
        if (chk && chk->checkState() == Qt::Checked) {
            int id = chk->data(Qt::UserRole).toInt();
            if (id > 0) { ids.append(id); names.append(m_table->item(r, 4)->text()); }
        }
    }
    if (ids.isEmpty()) {
        // 若未勾选，回退到当前选中的行
        QSet<int> selectedRows;
        for (const auto &range : m_table->selectedRanges()) {
            for (int r = range.topRow(); r <= range.bottomRow(); ++r)
                selectedRows.insert(r);
        }
        if (selectedRows.isEmpty() && m_table->currentRow() >= 0)
            selectedRows.insert(m_table->currentRow());
        QList<int> sortedRows = selectedRows.values();
        std::sort(sortedRows.begin(), sortedRows.end());
        for (int r : sortedRows) {
            auto *chk = m_table->item(r, 0);
            auto *nameItem = m_table->item(r, 4);
            if (!chk || !nameItem) continue;
            const int id = chk->data(Qt::UserRole).toInt();
            if (id > 0) { ids.append(id); names.append(nameItem->text()); }
        }
    }
    if (ids.isEmpty()) {
        showTempStatus(QStringLiteral("请先勾选或选中要制作胸卡的学生"));
        return;
    }

    QStringList uniqueNames;
    for (const QString &n : std::as_const(names)) {
        if (!n.trimmed().isEmpty() && !uniqueNames.contains(n.trimmed()))
            uniqueNames.append(n.trimmed());
    }

    // 记录待勾选学生姓名: 异步列表刷新完成后按姓名自动勾选
    m_pendingBadgeNames.clear();
    for (const QString &n : std::as_const(uniqueNames)) m_pendingBadgeNames.insert(n);

    // 清空原筛选并自动筛选为本次发送的人员
    auto resetCombo = [](QComboBox *cb){
        if (auto *tags = comboTagEdit(cb)) tags->clearTags(false);
        cb->blockSignals(true);
        cb->setCurrentIndex(-1);
        cb->clearEditText();
        cb->blockSignals(false);
    };
    resetCombo(m_badgeDeptCombo);
    resetCombo(m_badgeClassCombo);
    resetCombo(m_badgeNameCombo);
    m_chkDay->blockSignals(true); m_chkDay->setChecked(false); m_chkDay->blockSignals(false);
    m_chkBoard->blockSignals(true); m_chkBoard->setChecked(false); m_chkBoard->blockSignals(false);
    if (m_badgeSearchEdit) {
        m_badgeSearchEdit->blockSignals(true);
        m_badgeSearchEdit->clear();
        m_badgeSearchEdit->blockSignals(false);
    }

    if (uniqueNames.size() <= 8) {
        if (auto *nameTags = comboTagEdit(m_badgeNameCombo)) {
            auto prevCb = [this] { onBadgeNameChanged(); };
            nameTags->setTagsChangedCallback(nullptr);
            for (const QString &n : std::as_const(uniqueNames))
                nameTags->addTag(n);
            nameTags->setTagsChangedCallback(prevCb);
        }
    } else if (m_badgeSearchEdit) {
        QStringList patterns;
        patterns.reserve(uniqueNames.size());
        for (const QString &n : std::as_const(uniqueNames))
            patterns.append(QStringLiteral("^%1$").arg(QRegularExpression::escape(n)));
        m_badgeSearchEdit->blockSignals(true);
        m_badgeSearchEdit->setText(patterns.join(QStringLiteral(", ")));
        m_badgeSearchEdit->blockSignals(false);
    }

    refreshBadgeList();
    if (m_tabs) m_tabs->setCurrentIndex(1);
    m_badgeTable->setRowCount(0);
    showTempStatus(QStringLiteral("已筛选并加载 %1 名学生到胸卡制作页").arg(ids.size()));
    logOperation(QStringLiteral("人员→胸卡联动"),
                 QStringLiteral("发送 %1 人到胸卡制作: %2").arg(ids.size()).arg(uniqueNames.join(QStringLiteral("、"))));

    // 兜底: 若异步刷新 3 秒内未完成(pending 未清空), 同步查询并勾选
    QTimer::singleShot(3000, this, [this]{
        if (!m_pendingBadgeNames.isEmpty()) {
            ++m_searchGeneration;
            QVector<Student> list = DbManager::queryBackground(
                m_dbPath, QString(), QString(), QString(), QString(), QString());
            applyBadgeList(list);
        }
    });
}

// 人员管理表右键菜单: 支持单元格级操作(复制单值/编辑) + 多选批量操作
void MainWindow::onTableContextMenu(const QPoint &pos)
{
    int row = m_table->rowAt(pos.y());
    int col = m_table->columnAt(pos.x());
    if (row < 0) return;
    // 右键选择已由 eventFilter 处理(已选中元素保持选中集, 未选中才单独选中)
    auto *cellItem = m_table->item(row, col);
    QString cellText = cellItem ? cellItem->text() : QString();
    int selCount = m_table->selectedItems().size();
    bool hasValue = (col != 0 && !cellText.isEmpty());

    QMenu menu(this);
    QAction *actCopyCell = nullptr;
    if (hasValue) {
        QString preview = cellText;
        if (preview.size() > 10) preview = preview.left(10) + QStringLiteral("…");
        actCopyCell = menu.addAction(QStringLiteral("复制 \"%1\"").arg(preview));
    }
    QAction *actEditStudent = menu.addAction(QStringLiteral("编辑该学生..."));
    menu.addSeparator();
    QAction *actCopySel = nullptr;
    QAction *actBatchEdit = nullptr;
    if (selCount > 1) {
        actCopySel = menu.addAction(QStringLiteral("批量复制选中单元格 (%1 个)").arg(selCount));
        actBatchEdit = menu.addAction(QStringLiteral("批量修改选中单元格值..."));
        menu.addSeparator();
    }
    QAction *actMake   = menu.addAction(QStringLiteral("制作胸卡 (跳转胸卡制作页)"));
    QAction *actCopyRow = menu.addAction(QStringLiteral("复制整行信息"));
    QAction *actDel    = menu.addAction(QStringLiteral("删除该学生..."));
    QAction *actPhoto  = menu.addAction(QStringLiteral("打开照片所在文件夹"));

    QAction *chosen = menu.exec(m_table->viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == actCopyCell) {
        // 右键不改变选择, 单值复制直接复制右键单元格的文本
        QApplication::clipboard()->setText(cellText);
        showTempStatus(QStringLiteral("已复制: %1").arg(cellText));
        logOperation(QStringLiteral("复制单元格"), cellText);
    }
    else if (chosen == actEditStudent) onEdit();
    else if (chosen == actCopySel) copySelectedCells(m_table);
    else if (chosen == actBatchEdit) batchEditCells(m_table, false);
    else if (chosen == actMake)    onMakeBadge();
    else if (chosen == actCopyRow) copyRowsToClipboard(false);
    else if (chosen == actDel)     onDelete();
    else if (chosen == actPhoto)   openPhotoFolderOfRow();
}

// 胸卡制作表右键菜单: 支持单元格级操作(复制单值/编辑) + 多选批量操作
void MainWindow::onBadgeTableContextMenu(const QPoint &pos)
{
    int row = m_badgeTable->rowAt(pos.y());
    int col = m_badgeTable->columnAt(pos.x());
    if (row < 0) return;
    // 右键选择已由 eventFilter 处理(已选中元素保持选中集, 未选中才单独选中)
    auto *cellItem = m_badgeTable->item(row, col);
    QString cellText = cellItem ? cellItem->text() : QString();
    int selCount = m_badgeTable->selectedItems().size();
    bool hasValue = (col != 0 && !cellText.isEmpty());
    auto *chkItem = m_badgeTable->item(row, 0);
    bool checked = chkItem && chkItem->checkState() == Qt::Checked;
    int rowId = (chkItem) ? chkItem->data(Qt::UserRole).toInt() : 0;

    QMenu menu(this);
    QAction *actCopyCell = nullptr;
    if (hasValue) {
        QString preview = cellText;
        if (preview.size() > 10) preview = preview.left(10) + QStringLiteral("…");
        actCopyCell = menu.addAction(QStringLiteral("复制 \"%1\"").arg(preview));
    }
    QAction *actEditStudent = menu.addAction(QStringLiteral("编辑该学生..."));
    menu.addSeparator();
    QAction *actCopySel = nullptr;
    QAction *actBatchEdit = nullptr;
    if (selCount > 1) {
        actCopySel = menu.addAction(QStringLiteral("批量复制选中单元格 (%1 个)").arg(selCount));
        actBatchEdit = menu.addAction(QStringLiteral("批量修改选中单元格值..."));
        menu.addSeparator();
    }
    QAction *actPreview = menu.addAction(QStringLiteral("预览胸卡"));
    QAction *actToggle = menu.addAction(checked ? QStringLiteral("取消勾选") : QStringLiteral("勾选"));
    menu.addSeparator();
    QAction *actLocate = menu.addAction(QStringLiteral("在「人员管理」中定位"));
    QAction *actCopyRow = menu.addAction(QStringLiteral("复制整行信息"));
    QAction *actExport = menu.addAction(QStringLiteral("导出勾选胸卡..."));
    QAction *actPrint  = menu.addAction(QStringLiteral("打印勾选胸卡..."));

    QAction *chosen = menu.exec(m_badgeTable->viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == actCopyCell) {
        // 右键不改变选择, 单值复制直接复制右键单元格的文本
        QApplication::clipboard()->setText(cellText);
        showTempStatus(QStringLiteral("已复制: %1").arg(cellText));
        logOperation(QStringLiteral("复制单元格"), cellText);
    }
    else if (chosen == actEditStudent) editStudentById(rowId);
    else if (chosen == actCopySel)   copySelectedCells(m_badgeTable);
    else if (chosen == actBatchEdit) batchEditCells(m_badgeTable, true);
    else if (chosen == actPreview) {
        if (rowId > 0) {
            Student s = m_db.get(rowId);
            loadBadgePreview(s);
            logOperation(QStringLiteral("预览胸卡"),
                         QStringLiteral("%1 %2 %3").arg(s.department, s.className, s.name));
        }
    } else if (chosen == actToggle) {
        if (chkItem) {
            chkItem->setCheckState(checked ? Qt::Unchecked : Qt::Checked);
            autoPreview();
        }
    } else if (chosen == actLocate) {
        if (rowId > 0) locateInPersonnel(rowId);
    } else if (chosen == actCopyRow) {
        copyRowsToClipboard(true);
    } else if (chosen == actExport) {
        onExportSingle();
    } else if (chosen == actPrint) {
        onPrint();
    }
}

// 胸卡 -> 人员管理: 重置 Tab1 筛选并定位高亮该学生
void MainWindow::locateInPersonnel(int id)
{
    auto resetCombo = [](QComboBox *cb){ cb->blockSignals(true); cb->setCurrentIndex(0); cb->blockSignals(false); };
    resetCombo(m_deptCombo);
    resetCombo(m_genderCombo);
    resetCombo(m_boardingCombo);
    if (m_searchEdit) m_searchEdit->clear();
    // 同步查询全部并填充(定位是低频操作), 保证立即定位; onRefresh 已异步化, 不依赖它
    fillPersonnelTable(m_db.query(QString(), QString(), QString(), QString(), QString(), 3000));

    int found = -1;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto *item = m_table->item(r, 0);
        if (item && item->data(Qt::UserRole).toInt() == id) { found = r; break; }
    }
    m_table->clearSelection();
    if (found >= 0) {
        m_table->selectRow(found);
        m_table->setCurrentCell(found, 4);
        m_table->scrollToItem(m_table->item(found, 4), QAbstractItemView::PositionAtCenter);
    }
    if (m_tabs) m_tabs->setCurrentIndex(0);
    Student s = m_db.get(id);
    showTempStatus(found >= 0
        ? QStringLiteral("已在「人员管理」中定位: %1 %2 %3").arg(s.department, s.className, s.name)
        : QStringLiteral("未找到该学生记录 (id=%1)").arg(id));
    logOperation(QStringLiteral("胸卡→人员联动"), QStringLiteral("定位学生 id=%1 %2").arg(id).arg(s.name));
}

// 复制选中/勾选行的信息到剪贴板 (fromBadge=true 时读胸卡列表)
void MainWindow::copyRowsToClipboard(bool fromBadge)
{
    QTableWidget *t = fromBadge ? m_badgeTable : m_table;
    const auto data = StudentTableUtils::rowsData(t, fromBadge);
    if (data.count == 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("没有可复制的行"));
        return;
    }
    QApplication::clipboard()->setText(data.text);
    showTempStatus(QStringLiteral("已复制 %1 行学生信息到剪贴板").arg(data.count));
    logOperation(QStringLiteral("复制信息"), QStringLiteral("%1 行").arg(data.count));
}

// 打开当前行学生的照片所在文件夹
void MainWindow::openPhotoFolderOfRow()
{
    int r = m_table->currentRow();
    if (r < 0) { QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一行")); return; }
    QString path = m_table->item(r, 7)->text().trimmed();
    if (path.isEmpty()) { QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("该学生未设置照片路径")); return; }
    QString dir = QFileInfo(path).absolutePath();
    if (!QFileInfo::exists(dir)) { QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("照片目录不存在:\n%1").arg(dir)); return; }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    logOperation(QStringLiteral("打开照片目录"), dir);
}

// 复制选中的单元格值: 单个值直接复制文本; 多个值以表格格式复制(纯文本 TSV + HTML 表格,
// 粘贴到 Excel/WPS 自动还原表格)
void MainWindow::copySelectedCells(QTableWidget *t)
{
    const auto data = StudentTableUtils::selectedCellsData(t);
    if (data.count == 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选中要复制的单元格"));
        return;
    }
    if (data.count == 1) {
        QApplication::clipboard()->setText(data.text);
        showTempStatus(QStringLiteral("已复制: %1").arg(data.text));
    } else {
        QApplication::clipboard()->setMimeData(StudentTableUtils::createMimeData(data));
        showTempStatus(QStringLiteral("已以表格格式复制 %1 个单元格值").arg(data.count));
    }
    logOperation(QStringLiteral("复制单元格"), QStringLiteral("%1 个值").arg(data.count));
}

bool MainWindow::acquireRoleInstanceLock(int role)
{
    role = role == 1 ? 1 : 0;
    if (!m_instanceGuardEnabled) return true;
    if (m_roleInstanceLock && m_lockedRole == role) return true;

    auto nextLock = std::make_unique<QLockFile>(roleInstanceLockPath(role));
    if (!nextLock->tryLock(0)) return false;

    if (m_roleInstanceLock) m_roleInstanceLock->unlock();
    m_roleInstanceLock = std::move(nextLock);
    m_lockedRole = role;
    return true;
}

bool MainWindow::applyDatabaseDirectory(const QString &directory, QString *error)
{
    const QString input = QDir::fromNativeSeparators(directory.trimmed());
    if (input.isEmpty()) {
        if (error) *error = QStringLiteral("数据库目录不能为空。可以点击“恢复默认”使用系统文档目录。");
        return false;
    }

    const QString normalized = QDir::cleanPath(QFileInfo(input).absoluteFilePath());
    const QFileInfo location(normalized);
    if (location.exists() && !location.isDir()) {
        if (error) *error = QStringLiteral("所选路径是文件而不是目录：\n%1").arg(normalized);
        return false;
    }
    if (!QDir().mkpath(normalized)) {
        if (error) *error = QStringLiteral("无法创建或写入数据库目录：\n%1").arg(normalized);
        return false;
    }

    const QString targetPath = databasePathForRole(normalized, m_role);
    if (QDir::cleanPath(targetPath).compare(QDir::cleanPath(m_dbPath), Qt::CaseInsensitive) == 0) {
        m_databaseDir = normalized;
        if (m_databaseDirEdit)
            m_databaseDirEdit->setText(QDir::toNativeSeparators(normalized));
        return true;
    }

    // 丢弃仍在排队的旧库查询结果，避免切换后旧线程回写界面。
    ++m_searchGeneration;
    ++m_personGeneration;
    ++m_filterGeneration;
    ++m_previewGeneration;
    m_badgeSearchTimer.stop();
    m_personSearchTimer.stop();
    m_previewTimer.stop();

    const QString oldPath = m_dbPath;
    const QString oldStagingPath = QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db"));
    const QString targetStagingPath = QDir(normalized).filePath(QStringLiteral("roster_staging.db"));
    const bool targetExisted = QFile::exists(targetPath);
    m_db.close();

    // 新目录没有同角色数据库时，完整复制当前库，实现无感迁移。
    if (!targetExisted && QFile::exists(oldPath) && !QFile::copy(oldPath, targetPath)) {
        m_db.open(oldPath);
        m_db.initSchema();
        if (error) *error = QStringLiteral("无法把当前数据库迁移到：\n%1\n\n请检查目录权限或磁盘空间。")
                                .arg(targetPath);
        return false;
    }
    if (!QFile::exists(targetStagingPath) && QFile::exists(oldStagingPath)
        && !QFile::copy(oldStagingPath, targetStagingPath)) {
        m_db.open(oldPath);
        m_db.initSchema();
        if (error) *error = QStringLiteral("正式数据库已复制，但花名册暂存库无法迁移到：\n%1")
                                .arg(targetStagingPath);
        return false;
    }

    if (!m_db.open(targetPath) || !m_db.initSchema()) {
        const QString openError = m_db.lastError();
        m_db.close();
        m_db.open(oldPath);
        m_db.initSchema();
        if (error) *error = QStringLiteral("目标数据库无法打开：\n%1\n\n%2\n\n已恢复使用原数据库。")
                                .arg(targetPath, openError);
        return false;
    }

    m_databaseDir = normalized;
    m_dbPath = targetPath;
    scheduleFaceIndex();
    if (m_databaseDirEdit)
        m_databaseDirEdit->setText(QDir::toNativeSeparators(normalized));

    if (m_role == 0) {
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        refreshPrintTasks();
    } else {
        refreshRegRecords();
    }
    updateStatus();
    logOperation(QStringLiteral("切换数据库目录"),
                 QStringLiteral("%1 → %2").arg(oldPath, targetPath));
    return true;
}

QJsonObject MainWindow::paymentConfigMessage() const
{
    return TaskProto::makePaymentConfig(m_cardPriceCents, m_shellPriceCents,
                                        m_ropePriceCents, m_photoPriceCents,
                                        m_deleteTaskPassword);
}

void MainWindow::applyPaymentConfig(const QJsonObject &msg)
{
    auto price = [&msg](const char *key, int fallback) {
        return qBound(0, msg.value(QLatin1String(key)).toInt(fallback), 99900);
    };
    m_cardPriceCents = price("card_cents", m_cardPriceCents);
    m_shellPriceCents = price("shell_cents", m_shellPriceCents);
    m_ropePriceCents = price("rope_cents", m_ropePriceCents);
    m_photoPriceCents = price("photo_cents", m_photoPriceCents);
    m_deleteTaskPassword = msg.value(QStringLiteral("delete_password")).toString();
    const auto updateSpin = [](QDoubleSpinBox *spin, int cents) {
        if (!spin) return;
        spin->blockSignals(true);
        spin->setValue(cents / 100.0);
        spin->blockSignals(false);
    };
    updateSpin(m_cardPriceSpin, m_cardPriceCents);
    updateSpin(m_shellPriceSpin, m_shellPriceCents);
    updateSpin(m_ropePriceSpin, m_ropePriceCents);
    updateSpin(m_photoPriceSpin, m_photoPriceCents);
    if (m_deleteTaskPasswordEdit) {
        QSignalBlocker blocker(m_deleteTaskPasswordEdit);
        m_deleteTaskPasswordEdit->setText(m_deleteTaskPassword);
    }
    updateSettingsSaveButtonVisibility();
    updateRegistrationFormState();
    saveSettings();
}

void MainWindow::applyRole(int role)
{
    const int requestedRole = role == 1 ? 1 : 0;
    if (!acquireRoleInstanceLock(requestedRole)) {
        QMessageBox::warning(this, QStringLiteral("无法切换角色"),
                             QStringLiteral("%1已在另一个进程中运行。")
                                 .arg(requestedRole == 0 ? QStringLiteral("管理端")
                                                         : QStringLiteral("登记端")));
        if (m_roleCombo) m_roleCombo->setCurrentIndex(m_role);
        return;
    }
    // 停掉旧网络与未决队列
    if (m_netServer) m_netServer->stop();
    if (m_netClient) m_netClient->disconnectFromServer();
    if (m_proofUploadServer) m_proofUploadServer->stop();
    m_pendingReplies.clear();
    m_conflictQueue.clear();
    m_conflictDialogOpen = false;

    m_role = requestedRole;
    setWindowTitle(QStringLiteral("证好办（%1）")
                       .arg(m_role == 0 ? QStringLiteral("管理端")
                                        : QStringLiteral("登记端")));

    // 按角色在用户配置的目录中重开数据库。
    QString dbDir = m_databaseDir.trimmed();
    if (dbDir.isEmpty()) dbDir = defaultDatabaseDirectory();
    if (!QDir().mkpath(dbDir)) {
        dbDir = defaultDatabaseDirectory();
        QDir().mkpath(dbDir);
        m_databaseDir = dbDir;
        QMessageBox::warning(this, QStringLiteral("数据库目录不可用"),
                             QStringLiteral("自定义目录不可用，已回退至：\n%1").arg(dbDir));
    }
    const QString dbPath = databasePathForRole(dbDir, m_role);
    if (dbPath != m_dbPath) {
        m_db.close();
        if (!m_db.open(dbPath))
            QMessageBox::critical(this, QStringLiteral("错误"),
                                  QStringLiteral("数据库打开失败: %1").arg(m_db.lastError()));
        m_db.initSchema();
        m_dbPath = dbPath;
        logOperation(QStringLiteral("切换数据库"), dbPath);
    }

    QTimer::singleShot(250, this, &MainWindow::scheduleFaceIndex);
    // Tab 可见性: 管理端=人员管理/胸卡制作/打印任务/日志/设置;
    // 登记端=自助登记/本地登记记录/日志/设置。
    m_tabs->setTabVisible(0, m_role == 0);
    m_tabs->setTabVisible(1, m_role == 0);
    m_tabs->setTabVisible(m_tabIndexTask, m_role == 0);
    m_tabs->setTabVisible(m_tabIndexReg, m_role == 1);
    m_tabs->setTabVisible(m_tabIndexRegRecords, m_role == 1);

    // Tab 样式始终由 applyTheme() 统一管理，从机不再强制白底黑字。
    m_tabs->setStyleSheet(QString());

    if (m_roleCombo) m_roleCombo->setCurrentIndex(m_role);
    if (m_networkPortSpin)
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
    updateSettingsSaveButtonVisibility();
    if (m_paymentSettingsGroup) m_paymentSettingsGroup->setVisible(m_role == 0);
    if (auto *paymentSection = findChild<QWidget *>(QStringLiteral("paymentSettingsSection")))
        paymentSection->setVisible(m_role == 0);
    if (m_deleteTaskPasswordEdit) m_deleteTaskPasswordEdit->setEnabled(m_role == 0);
    if (m_requireClientConfirmCheck) m_requireClientConfirmCheck->setEnabled(m_role == 0);
    if (m_settingsNetworkForm) {
        if (m_deleteTaskPasswordEdit)
            m_settingsNetworkForm->setRowVisible(m_deleteTaskPasswordEdit, m_role == 0);
        if (m_requireClientConfirmCheck)
            m_settingsNetworkForm->setRowVisible(m_requireClientConfirmCheck, m_role == 0);
    }
    for (QMenu *menu : std::as_const(m_managementMenus)) {
        if (menu) menu->menuAction()->setVisible(m_role == 0);
    }
    updateRegistrationFullscreenButton();
    if (m_masterIpCombo) m_masterIpCombo->setEditText(m_slaveHost);
    if (m_connectionPortLabel)
        m_connectionPortLabel->setText(QStringLiteral("端口: %1").arg(m_slavePort));
    if (m_relayoutSettings) m_relayoutSettings();

    ensureNetworkObjects();
    if (m_netServer)
        m_netServer->setRequireClientConfirmation(m_requireClientConfirm);
    if (m_role == 0) {
        if (!m_netServer->start(m_masterPort))
            showTempStatus(QStringLiteral("监听端口 %1 失败，端口可能已被占用").arg(m_masterPort));
        updateListenUi();
        refreshSlaveList();
        refreshPrintTasks();
        onRefresh(); // 主机人员库可能已变化
        updateMasterDiscoveryState();
    } else {
        updateListenUi();
        m_netClient->setServer(m_slaveHost, m_slavePort);
        m_netClient->setIdentity(m_slaveId, m_slaveName);
        if (!m_slaveHost.isEmpty())
            m_netClient->connectToServer(); // 上线自动连主机 (断线指数退避重连)
        updateConnectUi();
        updateMasterDiscoveryState();
        refreshRegRecords();
        if (!m_proofUploadServer) {
            m_proofUploadServer = new ProofUploadServer(this);
            connect(m_proofUploadServer, &ProofUploadServer::proofReceived, this,
                    [this](const QString &path, const QString &originalName) {
                if (m_role != 1 || !m_regProofEdit) return;
                const QString previous = m_regProofEdit->text().trimmed();
                if (!previous.isEmpty() && previous != path)
                    deleteManagedProofImage(previous);
                m_regProofEdit->setText(path);
                showTempStatus(QStringLiteral("已从手机接收证明图片：%1").arg(originalName));
                logOperation(QStringLiteral("接收手机证明图片"), originalName);
            });
            connect(m_proofUploadServer, &ProofUploadServer::listeningChanged, this,
                    [this](bool listening, quint16 port, const QString &message) {
                if (!m_proofUploadStateLabel) return;
                m_proofUploadStateLabel->setText(listening
                    ? QStringLiteral("手机证明上传：监听中 :%1").arg(port)
                    : QStringLiteral("手机证明上传：%1").arg(message));
                UiKit::setTone(m_proofUploadStateLabel, listening
                    ? QStringLiteral("ok") : QStringLiteral("warn"));
            });
        }
        QString registrationHost;
        QHostAddress configuredMaster;
        if (configuredMaster.setAddress(m_slaveHost)) {
            if (configuredMaster.protocol() == QAbstractSocket::IPv4Protocol
                && !configuredMaster.isLoopback())
                registrationHost = configuredMaster.toString();
        } else {
            for (const auto &address : QHostInfo::fromName(m_slaveHost).addresses()) {
                if (address.protocol() == QAbstractSocket::IPv4Protocol
                    && address.isSiteLocal() && !address.isLoopback()) {
                    registrationHost = address.toString();
                    break;
                }
            }
        }
        if (!m_proofUploadServer->start(m_slaveId, m_slaveName, m_databaseDir, registrationHost)
            && m_proofUploadStateLabel) {
            m_proofUploadStateLabel->setText(
                QStringLiteral("手机证明上传：%1").arg(m_proofUploadServer->lastError()));
            UiKit::setTone(m_proofUploadStateLabel, QStringLiteral("warn"));
        }
        // 等收到 welcome 后由 onClientReadyChanged 统一拉取，
        // 避免 TCP 连接中连续弹“未连接主机”提示。
    }

    updateRegistrationConnectionPlacement();

    saveSettings();
    if (m_trayIcon) applyTraySettings();
    updateStatusBarItems();
    updateTabStatus();
}

bool MainWindow::ensureNetworkObjects()
{
    bool created = false;
    if (!m_netServer) {
        m_netServer = new NetServer(this);
        m_netServer->setRequireClientConfirmation(m_requireClientConfirm);
        connect(m_netServer, &NetServer::slaveConnected, this, &MainWindow::onSlaveConnected);
        connect(m_netServer, &NetServer::slaveDisconnected, this, &MainWindow::onSlaveDisconnected);
        connect(m_netServer, &NetServer::messageReceived, this, &MainWindow::onMasterMessage);
        connect(m_netServer, &NetServer::slaveConfirmationRequested,
                this, &MainWindow::showMasterConfirmDialog);
        connect(m_netServer, &NetServer::slaveConfirmationStateChanged,
                this, [this](const QString &pendingId, bool clientConfirmed) {
            if (!clientConfirmed) return;
            QPointer<QDialog> dlg = m_masterConfirmDialogs.value(pendingId);
            if (!dlg) return;
            if (auto *lbl = dlg->findChild<QLabel *>(QStringLiteral("confirmStateLabel"))) {
                lbl->setText(QStringLiteral("登记端已确认识别码"));
                UiKit::setTone(lbl, QStringLiteral("ok"));
            }
        });
        connect(m_netServer, &NetServer::slaveConfirmationCanceled,
                this, [this](const QString &pendingId) {
            QPointer<QDialog> dlg = m_masterConfirmDialogs.take(pendingId);
            if (!dlg) return;
            dlg->setProperty("handled", true);
            dlg->close();
            dlg->deleteLater();
        });
        created = true;
    }
    if (!m_netClient) {
        m_netClient = new NetClient(this);
        connect(m_netClient, &NetClient::readyChanged, this, &MainWindow::onClientReadyChanged);
        connect(m_netClient, &NetClient::messageReceived, this, &MainWindow::onSlaveMessage);
        connect(m_netClient, &NetClient::stateChanged, this, [this](const QString &t){
            if (m_connStateLabel) m_connStateLabel->setText(QStringLiteral("● %1").arg(t));
            updateConnectUi();
        });
        connect(m_netClient, &NetClient::confirmationRequired,
                this, &MainWindow::showClientConfirmDialog);
        connect(m_netClient, &NetClient::confirmationCleared,
                this, &MainWindow::closeClientConfirmDialog);
        connect(m_netClient, &NetClient::confirmationRejected,
                this, [this](const QString &reason) {
            closeClientConfirmDialog();
            showTempStatus(reason);
            logOperation(QStringLiteral("连接被管理端拒绝"), reason);
            updateConnectUi();
            updateMasterDiscoveryState();
        });
        created = true;
    }
    if (!m_masterDiscovery) {
        m_masterDiscovery = new MasterDiscoveryClient(this);
        connect(m_masterDiscovery, &MasterDiscoveryClient::mastersChanged,
                this, &MainWindow::refreshDiscoveredMasters);
        created = true;
    }
    return created;
}

void MainWindow::updateMasterDiscoveryState()
{
    if (!m_masterDiscovery) return;
    const bool shouldDiscover = (m_role == 1)
        && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")
        && !(m_netClient && m_netClient->isReady());
    if (shouldDiscover) m_masterDiscovery->start(3000);
    else m_masterDiscovery->stop();
}

void MainWindow::refreshDiscoveredMasters(const QVector<DiscoveredMaster> &masters)
{
    if (!m_masterIpCombo) return;
    const QString currentText = m_masterIpCombo->currentText().trimmed();
    {
        QSignalBlocker blocker(m_masterIpCombo);
        m_masterIpCombo->clear();
        for (const DiscoveredMaster &m : masters) {
            const QString label = QStringLiteral("%1:%2  (%3)%4")
                .arg(m.host)
                .arg(m.port)
                .arg(m.name, m.requireConfirm ? QStringLiteral(" [需确认]") : QString());
            m_masterIpCombo->addItem(label, m.endpoint());
        }
        if (currentText.isEmpty() && !masters.isEmpty())
            m_masterIpCombo->setEditText(masters.first().endpoint());
        else
            m_masterIpCombo->setEditText(currentText);
    }
}

void MainWindow::showMasterConfirmDialog(const QString &pendingId,
                                         const QString &,
                                         const QString &slaveName,
                                         const QString &peer,
                                         const QString &code)
{
    if (auto existing = m_masterConfirmDialogs.take(pendingId)) {
        existing->setProperty("handled", true);
        existing->close();
        existing->deleteLater();
    }
    auto *dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose, false);
    dlg->setWindowTitle(QStringLiteral("确认登记端连接"));
    dlg->setProperty("handled", false);
    auto *layout = new QVBoxLayout(dlg);
    auto *fromLabel = new QLabel(QStringLiteral("来自：%1 (%2)").arg(slaveName, peer), dlg);
    auto *hintLabel = new QLabel(QStringLiteral("请核对登记端屏幕上的识别码是否一致"), dlg);
    UiKit::setTone(hintLabel, QStringLiteral("muted"));
    auto *codeLabel = new QLabel(code, dlg);
    codeLabel->setAlignment(Qt::AlignCenter);
    codeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    codeLabel->setStyleSheet(QStringLiteral(
        "font-family:'Consolas','Courier New',monospace;font-size:28px;font-weight:700;"
        "letter-spacing:4px;color:#007acc;padding:10px 16px;"));
    auto *stateLabel = new QLabel(QStringLiteral("等待双端确认…"), dlg);
    stateLabel->setObjectName(QStringLiteral("confirmStateLabel"));
    stateLabel->setAlignment(Qt::AlignCenter);
    UiKit::setTone(stateLabel, QStringLiteral("muted"));

    auto *allowBtn = new QPushButton(QStringLiteral("确认并允许"), dlg);
    auto *rejectBtn = new QPushButton(QStringLiteral("拒绝"), dlg);
    UiKit::setButtonVariant(allowBtn, QStringLiteral("primary"));
    UiKit::setButtonVariant(rejectBtn, QStringLiteral("danger"));

    layout->addWidget(fromLabel);
    layout->addWidget(hintLabel);
    layout->addWidget(codeLabel);
    layout->addWidget(stateLabel);
    layout->addWidget(UiKit::makeDialogFooter(allowBtn, rejectBtn));
    UiKit::polishDialog(dlg);

    connect(allowBtn, &QPushButton::clicked, dlg, [this, dlg, pendingId, allowBtn, stateLabel] {
        allowBtn->setEnabled(false);
        stateLabel->setText(QStringLiteral("已允许，等待登记端确认…"));
        UiKit::setTone(stateLabel, QStringLiteral("accent"));
        if (m_netServer) m_netServer->approvePendingSlave(pendingId);
    });
    connect(rejectBtn, &QPushButton::clicked, dlg, [this, dlg, pendingId] {
        if (dlg->property("handled").toBool()) return;
        dlg->setProperty("handled", true);
        if (m_netServer) m_netServer->rejectPendingSlave(pendingId);
        m_masterConfirmDialogs.remove(pendingId);
        dlg->close();
        dlg->deleteLater();
    });
    connect(dlg, &QDialog::finished, this, [this, dlg, pendingId](int) {
        if (dlg->property("handled").toBool()) return;
        dlg->setProperty("handled", true);
        if (m_netServer) m_netServer->rejectPendingSlave(pendingId);
        m_masterConfirmDialogs.remove(pendingId);
        dlg->deleteLater();
    });

    m_masterConfirmDialogs.insert(pendingId, dlg);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::showClientConfirmDialog(const QString &code, const QString &masterName)
{
    closeClientConfirmDialog();
    auto *dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose, false);
    dlg->setWindowTitle(QStringLiteral("核对管理端识别码"));
    dlg->setProperty("handled", false);
    auto *layout = new QVBoxLayout(dlg);
    const QString labelName = masterName.isEmpty() ? m_slaveHost : masterName;
    auto *fromLabel = new QLabel(
        QStringLiteral("管理端：%1 (%2:%3)").arg(labelName, m_slaveHost).arg(m_slavePort), dlg);
    auto *hintLabel = new QLabel(QStringLiteral("请核对管理端屏幕上的识别码是否一致"), dlg);
    UiKit::setTone(hintLabel, QStringLiteral("muted"));
    auto *codeLabel = new QLabel(code, dlg);
    codeLabel->setAlignment(Qt::AlignCenter);
    codeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    codeLabel->setStyleSheet(QStringLiteral(
        "font-family:'Consolas','Courier New',monospace;font-size:28px;font-weight:700;"
        "letter-spacing:4px;color:#007acc;padding:10px 16px;"));
    auto *stateLabel = new QLabel(QStringLiteral("确认一致后点击下方按钮"), dlg);
    stateLabel->setAlignment(Qt::AlignCenter);
    UiKit::setTone(stateLabel, QStringLiteral("muted"));

    auto *confirmBtn = new QPushButton(QStringLiteral("确认一致"), dlg);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消连接"), dlg);
    UiKit::setButtonVariant(confirmBtn, QStringLiteral("primary"));

    layout->addWidget(fromLabel);
    layout->addWidget(hintLabel);
    layout->addWidget(codeLabel);
    layout->addWidget(stateLabel);
    layout->addWidget(UiKit::makeDialogFooter(confirmBtn, cancelBtn));
    UiKit::polishDialog(dlg);

    connect(confirmBtn, &QPushButton::clicked, dlg, [this, code, confirmBtn, stateLabel] {
        confirmBtn->setEnabled(false);
        stateLabel->setText(QStringLiteral("已确认，等待管理端允许…"));
        UiKit::setTone(stateLabel, QStringLiteral("accent"));
        if (m_netClient) m_netClient->confirmConnection(code);
    });
    connect(cancelBtn, &QPushButton::clicked, dlg, [this, dlg] {
        if (dlg->property("handled").toBool()) return;
        dlg->setProperty("handled", true);
        if (m_netClient) m_netClient->disconnectFromServer();
        m_clientConfirmDialog.clear();
        dlg->close();
        dlg->deleteLater();
    });
    connect(dlg, &QDialog::finished, this, [this, dlg](int) {
        if (dlg->property("handled").toBool()) return;
        dlg->setProperty("handled", true);
        if (m_netClient) m_netClient->disconnectFromServer();
        m_clientConfirmDialog.clear();
        dlg->deleteLater();
    });

    m_clientConfirmDialog = dlg;
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::closeClientConfirmDialog()
{
    if (!m_clientConfirmDialog) return;
    QPointer<QDialog> dlg = m_clientConfirmDialog;
    m_clientConfirmDialog.clear();
    dlg->setProperty("handled", true);
    dlg->close();
    dlg->deleteLater();
}

QString MainWindow::localIpSummary() const
{
    const QStringList ips = localRegistrationEndpoints(m_masterPort);
    return ips.isEmpty() ? QStringLiteral("(未检测到局域网 IP)") : ips.join(QStringLiteral("  "));
}

void MainWindow::updateListenUi()
{
    updateMobileRegistration();
    if (!m_listenBtn) return;
    bool on = m_netServer && m_netServer->isListening();
    m_listenBtn->setText(on ? QStringLiteral("停止监听") : QStringLiteral("开始监听"));
    if (m_localIpLabel) m_localIpLabel->setText(localIpSummary()); // 联网后自动获取本机 IP
    if (on) {
        UiKit::setTone(m_serverStateLabel, QStringLiteral("ok"));
        m_serverStateLabel->setText(QStringLiteral("● 监听中 :%1").arg(m_masterPort));
    } else {
        UiKit::setTone(m_serverStateLabel, QStringLiteral("muted"));
        m_serverStateLabel->setText(QStringLiteral("● 未监听"));
    }
    updateStatusBarItems();
}

void MainWindow::onListenToggled()
{
    ensureNetworkObjects();
    if (m_netServer->isListening()) {
        m_netServer->stop();
        logOperation(QStringLiteral("停止监听"));
    } else {
        if (!m_netServer->start(m_masterPort)) {
            QMessageBox::warning(this, QStringLiteral("监听失败"),
                                 QStringLiteral("端口 %1 监听失败, 可能被占用。\n请检查 Windows 防火墙或联系管理员。").arg(m_masterPort));
        } else {
            logOperation(QStringLiteral("开始监听"),
                         QStringLiteral("端口=%1 本机IP=%2").arg(m_masterPort).arg(localIpSummary()));
        }
    }
    updateListenUi();
    refreshSlaveList();
    saveSettings();
}

QString MainWindow::slaveDisplayName(const QString &slaveId, const QString &deviceName) const
{
    const QString alias = m_slaveAliases.value(slaveId).trimmed();
    if (!alias.isEmpty()) return alias;
    if (!deviceName.trimmed().isEmpty()) return deviceName.trimmed();
    if (m_netServer) {
        const QString name = m_netServer->slaveName(slaveId).trimmed();
        if (!name.isEmpty()) return name;
    }
    return slaveId.left(8);
}

void MainWindow::refreshSlaveList()
{
    if (!m_connectedSlavesBtn) return;
    const auto slaves = m_netServer ? m_netServer->connectedSlaves()
                                    : QVector<NetServer::ConnectedSlave>{};
    m_connectedSlavesBtn->setText(QStringLiteral("已连接 %1 台").arg(slaves.size()));
    if (slaves.isEmpty()) {
        m_connectedSlavesBtn->setToolTip(QStringLiteral("暂无已连接的登记端\n点击打开连接管理面板"));
    } else {
        QStringList lines;
        lines << QStringLiteral("已连接登记端（%1 台，点击管理）：").arg(slaves.size());
        for (const auto &s : slaves) {
            const QString alias = m_slaveAliases.value(s.slaveId).trimmed();
            const QString label = alias.isEmpty()
                ? s.slaveName
                : QStringLiteral("%1（%2）").arg(alias, s.slaveName);
            lines << QStringLiteral("• %1  %2  %3").arg(label, s.peer, s.connectedAt);
        }
        m_connectedSlavesBtn->setToolTip(lines.join(QLatin1Char('\n')));
    }
    refreshConnectedSlavesDialog();
}

void MainWindow::openConnectedSlavesDialog()
{
    if (m_connectedSlavesDialog) {
        refreshConnectedSlavesDialog();
        m_connectedSlavesDialog->show();
        m_connectedSlavesDialog->raise();
        m_connectedSlavesDialog->activateWindow();
        return;
    }
    auto *dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    dlg->setWindowTitle(QStringLiteral("已连接登记端管理"));
    dlg->resize(680, 360);
    auto *root = new QVBoxLayout(dlg);
    auto *hint = new QLabel(QStringLiteral("可为已连接的登记端设置备注昵称（持久化保存），或一键踢出断开连接。"), dlg);
    UiKit::setTone(hint, QStringLiteral("muted"));
    root->addWidget(hint);

    m_connectedSlavesTable = new QTableWidget(0, 5, dlg);
    m_connectedSlavesTable->setHorizontalHeaderLabels({
        QStringLiteral("备注昵称"), QStringLiteral("设备名"),
        QStringLiteral("IP 地址"), QStringLiteral("接入时间"), QStringLiteral("操作")
    });
    m_connectedSlavesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_connectedSlavesTable->setSelectionMode(QAbstractItemView::SingleSelection);
    const QVector<UiKit::ColumnSpec> specs = {
        {0, 110, 14},
        {1, 110, 14},
        {2, 115, 13},
        {3, 135, 16},
        {4, 140, 0, 140},
    };
    UiKit::configureTable(m_connectedSlavesTable, specs, false);
    m_connectedSlavesTable->verticalHeader()->setDefaultSectionSize(38);
    root->addWidget(m_connectedSlavesTable, 1);

    m_connectedSlavesEmptyLabel = new QLabel(QStringLiteral("当前没有已连接的登记端"), dlg);
    m_connectedSlavesEmptyLabel->setAlignment(Qt::AlignCenter);
    UiKit::setTone(m_connectedSlavesEmptyLabel, QStringLiteral("muted"));
    root->addWidget(m_connectedSlavesEmptyLabel);

    auto *closeBtn = new QPushButton(QStringLiteral("关闭"), dlg);
    connect(closeBtn, &QPushButton::clicked, dlg, &QDialog::close);
    root->addWidget(UiKit::makeDialogFooter(nullptr, closeBtn));
    UiKit::polishDialog(dlg);

    connect(dlg, &QObject::destroyed, this, [this] {
        m_connectedSlavesDialog.clear();
        m_connectedSlavesTable = nullptr;
        m_connectedSlavesEmptyLabel = nullptr;
    });

    m_connectedSlavesDialog = dlg;
    refreshConnectedSlavesDialog();
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::refreshConnectedSlavesDialog()
{
    if (!m_connectedSlavesDialog || !m_connectedSlavesTable) return;
    const auto slaves = m_netServer ? m_netServer->connectedSlaves()
                                    : QVector<NetServer::ConnectedSlave>{};
    const bool empty = slaves.isEmpty();
    m_connectedSlavesTable->setVisible(!empty);
    if (m_connectedSlavesEmptyLabel) m_connectedSlavesEmptyLabel->setVisible(empty);
    m_connectedSlavesTable->setRowCount(slaves.size());

    for (int row = 0; row < slaves.size(); ++row) {
        const auto &s = slaves[row];
        const QString alias = m_slaveAliases.value(s.slaveId).trimmed();
        auto *aliasItem = new QTableWidgetItem(alias.isEmpty() ? QStringLiteral("—") : alias);
        aliasItem->setData(Qt::UserRole, s.slaveId);
        if (alias.isEmpty()) aliasItem->setForeground(palette().color(QPalette::PlaceholderText));
        m_connectedSlavesTable->setItem(row, 0, aliasItem);
        m_connectedSlavesTable->setItem(row, 1, new QTableWidgetItem(s.slaveName));
        m_connectedSlavesTable->setItem(row, 2, new QTableWidgetItem(s.peer));
        m_connectedSlavesTable->setItem(row, 3, new QTableWidgetItem(s.connectedAt));

        auto *actionWrap = new QWidget(m_connectedSlavesTable);
        auto *actionLayout = new QHBoxLayout(actionWrap);
        actionLayout->setContentsMargins(6, 2, 6, 2);
        actionLayout->setSpacing(6);
        auto *renameBtn = new QPushButton(QStringLiteral("改备注"), actionWrap);
        renameBtn->setFixedHeight(26);
        renameBtn->setStyleSheet(QStringLiteral("min-height:24px;padding:2px 8px;"));
        auto *kickBtn = new QPushButton(QStringLiteral("踢出"), actionWrap);
        kickBtn->setFixedHeight(26);
        kickBtn->setStyleSheet(QStringLiteral("min-height:24px;padding:2px 8px;"));
        UiKit::setButtonVariant(kickBtn, QStringLiteral("danger"));
        actionLayout->addWidget(renameBtn);
        actionLayout->addWidget(kickBtn);

        const QString slaveId = s.slaveId;
        const QString deviceName = s.slaveName;
        connect(renameBtn, &QPushButton::clicked, actionWrap, [this, slaveId, deviceName] {
            QString nextAlias = m_slaveAliases.value(slaveId);
            if (!UiKit::promptText(m_connectedSlavesDialog ? static_cast<QWidget *>(m_connectedSlavesDialog.data()) : this,
                                   QStringLiteral("修改登记端备注昵称"),
                                   QStringLiteral("设备：%1\n留空将恢复显示设备原名：").arg(deviceName),
                                   &nextAlias,
                                   QStringLiteral("例如：一楼登记台 / 教务处"))) {
                return;
            }
            nextAlias = nextAlias.trimmed();
            if (nextAlias.isEmpty()) m_slaveAliases.remove(slaveId);
            else m_slaveAliases.insert(slaveId, nextAlias);
            saveSettings();
            logOperation(QStringLiteral("修改登记端备注"),
                         QStringLiteral("%1 → %2").arg(deviceName, nextAlias.isEmpty() ? deviceName : nextAlias));
            refreshSlaveList();
        });
        connect(kickBtn, &QPushButton::clicked, actionWrap, [this, slaveId, deviceName] {
            const QString displayName = slaveDisplayName(slaveId, deviceName);
            if (m_netServer && m_netServer->kickSlave(slaveId)) {
                logOperation(QStringLiteral("踢出登记端"),
                             QStringLiteral("%1 (%2)").arg(displayName, slaveId.left(8)));
                showTempStatus(QStringLiteral("已踢出登记端「%1」").arg(displayName));
            }
        });
        m_connectedSlavesTable->setCellWidget(row, 4, actionWrap);
    }
}

void MainWindow::onSlaveConnected(const QString &id, const QString &name, const QString &peer)
{
    refreshSlaveList();
    if (m_netServer) m_netServer->pushToSlave(id, paymentConfigMessage());
    const QString display = slaveDisplayName(id, name);
    logOperation(QStringLiteral("登记端接入"),
                  QStringLiteral("%1 (%2) @ %3").arg(display, id.left(8), peer));
    showTempStatus(QStringLiteral("登记端「%1」已接入").arg(display));
}

void MainWindow::onSlaveDisconnected(const QString &id)
{
    refreshSlaveList();
    logOperation(QStringLiteral("登记端断开"),
                 QStringLiteral("%1 (%2)").arg(slaveDisplayName(id), id.left(8)));
}

// ========== 主机: 打印任务页 ==========

QTableWidget *MainWindow::activeTaskListTable() const
{
    if (!m_taskListsTabs) return m_taskTable;
    switch (m_taskListsTabs->currentIndex()) {
    case 3: return m_pickupTable;
    case 4: return m_completedTable;
    case 0: return m_taskTable;
    default: return nullptr;
    }
}

// 打印任务页右侧胸卡预览: 当前选中任务 → 用胸卡制作同一版面(m_maker)生成预览
void MainWindow::updateTaskPreview()
{
    if (!m_taskPreviewLabel) return;
    QTableWidget *tbl = activeTaskListTable();
    const int r = tbl ? tbl->currentRow() : -1;
    if (r < 0) {
        m_taskPreviewLabel->setText(QStringLiteral("选中左侧任务行查看胸卡预览"));
        m_taskPreviewLabel->setPixmap(QPixmap());
        return;
    }
    auto *nameItem = tbl->item(r, 1);
    if (!nameItem) return;
    const TaskProto::PrintTask task = m_db.printTask(nameItem->data(Qt::UserRole).toString());
    Student s = task.studentId > 0 ? m_db.get(task.studentId) : Student{};
    if (s.id <= 0) {
        s.name = task.name;
        s.className = task.className;
        s.department = task.department;
        s.gender = task.gender;
        s.boarding = task.boarding;
    }
    // 右侧版面预览与胸卡制作页一致，包含已关联的人员照片。
    // 真正打印时仍在 onPrintSelectedTasks() 中明确关闭照片渲染。
    QImage img = m_maker.makeBadge(
        s, m_photoDirEdit ? m_photoDirEdit->text().trimmed() : QString(), true, true);
    if (img.isNull()) {
        m_taskPreviewLabel->setText(QStringLiteral("无法生成预览"));
        return;
    }
    showScaledBadgePreview(m_taskPreviewLabel, img, 280, 500);
}

void MainWindow::refreshPrintTasks()
{
    if (!m_taskTable) return;
    auto captureState = [](QTableWidget *tbl, QSet<QString> *checked, QString *active) {
        if (!tbl) return;
        for (int row = 0; row < tbl->rowCount(); ++row) {
            const auto *item = tbl->item(row, 0);
            if (item && item->checkState() == Qt::Checked)
                checked->insert(item->data(Qt::UserRole).toString());
        }
        if (tbl->currentRow() >= 0) {
            const auto *item = tbl->item(tbl->currentRow(), 1);
            if (item) *active = item->data(Qt::UserRole).toString();
        }
    };
    auto restoreActive = [](QTableWidget *tbl, const QString &activeKey, int count) {
        if (!tbl) return;
        int activeRow = -1;
        if (!activeKey.isEmpty()) {
            for (int row = 0; row < tbl->rowCount(); ++row) {
                const auto *item = tbl->item(row, 1);
                if (item && item->data(Qt::UserRole).toString() == activeKey) {
                    activeRow = row;
                    break;
                }
            }
        }
        if (activeRow >= 0) tbl->setCurrentCell(activeRow, 0);
        else if (count > 0) tbl->setCurrentCell(0, 0);
    };

    QSet<QString> checkedTaskKeys, checkedPickupKeys, checkedCompletedKeys;
    QString activeTaskKey, activePickupKey, activeCompletedKey;
    captureState(m_taskTable, &checkedTaskKeys, &activeTaskKey);
    captureState(m_pickupTable, &checkedPickupKeys, &activePickupKey);
    captureState(m_completedTable, &checkedCompletedKeys, &activeCompletedKey);

    QString boarding;
    if (m_btnBoardingDay->isChecked()) boarding = QStringLiteral("走读");
    else if (m_btnBoardingBoard->isChecked()) boarding = QStringLiteral("住宿");
    const QString status = m_taskStatusCombo->currentData().toString();
    const QString reason = m_taskReasonCombo ? m_taskReasonCombo->currentData().toString()
                                              : QString();
    const QString kw = m_taskSearchEdit->text().trimmed();

    const QVector<TaskProto::PrintTask> allTasks = m_db.printTasks();
    refreshPendingPayments();
    bool hasPendingTask = false;
    bool hasPendingPayment = false;
    for (const TaskProto::PrintTask &task : allTasks) {
        if (task.status == QStringLiteral("待付款"))
            hasPendingPayment = true;
        if (task.status != QStringLiteral("已完成")
            && task.status != QStringLiteral("已覆盖")
            && task.status != QStringLiteral("审核驳回"))
            hasPendingTask = true;
    }
    if (m_tabs && m_tabIndexTask >= 0)
        UiKit::setTabAlert(m_tabs->tabBar(), m_tabIndexTask, hasPendingTask, QStringLiteral("有待处理任务"));
    if (m_taskListsTabs)
        UiKit::setTabAlert(m_taskListsTabs->tabBar(), 1, hasPendingPayment, QString());

    QVector<TaskProto::PrintTask> tasks;
    QVector<TaskProto::PrintTask> pickupTasks;
    QVector<TaskProto::PrintTask> completedTasks;
    for (const TaskProto::PrintTask &task : allTasks) {
        if (task.status == QStringLiteral("待审核")
            || task.status == QStringLiteral("待付款")
            || task.status == QStringLiteral("已覆盖")) continue;
        if (!reason.isEmpty() && task.reason != reason) continue;
        const Student linked = task.studentId > 0 ? m_db.get(task.studentId) : Student{};
        const QString liveName = linked.id > 0 ? linked.name : task.name;
        const QString liveClass = linked.id > 0 ? linked.className : task.className;
        const QString liveDepartment = linked.id > 0 ? linked.department : task.department;
        const QString liveBoarding = linked.id > 0 ? linked.boarding : task.boarding;
        if (!boarding.isEmpty() && liveBoarding != boarding) continue;
        if (!kw.isEmpty() && !liveName.contains(kw, Qt::CaseInsensitive)
            && !liveClass.contains(kw, Qt::CaseInsensitive)
            && !liveDepartment.contains(kw, Qt::CaseInsensitive)
            && !task.source.contains(kw, Qt::CaseInsensitive)) continue;
        if (task.status == QStringLiteral("已完成")) {
            if (task.pickedUp) completedTasks.append(task);
            else pickupTasks.append(task);
        } else {
            if (!status.isEmpty() && task.status != status) continue;
            tasks.append(task);
        }
    }

    const bool sortingWasEnabled = m_taskTable->isSortingEnabled();
    const int sortSection = m_taskTable->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder sortOrder = m_taskTable->horizontalHeader()->sortIndicatorOrder();
    m_taskTable->blockSignals(true);
    m_taskTable->setSortingEnabled(false);
    m_taskTable->setRowCount(tasks.size());
    for (int i = 0; i < tasks.size(); ++i) {
        const auto &t = tasks[i];
        const Student linked = t.studentId > 0 ? m_db.get(t.studentId) : Student{};
        TaskTableUtils::fillRow(m_taskTable, i, t, TaskTableUtils::View::Management,
                                checkedTaskKeys.contains(t.taskKey), linked);
    }
    if (sortingWasEnabled) {
        m_taskTable->setSortingEnabled(true);
        if (sortSection >= 0) m_taskTable->sortItems(sortSection, sortOrder);
    }
    m_taskTable->blockSignals(false);
    restoreActive(m_taskTable, activeTaskKey, tasks.size());

    auto fillArchiveTable = [this, &restoreActive](QTableWidget *tbl,
                                   const QVector<TaskProto::PrintTask> &rows,
                                   const QSet<QString> &checkedKeys,
                                   const QString &activeKey,
                                   bool completedMode) {
        if (!tbl) return;
        const bool wasSorting = tbl->isSortingEnabled();
        const int sCol = tbl->horizontalHeader()->sortIndicatorSection();
        const Qt::SortOrder sOrd = tbl->horizontalHeader()->sortIndicatorOrder();
        tbl->blockSignals(true);
        tbl->setSortingEnabled(false);
        tbl->setRowCount(rows.size());
        const QColor rowColor = completedMode
            ? QColor(42, 170, 96, 64)
            : QColor(0, 122, 204, 48);
        for (int i = 0; i < rows.size(); ++i) {
            const auto &t = rows[i];
            const Student linked = t.studentId > 0 ? m_db.get(t.studentId) : Student{};
            const bool useLinked = linked.id > 0;
            const QString name = useLinked ? linked.name : t.name;
            const QString className = useLinked ? linked.className : t.className;
            const QString department = useLinked ? linked.department : t.department;
            const QString boardingText = useLinked ? linked.boarding : t.boarding;
            const QString acc = TaskTableUtils::accessoriesText(t.accessories);
            auto *cb = new QTableWidgetItem;
            cb->setCheckState(checkedKeys.contains(t.taskKey) ? Qt::Checked : Qt::Unchecked);
            cb->setFlags(cb->flags() | Qt::ItemIsUserCheckable);
            cb->setData(Qt::UserRole, t.taskKey);
            tbl->setItem(i, 0, cb);
            const QStringList cols = completedMode
                ? QStringList{name, className, department, boardingText, acc,
                              t.reason, t.remark, t.source, t.finishedAt, t.pickedUpAt,
                              QStringLiteral("已取走")}
                : QStringList{name, className, department, boardingText, acc,
                              t.reason, t.remark, t.source, t.finishedAt,
                              QStringLiteral("待取走")};
            for (int c = 0; c < cols.size(); ++c) {
                auto *item = new QTableWidgetItem(cols[c]);
                if (c == 0) item->setData(Qt::UserRole, t.taskKey);
                tbl->setItem(i, c + 1, item);
            }
            for (int c = 0; c < tbl->columnCount(); ++c) {
                if (auto *item = tbl->item(i, c))
                    item->setBackground(rowColor);
            }
        }
        if (wasSorting) {
            tbl->setSortingEnabled(true);
            if (sCol >= 0) tbl->sortItems(sCol, sOrd);
        }
        tbl->blockSignals(false);
        restoreActive(tbl, activeKey, rows.size());
    };

    fillArchiveTable(m_pickupTable, pickupTasks, checkedPickupKeys, activePickupKey, false);
    fillArchiveTable(m_completedTable, completedTasks, checkedCompletedKeys, activeCompletedKey, true);

    if (m_tabs->currentIndex() == m_tabIndexTask)
        updateTabStatus();
    updateTaskPreview(); // 刷新表格后同步右侧预览
    refreshChangeRequests();
    updateTaskTabToolTips();
}

void MainWindow::refreshChangeRequests()
{
    if (!m_changeRequestTable) return;
    const auto allRequests = m_db.printTasks(QStringLiteral("待审核"));
    const QString reason = m_taskReasonCombo ? m_taskReasonCombo->currentData().toString()
                                              : QString();
    QVector<TaskProto::PrintTask> requests;
    for (const TaskProto::PrintTask &task : allRequests) {
        if (reason.isEmpty() || task.reason == reason) requests.append(task);
    }
    m_changeRequestTable->setRowCount(requests.size());
    for (int row = 0; row < requests.size(); ++row) {
        const TaskProto::PrintTask &task = requests.at(row);
        const Student current = task.studentId > 0 ? m_db.get(task.studentId) : Student{};
        QStringList currentValues;
        QStringList requestedValues;
        if (!task.className.isEmpty() && current.className != task.className) {
            currentValues << QStringLiteral("班级：%1").arg(current.className);
            requestedValues << QStringLiteral("班级：%1").arg(task.className);
        }
        if (!task.department.isEmpty() && current.department != task.department) {
            currentValues << QStringLiteral("专业部：%1").arg(current.department);
            requestedValues << QStringLiteral("专业部：%1").arg(task.department);
        }
        if (!task.boarding.isEmpty() && current.boarding != task.boarding) {
            currentValues << QStringLiteral("走读/住宿：%1").arg(current.boarding);
            requestedValues << QStringLiteral("走读/住宿：%1").arg(task.boarding);
        }
        if (currentValues.isEmpty()) {
            currentValues << QStringLiteral("无实质变更");
            requestedValues << QStringLiteral("无实质变更");
        }
        auto *name = new QTableWidgetItem(current.id > 0 ? current.name : task.name);
        name->setData(Qt::UserRole, task.taskKey);
        m_changeRequestTable->setItem(row, 0, name);
        m_changeRequestTable->setItem(row, 1, new QTableWidgetItem(task.reason));
        auto *currentItem = new QTableWidgetItem(currentValues.join(QStringLiteral("；")));
        auto *requestedItem = new QTableWidgetItem(requestedValues.join(QStringLiteral("；")));
        currentItem->setToolTip(currentValues.join(QLatin1Char('\n')));
        requestedItem->setToolTip(requestedValues.join(QLatin1Char('\n')));
        m_changeRequestTable->setItem(row, 2, currentItem);
        m_changeRequestTable->setItem(row, 3, requestedItem);
        m_changeRequestTable->setItem(row, 4, new QTableWidgetItem(
            current.id > 0 ? current.department : task.department));
        m_changeRequestTable->setItem(row, 5, new QTableWidgetItem(
            current.id > 0 ? current.className : task.className));
        m_changeRequestTable->setItem(row, 6, new QTableWidgetItem(task.source));
        m_changeRequestTable->setItem(row, 7, new QTableWidgetItem(task.submittedAt));
        auto *proof = new QTableWidgetItem(task.proofPath.isEmpty()
                                               ? QString() : QFileInfo(task.proofPath).fileName());
        proof->setData(Qt::UserRole, task.proofPath);
        proof->setToolTip(QStringLiteral("悬停预览；双击在资源管理器中定位证明图片"));
        m_changeRequestTable->setItem(row, 8, proof);
    }
    const bool hasSelection = !requests.isEmpty();
    m_approveChangeBtn->setEnabled(hasSelection);
    m_rejectChangeBtn->setEnabled(hasSelection);
    if (hasSelection) m_changeRequestTable->setCurrentCell(0, 0);
    // 气泡表示所有待审核项，不随当前原因筛选变小。
    updatePendingChangeIndicators(allRequests.size());
}

void MainWindow::updateTaskTabToolTips()
{
    if (!m_taskListsTabs) return;
    QTabBar *bar = m_taskListsTabs->tabBar();
    if (!bar) return;
    const int makeCount = m_taskTable ? m_taskTable->rowCount() : 0;
    const int payCount = m_pendingPaymentTable ? m_pendingPaymentTable->rowCount() : 0;
    const int changeShown = m_changeRequestTable ? m_changeRequestTable->rowCount() : 0;
    const int changeTotal = qMax(changeShown, m_lastPendingChangeCount);
    const int pickupCount = m_pickupTable ? m_pickupTable->rowCount() : 0;
    const int doneCount = m_completedTable ? m_completedTable->rowCount() : 0;

    bar->setTabToolTip(0, QStringLiteral("待制作：%1 条").arg(makeCount));
    bar->setTabToolTip(1, QStringLiteral("待付款：%1 条").arg(payCount));
    bar->setTabToolTip(2, changeTotal > changeShown
        ? QStringLiteral("待审核：%1 条（共 %2 条）").arg(changeShown).arg(changeTotal)
        : QStringLiteral("待审核：%1 条").arg(changeShown));
    bar->setTabToolTip(3, QStringLiteral("待取走：%1 条").arg(pickupCount));
    bar->setTabToolTip(4, QStringLiteral("已完成：%1 条").arg(doneCount));
}

void MainWindow::updatePendingChangeIndicators(int count)
{
    count = qMax(0, count);
    if (m_taskListsTabs) {
        UiKit::setTabAlert(m_taskListsTabs->tabBar(), 2, count > 0, QString());
    }

    if (m_baseApplicationIcon.isNull()) {
        m_baseApplicationIcon = windowIcon();
        if (m_baseApplicationIcon.isNull())
            m_baseApplicationIcon = style()->standardIcon(QStyle::SP_ComputerIcon);
    }
    QIcon displayedIcon = m_baseApplicationIcon;
    if (count > 0) {
        QPixmap pixmap(64, 64);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        m_baseApplicationIcon.paint(&painter, QRect(2, 2, 56, 56));
        painter.setPen(QPen(Qt::white, 2));
        painter.setBrush(QColor(QStringLiteral("#e5484d")));
        painter.drawEllipse(QRectF(36, 1, 27, 27));
        QFont font = painter.font();
        font.setBold(true);
        font.setPixelSize(count > 99 ? 10 : 13);
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.drawText(QRectF(36, 1, 27, 27), Qt::AlignCenter,
                         count > 99 ? QStringLiteral("99+") : QString::number(count));
        painter.end();
        displayedIcon = QIcon(pixmap);
    }
    setWindowIcon(displayedIcon);
    QApplication::setWindowIcon(displayedIcon);
    if (m_trayIcon) m_trayIcon->setIcon(displayedIcon);

    if (count < m_lastNotifiedPendingChangeCount)
        m_lastNotifiedPendingChangeCount = count;
    m_lastPendingChangeCount = count;
    if (m_role == 0 && count > m_lastNotifiedPendingChangeCount
        && m_trayIcon && m_trayIcon->isVisible()
        && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")) {
        const int added = count - m_lastNotifiedPendingChangeCount;
        m_trayIcon->showMessage(
            QStringLiteral("有新的人员变更待审核"),
            QStringLiteral("新增 %1 条，当前共 %2 条待审核。")
                .arg(added).arg(count),
            QSystemTrayIcon::Information, 6000);
        QApplication::alert(this, 5000);
        m_lastNotifiedPendingChangeCount = count;
    }
    updateTaskTabToolTips();
}

void MainWindow::onApproveChangeRequest()
{
    const int row = m_changeRequestTable ? m_changeRequestTable->currentRow() : -1;
    const auto *item = row >= 0 ? m_changeRequestTable->item(row, 0) : nullptr;
    if (!item) return;
    TaskProto::PrintTask task = m_db.printTask(item->data(Qt::UserRole).toString());
    const TaskProto::PrintTask originalTask = task;
    Student student = task.studentId > 0 ? m_db.get(task.studentId) : Student{};
    if (task.taskKey.isEmpty() || student.id <= 0) {
        QMessageBox::warning(this, QStringLiteral("无法审核"),
                             QStringLiteral("该申请未关联到有效人员档案。"));
        return;
    }
    QStringList changes;
    if (!task.className.isEmpty() && student.className != task.className)
        changes << QStringLiteral("班级：%1 → %2").arg(student.className, task.className);
    if (!task.department.isEmpty() && student.department != task.department)
        changes << QStringLiteral("专业部：%1 → %2").arg(student.department, task.department);
    if (!task.boarding.isEmpty() && student.boarding != task.boarding)
        changes << QStringLiteral("走读/住宿：%1 → %2").arg(student.boarding, task.boarding);
    const QString changeText = changes.isEmpty()
        ? QStringLiteral("无实质信息变更") : changes.join(QLatin1Char('\n'));
    if (QMessageBox::question(this, QStringLiteral("批准人员信息变更"),
                              QStringLiteral("确认批准“%1”的申请？\n\n%2")
                                  .arg(student.name, changeText)) != QMessageBox::Yes) return;

    if (!task.className.isEmpty() && student.className != task.className)
        student.className = task.className;
    if (!task.department.isEmpty() && student.department != task.department)
        student.department = task.department;
    if (!task.boarding.isEmpty() && student.boarding != task.boarding)
        student.boarding = task.boarding;
    if (!m_db.updateOne(student)) {
        QMessageBox::warning(this, QStringLiteral("审核失败"), m_db.lastError());
        return;
    }
    task.name = student.name;
    task.className = student.className;
    task.department = student.department;
    task.gender = student.gender;
    task.boarding = student.boarding;
    m_db.upsertPrintTask(task);
    m_db.updatePrintTaskStatus(task.taskKey, QStringLiteral("待打印"));
    const TaskProto::PrintTask approvedTask = m_db.printTask(task.taskKey);
    if (!approvedTask.taskKey.isEmpty())
        recordTaskUndo(QStringLiteral("批准人员信息变更"),
                       {originalTask}, {approvedTask}, true);
    if (!task.slaveId.isEmpty() && m_netServer)
        m_netServer->pushToSlave(task.slaveId,
                                 TaskProto::makeTaskStatus(task.taskKey, QStringLiteral("待打印"), QString()));
    logOperation(QStringLiteral("批准人员信息变更"),
                 QStringLiteral("%1 · %2").arg(student.name, changeText));
    onRefresh();
    refreshBadgeList();
    refreshPrintTasks();
}

void MainWindow::onRejectChangeRequest()
{
    const int row = m_changeRequestTable ? m_changeRequestTable->currentRow() : -1;
    const auto *item = row >= 0 ? m_changeRequestTable->item(row, 0) : nullptr;
    if (!item) return;
    const TaskProto::PrintTask task = m_db.printTask(item->data(Qt::UserRole).toString());
    if (task.taskKey.isEmpty()) return;
    if (QMessageBox::question(this, QStringLiteral("驳回人员信息变更"),
                              QStringLiteral("确认驳回“%1”的变更申请？").arg(task.name))
        != QMessageBox::Yes) return;
    m_db.updatePrintTaskStatus(task.taskKey, QStringLiteral("审核驳回"));
    const TaskProto::PrintTask rejected = m_db.printTask(task.taskKey);
    if (!rejected.taskKey.isEmpty())
        recordTaskUndo(QStringLiteral("驳回人员变更申请"), {task}, {rejected});
    if (!task.slaveId.isEmpty() && m_netServer)
        m_netServer->pushToSlave(task.slaveId,
                                 TaskProto::makeTaskStatus(task.taskKey, QStringLiteral("审核驳回"), QString()));
    logOperation(QStringLiteral("驳回人员信息变更"), task.name);
    refreshPrintTasks();
}

void MainWindow::onPrintTaskFilterChanged()
{
    refreshPrintTasks();
}

QVector<TaskProto::PrintTask> MainWindow::checkedPrintTasks(bool onlyPending) const
{
    QVector<TaskProto::PrintTask> out;
    if (!m_taskTable) return out;
    for (int r = 0; r < m_taskTable->rowCount(); ++r) {
        auto *it = m_taskTable->item(r, 0);
        if (!it || it->checkState() != Qt::Checked) continue;
        TaskProto::PrintTask t = m_db.printTask(it->data(Qt::UserRole).toString());
        if (t.taskKey.isEmpty()) continue;
        if (onlyPending && t.status != QStringLiteral("待打印")) continue;
        if (t.studentId > 0) {
            const Student linked = m_db.get(t.studentId);
            if (linked.id > 0) {
                t.name = linked.name;
                t.className = linked.className;
                t.department = linked.department;
                t.gender = linked.gender;
                t.boarding = linked.boarding;
            }
        }
        out.append(t);
    }
    return out;
}

void MainWindow::onPrintSelectedTasks()
{
    auto tasks = checkedPrintTasks(true);
    if (tasks.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先勾选要打印的任务 (可按走读/住宿筛选后批量勾选)"));
        return;
    }

    // 任务 → 学生；照片只用于胸卡制作的版面预览，不进入打印预览或实际打印。
    QVector<QImage> images;
    QStringList names;
    QVector<TaskProto::PrintTask> printable;
    QVector<Student> printableStudents;
    for (const auto &t : tasks) {
        Student s;
        if (t.studentId > 0) {
            const Student stored = m_db.get(t.studentId);
            if (stored.id > 0) s = stored;
        }
        if (s.id <= 0) {
            s.name = t.name;
            s.className = t.className;
            s.department = t.department;
            s.gender = t.gender;
            s.boarding = t.boarding;
        }
        s.photoPath.clear();
        QImage img = m_maker.makeBadge(s, QString(), false, false);
        if (!img.isNull()) {
            images.append(img);
            names.append(s.name);
            printable.append(t);
            printableStudents.append(s);
        }
    }
    if (images.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("无法生成胸卡图片"));
        return;
    }

    // A4 打印预览 (位置/打印机/份数)
    PrintPreviewDialog dlg(images, names, m_maker.layout().cardSizeMm, this);
    connect(&dlg, &PrintPreviewDialog::settingsSaveFinished, this, &MainWindow::showPrintSettingsSaveResult);
    if (dlg.exec() != QDialog::Accepted) return;

    QString err;
    if (!sendBadgesToPrinter(images, dlg.printerName(), dlg.copies(),
                             dlg.offsetXMm(), dlg.offsetYMm(), dlg.cardSizeMm(), &err)) {
        // 打印失败: 任务保持"待打印", 人工处理后重打
        QMessageBox::warning(this, QStringLiteral("打印失败"), err);
        logOperation(QStringLiteral("打印任务失败"),
                     QStringLiteral("%1 张 打印机=%2 份数=%3 错误=%4 人员明细=%5 任务明细=%6")
                         .arg(images.size()).arg(printLogValue(dlg.printerName())).arg(dlg.copies())
                         .arg(printLogValue(err), studentPrintDetails(printableStudents),
                              taskPrintDetails(printable)));
        return;
    }

    // 打印确认弹窗: 人工核对后确认结果
    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("打印确认"));
    box.setIcon(QMessageBox::Question);
    box.setText(QStringLiteral("已发送 %1 张胸卡到打印机 \"%2\"。\n\n请检查打印结果后确认:")
                    .arg(images.size()).arg(dlg.printerName()));
    QPushButton *okBtn = box.addButton(QStringLiteral("打印成功"), QMessageBox::YesRole);
    UiKit::setButtonVariant(okBtn, QStringLiteral("primary"));
    QPushButton *errBtn = box.addButton(QStringLiteral("打印出错"), QMessageBox::NoRole);
    box.exec();

    if (box.clickedButton() == okBtn) {
        markTasksFinished(printable, true); // 同步从机 → 已完成
        logOperation(QStringLiteral("打印任务完成"),
                     QStringLiteral("%1 张 (打印机:%2 份数:%3) 人员明细=%4 任务明细=%5")
                         .arg(printable.size()).arg(dlg.printerName()).arg(dlg.copies())
                         .arg(studentPrintDetails(printableStudents), taskPrintDetails(printable)));
        showTempStatus(QStringLiteral("%1 个任务已制作完成，已移至「待取走」并同步登记端").arg(printable.size()));
    } else {
        logOperation(QStringLiteral("打印出错-保持待打印"),
                     QStringLiteral("%1 个任务可重新打印 人员明细=%2 任务明细=%3")
                         .arg(printable.size()).arg(studentPrintDetails(printableStudents),
                                                    taskPrintDetails(printable)));
        showTempStatus(QStringLiteral("任务保持\"待打印\", 放好纸张后可重新打印"));
        refreshPrintTasks();
    }
}

void MainWindow::onMarkTasksFinished()
{
    auto tasks = checkedPrintTasks(true);
    if (tasks.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先勾选任务"));
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认"),
                              QStringLiteral("将 %1 个任务标记为制作完成，移入“待取走”并同步登记端？").arg(tasks.size()))
        != QMessageBox::Yes)
        return;
    markTasksFinished(tasks, true);
    logOperation(QStringLiteral("手动标记制作完成"), QStringLiteral("%1 个任务").arg(tasks.size()));
}

QVector<TaskProto::PrintTask> MainWindow::selectedOrCheckedTasks(QTableWidget *table) const
{
    QVector<TaskProto::PrintTask> out;
    if (!table) return out;
    for (int r = 0; r < table->rowCount(); ++r) {
        auto *it = table->item(r, 0);
        if (!it || it->checkState() != Qt::Checked) continue;
        TaskProto::PrintTask t = m_db.printTask(it->data(Qt::UserRole).toString());
        if (!t.taskKey.isEmpty()) out.append(t);
    }
    if (out.isEmpty() && table->selectionModel()) {
        for (const QModelIndex &idx : table->selectionModel()->selectedRows()) {
            auto *it = table->item(idx.row(), 0);
            if (!it) continue;
            TaskProto::PrintTask t = m_db.printTask(it->data(Qt::UserRole).toString());
            if (!t.taskKey.isEmpty()) out.append(t);
        }
    }
    return out;
}

void MainWindow::onMarkTasksPickedUp()
{
    const auto tasks = selectedOrCheckedTasks(m_pickupTable);
    if (tasks.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先勾选或选中待取走的胸卡任务"));
        return;
    }
    setTasksPickedUp(tasks, true, true);
}

void MainWindow::onUnmarkTasksPickedUp()
{
    const auto tasks = selectedOrCheckedTasks(m_completedTable);
    if (tasks.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先勾选或选中要退回待取走的任务"));
        return;
    }
    setTasksPickedUp(tasks, false, true);
}

void MainWindow::onRevertTasksToPending()
{
    const auto tasks = selectedOrCheckedTasks(m_pickupTable);
    if (tasks.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先勾选或选中要退回待制作的任务"));
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("退回待制作"),
                              QStringLiteral("确认将 %1 个胸卡任务退回“待制作”？").arg(tasks.size()))
        != QMessageBox::Yes)
        return;
    revertTasksToPending(tasks, true);
}

void MainWindow::setTasksPickedUp(const QVector<TaskProto::PrintTask> &tasks,
                                  bool pickedUp, bool pushSlave)
{
    if (tasks.isEmpty()) return;
    const QString now = pickedUp ? TaskProto::nowString() : QString();
    QVector<TaskProto::PrintTask> after;
    for (const auto &t : tasks) {
        if (!m_db.updatePrintTaskPickup(t.taskKey, pickedUp, now)) continue;
        if (pushSlave && !t.slaveId.isEmpty() && m_netServer) {
            m_netServer->pushToSlave(
                t.slaveId,
                TaskProto::makeTaskStatus(t.taskKey, QStringLiteral("已完成"),
                                          t.finishedAt, pickedUp, now));
        }
        const TaskProto::PrintTask stored = m_db.printTask(t.taskKey);
        if (!stored.taskKey.isEmpty()) after.append(stored);
    }
    if (!after.isEmpty()) {
        recordTaskUndo(pickedUp ? QStringLiteral("标记胸卡已取走")
                                : QStringLiteral("退回待取走"),
                       tasks, after);
        logOperation(pickedUp ? QStringLiteral("标记胸卡已取走")
                              : QStringLiteral("退回待取走"),
                     QStringLiteral("%1 个任务").arg(after.size()));
        showTempStatus(pickedUp
                           ? QStringLiteral("已将 %1 个胸卡标记为“已取走”，已归档至「已完成」").arg(after.size())
                           : QStringLiteral("已将 %1 个胸卡退回「待取走」").arg(after.size()));
    }
    refreshPrintTasks();
}

void MainWindow::revertTasksToPending(const QVector<TaskProto::PrintTask> &tasks, bool pushSlave)
{
    if (tasks.isEmpty()) return;
    QVector<TaskProto::PrintTask> after;
    for (const auto &t : tasks) {
        if (!m_db.updatePrintTaskStatus(t.taskKey, QStringLiteral("待打印"), QString()))
            continue;
        m_db.updatePrintTaskPickup(t.taskKey, false, QString());
        if (pushSlave && !t.slaveId.isEmpty() && m_netServer) {
            m_netServer->pushToSlave(
                t.slaveId,
                TaskProto::makeTaskStatus(t.taskKey, QStringLiteral("待打印"),
                                          QString(), false, QString()));
        }
        const TaskProto::PrintTask stored = m_db.printTask(t.taskKey);
        if (!stored.taskKey.isEmpty()) after.append(stored);
    }
    if (!after.isEmpty()) {
        recordTaskUndo(QStringLiteral("退回待制作"), tasks, after);
        logOperation(QStringLiteral("退回待制作"), QStringLiteral("%1 个任务").arg(after.size()));
        showTempStatus(QStringLiteral("已将 %1 个任务退回「待制作」").arg(after.size()));
    }
    refreshPrintTasks();
}

void MainWindow::locateProofImage(const QString &path)
{
    if (path.trimmed().isEmpty() || !QFileInfo::exists(path)) {
        QMessageBox::information(this, QStringLiteral("证明图片"),
                                 QStringLiteral("该任务没有可定位的证明图片，或图片已被移动。"));
        return;
    }
#ifdef Q_OS_WIN
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

void MainWindow::onTaskTableContextMenu(const QPoint &pos)
{
    const int row = m_taskTable ? m_taskTable->rowAt(pos.y()) : -1;
    if (row < 0) return;
    const auto *nameItem = m_taskTable->item(row, 1);
    if (!nameItem) return;
    const QString taskKey = nameItem->data(Qt::UserRole).toString();
    const TaskProto::PrintTask task = m_db.printTask(taskKey);
    QMenu menu(this);
    QAction *edit = menu.addAction(QStringLiteral("编辑人员信息…"));
    QAction *locate = menu.addAction(QStringLiteral("定位到证明图片"));
    locate->setEnabled(!task.proofPath.isEmpty() && QFileInfo::exists(task.proofPath));
    QAction *chosen = menu.exec(m_taskTable->viewport()->mapToGlobal(pos));
    if (chosen == edit) editPrintTaskStudent(taskKey);
    else if (chosen == locate) locateProofImage(task.proofPath);
}

void MainWindow::onPickupTableContextMenu(const QPoint &pos)
{
    const int row = m_pickupTable ? m_pickupTable->rowAt(pos.y()) : -1;
    if (row < 0) return;
    const auto *nameItem = m_pickupTable->item(row, 1);
    if (!nameItem) return;
    const TaskProto::PrintTask task = m_db.printTask(nameItem->data(Qt::UserRole).toString());
    if (task.taskKey.isEmpty()) return;
    QMenu menu(this);
    QAction *picked = menu.addAction(QStringLiteral("标记已取走"));
    QAction *revert = menu.addAction(QStringLiteral("退回待制作"));
    menu.addSeparator();
    QAction *locate = menu.addAction(QStringLiteral("定位到证明图片"));
    locate->setEnabled(!task.proofPath.isEmpty() && QFileInfo::exists(task.proofPath));
    QAction *chosen = menu.exec(m_pickupTable->viewport()->mapToGlobal(pos));
    if (chosen == picked) setTasksPickedUp({task}, true, true);
    else if (chosen == revert) revertTasksToPending({task}, true);
    else if (chosen == locate) locateProofImage(task.proofPath);
}

void MainWindow::onCompletedTableContextMenu(const QPoint &pos)
{
    const int row = m_completedTable ? m_completedTable->rowAt(pos.y()) : -1;
    if (row < 0) return;
    const auto *nameItem = m_completedTable->item(row, 1);
    if (!nameItem) return;
    const TaskProto::PrintTask task = m_db.printTask(nameItem->data(Qt::UserRole).toString());
    if (task.taskKey.isEmpty()) return;
    QMenu menu(this);
    QAction *unpick = menu.addAction(QStringLiteral("退回待取走"));
    menu.addSeparator();
    QAction *locate = menu.addAction(QStringLiteral("定位到证明图片"));
    locate->setEnabled(!task.proofPath.isEmpty() && QFileInfo::exists(task.proofPath));
    QAction *chosen = menu.exec(m_completedTable->viewport()->mapToGlobal(pos));
    if (chosen == unpick) setTasksPickedUp({task}, false, true);
    else if (chosen == locate) locateProofImage(task.proofPath);
}

void MainWindow::onRegTaskContextMenu(const QPoint &pos)
{
    const int row = m_regTable ? m_regTable->rowAt(pos.y()) : -1;
    if (row < 0) return;
    const auto *nameItem = m_regTable->item(row, 1);
    if (!nameItem) return;
    const TaskProto::PrintTask task = m_db.printTask(nameItem->data(Qt::UserRole).toString());
    QMenu menu(this);
    QAction *locate = menu.addAction(QStringLiteral("定位到证明图片"));
    locate->setEnabled(!task.proofPath.isEmpty() && QFileInfo::exists(task.proofPath));
    if (menu.exec(m_regTable->viewport()->mapToGlobal(pos)) == locate)
        locateProofImage(task.proofPath);
}

void MainWindow::editPrintTaskStudent(const QString &taskKey, int focusField)
{
    TaskProto::PrintTask task = m_db.printTask(taskKey);
    if (task.taskKey.isEmpty()) return;
    const TaskProto::PrintTask originalTask = task;

    Student source;
    source.name = task.name;
    source.className = task.className;
    source.department = task.department;
    source.gender = task.gender;
    source.boarding = task.boarding;
    int linkedStudentId = task.studentId;
    if (linkedStudentId > 0) {
        const Student linked = m_db.get(linkedStudentId);
        if (linked.id > 0) source = linked;
        else linkedStudentId = 0;
    }
    if (linkedStudentId == 0) {
        QVector<Student> exact;
        for (const Student &candidate : m_db.findStudentsByName(task.name)) {
            const bool classMatches = task.className.isEmpty() || candidate.className == task.className;
            const bool deptMatches = task.department.isEmpty() || candidate.department == task.department;
            if (classMatches && deptMatches) exact.append(candidate);
        }
        if (exact.size() == 1) {
            source = exact.first();
            linkedStudentId = source.id;
        }
    }

    Student edited = studentDialog(this, m_db, &source, focusField);
    if (edited.id == -1 || edited.name.isEmpty()) return;
    task.name = edited.name;
    task.className = edited.className;
    task.department = edited.department;
    task.gender = edited.gender;
    task.boarding = edited.boarding;
    task.studentId = linkedStudentId;
    if (!m_db.upsertPrintTask(task)) {
        QMessageBox::warning(this, QStringLiteral("修改失败"), m_db.lastError());
        return;
    }
    bool personHistoryAdded = false;
    if (linkedStudentId > 0) {
        edited.id = linkedStudentId;
        personHistoryAdded = m_db.updateOne(edited);
        onRefresh();
        refreshBadgeList();
    }
    const TaskProto::PrintTask savedTask = m_db.printTask(task.taskKey);
    if (!savedTask.taskKey.isEmpty())
        recordTaskUndo(QStringLiteral("编辑打印任务人员信息"),
                       {originalTask}, {savedTask}, personHistoryAdded);
    refreshPrintTasks();
    logOperation(QStringLiteral("编辑打印任务人员信息"),
                 QStringLiteral("%1 %2 %3").arg(task.name, task.className, task.boarding));
}

void MainWindow::deleteManagedProofImage(const QString &path)
{
    if (path.trimmed().isEmpty()) return;
    const QString absolute = QDir::fromNativeSeparators(
        QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    const QString proofRoot = QDir::fromNativeSeparators(
        QDir::cleanPath(QDir(m_databaseDir).filePath(QStringLiteral(".proofs"))));
    const QString inboxRoot = QDir::fromNativeSeparators(
        QDir::cleanPath(QDir(m_databaseDir).filePath(QStringLiteral(".proof-inbox"))));
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity sensitivity = Qt::CaseSensitive;
#endif
    const auto within = [&](const QString &root) {
        return absolute.startsWith(root + QLatin1Char('/'), sensitivity);
    };
    if (!within(proofRoot) && !within(inboxRoot)) return; // 永不删除用户自行选择的源图片。
    for (const auto &other : m_db.printTasks()) {
        if (QDir::fromNativeSeparators(QDir::cleanPath(QFileInfo(other.proofPath).absoluteFilePath()))
            .compare(absolute, sensitivity) == 0)
            return; // 仍被其他任务引用。
    }
    QFile::remove(absolute);
}

void MainWindow::onDeleteTasks()
{
    QTableWidget *tbl = activeTaskListTable();
    auto tasks = (tbl == m_taskTable) ? checkedPrintTasks(false) : selectedOrCheckedTasks(tbl);
    if (tasks.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先勾选任务"));
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认"),
                              QStringLiteral("删除 %1 个任务? (不影响人员数据库)").arg(tasks.size()))
        != QMessageBox::Yes)
        return;
    QVector<TaskProto::PrintTask> deleted;
    for (const auto &t : tasks)
        if (m_db.deletePrintTask(t.taskKey)) deleted.append(t);
    if (!deleted.isEmpty()) recordTaskUndo(QStringLiteral("删除打印任务"), deleted, {});
    for (const auto &t : std::as_const(deleted)) deleteManagedProofImage(t.proofPath);
    refreshPrintTasks();
    logOperation(QStringLiteral("删除打印任务"), QStringLiteral("%1 个").arg(tasks.size()));
    showTempStatus(deleted.size() == tasks.size()
        ? QStringLiteral("已删除 %1 个打印任务").arg(deleted.size())
        : QStringLiteral("已删除 %1 个打印任务，%2 个删除失败").arg(deleted.size()).arg(tasks.size() - deleted.size()));
}

void MainWindow::markTasksFinished(const QVector<TaskProto::PrintTask> &tasks, bool pushSlave)
{
    QString now = TaskProto::nowString();
    for (const auto &t : tasks) {
        m_db.updatePrintTaskStatus(t.taskKey, QStringLiteral("已完成"), now);
        m_db.updatePrintTaskPickup(t.taskKey, false, QString());
        if (pushSlave && !t.slaveId.isEmpty() && m_netServer) {
            // 从机离线也没关系: 上线 sync_request 会拿到权威状态
            m_netServer->pushToSlave(t.slaveId,
                                     TaskProto::makeTaskStatus(t.taskKey, QStringLiteral("已完成"), now, false, QString()));
        }
    }
    QVector<TaskProto::PrintTask> completed;
    for (const auto &task : tasks) {
        const TaskProto::PrintTask stored = m_db.printTask(task.taskKey);
        if (!stored.taskKey.isEmpty()) completed.append(stored);
    }
    if (!completed.isEmpty())
        recordTaskUndo(QStringLiteral("标记任务制作完成"), tasks, completed);
    refreshPrintTasks();
}

// 主机收到从机提交的登记任务: 幂等入库 + 冲突检测(需管理员确认)
void MainWindow::handleMasterSubmit(const QString &slaveId, const QJsonObject &msg)
{
    TaskProto::PrintTask t = TaskProto::taskFromJson(msg.value(QStringLiteral("task")).toObject());
    if (t.taskKey.isEmpty()) t.taskKey = TaskProto::newTaskKey();
    const TaskProto::PrintTask previousTask = m_db.printTask(t.taskKey);
    bool proofFileExisted = false;
    if (!previousTask.taskKey.isEmpty()
        && (previousTask.slaveId != slaveId || previousTask.paid
            || previousTask.status == QStringLiteral("已覆盖") || previousTask.status == QStringLiteral("已完成"))) {
        if (m_netServer)
            m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(
                t.taskKey, previousTask.slaveId == slaveId,
                previousTask.slaveId == slaveId ? previousTask.status : QString(),
                QStringLiteral("登记记录来源不一致")));
        return;
    }
    if (reasonRequiresProof(t.reason)) {
        const QImage proof = QImage::fromData(t.proofImageData);
        if (proof.isNull() || t.proofImageData.size() > 550 * 1024) {
            if (m_netServer)
                m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(
                    t.taskKey, false, QString(), QStringLiteral("证明图片缺失或无效")));
            return;
        }
        QDir proofDirectory(m_databaseDir);
        if (!proofDirectory.mkpath(QStringLiteral(".proofs"))) {
            if (m_netServer)
                m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(
                    t.taskKey, false, QString(), QStringLiteral("管理端无法保存证明图片")));
            return;
        }
        const QString target = proofDirectory.filePath(
            QStringLiteral(".proofs/%1.jpg").arg(proofStorageKey(t.taskKey)));
        proofFileExisted = QFileInfo::exists(target);
        QSaveFile proofFile(target);
        if (!proofFile.open(QIODevice::WriteOnly)
            || proofFile.write(t.proofImageData) != t.proofImageData.size()
            || !proofFile.commit()) {
            if (m_netServer)
                m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(
                    t.taskKey, false, QString(), QStringLiteral("管理端无法写入证明图片")));
            return;
        }
        t.proofPath = QDir::cleanPath(target);
    } else {
        t.proofPath.clear();
    }
    t.proofImageData.clear(); // 只在传输时存在，数据库仅保存本机路径。
    // 防御: 旧版从机可能把下拉显示串"姓名 · 班级 · 走读"整体当作姓名发来,
    // 这里截取" · "之前的纯姓名, 保证能匹配到库中已有学生并 UPDATE 原记录, 而不是误判新增
    if (t.name.contains(QStringLiteral(" · ")))
        t.name = t.name.section(QStringLiteral(" · "), 0, 0).trimmed();
    if (t.studentId > 0) {
        // id 与姓名对不上时(脏数据), 作废 id 走姓名匹配, 避免更新到错误的人
        Student ref = m_db.get(t.studentId);
        if (ref.id == 0 || ref.name.trimmed() != t.name) t.studentId = 0;
    }
    if (t.name.isEmpty()) {
        if (m_netServer)
            m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(t.taskKey, false, QString(),
                                                                     QStringLiteral("姓名为空")));
        return;
    }
    t.status = QStringLiteral("待打印");
    t.slaveId = slaveId;
    const QString alias = m_slaveAliases.value(slaveId).trimmed();
    if (!alias.isEmpty()) t.source = alias;
    else if (t.source.isEmpty() && m_netServer) t.source = m_netServer->slaveName(slaveId);
    if (t.source.isEmpty()) t.source = slaveId;
    if (t.submittedAt.isEmpty()) t.submittedAt = TaskProto::nowString();

    // 冲突检测: 定位库中学生, 仅当"换班级"或"改走读/住宿"时才弹窗; 信息一致不打扰
    // 定位顺序: ① 从机下拉选中带回的 student_id ② 姓名+班级(多同名时缩到唯一) ③ 仅姓名
    ConflictItem item;
    item.task = t;
    item.type = -1;
    Student matched;
    bool found = false;

    const QString name = t.name.trimmed();
    if (t.studentId > 0) {
        Student s = m_db.get(t.studentId);
        if (s.id != 0 && s.name.trimmed() == name) { matched = s; found = true; }
    }
    if (!found) {
        auto cands = m_db.findStudentsByName(name);
        if (cands.size() == 1) {
            matched = cands.first();
            found = true;
        } else if (cands.size() > 1) {
            // 多名同名: 用登记的班级(+专业部)缩小范围, 能唯一定位就不再打扰
            QVector<Student> narrowed;
            for (const Student &s : cands) {
                bool classOk = t.className.isEmpty() || s.className == t.className;
                bool deptOk = t.department.isEmpty() || s.department == t.department;
                if (classOk && deptOk) narrowed << s;
            }
            if (narrowed.size() == 1) { matched = narrowed.first(); found = true; }
            else { item.type = 2; item.candidates = cands; } // 仍无法区分: 人工选择
        }
    }
    const bool isChangeRequest = t.reason == QStringLiteral("更改住宿/走读")
                                 || t.reason == QStringLiteral("更换班级");
    if (found) {
        // 打印任务只保存人员外键；人员基础信息由正式人员库实时提供。
        t.studentId = matched.id;
        if (isChangeRequest) {
            // 变更申请先进入独立审核列表，批准前绝不修改正式人员库，也不可打印。
            t.status = QStringLiteral("待审核");
        } else {
            t.name = matched.name;
            t.className = matched.className;
            t.department = matched.department;
            t.gender = matched.gender;
            t.boarding = matched.boarding;
        }
    } else {
        t.status = QStringLiteral("待关联");
        if (item.type != 2)
            item.type = 1; // 按 专业部+班级+姓名 都查无此人: 真的是新学生
    }

    if (!t.paid) {
        t.status = QStringLiteral("待付款");
        const bool saved = m_db.upsertPrintTask(t);
        if (!saved && previousTask.taskKey.isEmpty() && !t.proofPath.isEmpty()) QFile::remove(t.proofPath);
        if (m_netServer)
            m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(
                t.taskKey, saved, saved ? t.status : QString(), saved ? QString() : m_db.lastError()));
        if (saved) {
            if (!previousTask.proofPath.isEmpty() && previousTask.proofPath != t.proofPath)
                deleteManagedProofImage(previousTask.proofPath);
            refreshPrintTasks();
            logOperation(QStringLiteral("收到桌面待付款登记"), t.name);
            showTempStatus(QStringLiteral("已收到待付款登记"));
        }
        return;
    }

    // 同一人员同时只保留最新的一条登记任务。旧任务保留为内部墓碑，
    // 防止原登记端断线重连后把被覆盖的任务再次上传。
    QVector<TaskProto::PrintTask> supersededTasks;
    if (t.studentId > 0) {
        for (const TaskProto::PrintTask &existing : m_db.printTasks()) {
            if (existing.studentId == t.studentId && existing.taskKey != t.taskKey
                && existing.status != QStringLiteral("已覆盖")
                && existing.status != QStringLiteral("已完成"))
                supersededTasks.append(existing);
        }
    }

    // 任务本身以从机登记为准进入打印队列 (打印不受数据库冲突影响)
    const bool saved = m_db.upsertPrintTask(t);
    if (!saved) {
        if (!proofFileExisted && !t.proofPath.isEmpty()) QFile::remove(t.proofPath);
        logOperation(QStringLiteral("任务保存失败"),
                     QStringLiteral("%1: %2").arg(t.name, m_db.lastError()));
    }
    if (saved) {
        if (item.type >= 0) m_conflictQueue.append(item);
        if (!previousTask.proofPath.isEmpty() && previousTask.proofPath != t.proofPath)
            deleteManagedProofImage(previousTask.proofPath);
        for (const TaskProto::PrintTask &old : std::as_const(supersededTasks)) {
            m_db.updatePrintTaskStatus(old.taskKey, QStringLiteral("已覆盖"));
            deleteManagedProofImage(old.proofPath);
            if (!old.slaveId.isEmpty() && m_netServer)
                m_netServer->pushToSlave(
                    old.slaveId,
                    TaskProto::makeTaskStatus(old.taskKey, QStringLiteral("已覆盖"), QString()));
            for (int index = m_conflictQueue.size() - 1; index >= 0; --index) {
                if (m_conflictQueue.at(index).task.taskKey == old.taskKey)
                    m_conflictQueue.removeAt(index);
            }
        }
    }
    if (m_netServer)
        m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(t.taskKey, saved,
                                                                 saved ? t.status : QString(),
                                                                 saved ? QString() : m_db.lastError()));

    refreshPrintTasks();
    logOperation(QStringLiteral("收到登记"),
                 QStringLiteral("%1 %2 %3 %4 ← %5")
                     .arg(t.name, t.className, t.boarding, TaskTableUtils::accessoriesText(t.accessories), t.source));
    processNextConflict();
}

// 主机回复从机的上线同步: 逐任务给出主机侧权威状态
void MainWindow::handleMasterSync(const QString &slaveId, const QJsonObject &msg)
{
    QJsonArray updates;
    const QJsonArray tasks = msg.value(QStringLiteral("tasks")).toArray();
    for (const auto &v : tasks) {
        const QString key = v.toObject().value(QStringLiteral("task_key")).toString();
        QJsonObject u;
        u.insert(QStringLiteral("task_key"), key);
        TaskProto::PrintTask t = m_db.printTask(key);
        if (t.taskKey.isEmpty() || (t.slaveId == slaveId && !t.paid
            && v.toObject().value(QStringLiteral("status")).toString() != QStringLiteral("待付款"))) {
            u.insert(QStringLiteral("status"), QStringLiteral("resend")); // 主机没有: 让从机重发
        } else if (t.slaveId == slaveId) {
            u.insert(QStringLiteral("status"), t.status);
            u.insert(QStringLiteral("finished_at"), t.finishedAt);
            u.insert(QStringLiteral("paid"), t.paid);
            u.insert(QStringLiteral("picked_up"), t.pickedUp);
            u.insert(QStringLiteral("picked_up_at"), t.pickedUpAt);
        }
        updates.append(u);
    }
    if (m_netServer)
        m_netServer->pushToSlave(slaveId, TaskProto::makeSyncStatus(updates));
}

// 冲突确认队列: 每一项都必须人工决定, 数据库修改永远先询问
void MainWindow::processNextConflict()
{
    if (m_conflictDialogOpen) return;
    while (!m_conflictQueue.isEmpty()) {
        ConflictItem item = m_conflictQueue.takeFirst();
        const TaskProto::PrintTask &t = item.task;
        m_conflictDialogOpen = true;

        if (item.type == 1) {
            // 数据库无此人: 询问是否新增
            QMessageBox box(this);
            box.setWindowTitle(QStringLiteral("新学生 - 需管理员确认"));
            box.setIcon(QMessageBox::Question);
            box.setText(QStringLiteral("数据库中没有「%1」的记录。\n\n  班级: %2\n  专业部: %3\n  性别: %4\n  走读/住宿: %5\n\n是否新增到人员数据库?")
                            .arg(t.name, t.className.isEmpty() ? QStringLiteral("-") : t.className,
                                 t.department.isEmpty() ? QStringLiteral("-") : t.department,
                                 t.gender.isEmpty() ? QStringLiteral("-") : t.gender,
                                 t.boarding.isEmpty() ? QStringLiteral("-") : t.boarding));
            QPushButton *add = box.addButton(QStringLiteral("新增到数据库"), QMessageBox::YesRole);
            QPushButton *skip = box.addButton(QStringLiteral("跳过(仅打印)"), QMessageBox::NoRole);
            UiKit::setButtonVariant(add, QStringLiteral("primary"));
            box.exec();
            if (box.clickedButton() == add) {
                Student ns;
                ns.name = t.name;
                ns.className = t.className;
                ns.department = t.department;
                ns.gender = t.gender;
                ns.boarding = t.boarding;
                if (m_db.insertOne(ns)) {
                    const auto matches = m_db.findStudentsByName(ns.name);
                    for (const Student &created : matches) {
                        if (created.className != ns.className || created.department != ns.department) continue;
                        TaskProto::PrintTask stored = m_db.printTask(t.taskKey);
                        stored.studentId = created.id;
                        m_db.upsertPrintTask(stored);
                        const QString nextStatus = reasonRequiresProof(stored.reason)
                            ? QStringLiteral("待审核") : QStringLiteral("待打印");
                        m_db.updatePrintTaskStatus(stored.taskKey, nextStatus);
                        break;
                    }
                    logOperation(QStringLiteral("管理员确认-新增并关联学生"),
                                 QStringLiteral("%1 %2 %3").arg(t.name, t.className, t.boarding));
                }
            }
        } else if (item.type == 2) {
            // 同名多候选: 人工选择要核对的记录
            QStringList options;
            for (const Student &s : item.candidates)
                options << QStringLiteral("%1 · %2 · %3 · %4")
                               .arg(s.className.isEmpty() ? QStringLiteral("-") : s.className,
                                    s.department.isEmpty() ? QStringLiteral("-") : s.department,
                                    s.gender.isEmpty() ? QStringLiteral("-") : s.gender,
                                    s.boarding.isEmpty() ? QStringLiteral("-") : s.boarding);
            const int idx = UiKit::promptChoice(
                this, QStringLiteral("多名同名学生"),
                QStringLiteral("「%1」在数据库中有多条记录，请选择要核对的记录\n选定后将按登记端信息更新班级与住宿类型，取消则跳过：").arg(t.name),
                options, 0);
            if (idx >= 0) {
                if (idx < item.candidates.size()) {
                    Student ns = item.candidates[idx];
                    TaskProto::PrintTask stored = m_db.printTask(t.taskKey);
                    stored.studentId = ns.id;
                    if (reasonRequiresProof(stored.reason)) {
                        m_db.upsertPrintTask(stored);
                        m_db.updatePrintTaskStatus(stored.taskKey, QStringLiteral("待审核"));
                        logOperation(QStringLiteral("关联变更申请人员"),
                                     QStringLiteral("%1 → ID %2").arg(stored.name).arg(ns.id));
                        m_conflictDialogOpen = false;
                        refreshPrintTasks();
                        continue;
                    }
                    QStringList diffs;
                    if (!t.className.isEmpty() && ns.className != t.className) {
                        diffs << QStringLiteral("班级→%1").arg(t.className);
                        ns.className = t.className;
                    }
                    if (!t.boarding.isEmpty() && ns.boarding != t.boarding) {
                        diffs << QStringLiteral("走读/住宿→%1").arg(t.boarding);
                        ns.boarding = t.boarding;
                    }
                    if (!diffs.isEmpty()) {
                        m_db.updateOne(ns);
                        logOperation(QStringLiteral("管理员确认-更新数据库"),
                                     QStringLiteral("%1(%2): %3").arg(t.name).arg(idx + 1).arg(diffs.join(QStringLiteral("; "))));
                    }
                    stored.name = ns.name;
                    stored.className = ns.className;
                    stored.department = ns.department;
                    stored.gender = ns.gender;
                    stored.boarding = ns.boarding;
                    m_db.upsertPrintTask(stored);
                    m_db.updatePrintTaskStatus(stored.taskKey, QStringLiteral("待打印"));
                }
            }
        }
        m_conflictDialogOpen = false;
        refreshPrintTasks();
    }
}

// 主机: 分发从机报文
void MainWindow::onMasterMessage(const QString &slaveId, const QJsonObject &msg)
{
    switch (TaskProto::messageType(msg)) {
    case TaskProto::Type::FaceMatch:
        handleRemoteFaceMatch(slaveId, msg);
        break;
    case TaskProto::Type::SubmitTask:
        handleMasterSubmit(slaveId, msg);
        break;
    case TaskProto::Type::SyncRequest:
        handleMasterSync(slaveId, msg);
        break;
    case TaskProto::Type::GetClasses: {
        const int id = msg.value(QStringLiteral("id")).toInt();
        // 从机选了具体专业部时只返回该部班级, 选"全部专业部"时 department 为空 → 返回全部
        const QString dept = msg.value(QStringLiteral("department")).toString();
        const QStringList classes = dept.isEmpty() ? m_db.distinctClasses()
                                                   : m_db.distinctClasses(dept);
        QJsonObject classDepartments;
        QSqlQuery classQuery(m_db.database());
        const QString sql = QStringLiteral(
            "SELECT class_name,MIN(department),COUNT(DISTINCT department) FROM students "
            "WHERE class_name<>'' AND department<>'' GROUP BY class_name");
        classQuery.prepare(sql);
        if (classQuery.exec()) {
            while (classQuery.next()) {
                // 映射始终覆盖全库，使用户即使先选错专业部，输入完整班级后也能纠正；
                // 同名班级若跨多个专业部则不自动猜测。
                if (classQuery.value(2).toInt() == 1)
                    classDepartments.insert(classQuery.value(0).toString(),
                                            classQuery.value(1).toString());
            }
        }
        m_netServer->pushToSlave(
            slaveId, TaskProto::makeClassesReply(id, classes, classDepartments));
        break;
    }
    case TaskProto::Type::GetDepartments: {
        const int id = msg.value(QStringLiteral("id")).toInt();
        if (m_netServer)
            m_netServer->pushToSlave(slaveId, TaskProto::makeDepartmentsReply(id, m_db.distinctDepartments()));
        break;
    }
    case TaskProto::Type::SearchStudents: {
        const int id = msg.value(QStringLiteral("id")).toInt();
        QString kw = msg.value(QStringLiteral("keyword")).toString();
        QString cls = msg.value(QStringLiteral("class")).toString();
        QString dept = msg.value(QStringLiteral("department")).toString();
        int limit = msg.value(QStringLiteral("limit")).toInt();
        if (limit <= 0 || limit > 100) limit = 20;
        // query(keyword, cohort, department, gender, boarding, maxResults)
        QVector<Student> list = m_db.query(kw, QString(), dept, QString(), QString(), limit);
        if (!cls.isEmpty()) {
            QVector<Student> filtered;
            for (const auto &s : list)
                if (s.className == cls) filtered.append(s);
            list = filtered;
        }
        QJsonArray arr;
        for (const auto &s : list) {
            QJsonObject o;
            o.insert(QStringLiteral("id"), s.id);
            o.insert(QStringLiteral("name"), s.name);
            o.insert(QStringLiteral("class_name"), s.className);
            o.insert(QStringLiteral("department"), s.department);
            o.insert(QStringLiteral("gender"), s.gender);
            o.insert(QStringLiteral("boarding"), s.boarding);
            arr.append(o);
        }
        if (m_netServer)
            m_netServer->pushToSlave(slaveId, TaskProto::makeStudentsReply(id, arr));
        break;
    }
    default:
        break;
    }
}

// ========== 从机: 登记页 ==========

void MainWindow::refreshRegDepartments()
{
    if (!m_netClient || !m_netClient->isReady()) {
        showTempStatus(QStringLiteral("未连接管理端，无法获取专业部列表"));
        return;
    }
    const int id = ++m_netReqId;
    m_pendingReplies.insert(id, [this](const QJsonObject &msg){
        QStringList depts;
        for (const auto &v : msg.value(QStringLiteral("departments")).toArray())
            depts << v.toString();
        depts.removeAll(QString());
        depts.removeDuplicates();
        const QString cur = m_regDeptCombo->currentText().trimmed();
        QSignalBlocker blocker(m_regDeptCombo);
        QSignalBlocker editBlocker(m_regDeptCombo->lineEdit());
        m_regDeptCombo->clear();
        m_regDeptCombo->addItems(depts);
        const int idx = m_regDeptCombo->findText(cur);
        if (idx >= 0) m_regDeptCombo->setCurrentIndex(idx);
        else if (!cur.isEmpty() && cur != QStringLiteral("全部专业部"))
            m_regDeptCombo->setCurrentText(cur);
        else {
            m_regDeptCombo->setCurrentIndex(-1);
            m_regDeptCombo->clearEditText();
        }
    });
    m_netClient->sendGetDepartments(id);
}

void MainWindow::refreshRegClasses(const QString &department)
{
    if (!m_netClient || !m_netClient->isReady()) {
        showTempStatus(QStringLiteral("未连接管理端，无法获取班级列表"));
        return;
    }
    const int id = ++m_netReqId;
    m_activeRegClassesId = id;
    const QString requestedDepartment = department.trimmed();
    m_pendingReplies.insert(id, [this, id, requestedDepartment](const QJsonObject &msg){
        if (id != m_activeRegClassesId) return;
        QStringList classes;
        for (const auto &v : msg.value(QStringLiteral("classes")).toArray())
            classes << v.toString();
        classes.removeAll(QString());
        classes.removeDuplicates();
        m_regClassDepartments.clear();
        const QJsonObject mappings = msg.value(QStringLiteral("class_departments")).toObject();
        for (auto it = mappings.begin(); it != mappings.end(); ++it)
            m_regClassDepartments.insert(it.key(), it.value().toString());
        const QString cur = m_regClassCombo->currentText().trimmed();
        QSignalBlocker comboBlocker(m_regClassCombo);
        QSignalBlocker editBlocker(m_regClassCombo->lineEdit());
        m_regClassCombo->clear();
        m_regClassCombo->addItems(classes);
        const int idx = m_regClassCombo->findText(cur);
        if (idx >= 0) m_regClassCombo->setCurrentIndex(idx);
        else if (requestedDepartment.isEmpty() && !cur.isEmpty()
                 && cur != QStringLiteral("全部班级"))
            m_regClassCombo->setCurrentText(cur);
        else {
            m_regClassCombo->setCurrentIndex(-1);
            m_regClassCombo->clearEditText();
        }
        if (m_regNewClassCombo) {
            const QString currentNewClass = m_regNewClassCombo->currentText().trimmed();
            QSignalBlocker newComboBlocker(m_regNewClassCombo);
            QSignalBlocker newEditBlocker(m_regNewClassCombo->lineEdit());
            m_regNewClassCombo->clear();
            QStringList selectableClasses = classes;
            selectableClasses.removeAll(m_regClassCombo->currentText().trimmed());
            m_regNewClassCombo->addItems(selectableClasses);
            const int newIndex = m_regNewClassCombo->findText(currentNewClass);
            if (newIndex >= 0) m_regNewClassCombo->setCurrentIndex(newIndex);
            else if (!currentNewClass.isEmpty()) m_regNewClassCombo->setCurrentText(currentNewClass);
            else {
                m_regNewClassCombo->setCurrentIndex(-1);
                m_regNewClassCombo->clearEditText();
            }
        }
        updateRegistrationFormState();
        logOperation(QStringLiteral("班级列表已更新"), QStringLiteral("%1 个班级").arg(classes.size()));
    });
    m_netClient->sendGetClasses(id, requestedDepartment);
}

void MainWindow::refreshRegRecords()
{
    if (!m_regTable) return;
    auto tasks = m_db.printTasks();
    if (m_regRecordSummary) {
        int pending = 0;
        for (const auto &task : tasks)
            if (task.status != QStringLiteral("已完成")) ++pending;
        m_regRecordSummary->setText(QStringLiteral("本机登记 %1 条，待处理 %2 条")
                                        .arg(tasks.size()).arg(pending));
    }
    m_regTable->setRowCount(tasks.size());
    for (int i = 0; i < tasks.size(); ++i) {
        const auto &t = tasks[i];
        TaskTableUtils::fillRow(m_regTable, i, t, TaskTableUtils::View::Registration);
    }
}

void MainWindow::onRegNameChanged()
{
    m_regPickedId = 0;
    applyRegistrationReasonDefaults();
    updateRegistrationFormState();
    if (m_regSearchHint) {
        const QString hint = m_regNameEdit->text().trimmed().isEmpty()
            ? QStringLiteral("输入姓名搜索，并从候选中选择人员档案")
            : QStringLiteral("正在搜索管理端档案…");
        m_regSearchHint->setText(hint);
        m_regSearchHint->setVisible(!hint.isEmpty());
    }
    hideRegSuggestions();
    m_regSearchTimer.start(); // 防抖后 doRegSearch
}

void MainWindow::doRegSearch()
{
    const QString kw = m_regNameEdit->text().trimmed();
    if (!m_netClient || !m_netClient->isReady() || kw.isEmpty()) {
        m_regMatches.clear();
        if (m_regSuggestionList) m_regSuggestionList->clear();
        hideRegSuggestions();
        if (m_regSearchHint) {
            const QString hint = kw.isEmpty()
                ? QStringLiteral("输入姓名搜索，并从候选中选择人员档案")
                : QStringLiteral("当前离线：可继续登记，重连后自动同步");
            m_regSearchHint->setText(hint);
            m_regSearchHint->setVisible(!hint.isEmpty());
        }
        return;
    }
    const int id = ++m_netReqId;
    m_activeRegSearchId = id;
    m_pendingReplies.insert(id, [this, id, kw](const QJsonObject &msg){
        // 网络延迟时旧搜索可能晚于新搜索返回，不允许它覆盖新候选。
        if (id != m_activeRegSearchId || m_regNameEdit->text().trimmed() != kw) return;
        m_regMatches.clear();
        m_regSuggestionList->clear();
        for (const auto &v : msg.value(QStringLiteral("students")).toArray()) {
            const QJsonObject o = v.toObject();
            Student s;
            s.id = o.value(QStringLiteral("id")).toInt();
            s.name = o.value(QStringLiteral("name")).toString();
            s.className = o.value(QStringLiteral("class_name")).toString();
            s.department = o.value(QStringLiteral("department")).toString();
            s.gender = o.value(QStringLiteral("gender")).toString();
            s.boarding = o.value(QStringLiteral("boarding")).toString();
            m_regMatches.append(s);
        }
        populateRegSuggestionList();
        if (m_regMatches.isEmpty()) {
            if (m_regSearchHint) {
                const QString hint = QStringLiteral("未找到“%1”，请先在管理端人员库中添加").arg(kw);
                m_regSearchHint->setText(hint);
                m_regSearchHint->setVisible(!hint.isEmpty());
            }
            hideRegSuggestions();
        } else {
            m_regSuggestionList->setCurrentRow(0);
            if (m_regSearchHint) {
                const QString hint = QStringLiteral("找到 %1 个候选（↑↓ 选择，Enter 确认）")
                                         .arg(m_regMatches.size());
                m_regSearchHint->setText(hint);
                m_regSearchHint->setVisible(!hint.isEmpty());
            }
            showRegSuggestions();
        }
    });
    // 专业部/班级为"全部"时发空字符串, 让主机做全校检索
    QString dept = m_regDeptCombo->currentText().trimmed();
    if (dept == QStringLiteral("全部专业部")
        || dept == QStringLiteral("请选择或输入专业部")) dept.clear();
    QString cls = m_regClassCombo->currentText().trimmed();
    if (cls == QStringLiteral("全部班级")
        || cls == QStringLiteral("请选择或输入班级")) cls.clear();
    m_netClient->sendSearchStudents(id, kw, cls, 20, dept);
}

void MainWindow::populateRegSuggestionList()
{
    if (!m_regSuggestionList) return;
    m_regSuggestionList->clear();
    for (const Student &s : m_regMatches) {
        QStringList details;
        if (!s.department.isEmpty()) details << s.department;
        if (!s.className.isEmpty()) details << s.className;
        if (!s.gender.isEmpty()) details << s.gender;
        if (!s.boarding.isEmpty()) details << s.boarding;
        auto *item = new QListWidgetItem(
            details.isEmpty() ? s.name
                              : QStringLiteral("%1    %2").arg(s.name, details.join(QStringLiteral("  ·  "))));
        item->setToolTip(QStringLiteral("选择后自动带出专业部、班级、性别和住宿类型"));
        item->setSizeHint(QSize(0, 32));
        m_regSuggestionList->addItem(item);
    }
}

void MainWindow::showRegSuggestions()
{
    if (!m_regSuggestionPopup || !m_regSuggestionList || !m_regNameEdit
        || m_regSuggestionList->count() == 0)
        return;
    QWidget *anchor = m_regSearchHint && m_regSearchHint->isVisible()
        ? static_cast<QWidget*>(m_regSearchHint)
        : static_cast<QWidget*>(m_regNameEdit);
    const QPoint below = anchor->mapTo(m_regPage, QPoint(0, anchor->height() + 4));
    const int width = qMax(m_regNameEdit->width(), 560);
    const int visibleRows = qMin(7, m_regSuggestionList->count());
    m_regSuggestionList->setVerticalScrollBarPolicy(
        m_regSuggestionList->count() > visibleRows ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    const int height = 10 + visibleRows * 32;
    m_regSuggestionPopup->setFixedSize(width, height);
    m_regSuggestionPopup->move(below);
    m_regSuggestionPopup->show();
    m_regSuggestionPopup->raise();
    m_regNameEdit->setFocus();
}

void MainWindow::hideRegSuggestions()
{
    if (m_regSuggestionPopup) m_regSuggestionPopup->hide();
}

void MainWindow::onRegStudentPicked(int matchIndex)
{
    if (matchIndex < 0 || matchIndex >= m_regMatches.size()) {
        m_regPickedId = 0;
        applyRegistrationReasonDefaults();
        return;
    }
    const Student &s = m_regMatches[matchIndex];
    m_regPickedId = s.id;  // 记录主机库学生 id, 提交时带上, 主机据此精确定位
    // 姓名框只写入纯姓名，展示信息与提交数据完全分离。
    m_regNameEdit->blockSignals(true);
    m_regNameEdit->setText(s.name);
    m_regNameEdit->blockSignals(false);
    if (!s.department.isEmpty()) {
        int idx = m_regDeptCombo->findText(s.department);
        if (idx < 0) m_regDeptCombo->setCurrentText(s.department);
        else m_regDeptCombo->setCurrentIndex(idx);
    }
    if (!s.className.isEmpty()) {
        int idx = m_regClassCombo->findText(s.className);
        if (idx < 0) m_regClassCombo->setCurrentText(s.className);
        else m_regClassCombo->setCurrentIndex(idx);
    }
    if (!s.gender.isEmpty()) {
        int idx = m_regGenderCombo->findData(s.gender);
        if (idx < 0) idx = m_regGenderCombo->findText(s.gender);
        if (idx >= 0) m_regGenderCombo->setCurrentIndex(idx);
    }
    if (s.boarding == QStringLiteral("住宿")) m_regBoardRadio->setChecked(true);
    else if (s.boarding == QStringLiteral("走读")) m_regDayRadio->setChecked(true);
    if (m_regNewClassCombo) {
        m_regNewClassCombo->setCurrentIndex(-1);
        m_regNewClassCombo->clearEditText();
    }
    applyRegistrationReasonDefaults();
    if (m_regSearchHint) {
        const QString hint = QStringLiteral("已选档案：%1 %2 %3")
                                 .arg(s.name,
                                      s.className.isEmpty() ? QStringLiteral("未填班级") : s.className,
                                      s.boarding.isEmpty() ? QStringLiteral("未填住宿类型") : s.boarding);
        m_regSearchHint->setText(hint);
        m_regSearchHint->setVisible(!hint.isEmpty());
    }
    updateRegistrationFormState();
}

void MainWindow::applyRegistrationReasonDefaults()
{
    if (m_regDayRadio) m_regDayRadio->setText(QStringLiteral("走读"));
    if (m_regBoardRadio) m_regBoardRadio->setText(QStringLiteral("住宿"));
    const QString reason = m_regReasonCombo ? m_regReasonCombo->currentData().toString()
                                             : QString();
    const bool canChangeBoarding = reason == QStringLiteral("更改住宿/走读")
                                   || reason == QStringLiteral("更换班级");
    if (m_regDayRadio) m_regDayRadio->setEnabled(canChangeBoarding);
    if (m_regBoardRadio) m_regBoardRadio->setEnabled(canChangeBoarding);
    if (!m_regReasonCombo || m_regPickedId <= 0) return;
    const Student *selected = nullptr;
    for (const Student &student : std::as_const(m_regMatches)) {
        if (student.id == m_regPickedId) { selected = &student; break; }
    }
    if (!selected || selected->boarding.isEmpty()) return;
    if (selected->boarding == QStringLiteral("走读"))
        m_regDayRadio->setText(QStringLiteral("走读（原）"));
    else if (selected->boarding == QStringLiteral("住宿"))
        m_regBoardRadio->setText(QStringLiteral("住宿（原）"));
    const bool reverse = reason == QStringLiteral("更改住宿/走读");
    const QString target = reverse
        ? (selected->boarding == QStringLiteral("住宿") ? QStringLiteral("走读")
                                                          : QStringLiteral("住宿"))
        : selected->boarding;
    if (target == QStringLiteral("住宿")) m_regBoardRadio->setChecked(true);
    else if (target == QStringLiteral("走读")) m_regDayRadio->setChecked(true);
}

namespace {

bool reasonRequiresProof(const QString &reason)
{
    return reason == QStringLiteral("更改住宿/走读")
           || reason == QStringLiteral("更换班级");
}

QString proofStorageKey(const QString &taskKey)
{
    const QString original = taskKey.trimmed();
    QString key = original;
    key.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));
    if (key.isEmpty()) return QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (key == original && key.size() <= 96) return key;
    const QString digest = QString::fromLatin1(
        QCryptographicHash::hash(original.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
    return key.left(64) + QLatin1Char('-') + digest;
}

QByteArray normalizedProofImage(const QString &path, QString *error)
{
    QImage image(path);
    if (image.isNull()) {
        if (error) *error = QStringLiteral("证明图片无法读取，请重新选择有效图片。");
        return {};
    }
    if (image.width() > 1600 || image.height() > 1600)
        image = image.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    for (int quality : {86, 78, 70, 62, 54}) {
        QByteArray data;
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        if (image.save(&buffer, "JPG", quality) && data.size() <= 550 * 1024)
            return data;
    }
    if (error) *error = QStringLiteral("证明图片压缩后仍过大，请选择尺寸更小的图片。");
    return {};
}

bool prepareRegistrationProof(TaskProto::PrintTask *task, const QString &databaseDir,
                              QString *error)
{
    if (!task || !reasonRequiresProof(task->reason)) {
        if (task) { task->proofPath.clear(); task->proofImageData.clear(); }
        return true;
    }
    if (task->proofPath.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("该原因必须上传证明图片。");
        return false;
    }
    const QString sourcePath = QDir::cleanPath(QFileInfo(task->proofPath).absoluteFilePath());
    const QByteArray data = normalizedProofImage(sourcePath, error);
    if (data.isEmpty()) return false;
    QDir directory(databaseDir);
    if (!directory.mkpath(QStringLiteral(".proofs"))) {
        if (error) *error = QStringLiteral("无法创建证明图片存储目录。");
        return false;
    }
    const QString target = directory.filePath(
        QStringLiteral(".proofs/%1.jpg").arg(proofStorageKey(task->taskKey)));
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()
        || !file.commit()) {
        if (error) *error = QStringLiteral("无法保存证明图片：%1").arg(target);
        return false;
    }
    task->proofPath = QDir::cleanPath(target);
    task->proofImageData = data;
    return true;
}

} // namespace

void MainWindow::updateRegistrationFormState()
{
    if (!m_submitRegBtn || !m_regPaymentPreview) return;
    QStringList accessories{QStringLiteral("卡片")};
    if (m_chkShell && m_chkShell->isChecked()) accessories << QStringLiteral("卡壳");
    if (m_chkRope && m_chkRope->isChecked()) accessories << QStringLiteral("挂绳");
    if (m_chkPhotoPrint && m_chkPhotoPrint->isChecked()) accessories << QStringLiteral("打印照片");
    const int cents = paymentAmountCents(accessories);
    QString amount = QString::number(cents / 100.0, 'f', 2);
    while (amount.endsWith(QLatin1Char('0'))) amount.chop(1);
    if (amount.endsWith(QLatin1Char('.'))) amount.chop(1);
    m_regPaymentPreview->setText(QStringLiteral("需付款：%1 元").arg(amount));

    const bool hasName = m_regNameEdit && !m_regNameEdit->text().trimmed().isEmpty();
    const bool hasPickedPerson = m_regPickedId > 0;
    const bool hasDepartment = m_regDeptCombo
        && !m_regDeptCombo->currentText().trimmed().isEmpty();
    const bool hasClass = m_regClassCombo
        && !m_regClassCombo->currentText().trimmed().isEmpty();
    QStringList missing;
    if (!hasName)
        missing << QStringLiteral("姓名");
    if (!hasPickedPerson)
        missing << QStringLiteral("人员档案（请从候选中选择）");
    if (!hasDepartment)
        missing << QStringLiteral("专业部");
    if (!hasClass)
        missing << QStringLiteral("班级");
    const QString reason = m_regReasonCombo ? m_regReasonCombo->currentData().toString() : QString();
    const bool hasReason = !reason.isEmpty();
    if (!hasReason) missing << QStringLiteral("原因");
    bool newClassComplete = true;
    if (reason == QStringLiteral("更换班级")) {
        const QString originalClass = m_regClassCombo
            ? m_regClassCombo->currentText().trimmed() : QString();
        const QString newClass = m_regNewClassCombo
            ? m_regNewClassCombo->currentText().trimmed() : QString();
        newClassComplete = !newClass.isEmpty() && newClass != originalClass;
        if (newClass.isEmpty()) missing << QStringLiteral("新班级");
        else if (newClass == originalClass) missing << QStringLiteral("与原班级不同的新班级");
    }
    if (reason == QStringLiteral("更改住宿/走读") && m_regPickedId > 0) {
        bool hasOriginalBoarding = false;
        for (const Student &student : std::as_const(m_regMatches)) {
            if (student.id == m_regPickedId
                && (student.boarding == QStringLiteral("走读")
                    || student.boarding == QStringLiteral("住宿"))) {
                hasOriginalBoarding = true;
                break;
            }
        }
        if (!hasOriginalBoarding) missing << QStringLiteral("原走读/住宿信息");
    }
    const bool proofRequired = reasonRequiresProof(reason);
    const bool proofComplete = m_regProofEdit
        && !m_regProofEdit->text().trimmed().isEmpty();
    if (proofRequired && !proofComplete)
        missing << QStringLiteral("证明");

    auto setRequiredState = [](QWidget *field, bool required, bool complete) {
        if (!field) return;
        const QString state = !required ? QString()
                              : complete ? QStringLiteral("complete")
                                         : QStringLiteral("missing");
        field->setProperty("registrationState", required ? state : QStringLiteral("optional"));
        UiKit::setFieldState(field, state);
        if (!required) {
            field->setToolTip(QString());
            return;
        }
        field->setToolTip(complete ? QStringLiteral("必填项：已完成")
                                   : QStringLiteral("必填项：待填写"));
    };
    setRequiredState(m_regDeptCombo, true, hasDepartment);
    setRequiredState(m_regClassCombo, true, hasClass);
    setRequiredState(m_regNameEdit, true, hasName && hasPickedPerson);
    setRequiredState(m_regReasonCombo, true, hasReason);
    setRequiredState(m_regNewClassCombo, reason == QStringLiteral("更换班级"),
                     newClassComplete);
    setRequiredState(m_regProofEdit, proofRequired, proofComplete);

    if (m_regCompletionLabel) {
        if (missing.isEmpty()) {
            m_regCompletionLabel->setText(QStringLiteral("✓ 必填信息已完成，可以登记"));
            UiKit::setTone(m_regCompletionLabel, QStringLiteral("ok"));
        } else {
            m_regCompletionLabel->setText(
                QStringLiteral("还需填写：%1").arg(missing.join(QStringLiteral("、"))));
            UiKit::setTone(m_regCompletionLabel, QStringLiteral("warn"));
        }
    }
    m_submitRegBtn->setEnabled(missing.isEmpty());
    m_submitRegBtn->setToolTip(missing.isEmpty()
        ? QStringLiteral("登记并进入付款流程")
        : QStringLiteral("请补全：%1").arg(missing.join(QStringLiteral("、"))));
}

void MainWindow::updateRegistrationConnectionPlacement()
{
    if (!m_regConnectionGroup || !m_regConnectionHost || !m_settingsConnectionHost)
        return;
    const bool connected = m_netClient && m_netClient->isReady();
    QWidget *destination = connected ? m_settingsConnectionHost : m_regConnectionHost;
    m_regConnectionGroup->setTitle(connected ? QStringLiteral("管理端连接")
                                             : QStringLiteral("连接管理端后开始登记"));
    if (m_regConnectionGroup->parentWidget() != destination) {
        m_regConnectionGroup->setParent(destination);
        if (auto *layout = qobject_cast<QVBoxLayout *>(destination->layout()))
            layout->addWidget(m_regConnectionGroup);
    }
    m_regConnectionGroup->show();
    m_regConnectionHost->setVisible(m_role == 1 && !connected);
    m_settingsConnectionHost->setVisible(m_role == 1 && connected);
}

void MainWindow::showRegistrationSuccess(const QString &name, bool paid, bool online)
{
    if (!m_regSuccessBanner) return;
    const int generation = ++m_regSuccessGeneration;
    const QString state = paid
        ? (online ? QStringLiteral("已付款并提交至管理端")
                  : QStringLiteral("已付款，记录将在联网后自动提交"))
        : (online ? QStringLiteral("待付款登记已发送至管理端")
                  : QStringLiteral("待付款登记已保存，连接后自动同步"));
    m_regSuccessBanner->setText(
        QStringLiteral("✓ 登记成功\n%1（%2）").arg(name, state));
    m_regSuccessBanner->show();
    m_regSuccessBanner->raise();
    QTimer::singleShot(5000, this, [this, generation] {
        if (generation == m_regSuccessGeneration && m_regSuccessBanner)
            m_regSuccessBanner->hide();
    });
}

int MainWindow::paymentAmountCents(const QStringList &accessories) const
{
    int total = m_cardPriceCents;
    if (accessories.contains(QStringLiteral("卡壳"))) total += m_shellPriceCents;
    if (accessories.contains(QStringLiteral("挂绳"))) total += m_ropePriceCents;
    if (accessories.contains(QStringLiteral("打印照片"))) total += m_photoPriceCents;
    return total;
}

int MainWindow::showPaymentDialog(const TaskProto::PrintTask &task)
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("付款确认 - %1").arg(task.name));
    dlg.setMinimumWidth(430);
    auto *layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);

    auto *amount = new QLabel(QStringLiteral("需支付  ¥ %1")
                                  .arg(task.amountCents / 100.0, 0, 'f', 2));
    amount->setAlignment(Qt::AlignCenter);
    UiKit::setRole(amount, QStringLiteral("amount"));
    layout->addWidget(amount);

    QStringList details;
    details << QStringLiteral("卡片 ¥%1").arg(m_cardPriceCents / 100.0, 0, 'f', 2);
    if (task.accessories.contains(QStringLiteral("卡壳")))
        details << QStringLiteral("卡壳 ¥%1").arg(m_shellPriceCents / 100.0, 0, 'f', 2);
    if (task.accessories.contains(QStringLiteral("挂绳")))
        details << QStringLiteral("挂绳 ¥%1").arg(m_ropePriceCents / 100.0, 0, 'f', 2);
    if (task.accessories.contains(QStringLiteral("打印照片")))
        details << QStringLiteral("打印照片 ¥%1").arg(m_photoPriceCents / 100.0, 0, 'f', 2);
    auto *detail = new QLabel(QStringLiteral("%1（%2）\n%3")
                                  .arg(task.name, task.className, details.join(QStringLiteral(" + "))));
    detail->setAlignment(Qt::AlignCenter);
    detail->setWordWrap(true);
    layout->addWidget(detail);

    auto *qrLabel = new QLabel;
    qrLabel->setAlignment(Qt::AlignCenter);
    const QPixmap qr(QStringLiteral(":/resources/payment_qr.png"));
    if (!qr.isNull())
        // 原始二维码为 65×65 模块；260px 可保持每模块 4px，避免非整数缩放破坏识别。
        qrLabel->setPixmap(qr.scaled(260, 260, Qt::KeepAspectRatio, Qt::FastTransformation));
    else
        qrLabel->setText(QStringLiteral("付款码加载失败，请联系管理员"));
    layout->addWidget(qrLabel, 0, Qt::AlignCenter);

    auto *tip = new QLabel(QStringLiteral("扫码后确认状态"));
    tip->setAlignment(Qt::AlignCenter);
    UiKit::setTone(tip, QStringLiteral("muted"));
    layout->addWidget(tip);

    auto *unpaidButton = new QPushButton(QStringLiteral("未付款"));
    auto *paidButton = new QPushButton(QStringLiteral("已付款"));
    layout->addWidget(UiKit::makeDialogFooter(paidButton, unpaidButton));
    UiKit::polishDialog(&dlg);
    connect(paidButton, &QPushButton::clicked, &dlg, [&dlg]{ dlg.done(1); });
    connect(unpaidButton, &QPushButton::clicked, &dlg, [&dlg]{ dlg.done(2); });
    return dlg.exec();
}

bool MainWindow::processRegistrationPayment(TaskProto::PrintTask task, bool resetForm)
{
    task.amountCents = paymentAmountCents(task.accessories);
    const int choice = showPaymentDialog(task);
    if (choice != 1 && choice != 2) return false;

    const QString sourceProofPath = task.proofPath;
    QString proofError;
    if (!prepareRegistrationProof(&task, m_databaseDir, &proofError)) {
        QMessageBox::warning(this, QStringLiteral("证明图片无效"), proofError);
        return false;
    }

    const bool online = m_netClient && m_netClient->isReady();
    task.paid = choice == 1;
    task.status = task.paid
        ? (online ? QStringLiteral("已提交") : QStringLiteral("待打印"))
        : QStringLiteral("待付款");
    QVector<TaskProto::PrintTask> localDuplicates;
    QVector<TaskProto::PrintTask> undoBefore;
    const TaskProto::PrintTask priorSameTask = m_db.printTask(task.taskKey);
    if (!priorSameTask.taskKey.isEmpty()) undoBefore.append(priorSameTask);
    if (task.studentId > 0) {
        for (const TaskProto::PrintTask &existing : m_db.printTasks()) {
            if (existing.studentId == task.studentId && existing.taskKey != task.taskKey
                && existing.status != QStringLiteral("已完成")) {
                localDuplicates.append(existing);
                undoBefore.append(existing);
            }
        }
    }
    if (!m_db.upsertPrintTask(task)) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("登记记录未保存：%1").arg(m_db.lastError()));
        return false;
    }
    if (!sourceProofPath.isEmpty() && sourceProofPath != task.proofPath)
        deleteManagedProofImage(sourceProofPath);
    QVector<TaskProto::PrintTask> removedDuplicates;
    for (const TaskProto::PrintTask &old : std::as_const(localDuplicates))
        if (m_db.deletePrintTask(old.taskKey)) removedDuplicates.append(old);
    m_db.updatePrintTaskStatus(task.taskKey, task.status, task.finishedAt);
    const TaskProto::PrintTask savedTask = m_db.printTask(task.taskKey);
    if (!savedTask.taskKey.isEmpty())
        recordTaskUndo(priorSameTask.taskKey.isEmpty()
                           ? QStringLiteral("新建登记任务")
                           : QStringLiteral("更新登记任务"),
                       undoBefore, {savedTask});
    for (const TaskProto::PrintTask &old : std::as_const(removedDuplicates))
        deleteManagedProofImage(old.proofPath);
    if (online) m_netClient->sendSubmitTask(task);

    refreshRegRecords();
    logOperation(task.paid ? QStringLiteral("付款并提交登记") : QStringLiteral("暂存待付款登记"),
                 QStringLiteral("%1 %2 ¥%3 %4")
                     .arg(task.name, task.className)
                     .arg(task.amountCents / 100.0, 0, 'f', 2)
                     .arg(TaskTableUtils::accessoriesText(task.accessories)));
    if (task.paid) {
        showTempStatus(online ? QStringLiteral("「%1」已付款并发送至管理端").arg(task.name)
                              : QStringLiteral("已确认付款，登记已保存，连接后自动同步"));
    } else {
        showTempStatus(online ? QStringLiteral("待付款登记已发送至管理端")
                              : QStringLiteral("待付款登记已保存，连接后自动同步"));
    }
    showRegistrationSuccess(task.name, task.paid, online);

    if (resetForm) {
        {
            QSignalBlocker blocker(m_regDeptCombo);
            QSignalBlocker editBlocker(m_regDeptCombo->lineEdit());
            m_regDeptCombo->setCurrentIndex(-1);
            m_regDeptCombo->clearEditText();
        }
        {
            QSignalBlocker blocker(m_regClassCombo);
            QSignalBlocker editBlocker(m_regClassCombo->lineEdit());
            m_regClassCombo->setCurrentIndex(-1);
            m_regClassCombo->clearEditText();
        }
        m_regNameEdit->clear();
        m_regRemarkEdit->clear();
        m_regReasonCombo->setCurrentIndex(0);
        m_regGenderCombo->setCurrentIndex(-1);
        if (m_regNewClassCombo) {
            m_regNewClassCombo->setCurrentIndex(-1);
            m_regNewClassCombo->clearEditText();
        }
        m_regProofEdit->clear();
        m_regPickedId = 0;
        m_regMatches.clear();
        applyRegistrationReasonDefaults();
        if (m_regSuggestionList) m_regSuggestionList->clear();
        hideRegSuggestions();
        m_chkShell->setChecked(false);
        m_chkRope->setChecked(false);
        m_chkPhotoPrint->setChecked(false);
        if (QButtonGroup *group = m_regDayRadio->group()) {
            group->setExclusive(false);
            m_regDayRadio->setChecked(false);
            m_regBoardRadio->setChecked(false);
            group->setExclusive(true);
        }
        if (m_regSearchHint) {
            const QString hint = QStringLiteral("已登记“%1”，可继续输入下一位学生").arg(task.name);
            m_regSearchHint->setText(hint);
            m_regSearchHint->setVisible(!hint.isEmpty());
        }
        updateRegistrationFormState();
        m_regNameEdit->setFocus();
    }
    return true;
}

void MainWindow::openPaymentForTask(int row)
{
    auto *item = m_regTable ? m_regTable->item(row, 1) : nullptr;
    if (!item) return;
    TaskProto::PrintTask task = m_db.printTask(item->data(Qt::UserRole).toString());
    if (task.taskKey.isEmpty()) return;
    if (task.paid) {
        showTempStatus(QStringLiteral("该记录已付款，无需重复操作"));
        return;
    }
    processRegistrationPayment(task, false);
}

void MainWindow::onSubmitRegistration()
{
    updateRegistrationFormState();
    if (!m_submitRegBtn->isEnabled()) {
        showTempStatus(m_submitRegBtn->toolTip());
        return;
    }
    const QString name = m_regNameEdit->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先填写姓名"));
        return;
    }
    QString cls = m_regClassCombo->currentText().trimmed();
    if (cls == QStringLiteral("全部班级")
        || cls == QStringLiteral("请选择或输入班级")) cls.clear();
    if (cls.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请选择班级，或直接输入新班级名称"));
        return;
    }

    TaskProto::PrintTask t;
    t.taskKey = TaskProto::newTaskKey();
    t.studentId = m_regPickedId; // 下拉选中的已有学生: 主机按 id 精确定位; 0 则按姓名/班级匹配
    t.name = name;
    t.className = cls;
    // 专业部: 优先下拉选中/手动输入的; 下拉候选带出的同名学生专业部兜底
    t.department = m_regDeptCombo->currentText().trimmed();
    if (t.department == QStringLiteral("全部专业部")
        || t.department == QStringLiteral("请选择或输入专业部"))
        t.department.clear();
    if (t.department.isEmpty()) {
        for (const Student &s : m_regMatches) {
            if (s.name == name && !s.department.isEmpty()) { t.department = s.department; break; }
        }
    }
    t.gender = m_regGenderCombo->currentData().toString();
    t.boarding = m_regBoardRadio->isChecked() ? QStringLiteral("住宿") : QStringLiteral("走读");
    t.accessories << QStringLiteral("卡片");
    if (m_chkShell->isChecked()) t.accessories << QStringLiteral("卡壳");
    if (m_chkRope->isChecked()) t.accessories << QStringLiteral("挂绳");
    if (m_chkPhotoPrint->isChecked()) t.accessories << QStringLiteral("打印照片");
    t.remark = m_regRemarkEdit->text().trimmed();
    t.reason = m_regReasonCombo->currentData().toString();
    if (t.reason.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("请选择原因"),
                                 QStringLiteral("原因是必填项，请选择本次登记原因。"));
        m_regReasonCombo->setFocus();
        return;
    }
    if (t.reason == QStringLiteral("更换班级")) {
        const QString newClass = m_regNewClassCombo
            ? m_regNewClassCombo->currentText().trimmed() : QString();
        if (newClass.isEmpty() || newClass == cls) {
            QMessageBox::information(this, QStringLiteral("新班级无效"),
                                     QStringLiteral("请选择一个与原班级不同的新班级。"));
            if (m_regNewClassCombo) m_regNewClassCombo->setFocus();
            return;
        }
        t.className = newClass;
        const QString newDepartment = m_regClassDepartments.value(newClass);
        if (!newDepartment.isEmpty()) t.department = newDepartment;
    }
    t.proofPath = m_regProofEdit->text().trimmed();
    if (reasonRequiresProof(t.reason)) {
        if (t.proofPath.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("需要证明"),
                                     QStringLiteral("原因为“%1”时，必须选择证明图片。")
                                         .arg(t.reason));
            return;
        }
        if (QImage(t.proofPath).isNull()) {
            QMessageBox::warning(this, QStringLiteral("证明图片无效"),
                                 QStringLiteral("无法读取所选证明图片，请重新选择。"));
            return;
        }
    }
    t.slaveId = m_slaveId;
    t.source = m_slaveName;
    t.submittedAt = TaskProto::nowString();
    processRegistrationPayment(t, true);
}

void MainWindow::onGenerateRegTemplate()
{
    QString def = QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))
                      .filePath(QStringLiteral("登记模板.csv"));
    QString f = QFileDialog::getSaveFileName(this, QStringLiteral("保存登记模板"), def,
                                             QStringLiteral("CSV 模板 (推荐) (*.csv)"));
    if (f.isEmpty()) return;
    QFile file(f);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("无法写入文件"));
        return;
    }
    // UTF-8 BOM: Excel 直接双击打开不乱码
    file.write("\xEF\xBB\xBF");
    QTextStream ts(&file);
    ts.setEncoding(QStringConverter::Utf8);
    ts << QStringLiteral("姓名,班级,专业部,性别,走读/住宿,配件,备注,原因,证明\n");
    ts << QStringLiteral("张三,计算机一班,信息部,男,住宿,\"卡片,卡壳,挂绳,打印照片\",示例备注,损坏或丢失,\n");
    ts << QStringLiteral("李四,计算机二班,信息部,女,走读,卡片,,更换班级,C:/证明/李四.jpg\n");
    file.close();
    logOperation(QStringLiteral("生成登记模板"), f);
    QMessageBox::information(this, QStringLiteral("模板已生成"),
                             QStringLiteral("模板已保存:\n%1\n\n填写说明:\n • 姓名/班级/原因必填\n • 原因可填写：损坏或丢失、更改住宿/走读、更换班级\n • 后两种原因必须填写证明图片路径\n • 走读/住宿填写走读或住宿，留空默认走读\n • 卡片固定包含，配件可填写卡壳、挂绳、打印照片\n • 导入后记录暂存为待付款，双击记录完成付款")
                                 .arg(f));
}

void MainWindow::onImportRegistrations()
{
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("选择登记导入文件"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStringLiteral("表格文件 (*.xlsx *.csv);;Excel 文件 (*.xlsx);;CSV 文本 (*.csv)"));
    if (f.isEmpty()) return;
    QString err;
    const QVector<QStringList> rows = StudentImport::readRows(f, &err);
    if (rows.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("文件为空或无法解析。\n%1").arg(err));
        return;
    }

    const StudentImport::ParsedRows parsed = StudentImport::parseRows(rows);
    const QVector<Student> &list = parsed.students;
    if (list.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("未识别到任何学生数据 (需要至少\"姓名\"列)。\n可用\"生成模板\"获得标准格式。"));
        return;
    }

    int imported = 0;
    int skipped = 0;
    QVector<TaskProto::PrintTask> importedTasks;
    for (const auto &s : list) {
        TaskProto::PrintTask t;
        t.taskKey = TaskProto::newTaskKey();
        t.name = s.name;
        t.className = s.className;
        t.department = s.department;
        t.gender = s.gender;
        t.boarding = !s.boarding.isEmpty() ? s.boarding : QStringLiteral("走读");
        // 卡片固定包含；其他配件按导入列追加。
        t.accessories << QStringLiteral("卡片");
        const QString acc = s.extras.value(QStringLiteral("配件"));
        if (!acc.isEmpty()) {
            for (const QString &a : acc.split(QRegularExpression(QStringLiteral("[,，、/ ]")), Qt::SkipEmptyParts)) {
                QString v = a.trimmed();
                if ((v == QStringLiteral("卡壳") || v == QStringLiteral("挂绳")
                     || v == QStringLiteral("打印照片")) && !t.accessories.contains(v))
                    t.accessories << v;
            }
        }
        t.remark = s.extras.value(QStringLiteral("备注"));
        t.reason = s.extras.value(QStringLiteral("原因")).trimmed();
        t.proofPath = s.extras.value(QStringLiteral("证明")).trimmed();
        if (!t.proofPath.isEmpty() && QFileInfo(t.proofPath).isRelative())
            t.proofPath = QFileInfo(f).dir().filePath(t.proofPath);
        const bool knownReason = t.reason == QStringLiteral("损坏或丢失")
                                 || t.reason == QStringLiteral("更改住宿/走读")
                                 || t.reason == QStringLiteral("更换班级");
        if (!knownReason || (reasonRequiresProof(t.reason)
                             && (t.proofPath.isEmpty() || QImage(t.proofPath).isNull()))) {
            ++skipped;
            continue;
        }
        t.amountCents = paymentAmountCents(t.accessories);
        t.paid = false;
        t.status = QStringLiteral("待付款");
        t.slaveId = m_slaveId;
        t.source = m_slaveName;
        t.submittedAt = TaskProto::nowString();
        if (m_db.upsertPrintTask(t)) {
            ++imported;
            importedTasks.append(m_db.printTask(t.taskKey));
        }
        else ++skipped;
    }

    if (!importedTasks.isEmpty())
        recordTaskUndo(QStringLiteral("导入登记任务"), {}, importedTasks);

    refreshRegRecords();
    logOperation(QStringLiteral("导入登记"),
                 QStringLiteral("文件=%1 待付款=%2 跳过=%3")
                     .arg(QFileInfo(f).fileName()).arg(imported).arg(skipped));
    QMessageBox::information(this, QStringLiteral("导入完成"),
                             QStringLiteral("已导入 %1 名学生并暂存为待付款，跳过 %2 条原因/证明不完整的数据。\n请双击记录逐条确认付款。")
                                 .arg(imported).arg(skipped));
}

void MainWindow::onDeleteRegRecords()
{
    QVector<TaskProto::PrintTask> sel;
    for (int r = 0; r < m_regTable->rowCount(); ++r) {
        auto *it = m_regTable->item(r, 0);
        if (!it || it->checkState() != Qt::Checked) continue;
        TaskProto::PrintTask t = m_db.printTask(it->data(Qt::UserRole).toString());
        if (!t.taskKey.isEmpty()) sel.append(t);
    }
    if (sel.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先勾选记录"));
        return;
    }
    if (!m_deleteTaskPassword.isEmpty()) {
        QString password;
        if (!UiKit::promptText(this, QStringLiteral("验证删除密码"),
                               QStringLiteral("请输入管理端设置的删除密码："),
                               &password, QString(), true))
            return;
        if (password != m_deleteTaskPassword) {
            QMessageBox::warning(this, QStringLiteral("密码错误"),
                                 QStringLiteral("删除密码不正确，未删除任何任务。"));
            return;
        }
    }
    if (QMessageBox::question(this, QStringLiteral("确认"),
                              QStringLiteral("删除 %1 条本机登记记录?").arg(sel.size())) != QMessageBox::Yes)
        return;
    QVector<TaskProto::PrintTask> deleted;
    for (const auto &t : sel)
        if (m_db.deletePrintTask(t.taskKey)) deleted.append(t);
    if (!deleted.isEmpty()) recordTaskUndo(QStringLiteral("删除登记任务"), deleted, {});
    for (const auto &t : std::as_const(deleted)) deleteManagedProofImage(t.proofPath);
    refreshRegRecords();
    logOperation(QStringLiteral("删除登记记录"), QStringLiteral("%1 条").arg(sel.size()));
}

void MainWindow::onResendRegRecords()
{
    if (!m_netClient || !m_netClient->isReady()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                  QStringLiteral("未连接管理端，连接后会自动同步，无需重发"));
        return;
    }
    int n = 0;
    for (int r = 0; r < m_regTable->rowCount(); ++r) {
        auto *it = m_regTable->item(r, 0);
        if (!it || it->checkState() != Qt::Checked) continue;
        TaskProto::PrintTask t = m_db.printTask(it->data(Qt::UserRole).toString());
        if (t.taskKey.isEmpty() || t.status == QStringLiteral("已完成")) continue;
        QString proofError;
        if (!prepareRegistrationProof(&t, m_databaseDir, &proofError)) {
            logOperation(QStringLiteral("重发登记失败"),
                         QStringLiteral("%1：%2").arg(t.name, proofError));
            continue;
        }
        m_netClient->sendSubmitTask(t); // 主机按 task_key 去重
        ++n;
    }
    if (n == 0)
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("没有可重发的登记记录"));
    else {
        logOperation(QStringLiteral("重发登记"), QStringLiteral("%1 条").arg(n));
        showTempStatus(QStringLiteral("已向管理端重发 %1 条记录（按任务号去重）").arg(n));
    }
}

void MainWindow::onConnectToggled()
{
    ensureNetworkObjects();
    if (m_netClient->isReady() || m_netClient->isConnecting()
        || m_netClient->isReconnectScheduled()) {
        m_netClient->disconnectFromServer();
        logOperation(QStringLiteral("手动断开管理端"));
    } else {
        QString host;
        int port = m_slavePort;
        const QString rawInput = m_masterIpCombo ? m_masterIpCombo->currentText() : QString();
        if (!parseRegistrationEndpoint(rawInput, host, port)) {
            showTempStatus(QStringLiteral("请选择嗅探到的管理端或输入 IP:端口"));
            return;
        }
        m_slaveHost = host;
        const bool portChanged = m_slavePort != port;
        m_slavePort = port;
        if (m_masterIpCombo) m_masterIpCombo->setEditText(host);
        if (m_connectionPortLabel) m_connectionPortLabel->setText(QStringLiteral("端口: %1").arg(port));
        if (portChanged && m_networkPortSpin && m_role == 1) m_networkPortSpin->setValue(port);
        saveSettings();
        m_netClient->setServer(m_slaveHost, m_slavePort);
        m_netClient->setIdentity(m_slaveId, m_slaveName);
        m_netClient->connectToServer();
        logOperation(QStringLiteral("连接管理端"),
                     QStringLiteral("%1:%2").arg(m_slaveHost).arg(m_slavePort));
    }
    updateConnectUi();
    updateMasterDiscoveryState();
}

void MainWindow::onClientReadyChanged(bool up)
{
    updateConnectUi();
    updateMasterDiscoveryState();
    if (up) {
        logOperation(QStringLiteral("已连接管理端"),
                     QStringLiteral("%1:%2").arg(m_slaveHost).arg(m_slavePort));
        // 上线三件事: 1) 全量状态同步 2) 拉专业部/班级列表 3) 刷新记录
        m_netClient->sendSyncRequest(localTaskPairs());
        refreshRegDepartments();
        refreshRegClasses(m_regDeptCombo ? m_regDeptCombo->currentText().trimmed() : QString());
        refreshRegRecords();
    } else {
        m_pendingReplies.clear();
        ++m_activeRegSearchId;
        m_regMatches.clear();
        if (m_regSuggestionList) m_regSuggestionList->clear();
        hideRegSuggestions();
        if (m_regSearchHint) {
            const QString hint = QStringLiteral("当前离线：可继续登记，重连后自动同步");
            m_regSearchHint->setText(hint);
            m_regSearchHint->setVisible(!hint.isEmpty());
        }
        logOperation(QStringLiteral("与管理端断开"), QStringLiteral("将自动重连"));
    }
}

void MainWindow::onSlaveMessage(const QJsonObject &msg)
{
    const TaskProto::Type type = TaskProto::messageType(msg);

    if (type == TaskProto::Type::PaymentConfig) {
        applyPaymentConfig(msg);
        logOperation(QStringLiteral("同步收费标准"),
                     QStringLiteral("卡片=%1 卡壳=%2 挂绳=%3 照片=%4")
                         .arg(m_cardPriceCents / 100.0, 0, 'f', 2)
                         .arg(m_shellPriceCents / 100.0, 0, 'f', 2)
                         .arg(m_ropePriceCents / 100.0, 0, 'f', 2)
                         .arg(m_photoPriceCents / 100.0, 0, 'f', 2));
        return;
    }

    // 上线同步回复: 主机侧权威状态落地
    if (type == TaskProto::Type::SyncStatus) {
        bool changed = false;
        for (const auto &v : msg.value(QStringLiteral("updates")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString key = o.value(QStringLiteral("task_key")).toString();
            const QString st = o.value(QStringLiteral("status")).toString();
            if (key.isEmpty()) continue;
            if (o.value(QStringLiteral("paid")).toBool()) {
                auto local = m_db.printTask(key);
                if (!local.taskKey.isEmpty() && !local.paid) {
                    local.paid = true;
                    local.status = st;
                    if (m_db.upsertPrintTask(local)) changed = true;
                }
            }
            if (st == QStringLiteral("已覆盖")) {
                TaskProto::PrintTask old = m_db.printTask(key);
                if (!old.taskKey.isEmpty()) {
                    m_db.deletePrintTask(key);
                    deleteManagedProofImage(old.proofPath);
                    changed = true;
                }
            } else if (st == QStringLiteral("已完成")) {
                m_db.updatePrintTaskStatus(key, st, o.value(QStringLiteral("finished_at")).toString());
                m_db.updatePrintTaskPickup(key, o.value(QStringLiteral("picked_up")).toBool(false),
                                           o.value(QStringLiteral("picked_up_at")).toString());
                changed = true;
            } else if (st == QStringLiteral("待打印")) {
                // 主机已在排队: 本地未发送的记录改为"已提交"
                TaskProto::PrintTask lt = m_db.printTask(key);
                if (!lt.taskKey.isEmpty() && lt.status == QStringLiteral("待打印"))
                    m_db.updatePrintTaskStatus(key, QStringLiteral("已提交"));
            } else if (st == QStringLiteral("resend")) {
                // 主机没有该任务 (如主机重装): 重发完整登记
                TaskProto::PrintTask lt = m_db.printTask(key);
                if (!lt.taskKey.isEmpty() && m_netClient) {
                    QString proofError;
                    if (!prepareRegistrationProof(&lt, m_databaseDir, &proofError)) {
                        logOperation(QStringLiteral("自动重发登记失败"),
                                     QStringLiteral("%1：%2").arg(lt.name, proofError));
                        continue;
                    }
                    m_netClient->sendSubmitTask(lt);
                    if (lt.paid) m_db.updatePrintTaskStatus(key, QStringLiteral("已提交"));
                    changed = true;
                }
            }
        }
        if (changed) refreshRegRecords();
        return;
    }

    // 请求-回复配对 (班级列表 / 学生搜索)
    const int reqId = msg.value(QStringLiteral("id")).toInt();
    if (reqId > 0 && m_pendingReplies.contains(reqId)) {
        auto fn = m_pendingReplies.take(reqId);
        fn(msg);
        return;
    }

    switch (type) {
    case TaskProto::Type::AckTask: {
        const QString key = msg.value(QStringLiteral("task_key")).toString();
        if (msg.value(QStringLiteral("ok")).toBool()) {
            TaskProto::PrintTask lt = m_db.printTask(key);
            const QString status = msg.value(QStringLiteral("status")).toString();
            if (status == QStringLiteral("已覆盖") && !lt.taskKey.isEmpty()) {
                if (m_db.deletePrintTask(key)) deleteManagedProofImage(lt.proofPath);
                refreshRegRecords();
            } else if (!lt.taskKey.isEmpty() && status != QStringLiteral("待付款") && !status.isEmpty()
                       && lt.status != QStringLiteral("已完成")) {
                if (!lt.paid) {
                    lt.paid = true;
                    lt.status = status;
                    m_db.upsertPrintTask(lt);
                }
                m_db.updatePrintTaskStatus(key, status == QStringLiteral("已完成") ? status : QStringLiteral("已提交"));
                refreshRegRecords();
            }
        } else {
            QMessageBox::warning(this, QStringLiteral("管理端拒绝"),
                                 msg.value(QStringLiteral("error")).toString());
        }
        break;
    }
    case TaskProto::Type::TaskStatus: {
        // 主机推送: 打印完成 → 从机自动改为已完成
        const QString key = msg.value(QStringLiteral("task_key")).toString();
        const QString st = msg.value(QStringLiteral("status")).toString();
        if (st == QStringLiteral("已覆盖")) {
            const TaskProto::PrintTask old = m_db.printTask(key);
            if (!old.taskKey.isEmpty()) {
                m_db.deletePrintTask(key);
                deleteManagedProofImage(old.proofPath);
            }
        } else {
            if (msg.value(QStringLiteral("paid")).toBool()) {
                auto task = m_db.printTask(key);
                if (!task.taskKey.isEmpty() && !task.paid) {
                    task.paid = true;
                    task.status = st;
                    m_db.upsertPrintTask(task);
                }
            }
            m_db.updatePrintTaskStatus(key, st, msg.value(QStringLiteral("finished_at")).toString());
            const bool pickedUp = (st == QStringLiteral("已完成")) && msg.value(QStringLiteral("picked_up")).toBool(false);
            m_db.updatePrintTaskPickup(key, pickedUp,
                                       pickedUp ? msg.value(QStringLiteral("picked_up_at")).toString() : QString());
        }
        refreshRegRecords();
        TaskProto::PrintTask lt = m_db.printTask(key);
        const bool pickedUpNow = (st == QStringLiteral("已完成")) && lt.pickedUp;
        logOperation(QStringLiteral("管理端状态推送"),
                     QStringLiteral("%1 → %2").arg(lt.name, pickedUpNow ? QStringLiteral("已取走") : st));
        if (pickedUpNow)
            showTempStatus(QStringLiteral("「%1」已取走").arg(lt.name));
        else if (st == QStringLiteral("已完成"))
            showTempStatus(QStringLiteral("「%1」已打印完成").arg(lt.name));
        break;
    }
    default:
        break;
    }
}

void MainWindow::updateConnectUi()
{
    if (!m_connectBtn) return;
    const bool up = m_netClient && m_netClient->isReady();
    const bool connecting = m_netClient
        && (m_netClient->isConnecting() || m_netClient->isReconnectScheduled());
    m_connectBtn->setText(up ? QStringLiteral("断开连接")
                             : connecting ? QStringLiteral("取消连接")
                                          : QStringLiteral("连接管理端"));
    if (m_masterIpCombo) m_masterIpCombo->setEnabled(!up && !connecting);
    if (m_refreshClassBtn) m_refreshClassBtn->setEnabled(true);
    if (m_regResendBtn) m_regResendBtn->setEnabled(up);
    if (m_submitRegBtn) m_submitRegBtn->setText(QStringLiteral("登记"));

    if (m_connStateLabel) {
        // 与主机监听状态使用同一组颜色和文字风格。
        UiKit::setTone(m_connStateLabel,
                       up ? QStringLiteral("ok")
                          : connecting ? QStringLiteral("warn")
                                       : QStringLiteral("muted"));
    }
    updateRegistrationConnectionPlacement();
    updateStatusBarItems();
}

QVector<QPair<QString, QString>> MainWindow::localTaskPairs() const
{
    QVector<QPair<QString, QString>> out;
    for (const auto &t : m_db.printTasks()) {
        out.append({t.taskKey, t.status});
    }
    return out;
}
