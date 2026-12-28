#include "mainwindow.h"
#include "combofilter.h"
#include "networkaddresses.h"
#include "uikit.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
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

namespace {

class DiscoveryProbeOnClickFilter final : public QObject
{
public:
    DiscoveryProbeOnClickFilter(QWidget *target, std::function<void()> onProbe)
        : QObject(target), m_onProbe(std::move(onProbe))
    {
        if (target) target->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonPress) {
            if (m_onProbe) m_onProbe();
        }
        return false;
    }

private:
    std::function<void()> m_onProbe;
};

class RegistrationResponsiveFilter final : public QObject
{
public:
    struct Refs {
        QWidget *page = nullptr;
        QVBoxLayout *root = nullptr;
        QWidget *contentWrap = nullptr;
        QGroupBox *formGrp = nullptr;
        QFormLayout *form = nullptr;
        QPushButton *faceButton = nullptr;
        QPushButton *submitButton = nullptr;
        QPushButton *clearFilterButton = nullptr;
        QPushButton *fullscreenButton = nullptr;
        QList<QWidget *> fields;
        std::function<void()> onRelayout;
    };

    explicit RegistrationResponsiveFilter(Refs refs)
        : QObject(refs.page), m_refs(std::move(refs))
    {
        if (m_refs.page)
            m_refs.page->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_refs.page
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            applyLayout();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void applyLayout()
    {
        if (!m_refs.page || !m_refs.contentWrap) return;
        const int w = m_refs.page->width();
        const int h = m_refs.page->height();
        if (w <= 0 || h <= 0) return;

        // 将缩放量化为离散档位，避免拖动窗口边缘时每个像素都触发整页重排与重绘闪烁
        const double scale = qBound(0.88, qMin(w / 1200.0, h / 760.0), 1.32);
        const int tier = qRound(scale * 12.0);
        if (tier == m_lastTier) return;
        m_lastTier = tier;

        m_refs.page->setUpdatesEnabled(false);
        const double s = tier / 12.0;
        const int marginH = qRound(20 * s);
        const int marginV = qRound(14 * s);
        if (m_refs.root) {
            m_refs.root->setContentsMargins(marginH, marginV, marginH, marginV);
            m_refs.root->setSpacing(qRound(10 * s));
        }

        const int fieldH = qRound(34 * s);
        for (QWidget *field : std::as_const(m_refs.fields)) {
            if (field && field->minimumHeight() != fieldH)
                field->setMinimumHeight(fieldH);
        }

        if (m_refs.faceButton) {
            const int fh = qRound(52 * s);
            if (m_refs.faceButton->minimumHeight() != fh)
                m_refs.faceButton->setMinimumHeight(fh);
            QFont f = m_refs.faceButton->font();
            const int px = qRound(16 * s);
            if (f.pixelSize() != px || !f.bold()) {
                f.setPixelSize(px);
                f.setBold(true);
                m_refs.faceButton->setFont(f);
            }
        }
        if (m_refs.submitButton) {
            m_refs.submitButton->setMinimumHeight(qRound(38 * s));
            m_refs.submitButton->setMinimumWidth(qRound(132 * s));
        }
        if (m_refs.clearFilterButton) {
            m_refs.clearFilterButton->setMinimumHeight(qRound(28 * s));
        }
        if (m_refs.form) {
            const int fm = qRound(20 * s);
            m_refs.form->setContentsMargins(fm, qRound(16 * s), fm, fm);
            m_refs.form->setHorizontalSpacing(qRound(14 * s));
            m_refs.form->setVerticalSpacing(qRound(10 * s));
        }
        if (m_refs.onRelayout)
            m_refs.onRelayout();
        m_refs.page->setUpdatesEnabled(true);
    }

    int m_lastTier = -1;
    Refs m_refs;
};

} // namespace

void MainWindow::buildRegistrationPage()
{
    // ======================= TAB4 登记 (从机) =======================
    {
        m_regPage = new QWidget;
        auto *root = new QVBoxLayout(m_regPage);
        root->setContentsMargins(20, 16, 20, 16);
        root->setSpacing(10);

        auto *pageHeading = new QHBoxLayout;
        auto *title = new QLabel(QStringLiteral("信息登记"));
        title->setObjectName(QStringLiteral("registrationTitle"));
        UiKit::setRole(title, QStringLiteral("title"));
        pageHeading->addWidget(title);
        pageHeading->addStretch(1);
        auto *fsBtn = new UiKit::ProximityIconButton(m_regPage, m_regPage);
        fsBtn->setObjectName(QStringLiteral("registrationFullscreenButton"));
        m_regFullscreenBtn = fsBtn;
        if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_FULLSCREEN_HOVER"))
            fsBtn->setForceVisible(true);
        updateRegistrationFullscreenButton();
        pageHeading->addWidget(m_regFullscreenBtn, 0, Qt::AlignVCenter);
        root->addLayout(pageHeading);

        m_regSuccessBanner = new QLabel;
        m_regSuccessBanner->setObjectName(QStringLiteral("registrationSuccessBanner"));
        m_regSuccessBanner->setAlignment(Qt::AlignCenter);
        m_regSuccessBanner->setWordWrap(true);
        m_regSuccessBanner->setMinimumHeight(44);
        UiKit::setRole(m_regSuccessBanner, QStringLiteral("bannerOk"));
        m_regSuccessBanner->hide();
        root->addWidget(m_regSuccessBanner);

        // --- 连接面板: 主机 IP 在此填写，统一端口在设置页配置 ---
        m_regConnectionHost = new QWidget;
        auto *connectionHostLayout = new QVBoxLayout(m_regConnectionHost);
        connectionHostLayout->setContentsMargins(0, 0, 0, 0);
        m_regConnectionGroup = new QGroupBox(QStringLiteral("连接管理端后开始登记"));
        auto *connL = new QHBoxLayout(m_regConnectionGroup);
        connL->setContentsMargins(12, 10, 12, 10);
        connL->setSpacing(8);
        connL->addWidget(new QLabel(QStringLiteral("管理端地址")));
        m_masterIpCombo = new QComboBox;
        m_masterIpCombo->setEditable(true);
        m_masterIpCombo->setInsertPolicy(QComboBox::NoInsert);
        m_masterIpCombo->setMinimumWidth(260);
        m_masterIpCombo->setMinimumHeight(34);
        m_masterIpCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_masterIpCombo->lineEdit()->setPlaceholderText(QStringLiteral("自动嗅探管理端，或输入 IP:端口"));
        m_masterIpCombo->setEditText(m_slaveHost);
        connL->addWidget(m_masterIpCombo);
        new DiscoveryProbeOnClickFilter(m_masterIpCombo, [this] {
            if (m_masterDiscovery) m_masterDiscovery->probeNow();
        });
        connect(m_masterIpCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
            const QString endpoint = m_masterIpCombo->itemData(idx).toString().trimmed();
            if (endpoint.isEmpty()) return;
            m_masterIpCombo->setEditText(endpoint);
            QString host;
            int port = m_slavePort;
            if (parseRegistrationEndpoint(endpoint, host, port) && m_connectionPortLabel)
                m_connectionPortLabel->setText(QStringLiteral("端口: %1").arg(port));
        });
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

        // --- 独立大按钮：人脸识别（位于登记表单外部） ---
        auto *contentWrap = new QWidget;
        contentWrap->setMinimumWidth(520);
        contentWrap->setMaximumWidth(1080);
        contentWrap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *contentCol = new QVBoxLayout(contentWrap);
        contentCol->setContentsMargins(0, 0, 0, 0);
        contentCol->setSpacing(12);

        auto *faceButton = new QPushButton(QStringLiteral("人脸识别"));
        faceButton->setObjectName(QStringLiteral("registrationFaceButton"));
        faceButton->setMinimumHeight(52);
        faceButton->setCursor(Qt::PointingHandCursor);
        faceButton->setToolTip(QStringLiteral("拍摄正脸，从管理端人员照片中查找档案"));
        faceButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        UiKit::setButtonVariant(faceButton, QStringLiteral("face"));
        connect(faceButton, &QPushButton::clicked, this, &MainWindow::registerByFace);
        contentCol->addWidget(faceButton);

        // --- 登记表单 ---
        auto *formGrp = new QGroupBox(QStringLiteral("登记信息"));
        formGrp->setObjectName(QStringLiteral("registrationFormCard"));
        formGrp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *form = new QFormLayout(formGrp);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setContentsMargins(20, 18, 20, 18);
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(10);
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

        m_regCompletionLabel = new QLabel(QStringLiteral("请完成必填项"));
        m_regCompletionLabel->setObjectName(QStringLiteral("registrationCompletion"));
        UiKit::setTone(m_regCompletionLabel, QStringLiteral("warn"));
        m_refreshClassBtn = new QPushButton(QStringLiteral("清除筛选"));
        m_refreshClassBtn->setToolTip(QStringLiteral("清除当前专业部和班级筛选条件"));
        UiKit::setButtonVariant(m_refreshClassBtn, QStringLiteral("ghost"));
        auto *formTopRow = new QHBoxLayout;
        formTopRow->setContentsMargins(0, 0, 0, 0);
        formTopRow->addWidget(m_regCompletionLabel, 1);
        formTopRow->addWidget(m_refreshClassBtn, 0, Qt::AlignRight);
        form->addRow(formTopRow);

        m_regDeptCombo = new QComboBox;
        m_regDeptCombo->setMinimumWidth(160);
        m_regDeptCombo->setMinimumHeight(34);
        m_regDeptCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        enableComboFilter(m_regDeptCombo);
        m_regDeptCombo->lineEdit()->setPlaceholderText(QStringLiteral("请选择或输入专业部"));
        m_regDeptCombo->setCurrentIndex(-1);
        m_regDeptCombo->clearEditText();
        m_regClassCombo = new QComboBox;
        m_regClassCombo->setMinimumWidth(160);
        m_regClassCombo->setMinimumHeight(34);
        m_regClassCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        enableComboFilter(m_regClassCombo);
        m_regClassCombo->lineEdit()->setPlaceholderText(QStringLiteral("请选择或输入班级"));
        form->addRow(QStringLiteral("专业部:"), m_regDeptCombo);
        form->addRow(QStringLiteral("班级:"), m_regClassCombo);

        m_regNameEdit = new QLineEdit;
        m_regNameEdit->setPlaceholderText(QStringLiteral("输入姓名搜索，并从候选中选择人员档案"));
        m_regNameEdit->setClearButtonEnabled(true);
        m_regNameEdit->setMinimumWidth(160);
        m_regNameEdit->setMinimumHeight(34);
        m_regNameEdit->installEventFilter(this);
        m_regSearchHint = new QLabel(QStringLiteral("连接管理端后，输入姓名即可搜索"));
        m_regSearchHint->setObjectName(QStringLiteral("regFieldHint"));
        UiKit::setTone(m_regSearchHint, QStringLiteral("muted"));
        m_regSearchHint->hide();
        auto *nameColumn = new QVBoxLayout;
        nameColumn->setContentsMargins(0, 0, 0, 0);
        nameColumn->setSpacing(4);
        nameColumn->addWidget(m_regNameEdit);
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
        m_regGenderCombo->setMinimumWidth(100);
        m_regGenderCombo->setMaximumWidth(220);
        m_regGenderCombo->setMinimumHeight(34);
        form->addRow(QStringLiteral("性别:"), m_regGenderCombo);

        m_regReasonCombo = new QComboBox;
        m_regReasonCombo->addItem(QStringLiteral("请选择"), QString());
        m_regReasonCombo->addItem(QStringLiteral("损坏或丢失"), QStringLiteral("损坏或丢失"));
        m_regReasonCombo->addItem(QStringLiteral("更改住宿/走读"), QStringLiteral("更改住宿/走读"));
        m_regReasonCombo->addItem(QStringLiteral("更换班级"), QStringLiteral("更换班级"));
        m_regReasonCombo->setMinimumWidth(160);
        m_regReasonCombo->setMaximumWidth(480);
        m_regReasonCombo->setMinimumHeight(34);
        form->addRow(QStringLiteral("原因*:"), m_regReasonCombo);

        m_regNewClassRow = new QWidget;
        auto *newClassLayout = new QHBoxLayout(m_regNewClassRow);
        newClassLayout->setContentsMargins(0, 0, 0, 0);
        m_regNewClassCombo = new QComboBox;
        m_regNewClassCombo->setMinimumWidth(160);
        m_regNewClassCombo->setMinimumHeight(34);
        m_regNewClassCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        enableComboFilter(m_regNewClassCombo);
        m_regNewClassCombo->lineEdit()->setPlaceholderText(QStringLiteral("请选择或输入新班级"));
        m_regNewClassCombo->setCurrentIndex(-1);
        m_regNewClassCombo->clearEditText();
        newClassLayout->addWidget(m_regNewClassCombo, 1);
        m_regNewClassLabel = new QLabel(QStringLiteral("新班级*:"));
        form->addRow(m_regNewClassLabel, m_regNewClassRow);
        m_regNewClassLabel->hide();
        m_regNewClassRow->hide();

        m_regRemarkEdit = new QLineEdit;
        m_regRemarkEdit->setPlaceholderText(QStringLiteral("可填写特殊要求或其他说明"));
        m_regRemarkEdit->setClearButtonEnabled(true);
        m_regRemarkEdit->setMinimumWidth(160);
        m_regRemarkEdit->setMinimumHeight(34);
        form->addRow(QStringLiteral("备注:"), m_regRemarkEdit);

        m_regProofRow = new QWidget;
        auto *proofLayout = new QHBoxLayout(m_regProofRow);
        proofLayout->setContentsMargins(0, 0, 0, 0);
        proofLayout->setSpacing(6);
        m_regProofEdit = new QLineEdit;
        m_regProofEdit->setReadOnly(true);
        m_regProofEdit->setPlaceholderText(QStringLiteral("请选择证明图片（必填）"));
        m_regProofEdit->setMinimumHeight(34);
        m_regProofButton = new QPushButton(QStringLiteral("选择…"));
        m_regCameraButton = new QPushButton(QStringLiteral("拍照…"));
        m_regProofButton->setMinimumHeight(34);
        m_regCameraButton->setMinimumHeight(34);
        proofLayout->addWidget(m_regProofEdit, 1);
        proofLayout->addWidget(m_regProofButton);
        proofLayout->addWidget(m_regCameraButton);
        m_regProofLabel = new QLabel(QStringLiteral("证明*:"));
        form->addRow(m_regProofLabel, m_regProofRow);
        m_regProofLabel->hide();
        m_regProofRow->hide();

        auto *optRow = new QHBoxLayout;
        optRow->setSpacing(12);
        m_regDayRadio = new QRadioButton(QStringLiteral("走读"));
        m_regBoardRadio = new QRadioButton(QStringLiteral("住宿"));
        m_regDayRadio->setChecked(true);
        auto *regGroup = new QButtonGroup(this);
        regGroup->addButton(m_regDayRadio);
        regGroup->addButton(m_regBoardRadio);
        optRow->addWidget(m_regDayRadio);
        optRow->addWidget(m_regBoardRadio);
        optRow->addSpacing(16);
        optRow->addWidget(new QLabel(QStringLiteral("配件:")));
        auto *cardCheck = new QCheckBox(QStringLiteral("卡片"));
        cardCheck->setChecked(true);
        cardCheck->setEnabled(false);
        cardCheck->setToolTip(QStringLiteral("每条登记任务固定包含卡片"));
        m_chkShell = new QCheckBox(QStringLiteral("卡壳"));
        m_chkRope = new QCheckBox(QStringLiteral("挂绳"));
        m_chkPhotoPrint = new QCheckBox(QStringLiteral("打印照片"));
        optRow->addWidget(cardCheck);
        optRow->addWidget(m_chkShell);
        optRow->addWidget(m_chkRope);
        optRow->addWidget(m_chkPhotoPrint);
        optRow->addStretch(1);
        m_regPaymentPreview = new QLabel;
        m_regPaymentPreview->setObjectName(QStringLiteral("regPaymentPreview"));
        UiKit::setTone(m_regPaymentPreview, QStringLiteral("muted"));
        m_regPaymentPreview->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        optRow->addWidget(m_regPaymentPreview);
        m_submitRegBtn = new QPushButton(QStringLiteral("登记"));
        m_submitRegBtn->setObjectName(QStringLiteral("regPrimaryButton"));
        m_submitRegBtn->setMinimumHeight(38);
        m_submitRegBtn->setMinimumWidth(132);
        m_submitRegBtn->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        UiKit::setButtonVariant(m_submitRegBtn, QStringLiteral("primary"));
        optRow->addWidget(m_submitRegBtn);
        form->addRow(optRow);

        contentCol->addWidget(formGrp);
        auto *formCenter = new QHBoxLayout;
        formCenter->addStretch(1);
        formCenter->addWidget(contentWrap, 10, Qt::AlignTop);
        formCenter->addStretch(1);
        root->addLayout(formCenter, 1);
        root->addStretch(1);

        new RegistrationResponsiveFilter({
            m_regPage,
            root,
            contentWrap,
            formGrp,
            form,
            faceButton,
            m_submitRegBtn,
            m_refreshClassBtn,
            m_regFullscreenBtn,
            {m_regDeptCombo, m_regClassCombo, m_regNameEdit, m_regGenderCombo,
             m_regReasonCombo, m_regNewClassCombo, m_regRemarkEdit,
             m_regProofEdit, m_regProofButton, m_regCameraButton},
            [this] {
                if (m_regSuggestionPopup && m_regSuggestionPopup->isVisible())
                    showRegSuggestions();
            }
        });

        // --- 本地登记记录：与自助填写流程分离，放入独立标签页 ---
        m_regRecordsPage = new QWidget;
        auto *recordsRoot = new QVBoxLayout(m_regRecordsPage);
        recordsRoot->setContentsMargins(12, 12, 12, 12);
        recordsRoot->setSpacing(8);
        auto *recordsTitle = new QLabel(QStringLiteral("本地登记记录"));
        UiKit::setRole(recordsTitle, QStringLiteral("title"));
        recordsRoot->addWidget(recordsTitle);
        auto *recBtnRow = new QHBoxLayout;
        recBtnRow->setSpacing(6);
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
        m_regTable->setObjectName(QStringLiteral("regRecordTable"));
        m_regTable->setHorizontalHeaderLabels({
            QStringLiteral("勾选"), QStringLiteral("姓名"), QStringLiteral("专业部"),
            QStringLiteral("班级"),
            QStringLiteral("走读/住宿"), QStringLiteral("配件"), QStringLiteral("原因"),
            QStringLiteral("证明"), QStringLiteral("状态"), QStringLiteral("付款"),
            QStringLiteral("提交时间"), QStringLiteral("备注")
        });
        m_regTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_regTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_regTable->setContextMenuPolicy(Qt::CustomContextMenu);
        const QVector<UiKit::ColumnSpec> regSpecs = {
            {0, 36, 0, 36},
            {1, 68, 8},
            {2, 88, 11},
            {3, 92, 12},
            {4, 64, 7},
            {5, 86, 10},
            {6, 82, 10},
            {7, 84, 10},
            {8, 62, 7},
            {9, 46, 5},
            {10, 114, 14},
            {11, 86, 10},
        };
        UiKit::configureTable(m_regTable, regSpecs, true);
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
            updateRegistrationFullscreenButton();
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
        for (QWidget *w : {static_cast<QWidget *>(m_regFullscreenBtn),
                           static_cast<QWidget *>(m_refreshClassBtn),
                           static_cast<QWidget *>(m_regImportBtn),
                           static_cast<QWidget *>(m_regTemplateBtn),
                           static_cast<QWidget *>(m_regResendBtn),
                           static_cast<QWidget *>(m_regDelBtn)}) {
            UiKit::setTabStop(w, false);
        }
        connect(m_regTable, &QTableWidget::cellDoubleClicked, this,
                [this](int row, int){ openPaymentForTask(row); });
        connect(m_regTable, &QTableWidget::customContextMenuRequested,
                this, &MainWindow::onRegTaskContextMenu);
        applyRegistrationReasonDefaults();
        updateRegistrationFormState();
    }

}
