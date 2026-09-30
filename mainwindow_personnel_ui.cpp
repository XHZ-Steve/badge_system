#include "mainwindow.h"
#include "combofilter.h"
#include "tableheaderbehavior.h"
#include "tablestatusdelegate.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolTip>
#include <QVBoxLayout>

void MainWindow::buildPersonnelPage()
{
    // ======================= TAB1 人员管理 =======================
    {
        auto *w = new QWidget;
        auto *root = new QVBoxLayout(w);

        // 顶部筛选 + 操作
        auto *top = new QHBoxLayout;
        top->addWidget(new QLabel(QStringLiteral("专业部:")));
        m_deptCombo = new QComboBox;
        m_deptCombo->setMinimumWidth(160);
        top->addWidget(m_deptCombo);

        top->addWidget(new QLabel(QStringLiteral("性别:")));
        m_genderCombo = new QComboBox;
        m_genderCombo->addItem(QStringLiteral("全部"), QString());
        m_genderCombo->addItem(QStringLiteral("男"), QStringLiteral("男"));
        m_genderCombo->addItem(QStringLiteral("女"), QStringLiteral("女"));
        top->addWidget(m_genderCombo);

        top->addWidget(new QLabel(QStringLiteral("走读/住宿:")));
        m_boardingCombo = new QComboBox;
        m_boardingCombo->addItem(QStringLiteral("全部"), QString());
        m_boardingCombo->addItem(QStringLiteral("走读"), QStringLiteral("走读"));
        m_boardingCombo->addItem(QStringLiteral("住宿"), QStringLiteral("住宿"));
        top->addWidget(m_boardingCombo);

        // 下拉支持直接输入文字过滤候选
        enableComboFilter(m_deptCombo);
        enableComboFilter(m_genderCombo);
        enableComboFilter(m_boardingCombo);

        top->addWidget(new QLabel(QStringLiteral("搜索:")));
        m_searchEdit = new QLineEdit;
        m_searchEdit->setPlaceholderText(QStringLiteral("姓名/班级/专业部关键字(空格分隔多词)"));
        top->addWidget(m_searchEdit, 1); // 搜索框拉长占据弹性空间

        // 顶部按钮: 保留常用四个靠右排版, 其余功能折叠进"更多"菜单
        m_addBtn = new QPushButton(QStringLiteral("添加"));
        m_editBtn = new QPushButton(QStringLiteral("编辑"));
        m_delBtn = new QPushButton(QStringLiteral("删除勾选"));
        m_makeBadgeBtn = new QPushButton(QStringLiteral("制作胸卡 →"));
        m_makeBadgeBtn->setToolTip(QStringLiteral("将勾选的学生发送到「胸卡制作」页并自动勾选, 便于直接预览/导出/打印"));
        m_makeBadgeBtn->setStyleSheet(QStringLiteral("font-weight:bold;color:#fff;background:#2f7cd6;padding:4px 12px;border-radius:3px;"));
        top->addWidget(m_addBtn);
        top->addWidget(m_editBtn);
        top->addWidget(m_delBtn);
        top->addWidget(m_makeBadgeBtn);

        root->addLayout(top);

        // 表格
        m_table = new QTableWidget(0, 8);
        preserveTableStatusOnSelection(m_table);
        m_table->setHorizontalHeaderLabels({
            QStringLiteral("勾选"),
            QStringLiteral("届数"),
            QStringLiteral("专业部"),
            QStringLiteral("班级"),
            QStringLiteral("姓名"),
            QStringLiteral("性别"),
            QStringLiteral("走读/住宿"),
            QStringLiteral("照片路径")
        });
        m_table->verticalHeader()->setVisible(false);
        // 单元格级选择: 支持单独选中某个值, 配合右键/滑动批量操作
        m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
        m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        auto *personHeader = m_table->horizontalHeader();
        personHeader->setSectionResizeMode(QHeaderView::Interactive);
        personHeader->setMinimumSectionSize(40);
        personHeader->setStretchLastSection(true);
        const int personWidths[] = {48, 72, 160, 150, 110, 70, 100, 320};
        for (int column = 0; column < m_table->columnCount(); ++column)
            m_table->setColumnWidth(column, personWidths[column]);
        // 启用表头点击排序; 勾选列(第0列)不参与排序
        m_table->setSortingEnabled(true);
        m_table->horizontalHeader()->setSectionsClickable(true);
        m_table->horizontalHeader()->setSortIndicatorShown(true);
        m_table->horizontalHeader()->setSortIndicator(1, Qt::AscendingOrder);
        m_table->sortItems(1, Qt::AscendingOrder);
        enableCheckableHeaderToggle(m_table);
        m_table->horizontalHeaderItem(7)->setToolTip(
            QStringLiteral("悬停预览；Ctrl+滚轮调整大小；Ctrl+单击在资源管理器中定位"));
        m_table->installEventFilter(this);
        m_photoHoverHintTimer.setSingleShot(true);
        connect(&m_photoHoverHintTimer, &QTimer::timeout, this, [this] {
            if (!m_hoveredPhotoItem) return;
            QToolTip::showText(m_photoHoverGlobalPos + QPoint(16, -30),
                               QStringLiteral("按ctrl+单击以定位"), m_table->viewport());
        });
        m_photoHoverPreview = new QLabel(this, Qt::ToolTip);
        m_photoHoverPreview->setAttribute(Qt::WA_ShowWithoutActivating);
        m_photoHoverPreview->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_photoHoverPreview->setAlignment(Qt::AlignCenter);
        m_photoHoverPreview->setContentsMargins(7, 7, 7, 7);
        m_photoHoverPreview->setStyleSheet(QStringLiteral(
            "QLabel{background:#202124;border:1px solid #6b7280;border-radius:6px;}"));
        m_photoHoverPreview->hide();
        m_photoHoverCache.setMaxCost(64 * 1024); // 以 KiB 计，限制在约 64 MiB。
        m_photoHoverLoadTimer.setSingleShot(true);
        connect(&m_photoHoverLoadTimer, &QTimer::timeout,
                this, &MainWindow::startPhotoHoverLoad);
        m_photoHoverLoadWatcher = new QFutureWatcher<QImage>(this);
        connect(m_photoHoverLoadWatcher, &QFutureWatcher<QImage>::finished, this, [this] {
            const QString finishedKey = m_photoHoverLoadingKey;
            m_photoHoverLoadingKey.clear();
            const QImage image = m_photoHoverLoadWatcher->result();
            if (!image.isNull() && !finishedKey.isEmpty()) {
                const qsizetype kib = qMax<qsizetype>(1, image.sizeInBytes() / 1024);
                const int cost = int(qMin<qsizetype>(kib, std::numeric_limits<int>::max()));
                m_photoHoverCache.insert(finishedKey, new QImage(image), cost);
                if (finishedKey == m_photoHoverRequestedKey)
                    displayPhotoHoverImage(finishedKey, image);
            }
            // 当前目标可能在旧照片解码期间已经改变，立即接力加载最后悬停项。
            if (!m_photoHoverRequestedKey.isEmpty()
                && !m_photoHoverCache.contains(m_photoHoverRequestedKey))
                m_photoHoverLoadTimer.start(0);
        });
        root->addWidget(m_table, 1);

        m_tabs->addTab(w, QStringLiteral("人员管理"));

        // 筛选下拉用 activated(用户选择/回车才触发), 输入过滤过程不误刷新
        connect(m_deptCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::onRefresh);
        connect(m_genderCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::onRefresh);
        connect(m_boardingCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::onRefresh);
        connect(m_searchEdit, &QLineEdit::returnPressed, this, &MainWindow::onRefresh);
        connect(m_searchEdit, &QLineEdit::textChanged, this, &MainWindow::onPersonSearchChanged);
        connect(m_addBtn, &QPushButton::clicked, this, &MainWindow::onAdd);
        connect(m_editBtn, &QPushButton::clicked, this, &MainWindow::onEdit);
        connect(m_delBtn, &QPushButton::clicked, this, &MainWindow::onDelete);
        connect(m_makeBadgeBtn, &QPushButton::clicked, this, &MainWindow::onMakeBadge);
        // 右键菜单 + 双击编辑(标准交互) + 滑动拖拽勾选
        connect(m_table, &QTableWidget::customContextMenuRequested, this, &MainWindow::onTableContextMenu);
        connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int col){
            if (row >= 0) {
                if (col == 0) return; // 勾选框双击不进入学生编辑。
                // 记住双击的列(人员表列号), 编辑窗口打开后自动聚焦对应字段
                m_editFocusField = (col >= 1 && col <= 7) ? col : -1;
                m_table->selectRow(row);
                onEdit();
            }
        });
        m_table->viewport()->installEventFilter(this);
        m_table->viewport()->setMouseTracking(true);
    }

}
