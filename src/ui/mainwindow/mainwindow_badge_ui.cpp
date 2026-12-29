#include "mainwindow.h"
#include "badgepreviewwidgets.h"
#include "badgetaglineedit.h"
#include "combofilter.h"
#include "uikit.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
class FloatingOverlayFilter final : public QObject
{
public:
    FloatingOverlayFilter(QWidget *container, std::function<void()> onSync)
        : QObject(container), m_container(container), m_onSync(std::move(onSync))
    {
        if (m_container) m_container->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_container
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            if (m_onSync) m_onSync();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget *m_container = nullptr;
    std::function<void()> m_onSync;
};

class LayoutSoloPeekController final : public QObject
{
public:
    LayoutSoloPeekController(UiKit::FrostedPanel *panel, QWidget *host)
        : QObject(panel), m_panel(panel), m_host(host)
    {
        m_restoreTimer = new QTimer(this);
        m_restoreTimer->setSingleShot(true);
        m_restoreTimer->setInterval(5000);
        connect(m_restoreTimer, &QTimer::timeout, this, [this] { exitSolo(); });
    }

    void setPanelWidgets(const QList<QWidget *> &widgets)
    {
        m_allWidgets = widgets;
        for (QWidget *w : m_allWidgets) {
            if (!w) continue;
            QSizePolicy sp = w->sizePolicy();
            sp.setRetainSizeWhenHidden(true);
            w->setSizePolicy(sp);
        }
    }

    void attachSpinBox(QAbstractSpinBox *spin)
    {
        if (!spin) return;
        spin->installEventFilter(this);
        if (auto *edit = spin->findChild<QLineEdit *>()) {
            edit->installEventFilter(this);
            connect(edit, &QLineEdit::textEdited, this, [this, spin] {
                enterSolo(spin);
            });
        }
        if (auto *intSpin = qobject_cast<QSpinBox *>(spin)) {
            connect(intSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, spin] {
                if (isFocused(spin)) enterSolo(spin);
            });
        } else if (auto *dblSpin = qobject_cast<QDoubleSpinBox *>(spin)) {
            connect(dblSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, spin] {
                if (isFocused(spin)) enterSolo(spin);
            });
        }
    }

    void enterSolo(QAbstractSpinBox *spin)
    {
        if (!spin || !m_panel || (m_host && !m_host->isVisible()) || !m_panel->isVisible())
            return;
        m_soloActive = true;
        m_activeSpin = spin;
        m_panel->setGhostMode(true);
        for (QWidget *w : m_allWidgets) {
            if (w) w->setVisible(w == spin);
        }
        m_restoreTimer->start(5000);
        m_panel->update();
        if (m_host) m_host->update();
    }

    void exitSolo()
    {
        m_restoreTimer->stop();
        if (!m_soloActive) return;
        m_soloActive = false;
        m_activeSpin = nullptr;
        if (m_panel) m_panel->setGhostMode(false);
        for (QWidget *w : m_allWidgets) {
            if (w) w->setVisible(true);
        }
        if (m_panel) m_panel->update();
        if (m_host) m_host->update();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        QAbstractSpinBox *spin = qobject_cast<QAbstractSpinBox *>(watched);
        if (!spin && watched)
            spin = qobject_cast<QAbstractSpinBox *>(watched->parent());
        if (!spin) return QObject::eventFilter(watched, event);

        if (event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                if (m_soloActive) {
                    spin->interpretText();
                    exitSolo();
                    return true;
                }
            } else if (key == Qt::Key_Escape) {
                if (m_soloActive) {
                    exitSolo();
                    return true;
                }
            }
        } else if (event->type() == QEvent::Wheel) {
            if (isFocused(spin) && m_panel && m_panel->isVisible() && (!m_host || m_host->isVisible()))
                enterSolo(spin);
        }
        return QObject::eventFilter(watched, event);
    }

private:
    static bool isFocused(QAbstractSpinBox *spin)
    {
        if (!spin) return false;
        QWidget *fw = QApplication::focusWidget();
        return spin->hasFocus() || (fw && spin->isAncestorOf(fw));
    }

    UiKit::FrostedPanel *m_panel = nullptr;
    QWidget *m_host = nullptr;
    QList<QWidget *> m_allWidgets;
    QAbstractSpinBox *m_activeSpin = nullptr;
    QTimer *m_restoreTimer = nullptr;
    bool m_soloActive = false;
};
} // namespace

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
        root->setContentsMargins(8, 8, 8, 8);
        root->setSpacing(6);
        auto *pageSplit = new QSplitter(Qt::Horizontal);
        pageSplit->setChildrenCollapsible(false);
        pageSplit->setHandleWidth(5);

        // --- 左侧: 筛选选择器 + 列表 ---
        auto *leftBox = new QWidget;
        auto *leftL = new QVBoxLayout(leftBox);
        leftL->setContentsMargins(0, 0, 4, 0);
        leftL->setSpacing(6);

        auto *filterSection = new UiKit::CollapsibleSection(QStringLiteral("筛选"), true);
        auto *fl = new QFormLayout(filterSection->contentWidget());
        fl->setContentsMargins(10, 8, 10, 8);
        fl->setSpacing(6);
        m_badgeDeptCombo = new QComboBox;
        m_badgeClassCombo = new QComboBox;
        m_badgeNameCombo = new QComboBox;
        m_badgeDeptCombo->setEditable(true);
        m_badgeClassCombo->setEditable(true);
        m_badgeNameCombo->setEditable(true);
        auto *badgeDeptTagEdit = new BadgeTagLineEdit(m_badgeDeptCombo);
        auto *badgeClassTagEdit = new BadgeTagLineEdit(m_badgeClassCombo);
        auto *badgeNameTagEdit = new BadgeTagLineEdit(m_badgeNameCombo);
        m_badgeDeptCombo->setLineEdit(badgeDeptTagEdit);
        m_badgeClassCombo->setLineEdit(badgeClassTagEdit);
        m_badgeNameCombo->setLineEdit(badgeNameTagEdit);
        // 下拉支持直接输入文字过滤候选
        enableComboFilter(m_badgeDeptCombo);
        enableComboFilter(m_badgeClassCombo);
        enableComboFilter(m_badgeNameCombo);
        m_badgeDeptCombo->lineEdit()->setPlaceholderText(QStringLiteral("全部专业部（逗号分隔多选）"));
        m_badgeClassCombo->lineEdit()->setPlaceholderText(QStringLiteral("全部班级（逗号分隔多选）"));
        m_badgeNameCombo->lineEdit()->setPlaceholderText(QStringLiteral("全部姓名（逗号分隔多选）"));
        m_badgeDeptCombo->lineEdit()->setClearButtonEnabled(false);
        m_badgeClassCombo->lineEdit()->setClearButtonEnabled(false);
        m_badgeNameCombo->lineEdit()->setClearButtonEnabled(false);
        fl->addRow(QStringLiteral("专业部:"), m_badgeDeptCombo);
        fl->addRow(QStringLiteral("班级:"), m_badgeClassCombo);
        fl->addRow(QStringLiteral("姓名:"), m_badgeNameCombo);
        auto *rowBoarding = new QHBoxLayout;
        rowBoarding->setSpacing(8);
        m_chkDay = new QCheckBox(QStringLiteral("走读")); m_chkDay->setChecked(false);
        m_chkBoard = new QCheckBox(QStringLiteral("住宿")); m_chkBoard->setChecked(false);
        rowBoarding->addWidget(m_chkDay);
        rowBoarding->addWidget(m_chkBoard);
        rowBoarding->addStretch(1);
        auto *clearBadgeFiltersBtn = new QPushButton(QStringLiteral("清除筛选"));
        clearBadgeFiltersBtn->setToolTip(QStringLiteral("清除专业部、班级、姓名、住宿类型及关键字筛选"));
        rowBoarding->addWidget(clearBadgeFiltersBtn);
        fl->addRow(QStringLiteral("住宿类型:"), rowBoarding);
        // 关键字模糊搜索: 输入即过滤 (姓名/班级/专业部), 支持空格分隔多词组合
        m_badgeSearchEdit = new QLineEdit;
        m_badgeSearchEdit->setPlaceholderText(QStringLiteral("输入关键字实时过滤，空格分隔多词(如: 计 张)"));
        m_badgeSearchEdit->setClearButtonEnabled(true);
        fl->addRow(QStringLiteral("关键字:"), m_badgeSearchEdit);

        m_photoDirEdit = new QLineEdit;
        m_photoDirEdit->setPlaceholderText(QStringLiteral("照片目录(可留空)"));
        m_browsePhotoBtn = new QPushButton(QStringLiteral("浏览…"));
        auto *rowPhoto = new QHBoxLayout;
        rowPhoto->setSpacing(6);
        rowPhoto->addWidget(m_photoDirEdit, 1);
        rowPhoto->addWidget(m_browsePhotoBtn);
        fl->addRow(QStringLiteral("照片目录:"), rowPhoto);

        leftL->addWidget(filterSection);

        // 胸卡列表
        m_badgeTable = new QTableWidget(0, 6);
        m_badgeTable->setHorizontalHeaderLabels({
            QStringLiteral("勾选"), QStringLiteral("姓名"), QStringLiteral("班级"),
            QStringLiteral("专业部"), QStringLiteral("性别"), QStringLiteral("走读/住宿")
        });
        // 单元格级选择: 支持单独选中某个值, 配合右键/滑动批量操作
        m_badgeTable->setSelectionBehavior(QAbstractItemView::SelectItems);
        m_badgeTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_badgeTable->setContextMenuPolicy(Qt::CustomContextMenu);
        const QVector<UiKit::ColumnSpec> badgeSpecs = {
            {0, 38, 0, 38},
            {1, 72, 16},
            {2, 105, 24},
            {3, 105, 24},
            {4, 48, 10},
            {5, 72, 16},
        };
        UiKit::configureTable(m_badgeTable, badgeSpecs, true);
        m_badgeTable->setSortingEnabled(true);
        m_badgeTable->horizontalHeader()->setSectionsClickable(true);
        m_badgeTable->horizontalHeader()->setSortIndicatorShown(true);
        m_badgeTable->horizontalHeader()->setSortIndicator(1, Qt::AscendingOrder);
        m_badgeTable->sortItems(1, Qt::AscendingOrder);
        leftL->addWidget(m_badgeTable, 1);

        // 底部按钮
        auto *btnRow1 = new QHBoxLayout;
        btnRow1->setSpacing(6);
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
        UiKit::setButtonVariant(m_printBtn, QStringLiteral("primary"));
        btnRow1->addWidget(m_exportSelectedBtn);
        btnRow1->addWidget(m_printBtn);
        leftL->addLayout(btnRow1);

        // --- 右侧: 固定风格标题栏 + 悬浮透光版面参数面板 + 全高预览 ---
        auto *rightBox = new QWidget;
        auto *rightL = new QVBoxLayout(rightBox);
        rightL->setContentsMargins(4, 0, 0, 0);
        rightL->setSpacing(6);

        auto *layoutHeaderFrame = new QFrame;
        UiKit::setRole(layoutHeaderFrame, QStringLiteral("sectionCard"));
        auto *layoutHeaderL = new QVBoxLayout(layoutHeaderFrame);
        layoutHeaderL->setContentsMargins(0, 0, 0, 0);
        layoutHeaderL->setSpacing(0);
        auto *layoutToggleBtn = new QPushButton(QStringLiteral("▸  版面参数"), layoutHeaderFrame);
        layoutToggleBtn->setObjectName(QStringLiteral("badgeLayoutToggleButton"));
        layoutToggleBtn->setFlat(true);
        layoutToggleBtn->setCheckable(true);
        layoutToggleBtn->setCursor(Qt::PointingHandCursor);
        UiKit::setRole(layoutToggleBtn, QStringLiteral("sectionHeader"));
        layoutHeaderL->addWidget(layoutToggleBtn);
        rightL->addWidget(layoutHeaderFrame);

        auto *overlayClip = new QWidget(rightBox);
        overlayClip->setObjectName(QStringLiteral("badgeLayoutOverlayClip"));
        overlayClip->setAttribute(Qt::WA_StyledBackground, false);
        overlayClip->setAutoFillBackground(false);
        overlayClip->hide();

        auto *layoutOverlay = new UiKit::FrostedPanel(overlayClip);
        layoutOverlay->setObjectName(QStringLiteral("badgeLayoutFrostedPanel"));
        auto *layoutSettings = new QVBoxLayout(layoutOverlay);
        layoutSettings->setContentsMargins(12, 10, 12, 10);
        layoutSettings->setSpacing(6);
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
        const int fieldHeight = std::max({m_photoXEdit->sizeHint().height(),
                                          m_bgModeCombo->sizeHint().height(),
                                          m_layoutPresetCombo->sizeHint().height()});
        QList<QWidget *> panelWidgets;
        auto addField = [fieldHeight, &panelWidgets](QGridLayout *grid, int row, int column,
                                                     const QString &title, QWidget *field, int span = 1) {
            auto *label = new QLabel(title);
            label->setBuddy(field);
            field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            field->setMinimumHeight(fieldHeight);
            grid->addWidget(label, row, column);
            grid->addWidget(field, row, column + 1, 1, span);
            panelWidgets.append(label);
            panelWidgets.append(field);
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
        for (auto *button : {savePresetBtn, loadPresetBtn, delPresetBtn,
                             exportPresetCodeBtn, importPresetCodeBtn})
            panelWidgets.append(button);
        layoutOverlay->show();

        auto *soloController = new LayoutSoloPeekController(layoutOverlay, overlayClip);
        soloController->setPanelWidgets(panelWidgets);
        for (QAbstractSpinBox *s : {static_cast<QAbstractSpinBox *>(m_cardWidthEdit),
                                    static_cast<QAbstractSpinBox *>(m_cardHeightEdit),
                                    static_cast<QAbstractSpinBox *>(m_photoXEdit),
                                    static_cast<QAbstractSpinBox *>(m_photoYEdit),
                                    static_cast<QAbstractSpinBox *>(m_photoWEdit),
                                    static_cast<QAbstractSpinBox *>(m_photoHEdit),
                                    static_cast<QAbstractSpinBox *>(m_deptXEdit),
                                    static_cast<QAbstractSpinBox *>(m_deptYEdit),
                                    static_cast<QAbstractSpinBox *>(m_classXEdit),
                                    static_cast<QAbstractSpinBox *>(m_classYEdit),
                                    static_cast<QAbstractSpinBox *>(m_nameXEdit),
                                    static_cast<QAbstractSpinBox *>(m_nameYEdit),
                                    static_cast<QAbstractSpinBox *>(m_nameSizeEdit),
                                    static_cast<QAbstractSpinBox *>(m_deptSizeEdit),
                                    static_cast<QAbstractSpinBox *>(m_classSizeEdit)}) {
            soloController->attachSpinBox(s);
        }

        // 预览（独占右侧全部高度）
        m_badgePreview = new BadgeTransformPreview;
        m_badgePreview->setObjectName(QStringLiteral("badgeCanvasPreview"));
        m_badgePreview->setAttribute(Qt::WA_StyledBackground, true);
        m_badgePreview->setAlignment(Qt::AlignCenter);
        m_badgePreview->setMinimumSize(320, 320);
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
        scroll->setObjectName(QStringLiteral("badgePreviewScroll"));
        scroll->setFrameShape(QFrame::NoFrame);
        if (scroll->viewport()) {
            scroll->viewport()->setObjectName(QStringLiteral("badgePreviewViewport"));
            scroll->viewport()->setAutoFillBackground(true);
        }
        scroll->setWidget(m_badgePreview);
        scroll->setWidgetResizable(false);
        scroll->setAlignment(Qt::AlignCenter);
        rightL->addWidget(scroll, 1);

        auto calcFullOverlayHeight = [rightBox, layoutHeaderFrame, layoutOverlay]() {
            const QRect hr = layoutHeaderFrame->geometry();
            return qMin(layoutOverlay->sizeHint().height(),
                        qMax(160, rightBox->height() - hr.bottom() - 10));
        };
        auto syncOverlayGeometry = [layoutHeaderFrame, overlayClip, layoutOverlay, calcFullOverlayHeight](int visibleH) {
            const QRect hr = layoutHeaderFrame->geometry();
            const int availW = qMax(240, hr.width());
            const int fullH = calcFullOverlayHeight();
            const int clampedH = qBound(0, visibleH, fullH);
            overlayClip->setGeometry(hr.x(), hr.bottom() + 2, availW, clampedH);
            layoutOverlay->setGeometry(0, clampedH - fullH, availW, fullH);
            overlayClip->raise();
        };
        auto *overlayAnim = new QVariantAnimation(overlayClip);
        connect(overlayAnim, &QVariantAnimation::valueChanged, overlayClip,
                [syncOverlayGeometry](const QVariant &val) {
                    syncOverlayGeometry(val.toInt());
                });
        connect(overlayAnim, &QVariantAnimation::finished, overlayClip,
                [layoutToggleBtn, overlayClip]() {
                    if (!layoutToggleBtn->isChecked()) overlayClip->hide();
                });
        connect(layoutToggleBtn, &QPushButton::toggled, overlayClip,
                [layoutToggleBtn, overlayClip, overlayAnim, calcFullOverlayHeight,
                 syncOverlayGeometry, soloController](bool open) {
                    layoutToggleBtn->setText(open ? QStringLiteral("▾  版面参数")
                                                    : QStringLiteral("▸  版面参数"));
                    const int fullH = calcFullOverlayHeight();
                    overlayAnim->stop();
                    const int dur = open ? UiKit::scaledDuration(220, 110)
                                         : UiKit::scaledDuration(180, 95);
                    if (!open) soloController->exitSolo();
                    if (dur <= 0) {
                        syncOverlayGeometry(open ? fullH : 0);
                        overlayClip->setVisible(open);
                        if (open) overlayClip->raise();
                        return;
                    }
                    if (open) {
                        const int startH = overlayClip->isVisible() ? overlayClip->height() : 0;
                        syncOverlayGeometry(startH);
                        overlayClip->show();
                        overlayClip->raise();
                        overlayAnim->setDuration(dur);
                        overlayAnim->setEasingCurve(QEasingCurve::OutCubic);
                        overlayAnim->setStartValue(startH);
                        overlayAnim->setEndValue(fullH);
                    } else {
                        overlayAnim->setDuration(dur);
                        overlayAnim->setEasingCurve(QEasingCurve::InOutCubic);
                        overlayAnim->setStartValue(overlayClip->isVisible() ? overlayClip->height() : 0);
                        overlayAnim->setEndValue(0);
                    }
                    overlayAnim->start();
                });
        new FloatingOverlayFilter(rightBox, [layoutToggleBtn, overlayAnim, calcFullOverlayHeight, syncOverlayGeometry] {
            if (layoutToggleBtn->isChecked() && overlayAnim->state() != QAbstractAnimation::Running)
                syncOverlayGeometry(calcFullOverlayHeight());
        });
        if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BADGE_LAYOUT_OPEN")) {
            QTimer::singleShot(300, layoutToggleBtn,
                               [layoutToggleBtn, overlayClip, overlayAnim,
                                calcFullOverlayHeight, syncOverlayGeometry] {
                const QSignalBlocker blocker(layoutToggleBtn);
                layoutToggleBtn->setChecked(true);
                layoutToggleBtn->setText(QStringLiteral("▾  版面参数"));
                overlayAnim->stop();
                overlayClip->show();
                syncOverlayGeometry(calcFullOverlayHeight());
            });
        }

        // Tab 焦点优化：跳过次要辅助按钮
        for (QWidget *w : {static_cast<QWidget *>(clearBadgeFiltersBtn),
                           static_cast<QWidget *>(m_browsePhotoBtn),
                           static_cast<QWidget *>(m_selectAllBadge),
                           static_cast<QWidget *>(m_clearBadge),
                           static_cast<QWidget *>(savePresetBtn),
                           static_cast<QWidget *>(loadPresetBtn),
                           static_cast<QWidget *>(delPresetBtn),
                           static_cast<QWidget *>(exportPresetCodeBtn),
                           static_cast<QWidget *>(importPresetCodeBtn),
                           static_cast<QWidget *>(layoutToggleBtn)}) {
            UiKit::setTabStop(w, false);
        }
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

        pageSplit->addWidget(leftBox);
        pageSplit->addWidget(rightBox);
        pageSplit->setStretchFactor(0, 1);
        pageSplit->setStretchFactor(1, 1);
        pageSplit->setSizes({610, 610});
        root->addWidget(pageSplit);

        w->setProperty("customEnterAnimation", true);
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
        connect(m_badgeNameCombo, QOverload<int>::of(&QComboBox::activated), this,
                [this, badgeNameTagEdit](int index) {
                    const QString value = m_badgeNameCombo->itemData(index).toString();
                    m_badgeNameCombo->blockSignals(true);
                    m_badgeNameCombo->setCurrentIndex(-1);
                    m_badgeNameCombo->clearEditText();
                    m_badgeNameCombo->blockSignals(false);
                    badgeNameTagEdit->addTag(value);
                });
        badgeDeptTagEdit->setTagsChangedCallback([this] { onBadgeDeptChanged(); });
        badgeClassTagEdit->setTagsChangedCallback([this] { onBadgeClassChanged(); });
        badgeNameTagEdit->setTagsChangedCallback([this] { onBadgeNameChanged(); });
        connect(badgeDeptTagEdit, &QLineEdit::returnPressed, this, [badgeDeptTagEdit] {
            if (!badgeDeptTagEdit->text().trimmed().isEmpty())
                badgeDeptTagEdit->addTag(badgeDeptTagEdit->text());
        });
        connect(badgeClassTagEdit, &QLineEdit::returnPressed, this, [badgeClassTagEdit] {
            if (!badgeClassTagEdit->text().trimmed().isEmpty())
                badgeClassTagEdit->addTag(badgeClassTagEdit->text());
        });
        connect(badgeNameTagEdit, &QLineEdit::returnPressed, this, [badgeNameTagEdit] {
            if (!badgeNameTagEdit->text().trimmed().isEmpty())
                badgeNameTagEdit->addTag(badgeNameTagEdit->text());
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
            if (auto *tags = comboTagEdit(m_badgeNameCombo)) tags->clearTags(false);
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
