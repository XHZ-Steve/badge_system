#include "mainwindow.h"
#include "registrationqrlink.h"
#include "uikit.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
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
        root->setContentsMargins(8, 8, 8, 8);
        root->setSpacing(6);

        // --- 顶部: 单行紧凑连接条 (端口固定 17777) ---
        auto *connFrame = new QFrame;
        UiKit::setRole(connFrame, QStringLiteral("card"));
        auto *connL = new QHBoxLayout(connFrame);
        connL->setContentsMargins(8, 6, 8, 6);
        connL->setSpacing(8);
        m_listenBtn = new QPushButton(QStringLiteral("开始监听"));
        connL->addWidget(m_listenBtn);
        m_serverStateLabel = new QLabel(QStringLiteral("● 未监听"));
        connL->addWidget(m_serverStateLabel);
        connL->addSpacing(8);
        connL->addWidget(new QLabel(QStringLiteral("地址:")));
        m_localIpLabel = new QLabel(QStringLiteral("-"));
        m_localIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *addressTimer = new QTimer(connFrame);
        connect(addressTimer, &QTimer::timeout, this, [this] {
            if (m_role == 0 && m_localIpLabel->isVisible()) m_localIpLabel->setText(localIpSummary());
        });
        addressTimer->start(3000);
        connL->addWidget(m_localIpLabel, 1);
        connL->addWidget(new QLabel(QStringLiteral("已连接:")));
        m_slaveList = new QListWidget;
        m_slaveList->setMaximumHeight(28);
        m_slaveList->setFixedWidth(180);
        m_slaveList->setFlow(QListView::LeftToRight);
        m_slaveList->setWrapping(false);
        connL->addWidget(m_slaveList);
        root->addWidget(connFrame);
        m_webRegistrationLink = new RegistrationQrLink;
        connect(m_webRegistrationLink, &RegistrationQrLink::operationStatus, this, &MainWindow::showTempStatus);
        root->addWidget(m_webRegistrationLink);

        // --- 筛选行: 走读/住宿三态切换 + 状态 + 关键字 ---
        auto *filterRow = new QHBoxLayout;
        filterRow->setSpacing(6);
        filterRow->addWidget(new QLabel(QStringLiteral("走读/住宿:")));
        auto *boardingGroup = new QButtonGroup(this);
        m_btnBoardingAll = new QPushButton(QStringLiteral("全部"));
        m_btnBoardingDay = new QPushButton(QStringLiteral("走读"));
        m_btnBoardingBoard = new QPushButton(QStringLiteral("住宿"));
        for (auto *b : {m_btnBoardingAll, m_btnBoardingDay, m_btnBoardingBoard}) {
            b->setCheckable(true);
            UiKit::setButtonVariant(b, QStringLiteral("segment"));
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
        midSplit->setHandleWidth(4);

        // 左侧任务表
        m_taskTable = new QTableWidget(0, 13);
        m_taskTable->setHorizontalHeaderLabels({
            QStringLiteral("勾选"), QStringLiteral("姓名"), QStringLiteral("班级"),
            QStringLiteral("专业部"), QStringLiteral("走读/住宿"), QStringLiteral("配件"),
            QStringLiteral("付款"), QStringLiteral("备注"), QStringLiteral("原因"),
            QStringLiteral("证明"), QStringLiteral("来源"),
            QStringLiteral("状态"), QStringLiteral("提交时间")
        });
        m_taskTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_taskTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_taskTable->setContextMenuPolicy(Qt::CustomContextMenu);
        const QVector<UiKit::ColumnSpec> taskSpecs = {
            {0, 36, 0, 36},
            {1, 66, 9},
            {2, 92, 12},
            {3, 86, 11},
            {4, 64, 7},
            {5, 86, 11},
            {6, 46, 5},
            {7, 70, 9, 0, false},
            {8, 80, 10},
            {9, 76, 9},
            {10, 72, 9, 0, false},
            {11, 62, 7},
            {12, 112, 13},
        };
        UiKit::configureTable(m_taskTable, taskSpecs, true);
        auto *taskHeader = m_taskTable->horizontalHeader();
        const QList<int> taskVisualOrder = {
            0, 1, 2, 4, 5, 8, 11, 6, 12, 3, 9, 7, 10
        };
        for (int visualIndex = 0; visualIndex < taskVisualOrder.size(); ++visualIndex) {
            const int currentVisualIndex = taskHeader->visualIndex(taskVisualOrder.at(visualIndex));
            if (currentVisualIndex != visualIndex)
                taskHeader->moveSection(currentVisualIndex, visualIndex);
        }
        m_taskTable->setSortingEnabled(true);
        taskHeader->setSectionsClickable(true);
        taskHeader->setSortIndicatorShown(true);
        m_taskTable->sortItems(12, Qt::DescendingOrder);
        m_taskTable->viewport()->installEventFilter(this);
        m_taskTable->viewport()->setMouseTracking(true);
        m_taskListsTabs = new QTabWidget;
        auto *printListPage = new QWidget;
        auto *printListLayout = new QVBoxLayout(printListPage);
        printListLayout->setContentsMargins(0, 0, 0, 0);
        printListLayout->addWidget(m_taskTable);
        m_taskListsTabs->addTab(printListPage, QStringLiteral("待制作"));

        auto *changePage = new QWidget;
        auto *changeLayout = new QVBoxLayout(changePage);
        changeLayout->setContentsMargins(0, 0, 0, 0);
        changeLayout->setSpacing(6);
        m_changeRequestTable = new QTableWidget(0, 9);
        m_changeRequestTable->setHorizontalHeaderLabels({
            QStringLiteral("姓名"), QStringLiteral("变更类型"), QStringLiteral("当前值"),
            QStringLiteral("申请值"), QStringLiteral("专业部"), QStringLiteral("班级"),
            QStringLiteral("来源登记端"), QStringLiteral("提交时间"), QStringLiteral("证明")
        });
        m_changeRequestTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_changeRequestTable->setSelectionMode(QAbstractItemView::SingleSelection);
        const QVector<UiKit::ColumnSpec> changeSpecs = {
            {0, 68, 8},
            {1, 88, 11},
            {2, 110, 16},
            {3, 110, 16},
            {4, 88, 11},
            {5, 88, 11},
            {6, 76, 9},
            {7, 114, 14},
            {8, 86, 12},
        };
        UiKit::configureTable(m_changeRequestTable, changeSpecs, false);
        m_changeRequestTable->viewport()->installEventFilter(this);
        m_changeRequestTable->viewport()->setMouseTracking(true);
        changeLayout->addWidget(m_changeRequestTable, 1);
        auto *changeActions = new QHBoxLayout;
        changeActions->setSpacing(6);
        m_approveChangeBtn = new QPushButton(QStringLiteral("批准变更"));
        UiKit::setButtonVariant(m_approveChangeBtn, QStringLiteral("primary"));
        m_rejectChangeBtn = new QPushButton(QStringLiteral("驳回变更"));
        UiKit::setButtonVariant(m_rejectChangeBtn, QStringLiteral("danger"));
        changeActions->addWidget(m_approveChangeBtn);
        changeActions->addWidget(m_rejectChangeBtn);
        changeActions->addStretch(1);
        changeLayout->addLayout(changeActions);
        m_taskListsTabs->addTab(changePage, QStringLiteral("待审核"));

        auto *paymentPage = new QWidget;
        auto *paymentLayout = new QVBoxLayout(paymentPage);
        paymentLayout->setContentsMargins(0, 0, 0, 0);
        paymentLayout->setSpacing(6);
        m_pendingPaymentTable = new QTableWidget(0, 8);
        m_pendingPaymentTable->setHorizontalHeaderLabels({QStringLiteral("姓名"), QStringLiteral("班级"),
            QStringLiteral("原因"), QStringLiteral("配件"), QStringLiteral("应收"),
            QStringLiteral("来源"), QStringLiteral("提交时间"), QStringLiteral("证明")});
        m_pendingPaymentTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_pendingPaymentTable->setSelectionMode(QAbstractItemView::SingleSelection);
        const QVector<UiKit::ColumnSpec> paymentSpecs = {
            {0, 68, 10},
            {1, 95, 14},
            {2, 85, 12},
            {3, 95, 14},
            {4, 66, 8},
            {5, 76, 10},
            {6, 118, 16},
            {7, 86, 16},
        };
        UiKit::configureTable(m_pendingPaymentTable, paymentSpecs, false);
        paymentLayout->addWidget(m_pendingPaymentTable);
        auto *webPayment = new QPushButton(QStringLiteral("确认付款"));
        UiKit::setButtonVariant(webPayment, QStringLiteral("primary"));
        paymentLayout->addWidget(webPayment, 0, Qt::AlignRight);
        connect(webPayment, &QPushButton::clicked, this, &MainWindow::confirmWebRegistrationPayment);
        connect(m_pendingPaymentTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
            if (column == 7) {
                if (const auto *item = m_pendingPaymentTable->item(row, column))
                    locateProofImage(item->data(Qt::UserRole).toString());
            } else confirmWebRegistrationPayment();
        });
        m_taskListsTabs->insertTab(1, paymentPage, QStringLiteral("待付款"));
        m_changeRequestBadge = nullptr;
        midSplit->addWidget(m_taskListsTabs);

        // 右侧胸卡预览 (使用与胸卡制作页相同的版面方案 m_maker)
        auto *previewPanel = new QWidget;
        auto *prevCol = new QVBoxLayout(previewPanel);
        prevCol->setContentsMargins(0, 0, 0, 0);
        prevCol->setSpacing(4);
        m_taskPreviewLabel = new QLabel;
        m_taskPreviewLabel->setAlignment(Qt::AlignCenter);
        m_taskPreviewLabel->setMinimumWidth(260);
        m_taskPreviewLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        UiKit::setRole(m_taskPreviewLabel, QStringLiteral("canvas"));
        m_taskPreviewLabel->setText(QStringLiteral("选中左侧任务行查看胸卡预览"));
        auto *prevScroll = new QScrollArea;
        prevScroll->setWidget(m_taskPreviewLabel);
        prevScroll->setWidgetResizable(true);
        prevScroll->setAlignment(Qt::AlignCenter);
        prevCol->addWidget(prevScroll, 1);
        midSplit->addWidget(previewPanel);
        midSplit->setStretchFactor(0, 3);
        midSplit->setStretchFactor(1, 2);
        midSplit->setSizes({820, 380});

        root->addWidget(midSplit, 1);

        // --- 按钮行 ---
        auto *taskActionsWidget = new QWidget;
        auto *btnRow = new QHBoxLayout(taskActionsWidget);
        btnRow->setContentsMargins(0, 0, 0, 0);
        btnRow->setSpacing(6);
        m_printTasksBtn = new QPushButton(QStringLiteral("打印选中"));
        UiKit::setButtonVariant(m_printTasksBtn, QStringLiteral("primary"));
        m_selAllBtn = new QPushButton(QStringLiteral("全选"));
        m_selNoneBtn = new QPushButton(QStringLiteral("取消全选"));
        m_markDoneBtn = new QPushButton(QStringLiteral("标记已完成"));
        m_delTaskBtn = new QPushButton(QStringLiteral("删除任务"));
        UiKit::setButtonVariant(m_delTaskBtn, QStringLiteral("danger"));
        btnRow->addWidget(m_printTasksBtn);
        btnRow->addWidget(m_selAllBtn);
        btnRow->addWidget(m_selNoneBtn);
        btnRow->addWidget(m_markDoneBtn);
        btnRow->addWidget(m_delTaskBtn);
        btnRow->addStretch(1);
        root->addWidget(taskActionsWidget);

        m_tabs->addTab(m_taskPage, QStringLiteral("打印任务"));
        m_tabIndexTask = m_tabs->indexOf(m_taskPage);
        m_taskTabDot = nullptr;
        for (QWidget *w : {static_cast<QWidget *>(m_slaveList),
                           static_cast<QWidget *>(m_selAllBtn),
                           static_cast<QWidget *>(m_selNoneBtn)}) {
            UiKit::setTabStop(w, false);
        }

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
            if (index == 1) refreshPendingPayments();
            else if (index == 2) refreshChangeRequests();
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
