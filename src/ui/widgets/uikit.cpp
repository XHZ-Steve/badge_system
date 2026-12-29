#include "uikit.h"
#include "tableheaderbehavior.h"
#include "tablestatusdelegate.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QElapsedTimer>
#include <QEvent>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QStyleOptionSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

namespace UiKit {

namespace {

AnimationLevel g_animationLevel = AnimationLevel::Full;

void repolish(QWidget *widget)
{
    if (!widget || !widget->style()) return;
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

class ResponsiveTableFilter final : public QObject
{
public:
    ResponsiveTableFilter(QTableWidget *table, const QVector<ColumnSpec> &specs)
        : QObject(table), m_table(table), m_specs(specs)
    {
        QHeaderView *header = m_table->horizontalHeader();
        header->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(header, &QHeaderView::customContextMenuRequested,
                this, &ResponsiveTableFilter::showHeaderMenu);
        connect(header, &QHeaderView::sectionResized,
                this, [this](int logicalIndex, int, int newSize) {
            if (m_applying || newSize <= 0) return;
            for (const ColumnSpec &spec : std::as_const(m_specs)) {
                if (spec.logicalColumn == logicalIndex && spec.fixedWidth > 0)
                    return;
            }
            m_userResized = true;
        });
        if (m_table->viewport())
            m_table->viewport()->installEventFilter(this);
        m_table->installEventFilter(this);

        // Apply initial visibility from specs.
        m_applying = true;
        for (const ColumnSpec &spec : std::as_const(m_specs)) {
            if (spec.logicalColumn >= 0 && spec.logicalColumn < m_table->columnCount())
                m_table->setColumnHidden(spec.logicalColumn, !spec.defaultVisible);
        }
        m_applying = false;
        QTimer::singleShot(0, this, &ResponsiveTableFilter::applyWidths);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if ((watched == m_table->viewport() || watched == m_table)
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            if (!m_userResized)
                applyWidths();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void applyWidths()
    {
        if (!m_table || !m_table->viewport()) return;
        const int available = m_table->viewport()->width();
        if (available <= 40) return;

        m_applying = true;
        QHeaderView *header = m_table->horizontalHeader();
        header->setStretchLastSection(false);

        int fixedTotal = 0;
        int minFlexTotal = 0;
        int weightTotal = 0;
        QVector<ColumnSpec> flexSpecs;

        for (const ColumnSpec &spec : std::as_const(m_specs)) {
            if (spec.logicalColumn < 0 || spec.logicalColumn >= m_table->columnCount())
                continue;
            if (m_table->isColumnHidden(spec.logicalColumn))
                continue;
            if (spec.fixedWidth > 0) {
                m_table->setColumnWidth(spec.logicalColumn, spec.fixedWidth);
                fixedTotal += spec.fixedWidth;
            } else {
                flexSpecs.append(spec);
                minFlexTotal += qMax(40, spec.minWidth);
                weightTotal += qMax(1, spec.weight);
            }
        }

        const int remaining = qMax(0, available - fixedTotal);
        if (flexSpecs.isEmpty()) {
            m_applying = false;
            return;
        }

        if (remaining <= minFlexTotal || weightTotal <= 0) {
            for (const ColumnSpec &spec : std::as_const(flexSpecs))
                m_table->setColumnWidth(spec.logicalColumn, qMax(40, spec.minWidth));
        } else {
            // Water-filling proportional allocation so columns never overflow when min widths fit.
            QVector<int> widths(flexSpecs.size(), 0);
            QVector<bool> locked(flexSpecs.size(), false);
            int spare = remaining;
            int openWeight = weightTotal;

            bool changed = true;
            while (changed && openWeight > 0) {
                changed = false;
                for (int i = 0; i < flexSpecs.size(); ++i) {
                    if (locked[i]) continue;
                    const int minW = qMax(40, flexSpecs[i].minWidth);
                    const int share = qRound(double(spare) * qMax(1, flexSpecs[i].weight) / openWeight);
                    if (share < minW) {
                        widths[i] = minW;
                        locked[i] = true;
                        spare -= minW;
                        openWeight -= qMax(1, flexSpecs[i].weight);
                        changed = true;
                    }
                }
            }

            int assigned = 0;
            int lastOpen = -1;
            for (int i = 0; i < flexSpecs.size(); ++i) {
                if (locked[i]) continue;
                lastOpen = i;
                const int share = openWeight > 0
                    ? qRound(double(spare) * qMax(1, flexSpecs[i].weight) / openWeight)
                    : qMax(40, flexSpecs[i].minWidth);
                widths[i] = qMax(qMax(40, flexSpecs[i].minWidth), share);
                assigned += widths[i];
            }
            if (lastOpen >= 0) {
                const int diff = spare - assigned;
                widths[lastOpen] = qMax(qMax(40, flexSpecs[lastOpen].minWidth), widths[lastOpen] + diff);
            }
            for (int i = 0; i < flexSpecs.size(); ++i)
                m_table->setColumnWidth(flexSpecs[i].logicalColumn, widths[i]);
        }

        m_applying = false;
    }

    void showHeaderMenu(const QPoint &pos)
    {
        QHeaderView *header = m_table->horizontalHeader();
        QMenu menu(header);
        for (const ColumnSpec &spec : std::as_const(m_specs)) {
            if (spec.logicalColumn < 0 || spec.logicalColumn >= m_table->columnCount())
                continue;
            if (spec.fixedWidth > 0) continue;
            QTableWidgetItem *item = m_table->horizontalHeaderItem(spec.logicalColumn);
            const QString label = item ? item->text() : QString::number(spec.logicalColumn + 1);
            QAction *action = menu.addAction(label);
            action->setCheckable(true);
            action->setChecked(!m_table->isColumnHidden(spec.logicalColumn));
            connect(action, &QAction::toggled, this, [this, col = spec.logicalColumn](bool visible) {
                int visibleCount = 0;
                for (const ColumnSpec &s : std::as_const(m_specs)) {
                    if (s.fixedWidth <= 0 && !m_table->isColumnHidden(s.logicalColumn))
                        ++visibleCount;
                }
                if (!visible && visibleCount <= 1) return;
                m_table->setColumnHidden(col, !visible);
                m_userResized = false;
                applyWidths();
            });
        }
        menu.addSeparator();
        QAction *resetAction = menu.addAction(QStringLiteral("重置列宽"));
        connect(resetAction, &QAction::triggered, this, [this] {
            m_userResized = false;
            applyWidths();
        });
        menu.exec(header->mapToGlobal(pos));
    }

    QTableWidget *m_table = nullptr;
    QVector<ColumnSpec> m_specs;
    bool m_applying = false;
    bool m_userResized = false;
};

QString buildStyleSheet(bool dark, bool translucentBackdrop, bool smoothHover)
{
    const QString win = dark ? QStringLiteral("#1e1e1e") : QStringLiteral("#ffffff");
    const QString surface = dark ? QStringLiteral("#252526") : QStringLiteral("#f3f3f3");
    const QString winBackdrop = translucentBackdrop
        ? (dark ? QStringLiteral("rgba(30,30,30,178)") : QStringLiteral("rgba(255,255,255,186)"))
        : win;
    const QString surfaceBackdrop = translucentBackdrop
        ? (dark ? QStringLiteral("rgba(37,37,38,185)") : QStringLiteral("rgba(243,243,243,190)"))
        : surface;
    const QString elevated = dark ? QStringLiteral("#2d2d30") : QStringLiteral("#e8e8e8");
    const QString hoverBg = dark ? QStringLiteral("#383b42") : QStringLiteral("#eaeef4");
    const QString subtleHoverBg = dark ? QStringLiteral("rgba(255,255,255,0.075)") : QStringLiteral("rgba(15,23,42,0.055)");
    const QString itemHoverBg = dark ? QStringLiteral("rgba(255,255,255,0.055)") : QStringLiteral("rgba(15,23,42,0.045)");
    const QString border = dark ? QStringLiteral("#3c3c3c") : QStringLiteral("#dcdcdc");
    const QString splitterHandle = dark ? QStringLiteral("rgba(255,255,255,0.08)")
                                        : QStringLiteral("rgba(15,23,42,0.10)");
    const QString inputBorder = dark ? QStringLiteral("#45484e") : QStringLiteral("#cfd4dc");
    const QString hoverBorder = dark ? QStringLiteral("#686e78") : QStringLiteral("#9aa4b2");
    const QString text = dark ? QStringLiteral("#d4d4d4") : QStringLiteral("#2c2c2c");
    const QString muted = dark ? QStringLiteral("#8a8a8a") : QStringLiteral("#6e6e6e");
    const QString sel = dark ? QStringLiteral("#264f78") : QStringLiteral("#cce8ff");
    const QString selInactive = dark ? QStringLiteral("#37373d") : QStringLiteral("#e8f1fa");
    const QString selText = dark ? QStringLiteral("#ffffff") : QStringLiteral("#1a1a1a");
    const QString canvas = dark ? QStringLiteral("#181818") : QStringLiteral("#f0f0f0");
    const QString accent = QStringLiteral("#007acc");
    const QString accentHover = QStringLiteral("#118ad8");
    const QString accentPressed = QStringLiteral("#0062a3");
    const QString danger = QStringLiteral("#e5484d");
    const QString dangerBg = dark ? QStringLiteral("rgba(229,72,77,0.16)") : QStringLiteral("rgba(229,72,77,0.10)");
    const QString ok = QStringLiteral("#2ea866");
    const QString okBg = dark ? QStringLiteral("rgba(46,168,102,0.14)") : QStringLiteral("rgba(46,168,102,0.08)");
    const QString warn = QStringLiteral("#d98216");
    const QString warnBg = dark ? QStringLiteral("rgba(217,130,22,0.14)") : QStringLiteral("rgba(217,130,22,0.08)");
    const QString disabledText = dark ? QStringLiteral("#6e6e6e") : QStringLiteral("#a0a0a0");
    const QString overlayBg = dark ? QStringLiteral("rgba(30,30,30,235)") : QStringLiteral("rgba(255,255,255,240)");
    const QString scrollHandle = dark ? QStringLiteral("#424242") : QStringLiteral("#c2c2c2");
    const QString scrollHandleHover = dark ? QStringLiteral("#5a5a5a") : QStringLiteral("#a0a0a0");
    const QString menuSel = dark ? QStringLiteral("#094771") : QStringLiteral("#cce8ff");
    const QString chevUp = dark ? QStringLiteral(":/resources/ui/chevron-up-dark.svg")
                                : QStringLiteral(":/resources/ui/chevron-up-light.svg");
    const QString chevDown = dark ? QStringLiteral(":/resources/ui/chevron-down-dark.svg")
                                  : QStringLiteral(":/resources/ui/chevron-down-light.svg");
    const QString checkWhite = QStringLiteral(":/resources/ui/check-white.svg");

    const QString instantHoverQss = smoothHover
        ? QString()
        : QStringLiteral(
            "QTabBar::tab:hover:!selected{background:@elevated@;color:@text@;}"
            "QLineEdit:hover,QSpinBox:hover,QDoubleSpinBox:hover,QComboBox:hover{border-color:@hoverBorder@;}"
            "QComboBox::drop-down:hover{background:@subtleHoverBg@;}"
            "QSpinBox::up-button:hover,QDoubleSpinBox::up-button:hover,QSpinBox::down-button:hover,QDoubleSpinBox::down-button:hover{background:@subtleHoverBg@;}"
            "QPushButton:hover{background:@hoverBg@;border-color:@hoverBorder@;}"
            "QPushButton[variant=\"primary\"]:hover{background:@accentHover@;border-color:@accentHover@;}"
            "QPushButton[variant=\"face\"]:hover{background:@accentHover@;border-color:@accentHover@;}"
            "QPushButton[variant=\"danger\"]:hover{background:@dangerBg@;}"
            "QPushButton[variant=\"ghost\"]:hover{background:@subtleHoverBg@;}"
            "QPushButton[variant=\"segment\"]:hover{color:@text@;background:@hoverBg@;}"
            "QPushButton[role=\"sectionHeader\"]:hover{background:@hoverBg@;}"
            "QToolButton:hover{background:@hoverBg@;border-color:@hoverBorder@;}"
            "QToolButton[role=\"statusButton\"]:hover{background:rgba(255,255,255,0.16);}"
            "QSplitter::handle:hover{background:@accent@;}");

    QString qss = QStringLiteral(
        // Root workspace containers (translucent when Windows 11 backdrop is active)
        "QMainWindow{background:@winBackdrop@;}"
        "QTabWidget#mainWorkspaceTabs{background:@winBackdrop@;border:none;}"
        "QTabWidget::pane{background:@winBackdrop@;border:1px solid @border@;border-radius:0;top:-1px;}"
        "QTabWidget#taskListsTabs::pane{background:transparent;border:none;border-top:1px solid @border@;top:-1px;}"
        "QLabel#taskBadgePreview{background:transparent;border:none;}"
        "QTabBar{background:@surfaceBackdrop@;}"
        "QTabBar::tab{background:@surfaceBackdrop@;color:@muted@;padding:7px 16px;border:none;border-right:1px solid @border@;border-top:2px solid transparent;border-top-left-radius:6px;border-top-right-radius:6px;min-height:26px;}"
        "QTabBar::tab:selected{background:@winBackdrop@;color:@text@;border-top:2px solid @accent@;font-weight:600;}"

        // Menu bar & popup menus (Win11 DWM rounded border when dwmRounded=true)
        "QMenuBar{background:@surfaceBackdrop@;color:@text@;border-bottom:1px solid @border@;padding:2px 6px;}"
        "QMenuBar::item{background:transparent;padding:5px 10px;border-radius:6px;}"
        "QMenuBar::item:selected{background:@hoverBg@;}"
        "QMenu{background:@surface@;color:@text@;border:1px solid @border@;border-radius:8px;padding:5px;}"
        "QMenu[dwmRounded=\"true\"]{border:none;border-radius:0;}"
        "QMenu::item{padding:6px 20px 6px 12px;margin:1px 2px;border-radius:5px;}"
        "QMenu::item:selected{background:@menuSel@;color:@selText@;}"
        "QMenu::separator{height:1px;background:@border@;margin:4px 8px;}"
        "QMenu#trayContextMenu{min-width:156px;padding:6px;}"
        "QMenu#trayContextMenu::item{padding:7px 18px 7px 14px;margin:1px 2px;border-radius:5px;}"

        // Inputs & selectors (inset dropdown & spinbox buttons keep outer rounded border unbroken)
        "QLineEdit,QPlainTextEdit,QTextEdit,QSpinBox,QDoubleSpinBox,QComboBox{"
        "  background:@surface@;color:@text@;border:1px solid @inputBorder@;border-radius:6px;"
        "  padding:3px 8px;min-height:28px;selection-background-color:@sel@;selection-color:@selText@;}"
        "QComboBox{padding:3px 28px 3px 8px;}"
        "QSpinBox,QDoubleSpinBox{padding:3px 24px 3px 8px;}"
        "QLineEdit:focus,QPlainTextEdit:focus,QTextEdit:focus,QSpinBox:focus,QDoubleSpinBox:focus,QComboBox:focus{border-color:@accent@;}"
        "QLineEdit:disabled,QSpinBox:disabled,QDoubleSpinBox:disabled,QComboBox:disabled{color:@disabledText@;border-color:@border@;}"
        "QComboBox QLineEdit,QComboBox QLineEdit:hover,QComboBox QLineEdit:focus{border:none;background:transparent;padding:0;margin:0;min-height:0;}"
        "QComboBox::drop-down{subcontrol-origin:padding;subcontrol-position:top right;width:24px;margin:2px 2px 2px 0;border:none;border-radius:4px;background:transparent;}"
        "QComboBox::down-arrow{image:url(@chevDown@);width:10px;height:10px;}"
        "QComboBox QAbstractItemView{background:@surface@;color:@text@;border:1px solid @border@;border-radius:6px;padding:3px;selection-background-color:@menuSel@;selection-color:@selText@;outline:none;}"
        "QComboBox QAbstractItemView::item{min-height:26px;padding:3px 8px;border-radius:4px;}"
        "QComboBox QAbstractItemView::item:hover:!selected{background:@itemHoverBg@;}"
        "QSpinBox::up-button,QDoubleSpinBox::up-button{subcontrol-origin:padding;subcontrol-position:top right;width:20px;margin:1px 2px 1px 0;border:none;border-radius:3px;background:transparent;}"
        "QSpinBox::down-button,QDoubleSpinBox::down-button{subcontrol-origin:padding;subcontrol-position:bottom right;width:20px;margin:1px 2px 1px 0;border:none;border-radius:3px;background:transparent;}"
        "QSpinBox::up-button:pressed,QDoubleSpinBox::up-button:pressed,QSpinBox::down-button:pressed,QDoubleSpinBox::down-button:pressed{background:@border@;}"
        "QSpinBox::up-arrow,QDoubleSpinBox::up-arrow{image:url(@chevUp@);width:9px;height:9px;}"
        "QSpinBox::down-arrow,QDoubleSpinBox::down-arrow{image:url(@chevDown@);width:9px;height:9px;}"
        "QLineEdit[fieldState=\"missing\"],QComboBox[fieldState=\"missing\"]{border:1px solid @warn@;background:@warnBg@;}"
        "QLineEdit[fieldState=\"complete\"],QComboBox[fieldState=\"complete\"]{border:1px solid @ok@;background:@okBg@;}"

        // Crisp styled checkbox & radio indicators
        "QCheckBox,QRadioButton{spacing:7px;color:@text@;}"
        "QCheckBox:disabled,QRadioButton:disabled{color:@disabledText@;}"
        "QCheckBox::indicator{width:15px;height:15px;border:1.5px solid @inputBorder@;border-radius:4px;background:@surface@;}"
        "QCheckBox::indicator:hover{border-color:@accent@;}"
        "QCheckBox::indicator:checked{background:@accent@;border-color:@accent@;image:url(@checkWhite@);}"
        "QCheckBox::indicator:checked:hover{background:@accentHover@;border-color:@accentHover@;}"
        "QCheckBox::indicator:disabled{border-color:@border@;background:@surface@;}"
        "QCheckBox::indicator:checked:disabled{background:@muted@;border-color:@muted@;image:url(@checkWhite@);}"
        "QRadioButton::indicator{width:14px;height:14px;border:1.5px solid @inputBorder@;border-radius:8px;background:@surface@;}"
        "QRadioButton::indicator:hover{border-color:@accent@;}"
        "QRadioButton::indicator:checked{border:1.5px solid @accent@;background:qradialgradient(cx:0.5,cy:0.5,radius:0.45,fx:0.5,fy:0.5,stop:0 @accent@,stop:0.55 @accent@,stop:0.65 @win@,stop:1 @win@);}"
        "QRadioButton::indicator:disabled{border-color:@border@;background:@surface@;}"
        "QRadioButton::indicator:checked:disabled{border:1.5px solid @muted@;background:qradialgradient(cx:0.5,cy:0.5,radius:0.45,fx:0.5,fy:0.5,stop:0 @muted@,stop:0.55 @muted@,stop:0.65 @surface@,stop:1 @surface@);}"

        // Buttons & variants
        "QPushButton{background:@elevated@;color:@text@;border:1px solid @inputBorder@;border-radius:6px;padding:5px 15px;min-height:30px;}"
        "QPushButton:pressed{background:@border@;}"
        "QPushButton:disabled{color:@disabledText@;border-color:@border@;background:@surface@;}"

        "QPushButton[variant=\"primary\"]{background:@accent@;color:#ffffff;border:1px solid @accent@;font-weight:600;}"
        "QPushButton[variant=\"primary\"]:pressed{background:@accentPressed@;border-color:@accentPressed@;}"
        "QPushButton[variant=\"primary\"]:disabled{background:@elevated@;border-color:@border@;color:@disabledText@;}"

        "QPushButton[variant=\"face\"]{background:@accent@;color:#ffffff;border:1px solid @accent@;border-radius:6px;font-weight:700;padding:8px 20px;}"
        "QPushButton[variant=\"face\"]:pressed{background:@accentPressed@;border-color:@accentPressed@;}"
        "QPushButton[variant=\"face\"]:disabled{background:@elevated@;border-color:@border@;color:@disabledText@;}"

        "QPushButton[variant=\"danger\"]{background:@elevated@;color:@danger@;border:1px solid @danger@;}"
        "QPushButton[variant=\"danger\"]:pressed{background:@danger@;color:#ffffff;}"
        "QPushButton[variant=\"danger\"]:disabled{background:@surface@;color:@disabledText@;border-color:@border@;}"

        "QPushButton[variant=\"ghost\"]{background:transparent;color:@text@;border:1px solid transparent;}"
        "QPushButton[variant=\"ghost\"]:pressed{background:@border@;}"
        "QPushButton[role=\"iconButton\"]{padding:0;margin:0;border:none;background:transparent;min-width:32px;max-width:32px;min-height:32px;max-height:32px;}"
        "QPushButton[role=\"circleIconButton\"]{padding:0;margin:0;border:none;background:transparent;min-width:36px;max-width:36px;min-height:36px;max-height:36px;}"

        "QPushButton[variant=\"segment\"]{background:@surface@;color:@muted@;border:1px solid @inputBorder@;border-radius:6px;padding:4px 12px;min-height:28px;}"
        "QPushButton[variant=\"segment\"]:checked{background:@accent@;color:#ffffff;border-color:@accent@;font-weight:600;}"

        // Collapsible section header
        "QPushButton[role=\"sectionHeader\"]{background:@surface@;color:@text@;border:none;border-bottom:1px solid @border@;"
        "  border-top-left-radius:7px;border-top-right-radius:7px;border-bottom-left-radius:0;border-bottom-right-radius:0;"
        "  text-align:left;padding:7px 10px;font-weight:600;min-height:28px;}"
        "QFrame[role=\"sectionCard\"]{border:1px solid @border@;border-radius:8px;background:@win@;}"

        // Semantic roles & tones
        "QLabel[role=\"title\"]{font-size:20px;font-weight:700;color:@text@;}"
        "QLabel[role=\"sectionTitle\"]{font-size:13px;font-weight:600;color:@text@;}"
        "QLabel[role=\"canvas\"],QGraphicsView[role=\"canvas\"]{background:@canvas@;color:@muted@;border:1px solid @border@;border-radius:6px;}"
        "QLabel[role=\"card\"],QFrame[role=\"card\"]{background:@surface@;color:@text@;border:1px solid @border@;border-radius:8px;}"
        "QLabel[role=\"badge\"]{background:@danger@;color:#ffffff;border-radius:7px;font-size:9px;font-weight:700;padding:0 4px;}"
        "QLabel[role=\"bannerOk\"]{background:@okBg@;color:@ok@;border:1px solid @ok@;border-radius:8px;padding:8px 14px;font-size:14px;font-weight:600;}"
        "QLabel[role=\"amount\"]{font-size:24px;font-weight:700;color:@accent@;}"

        "QWidget[tone=\"muted\"]{color:@muted@;}"
        "QWidget[tone=\"ok\"]{color:@ok@;font-weight:600;}"
        "QWidget[tone=\"warn\"]{color:@warn@;font-weight:600;}"
        "QWidget[tone=\"error\"]{color:@danger@;font-weight:600;}"
        "QWidget[tone=\"errorSmall\"]{color:@danger@;font-size:11px;font-weight:500;}"
        "QWidget[tone=\"accent\"]{color:@accent@;font-weight:600;}"

        // GroupBox (wireframe fallback)
        "QGroupBox{border:1px solid @border@;border-radius:8px;margin-top:10px;padding-top:8px;background:@win@;}"
        "QGroupBox::title{subcontrol-origin:margin;left:10px;padding:0 4px;color:@text@;font-weight:600;}"

        // Tables & headers
        "QTableWidget,QTableView,QListWidget,QTreeWidget{background:@win@;alternate-background-color:@surface@;color:@text@;border:1px solid @border@;border-radius:6px;gridline-color:@border@;outline:none;}"
        "QHeaderView::section{background:@surface@;color:@text@;padding:4px 6px;border:none;border-right:1px solid @border@;border-bottom:1px solid @border@;min-height:24px;font-weight:600;}"
        "QHeaderView::section:hover{background:@hoverBg@;}"
        "QHeaderView::up-arrow{image:url(@chevUp@);width:9px;height:9px;padding-right:4px;}"
        "QHeaderView::down-arrow{image:url(@chevDown@);width:9px;height:9px;padding-right:4px;}"
        "QTableView::item:hover:!selected,QListWidget::item:hover:!selected,QTreeWidget::item:hover:!selected{background:@itemHoverBg@;}"
        "QTableView::item:selected,QListWidget::item:selected,QTreeWidget::item:selected{background:@sel@;color:@selText@;}"
        "QTableView::item:selected:!active,QListWidget::item:selected:!active,QTreeWidget::item:selected:!active{background:@selInactive@;color:@text@;}"
        "QToolButton{background:@elevated@;color:@text@;border:1px solid @inputBorder@;border-radius:6px;padding:4px 8px;min-height:24px;}"
        "QToolButton:pressed{background:@border@;}"
        "QLineEdit QToolButton{border:none;background:transparent;padding:0;margin:0;min-height:0;min-width:0;}"
        "QLineEdit QToolButton:hover{background:transparent;border:none;}"
        "QLineEdit QToolButton:pressed{background:transparent;border:none;}"
        "QProgressBar{background:@surface@;border:1px solid @border@;border-radius:4px;text-align:center;color:@text@;min-height:14px;}"
        "QProgressBar::chunk{background:@accent@;border-radius:3px;}"

        // Splitter handles (1px centered hairline inside a comfortable 5px grab target)
        "QSplitter::handle{background:@splitterHandle@;}"
        "QSplitter::handle:horizontal{width:5px;margin:0 2px;}"
        "QSplitter::handle:vertical{height:5px;margin:2px 0;}"

        // Scrollbars (slim VSCode style)
        "QScrollBar:vertical{background:transparent;width:10px;margin:0;}"
        "QScrollBar::handle:vertical{background:@scrollHandle@;min-height:28px;border-radius:4px;}"
        "QScrollBar::handle:vertical:hover{background:@scrollHandleHover@;}"
        "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical,QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{height:0;background:transparent;}"
        "QScrollBar:horizontal{background:transparent;height:10px;margin:0;}"
        "QScrollBar::handle:horizontal{background:@scrollHandle@;min-width:28px;border-radius:4px;}"
        "QScrollBar::handle:horizontal:hover{background:@scrollHandleHover@;}"
        "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal,QScrollBar::add-page:horizontal,QScrollBar::sub-page:horizontal{width:0;background:transparent;}"

        // Scroll area
        "QScrollArea{border:none;background:transparent;}"

        // Status bar (VSCode single accent bar)
        "QStatusBar{background:@accent@;color:#ffffff;border-top:none;min-height:26px;max-height:26px;padding:0 4px;}"
        "QStatusBar::item{border:none;margin:0;padding:0;}"
        "QToolButton[role=\"statusButton\"]{background:transparent;color:#ffffff;border:none;border-radius:3px;padding:0 8px;margin:0;min-height:20px;max-height:20px;}"
        "QToolButton[role=\"statusButton\"]:pressed{background:rgba(255,255,255,0.24);}"

        // Floating overlays & tooltips
        "QFrame#badgeZoomOverlay{background:@overlayBg@;border:1px solid @border@;border-radius:8px;}"
        "QScrollArea#badgePreviewScroll,QWidget#badgePreviewViewport,QLabel#badgeCanvasPreview{background:@win@;border:none;color:@muted@;}"
        "QFrame#commandPalette{background:@surface@;border:1px solid @inputBorder@;border-radius:8px;}"
        "QFrame#commandPalette QLineEdit{background:@win@;border:1px solid @accent@;border-radius:6px;padding:5px 10px;min-height:30px;}"
        "QFrame#commandPalette QListWidget{border:none;background:@surface@;border-radius:6px;}"
        "QFrame#commandPalette QListWidget::item{padding:5px 8px;border-radius:4px;}"
        "QToolTip{background:@surface@;color:@text@;border:1px solid @border@;border-radius:4px;padding:2px 6px;font-size:11px;}"

        // Dense, crisper styling scoped to Settings page
        "QWidget#settingsPage QFrame[role=\"sectionCard\"]{border-radius:4px;}"
        "QWidget#settingsPage QPushButton[role=\"sectionHeader\"]{border-top-left-radius:3px;border-top-right-radius:3px;padding:5px 10px;min-height:24px;font-size:12px;}"
        "QWidget#settingsPage QLineEdit,QWidget#settingsPage QSpinBox,QWidget#settingsPage QDoubleSpinBox,QWidget#settingsPage QComboBox{border-radius:4px;min-height:24px;padding:2px 8px;}"
        "QWidget#settingsPage QComboBox{padding:2px 26px 2px 8px;}"
        "QWidget#settingsPage QSpinBox,QWidget#settingsPage QDoubleSpinBox{padding:2px 22px 2px 8px;}"
        "QWidget#settingsPage QPushButton{border-radius:4px;min-height:26px;padding:3px 12px;}"
        "QWidget#settingsPage QPushButton#settingsFloatingSaveBtn{border-radius:5px;min-height:32px;padding:6px 18px;font-weight:600;}"
    ) + instantHoverQss;

    const QList<QPair<QLatin1String, QString>> tokens = {
        {QLatin1String("@winBackdrop@"), winBackdrop},
        {QLatin1String("@surfaceBackdrop@"), surfaceBackdrop},
        {QLatin1String("@win@"), win},
        {QLatin1String("@surface@"), surface},
        {QLatin1String("@elevated@"), elevated},
        {QLatin1String("@hoverBg@"), hoverBg},
        {QLatin1String("@subtleHoverBg@"), subtleHoverBg},
        {QLatin1String("@itemHoverBg@"), itemHoverBg},
        {QLatin1String("@border@"), border},
        {QLatin1String("@splitterHandle@"), splitterHandle},
        {QLatin1String("@inputBorder@"), inputBorder},
        {QLatin1String("@hoverBorder@"), hoverBorder},
        {QLatin1String("@text@"), text},
        {QLatin1String("@muted@"), muted},
        {QLatin1String("@sel@"), sel},
        {QLatin1String("@selInactive@"), selInactive},
        {QLatin1String("@selText@"), selText},
        {QLatin1String("@canvas@"), canvas},
        {QLatin1String("@accent@"), accent},
        {QLatin1String("@accentHover@"), accentHover},
        {QLatin1String("@accentPressed@"), accentPressed},
        {QLatin1String("@danger@"), danger},
        {QLatin1String("@dangerBg@"), dangerBg},
        {QLatin1String("@ok@"), ok},
        {QLatin1String("@okBg@"), okBg},
        {QLatin1String("@warn@"), warn},
        {QLatin1String("@warnBg@"), warnBg},
        {QLatin1String("@disabledText@"), disabledText},
        {QLatin1String("@overlayBg@"), overlayBg},
        {QLatin1String("@scrollHandle@"), scrollHandle},
        {QLatin1String("@scrollHandleHover@"), scrollHandleHover},
        {QLatin1String("@menuSel@"), menuSel},
        {QLatin1String("@chevUp@"), chevUp},
        {QLatin1String("@chevDown@"), chevDown},
        {QLatin1String("@checkWhite@"), checkWhite},
    };
    for (const auto &token : tokens)
        qss.replace(token.first, token.second);
    return qss;
}

} // namespace

void setButtonVariant(QAbstractButton *button, const QString &variant)
{
    if (!button) return;
    button->setProperty("variant", variant);
    repolish(button);
}

void setTone(QWidget *widget, const QString &tone)
{
    if (!widget) return;
    widget->setProperty("tone", tone);
    repolish(widget);
}

void setRole(QWidget *widget, const QString &role)
{
    if (!widget) return;
    widget->setProperty("role", role);
    repolish(widget);
}

void setFieldState(QWidget *widget, const QString &state)
{
    if (!widget) return;
    widget->setProperty("fieldState", state);
    repolish(widget);
}

bool isDarkPalette(const QWidget *widget)
{
    const QPalette pal = widget ? widget->palette() : QApplication::palette();
    return pal.color(QPalette::Window).lightness() < 128;
}

void applyWindowTitleBarTheme(QWidget *window, bool dark)
{
#ifdef Q_OS_WIN
    if (!window) return;
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) return;
    BOOL dm = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm)); // DWMWA_USE_IMMERSIVE_DARK_MODE
#else
    Q_UNUSED(window);
    Q_UNUSED(dark);
#endif
}

void applyTheme(QApplication *app, QWidget *mainWindow, bool dark, bool translucentBackdrop)
{
    if (!app) return;
    if (app->style()->objectName().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) != 0)
        app->setStyle(QStringLiteral("Fusion"));

    QPalette p = app->style()->standardPalette();
    if (dark) {
        p.setColor(QPalette::Window, QColor(30, 30, 30));
        p.setColor(QPalette::WindowText, QColor(212, 212, 212));
        p.setColor(QPalette::Base, QColor(37, 37, 38));
        p.setColor(QPalette::AlternateBase, QColor(42, 42, 45));
        p.setColor(QPalette::Text, QColor(212, 212, 212));
        p.setColor(QPalette::Button, QColor(45, 45, 48));
        p.setColor(QPalette::ButtonText, QColor(212, 212, 212));
        p.setColor(QPalette::BrightText, QColor(229, 72, 77));
        p.setColor(QPalette::Highlight, QColor(0, 122, 204));
        p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipBase, QColor(37, 37, 38));
        p.setColor(QPalette::ToolTipText, QColor(212, 212, 212));
        p.setColor(QPalette::PlaceholderText, QColor(138, 138, 138));
        p.setColor(QPalette::Link, QColor(79, 156, 214));
        p.setColor(QPalette::Mid, QColor(90, 90, 90));
        p.setColor(QPalette::Dark, QColor(68, 68, 68));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(110, 110, 110));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(110, 110, 110));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(110, 110, 110));
    } else {
        p.setColor(QPalette::Window, QColor(255, 255, 255));
        p.setColor(QPalette::WindowText, QColor(44, 44, 44));
        p.setColor(QPalette::Base, QColor(255, 255, 255));
        p.setColor(QPalette::AlternateBase, QColor(246, 246, 246));
        p.setColor(QPalette::Text, QColor(44, 44, 44));
        p.setColor(QPalette::Button, QColor(243, 243, 243));
        p.setColor(QPalette::ButtonText, QColor(44, 44, 44));
        p.setColor(QPalette::BrightText, QColor(200, 0, 0));
        p.setColor(QPalette::Highlight, QColor(0, 122, 204));
        p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipBase, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipText, QColor(44, 44, 44));
        p.setColor(QPalette::PlaceholderText, QColor(140, 140, 140));
        p.setColor(QPalette::Link, QColor(0, 102, 204));
        p.setColor(QPalette::Mid, QColor(158, 158, 158));
        p.setColor(QPalette::Dark, QColor(120, 120, 120));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(160, 160, 160));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(160, 160, 160));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(160, 160, 160));
    }

    app->setPalette(p);
    const bool smoothHover = (animationLevel() != AnimationLevel::Off);
    app->setStyleSheet(buildStyleSheet(dark, translucentBackdrop, smoothHover));
    installWheelFocusGuard(app);
    installTableZoom(app);
    installSmoothScroll(app);
    installSmoothHover(app);

    if (mainWindow) {
        if (auto *tabs = mainWindow->findChild<QTabWidget *>(QStringLiteral("mainWorkspaceTabs"))) {
            const QColor wsColor = dark ? QColor(30, 30, 30) : QColor(255, 255, 255);
            QPalette tabPalette = tabs->palette();
            tabPalette.setColor(QPalette::Window, wsColor);
            tabPalette.setColor(QPalette::Base, wsColor);
            tabs->setPalette(tabPalette);
            tabs->setAutoFillBackground(true);
            if (tabs->tabBar()) {
                tabs->tabBar()->setPalette(tabPalette);
                tabs->tabBar()->setAutoFillBackground(true);
                repolish(tabs->tabBar());
            }
            repolish(tabs);
        }
        applyWindowTitleBarTheme(mainWindow, dark);
    }
}

class WheelFocusGuard final : public QObject
{
public:
    explicit WheelFocusGuard(QApplication *app) : QObject(app)
    {
        setObjectName(QStringLiteral("uikitWheelFocusGuard"));
        if (app) app->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (m_forwarding) return false;
        const QEvent::Type type = event->type();
        if (type == QEvent::Polish || type == QEvent::Show) {
            if (auto *spin = qobject_cast<QAbstractSpinBox *>(watched)) {
                if (spin->focusPolicy() == Qt::WheelFocus)
                    spin->setFocusPolicy(Qt::StrongFocus);
            } else if (auto *combo = qobject_cast<QComboBox *>(watched)) {
                if (combo->focusPolicy() == Qt::WheelFocus)
                    combo->setFocusPolicy(Qt::StrongFocus);
            }
            return false;
        }
        if (type != QEvent::Wheel) return false;

        QWidget *control = qobject_cast<QAbstractSpinBox *>(watched);
        if (!control) control = qobject_cast<QComboBox *>(watched);
        if (!control && watched) {
            QObject *p = watched->parent();
            if (auto *sp = qobject_cast<QAbstractSpinBox *>(p)) control = sp;
            else if (auto *cb = qobject_cast<QComboBox *>(p)) control = cb;
        }
        if (!control) return false;

        if (control->focusPolicy() == Qt::WheelFocus)
            control->setFocusPolicy(Qt::StrongFocus);

        QWidget *fw = QApplication::focusWidget();
        const bool focused = control->hasFocus() || (fw && control->isAncestorOf(fw));
        if (focused) return false;

        event->ignore();
        // Forward wheel scrolling to nearest ancestor scroll area so scrolling never stalls over controls.
        QWidget *ancestor = control->parentWidget();
        while (ancestor) {
            if (auto *scroll = qobject_cast<QAbstractScrollArea *>(ancestor)) {
                if (scroll->viewport()) {
                    m_forwarding = true;
                    QCoreApplication::sendEvent(scroll->viewport(), event);
                    m_forwarding = false;
                }
                break;
            }
            ancestor = ancestor->parentWidget();
        }
        return true;
    }

private:
    bool m_forwarding = false;
};

void setAnimationLevel(AnimationLevel level)
{
    g_animationLevel = level;
}

AnimationLevel animationLevel()
{
    return g_animationLevel;
}

int scaledDuration(int fullMs, int reducedMs)
{
    switch (g_animationLevel) {
    case AnimationLevel::Off:
        return 0;
    case AnimationLevel::Reduced:
        return reducedMs >= 0 ? reducedMs : qMax(60, fullMs / 2);
    case AnimationLevel::Full:
    default:
        return qMax(0, fullMs);
    }
}

class SmoothScrollGuard final : public QObject
{
public:
    explicit SmoothScrollGuard(QApplication *app) : QObject(app)
    {
        setObjectName(QStringLiteral("uikitSmoothScrollGuard"));
        m_tick.setTimerType(Qt::PreciseTimer);
        m_tick.setInterval(8);
        connect(&m_tick, &QTimer::timeout, this, &SmoothScrollGuard::step);
        if (app) app->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (animationLevel() == AnimationLevel::Off || event->type() != QEvent::Wheel)
            return false;
        auto *we = static_cast<QWheelEvent *>(event);
        if (we->modifiers().testFlag(Qt::ControlModifier))
            return false;
        if (!we->pixelDelta().isNull())
            return false;
        const QPoint angle = we->angleDelta();
        if (angle.isNull()) return false;

        auto *viewport = qobject_cast<QWidget *>(watched);
        auto *area = viewport ? qobject_cast<QAbstractScrollArea *>(viewport->parentWidget()) : nullptr;
        if (!area || area->viewport() != viewport) return false;

        const bool horizontal = we->modifiers().testFlag(Qt::ShiftModifier) || angle.y() == 0;
        QScrollBar *bar = horizontal ? area->horizontalScrollBar() : area->verticalScrollBar();
        if (!bar || !bar->isVisible() || bar->maximum() <= bar->minimum()) return false;

        const int deltaAngle = horizontal ? (angle.x() != 0 ? angle.x() : angle.y()) : angle.y();
        if (deltaAngle == 0) return false;

        const qreal steps = deltaAngle / 120.0;
        const qreal stepPx = qMax(42.0, qreal(bar->singleStep()) * 3.0);
        const qreal curVal = bar->value();
        auto it = m_targets.find(bar);
        const qreal baseTarget = (it != m_targets.end()) ? it->target : curVal;
        const qreal clampedDesired = qBound(qreal(bar->minimum()),
                                            baseTarget - steps * stepPx,
                                            qreal(bar->maximum()));

        // 已在边界且继续向外滚动时直接丢弃，避免空转定时器引起边缘卡顿
        if ((clampedDesired <= bar->minimum() && curVal <= bar->minimum())
            || (clampedDesired >= bar->maximum() && curVal >= bar->maximum())) {
            m_targets.remove(bar);
            if (m_targets.isEmpty()) m_tick.stop();
            we->accept();
            return true;
        }

        if (it == m_targets.end()) {
            AnimState st;
            st.current = curVal;
            st.target = clampedDesired;
            connect(bar, &QAbstractSlider::sliderPressed, this, [this, bar] {
                m_targets.remove(bar);
            });
            connect(bar, &QObject::destroyed, this, [this, bar] {
                m_targets.remove(bar);
            });
            it = m_targets.insert(bar, st);
        } else {
            it->target = clampedDesired;
        }

        if (!m_tick.isActive()) {
            m_clock.start();
            m_tick.start();
        }
        we->accept();
        return true;
    }

private:
    struct AnimState {
        qreal current = 0.0;
        qreal target = 0.0;
    };

    void step()
    {
        const qreal dtSec = m_clock.isValid()
            ? qBound(0.002, m_clock.restart() / 1000.0, 0.05)
            : 0.008;
        const qreal speed = (animationLevel() == AnimationLevel::Full) ? 14.5 : 19.0;
        const qreal alpha = 1.0 - std::exp(-speed * dtSec);

        for (auto it = m_targets.begin(); it != m_targets.end(); ) {
            QScrollBar *bar = it.key();
            if (!bar || !bar->isVisible()) {
                it = m_targets.erase(it);
                continue;
            }
            it->target = qBound(qreal(bar->minimum()), it->target, qreal(bar->maximum()));
            const qreal diff = it->target - it->current;
            if (std::abs(diff) < 0.8) {
                const int finalVal = qRound(it->target);
                if (finalVal != bar->value()) bar->setValue(finalVal);
                it = m_targets.erase(it);
                continue;
            }
            it->current += diff * alpha;
            const int nextVal = qRound(it->current);
            if (nextVal != bar->value())
                bar->setValue(nextVal);
            ++it;
        }
        if (m_targets.isEmpty()) m_tick.stop();
    }

    QHash<QScrollBar *, AnimState> m_targets;
    QElapsedTimer m_clock;
    QTimer m_tick;
};

void installSmoothScroll(QApplication *app)
{
    if (!app) return;
    if (app->findChild<QObject *>(QStringLiteral("uikitSmoothScrollGuard"),
                                  Qt::FindDirectChildrenOnly))
        return;
    new SmoothScrollGuard(app);
}

void applyPopupMenuStyle(QMenu *menu)
{
    if (!menu) return;
    const bool dark = isDarkPalette(menu);
#ifdef Q_OS_WIN
    if (menu->testAttribute(Qt::WA_WState_Created) || menu->internalWinId()) {
        HWND hwnd = reinterpret_cast<HWND>(menu->winId());
        if (hwnd) {
            BOOL dm = dark ? TRUE : FALSE;
            DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm)); // DWMWA_USE_IMMERSIVE_DARK_MODE
            const quint32 cornerPref = 2; // DWMWCP_ROUND
            const HRESULT cornerHr = DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
            const QColor borderColor = dark ? QColor(60, 60, 60) : QColor(220, 220, 220);
            const quint32 colorRef = quint32(borderColor.red())
                | (quint32(borderColor.green()) << 8)
                | (quint32(borderColor.blue()) << 16);
            DwmSetWindowAttribute(hwnd, 34, &colorRef, sizeof(colorRef)); // DWMWA_BORDER_COLOR
            const bool rounded = SUCCEEDED(cornerHr);
            if (menu->property("dwmRounded").toBool() != rounded) {
                menu->setProperty("dwmRounded", rounded);
                repolish(menu);
            }
            if (!rounded && !menu->testAttribute(Qt::WA_TranslucentBackground)) {
                menu->setWindowFlags(menu->windowFlags()
                                     | Qt::FramelessWindowHint
                                     | Qt::NoDropShadowWindowHint);
                menu->setAttribute(Qt::WA_TranslucentBackground, true);
            }
            return;
        }
    }
#else
    Q_UNUSED(dark);
#endif
    if (!menu->property("dwmRounded").toBool()) {
        menu->setProperty("dwmRounded", false);
        menu->setAttribute(Qt::WA_TranslucentBackground, true);
    }
}

namespace {

bool isInsideSettingsPage(const QWidget *widget)
{
    for (const QWidget *w = widget; w; w = w->parentWidget()) {
        if (w->objectName() == QLatin1String("settingsPage"))
            return true;
    }
    return false;
}

qreal controlCornerRadius(const QWidget *target)
{
    if (!target) return 6.0;
    if (target->objectName() == QLatin1String("settingsFloatingSaveBtn"))
        return 5.0;
    if (target->property("role").toString() == QLatin1String("statusButton"))
        return 3.0;
    if (isInsideSettingsPage(target))
        return 4.0;
    return 6.0;
}

QRect comboDropDownInsetRect(const QComboBox *combo)
{
    if (!combo) return {};
    const int w = combo->width();
    const int h = combo->height();
    if (w < 30 || h < 12) return {};
    QStyleOptionComboBox opt;
    opt.initFrom(combo);
    opt.editable = combo->isEditable();
    QRect r = combo->style()->subControlRect(QStyle::CC_ComboBox, &opt,
                                             QStyle::SC_ComboBoxArrow, combo);
    if (!r.isValid() || r.width() < 12)
        r = QRect(w - 26, 2, 24, h - 4);
    r = r.intersected(QRect(2, 2, w - 4, h - 4));
    return r;
}

QRect spinButtonInsetRect(const QAbstractSpinBox *spin, bool up)
{
    if (!spin) return {};
    const int w = spin->width();
    const int h = spin->height();
    if (w < 28 || h < 12) return {};
    QStyleOptionSpinBox opt;
    opt.initFrom(spin);
    QRect r = spin->style()->subControlRect(QStyle::CC_SpinBox, &opt,
                                            up ? QStyle::SC_SpinBoxUp : QStyle::SC_SpinBoxDown,
                                            spin);
    if (!r.isValid() || r.width() < 10) {
        const int half = (h - 4) / 2;
        r = up ? QRect(w - 22, 2, 20, half)
               : QRect(w - 22, 2 + half, 20, h - 4 - half);
    }
    return r.intersected(QRect(2, 2, w - 4, h - 4));
}

class HoverOverlay final : public QWidget
{
public:
    explicit HoverOverlay(QWidget *target)
        : QWidget(target), m_target(target)
    {
        setObjectName(QStringLiteral("uikitHoverOverlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_StyledBackground, false);
        setAutoFillBackground(false);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(target->rect());
        target->installEventFilter(this);
        raise();
        hide();
    }

    qreal outerProgress = 0.0;
    qreal subProgress = 0.0;
    int subPart = 0; // 0=none, 1=combo/up, 2=down
    QHash<int, qreal> tabProgress;

    void syncVisibility()
    {
        if (!m_target) {
            hide();
            return;
        }
        bool anyTab = false;
        for (qreal v : std::as_const(tabProgress)) {
            if (v > 0.004) { anyTab = true; break; }
        }
        const bool showNow = (outerProgress > 0.004) || (subProgress > 0.004) || anyTab;
        if (showNow) {
            if (geometry() != m_target->rect())
                setGeometry(m_target->rect());
            if (!isVisible()) {
                show();
                raise();
            }
            update();
        } else if (isVisible()) {
            hide();
        }
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_target && event->type() == QEvent::Resize) {
            setGeometry(m_target->rect());
            if (isVisible()) update();
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (!m_target || !m_target->isEnabled()) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const bool dark = isDarkPalette(m_target);
        if (auto *tabBar = qobject_cast<QTabBar *>(m_target.data())) {
            paintTabBar(painter, tabBar, dark);
            return;
        }
        if (auto *handle = qobject_cast<QSplitterHandle *>(m_target.data())) {
            const qreal p = qBound(0.0, outerProgress, 1.0);
            if (p <= 0.004) return;
            QColor accent(QStringLiteral("#007acc"));
            accent.setAlphaF(0.50 * p);
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            if (handle->orientation() == Qt::Horizontal) {
                const qreal x = (width() - 2.0) / 2.0;
                painter.drawRoundedRect(QRectF(x, 0.0, 2.0, height()), 1.0, 1.0);
            } else {
                const qreal y = (height() - 2.0) / 2.0;
                painter.drawRoundedRect(QRectF(0.0, y, width(), 2.0), 1.0, 1.0);
            }
            return;
        }
        if (auto *combo = qobject_cast<QComboBox *>(m_target.data())) {
            paintInputControl(painter, combo, dark, true, false);
            return;
        }
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(m_target.data())) {
            paintInputControl(painter, spin, dark, false, true);
            return;
        }
        if (auto *edit = qobject_cast<QLineEdit *>(m_target.data())) {
            paintInputControl(painter, edit, dark, false, false);
            return;
        }
        if (auto *btn = qobject_cast<QAbstractButton *>(m_target.data())) {
            paintButton(painter, btn, dark);
        }
    }

private:
    void paintTabBar(QPainter &painter, QTabBar *tabBar, bool dark) const
    {
        const QColor tint = dark ? QColor(255, 255, 255) : QColor(15, 23, 42);
        const QColor accent(QStringLiteral("#007acc"));
        for (auto it = tabProgress.cbegin(); it != tabProgress.cend(); ++it) {
            const int idx = it.key();
            const qreal p = qBound(0.0, it.value(), 1.0);
            if (p <= 0.004 || idx < 0 || idx >= tabBar->count() || idx == tabBar->currentIndex())
                continue;
            const QRect r = tabBar->tabRect(idx);
            if (!r.isValid()) continue;

            QPainterPath path;
            const QRectF rf = QRectF(r).adjusted(0.5, 0.5, -1.0, 0.0);
            path.moveTo(rf.left(), rf.bottom());
            path.lineTo(rf.left(), rf.top() + 6.0);
            path.quadTo(rf.left(), rf.top(), rf.left() + 6.0, rf.top());
            path.lineTo(rf.right() - 6.0, rf.top());
            path.quadTo(rf.right(), rf.top(), rf.right(), rf.top() + 6.0);
            path.lineTo(rf.right(), rf.bottom());
            path.closeSubpath();

            QColor bg = tint;
            bg.setAlphaF((dark ? 0.075 : 0.055) * p);
            painter.fillPath(path, bg);

            QColor line = accent;
            line.setAlphaF(0.45 * p);
            painter.fillRect(QRectF(rf.left() + 6.0, rf.top(), qMax(0.0, rf.width() - 12.0), 2.0), line);
        }
    }

    void paintInputControl(QPainter &painter, QWidget *w, bool dark, bool isCombo, bool isSpin) const
    {
        const qreal radius = controlCornerRadius(w);
        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QWidget *fw = QApplication::focusWidget();
        const bool focused = w->hasFocus() || (fw && w->isAncestorOf(fw));

        // Unbroken outer hover border + ultra-subtle lift (skipped while focused so accent focus ring dominates)
        if (!focused && outerProgress > 0.004) {
            const qreal p = qBound(0.0, outerProgress, 1.0);
            QColor fill = dark ? QColor(255, 255, 255) : QColor(15, 23, 42);
            fill.setAlphaF((dark ? 0.032 : 0.024) * p);
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5),
                                    qMax(2.0, radius - 0.5), qMax(2.0, radius - 0.5));

            QColor borderCol = dark ? QColor(112, 118, 128) : QColor(148, 160, 176);
            borderCol.setAlphaF(0.88 * p);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(borderCol, 1.0));
            painter.drawRoundedRect(bounds, radius, radius);
        }

        // Smooth inset hover pill strictly inside the dropdown / spin arrow area
        if (subProgress > 0.004 && subPart != 0) {
            QRect sr;
            qreal pillR = 4.0;
            if (isCombo) {
                sr = comboDropDownInsetRect(static_cast<QComboBox *>(w));
                pillR = isInsideSettingsPage(w) ? 3.0 : 4.0;
            } else if (isSpin) {
                sr = spinButtonInsetRect(static_cast<QAbstractSpinBox *>(w), subPart == 1);
                pillR = 3.0;
            }
            if (sr.isValid() && !sr.isEmpty()) {
                const qreal sp = qBound(0.0, subProgress, 1.0);
                QColor pill = dark ? QColor(255, 255, 255) : QColor(15, 23, 42);
                pill.setAlphaF((dark ? 0.11 : 0.075) * sp);
                painter.setPen(Qt::NoPen);
                painter.setBrush(pill);
                painter.drawRoundedRect(QRectF(sr), pillR, pillR);
            }
        }
    }

    void paintButton(QPainter &painter, QAbstractButton *btn, bool dark) const
    {
        if (btn->isDown()) return;
        const qreal p = qBound(0.0, outerProgress, 1.0);
        if (p <= 0.004) return;

        const QString variant = btn->property("variant").toString();
        const QString role = btn->property("role").toString();
        const bool isPrimary = (variant == QLatin1String("primary") || variant == QLatin1String("face"));
        const bool isDanger = (variant == QLatin1String("danger"));
        const bool isGhost = (variant == QLatin1String("ghost"));
        const bool isStatus = (role == QLatin1String("statusButton"));
        const bool isSectionHdr = (role == QLatin1String("sectionHeader"));
        const bool isCheckedSeg = (variant == QLatin1String("segment") && btn->isChecked());

        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath path;
        if (isSectionHdr) {
            const qreal r = isInsideSettingsPage(btn) ? 3.0 : 7.0;
            path.moveTo(bounds.left(), bounds.bottom());
            path.lineTo(bounds.left(), bounds.top() + r);
            path.quadTo(bounds.left(), bounds.top(), bounds.left() + r, bounds.top());
            path.lineTo(bounds.right() - r, bounds.top());
            path.quadTo(bounds.right(), bounds.top(), bounds.right(), bounds.top() + r);
            path.lineTo(bounds.right(), bounds.bottom());
            path.closeSubpath();
        } else {
            const qreal r = controlCornerRadius(btn);
            path.addRoundedRect(bounds, r, r);
        }

        if (isPrimary || isCheckedSeg) {
            QColor lift(255, 255, 255);
            lift.setAlphaF(0.14 * p);
            painter.fillPath(path, lift);
        } else if (isStatus) {
            QColor lift(255, 255, 255);
            lift.setAlphaF(0.18 * p);
            painter.fillPath(path, lift);
        } else if (isDanger) {
            QColor tint(229, 72, 77);
            tint.setAlphaF((dark ? 0.16 : 0.10) * p);
            painter.fillPath(path, tint);
        } else {
            QColor lift = dark ? QColor(255, 255, 255) : QColor(15, 23, 42);
            lift.setAlphaF((isGhost ? (dark ? 0.085 : 0.055) : (dark ? 0.075 : 0.048)) * p);
            painter.fillPath(path, lift);

            if (!isGhost && !isSectionHdr) {
                QColor bCol = dark ? QColor(112, 118, 128) : QColor(148, 160, 176);
                bCol.setAlphaF(0.80 * p);
                painter.setBrush(Qt::NoBrush);
                painter.setPen(QPen(bCol, 1.0));
                painter.drawPath(path);
            }
        }
    }

    QPointer<QWidget> m_target;
};

class HoverTransitionManager final : public QObject
{
public:
    explicit HoverTransitionManager(QApplication *app) : QObject(app)
    {
        setObjectName(QStringLiteral("uikitHoverTransitionManager"));
        m_tick.setTimerType(Qt::PreciseTimer);
        m_tick.setInterval(8);
        connect(&m_tick, &QTimer::timeout, this, &HoverTransitionManager::step);
        if (app) app->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        const QEvent::Type type = event->type();

        // Automatically apply rounded corners & matching theme chrome to all popup menus (incl. tray menu)
        if (type == QEvent::Show) {
            if (auto *menu = qobject_cast<QMenu *>(watched))
                applyPopupMenuStyle(menu);
            return false;
        }

        if (type != QEvent::Enter && type != QEvent::Leave
            && type != QEvent::HoverEnter && type != QEvent::HoverMove && type != QEvent::HoverLeave
            && type != QEvent::MouseMove && type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease
            && type != QEvent::FocusIn && type != QEvent::FocusOut
            && type != QEvent::Hide && type != QEvent::EnabledChange) {
            return false;
        }

        if (animationLevel() == AnimationLevel::Off) {
            if (!m_states.isEmpty()) clearAll();
            return false;
        }

        QWidget *target = resolveTarget(watched);
        if (!target) return false;

        if (type == QEvent::Hide || type == QEvent::EnabledChange) {
            if (!target->isVisible() || !target->isEnabled()) {
                auto it = m_states.find(target);
                if (it != m_states.end()) {
                    it->targetOuter = 0.0;
                    it->targetSub = 0.0;
                    it->targetTab = -1;
                    if (it->overlay) {
                        it->overlay->outerProgress = 0.0;
                        it->overlay->subProgress = 0.0;
                        it->overlay->tabProgress.clear();
                        it->overlay->syncVisibility();
                    }
                }
            }
            return false;
        }

        if (type == QEvent::FocusIn || type == QEvent::FocusOut
            || type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease) {
            auto it = m_states.find(target);
            if (it != m_states.end() && it->overlay && it->overlay->isVisible())
                it->overlay->update();
            return false;
        }

        const QPoint globalPos = QCursor::pos();
        const QPoint localPos = target->mapFromGlobal(globalPos);
        const bool isSubLeave = (watched != target)
                                && (type == QEvent::Leave || type == QEvent::HoverLeave);
        const bool insideTarget = (isSubLeave || (type != QEvent::Leave && type != QEvent::HoverLeave))
                                  && target->rect().contains(localPos);

        if (auto *tabBar = qobject_cast<QTabBar *>(target)) {
            const int hoveredIdx = insideTarget ? tabBar->tabAt(localPos) : -1;
            const int targetIdx = (hoveredIdx >= 0 && hoveredIdx != tabBar->currentIndex())
                                      ? hoveredIdx : -1;
            ensureState(target).targetTab = targetIdx;
            ensureTicking();
            return false;
        }

        AnimState &st = ensureState(target);
        st.targetOuter = insideTarget ? 1.0 : 0.0;
        if (auto *combo = qobject_cast<QComboBox *>(target)) {
            const bool inArrow = insideTarget && comboDropDownInsetRect(combo).contains(localPos);
            st.targetSub = inArrow ? 1.0 : 0.0;
            if (inArrow && st.overlay) st.overlay->subPart = 1;
        } else if (auto *spin = qobject_cast<QAbstractSpinBox *>(target)) {
            const bool inUp = insideTarget && spinButtonInsetRect(spin, true).contains(localPos);
            const bool inDown = insideTarget && !inUp && spinButtonInsetRect(spin, false).contains(localPos);
            st.targetSub = (inUp || inDown) ? 1.0 : 0.0;
            if (st.overlay && (inUp || inDown))
                st.overlay->subPart = inUp ? 1 : 2;
        } else {
            st.targetSub = 0.0;
        }
        ensureTicking();
        return false;
    }

private:
    struct AnimState {
        QPointer<HoverOverlay> overlay;
        qreal targetOuter = 0.0;
        qreal targetSub = 0.0;
        int targetTab = -1;
    };

    static QWidget *resolveTarget(QObject *watched)
    {
        auto *w = qobject_cast<QWidget *>(watched);
        if (!w) return nullptr;
        if (w->objectName() == QLatin1String("uikitHoverOverlay"))
            return nullptr;

        // Treat inner QLineEdit of QComboBox / QAbstractSpinBox as part of the parent control
        if (auto *edit = qobject_cast<QLineEdit *>(w)) {
            if (auto *combo = qobject_cast<QComboBox *>(edit->parentWidget()))
                return combo->isEnabled() ? combo : nullptr;
            if (auto *spin = qobject_cast<QAbstractSpinBox *>(edit->parentWidget()))
                return spin->isEnabled() ? spin : nullptr;
            return edit->isEnabled() ? edit : nullptr;
        }
        if (auto *btn = qobject_cast<QPushButton *>(w)) {
            if (!btn->isEnabled()) return nullptr;
            const QString role = btn->property("role").toString();
            if (role == QLatin1String("iconButton") || role == QLatin1String("circleIconButton"))
                return nullptr;
            if (!btn->mask().isEmpty()) return nullptr;
            return btn;
        }
        if (auto *tb = qobject_cast<QToolButton *>(w)) {
            if (!tb->isEnabled()) return nullptr;
            if (qobject_cast<QLineEdit *>(tb->parentWidget())) return nullptr;
            return tb;
        }
        if (qobject_cast<QComboBox *>(w) || qobject_cast<QAbstractSpinBox *>(w)
            || qobject_cast<QTabBar *>(w) || qobject_cast<QSplitterHandle *>(w)) {
            return w->isEnabled() ? w : nullptr;
        }
        return nullptr;
    }

    AnimState &ensureState(QWidget *target)
    {
        auto it = m_states.find(target);
        if (it == m_states.end()) {
            AnimState st;
            auto *existing = static_cast<HoverOverlay *>(target->findChild<QWidget *>(
                QStringLiteral("uikitHoverOverlay"), Qt::FindDirectChildrenOnly));
            st.overlay = existing ? existing : new HoverOverlay(target);
            if (!existing) {
                connect(target, &QObject::destroyed, this, [this, target] {
                    m_states.remove(target);
                });
            }
            it = m_states.insert(target, st);
        } else if (!it->overlay) {
            it->overlay = new HoverOverlay(target);
        }
        return *it;
    }

    void ensureTicking()
    {
        if (!m_tick.isActive()) {
            m_clock.start();
            m_tick.start();
        }
    }

    void clearAll()
    {
        m_tick.stop();
        for (auto it = m_states.begin(); it != m_states.end(); ++it) {
            if (it->overlay) {
                it->overlay->outerProgress = 0.0;
                it->overlay->subProgress = 0.0;
                it->overlay->tabProgress.clear();
                it->overlay->syncVisibility();
            }
        }
        m_states.clear();
    }

    void step()
    {
        if (animationLevel() == AnimationLevel::Off) {
            clearAll();
            return;
        }
        const qreal dtSec = m_clock.isValid()
            ? qBound(0.002, m_clock.restart() / 1000.0, 0.05)
            : 0.008;
        const bool full = (animationLevel() == AnimationLevel::Full);
        const qreal alphaIn = 1.0 - std::exp(-(full ? 22.0 : 34.0) * dtSec);
        const qreal alphaOut = 1.0 - std::exp(-(full ? 14.0 : 24.0) * dtSec);

        for (auto it = m_states.begin(); it != m_states.end(); ) {
            QWidget *target = it.key();
            HoverOverlay *ov = it->overlay.data();
            if (!target || !ov) {
                it = m_states.erase(it);
                continue;
            }
            bool active = false;

            // Keep outer/sub synced with real pointer in case Leave was swallowed by a popup/child
            if (it->targetOuter > 0.0 || it->targetSub > 0.0 || it->targetTab >= 0) {
                const QPoint local = target->mapFromGlobal(QCursor::pos());
                if (!target->isVisible() || !target->rect().contains(local)) {
                    it->targetOuter = 0.0;
                    it->targetSub = 0.0;
                    it->targetTab = -1;
                } else if (auto *combo = qobject_cast<QComboBox *>(target)) {
                    const bool inArrow = comboDropDownInsetRect(combo).contains(local);
                    it->targetSub = inArrow ? 1.0 : 0.0;
                    if (inArrow) ov->subPart = 1;
                } else if (auto *spin = qobject_cast<QAbstractSpinBox *>(target)) {
                    const bool inUp = spinButtonInsetRect(spin, true).contains(local);
                    const bool inDown = !inUp && spinButtonInsetRect(spin, false).contains(local);
                    it->targetSub = (inUp || inDown) ? 1.0 : 0.0;
                    if (inUp || inDown) ov->subPart = inUp ? 1 : 2;
                } else if (auto *tabBar = qobject_cast<QTabBar *>(target)) {
                    const int idx = tabBar->tabAt(local);
                    it->targetTab = (idx >= 0 && idx != tabBar->currentIndex()) ? idx : -1;
                }
            }

            if (auto *tabBar = qobject_cast<QTabBar *>(target)) {
                Q_UNUSED(tabBar);
                if (it->targetTab >= 0 && !ov->tabProgress.contains(it->targetTab))
                    ov->tabProgress.insert(it->targetTab, 0.0);
                for (auto ti = ov->tabProgress.begin(); ti != ov->tabProgress.end(); ) {
                    const qreal goal = (ti.key() == it->targetTab) ? 1.0 : 0.0;
                    const qreal diff = goal - ti.value();
                    if (std::abs(diff) < 0.008) {
                        if (goal == 0.0) {
                            ti = ov->tabProgress.erase(ti);
                            continue;
                        }
                        ti.value() = goal;
                    } else {
                        ti.value() += diff * (diff > 0 ? alphaIn : alphaOut);
                        active = true;
                    }
                    ++ti;
                }
            } else {
                const qreal odiff = it->targetOuter - ov->outerProgress;
                if (std::abs(odiff) < 0.008) ov->outerProgress = it->targetOuter;
                else {
                    ov->outerProgress += odiff * (odiff > 0 ? alphaIn : alphaOut);
                    active = true;
                }
                const qreal sdiff = it->targetSub - ov->subProgress;
                if (std::abs(sdiff) < 0.008) {
                    ov->subProgress = it->targetSub;
                    if (ov->subProgress <= 0.004) ov->subPart = 0;
                } else {
                    ov->subProgress += sdiff * (sdiff > 0 ? alphaIn : alphaOut);
                    active = true;
                }
            }

            ov->syncVisibility();
            if (!active && ov->outerProgress <= 0.004 && ov->subProgress <= 0.004
                && ov->tabProgress.isEmpty()) {
                it = m_states.erase(it);
                continue;
            }
            ++it;
        }
        if (m_states.isEmpty()) m_tick.stop();
    }

    QHash<QWidget *, AnimState> m_states;
    QElapsedTimer m_clock;
    QTimer m_tick;
};

} // namespace

void installSmoothHover(QApplication *app)
{
    if (!app) return;
    if (app->findChild<QObject *>(QStringLiteral("uikitHoverTransitionManager"),
                                  Qt::FindDirectChildrenOnly))
        return;
    new HoverTransitionManager(app);
}

class TabTransitionOverlay final : public QWidget
{
public:
    explicit TabTransitionOverlay(QTabWidget *tabs, QStackedWidget *stack)
        : QWidget(stack), m_tabs(tabs), m_stack(stack)
    {
        setObjectName(QStringLiteral("uikitTabTransitionOverlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_StyledBackground, false);
        setAutoFillBackground(false);
        hide();

        m_prevIndex = m_tabs ? m_tabs->currentIndex() : -1;
        m_prevWidget = m_stack ? m_stack->currentWidget() : nullptr;

        if (m_tabs) {
            connect(m_tabs, &QTabWidget::currentChanged, this, [this](int nextIndex) {
                onTabChanged(nextIndex);
            });
        }
        if (m_stack) m_stack->installEventFilter(this);

        m_anim = new QVariantAnimation(this);
        m_anim->setEasingCurve(QEasingCurve::Linear);
        connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            m_elapsedMs = v.toReal();
            update();
        });
        connect(m_anim, &QVariantAnimation::finished, this, [this] {
            hide();
            m_prevSnapshot = QPixmap();
            m_nextSnapshot = QPixmap();
            m_bands.clear();
        });
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_stack && event->type() == QEvent::Resize && isVisible())
            setGeometry(m_stack->rect());
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (m_nextSnapshot.isNull() || m_bands.isEmpty()) return;
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));

        // 柔和无过冲减速（去除双影叠字与弹性晃动，短小利落不眩晕）
        QEasingCurve easeCurve(animationLevel() == AnimationLevel::Full
                                   ? QEasingCurve::OutQuart
                                   : QEasingCurve::OutCubic);
        const qreal dpr = m_nextSnapshot.devicePixelRatio();
        const int W = width();

        for (int i = 0; i < m_bands.size(); ++i) {
            const qreal u = qBound(0.0, (m_elapsedMs - i * m_staggerMs) / qMax(1.0, m_bandDurMs), 1.0);
            const qreal eased = easeCurve.valueForProgress(u);
            const qreal dy = (1.0 - eased) * m_liftPx;
            const qreal alpha = 0.38 + 0.62 * eased;
            const int y0 = m_bands[i].first;
            const int y1 = m_bands[i].second;
            const int h = y1 - y0;
            if (h <= 0) continue;
            const QRectF src(0.0, y0 * dpr, W * dpr, h * dpr);
            const QRectF dst(0.0, y0 + dy, W, h);
            painter.setOpacity(alpha);
            painter.drawPixmap(dst, m_nextSnapshot, src);
        }
    }

private:
    QVector<QPair<int, int>> computeBands(QWidget *page) const
    {
        const int H = m_stack ? m_stack->height() : (page ? page->height() : 0);
        if (H <= 0) return {};

        QVector<int> edges = {0, H};
        auto collectChildren = [&](QWidget *container) {
            if (!container) return;
            for (QObject *child : container->children()) {
                auto *cw = qobject_cast<QWidget *>(child);
                if (!cw || !cw->isVisible() || cw->height() < 24) continue;
                const QPoint topLeft = cw->mapTo(page, QPoint(0, 0));
                edges.append(qBound(0, topLeft.y(), H));
                edges.append(qBound(0, topLeft.y() + cw->height(), H));
            }
        };
        collectChildren(page);
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());

        QVector<int> merged = {0};
        for (int y : edges) {
            if (y == 0 || y == H) continue;
            if (y - merged.last() >= 80 && H - y >= 80)
                merged.append(y);
        }
        merged.append(H);

        QVector<QPair<int, int>> bands;
        for (int i = 0; i + 1 < merged.size(); ++i)
            bands.append({merged[i], merged[i + 1]});

        while (bands.size() < 2 && !bands.isEmpty()) {
            const int y0 = bands[0].first;
            const int y1 = bands[0].second;
            if (y1 - y0 < 160) break;
            const int mid = (y0 + y1) / 2;
            bands = {{y0, mid}, {mid, y1}};
        }

        while (bands.size() > 3) {
            int best = 0;
            int minSpan = bands[0].second - bands[0].first;
            for (int i = 1; i + 1 < bands.size(); ++i) {
                const int span = bands[i + 1].second - bands[i].first;
                if (span < minSpan) {
                    minSpan = span;
                    best = i;
                }
            }
            bands[best].second = bands[best + 1].second;
            bands.removeAt(best + 1);
        }
        return bands;
    }

    void onTabChanged(int nextIndex)
    {
        QWidget *newWidget = m_stack ? m_stack->currentWidget() : nullptr;
        const int oldIndex = m_prevIndex;
        m_prevIndex = nextIndex;
        m_prevWidget = newWidget;

        if (!m_stack || !newWidget || oldIndex < 0 || oldIndex == nextIndex)
            return;
        if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH"))
            return;
        if (newWidget->property("customEnterAnimation").toBool())
            return;
        if (animationLevel() == AnimationLevel::Off)
            return;
        if (m_stack->width() <= 0 || m_stack->height() <= 0)
            return;

        m_anim->stop();
        m_prevSnapshot = QPixmap();
        m_nextSnapshot = newWidget->grab();
        if (m_nextSnapshot.isNull()) return;
        m_bands = computeBands(newWidget);
        if (m_bands.isEmpty()) return;

        const bool full = (animationLevel() == AnimationLevel::Full);
        m_staggerMs = full ? 16.0 : 0.0;
        m_bandDurMs = full ? 120.0 : 85.0;
        m_liftPx = full ? 5.0 : 0.0;
        m_overshoot = 0.0;
        m_totalDurMs = qRound((m_bands.size() - 1) * m_staggerMs + m_bandDurMs);
        m_elapsedMs = 0.0;

        setGeometry(m_stack->rect());
        raise();
        show();

        m_anim->setDuration(m_totalDurMs);
        m_anim->setStartValue(0.0);
        m_anim->setEndValue(double(m_totalDurMs));
        m_anim->start();
    }

    QTabWidget *m_tabs = nullptr;
    QStackedWidget *m_stack = nullptr;
    QPointer<QWidget> m_prevWidget;
    int m_prevIndex = -1;
    QPixmap m_prevSnapshot;
    QPixmap m_nextSnapshot;
    QVector<QPair<int, int>> m_bands;
    qreal m_elapsedMs = 0.0;
    qreal m_staggerMs = 28.0;
    qreal m_bandDurMs = 190.0;
    qreal m_liftPx = 14.0;
    qreal m_overshoot = 1.15;
    int m_totalDurMs = 280;
    QVariantAnimation *m_anim = nullptr;
};

void installAnimatedTabWidget(QTabWidget *tabs)
{
    if (!tabs) return;
    auto *stack = tabs->findChild<QStackedWidget *>(QString(), Qt::FindDirectChildrenOnly);
    if (!stack) return;
    if (stack->findChild<QWidget *>(QStringLiteral("uikitTabTransitionOverlay"),
                                    Qt::FindDirectChildrenOnly))
        return;
    new TabTransitionOverlay(tabs, stack);
}

class TableZoomGuard final : public QObject
{
public:
    explicit TableZoomGuard(QApplication *app) : QObject(app)
    {
        setObjectName(QStringLiteral("uikitTableZoomGuard"));
        if (app) app->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel)
            return false;
        auto *we = static_cast<QWheelEvent *>(event);
        if (!we->modifiers().testFlag(Qt::ControlModifier))
            return false;
        const int delta = we->angleDelta().y();
        if (delta == 0)
            return false;

        auto *w = qobject_cast<QWidget *>(watched);
        QTableView *table = nullptr;
        while (w) {
            if (auto *tv = qobject_cast<QTableView *>(w)) {
                table = tv;
                break;
            }
            w = w->parentWidget();
        }
        if (!table)
            return false;

        // Preserve photo hover preview resize on marked photo-path columns (e.g. m_table col 7).
        const QVariant hoverColVar = table->property("uikitPhotoHoverColumn");
        if (hoverColVar.isValid() && table->viewport()) {
            const int hoverCol = hoverColVar.toInt();
            const QPoint vpPos = table->viewport()->mapFromGlobal(we->globalPosition().toPoint());
            if (table->viewport()->rect().contains(vpPos)) {
                const QModelIndex idx = table->indexAt(vpPos);
                if (idx.isValid() && idx.column() == hoverCol
                    && !idx.data(Qt::DisplayRole).toString().trimmed().isEmpty()) {
                    return false;
                }
            }
        }

        static constexpr int kStops[] = {70, 80, 90, 100, 110, 120, 130, 145, 160};
        constexpr int kCount = int(sizeof(kStops) / sizeof(kStops[0]));

        if (!table->property("uikitTableZoomPercent").isValid()) {
            qreal basePt = table->font().pointSizeF();
            if (basePt <= 0.0) basePt = QApplication::font().pointSizeF();
            if (basePt <= 0.0) basePt = 9.0;
            const int baseRowH = qMax(20, table->verticalHeader()->defaultSectionSize());
            const int baseHeaderH = qMax(24, table->horizontalHeader()->minimumHeight());
            table->setProperty("uikitTableZoomPercent", 100);
            table->setProperty("uikitTableBaseFontPt", basePt);
            table->setProperty("uikitTableBaseRowH", baseRowH);
            table->setProperty("uikitTableBaseHeaderH", baseHeaderH);
        }

        const int curPct = table->property("uikitTableZoomPercent").toInt();
        int nearest = 3; // 100%
        int bestDiff = qAbs(curPct - kStops[nearest]);
        for (int i = 0; i < kCount; ++i) {
            const int diff = qAbs(curPct - kStops[i]);
            if (diff < bestDiff) {
                bestDiff = diff;
                nearest = i;
            }
        }
        const int nextIdx = qBound(0, nearest + (delta > 0 ? 1 : -1), kCount - 1);
        const int nextPct = kStops[nextIdx];
        if (nextPct == curPct) {
            we->accept();
            return true;
        }

        const qreal basePt = table->property("uikitTableBaseFontPt").toReal();
        const int baseRowH = table->property("uikitTableBaseRowH").toInt();
        const int baseHeaderH = table->property("uikitTableBaseHeaderH").toInt();

        QFont f = table->font();
        f.setPointSizeF(qMax(6.5, basePt * nextPct / 100.0));
        table->setFont(f);
        table->horizontalHeader()->setFont(f);
        table->horizontalHeader()->setMinimumHeight(qMax(20, qRound(baseHeaderH * nextPct / 100.0)));

        const int rowH = qMax(20, qRound(baseRowH * nextPct / 100.0));
        table->verticalHeader()->setDefaultSectionSize(rowH);
        if (table->model() && table->model()->rowCount() <= 5000) {
            for (int r = 0; r < table->model()->rowCount(); ++r) {
                const auto mode = table->verticalHeader()->sectionResizeMode(r);
                if (mode == QHeaderView::Interactive || mode == QHeaderView::Fixed)
                    table->setRowHeight(r, rowH);
            }
        }

        const int iconPx = qMax(12, qRound(16.0 * nextPct / 100.0));
        table->setIconSize(QSize(iconPx, iconPx));
        table->setProperty("uikitTableZoomPercent", nextPct);
        table->doItemsLayout();
        if (table->viewport()) table->viewport()->update();

        QToolTip::showText(we->globalPosition().toPoint(),
                           QStringLiteral("表格视图：%1%").arg(nextPct),
                           table, QRect(), 900);
        we->accept();
        return true;
    }
};

void installWheelFocusGuard(QApplication *app)
{
    if (!app) return;
    if (app->findChild<QObject *>(QStringLiteral("uikitWheelFocusGuard"),
                                  Qt::FindDirectChildrenOnly))
        return;
    new WheelFocusGuard(app);
}

void installTableZoom(QApplication *app)
{
    if (!app) return;
    if (app->findChild<QObject *>(QStringLiteral("uikitTableZoomGuard"),
                                  Qt::FindDirectChildrenOnly))
        return;
    new TableZoomGuard(app);
}

class TabAlertOverlay final : public QWidget
{
public:
    explicit TabAlertOverlay(QTabBar *tabBar) : QWidget(tabBar), m_tabBar(tabBar)
    {
        setObjectName(QStringLiteral("uikitTabAlertOverlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_TranslucentBackground);
        setGeometry(tabBar->rect());
        tabBar->installEventFilter(this);
        connect(tabBar, &QTabBar::currentChanged, this, [this](int currentIndex) {
            onCurrentChanged(currentIndex);
        });
        raise();
        show();
    }

    void setAlert(int index, bool active)
    {
        if (!active) {
            if (m_states.contains(index)) {
                TabAlertState st = m_states.take(index);
                if (st.delayTimer) { st.delayTimer->stop(); st.delayTimer->deleteLater(); }
                if (st.anim) { st.anim->stop(); st.anim->deleteLater(); }
            }
            update();
            return;
        }
        const bool isCurrent = (m_tabBar && m_tabBar->currentIndex() == index);
        if (!m_states.contains(index)) {
            TabAlertState st;
            st.progress = 0.0;
            m_states.insert(index, st);
            if (isCurrent) {
                QEasingCurve curve(animationLevel() == AnimationLevel::Off
                                       ? QEasingCurve::Linear
                                       : QEasingCurve::OutBack);
                if (animationLevel() != AnimationLevel::Off) curve.setOvershoot(1.35);
                animateTo(index, 1.0, animationLevel() == AnimationLevel::Off ? 0 : 380, curve);
            }
        } else if (isCurrent) {
            QEasingCurve curve(animationLevel() == AnimationLevel::Off
                                   ? QEasingCurve::Linear
                                   : QEasingCurve::OutBack);
            if (animationLevel() != AnimationLevel::Off) curve.setOvershoot(1.35);
            animateTo(index, 1.0, animationLevel() == AnimationLevel::Off ? 0 : 380, curve);
        }
        setGeometry(m_tabBar->rect());
        raise();
        update();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_tabBar) {
            switch (event->type()) {
            case QEvent::Resize:
            case QEvent::Show:
            case QEvent::LayoutRequest:
                setGeometry(m_tabBar->rect());
                raise();
                update();
                break;
            case QEvent::Paint:
                update();
                break;
            default:
                break;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (!m_tabBar || m_states.isEmpty()) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        const QColor red(QStringLiteral("#e5484d"));
        for (auto it = m_states.cbegin(); it != m_states.cend(); ++it) {
            const int index = it.key();
            if (index < 0 || index >= m_tabBar->count() || !m_tabBar->isTabVisible(index))
                continue;
            const QRect r = m_tabBar->tabRect(index);
            if (!r.isValid() || r.width() < 12) continue;
            const qreal t = it.value().progress;
            const qreal tc = qBound(0.0, t, 1.0);
            const qreal mid = std::sin(3.141592653589793 * tc);
            const qreal dotD = 5.5;
            const qreal capW = qBound(22.0, double(r.width()) - 28.0, 38.0);
            const qreal capH = 3.5;
            qreal w = dotD;
            qreal h = dotD;
            if (t < 0.0) {
                // 收起到小球落地时保持正圆等比微弹，不缩成细椭圆
                const qreal pop = qMin(1.2, (-t) * 6.0);
                w = dotD + pop;
                h = dotD + pop;
            } else {
                w = dotD + (capW - dotD) * t;
                h = qMax(3.0, dotD + (capH - dotD) * tc - 0.45 * mid);
            }
            const qreal centerY = (r.bottom() - 4.5) + (0.4 * tc);
            const QRectF shape(r.center().x() - w / 2.0, centerY - h / 2.0, w, h);

            // 柔和微光晕仅在“完全动画”下绘制；“更少动画”保持相同弹性动效但不发光
            if (animationLevel() == AnimationLevel::Full && mid > 0.02) {
                QColor halo = red;
                halo.setAlpha(qRound(46.0 * mid));
                painter.setBrush(halo);
                const qreal pad = 3.5 * mid;
                painter.drawRoundedRect(shape.adjusted(-pad, -pad * 0.8, pad, pad * 0.8),
                                        (h + pad * 1.6) / 2.0, (h + pad * 1.6) / 2.0);
            }
            painter.setBrush(red);
            painter.drawRoundedRect(shape, h / 2.0, h / 2.0);
        }
    }

private:
    struct TabAlertState {
        qreal progress = 0.0;
        QVariantAnimation *anim = nullptr;
        QTimer *delayTimer = nullptr;
    };

    void onCurrentChanged(int currentIndex)
    {
        const QList<int> keys = m_states.keys();
        for (int index : keys) {
            if (index == currentIndex) {
                const bool animOn = (animationLevel() != AnimationLevel::Off);
                QEasingCurve curve(animOn ? QEasingCurve::OutBack : QEasingCurve::Linear);
                if (animOn) curve.setOvershoot(1.35);
                animateTo(index, 1.0, animOn ? 380 : 0, curve);
            } else {
                TabAlertState &st = m_states[index];
                if (st.anim) {
                    st.anim->stop();
                    st.anim->deleteLater();
                    st.anim = nullptr;
                }
                if (st.progress <= 0.001) continue;
                if (animationLevel() == AnimationLevel::Off) {
                    st.progress = 0.0;
                    update();
                    continue;
                }
                if (!st.delayTimer) {
                    st.delayTimer = new QTimer(this);
                    st.delayTimer->setSingleShot(true);
                    connect(st.delayTimer, &QTimer::timeout, this, [this, index] {
                        if (!m_states.contains(index)) return;
                        if (m_tabBar && m_tabBar->currentIndex() == index) return;
                        const bool animOn = (animationLevel() != AnimationLevel::Off);
                        QEasingCurve curve(animOn ? QEasingCurve::OutBack : QEasingCurve::Linear);
                        if (animOn) curve.setOvershoot(1.35);
                        animateTo(index, 0.0, animOn ? 400 : 0, curve);
                    });
                }
                st.delayTimer->start(140);
            }
        }
    }

    void animateTo(int index, qreal target, int durationMs, const QEasingCurve &curve)
    {
        if (!m_states.contains(index)) return;
        TabAlertState &st = m_states[index];
        if (st.delayTimer) st.delayTimer->stop();
        if (st.anim) {
            st.anim->stop();
            st.anim->deleteLater();
            st.anim = nullptr;
        }
        if (durationMs <= 0 || qAbs(st.progress - target) < 0.001) {
            st.progress = target;
            update();
            return;
        }
        auto *anim = new QVariantAnimation(this);
        anim->setDuration(durationMs);
        anim->setEasingCurve(curve);
        anim->setStartValue(st.progress);
        anim->setEndValue(target);
        connect(anim, &QVariantAnimation::valueChanged, this, [this, index](const QVariant &v) {
            if (!m_states.contains(index)) return;
            m_states[index].progress = v.toReal();
            update();
        });
        connect(anim, &QVariantAnimation::finished, this, [this, index, anim] {
            if (m_states.contains(index) && m_states[index].anim == anim)
                m_states[index].anim = nullptr;
            anim->deleteLater();
        });
        st.anim = anim;
        anim->start();
    }

    QTabBar *m_tabBar = nullptr;
    QMap<int, TabAlertState> m_states;
};

void setTabAlert(QTabBar *tabBar, int index, bool active, const QString &tooltip)
{
    if (!tabBar || index < 0) return;
    auto *overlay = static_cast<TabAlertOverlay *>(
        tabBar->findChild<QWidget *>(QStringLiteral("uikitTabAlertOverlay"),
                                     Qt::FindDirectChildrenOnly));
    if (!overlay) overlay = new TabAlertOverlay(tabBar);
    overlay->setAlert(index, active);
    if (!tooltip.isNull()) {
        if (!tooltip.isEmpty())
            tabBar->setTabToolTip(index, active ? tooltip : QString());
        else if (!active)
            tabBar->setTabToolTip(index, QString());
    }
}

void configureTable(QTableWidget *table, const QVector<ColumnSpec> &specs, bool checkable)
{
    if (!table) return;
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(28);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->setTextElideMode(Qt::ElideRight);
    table->setShowGrid(true);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);

    QHeaderView *header = table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setMinimumSectionSize(36);
    header->setStretchLastSection(false);
    header->setHighlightSections(false);

    preserveTableStatusOnSelection(table);
    if (checkable)
        enableCheckableHeaderToggle(table);

    new ResponsiveTableFilter(table, specs);
}

CollapsibleSection::CollapsibleSection(const QString &title, bool expanded, QWidget *parent)
    : QWidget(parent), m_title(title), m_expanded(expanded)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *frame = new QFrame(this);
    setRole(frame, QStringLiteral("sectionCard"));
    auto *frameLayout = new QVBoxLayout(frame);
    frameLayout->setContentsMargins(0, 0, 0, 0);
    frameLayout->setSpacing(0);

    m_headerBtn = new QPushButton(frame);
    m_headerBtn->setFlat(true);
    m_headerBtn->setCursor(Qt::PointingHandCursor);
    setRole(m_headerBtn, QStringLiteral("sectionHeader"));
    frameLayout->addWidget(m_headerBtn);

    m_content = new QWidget(frame);
    frameLayout->addWidget(m_content, 1);

    outer->addWidget(frame);

    m_expandAnim = new QPropertyAnimation(m_content, "maximumHeight", this);
    connect(m_expandAnim, &QPropertyAnimation::finished, this, [this] {
        if (m_expanded) {
            m_content->setMaximumHeight(QWIDGETSIZE_MAX);
        } else {
            m_content->setVisible(false);
            m_content->setMaximumHeight(QWIDGETSIZE_MAX);
        }
        applySizePolicy();
    });

    updateHeaderText();
    m_content->setVisible(m_expanded);
    applySizePolicy();
    connect(m_headerBtn, &QPushButton::clicked, this, [this] {
        setExpanded(!m_expanded, true);
    });
}

void CollapsibleSection::setStretchable(bool stretchable)
{
    m_stretchable = stretchable;
    applySizePolicy();
}

void CollapsibleSection::applySizePolicy()
{
    setSizePolicy(QSizePolicy::Preferred,
                  (m_stretchable && m_expanded) ? QSizePolicy::Expanding : QSizePolicy::Fixed);
    updateGeometry();
}

void CollapsibleSection::setExpanded(bool expanded, bool animated)
{
    if (m_expanded == expanded) return;
    m_expanded = expanded;
    updateHeaderText();
    m_expandAnim->stop();

    const int dur = animated ? scaledDuration(200, 110) : 0;
    if (dur <= 0 || !isVisible()) {
        m_content->setMaximumHeight(QWIDGETSIZE_MAX);
        m_content->setVisible(m_expanded);
        applySizePolicy();
        emit expandedChanged(m_expanded);
        return;
    }

    if (m_expanded) {
        m_content->setMaximumHeight(0);
        m_content->setVisible(true);
        const int targetH = qMax(1, m_content->sizeHint().height());
        m_expandAnim->setDuration(dur);
        m_expandAnim->setEasingCurve(QEasingCurve::OutCubic);
        m_expandAnim->setStartValue(0);
        m_expandAnim->setEndValue(targetH);
    } else {
        const int startH = qMax(0, m_content->height());
        m_content->setMaximumHeight(startH);
        m_expandAnim->setDuration(dur);
        m_expandAnim->setEasingCurve(QEasingCurve::InOutCubic);
        m_expandAnim->setStartValue(startH);
        m_expandAnim->setEndValue(0);
    }
    applySizePolicy();
    m_expandAnim->start();
    emit expandedChanged(m_expanded);
}

void CollapsibleSection::updateHeaderText()
{
    m_headerBtn->setText((m_expanded ? QStringLiteral("▾  ") : QStringLiteral("▸  ")) + m_title);
}

ProximityIconButton::ProximityIconButton(QWidget *hostPage, QWidget *parent)
    : QPushButton(parent), m_hostPage(hostPage)
{
    setRole(this, QStringLiteral("iconButton"));
    setFixedSize(32, 32);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setIconSize(QSize(16, 16));
    setFlat(true);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);
    setFocusPolicy(Qt::ClickFocus);
    m_fadeAnim = new QPropertyAnimation(this, "visualOpacity", this);
    if (qApp) qApp->installEventFilter(this);
}

void ProximityIconButton::setVisualOpacity(qreal opacity)
{
    const qreal clamped = qBound(0.0, opacity, 1.0);
    if (qAbs(m_visualOpacity - clamped) < 0.002) return;
    m_visualOpacity = clamped;
    update();
}

void ProximityIconButton::setForceVisible(bool force)
{
    m_forceVisible = force;
    if (force) {
        m_fadeAnim->stop();
        m_targetVisible = true;
        m_visualOpacity = 1.0;
        update();
    } else {
        setTargetVisible(false);
    }
}

void ProximityIconButton::setTargetVisible(bool visible)
{
    const bool desired = visible || m_forceVisible;
    if (desired == m_targetVisible) return;
    m_targetVisible = desired;
    m_fadeAnim->stop();
    const int dur = desired ? scaledDuration(200, 100) : scaledDuration(240, 110);
    if (dur <= 0) {
        setVisualOpacity(desired ? 1.0 : 0.0);
        return;
    }
    m_fadeAnim->setDuration(dur);
    m_fadeAnim->setEasingCurve(desired ? QEasingCurve::OutCubic : QEasingCurve::InOutCubic);
    m_fadeAnim->setStartValue(m_visualOpacity);
    m_fadeAnim->setEndValue(desired ? 1.0 : 0.0);
    m_fadeAnim->start();
}

bool ProximityIconButton::eventFilter(QObject *watched, QEvent *event)
{
    if (!m_hostPage || !m_hostPage->isVisible() || !isVisible())
        return QPushButton::eventFilter(watched, event);
    const QEvent::Type type = event->type();
    if (type == QEvent::MouseMove) {
        const auto *me = static_cast<QMouseEvent *>(event);
        const QPoint local = mapFromGlobal(me->globalPosition().toPoint());
        const bool isNear = rect().adjusted(-68, -68, 68, 68).contains(local);
        const bool inside = rect().contains(local);
        if (inside != m_hovered) {
            m_hovered = inside;
            update();
        }
        setTargetVisible(isNear);
    } else if (type == QEvent::Leave && watched == m_hostPage) {
        m_hovered = false;
        setTargetVisible(false);
    }
    return QPushButton::eventFilter(watched, event);
}

void ProximityIconButton::paintEvent(QPaintEvent *)
{
    if (m_visualOpacity <= 0.005) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setOpacity(m_visualOpacity);

    const bool dark = isDarkPalette(this);
    const int s = qMin(width(), height());
    const QRect sq((width() - s) / 2, (height() - s) / 2, s, s);
    if (m_hovered || isDown()) {
        QColor bg = dark ? QColor(255, 255, 255, isDown() ? 42 : 26)
                         : QColor(0, 0, 0, isDown() ? 30 : 16);
        painter.setPen(Qt::NoPen);
        painter.setBrush(bg);
        painter.drawRoundedRect(sq.adjusted(1, 1, -1, -1), 6, 6);
    }
    const QSize isz = iconSize();
    const QRect iconRect(sq.x() + (s - isz.width()) / 2, sq.y() + (s - isz.height()) / 2,
                         isz.width(), isz.height());
    icon().paint(&painter, iconRect, Qt::AlignCenter,
                 isEnabled() ? QIcon::Normal : QIcon::Disabled);
}

bool CollapsibleSection::matchesFilter(const QString &query) const
{
    const QString q = query.trimmed().toLower();
    if (q.isEmpty()) return true;
    if (m_title.toLower().contains(q)) return true;
    for (const auto *label : findChildren<QLabel *>()) {
        if (label->text().toLower().contains(q)) return true;
    }
    for (const auto *btn : findChildren<QAbstractButton *>()) {
        if (btn != m_headerBtn && btn->text().toLower().contains(q)) return true;
    }
    return false;
}

void setTabStop(QWidget *widget, bool enabled)
{
    if (!widget) return;
    if (enabled) {
        if (widget->focusPolicy() == Qt::ClickFocus || widget->focusPolicy() == Qt::NoFocus)
            widget->setFocusPolicy(Qt::StrongFocus);
    } else {
        if (widget->focusPolicy() == Qt::TabFocus || widget->focusPolicy() == Qt::StrongFocus
            || widget->focusPolicy() == Qt::WheelFocus) {
            widget->setFocusPolicy(Qt::ClickFocus);
        }
    }
}

void optimizeTabChain(QWidget *root)
{
    if (!root) return;
    for (QWidget *w : root->findChildren<QWidget *>()) {
        if (qobject_cast<QTabBar *>(w) || qobject_cast<QScrollArea *>(w)
            || qobject_cast<QScrollBar *>(w)) {
            w->setFocusPolicy(Qt::NoFocus);
            continue;
        }
        if (qobject_cast<QLabel *>(w)) {
            auto *lbl = static_cast<QLabel *>(w);
            w->setFocusPolicy(lbl->textInteractionFlags().testFlag(Qt::TextSelectableByMouse)
                                  ? Qt::ClickFocus
                                  : Qt::NoFocus);
            continue;
        }
        if (w->property("role").toString() == QLatin1String("statusButton")
            || w->property("role").toString() == QLatin1String("sectionHeader")) {
            setTabStop(w, false);
            continue;
        }
        if (auto *edit = qobject_cast<QLineEdit *>(w)) {
            if (edit->isReadOnly() && !qobject_cast<QComboBox *>(edit->parentWidget()))
                setTabStop(edit, false);
            continue;
        }
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(w)) {
            if (spin->isReadOnly())
                setTabStop(spin, false);
            else if (spin->focusPolicy() == Qt::WheelFocus)
                spin->setFocusPolicy(Qt::StrongFocus);
            continue;
        }
    }
}

FrostedPanel::FrostedPanel(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_StyledBackground, false);
    setAutoFillBackground(false);
}

void FrostedPanel::setBackdropSource(QWidget *source)
{
    m_backdropSource = source;
    update();
}

void FrostedPanel::setGhostMode(bool ghost)
{
    if (m_ghostMode == ghost) return;
    m_ghostMode = ghost;
    update();
}

void FrostedPanel::paintEvent(QPaintEvent *)
{
    if (m_ghostMode) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = isDarkPalette(this);
    const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath clipPath;
    clipPath.addRoundedRect(bounds, 8.0, 8.0);
    painter.setClipPath(clipPath);

    // Low-key instant translucent surface with subtle vertical sheen (zero sampling lag).
    painter.fillRect(rect(), dark ? QColor(30, 30, 34, 212) : QColor(248, 249, 252, 222));
    QLinearGradient sheen(0, 0, 0, qMax(1, height()));
    sheen.setColorAt(0.0, dark ? QColor(255, 255, 255, 16) : QColor(255, 255, 255, 95));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillRect(rect(), sheen);

    painter.setClipping(false);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(dark ? QColor(255, 255, 255, 34) : QColor(0, 0, 0, 28), 1.0));
    painter.drawRoundedRect(bounds, 8.0, 8.0);
}

void polishDialog(QDialog *dialog, int margin, int spacing)
{
    if (!dialog) return;
    if (auto *layout = dialog->layout()) {
        layout->setContentsMargins(margin, margin, margin, margin);
        layout->setSpacing(spacing);
    }
    optimizeTabChain(dialog);
    applyWindowTitleBarTheme(dialog, isDarkPalette(dialog));
}

QWidget *makeDialogFooter(QPushButton *primary,
                          QPushButton *secondary,
                          const QList<QWidget *> &leftWidgets)
{
    auto *container = new QWidget;
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 6, 0, 0);
    row->setSpacing(8);
    for (QWidget *w : leftWidgets) {
        if (w) row->addWidget(w);
    }
    row->addStretch(1);
    if (secondary) {
        secondary->setAutoDefault(false);
        row->addWidget(secondary);
    }
    if (primary) {
        if (primary->property("variant").toString().isEmpty())
            setButtonVariant(primary, QStringLiteral("primary"));
        primary->setDefault(true);
        primary->setAutoDefault(true);
        row->addWidget(primary);
    }
    return container;
}

bool promptText(QWidget *parent,
                const QString &title,
                const QString &label,
                QString *outValue,
                const QString &placeholder,
                bool password)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(380);
    auto *root = new QVBoxLayout(&dialog);
    if (!label.isEmpty())
        root->addWidget(new QLabel(label, &dialog));
    auto *edit = new QLineEdit(&dialog);
    if (outValue) edit->setText(*outValue);
    if (!placeholder.isEmpty()) edit->setPlaceholderText(placeholder);
    if (password) edit->setEchoMode(QLineEdit::Password);
    edit->selectAll();
    root->addWidget(edit);

    auto *okBtn = new QPushButton(QStringLiteral("确定"), &dialog);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dialog);
    root->addWidget(makeDialogFooter(okBtn, cancelBtn));
    QObject::connect(okBtn, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(edit, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
    polishDialog(&dialog);
    edit->setFocus();
    if (dialog.exec() != QDialog::Accepted) return false;
    if (outValue) *outValue = edit->text();
    return true;
}

bool promptMultiLine(QWidget *parent,
                     const QString &title,
                     const QString &label,
                     QString *outValue,
                     const QString &placeholder)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(520, 260);
    auto *root = new QVBoxLayout(&dialog);
    if (!label.isEmpty())
        root->addWidget(new QLabel(label, &dialog));
    auto *edit = new QPlainTextEdit(&dialog);
    if (outValue) edit->setPlainText(*outValue);
    if (!placeholder.isEmpty()) edit->setPlaceholderText(placeholder);
    root->addWidget(edit, 1);

    auto *okBtn = new QPushButton(QStringLiteral("确定"), &dialog);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dialog);
    root->addWidget(makeDialogFooter(okBtn, cancelBtn));
    QObject::connect(okBtn, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    polishDialog(&dialog);
    edit->setFocus();
    if (dialog.exec() != QDialog::Accepted) return false;
    if (outValue) *outValue = edit->toPlainText();
    return true;
}

int promptChoice(QWidget *parent,
                 const QString &title,
                 const QString &label,
                 const QStringList &items,
                 int defaultIndex)
{
    if (items.isEmpty()) return -1;
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(420);
    auto *root = new QVBoxLayout(&dialog);
    if (!label.isEmpty()) {
        auto *lbl = new QLabel(label, &dialog);
        lbl->setWordWrap(true);
        root->addWidget(lbl);
    }
    auto *combo = new QComboBox(&dialog);
    combo->addItems(items);
    if (defaultIndex >= 0 && defaultIndex < items.size())
        combo->setCurrentIndex(defaultIndex);
    root->addWidget(combo);

    auto *okBtn = new QPushButton(QStringLiteral("确定"), &dialog);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dialog);
    root->addWidget(makeDialogFooter(okBtn, cancelBtn));
    QObject::connect(okBtn, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    polishDialog(&dialog);
    combo->setFocus();
    return dialog.exec() == QDialog::Accepted ? combo->currentIndex() : -1;
}

} // namespace UiKit
