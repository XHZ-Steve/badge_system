#include "mainwindow.h"
#include "badgepreviewwidgets.h"
#include "badgetaglineedit.h"
#include "combofilter.h"
#include "tableheaderbehavior.h"
#include "tablestatusdelegate.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>

static void setSpin(QSpinBox *s, int v, int min, int max)
{
    s->setRange(min, max);
    s->setSuffix(QStringLiteral(""));
    s->setValue(v);
}

static QSpinBox *makeSpin(int v, int min, int max)
{
    auto *s = new QSpinBox;
    setSpin(s, v, min, max);
    return s;
}

void MainWindow::buildBadgePage()
{
    // ======================= TAB2 胸卡制作 =======================
    {
        auto *w = new QWidget;
        auto *root = new QHBoxLayout(w);
        auto *pageSplit = new QSplitter(Qt::Horizontal);
        pageSplit->setChildrenCollapsible(false);
        pageSplit->setHandleWidth(7);

        // --- 左侧: 筛选选择器 + 列表 ---
        auto *leftBox = new QWidget;
        auto *leftL = new QVBoxLayout(leftBox);
        leftL->setContentsMargins(4, 4, 4, 4);

        auto *filterGrp = new QGroupBox(QStringLiteral("选择与设置"));
        auto *fl = new QFormLayout(filterGrp);
        auto *selectorPanel = new QGroupBox(QStringLiteral("筛选选择器"));
        auto *sl = new QFormLayout(selectorPanel);
        m_badgeDeptCombo = new QComboBox; m_badgeDeptCombo->setMinimumWidth(220);
        m_badgeClassCombo = new QComboBox; m_badgeClassCombo->setMinimumWidth(220);
        m_badgeNameCombo = new QComboBox; m_badgeNameCombo->setMinimumWidth(220);
        m_badgeDeptCombo->setEditable(true);
        m_badgeClassCombo->setEditable(true);
        auto *badgeDeptTagEdit = new BadgeTagLineEdit(m_badgeDeptCombo);
        auto *badgeClassTagEdit = new BadgeTagLineEdit(m_badgeClassCombo);
        m_badgeDeptCombo->setLineEdit(badgeDeptTagEdit);
        m_badgeClassCombo->setLineEdit(badgeClassTagEdit);
        // 下拉支持直接输入文字过滤候选
        enableComboFilter(m_badgeDeptCombo);
        enableComboFilter(m_badgeClassCombo);
        enableComboFilter(m_badgeNameCombo);
        m_badgeDeptCombo->lineEdit()->setPlaceholderText(QStringLiteral("全部专业部"));
        m_badgeClassCombo->lineEdit()->setPlaceholderText(QStringLiteral("全部班级"));
        m_badgeNameCombo->lineEdit()->setPlaceholderText(QStringLiteral(" 全部姓名"));
        m_badgeDeptCombo->lineEdit()->setClearButtonEnabled(false);
        m_badgeClassCombo->lineEdit()->setClearButtonEnabled(false);
        m_badgeNameCombo->lineEdit()->setClearButtonEnabled(true);
        sl->addRow(QStringLiteral("专业部:"), m_badgeDeptCombo);
        sl->addRow(QStringLiteral("班级:"), m_badgeClassCombo);
        sl->addRow(QStringLiteral("姓名:"), m_badgeNameCombo);
        auto *rowBoarding = new QHBoxLayout;
        m_chkDay = new QCheckBox(QStringLiteral("走读")); m_chkDay->setChecked(false);
        m_chkBoard = new QCheckBox(QStringLiteral("住宿")); m_chkBoard->setChecked(false);
        rowBoarding->addWidget(new QLabel(QStringLiteral("住宿类型:")));
        rowBoarding->addWidget(m_chkDay);
        rowBoarding->addWidget(m_chkBoard);
        rowBoarding->addStretch(1);
        auto *clearBadgeFiltersBtn = new QPushButton(QStringLiteral("清除筛选"));
        clearBadgeFiltersBtn->setToolTip(QStringLiteral("清除专业部、班级、姓名、住宿类型及关键字筛选"));
        clearBadgeFiltersBtn->setMaximumWidth(84);
        rowBoarding->addWidget(clearBadgeFiltersBtn);
        sl->addRow(rowBoarding);
        // 关键字模糊搜索: 输入即过滤 (姓名/班级/专业部), 支持空格分隔多词组合
        m_badgeSearchEdit = new QLineEdit;
        m_badgeSearchEdit->setPlaceholderText(QStringLiteral("输入关键字实时过滤，空格分隔多词(如: 计 张)"));
        m_badgeSearchEdit->setClearButtonEnabled(true);
        sl->addRow(QStringLiteral("关键字:"), m_badgeSearchEdit);
        fl->addRow(selectorPanel);

        m_photoDirEdit = new QLineEdit;
        m_photoDirEdit->setPlaceholderText(QStringLiteral("照片目录(可留空)"));
        m_browsePhotoBtn = new QPushButton(QStringLiteral("浏览.."));
        auto *rowPhoto = new QHBoxLayout;
        rowPhoto->addWidget(m_photoDirEdit, 1);
        rowPhoto->addWidget(m_browsePhotoBtn);
        fl->addRow(QStringLiteral("照片目录:"), rowPhoto);

        leftL->addWidget(filterGrp);

        // 胸卡列表
        m_badgeTable = new QTableWidget(0, 6);
        preserveTableStatusOnSelection(m_badgeTable);
        m_badgeTable->setHorizontalHeaderLabels({
            QStringLiteral("选"), QStringLiteral("姓名"), QStringLiteral("班级"),
            QStringLiteral("专业部"), QStringLiteral("性别"), QStringLiteral("走读/住宿")
        });
        m_badgeTable->verticalHeader()->setVisible(false);
        // 单元格级选择: 支持单独选中某个值, 配合右键/滑动批量操作
        m_badgeTable->setSelectionBehavior(QAbstractItemView::SelectItems);
        m_badgeTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_badgeTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_badgeTable->setContextMenuPolicy(Qt::CustomContextMenu);
        auto *badgeHeader = m_badgeTable->horizontalHeader();
        badgeHeader->setSectionResizeMode(QHeaderView::Interactive);
        badgeHeader->setMinimumSectionSize(40);
        badgeHeader->setStretchLastSection(true);
        const int badgeWidths[] = {45, 110, 150, 150, 65, 100};
        for (int column = 0; column < m_badgeTable->columnCount(); ++column)
            m_badgeTable->setColumnWidth(column, badgeWidths[column]);
        m_badgeTable->setSortingEnabled(true);
        m_badgeTable->horizontalHeader()->setSectionsClickable(true);
        m_badgeTable->horizontalHeader()->setSortIndicatorShown(true);
        m_badgeTable->horizontalHeader()->setSortIndicator(1, Qt::AscendingOrder);
        m_badgeTable->sortItems(1, Qt::AscendingOrder);
        enableCheckableHeaderToggle(m_badgeTable);
        leftL->addWidget(m_badgeTable, 1);

        // 底部按钮
        auto *btnRow1 = new QHBoxLayout;
        m_selectAllBadge = new QPushButton(QStringLiteral("全选"));
        m_clearBadge = new QPushButton(QStringLiteral("清空选择"));
        m_batchEditBtn = new QPushButton(QStringLiteral("编辑学生"));
        auto *photoRecognition = new QPushButton(QStringLiteral("照片识别"));
        photoRecognition->setObjectName(QStringLiteral("badgePhotoRecognition"));
        photoRecognition->setToolTip(QStringLiteral("用摄像头识别实体照片，确认后勾选对应胸卡"));
        btnRow1->addWidget(m_selectAllBadge);
        btnRow1->addWidget(m_clearBadge);
        btnRow1->addWidget(m_batchEditBtn);
        btnRow1->addStretch(1);
        btnRow1->addWidget(photoRecognition);
        m_exportSelectedBtn = new QPushButton(QStringLiteral("导出选中"));
        m_printBtn = new QPushButton(QStringLiteral("打印"));
        btnRow1->addWidget(m_exportSelectedBtn);
        btnRow1->addWidget(m_printBtn);
        leftL->addLayout(btnRow1);

        // --- 右侧: 版面设置 + 预览 ---
        auto *rightBox = new QWidget;
        auto *rightL = new QVBoxLayout(rightBox);
        rightL->setContentsMargins(4, 4, 4, 4);

        auto *grp = new QGroupBox(QStringLiteral("版面与预览"));
        auto *grpL = new QVBoxLayout(grp);

        auto *layoutGrp = new QGroupBox(QStringLiteral("版面设置"));
        auto *layoutSettings = new QVBoxLayout(layoutGrp);
        auto *fields = new QGridLayout;
        fields->setHorizontalSpacing(10);
        fields->setVerticalSpacing(6);
        fields->setColumnStretch(1, 1);
        fields->setColumnStretch(3, 1);
        layoutSettings->addLayout(fields);
        m_photoXEdit = makeSpin(268, 0, 2000); m_photoYEdit = makeSpin(80, 0, 2000);
        m_photoWEdit = makeSpin(300, 50, 2000); m_photoHEdit = makeSpin(400, 50, 2000);
        m_deptXEdit = makeSpin(295, 0, 2000); m_deptYEdit = makeSpin(965, 0, 2000);
        m_classXEdit = makeSpin(702, 0, 2000); m_classYEdit = makeSpin(965, 0, 2000);
        m_nameXEdit = makeSpin(280, 0, 2000); m_nameYEdit = makeSpin(1052, 0, 2000);
        m_nameSizeEdit = makeSpin(40, 10, 200); m_deptSizeEdit = makeSpin(32, 10, 200);
        m_classSizeEdit = makeSpin(32, 10, 200);
        m_bgModeCombo = new QComboBox;
        m_bgModeCombo->addItem(QStringLiteral("自适应"), 0);
        m_bgModeCombo->addItem(QStringLiteral("走读"), 2);
        m_bgModeCombo->addItem(QStringLiteral("住宿"), 3);
        m_bgModeCombo->setCurrentIndex(0);
        m_maker.setBgMode(0); // 初始化同步, 确保预览立即按学生类型加载背景

        m_layoutPresetCombo = new QComboBox;
        m_layoutPresetCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_layoutPresetCombo->setMinimumContentsLength(8);
        m_cardSizeCombo = new QComboBox;
        m_cardSizeCombo->setObjectName(QStringLiteral("layoutCardSize"));
        m_cardSizeCombo->addItem(QStringLiteral("原版 70.1 × 105.1 mm"), BadgeCardSize::defaultSize());
        m_cardSizeCombo->addItem(QStringLiteral("CR80 竖版 54 × 85.6 mm"), QSizeF(54, 85.6));
        m_cardSizeCombo->addItem(QStringLiteral("CR80 横版 85.6 × 54 mm"), QSizeF(85.6, 54));
        m_cardSizeCombo->addItem(QStringLiteral("胸卡 70 × 100 mm"), QSizeF(70, 100));
        m_cardSizeCombo->addItem(QStringLiteral("胸卡 90 × 120 mm"), QSizeF(90, 120));
        m_cardSizeCombo->addItem(QStringLiteral("自定义"));
        m_cardWidthEdit = new QDoubleSpinBox;
        m_cardHeightEdit = new QDoubleSpinBox;
        for (auto *dimension : {m_cardWidthEdit, m_cardHeightEdit}) {
            dimension->setDecimals(2);
            dimension->setSuffix(QStringLiteral(" mm"));
            dimension->setKeyboardTracking(false);
        }
        m_cardWidthEdit->setRange(BadgeCardSize::minSide, BadgeCardSize::maxWidth);
        m_cardHeightEdit->setRange(BadgeCardSize::minSide, BadgeCardSize::maxHeight);
        for (auto *combo : {m_bgModeCombo, m_layoutPresetCombo, m_cardSizeCombo}) {
            combo->setStyleSheet(QStringLiteral(
                "QComboBox { background: palette(base); color: palette(text);"
                " border: 1px solid palette(mid); border-radius: 3px; padding: 0 5px; }"
                "QComboBox:focus { border-color: palette(highlight); }"));
        }
        const int fieldHeight = std::max({m_photoXEdit->sizeHint().height(),
                                          m_bgModeCombo->sizeHint().height(),
                                          m_layoutPresetCombo->sizeHint().height()});
        auto addField = [fieldHeight](QGridLayout *grid, int row, int column,
                                      const QString &title, QWidget *field, int span = 1) {
            auto *label = new QLabel(title);
            label->setBuddy(field);
            field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            field->setMinimumHeight(fieldHeight);
            grid->addWidget(label, row, column);
            grid->addWidget(field, row, column + 1, 1, span);
        };
        addField(fields, 0, 0, QStringLiteral("卡片尺寸"), m_cardSizeCombo, 3);
        addField(fields, 1, 0, QStringLiteral("卡片宽度"), m_cardWidthEdit);
        addField(fields, 1, 2, QStringLiteral("卡片高度"), m_cardHeightEdit);
        addField(fields, 2, 0, QStringLiteral("照片 X"), m_photoXEdit);
        addField(fields, 2, 2, QStringLiteral("照片 Y"), m_photoYEdit);
        addField(fields, 3, 0, QStringLiteral("照片宽"), m_photoWEdit);
        addField(fields, 3, 2, QStringLiteral("照片高"), m_photoHEdit);
        addField(fields, 4, 0, QStringLiteral("专业部 X"), m_deptXEdit);
        addField(fields, 4, 2, QStringLiteral("专业部 Y"), m_deptYEdit);
        addField(fields, 5, 0, QStringLiteral("班级 X"), m_classXEdit);
        addField(fields, 5, 2, QStringLiteral("班级 Y"), m_classYEdit);
        addField(fields, 6, 0, QStringLiteral("姓名 X"), m_nameXEdit);
        addField(fields, 6, 2, QStringLiteral("姓名 Y"), m_nameYEdit);
        addField(fields, 7, 0, QStringLiteral("姓名字号"), m_nameSizeEdit);
        addField(fields, 7, 2, QStringLiteral("专业部字号"), m_deptSizeEdit);
        addField(fields, 8, 0, QStringLiteral("班级字号"), m_classSizeEdit);
        addField(fields, 8, 2, QStringLiteral("预览背景"), m_bgModeCombo);
        syncCardSizeControls(m_maker.layout().cardSizeMm, false);

        auto *savePresetBtn = new QPushButton(QStringLiteral("保存方案"));
        auto *loadPresetBtn = new QPushButton(QStringLiteral("加载"));
        auto *delPresetBtn = new QPushButton(QStringLiteral("删除"));
        auto *exportPresetCodeBtn = new QPushButton(QStringLiteral("导出码"));
        auto *importPresetCodeBtn = new QPushButton(QStringLiteral("导入码"));

        auto *presets = new QGridLayout;
        presets->setHorizontalSpacing(10);
        presets->setVerticalSpacing(6);
        presets->setColumnMinimumWidth(0, fields->itemAtPosition(0, 0)->sizeHint().width());
        presets->setColumnStretch(1, 1);
        presets->setColumnStretch(2, 1);
        addField(presets, 0, 0, QStringLiteral("版面方案"), m_layoutPresetCombo, 2);
        presets->addWidget(savePresetBtn, 0, 3);
        presets->addWidget(loadPresetBtn, 0, 4);
        auto *actions = new QHBoxLayout;
        actions->setSpacing(presets->horizontalSpacing());
        for (auto *button : {delPresetBtn, exportPresetCodeBtn, importPresetCodeBtn})
            actions->addWidget(button, 1);
        presets->addLayout(actions, 1, 1, 1, 4);
        layoutSettings->addLayout(presets);

        grpL->addWidget(layoutGrp);

        // 预览
        m_badgePreview = new BadgeTransformPreview;
        m_badgePreview->setAlignment(Qt::AlignCenter);
        m_badgePreview->setMinimumSize(500, 740);
        m_badgePreview->setStyleSheet(QStringLiteral("QLabel { background-color: #444; }"));
        m_badgePreview->setText(QStringLiteral("选择或勾选学生后自动显示胸卡预览"));
        m_badgePreview->setToolTip(QStringLiteral("拖动元素调整位置，拖动控制点缩放。按住 Shift 对齐。"));
        m_badgePreview->setElementCallback([this, original = BadgeLayout{}, dragging = false]
            (BadgeElement element, const QRect &before, const QRect &after, bool finished) mutable {
            if (finished) {
                dragging = false;
                recordLayoutChange();
                autoPreview();
                updateTaskPreview();
                return;
            }
            if (!dragging) {
                original = m_maker.layout();
                dragging = true;
                return;
            }
            BadgeLayout layout = original;
            auto set = [](QSpinBox *spin, int value) {
                const QSignalBlocker blocker(spin);
                spin->setValue(value);
                return spin->value();
            };
            auto adjustText = [&](int &x, int &y, int &size, QSpinBox *xSpin, QSpinBox *ySpin, QSpinBox *sizeSpin) {
                const bool widthChanged = before.width() != after.width();
                const bool heightChanged = before.height() != after.height();
                const qreal sx = qreal(after.width()) / before.width();
                const qreal sy = qreal(after.height()) / before.height();
                const qreal factor = widthChanged && heightChanged ? qMin(sx, sy) : widthChanged ? sx : sy;
                const int resized = qBound(10, qRound(size * factor), 200);
                const qreal scale = qreal(resized) / size;
                const int nextX = after.x() + qRound((x - before.x()) * scale);
                const int nextY = after.y() + qRound((y - before.y()) * scale);
                x = set(xSpin, nextX);
                y = set(ySpin, nextY);
                size = sizeSpin ? set(sizeSpin, resized) : resized;
            };
            switch (element) {
            case BadgeElement::Background:
                return;
            case BadgeElement::Photo:
                layout.photoX = set(m_photoXEdit, after.x());
                layout.photoY = set(m_photoYEdit, after.y());
                layout.photoW = set(m_photoWEdit, after.width());
                layout.photoH = set(m_photoHEdit, after.height());
                break;
            case BadgeElement::Department:
                adjustText(layout.deptX, layout.deptY, layout.deptSize, m_deptXEdit, m_deptYEdit, m_deptSizeEdit);
                break;
            case BadgeElement::Class:
                adjustText(layout.classX, layout.classY, layout.classSize, m_classXEdit, m_classYEdit, m_classSizeEdit);
                break;
            case BadgeElement::Name:
                adjustText(layout.nameX, layout.nameY, layout.nameSize, m_nameXEdit, m_nameYEdit, m_nameSizeEdit);
                break;
            }
            m_maker.setLayout(layout);
            if (!m_previewTimer.isActive()) m_previewTimer.start();
        });
        auto *scroll = new QScrollArea;
        scroll->setWidget(m_badgePreview);
        scroll->setWidgetResizable(false);
        scroll->setAlignment(Qt::AlignCenter);
        grpL->addWidget(scroll, 1);
        m_badgeZoomOverlay = new BadgeZoomOverlay(scroll->viewport());
        m_badgeZoomOverlay->setZoomChangedCallback([this](int percent) {
            m_badgePreviewZoom = percent;
            refreshBadgePreviewZoom();
        });
        // UI 验收：在总截图前 140ms 注入 Enter，捕获 280ms 入场动画的中间帧。
        if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_ZOOM_ENTER")) {
            QTimer::singleShot(560, scroll->viewport(), [viewport = scroll->viewport()] {
                QEvent enter(QEvent::Enter);
                QApplication::sendEvent(viewport, &enter);
            });
        }

        rightL->addWidget(grp, 1);

        pageSplit->addWidget(leftBox);
        pageSplit->addWidget(rightBox);
        pageSplit->setStretchFactor(0, 1);
        pageSplit->setStretchFactor(1, 1);
        pageSplit->setSizes({610, 610});
        root->addWidget(pageSplit);

        m_tabs->addTab(w, QStringLiteral("胸卡制作"));

        // connect (筛选下拉用 activated, 输入过滤过程不误刷新)
        connect(m_badgeDeptCombo, QOverload<int>::of(&QComboBox::activated), this,
                [this, badgeDeptTagEdit](int index) {
                    const QString value = m_badgeDeptCombo->itemData(index).toString();
                    m_badgeDeptCombo->blockSignals(true);
                    m_badgeDeptCombo->setCurrentIndex(-1);
                    m_badgeDeptCombo->clearEditText();
                    m_badgeDeptCombo->blockSignals(false);
                    badgeDeptTagEdit->addTag(value);
                });
        connect(m_badgeClassCombo, QOverload<int>::of(&QComboBox::activated), this,
                [this, badgeClassTagEdit](int index) {
                    const QString value = m_badgeClassCombo->itemData(index).toString();
                    m_badgeClassCombo->blockSignals(true);
                    m_badgeClassCombo->setCurrentIndex(-1);
                    m_badgeClassCombo->clearEditText();
                    m_badgeClassCombo->blockSignals(false);
                    badgeClassTagEdit->addTag(value);
                });
        connect(m_badgeNameCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::onBadgeNameChanged);
        badgeDeptTagEdit->setTagsChangedCallback([this] { onBadgeDeptChanged(); });
        badgeClassTagEdit->setTagsChangedCallback([this] { onBadgeClassChanged(); });
        connect(badgeDeptTagEdit, &QLineEdit::returnPressed, this, [badgeDeptTagEdit] {
            if (!badgeDeptTagEdit->text().trimmed().isEmpty())
                badgeDeptTagEdit->addTag(badgeDeptTagEdit->text());
        });
        connect(badgeClassTagEdit, &QLineEdit::returnPressed, this, [badgeClassTagEdit] {
            if (!badgeClassTagEdit->text().trimmed().isEmpty())
                badgeClassTagEdit->addTag(badgeClassTagEdit->text());
        });
        connect(m_chkDay, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state){
            if (state == Qt::Checked) {
                m_chkBoard->blockSignals(true);
                m_chkBoard->setChecked(false);
                m_chkBoard->blockSignals(false);
            }
            onBadgeBoardingChanged();
        });
        connect(m_chkBoard, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state){
            if (state == Qt::Checked) {
                m_chkDay->blockSignals(true);
                m_chkDay->setChecked(false);
                m_chkDay->blockSignals(false);
            }
            onBadgeBoardingChanged();
        });
        connect(clearBadgeFiltersBtn, &QPushButton::clicked, this, [this] {
            if (auto *tags = comboTagEdit(m_badgeDeptCombo)) tags->clearTags(false);
            if (auto *tags = comboTagEdit(m_badgeClassCombo)) tags->clearTags(false);
            for (QComboBox *combo : {m_badgeDeptCombo, m_badgeClassCombo, m_badgeNameCombo}) {
                combo->blockSignals(true);
                combo->setCurrentIndex(-1);
                combo->clearEditText();
                combo->blockSignals(false);
            }
            m_chkDay->blockSignals(true); m_chkDay->setChecked(false); m_chkDay->blockSignals(false);
            m_chkBoard->blockSignals(true); m_chkBoard->setChecked(false); m_chkBoard->blockSignals(false);
            m_badgeSearchEdit->blockSignals(true); m_badgeSearchEdit->clear(); m_badgeSearchEdit->blockSignals(false);
            refreshFilters();
            showTempStatus(QStringLiteral("胸卡筛选已清除"));
        });
        connect(m_browsePhotoBtn, &QPushButton::clicked, this, &MainWindow::onBrowsePhotoDir);
        connect(m_exportSelectedBtn, &QPushButton::clicked, this, &MainWindow::onExportSingle);
        connect(m_printBtn, &QPushButton::clicked, this, &MainWindow::onPrint);
        connect(photoRecognition, &QPushButton::clicked, this, &MainWindow::makeBadgeByPhoto);
        connect(m_batchEditBtn, &QPushButton::clicked, this, &MainWindow::onBatchEdit);
        connect(m_selectAllBadge, &QPushButton::clicked, this, [this]{
            m_badgeTable->blockSignals(true);
            for (int i = 0; i < m_badgeTable->rowCount(); ++i) {
                auto *item = m_badgeTable->item(i, 0);
                if (item) item->setCheckState(Qt::Checked);
            }
            m_badgeTable->blockSignals(false);
            updateBadgeEditButton();
            updateTabStatus();
            autoPreview();
        });
        connect(m_clearBadge, &QPushButton::clicked, this, [this]{
            m_badgeTable->blockSignals(true);
            for (int i = 0; i < m_badgeTable->rowCount(); ++i) {
                auto *item = m_badgeTable->item(i, 0);
                if (item) item->setCheckState(Qt::Unchecked);
            }
            m_badgeTable->blockSignals(false);
            updateBadgeEditButton();
            updateTabStatus();
            autoPreview();
        });
        connect(m_badgeTable, &QTableWidget::currentCellChanged, this, &MainWindow::onBadgeSelectionChanged);
        connect(m_badgeTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it){
            if (it && it->column() == 0) {
                updateBadgeEditButton();
                autoPreview();
                // 勾选数实时刷新到状态栏(便于调试)
                if (m_tabs && m_tabs->currentIndex() == 1)
                    updateTabStatus();
            }
        });
        connect(m_photoDirEdit, &QLineEdit::textChanged, this, [this]{ autoPreview(); });
        auto onLayoutChg = [this] {
            onLayoutChanged();
            recordLayoutChange();
        };
        for (QSpinBox *s : {m_photoXEdit, m_photoYEdit, m_photoWEdit, m_photoHEdit,
             m_deptXEdit, m_deptYEdit, m_classXEdit, m_classYEdit,
             m_nameXEdit, m_nameYEdit, m_nameSizeEdit, m_deptSizeEdit, m_classSizeEdit}) {
            connect(s, QOverload<int>::of(&QSpinBox::valueChanged), onLayoutChg);
        }
        connect(savePresetBtn, &QPushButton::clicked, this, &MainWindow::onSaveLayoutPreset);
        connect(loadPresetBtn, &QPushButton::clicked, this, &MainWindow::onLoadLayoutPreset);
        connect(delPresetBtn, &QPushButton::clicked, this, &MainWindow::onDeleteLayoutPreset);
        connect(exportPresetCodeBtn, &QPushButton::clicked, this, &MainWindow::onExportLayoutCode);
        connect(importPresetCodeBtn, &QPushButton::clicked, this, &MainWindow::onImportLayoutCode);
        // 版面预览背景: 应用模式并刷新预览
        connect(m_bgModeCombo, QOverload<int>::of(&QComboBox::activated), this, [this]{
            m_maker.setBgMode(m_bgModeCombo->currentData().toInt());
            recordLayoutChange();
            autoPreview();
            updateTaskPreview();
        });
        const auto applyCardSize = [this, onLayoutChg] {
            BadgeLayout layout = m_maker.layout();
            layout.cardSizeMm = QSizeF(m_cardWidthEdit->value(), m_cardHeightEdit->value());
            m_maker.setLayout(layout);
            onLayoutChg();
        };
        connect(m_cardSizeCombo, &QComboBox::currentIndexChanged, this, [this, applyCardSize] {
            const QSizeF preset = m_cardSizeCombo->currentData().toSizeF();
            const bool custom = !BadgeCardSize::isValid(preset);
            syncCardSizeControls(custom ? m_maker.layout().cardSizeMm : preset, custom);
            applyCardSize();
        });
        for (auto *dimension : {m_cardWidthEdit, m_cardHeightEdit})
            connect(dimension, &QDoubleSpinBox::valueChanged, this, applyCardSize);
        // 关键字模糊搜索 (防抖) + 右键菜单 + 双击编辑 + 滑动拖拽勾选
        connect(m_badgeSearchEdit, &QLineEdit::textChanged, this, &MainWindow::onBadgeSearchChanged);
        connect(m_badgeTable, &QTableWidget::customContextMenuRequested, this, &MainWindow::onBadgeTableContextMenu);
        connect(m_badgeTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int col){
            auto *it = (row >= 0) ? m_badgeTable->item(row, 0) : nullptr;
            if (!it) return;
            if (col == 0) return; // 勾选列只负责勾选，双击绝不打开编辑窗口。
            // 胸卡表列 → 人员编辑框字段：姓名4、班级3、专业部2、性别5、住宿6。
            static const int focusFields[] = {-1, 4, 3, 2, 5, 6};
            const int focusField = (col >= 0 && col < 6) ? focusFields[col] : -1;
            editStudentById(it->data(Qt::UserRole).toInt(), focusField);
        });
        m_badgeTable->viewport()->installEventFilter(this);
        m_badgeTable->viewport()->setMouseTracking(true);
    }

}
