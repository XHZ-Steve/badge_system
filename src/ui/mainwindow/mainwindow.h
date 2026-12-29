#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QVector>
#include <QTimer>
#include <QSet>
#include <QMap>
#include <QHash>
#include <QIcon>
#include <QCache>
#include <QJsonObject>
#include <QPointer>
#include <memory>
#include "dbmanager.h"
#include "badgemaker.h"
#include "taskproto.h"
#include "netserver.h"
#include "netclient.h"

class QTableWidget;
class QTableWidgetItem;
class QComboBox;
class QLineEdit;
class QProcess;
class QPushButton;
class QLabel;
class QSpinBox;
class QDoubleSpinBox;
class QPlainTextEdit;
class QCheckBox;
class QTabWidget;
class QRadioButton;
class QListWidget;
class QFrame;
class QGroupBox;
class QDialog;
class QFileSystemWatcher;
class QFormLayout;
class QMenu;
class QJsonObject;
class QSystemTrayIcon;
class QToolButton;
class QLockFile;
class QKeyEvent;
class AnimatedBadgePreviewLabel;
class BadgeTransformPreview;
class BadgeZoomOverlay;
class CommandPalette;
class OperationLogView;
class ProofUploadServer;
class MobileRegistrationServer;
template <typename T> class QFutureWatcher;

#include <functional>

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    bool startupAllowed() const { return m_startupAllowed; }

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool eventFilter(QObject *obj, QEvent *ev) override; // 表格滑动拖拽勾选

private slots:
    // 人员管理
    void onImport();
    void onImportRoster();
    void onImportPhotos();
    void onRelocatePhotoPaths();
    void onExportPhotoPackage();
    void onAdd();
    void onEdit();
    void onDelete();
    void onBatchDelete();
    void onRefresh();
    void onGenerateTemplate();
    void onCustomSort();
    void onExportExcel();
    void onExportDb();
    void onImportDb();
    void onBackupManager();
    void onRestorePoints();
    void onUndoPersonnel();
    void onRedoPersonnel();

    // 胸卡制作: 筛选
    void onBadgeDeptChanged();
    void onBadgeClassChanged();
    void onBadgeBoardingChanged();
    void onBadgeNameChanged();

    void onExportSingle();
    void onPrint();
    void onBrowsePhotoDir();
    void onLayoutChanged();
    void onBadgeSelectionChanged();
    void autoPreview();
    void onBatchEdit();
    void doAutoPreview();
    void onSaveLayoutPreset();
    void onLoadLayoutPreset();
    void onDeleteLayoutPreset();
    void onExportLayoutCode();
    void onImportLayoutCode();
    void refreshLayoutPresets();

    // 功能联动 + 右键菜单 + 关键字搜索
    void onMakeBadge();                 // 人员管理勾选/选中 -> 胸卡制作页并自动勾选
    void onBadgeSearchChanged();        // 胸卡制作页关键字搜索(防抖触发)
    void onPersonSearchChanged();       // 人员管理页关键字实时搜索(防抖触发)
    void refreshBadgeList();            // 胸卡制作页统一刷新学生列表
    void onTableContextMenu(const QPoint &pos);
    void onBadgeTableContextMenu(const QPoint &pos);
    void locateInPersonnel(int id);     // 胸卡 -> 人员管理 定位学生
    void copyRowsToClipboard(bool fromBadge);
    void openPhotoFolderOfRow();        // 打开当前行学生照片所在文件夹
    void applyBadgeList(const QVector<Student> &list); // 后台搜索结果落地到表格
    void showBadgePreview(const BadgePreviewImage &preview);          // 后台合成结果展示
    void refreshBadgePreviewZoom();                    // 使用已合成图即时更新缩放
    void updateBadgeEditButton();                      // 按勾选人数切换单人/批量编辑
    void prepareFiltersForEditedStudent(const Student &student); // 最小范围放宽筛选并重建候选
    bool applyDatabaseDirectory(const QString &directory, QString *error = nullptr);
    void updateSearchHint();                           // 按数据库额外字段动态更新搜索提示
    void showPhotoHoverPreview(const QString &path, const QPoint &globalPos);
    void hidePhotoHoverPreview();
    void startPhotoHoverLoad();
    void displayPhotoHoverImage(const QString &cacheKey, const QImage &image);
    void positionPhotoHoverPreview(const QPoint &globalPos);
    void updatePhotoHoverTarget(QTableWidgetItem *item, const QPoint &globalPos);
    void setPhotoHoverUnderline(bool underline);
    void captureProofWithCamera();
    QImage captureCameraImage(const QString &title, const QString &acceptText);
    void registerByFace();
    void handleRemoteFaceMatch(const QString &slaveId, const QJsonObject &message);
    void makeBadgeByPhoto();
    Student recognizeCameraPhoto(const QString &database, bool printedPhoto);
    void selectRecognizedBadge(const Student &student);
    void editStudentById(int id, int focusField = -1); // 按 id 打开学生编辑对话框
    void copySelectedCells(QTableWidget *t);           // 复制选中的单元格值(单个或多个)
    void batchEditCells(QTableWidget *t, bool fromBadge); // 批量修改选中单元格值(需同列)
    void fillPersonnelTable(const QVector<Student> &list); // 后台查询结果落地到人员表格
    void applyTheme(int themeMode);         // 0=亮 1=暗 2=跟随系统
    void applyWindowBackdrop(int type);     // 0=无 1=Mica 2=Mica Alt
    void loadSettings();
    void saveSettings();
    void setupSystemTray();
    void applyTraySettings();
    void setupSharedAppearanceSync();
    void syncSharedAppearanceFromDisk();
    void updateRegistrationFullscreenButton();
    bool setAutoStartEnabled(bool enabled, QString *error = nullptr);
    bool acquireRoleInstanceLock(int role);
    bool settingsHaveUnsavedChanges() const;
    void updateSettingsSaveButtonVisibility();
    void restoreSettingsEditors();
    bool confirmPendingSettings();
    void updateRegistrationFormState();
    void updateRegistrationConnectionPlacement();
    void showRegistrationSuccess(const QString &name, bool paid, bool online);

    // ===== 角色 / 网络 (主从机) =====
    void applyRole(int role);            // 0=主机(打印端) 1=从机(登记端)
    bool ensureNetworkObjects();         // 惰性创建网络对象并连接信号
    QString localIpSummary() const;      // 本机非回环 IPv4 摘要
    void updateListenUi();               // 主机监听状态 UI 回显

    // 主机-打印任务页
    void refreshPrintTasks();
    void refreshChangeRequests();
    void updatePendingChangeIndicators(int count);
    void updateTaskTabToolTips();
    void onApproveChangeRequest();
    void onRejectChangeRequest();
    void updateTaskPreview();   // 打印任务页: 当前选中任务的胸卡预览 (复用胸卡制作版面)
    void refreshSlaveList();
    QString slaveDisplayName(const QString &slaveId, const QString &deviceName = QString()) const;
    void openConnectedSlavesDialog();
    void refreshConnectedSlavesDialog();
    QTableWidget *activeTaskListTable() const;
    QVector<TaskProto::PrintTask> checkedPrintTasks(bool onlyPending) const;
    QVector<TaskProto::PrintTask> selectedOrCheckedTasks(QTableWidget *table) const;
    void onListenToggled();
    void onPrintTaskFilterChanged();
    void onPrintSelectedTasks();
    void onMarkTasksFinished();
    void onMarkTasksPickedUp();
    void onUnmarkTasksPickedUp();
    void onRevertTasksToPending();
    void onDeleteTasks();
    void onTaskTableContextMenu(const QPoint &pos);
    void onPickupTableContextMenu(const QPoint &pos);
    void onCompletedTableContextMenu(const QPoint &pos);
    void onRegTaskContextMenu(const QPoint &pos);
    void editPrintTaskStudent(const QString &taskKey, int focusField = -1);
    void locateProofImage(const QString &path);
    void deleteManagedProofImage(const QString &path);
    void onSlaveConnected(const QString &id, const QString &name, const QString &peer);
    void onSlaveDisconnected(const QString &id);
    void onMasterMessage(const QString &slaveId, const QJsonObject &msg);
    void handleMasterSubmit(const QString &slaveId, const QJsonObject &msg);
    void handleMasterSync(const QString &slaveId, const QJsonObject &msg);
    void processNextConflict();          // 冲突确认队列逐个弹窗
    void markTasksFinished(const QVector<TaskProto::PrintTask> &tasks, bool pushSlave);
    void setTasksPickedUp(const QVector<TaskProto::PrintTask> &tasks, bool pickedUp, bool pushSlave);
    void revertTasksToPending(const QVector<TaskProto::PrintTask> &tasks, bool pushSlave);

    // 从机-登记页
    void refreshRegClasses(const QString &department = QString());  // 向主机请求班级列表 (可按专业部过滤)
    void refreshRegDepartments();        // 向主机请求专业部列表
    void refreshRegRecords();
    void onRegNameChanged();             // 姓名搜索防抖触发
    void doRegSearch();
    void onRegStudentPicked(int matchIndex);
    void populateRegSuggestionList();
    void showRegSuggestions();
    void hideRegSuggestions();
    void onSubmitRegistration();
    void onImportRegistrations();
    void onGenerateRegTemplate();
    void onDeleteRegRecords();
    void onResendRegRecords();
    void onConnectToggled();
    void onClientReadyChanged(bool up);
    void onSlaveMessage(const QJsonObject &msg);
    void updateConnectUi();
    void applyRegistrationReasonDefaults();
    QVector<QPair<QString, QString>> localTaskPairs() const; // 本地全部 {task_key,status}
    int paymentAmountCents(const QStringList &accessories) const;
    int showPaymentDialog(const TaskProto::PrintTask &task);
    bool processRegistrationPayment(TaskProto::PrintTask task, bool resetForm);
    void openPaymentForTask(int row);
    QJsonObject paymentConfigMessage() const;
    void applyPaymentConfig(const QJsonObject &msg);

    // 打印公共函数 (onPrint 与打印任务页共用)
    bool sendBadgesToPrinter(const QVector<QImage> &images,
                             const QString &printerName, int copies,
                             qreal offXmm, qreal offYmm, const QSizeF &cardSize, QString *err);

private:
    void buildUi();
    void registerCommands();
    void updateStatusBarItems();
    void scheduleFaceIndex();
    void updateMobileRegistration();
    QJsonObject remotePricesJson() const;
    QJsonObject handleRemoteRegistration(const QJsonObject &fields, const QString &source, int *statusCode = nullptr);
    void confirmPendingPayment();
    void refreshPendingPayments();
    QTableWidget *m_pendingPaymentTable = nullptr;
    MobileRegistrationServer *m_mobileRegistration = nullptr;
    QByteArray m_registrationSecret;
    QProcess *m_faceIndexProcess = nullptr;
    bool m_faceIndexPending = false;
    bool m_remoteFaceBusy = false;
    void buildPersonnelPage();
    void buildBadgePage();
    void buildPrintTaskPage();
    void buildRegistrationPage();
    void buildSettingsPage();
    static QString defaultDatabaseDirectory();
    void refreshFilters();
    void loadBadgePreview(const Student &s);
    void updateStatus();
    void updateTabStatus();  // 按当前选项卡显示常驻状态栏信息(勾选数实时统计)
    void showTempStatus(const QString &msg); // 临时提示, 3秒后自动恢复常驻信息
    void showPrintSettingsSaveResult(bool success);
    bool m_reportDataRefresh = false;
    void logOperation(const QString &op, const QString &detail = QString());
    QVector<Student> selectedBadgeStudents() const;
    Student currentSelectedStudent() const;
    QString m_boardingFilter() const; // 根据复选框返回""=全部, "走读", "住宿"
    // 上次使用的版面预设记忆
    QString readLastLayoutPreset() const;
    void ensureScheduledDatabaseBackup();
    void writeLastLayoutPreset(const QString &name) const;
    QJsonObject currentLayoutSettings(const QString &name = QString()) const;
    bool applyLayoutSettings(const QJsonObject &settings, QString *error = nullptr);
    void restoreWorkingLayout();
    void recordLayoutChange();
    void syncCardSizeControls(const QSizeF &size, bool custom);
    void applyContextUndo(bool redo);
    void saveWorkingLayout();
    QJsonObject m_layoutSnapshot;
    QVector<QJsonObject> m_layoutUndo;
    QVector<QJsonObject> m_layoutRedo;
    QTimer m_layoutSaveTimer;
    bool m_layoutSavePending = false;
    void recordTaskUndo(const QString &label,
                        const QVector<TaskProto::PrintTask> &before,
                        const QVector<TaskProto::PrintTask> &after,
                        bool includesPersonHistory = false);
    bool applyTaskUndoState(const QVector<TaskProto::PrintTask> &target,
                            const QVector<TaskProto::PrintTask> &opposite,
                            const QMap<QString, QByteArray> &proofData);
    qint64 currentPersonHistoryTime(bool *canUndo = nullptr) const;
    void refreshAfterLocalUndo();
    void invalidatePersonCoupledTaskUndo();

    DbManager m_db;
    BadgeMaker m_maker;

    // 跨功能联动
    QTabWidget *m_tabs = nullptr;
    CommandPalette *m_commandPalette = nullptr;
    QToolButton *m_statusNetBtn = nullptr;
    QToolButton *m_statusRoleBtn = nullptr;
    QToolButton *m_statusCmdBtn = nullptr;
    QLineEdit *m_settingsSearchEdit = nullptr;
    QPushButton *m_makeBadgeBtn = nullptr;   // Tab1 "制作胸卡" 联动按钮
    QLineEdit *m_badgeSearchEdit = nullptr;  // Tab2 关键字模糊搜索框
    QTimer m_badgeSearchTimer;               // Tab2 搜索防抖
    QTimer m_personSearchTimer;              // Tab1 搜索实时化防抖

    // 后台线程搜索/预览: 代数计数器用于丢弃过期结果
    int m_searchGeneration = 0;
    int m_previewGeneration = 0;
    int m_personGeneration = 0; // 人员管理页后台查询代数
    int m_filterGeneration = 0; // Tab2 筛选下拉级联后台查询代数
    int m_editFocusField = -1;  // 双击编辑时自动聚焦的字段(人员表列号, -1=不聚焦)
    QSet<QString> m_pendingBadgeNames; // 人员→胸卡联动: 待勾选学生姓名(按姓名匹配, 比 id 更可靠)
    int m_pendingPhotoBadgeId = 0;
    int m_pendingBadgeFocusId = 0;      // 编辑后异步刷新完成时定位的学生 ID

    struct TaskUndoCommand {
        QString label;
        QVector<TaskProto::PrintTask> before;
        QVector<TaskProto::PrintTask> after;
        QMap<QString, QByteArray> proofData;
        qint64 timestamp = 0;
        bool includesPersonHistory = false;
    };
    QVector<TaskUndoCommand> m_taskUndoStack;
    QVector<TaskUndoCommand> m_taskRedoStack;
    QVector<int> m_redoDomainOrder; // 0=人员时间线, 1=本地任务命令

    // 设置项
    int m_themeMode = 2;     // 0=亮色 1=暗色 2=跟随系统
    int m_backdropType = 0;  // 0=无 1=Mica 2=Mica Alt 3=Acrylic 4=Tabbed 5=自动
    int m_animationLevel = 0; // 0=完全动画 1=更少动画 2=关闭动画
    QComboBox *m_themeCombo = nullptr;
    QComboBox *m_backdropCombo = nullptr;
    QComboBox *m_animationCombo = nullptr;
    QFormLayout *m_settingsNetworkForm = nullptr;
    QList<QMenu *> m_managementMenus;
    QFileSystemWatcher *m_settingsWatcher = nullptr;
    QTimer m_settingsReloadTimer;
    qint64 m_suppressSettingsSyncUntilMs = 0;
    QString m_databaseDir;   // 自定义数据库目录；按角色存放 students.db / slave.db
    QLineEdit *m_databaseDirEdit = nullptr;
    int m_backupIntervalHours = 6;
    int m_backupMaxSizeMb = 200;
    QSpinBox *m_backupIntervalSpin = nullptr;
    QSpinBox *m_backupMaxSizeSpin = nullptr;
    bool m_trayEnabled = true;
    bool m_closeToTray = true;
    bool m_autoStart = false;
    bool m_forceQuit = false;
    bool m_startedFromAutoStart = false;
    bool m_trayHintShown = false;
    QCheckBox *m_trayEnabledCheck = nullptr;
    QCheckBox *m_closeToTrayCheck = nullptr;
    QCheckBox *m_autoStartCheck = nullptr;
    QSystemTrayIcon *m_trayIcon = nullptr;
    QIcon m_baseApplicationIcon;
    int m_lastPendingChangeCount = 0;
    int m_lastNotifiedPendingChangeCount = 0;
    QSpinBox *m_networkPortSpin = nullptr;
    QPushButton *m_applySettingsBtn = nullptr;
    int m_tabIndexSettings = -1;
    int m_lastTabIndex = 0;
    bool m_settingsTabChangeGuard = false;
    bool m_startupAllowed = true;
    bool m_instanceGuardEnabled = true;
    int m_lockedRole = -1;
    std::unique_ptr<QLockFile> m_roleInstanceLock;

    // 表格滑动拖拽勾选状态 (向下勾选 / 向上取消)
    bool m_dragCheckActive = false;
    int m_dragCheckStartRow = -1;
    int m_dragCheckLastRow = -1;
    int m_dragCheckPrevDir = 0; // 0=未定 1=向下 2=向上
    int m_personCheckAnchorRow = -1;
    bool m_dragCheckPreserveBaseline = false;
    Qt::CheckState m_dragCheckTargetState = Qt::Checked;
    QVector<Qt::CheckState> m_dragCheckBaseline;
    QTableWidget *m_dragCheckTable = nullptr;

    // Tab1: 人员管理
    QComboBox *m_deptCombo = nullptr;
    QComboBox *m_genderCombo = nullptr;
    QComboBox *m_boardingCombo = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_importBtn = nullptr;
    QPushButton *m_addBtn = nullptr;
    QPushButton *m_editBtn = nullptr;
    QPushButton *m_delBtn = nullptr;
    QPushButton *m_batchDelBtn = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_genTemplateBtn = nullptr;
    QPushButton *m_sortBtn = nullptr;
    QPushButton *m_exportDbBtn = nullptr;
    QPushButton *m_importDbBtn = nullptr;
    QString m_dbPath; // 记录当前数据库路径, 导入后重新打开用
    QTableWidget *m_table = nullptr;
    QLabel *m_photoHoverPreview = nullptr;
    QString m_photoHoverPath;
    int m_photoHoverWidth = 260;
    QCache<QString, QImage> m_photoHoverCache;
    QTimer m_photoHoverLoadTimer;
    QFutureWatcher<QImage> *m_photoHoverLoadWatcher = nullptr;
    QString m_photoHoverRequestedKey;
    QString m_photoHoverLoadingKey;
    QString m_photoHoverRenderedKey;
    QTableWidgetItem *m_hoveredPhotoItem = nullptr;
    QPoint m_photoHoverGlobalPos;
    QTimer m_photoHoverHintTimer;

    // Tab2: 胸卡制作 - 筛选器
    QComboBox *m_badgeDeptCombo = nullptr;
    QComboBox *m_badgeClassCombo = nullptr;
    QComboBox *m_badgeNameCombo = nullptr;
    QCheckBox *m_chkDay = nullptr;
    QCheckBox *m_chkBoard = nullptr;
    QLineEdit *m_photoDirEdit = nullptr;
    QPushButton *m_browsePhotoBtn = nullptr;
    QTableWidget *m_badgeTable = nullptr;
    QPushButton *m_selectAllBadge = nullptr;
    QPushButton *m_clearBadge = nullptr;
    QPushButton *m_exportSelectedBtn = nullptr;
    QPushButton *m_printBtn = nullptr;
    BadgeTransformPreview *m_badgePreview = nullptr;
    BadgeZoomOverlay *m_badgeZoomOverlay = nullptr;
    int m_badgePreviewZoom = 100;
    QImage m_badgePreviewSource;

    // 版面设置
    QSpinBox *m_photoXEdit = nullptr;
    QSpinBox *m_photoYEdit = nullptr;
    QSpinBox *m_photoWEdit = nullptr;
    QSpinBox *m_photoHEdit = nullptr;
    QSpinBox *m_deptXEdit = nullptr;
    QSpinBox *m_deptYEdit = nullptr;
    QSpinBox *m_classXEdit = nullptr;
    QSpinBox *m_classYEdit = nullptr;
    QSpinBox *m_nameXEdit = nullptr;
    QSpinBox *m_nameYEdit = nullptr;
    QSpinBox *m_nameSizeEdit = nullptr;
    QSpinBox *m_deptSizeEdit = nullptr;
    QSpinBox *m_classSizeEdit = nullptr;
    QComboBox *m_layoutPresetCombo = nullptr;
    QComboBox *m_cardSizeCombo = nullptr;
    QDoubleSpinBox *m_cardWidthEdit = nullptr;
    QDoubleSpinBox *m_cardHeightEdit = nullptr;
    QComboBox *m_bgModeCombo = nullptr; // 版面预览背景: 0自适应 1空白 2走读 3住宿

    QPushButton *m_batchEditBtn = nullptr;

    // Tab3: 操作日志
    OperationLogView *m_logView = nullptr;

    QTimer m_previewTimer;
    QTimer m_statusResetTimer; // 临时状态栏提示结束后恢复常驻信息

    // ===== 角色 / 网络 (主从机) =====
    int m_role = 0;              // 0=主机(打印端) 1=从机(登记端)
    int m_masterPort = 17777;    // 主机监听端口
    QString m_slaveHost;         // 从机要连接的主机 IP
    int m_slavePort = 17777;
    QString m_slaveId;           // 从机稳定标识 (settings.json 持久化)
    QString m_slaveName;         // 从机显示名 (主机名)
    NetServer *m_netServer = nullptr;
    NetClient *m_netClient = nullptr;
    MasterDiscoveryClient *m_masterDiscovery = nullptr;
    ProofUploadServer *m_proofUploadServer = nullptr;
    QHash<QString, QPointer<QDialog>> m_masterConfirmDialogs;
    QPointer<QDialog> m_clientConfirmDialog;
    void updateMasterDiscoveryState();
    void refreshDiscoveredMasters(const QVector<DiscoveredMaster> &masters);
    void showMasterConfirmDialog(const QString &pendingId, const QString &slaveId,
                                 const QString &slaveName, const QString &peer,
                                 const QString &code);
    void showClientConfirmDialog(const QString &code, const QString &masterName);
    void closeClientConfirmDialog();
    int m_netReqId = 0;
    QMap<int, std::function<void(const QJsonObject&)>> m_pendingReplies; // 请求id → 回复处理

    // 冲突确认队列 (主机): type 1=无此人 2=同名多候选
    struct ConflictItem {
        int type = -1;
        TaskProto::PrintTask task;
        QVector<Student> candidates;
    };
    QVector<ConflictItem> m_conflictQueue;
    bool m_conflictDialogOpen = false;

    // 主机: 打印任务页 (Tab 索引 2)
    QWidget *m_taskPage = nullptr;
    int m_tabIndexTask = -1;
    QLabel *m_localIpLabel = nullptr;
    QPushButton *m_listenBtn = nullptr;
    QLabel *m_serverStateLabel = nullptr;
    QPushButton *m_connectedSlavesBtn = nullptr;
    QPointer<QDialog> m_connectedSlavesDialog;
    QTableWidget *m_connectedSlavesTable = nullptr;
    QLabel *m_connectedSlavesEmptyLabel = nullptr;
    QMap<QString, QString> m_slaveAliases;
    QPushButton *m_btnBoardingAll = nullptr;
    QPushButton *m_btnBoardingDay = nullptr;
    QPushButton *m_btnBoardingBoard = nullptr;
    QLabel *m_taskStatusLabel = nullptr;
    QComboBox *m_taskStatusCombo = nullptr;
    QComboBox *m_taskReasonCombo = nullptr;
    QLineEdit *m_taskSearchEdit = nullptr;
    QTableWidget *m_taskTable = nullptr;
    QTableWidget *m_pickupTable = nullptr;
    QTableWidget *m_completedTable = nullptr;
    QTabWidget *m_taskListsTabs = nullptr;
    QLabel *m_taskTabDot = nullptr;
    QTableWidget *m_changeRequestTable = nullptr;
    QLabel *m_changeRequestBadge = nullptr;
    QPushButton *m_approveChangeBtn = nullptr;
    QPushButton *m_rejectChangeBtn = nullptr;
    AnimatedBadgePreviewLabel *m_taskPreviewLabel = nullptr;   // 打印任务页右侧胸卡预览 (复用胸卡制作版面)
    QPushButton *m_printTasksBtn = nullptr;
    QPushButton *m_selAllBtn = nullptr;
    QPushButton *m_selNoneBtn = nullptr;
    QPushButton *m_markDoneBtn = nullptr;
    QPushButton *m_markPickedUpBtn = nullptr;
    QPushButton *m_revertToMakeBtn = nullptr;
    QPushButton *m_unmarkPickedUpBtn = nullptr;
    QPushButton *m_delTaskBtn = nullptr;

    // 从机: 登记页 (Tab 索引 3)
    QWidget *m_regPage = nullptr;
    int m_tabIndexReg = -1;
    QWidget *m_regRecordsPage = nullptr;
    int m_tabIndexRegRecords = -1;
    QWidget *m_regConnectionHost = nullptr;
    QWidget *m_settingsConnectionHost = nullptr;
    QGroupBox *m_regConnectionGroup = nullptr;
    QLabel *m_regCompletionLabel = nullptr;
    QLabel *m_regSuccessBanner = nullptr;
    QPushButton *m_regFullscreenBtn = nullptr;
    int m_regSuccessGeneration = 0;
    QComboBox *m_regDeptCombo = nullptr;
    QComboBox *m_regClassCombo = nullptr;
    QComboBox *m_regNewClassCombo = nullptr;
    QWidget *m_regNewClassRow = nullptr;
    QLabel *m_regNewClassLabel = nullptr;
    QLineEdit *m_regNameEdit = nullptr;
    QFrame *m_regSuggestionPopup = nullptr;
    QListWidget *m_regSuggestionList = nullptr;
    QLabel *m_regSearchHint = nullptr;
    QLabel *m_regRecordSummary = nullptr;
    QVector<Student> m_regMatches;       // 最近一次 students_reply 候选
    QMap<QString, QString> m_regClassDepartments; // 精确班级→专业部映射
    int m_activeRegSearchId = 0;          // 仅接受最新姓名查询的回复, 防止网络乱序
    int m_activeRegClassesId = 0;         // 仅接受最新班级列表回复，避免快速切换专业部时旧结果覆盖
    int m_regPickedId = 0;               // 下拉选中的主机库学生 id (0=未选中, 主机按姓名/班级匹配)
    QComboBox *m_regGenderCombo = nullptr;
    QRadioButton *m_regDayRadio = nullptr;
    QRadioButton *m_regBoardRadio = nullptr;
    QCheckBox *m_chkShell = nullptr;
    QCheckBox *m_chkRope = nullptr;
    QCheckBox *m_chkPhotoPrint = nullptr;
    QLineEdit *m_regRemarkEdit = nullptr;
    QComboBox *m_regReasonCombo = nullptr;
    QLineEdit *m_regProofEdit = nullptr;
    QPushButton *m_regProofButton = nullptr;
    QPushButton *m_regCameraButton = nullptr;
    QWidget *m_regProofRow = nullptr;
    QLabel *m_regProofLabel = nullptr;
    QPushButton *m_submitRegBtn = nullptr;
    QLabel *m_regPaymentPreview = nullptr;
    QPushButton *m_regImportBtn = nullptr;
    QPushButton *m_regTemplateBtn = nullptr;
    QPushButton *m_regResendBtn = nullptr;
    QPushButton *m_regDelBtn = nullptr;
    QPushButton *m_refreshClassBtn = nullptr;
    QTableWidget *m_regTable = nullptr;
    QComboBox *m_masterIpCombo = nullptr;
    QLabel *m_connectionPortLabel = nullptr;
    QPushButton *m_connectBtn = nullptr;
    QLabel *m_connStateLabel = nullptr;
    QLabel *m_proofUploadStateLabel = nullptr;

    int m_cardPriceCents = 500;
    int m_shellPriceCents = 300;
    int m_ropePriceCents = 200;
    int m_photoPriceCents = 500;
    bool m_requireClientConfirm = false;
    QString m_deleteTaskPassword;

    QTimer m_regSearchTimer; // 姓名搜索防抖

    // 设置页: 角色切换与自适应排版
    std::function<void()> m_relayoutSettings;
    QComboBox *m_roleCombo = nullptr;
    QGroupBox *m_paymentSettingsGroup = nullptr;
    QDoubleSpinBox *m_cardPriceSpin = nullptr;
    QDoubleSpinBox *m_shellPriceSpin = nullptr;
    QDoubleSpinBox *m_ropePriceSpin = nullptr;
    QDoubleSpinBox *m_photoPriceSpin = nullptr;
    QCheckBox *m_requireClientConfirmCheck = nullptr;
    QLineEdit *m_deleteTaskPasswordEdit = nullptr;
};

#endif
