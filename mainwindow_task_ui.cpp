#include "mainwindow.h"
#include "registrationqrlink.h"
#include "tableheaderbehavior.h"
#include "tablestatusdelegate.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTabBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

void MainWindow::buildPrintTaskPage()
{
    // ======================= TAB3 打印任务 (主机) =======================
    {
        m_taskPage = new QWidget;
        auto *root = new QVBoxLayout(m_taskPage);
        root->setContentsMargins(6, 6, 6, 6);

        // --- 顶部: 监听 + 本机IP + 已连接从机 (端口固定 17777) ---
        auto *connGrp = new QGroupBox(QStringLiteral("登记端连接"));
        auto *connL = new QHBoxLayout(connGrp);
        m_listenBtn = new QPushButton(QStringLiteral("开始监听"));
        connL->addWidget(m_listenBtn);
        m_serverStateLabel = new QLabel(QStringLiteral("● 未监听"));
        connL->addWidget(m_serverStateLabel);
        connL->addSpacing(16);
        connL->addWidget(new QLabel(QStringLiteral("登记端连接地址")));
        m_localIpLabel = new QLabel(QStringLiteral("-"));
        m_localIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *addressTimer = new QTimer(connGrp);
        connect(addressTimer, &QTimer::timeout, this, [this] {
            if (m_role == 0 && m_localIpLabel->isVisible()) m_localIpLabel->setText(localIpSummary());
        });
        addressTimer->start(3000);
        connL->addWidget(m_localIpLabel, 1);
        connL->addWidget(new QLabel(QStringLiteral("已连接登记端:")));
        m_slaveList = new QListWidget;
        m_slaveList->setFixedSize(240, 56);
        connL->addWidget(m_slaveList);
        root->addWidget(connGrp);
        m_webRegistrationLink = new RegistrationQrLink;
        connect(m_webRegistrationLink, &RegistrationQrLink::operationStatus, this, &MainWindow::showTempStatus);
        root->addWidget(m_webRegistrationLink);

        // --- 筛选行: 走读/住宿三态切换 + 状态 + 关键字 ---
        auto *filterRow = new QHBoxLayout;
        filterRow->addWidget(new QLabel(QStringLiteral("走读/住宿:")));
        auto *boardingGroup = new QButtonGroup(this);
        m_btnBoardingAll = new QPushButton(QStringLiteral("全部"));
        m_btnBoardingDay = new QPushButton(QStringLiteral("走读"));
        m_btnBoardingBoard = new QPushButton(QStringLiteral("住宿"));
        for (auto *b : {m_btnBoardingAll, m_btnBoardingDay, m_btnBoardingBoard}) {
            b->setCheckable(true);
            boardingGroup->addButton(b);
        }
        m_btnBoardingAll->setChecked(true);
        filterRow->addWidget(m_btnBoardingAll);
        filterRow->addWidget(m_btnBoardingDay);
        filterRow->addWidget(m_btnBoardingBoard);
        filterRow->addSpacing(12);
        filterRow->addWidget(new QLabel(QStringLiteral("状态:")));
        m_taskStatusCombo = new QComboBox;
        m_taskStatusCombo->addItem(QStringLiteral("全部"), QString());
        m_taskStatusCombo->addItem(QStringLiteral("待打印"), QStringLiteral("待打印"));
        m_taskStatusCombo->addItem(QStringLiteral("已完成"), QStringLiteral("已完成"));
        m_taskStatusCombo->addItem(QStringLiteral("待关联"), QStringLiteral("待关联"));
        m_taskStatusCombo->addItem(QStringLiteral("审核驳回"), QStringLiteral("审核驳回"));
        filterRow->addWidget(m_taskStatusCombo);
        filterRow->addSpacing(8);
        filterRow->addWidget(new QLabel(QStringLiteral("原因:")));
        m_taskReasonCombo = new QComboBox;
        m_taskReasonCombo->addItem(QStringLiteral("全部原因"), QString());
        m_taskReasonCombo->addItem(QStringLiteral("损坏或丢失"), QStringLiteral("损坏或丢失"));
        m_taskReasonCombo->addItem(QStringLiteral("更改住宿/走读"), QStringLiteral("更改住宿/走读"));
        m_taskReasonCombo->addItem(QStringLiteral("更换班级"), QStringLiteral("更换班级"));
        filterRow->addWidget(m_taskReasonCombo);
        filterRow->addWidget(new QLabel(QStringLiteral("搜索:")));
        m_taskSearchEdit = new QLineEdit;
        m_taskSearchEdit->setPlaceholderText(QStringLiteral("姓名、班级或来源登记端关键字"));
        m_taskSearchEdit->setClearButtonEnabled(true);
        filterRow->addWidget(m_taskSearchEdit, 1);
        root->addLayout(filterRow);

        // --- 中间: 左侧任务表 + 右侧胸卡预览 ---
        auto *midSplit = new QSplitter(Qt::Horizontal);
        midSplit->setChildrenCollapsible(false);
        midSplit->setHandleWidth(7);

        // 左侧任务表
        m_taskTable = new QTableWidget(0, 13);
        preserveTableStatusOnSelection(m_taskTable);
        m_taskTable->setHorizontalHeaderLabels({
            QStringLiteral("勾选"), QStringLiteral("姓名"), QStringLiteral("班级"),
            QStringLiteral("专业部"), QStringLiteral("走读/住宿"), QStringLiteral("配件"),
            QStringLiteral("是否付款"), QStringLiteral("备注"), QStringLiteral("原因"),
            QStringLiteral("证明"), QStringLiteral("来源登记端"),
            QStringLiteral("状态"), QStringLiteral("提交时间")
        });
        m_taskTable->verticalHeader()->setVisible(false);
        m_taskTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_taskTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_taskTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_taskTable->setContextMenuPolicy(Qt::CustomContextMenu);
        auto *taskHeader = m_taskTable->horizontalHeader();
        taskHeader->setSectionResizeMode(QHeaderView::Interactive);
        taskHeader->setMinimumSectionSize(40);
        taskHeader->setStretchLastSection(true);
        const int taskWidths[] = {44, 90, 115, 120, 82, 130, 75, 140, 105, 150, 105, 80, 135};
        for (int column = 0; column < m_taskTable->columnCount(); ++column)
            m_taskTable->setColumnWidth(column, taskWidths[column]);
        // 与登记端记录表保持相同的信息阅读顺序；“来源登记端”是管理端独有列，置于末尾。
        const QList<int> taskVisualOrder = {
            0, 1, 3, 2, 4, 5, 8, 9, 11, 6, 12, 7, 10
        };
        for (int visualIndex = 0; visualIndex < taskVisualOrder.size(); ++visualIndex) {
            const int currentVisualIndex = taskHeader->visualIndex(taskVisualOrder.at(visualIndex));
            if (currentVisualIndex != visualIndex)
                taskHeader->moveSection(currentVisualIndex, visualIndex);
        }
        m_taskTable->setAlternatingRowColors(true);
        m_taskTable->setSortingEnabled(true);
        m_taskTable->horizontalHeader()->setSectionsClickable(true);
        m_taskTable->horizontalHeader()->setSortIndicatorShown(true);
        m_taskTable->sortItems(12, Qt::DescendingOrder);
        enableCheckableHeaderToggle(m_taskTable);
        m_taskTable->viewport()->installEventFilter(this);
        m_taskTable->viewport()->setMouseTracking(true);
        m_taskListsTabs = new QTabWidget;
        auto *printListPage = new QWidget;
        auto *printListLayout = new QVBoxLayout(printListPage);
        printListLayout->setContentsMargins(0, 0, 0, 0);
        printListLayout->addWidget(m_taskTable);
        m_taskListsTabs->addTab(printListPage, QStringLiteral("待制作列表"));

        auto *changePage = new QWidget;
        auto *changeLayout = new QVBoxLayout(changePage);
        changeLayout->setContentsMargins(0, 0, 0, 0);
        m_changeRequestTable = new QTableWidget(0, 9);
        preserveTableStatusOnSelection(m_changeRequestTable);
        m_changeRequestTable->setHorizontalHeaderLabels({
            QStringLiteral("姓名"), QStringLiteral("变更类型"), QStringLiteral("当前值"),
            QStringLiteral("申请值"), QStringLiteral("专业部"), QStringLiteral("班级"),
            QStringLiteral("来源登记端"), QStringLiteral("提交时间"), QStringLiteral("证明")
        });
        m_changeRequestTable->verticalHeader()->setVisible(false);
        m_changeRequestTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_changeRequestTable->setSelectionMode(QAbstractItemView::SingleSelection);
        m_changeRequestTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_changeRequestTable->setAlternatingRowColors(true);
        m_changeRequestTable->viewport()->installEventFilter(this);
        m_changeRequestTable->viewport()->setMouseTracking(true);
        m_changeRequestTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_changeRequestTable->horizontalHeader()->setStretchLastSection(true);
        const int changeWidths[] = {90, 130, 230, 230, 125, 125, 110, 145, 140};
        for (int column = 0; column < m_changeRequestTable->columnCount(); ++column)
            m_changeRequestTable->setColumnWidth(column, changeWidths[column]);
        changeLayout->addWidget(m_changeRequestTable, 1);
        auto *changeActions = new QHBoxLayout;
        m_approveChangeBtn = new QPushButton(QStringLiteral("批准变更"));
        m_approveChangeBtn->setStyleSheet(QStringLiteral(
            "font-weight:bold;color:#fff;background:#2f7cd6;padding:5px 20px;border-radius:3px;"));
        m_rejectChangeBtn = new QPushButton(QStringLiteral("驳回变更"));
        changeActions->addWidget(m_approveChangeBtn);
        changeActions->addWidget(m_rejectChangeBtn);
        changeActions->addStretch(1);
        changeLayout->addLayout(changeActions);
        const int changeTabIndex = m_taskListsTabs->addTab(
            changePage, QStringLiteral("改动待审核列表"));
        m_changeRequestBadge = new QLabel;
        m_changeRequestBadge->setAlignment(Qt::AlignCenter);
        m_changeRequestBadge->setMinimumSize(15, 15);
        m_changeRequestBadge->setMaximumHeight(15);
        m_changeRequestBadge->setStyleSheet(QStringLiteral(
            "QLabel{color:white;background:#e5484d;border-radius:7px;"
            "font-size:9px;font-weight:700;padding:0 3px;}"));
        m_changeRequestBadge->hide();
        m_taskListsTabs->tabBar()->setTabButton(
            changeTabIndex, QTabBar::RightSide, m_changeRequestBadge);
        auto *paymentPage = new QWidget;
        auto *paymentLayout = new QVBoxLayout(paymentPage);
        m_pendingPaymentTable = new QTableWidget(0, 8);
        m_pendingPaymentTable->setHorizontalHeaderLabels({QStringLiteral("姓名"), QStringLiteral("班级"),
            QStringLiteral("原因"), QStringLiteral("配件"), QStringLiteral("应收"),
            QStringLiteral("来源"), QStringLiteral("提交时间"), QStringLiteral("证明")});
        m_pendingPaymentTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_pendingPaymentTable->setSelectionMode(QAbstractItemView::SingleSelection);
        m_pendingPaymentTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_pendingPaymentTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        paymentLayout->addWidget(m_pendingPaymentTable);
        auto *webPayment = new QPushButton(QStringLiteral("确认付款"));
        paymentLayout->addWidget(webPayment, 0, Qt::AlignRight);
        connect(webPayment, &QPushButton::clicked, this, &MainWindow::confirmWebRegistrationPayment);
        connect(m_pendingPaymentTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
            if (column == 7) {
                if (const auto *item = m_pendingPaymentTable->item(row, column))
                    locateProofImage(item->data(Qt::UserRole).toString());
            } else confirmWebRegistrationPayment();
        });
        m_taskListsTabs->insertTab(1, paymentPage, QStringLiteral("待付款列表"));
        midSplit->addWidget(m_taskListsTabs);

        // 右侧胸卡预览 (使用与胸卡制作页相同的版面方案 m_maker)
        auto *previewPanel = new QWidget;
        auto *prevCol = new QVBoxLayout(previewPanel);
        prevCol->setContentsMargins(0, 0, 0, 0);
        prevCol->setSpacing(4);
        m_taskPreviewLabel = new QLabel;
        m_taskPreviewLabel->setAlignment(Qt::AlignCenter);
        m_taskPreviewLabel->setMinimumWidth(300);
        m_taskPreviewLabel->setStyleSheet(QStringLiteral("QLabel { background-color: #444; color:#aaa; }"));
        m_taskPreviewLabel->setText(QStringLiteral("选中左侧任务行查看胸卡预览"));
        auto *prevScroll = new QScrollArea;
        prevScroll->setWidget(m_taskPreviewLabel);
        prevScroll->setWidgetResizable(false);
        prevScroll->setAlignment(Qt::AlignCenter);
        prevCol->addWidget(prevScroll, 1);
        midSplit->addWidget(previewPanel);
        midSplit->setStretchFactor(0, 3);
        midSplit->setStretchFactor(1, 2);
        midSplit->setSizes({720, 480});

        root->addWidget(midSplit, 1);

        // --- 按钮行 ---
        auto *taskActionsWidget = new QWidget;
        auto *btnRow = new QHBoxLayout(taskActionsWidget);
        btnRow->setContentsMargins(0, 0, 0, 0);
        m_printTasksBtn = new QPushButton(QStringLiteral("打印选中"));
        m_printTasksBtn->setStyleSheet(QStringLiteral("font-weight:bold;color:#fff;background:#2f7cd6;padding:5px 20px;border-radius:3px;"));
        m_selAllBtn = new QPushButton(QStringLiteral("全选"));
        m_selNoneBtn = new QPushButton(QStringLiteral("取消全选"));
        m_markDoneBtn = new QPushButton(QStringLiteral("标记已完成"));
        m_delTaskBtn = new QPushButton(QStringLiteral("删除任务"));
        btnRow->addWidget(m_printTasksBtn);
        btnRow->addWidget(m_selAllBtn);
        btnRow->addWidget(m_selNoneBtn);
        btnRow->addWidget(m_markDoneBtn);
        btnRow->addWidget(m_delTaskBtn);
        btnRow->addStretch(1);
        root->addWidget(taskActionsWidget);

        m_tabs->addTab(m_taskPage, QStringLiteral("打印任务"));
        m_tabIndexTask = m_tabs->indexOf(m_taskPage);
        m_taskTabDot = new QLabel;
        m_taskTabDot->setFixedSize(8, 8);
        m_taskTabDot->setStyleSheet(QStringLiteral(
            "QLabel{background:#e5484d;border-radius:4px;}"));
        m_taskTabDot->setToolTip(QStringLiteral("有待处理的新任务"));
        m_taskTabDot->hide();
        m_tabs->tabBar()->setTabButton(m_tabIndexTask, QTabBar::RightSide, m_taskTabDot);

        // --- 连接 ---
        connect(m_listenBtn, &QPushButton::clicked, this, &MainWindow::onListenToggled);
        connect(m_btnBoardingAll, &QPushButton::toggled, this, &MainWindow::onPrintTaskFilterChanged);
        connect(m_btnBoardingDay, &QPushButton::toggled, this, &MainWindow::onPrintTaskFilterChanged);
        connect(m_btnBoardingBoard, &QPushButton::toggled, this, &MainWindow::onPrintTaskFilterChanged);
        connect(m_taskStatusCombo, QOverload<int>::of(&QComboBox::activated),
                this, &MainWindow::onPrintTaskFilterChanged);
        connect(m_taskReasonCombo, QOverload<int>::of(&QComboBox::activated),
                this, &MainWindow::onPrintTaskFilterChanged);
        connect(m_taskSearchEdit, &QLineEdit::textChanged, this, &MainWindow::onPrintTaskFilterChanged);
        connect(m_printTasksBtn, &QPushButton::clicked, this, &MainWindow::onPrintSelectedTasks);
        connect(m_selAllBtn, &QPushButton::clicked, this, [this]{
            for (int i = 0; i < m_taskTable->rowCount(); ++i) {
                auto *it = m_taskTable->item(i, 0);
                if (it) it->setCheckState(Qt::Checked);
            }
        });
        connect(m_selNoneBtn, &QPushButton::clicked, this, [this]{
            for (int i = 0; i < m_taskTable->rowCount(); ++i) {
                auto *it = m_taskTable->item(i, 0);
                if (it) it->setCheckState(Qt::Unchecked);
            }
        });
        connect(m_markDoneBtn, &QPushButton::clicked, this, &MainWindow::onMarkTasksFinished);
        connect(m_delTaskBtn, &QPushButton::clicked, this, &MainWindow::onDeleteTasks);
        connect(m_approveChangeBtn, &QPushButton::clicked,
                this, &MainWindow::onApproveChangeRequest);
        connect(m_rejectChangeBtn, &QPushButton::clicked,
                this, &MainWindow::onRejectChangeRequest);
        connect(m_changeRequestTable, &QTableWidget::cellDoubleClicked, this,
                [this](int row, int column) {
            if (column != 8) return;
            const auto *item = m_changeRequestTable->item(row, 8);
            if (item) locateProofImage(item->data(Qt::UserRole).toString());
        });
        connect(m_taskListsTabs, &QTabWidget::currentChanged, this,
                [this, taskActionsWidget, previewPanel](int index) {
            taskActionsWidget->setVisible(index == 0);
            previewPanel->setVisible(index == 0);
            if (index == 1) refreshChangeRequests();
        });
        connect(m_taskTable, &QTableWidget::customContextMenuRequested,
                this, &MainWindow::onTaskTableContextMenu);
        connect(m_taskTable, &QTableWidget::cellDoubleClicked, this,
                [this](int row, int column) {
            if (row < 0 || column < 1 || column > 4) return;
            const auto *item = m_taskTable->item(row, 1);
            if (!item) return;
            static const int focusFields[] = {-1, 4, 3, 2, 6};
            editPrintTaskStudent(item->data(Qt::UserRole).toString(), focusFields[column]);
        });
        // 选中任务行时刷新右侧胸卡预览
        connect(m_taskTable, &QTableWidget::currentCellChanged, this, [this](int, int, int, int){
            updateTaskPreview();
        });
        connect(m_taskTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it){
            if (it && it->column() == 0 && m_tabs && m_tabs->currentIndex() == m_tabIndexTask)
                updateTabStatus();
        });
    }

}
