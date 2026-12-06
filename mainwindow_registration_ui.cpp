#include "mainwindow.h"
#include "combofilter.h"
#include "tableheaderbehavior.h"
#include "tablestatusdelegate.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

void MainWindow::buildRegistrationPage()
{
    // ======================= TAB4 登记 (从机) =======================
    {
        m_regPage = new QWidget;
        auto *root = new QVBoxLayout(m_regPage);
        root->setContentsMargins(28, 22, 28, 22);
        root->setSpacing(14);

        auto *pageHeading = new QHBoxLayout;
        auto *headingText = new QVBoxLayout;
        headingText->setSpacing(2);
        auto *title = new QLabel(QStringLiteral("访客登记"));
        title->setObjectName(QStringLiteral("registrationTitle"));
        title->setStyleSheet(QStringLiteral("font-size:24px;font-weight:700;"));
        auto *subtitle = new QLabel(QStringLiteral("请按顺序填写信息，橙色表示待填写，绿色表示已完成"));
        subtitle->setObjectName(QStringLiteral("registrationSubtitle"));
        subtitle->setStyleSheet(QStringLiteral("color:#888;font-size:12px;"));
        headingText->addWidget(title);
        headingText->addWidget(subtitle);
        pageHeading->addLayout(headingText);
        pageHeading->addStretch(1);
        m_regFullscreenBtn = new QPushButton(QStringLiteral("全屏登记  F11"));
        m_regFullscreenBtn->setToolTip(QStringLiteral("按 F11 进入全屏，按 Esc 退出"));
        m_regFullscreenBtn->setMinimumHeight(38);
        pageHeading->addWidget(m_regFullscreenBtn, 0, Qt::AlignTop);
        root->addLayout(pageHeading);

        m_regSuccessBanner = new QLabel;
        m_regSuccessBanner->setObjectName(QStringLiteral("registrationSuccessBanner"));
        m_regSuccessBanner->setAlignment(Qt::AlignCenter);
        m_regSuccessBanner->setWordWrap(true);
        m_regSuccessBanner->setMinimumHeight(68);
        m_regSuccessBanner->setStyleSheet(QStringLiteral(
            "QLabel{background:#1f7a46;color:white;border:1px solid #35a467;"
            "border-radius:10px;padding:10px 18px;font-size:17px;font-weight:700;}"));
        m_regSuccessBanner->hide();
        root->addWidget(m_regSuccessBanner);

        // --- 连接面板: 主机 IP 在此填写，统一端口在设置页配置 ---
        m_regConnectionHost = new QWidget;
        auto *connectionHostLayout = new QVBoxLayout(m_regConnectionHost);
        connectionHostLayout->setContentsMargins(0, 0, 0, 0);
        m_regConnectionGroup = new QGroupBox(QStringLiteral("连接管理端后开始登记"));
        auto *connL = new QHBoxLayout(m_regConnectionGroup);
        connL->setContentsMargins(14, 12, 14, 12);
        connL->setSpacing(10);
        connL->addWidget(new QLabel(QStringLiteral("管理端 IP:")));
        m_masterIpEdit = new QLineEdit(m_slaveHost);
        m_masterIpEdit->setPlaceholderText(QStringLiteral("请输入管理端 IP，如 192.168.1.100"));
        m_masterIpEdit->setMinimumWidth(250);
        m_masterIpEdit->setMinimumHeight(40);
        connL->addWidget(m_masterIpEdit);
        m_connectionPortLabel = new QLabel(QStringLiteral("端口: %1").arg(m_slavePort));
        m_connectionPortLabel->setToolTip(QStringLiteral("可在“设置 → 网络设置”中修改"));
        connL->addWidget(m_connectionPortLabel);
        m_connectBtn = new QPushButton(QStringLiteral("连接管理端"));
        connL->addWidget(m_connectBtn);
        m_connStateLabel = new QLabel(QStringLiteral("● 未连接"));
        connL->addWidget(m_connStateLabel);
        m_proofUploadStateLabel = new QLabel(QStringLiteral("手机证明上传：未监听"));
        m_proofUploadStateLabel->setToolTip(QStringLiteral("手机与本机处于同一局域网时，上传应用会自动发现此登记端"));
        connL->addWidget(m_proofUploadStateLabel);
        connL->addStretch(1);
        connectionHostLayout->addWidget(m_regConnectionGroup);
        root->addWidget(m_regConnectionHost);

        // --- 登记表单 ---
        auto *formGrp = new QGroupBox(QStringLiteral("登记信息"));
        formGrp->setObjectName(QStringLiteral("registrationFormCard"));
        formGrp->setMaximumWidth(1180);
        formGrp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *form = new QFormLayout(formGrp);
        form->setContentsMargins(30, 26, 30, 28);
        form->setHorizontalSpacing(18);
        form->setVerticalSpacing(13);
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

        m_regCompletionLabel = new QLabel(QStringLiteral("请完成必填项"));
        m_regCompletionLabel->setObjectName(QStringLiteral("registrationCompletion"));
        m_regCompletionLabel->setStyleSheet(QStringLiteral(
            "color:#d97706;font-size:12px;font-weight:600;padding:2px 0 8px 0;"));
        form->addRow(QString(), m_regCompletionLabel);

        m_regDeptCombo = new QComboBox;
        m_regDeptCombo->setMinimumWidth(540);
        m_regDeptCombo->setMaximumWidth(780);
        m_regDeptCombo->setMinimumHeight(46);
        enableComboFilter(m_regDeptCombo);
        m_regDeptCombo->lineEdit()->setPlaceholderText(QStringLiteral("请选择或输入专业部"));
        m_regDeptCombo->setCurrentIndex(-1);
        m_regDeptCombo->clearEditText();
        m_regClassCombo = new QComboBox;
        m_regClassCombo->setMinimumWidth(540);
        m_regClassCombo->setMaximumWidth(780);
        m_regClassCombo->setMinimumHeight(46);
        enableComboFilter(m_regClassCombo);
        m_regClassCombo->lineEdit()->setPlaceholderText(QStringLiteral("请选择或输入班级"));
        m_refreshClassBtn = new QPushButton(QStringLiteral("清除专业部/班级筛选"));
        m_refreshClassBtn->setToolTip(QStringLiteral("清除当前专业部和班级筛选条件"));
        m_refreshClassBtn->setFixedWidth(210);
        m_refreshClassBtn->setMinimumHeight(46);
        auto *classRow = new QHBoxLayout;
        classRow->setSpacing(8);
        classRow->addWidget(m_regClassCombo, 1);
        classRow->addWidget(m_refreshClassBtn);
        form->addRow(QStringLiteral("专业部:"), m_regDeptCombo);
        form->addRow(QStringLiteral("班级:"), classRow);

        m_regNameEdit = new QLineEdit;
        m_regNameEdit->setPlaceholderText(QStringLiteral("输入姓名搜索，并从候选中选择人员档案"));
        m_regNameEdit->setClearButtonEnabled(true);
        m_regNameEdit->setMinimumWidth(300);
        m_regNameEdit->setMaximumWidth(940);
        m_regNameEdit->setMinimumHeight(46);
        m_regNameEdit->installEventFilter(this);
        m_regSearchHint = new QLabel(QStringLiteral("连接管理端后，输入姓名即可搜索"));
        m_regSearchHint->setObjectName(QStringLiteral("regFieldHint"));
        m_regSearchHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        auto *nameColumn = new QVBoxLayout;
        nameColumn->setContentsMargins(0, 0, 0, 0);
        nameColumn->setSpacing(4);
        auto *nameRow = new QHBoxLayout;
        auto *faceButton = new QPushButton(QStringLiteral("人脸识别"));
        faceButton->setObjectName(QStringLiteral("registrationFaceButton"));
        faceButton->setMinimumHeight(46);
        faceButton->setToolTip(QStringLiteral("拍摄正脸，从本机管理端人员照片中查找档案"));
        nameRow->addWidget(m_regNameEdit, 1);
        nameRow->addWidget(faceButton);
        nameColumn->addLayout(nameRow);
        connect(faceButton, &QPushButton::clicked, this, &MainWindow::registerByFace);
        nameColumn->addWidget(m_regSearchHint);
        form->addRow(QStringLiteral("姓名:"), nameColumn);

        // 姓名候选使用独立浮层，不再让 QCompleter 把“姓名 · 班级”写回输入框。
        // 作为登记页内浮层，不抢走姓名输入框焦点，键盘导航因此始终稳定。
        m_regSuggestionPopup = new QFrame(m_regPage);
        m_regSuggestionPopup->setFrameShape(QFrame::StyledPanel);
        m_regSuggestionPopup->setFrameShadow(QFrame::Raised);
        m_regSuggestionPopup->hide();
        auto *suggestionLayout = new QVBoxLayout(m_regSuggestionPopup);
        suggestionLayout->setContentsMargins(4, 4, 4, 4);
        m_regSuggestionList = new QListWidget;
        m_regSuggestionList->setFocusPolicy(Qt::NoFocus);
        m_regSuggestionList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_regSuggestionList->setSelectionMode(QAbstractItemView::SingleSelection);
        suggestionLayout->addWidget(m_regSuggestionList);

        m_regGenderCombo = new QComboBox;
        m_regGenderCombo->addItem(QStringLiteral("男"), QStringLiteral("男"));
        m_regGenderCombo->addItem(QStringLiteral("女"), QStringLiteral("女"));
        m_regGenderCombo->addItem(QStringLiteral("-"), QString());
        m_regGenderCombo->setMinimumWidth(120);
        m_regGenderCombo->setMaximumWidth(220);
        m_regGenderCombo->setMinimumHeight(46);
        form->addRow(QStringLiteral("性别:"), m_regGenderCombo);

        m_regReasonCombo = new QComboBox;
        m_regReasonCombo->addItem(QStringLiteral("请选择"), QString());
        m_regReasonCombo->addItem(QStringLiteral("损坏或丢失"), QStringLiteral("损坏或丢失"));
        m_regReasonCombo->addItem(QStringLiteral("更改住宿/走读"), QStringLiteral("更改住宿/走读"));
        m_regReasonCombo->addItem(QStringLiteral("更换班级"), QStringLiteral("更换班级"));
        m_regReasonCombo->setMinimumWidth(320);
        m_regReasonCombo->setMaximumWidth(480);
        m_regReasonCombo->setMinimumHeight(46);
        form->addRow(QStringLiteral("原因*:"), m_regReasonCombo);

        m_regNewClassRow = new QWidget;
        auto *newClassLayout = new QHBoxLayout(m_regNewClassRow);
        newClassLayout->setContentsMargins(0, 0, 0, 0);
        m_regNewClassCombo = new QComboBox;
        m_regNewClassCombo->setMinimumWidth(540);
        m_regNewClassCombo->setMaximumWidth(780);
        m_regNewClassCombo->setMinimumHeight(46);
        m_regNewClassCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        enableComboFilter(m_regNewClassCombo);
        m_regNewClassCombo->lineEdit()->setPlaceholderText(QStringLiteral("请选择或输入新班级"));
        m_regNewClassCombo->setCurrentIndex(-1);
        m_regNewClassCombo->clearEditText();
        newClassLayout->addWidget(m_regNewClassCombo, 1);
        newClassLayout->addStretch(0);
        m_regNewClassLabel = new QLabel(QStringLiteral("新班级*:"));
        form->addRow(m_regNewClassLabel, m_regNewClassRow);
        m_regNewClassLabel->hide();
        m_regNewClassRow->hide();

        m_regRemarkEdit = new QLineEdit;
        m_regRemarkEdit->setPlaceholderText(QStringLiteral("可填写特殊要求或其他说明"));
        m_regRemarkEdit->setClearButtonEnabled(true);
        m_regRemarkEdit->setMaximumWidth(940);
        m_regRemarkEdit->setMinimumHeight(46);
        form->addRow(QStringLiteral("备注:"), m_regRemarkEdit);

        m_regProofRow = new QWidget;
        auto *proofLayout = new QHBoxLayout(m_regProofRow);
        proofLayout->setContentsMargins(0, 0, 0, 0);
        proofLayout->setSpacing(8);
        m_regProofEdit = new QLineEdit;
        m_regProofEdit->setReadOnly(true);
        m_regProofEdit->setPlaceholderText(QStringLiteral("请选择证明图片（必填）"));
        m_regProofEdit->setMinimumHeight(46);
        m_regProofButton = new QPushButton(QStringLiteral("选择图片…"));
        m_regCameraButton = new QPushButton(QStringLiteral("摄像头拍摄…"));
        m_regProofButton->setMinimumHeight(46);
        m_regCameraButton->setMinimumHeight(46);
        proofLayout->addWidget(m_regProofEdit, 1);
        proofLayout->addWidget(m_regProofButton);
        proofLayout->addWidget(m_regCameraButton);
        m_regProofLabel = new QLabel(QStringLiteral("证明*:"));
        form->addRow(m_regProofLabel, m_regProofRow);
        m_regProofLabel->hide();
        m_regProofRow->hide();

        auto *optRow = new QHBoxLayout;
        optRow->setSpacing(14);
        m_regDayRadio = new QRadioButton(QStringLiteral("走读"));
        m_regBoardRadio = new QRadioButton(QStringLiteral("住宿"));
        m_regDayRadio->setChecked(true);
        auto *regGroup = new QButtonGroup(this);
        regGroup->addButton(m_regDayRadio);
        regGroup->addButton(m_regBoardRadio);
        optRow->addWidget(m_regDayRadio);
        optRow->addWidget(m_regBoardRadio);
        optRow->addSpacing(24);
        optRow->addWidget(new QLabel(QStringLiteral("配件:")));
        auto *cardLabel = new QLabel(QStringLiteral("卡片 · 固定包含"));
        cardLabel->setToolTip(QStringLiteral("每条登记任务固定包含卡片"));
        m_chkShell = new QCheckBox(QStringLiteral("卡壳"));
        m_chkRope = new QCheckBox(QStringLiteral("挂绳"));
        m_chkPhotoPrint = new QCheckBox(QStringLiteral("打印照片"));
        optRow->addWidget(cardLabel);
        optRow->addWidget(m_chkShell);
        optRow->addWidget(m_chkRope);
        optRow->addWidget(m_chkPhotoPrint);
        optRow->addStretch(1);
        m_regPaymentPreview = new QLabel;
        m_regPaymentPreview->setObjectName(QStringLiteral("regPaymentPreview"));
        m_regPaymentPreview->setStyleSheet(QStringLiteral("font-size:11px;color:#888;"));
        m_regPaymentPreview->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        optRow->addWidget(m_regPaymentPreview);
        m_submitRegBtn = new QPushButton(QStringLiteral("登记"));
        m_submitRegBtn->setObjectName(QStringLiteral("regPrimaryButton"));
        m_submitRegBtn->setFixedHeight(48);
        m_submitRegBtn->setMinimumWidth(160);
        m_submitRegBtn->setMaximumWidth(220);
        m_submitRegBtn->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        m_submitRegBtn->setStyleSheet(QStringLiteral(
            "QPushButton { font-weight:bold; color:#fff; "
            "background:#2f7cd6; padding:4px 24px; border-radius:3px; }"
            "QPushButton:hover { background:#3a8ae0; }"
            "QPushButton:pressed { background:#2868b8; }"
            "QPushButton:disabled { background:#555;color:#999; }"));
        optRow->addWidget(m_submitRegBtn);
        form->addRow(optRow);
        auto *formCenter = new QHBoxLayout;
        formCenter->addStretch(1);
        formCenter->addWidget(formGrp, 1);
        formCenter->addStretch(1);
        root->addLayout(formCenter, 1);
        root->addStretch(1);

        // --- 本地登记记录：与自助填写流程分离，放入独立标签页 ---
        m_regRecordsPage = new QWidget;
        auto *recordsRoot = new QVBoxLayout(m_regRecordsPage);
        recordsRoot->setContentsMargins(14, 14, 14, 14);
        recordsRoot->setSpacing(10);
        auto *recordsTitle = new QLabel(QStringLiteral("本地登记记录"));
        recordsTitle->setStyleSheet(QStringLiteral("font-size:20px;font-weight:700;"));
        recordsRoot->addWidget(recordsTitle);
        auto *recBtnRow = new QHBoxLayout;
        m_regRecordSummary = new QLabel(QStringLiteral("本机登记 0 条"));
        m_regRecordSummary->setObjectName(QStringLiteral("regRecordSummary"));
        m_regImportBtn = new QPushButton(QStringLiteral("导入Excel"));
        m_regTemplateBtn = new QPushButton(QStringLiteral("生成模板"));
        m_regResendBtn = new QPushButton(QStringLiteral("重发选中"));
        m_regResendBtn->setToolTip(QStringLiteral("把勾选的未完成任务重新发送到管理端（按任务号去重）"));
        m_regDelBtn = new QPushButton(QStringLiteral("删除选中"));
        recBtnRow->addWidget(m_regRecordSummary);
        recBtnRow->addStretch(1);
        recBtnRow->addWidget(m_regImportBtn);
        recBtnRow->addWidget(m_regTemplateBtn);
        recBtnRow->addWidget(m_regResendBtn);
        recBtnRow->addWidget(m_regDelBtn);
        recordsRoot->addLayout(recBtnRow);

        // --- 登记记录表 ---
        m_regTable = new QTableWidget(0, 12);
        preserveTableStatusOnSelection(m_regTable);
        m_regTable->setObjectName(QStringLiteral("regRecordTable"));
        m_regTable->setHorizontalHeaderLabels({
            QStringLiteral("勾选"), QStringLiteral("姓名"), QStringLiteral("专业部"),
            QStringLiteral("班级"),
            QStringLiteral("走读/住宿"), QStringLiteral("配件"), QStringLiteral("原因"),
            QStringLiteral("证明"), QStringLiteral("状态"), QStringLiteral("是否付款"),
            QStringLiteral("提交时间"), QStringLiteral("备注")
        });
        m_regTable->verticalHeader()->setVisible(false);
        m_regTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_regTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_regTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_regTable->setContextMenuPolicy(Qt::CustomContextMenu);
        m_regTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_regTable->horizontalHeader()->setMinimumSectionSize(40);
        m_regTable->horizontalHeader()->setStretchLastSection(true);
        m_regTable->setColumnWidth(0, 44);
        m_regTable->setColumnWidth(1, 100);
        m_regTable->setColumnWidth(2, 125);
        m_regTable->setColumnWidth(3, 130);
        m_regTable->setColumnWidth(4, 85);
        m_regTable->setColumnWidth(5, 130);
        m_regTable->setColumnWidth(6, 115);
        m_regTable->setColumnWidth(7, 160);
        m_regTable->setColumnWidth(8, 85);
        m_regTable->setColumnWidth(9, 80);
        m_regTable->setColumnWidth(10, 145);
        m_regTable->setColumnWidth(11, 160);
        m_regTable->setAlternatingRowColors(true);
        enableCheckableHeaderToggle(m_regTable);
        m_regTable->viewport()->installEventFilter(this);
        m_regTable->viewport()->setMouseTracking(true);
        recordsRoot->addWidget(m_regTable, 1);

        m_tabs->addTab(m_regPage, QStringLiteral("登记"));
        m_tabIndexReg = m_tabs->indexOf(m_regPage);
        m_tabs->addTab(m_regRecordsPage, QStringLiteral("登记记录"));
        m_tabIndexRegRecords = m_tabs->indexOf(m_regRecordsPage);

        // --- 连接 ---
        connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::onConnectToggled);
        connect(m_regFullscreenBtn, &QPushButton::clicked, this, [this] {
            if (isFullScreen()) showNormal();
            else showFullScreen();
            if (m_regFullscreenBtn)
                m_regFullscreenBtn->setText(isFullScreen()
                    ? QStringLiteral("退出全屏  Esc") : QStringLiteral("全屏登记  F11"));
        });
        connect(m_refreshClassBtn, &QPushButton::clicked, this, [this]{
            {
                QSignalBlocker deptBlocker(m_regDeptCombo);
                QSignalBlocker deptEditBlocker(m_regDeptCombo->lineEdit());
                m_regDeptCombo->setCurrentIndex(-1);
                m_regDeptCombo->clearEditText();
            }
            {
                QSignalBlocker classBlocker(m_regClassCombo);
                QSignalBlocker classEditBlocker(m_regClassCombo->lineEdit());
                m_regClassCombo->clear();
                m_regClassCombo->setCurrentIndex(-1);
                m_regClassCombo->clearEditText();
            }
            if (m_regNewClassCombo) {
                QSignalBlocker newClassBlocker(m_regNewClassCombo);
                QSignalBlocker newClassEditBlocker(m_regNewClassCombo->lineEdit());
                m_regNewClassCombo->clear();
                m_regNewClassCombo->setCurrentIndex(-1);
                m_regNewClassCombo->clearEditText();
            }
            m_regClassDepartments.clear();
            updateRegistrationFormState();
            if (m_netClient && m_netClient->isReady()) refreshRegClasses(QString());
            if (!m_regNameEdit->text().trimmed().isEmpty()) m_regSearchTimer.start();
            showTempStatus(QStringLiteral("已清除专业部和班级筛选"));
        });
        // 专业部变化 → 联动刷新班级；手动输入时不打断用户。
        connect(m_regDeptCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx){
            if (idx < 0) return;                 // 打字中, 不联动
            refreshRegClasses(m_regDeptCombo->itemText(idx).trimmed());
        });
        connect(m_regClassCombo->lineEdit(), &QLineEdit::textChanged, this,
                [this](const QString &text) {
            const QString className = text.trimmed();
            const QString department = m_regClassDepartments.value(className);
            if (department.isEmpty()) return;
            QSignalBlocker blocker(m_regDeptCombo);
            const int index = m_regDeptCombo->findText(department, Qt::MatchFixedString);
            if (index >= 0) m_regDeptCombo->setCurrentIndex(index);
            else m_regDeptCombo->setCurrentText(department);
        });
        connect(m_regNameEdit, &QLineEdit::textEdited, this, &MainWindow::onRegNameChanged);
        connect(m_regReasonCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this] {
            const QString reason = m_regReasonCombo->currentData().toString();
            const bool required = reason == QStringLiteral("更改住宿/走读")
                                  || reason == QStringLiteral("更换班级");
            const bool changingClass = reason == QStringLiteral("更换班级");
            m_regProofLabel->setVisible(required);
            m_regProofRow->setVisible(required);
            m_regNewClassLabel->setVisible(changingClass);
            m_regNewClassRow->setVisible(changingClass);
            if (changingClass && m_regNewClassCombo) {
                const int originalIndex = m_regNewClassCombo->findText(
                    m_regClassCombo->currentText().trimmed(), Qt::MatchFixedString);
                if (originalIndex >= 0) m_regNewClassCombo->removeItem(originalIndex);
            }
            if (!required) m_regProofEdit->clear();
            if (!changingClass && m_regNewClassCombo) {
                QSignalBlocker blocker(m_regNewClassCombo);
                QSignalBlocker editBlocker(m_regNewClassCombo->lineEdit());
                m_regNewClassCombo->setCurrentIndex(-1);
                m_regNewClassCombo->clearEditText();
            }
            applyRegistrationReasonDefaults();
            updateRegistrationFormState();
        });
        connect(m_regProofButton, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(
                this, QStringLiteral("选择证明图片"),
                QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                QStringLiteral("图片文件 (*.jpg *.jpeg *.png *.webp *.bmp)"));
            if (!path.isEmpty()) m_regProofEdit->setText(QDir::cleanPath(path));
        });
        connect(m_regCameraButton, &QPushButton::clicked,
                this, &MainWindow::captureProofWithCamera);
        connect(m_regNameEdit, &QLineEdit::textChanged,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_regDeptCombo->lineEdit(), &QLineEdit::textChanged,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_regClassCombo->lineEdit(), &QLineEdit::textChanged,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_regNewClassCombo->lineEdit(), &QLineEdit::textChanged,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_regProofEdit, &QLineEdit::textChanged,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_chkShell, &QCheckBox::toggled,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_chkRope, &QCheckBox::toggled,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_chkPhotoPrint, &QCheckBox::toggled,
                this, &MainWindow::updateRegistrationFormState);
        connect(m_regSuggestionList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item){
            if (!item) return;
            onRegStudentPicked(m_regSuggestionList->row(item));
            hideRegSuggestions();
        });
        connect(m_submitRegBtn, &QPushButton::clicked, this, &MainWindow::onSubmitRegistration);
        connect(m_regNameEdit, &QLineEdit::returnPressed, this, &MainWindow::onSubmitRegistration);
        connect(m_regImportBtn, &QPushButton::clicked, this, &MainWindow::onImportRegistrations);
        connect(m_regTemplateBtn, &QPushButton::clicked, this, &MainWindow::onGenerateRegTemplate);
        connect(m_regResendBtn, &QPushButton::clicked, this, &MainWindow::onResendRegRecords);
        connect(m_regDelBtn, &QPushButton::clicked, this, &MainWindow::onDeleteRegRecords);
        connect(m_regTable, &QTableWidget::cellDoubleClicked, this,
                [this](int row, int){ openPaymentForTask(row); });
        connect(m_regTable, &QTableWidget::customContextMenuRequested,
                this, &MainWindow::onRegTaskContextMenu);
        applyRegistrationReasonDefaults();
        updateRegistrationFormState();
    }

}
