#include "mainwindow.h"
#include "xlsxreader.h"
#include "accesscontrolimport.h"
#include "photoimporter.h"
#include "rosterimporter.h"
#include "rosterstaging.h"
#include "proofuploadserver.h"
#include "tableheaderbehavior.h"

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
#include <QInputDialog>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStandardPaths>
#include <QSettings>
#include <QStatusBar>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegion>
#include <QTableWidgetItem>
#include <QStyledItemDelegate>
#include <QHeaderView>
#include <QDateTime>
#include <QSqlQuery>
#include <QRadioButton>
#include <QButtonGroup>
#include <QPrinter>
#include <QPrintDialog>
#include <QPrinterInfo>
#include <QPageSize>
#include <QPageLayout>
#include <QFile>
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

// 保留单元格自身的状态底色（例如待完成橙色、已完成绿色），选中态只叠加
// 半透明强调和细边框。Qt 默认的实心高亮会完全盖住这些业务状态颜色。
class StatusPreservingSelectionDelegate final : public QStyledItemDelegate
{
public:
    explicit StatusPreservingSelectionDelegate(QAbstractItemView *view)
        : QStyledItemDelegate(view), m_view(view) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        QStyleOptionViewItem base(option);
        base.state &= ~QStyle::State_Selected;
        base.state &= ~QStyle::State_HasFocus;
        QStyledItemDelegate::paint(painter, base, index);
        if (!selected) return;

        const bool focused = m_view
            && (m_view->hasFocus() || m_view->viewport()->hasFocus());
        QColor accent = option.palette.color(QPalette::Highlight);
        QColor overlay = accent;
        overlay.setAlpha(focused ? 26 : 10);
        QColor outline = accent;
        outline.setAlpha(focused ? 210 : 95);

        painter->save();
        painter->fillRect(option.rect.adjusted(1, 1, -1, -1), overlay);
        painter->setPen(QPen(outline, focused ? 1.4 : 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(option.rect.adjusted(0, 0, -1, -1));
        painter->restore();
    }

private:
    QPointer<QAbstractItemView> m_view;
};

static void preserveTableStatusOnSelection(QTableWidget *table)
{
    if (table) table->setItemDelegate(new StatusPreservingSelectionDelegate(table));
}

// 可编辑下拉框中的多值标签。QLineEdit 本身只保存正在输入的检索文字，
// 已确认的筛选值独立保存为 tags，因此光标自然位于最后一个标签之后。
class BadgeTagLineEdit : public QLineEdit
{
public:
    explicit BadgeTagLineEdit(QWidget *parent = nullptr) : QLineEdit(parent)
    {
        setMouseTracking(true);
        updateTagGeometry();
    }
    const QStringList &tags() const { return m_tags; }
    void addTag(const QString &value)
    {
        const QString tag = value.trimmed();
        if (tag.isEmpty()) return;
        if (m_tags.isEmpty()) {
            m_savedPlaceholder = placeholderText();
            setPlaceholderText(QString());
        }
        const bool inserted = !m_tags.contains(tag);
        if (inserted) m_tags.append(tag);
        clear();
        updateTagGeometry();
        if (inserted && m_changed) m_changed();
        // QComboBox/QCompleter 可能在 activated 回调返回后再次回填候选文字。
        // 延迟到本轮事件结束统一归一化，保证输入区只留下 tag。
        QTimer::singleShot(0, this, [this] {
            QWidget *ancestor = parentWidget();
            while (ancestor && !qobject_cast<QComboBox *>(ancestor)) ancestor = ancestor->parentWidget();
            auto *combo = qobject_cast<QComboBox *>(ancestor);
            if (combo) combo->blockSignals(true);
            clear();
            if (combo) {
                combo->setCurrentIndex(-1);
                combo->clearEditText();
                combo->blockSignals(false);
            }
        });
    }
    void clearTags(bool notify = true)
    {
        if (m_tags.isEmpty()) return;
        m_tags.clear();
        setPlaceholderText(m_savedPlaceholder);
        updateTagGeometry();
        if (notify && m_changed) m_changed();
    }
    void setTagsChangedCallback(std::function<void()> callback) { m_changed = std::move(callback); }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QLineEdit::paintEvent(event);
        if (m_tags.isEmpty()) return;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        for (int i = 0; i < m_tags.size(); ++i) {
            const QRect chip = tagRect(i);
            painter.setPen(QPen(palette().color(QPalette::Highlight).lighter(125), 1));
            painter.setBrush(palette().brush(QPalette::Highlight));
            painter.drawRoundedRect(chip, 4, 4);
            painter.setPen(palette().color(QPalette::HighlightedText));
            painter.drawText(chip.adjusted(9, 0, -20, 0), Qt::AlignVCenter | Qt::AlignLeft, m_tags[i]);
            painter.drawText(chip.adjusted(chip.width() - 21, 0, -5, 0), Qt::AlignCenter, QStringLiteral("×"));
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            for (int i = 0; i < m_tags.size(); ++i) {
                const QRect chip = tagRect(i);
                if (chip.contains(event->pos())) {
                    m_tags.removeAt(i);
                    if (m_tags.isEmpty()) setPlaceholderText(m_savedPlaceholder);
                    updateTagGeometry();
                    if (m_changed) m_changed();
                    event->accept();
                    return;
                }
            }
        }
        QLineEdit::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        QLineEdit::mouseMoveEvent(event);
        for (int i = 0; i < m_tags.size(); ++i) {
            if (tagRect(i).contains(event->pos())) {
                setCursor(Qt::PointingHandCursor);
                return;
            }
        }
        setCursor(Qt::IBeamCursor);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (text().isEmpty() && !m_tags.isEmpty()
            && (event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete)) {
            m_tags.removeLast();
            if (m_tags.isEmpty()) setPlaceholderText(m_savedPlaceholder);
            updateTagGeometry();
            if (m_changed) m_changed();
            event->accept();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        QString pending = text().trimmed();
        const bool popupVisible = completer() && completer()->popup() && completer()->popup()->isVisible();
        const bool tabbing = event->reason() == Qt::TabFocusReason
                             || event->reason() == Qt::BacktabFocusReason;
        // Tab 的实际派发顺序会因平台样式而不同；失焦是最终可靠边界。
        // 即使补全弹窗抢先截获了按键，也从当前高亮项取值并强制转成 tag。
        if (tabbing && completer() && completer()->popup()) {
            const QModelIndex current = completer()->popup()->currentIndex();
            if (current.isValid()) pending = current.data(Qt::DisplayRole).toString().trimmed();
            completer()->popup()->hide();
        }
        if (!pending.isEmpty() && (tabbing || !popupVisible)) addTag(pending);
        QLineEdit::focusOutEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override { QLineEdit::resizeEvent(event); updateTagGeometry(); }

private:
    QRect tagRect(int index) const
    {
        int x = 6;
        for (int i = 0; i < index; ++i)
            x += fontMetrics().horizontalAdvance(m_tags[i]) + 34;
        const int wanted = fontMetrics().horizontalAdvance(m_tags.value(index)) + 30;
        const int widthLeft = qMax(30, width() - x - 6);
        return QRect(x, 2, qMin(wanted, widthLeft), qMax(20, height() - 6));
    }
    void updateTagGeometry()
    {
        int occupied = 5;
        for (const QString &tag : m_tags)
            occupied += fontMetrics().horizontalAdvance(tag) + 34;
        setTextMargins(qMin(occupied, qMax(5, width() - 36)), 0, 0, 0);
        update();
    }
    QStringList m_tags;
    QString m_savedPlaceholder;
    std::function<void()> m_changed;
};

static BadgeTagLineEdit *comboTagEdit(QComboBox *combo)
{
    return dynamic_cast<BadgeTagLineEdit *>(combo ? combo->lineEdit() : nullptr);
}

static QStringList comboTags(QComboBox *combo)
{
    if (auto *edit = comboTagEdit(combo)) return edit->tags();
    return {};
}

// 设置页的标准折叠分组：使用三角箭头而不是勾选框，
// 折叠只影响内容可见性，不会意外禁用密码、金额等编辑控件。
class CollapsibleGroupBox : public QGroupBox
{
public:
    explicit CollapsibleGroupBox(const QString &title, QWidget *parent = nullptr)
        : QGroupBox(title, parent)
    {
        m_toggle = new QToolButton(this);
        m_toggle->setAutoRaise(true);
        m_toggle->setCheckable(true);
        m_toggle->setChecked(true);
        m_toggle->setArrowType(Qt::DownArrow);
        m_toggle->setCursor(Qt::PointingHandCursor);
        m_toggle->setToolTip(QStringLiteral("收起"));
        m_animation = new QPropertyAnimation(this, "maximumHeight", this);
        m_animation->setDuration(240);
        m_animation->setEasingCurve(QEasingCurve::InOutCubic);
        connect(m_animation, &QPropertyAnimation::finished, this, [this] {
            const bool expanded = m_toggle->isChecked();
            setContentVisible(expanded);
            if (expanded) setMaximumHeight(QWIDGETSIZE_MAX);
            updateGeometry();
        });
        connect(m_toggle, &QToolButton::toggled, this, [this](bool expanded) {
            setExpanded(expanded);
        });
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QGroupBox::resizeEvent(event);
        const int side = 22;
        m_toggle->setGeometry(qMax(4, width() - side - 8), 1, side, side);
        m_toggle->raise();
    }

private:
    void setExpanded(bool expanded)
    {
        m_toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        m_toggle->setToolTip(expanded ? QStringLiteral("收起") : QStringLiteral("展开"));
        m_animation->stop();
        const int startHeight = qMax(28, height());
        int targetHeight = 28;
        if (expanded) {
            setContentVisible(true);
            setMaximumHeight(QWIDGETSIZE_MAX);
            targetHeight = qMax(48, sizeHint().height());
        }
        setMaximumHeight(startHeight);
        m_animation->setStartValue(startHeight);
        m_animation->setEndValue(targetHeight);
        m_animation->start();
    }

    void setContentVisible(bool visible)
    {
        const auto children = findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
        for (QWidget *child : children) {
            if (child != m_toggle) child->setVisible(visible);
        }
    }

    QToolButton *m_toggle = nullptr;
    QPropertyAnimation *m_animation = nullptr;
};

static bool matchesAnyTag(const QString &value, const QStringList &tags)
{
    if (tags.isEmpty()) return true;
    for (const QString &tag : tags)
        if (value.contains(tag, Qt::CaseInsensitive)) return true;
    return false;
}

static bool studentMatchesKeyword(const Student &student, const QString &keyword)
{
    const QStringList terms = keyword.split(
        QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (terms.isEmpty()) return true;
    QStringList fields = {student.name, student.className, student.department,
                          student.cohort, student.gender, student.boarding,
                          student.photoPath};
    for (auto it = student.extras.constBegin(); it != student.extras.constEnd(); ++it)
        fields << it.key() << it.value();
    for (const QString &term : terms) {
        bool matched = false;
        for (const QString &field : fields) {
            if (field.contains(term, Qt::CaseInsensitive)) {
                matched = true;
                break;
            }
        }
        if (!matched) return false;
    }
    return true;
}

class CenteredZoomSlider : public QSlider
{
public:
    explicit CenteredZoomSlider(QWidget *parent = nullptr) : QSlider(Qt::Horizontal, parent)
    {
        setRange(-100, 100);
        setValue(0);
        setSingleStep(5);
        setPageStep(20);
        setCursor(Qt::PointingHandCursor);
        m_valueAnimation = new QPropertyAnimation(this, "value", this);
        m_valueAnimation->setDuration(220);
        m_valueAnimation->setEasingCurve(QEasingCurve::OutCubic);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        constexpr int radius = 6;
        const int usable = qMax(1, width() - radius * 2);
        const int centerX = radius + QStyle::sliderPositionFromValue(minimum(), maximum(), 0, usable);
        const int handleX = radius + QStyle::sliderPositionFromValue(minimum(), maximum(), value(), usable);
        const qreal centerY = height() / 2.0;

        painter.setPen(Qt::NoPen);
        QColor idleTrack;
        if (palette().color(QPalette::Window).lightnessF() > 0.6) {
            // 亮色模式不使用 Fusion 默认的深色 Mid，改为更轻的半透明白轨道。
            idleTrack = QColor(255, 255, 255, 82);
        } else {
            idleTrack = palette().color(QPalette::Mid);
        }
        painter.setBrush(idleTrack);
        painter.drawRoundedRect(QRectF(radius, centerY - 2, usable, 4), 2, 2);
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.drawRoundedRect(QRectF(qMin(centerX, handleX), centerY - 2,
                                       qMax(2, qAbs(handleX - centerX)), 4), 2, 2);
        // 滑块与进度均直接取应用 Highlight 色，亮/暗主题切换时自动同步。
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.setPen(QPen(palette().color(QPalette::HighlightedText), 1));
        painter.drawEllipse(QPointF(handleX, centerY), radius, radius);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_valueAnimation->stop();
            if (qAbs(event->position().x() - handleCenterX()) <= 10) {
                // 按住圆形滑块时进入实时拖动，不在按下瞬间产生跳变。
                setSliderDown(true);
            } else {
                // 点击轨道时，滑块和预览通过 valueChanged 一起缓动到目标比例。
                m_valueAnimation->setStartValue(value());
                m_valueAnimation->setEndValue(valueFromPosition(event->position().x()));
                m_valueAnimation->start();
            }
            event->accept();
            return;
        }
        QSlider::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (isSliderDown()) { setFromPosition(event->position().x()); event->accept(); return; }
        QSlider::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            if (isSliderDown()) {
                setFromPosition(event->position().x());
                setSliderDown(false);
            }
            // 轨道点击的松开事件不交还给 QSlider，避免覆盖仍在运行的缓动值。
            event->accept();
            return;
        }
        QSlider::mouseReleaseEvent(event);
    }

private:
    int handleCenterX() const
    {
        constexpr int radius = 6;
        const int usable = qMax(1, width() - radius * 2);
        return radius + QStyle::sliderPositionFromValue(minimum(), maximum(), value(), usable);
    }

    int valueFromPosition(qreal x) const
    {
        constexpr int radius = 6;
        const int usable = qMax(1, width() - radius * 2);
        return QStyle::sliderValueFromPosition(minimum(), maximum(),
                                                qBound(0, qRound(x) - radius, usable), usable);
    }

    void setFromPosition(qreal x)
    {
        setValue(valueFromPosition(x));
    }

    QPropertyAnimation *m_valueAnimation = nullptr;
};

// 固定在预览视口底部的缩放条；滚动图片时工具条不随内容移动。
class BadgeZoomOverlay : public QFrame
{
public:
    explicit BadgeZoomOverlay(QWidget *viewport) : QFrame(viewport)
    {
        setObjectName(QStringLiteral("badgeZoomOverlay"));
        setAttribute(Qt::WA_StyledBackground, true);
        setFixedSize(310, 38);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(10, 4, 10, 4);
        layout->setSpacing(7);
        layout->addWidget(new QLabel(QStringLiteral("−")));
        m_slider = new CenteredZoomSlider;
        m_slider->setToolTip(QStringLiteral("拖动调整预览缩放比例"));
        layout->addWidget(m_slider, 1);
        layout->addWidget(new QLabel(QStringLiteral("+")));
        m_value = new QLabel(QStringLiteral("100%"));
        m_value->setMinimumWidth(42);
        m_value->setAlignment(Qt::AlignCenter);
        layout->addWidget(m_value);
        connect(m_slider, &QSlider::valueChanged, this, [this](int value) {
            const int zoom = value < 0 ? 100 + value * 3 / 4 : 100 + value * 3 / 2;
            m_value->setText(QStringLiteral("%1%").arg(zoom));
            if (m_changed) m_changed(zoom);
        });
        m_opacity = new QGraphicsOpacityEffect(this);
        setGraphicsEffect(m_opacity);
        m_opacityAnimation = new QPropertyAnimation(m_opacity, "opacity", this);
        m_opacityAnimation->setDuration(240);
        m_opacityAnimation->setEasingCurve(QEasingCurve::InOutCubic);
        m_positionAnimation = new QPropertyAnimation(this, "pos", this);
        m_positionAnimation->setDuration(280);
        m_positionAnimation->setEasingCurve(QEasingCurve::InOutCubic);
        m_opacity->setOpacity(0.14);
        if (viewport) viewport->installEventFilter(this);
        QTimer::singleShot(0, this, [this] {
            updatePositions(false, false);
            setExpanded(parentWidget() && parentWidget()->underMouse(), false);
        });
    }

    void setZoomChangedCallback(std::function<void(int)> callback) { m_changed = std::move(callback); }
    void bringToFront() { updatePositions(); raise(); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == parentWidget()) {
            if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
                updatePositions(true);
            } else if (event->type() == QEvent::Enter) {
                setExpanded(true, true);
            } else if (event->type() == QEvent::Leave) {
                setExpanded(false, true);
            }
        }
        return QFrame::eventFilter(watched, event);
    }

private:
    void updatePositions(bool force = false, bool moveToState = true)
    {
        if (!parentWidget()) return;
        const int x = qMax(8, (parentWidget()->width() - width()) / 2);
        m_expandedPos = QPoint(x, qMax(8, parentWidget()->height() - height() - 12));
        // 收起后保留 5px 的轻微提示边缘，重新进入预览区即完整浮出。
        m_collapsedPos = QPoint(x, qMax(8, parentWidget()->height() - 5));
        if (moveToState && (force || m_positionAnimation->state() != QAbstractAnimation::Running))
            move(m_expanded ? m_expandedPos : m_collapsedPos);
        raise();
    }

    void setExpanded(bool expanded, bool animated)
    {
        // 这里只重新计算关键帧，绝不能提前 move 到终点，否则动画会退化成瞬移。
        updatePositions(false, false);
        const QPoint startPos = pos();
        const qreal startOpacity = m_opacity->opacity();
        m_expanded = expanded;
        m_positionAnimation->stop();
        m_opacityAnimation->stop();
        const QPoint targetPos = expanded ? m_expandedPos : m_collapsedPos;
        const qreal targetOpacity = expanded ? 1.0 : 0.14;
        if (!animated) {
            move(targetPos);
            m_opacity->setOpacity(targetOpacity);
            return;
        }
        m_positionAnimation->setStartValue(startPos);
        m_positionAnimation->setEndValue(targetPos);
        m_opacityAnimation->setStartValue(startOpacity);
        m_opacityAnimation->setEndValue(targetOpacity);
        m_positionAnimation->start();
        m_opacityAnimation->start();
    }

    CenteredZoomSlider *m_slider = nullptr;
    QLabel *m_value = nullptr;
    QGraphicsOpacityEffect *m_opacity = nullptr;
    QPropertyAnimation *m_opacityAnimation = nullptr;
    QPropertyAnimation *m_positionAnimation = nullptr;
    QPoint m_expandedPos;
    QPoint m_collapsedPos;
    bool m_expanded = false;
    std::function<void(int)> m_changed;
};

// 胸卡预览背景自由变换框。内部始终使用胸卡画布坐标。
class BadgeTransformPreview : public QLabel
{
public:
    explicit BadgeTransformPreview(QWidget *parent = nullptr) : QLabel(parent)
    {
        setMouseTracking(true);
        setFocusPolicy(Qt::ClickFocus);
    }
    void setCanvasTransform(const QRect &rect, const QSize &canvas) { m_canvas = canvas; m_rect = rect; update(); }
    void setTransformCallback(std::function<void(const QRect &)> callback) { m_callback = std::move(callback); }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QLabel::paintEvent(event);
        if (!m_transformSelected || pixmap().isNull() || !m_canvas.isValid()) return;
        const QRectF box = displayRect(m_rect);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(10, 15, 25, 180), 3));
        painter.drawRect(box);
        painter.setPen(QPen(QColor(90, 174, 255), 1, Qt::DashLine));
        painter.drawRect(box);
        painter.setPen(QPen(QColor(25, 32, 45), 1));
        painter.setBrush(QColor(235, 246, 255));
        for (const QPointF &point : handlePoints(box))
            painter.drawRect(QRectF(point.x() - 4, point.y() - 4, 8, 8));
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || pixmap().isNull()) {
            QLabel::mousePressEvent(event); return;
        }
        const QRectF box = displayRect(m_rect);
        if (!box.contains(event->position())) {
            m_transformSelected = false;
            m_activeHandle = None;
            unsetCursor();
            clearFocus();
            update();
            event->accept();
            return;
        }
        if (!m_transformSelected) {
            m_transformSelected = true;
            setFocus(Qt::MouseFocusReason);
            update();
            event->accept();
            return;
        }
        m_activeHandle = hitTest(event->position());
        if (m_activeHandle == None) return;
        m_dragStart = event->position(); m_dragOrigin = m_rect; event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_activeHandle == None) {
            if (!m_transformSelected) {
                setCursor(displayRect(m_rect).contains(event->position()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
            } else {
                applyCursor(hitTest(event->position()));
            }
            return;
        }
        const QRectF image = imageRect();
        const qreal sx = qreal(m_canvas.width()) / qMax(1.0, image.width());
        const qreal sy = qreal(m_canvas.height()) / qMax(1.0, image.height());
        const QPoint delta(qRound((event->position().x() - m_dragStart.x()) * sx),
                           qRound((event->position().y() - m_dragStart.y()) * sy));
        QRect next = m_dragOrigin;
        if (m_activeHandle == Move) {
            next.moveTo(m_dragOrigin.topLeft() + delta);
            next.moveLeft(qBound(0, next.left(), m_canvas.width() - next.width()));
            next.moveTop(qBound(0, next.top(), m_canvas.height() - next.height()));
        } else {
            if (m_activeHandle == Left || m_activeHandle == TopLeft || m_activeHandle == BottomLeft)
                next.setLeft(qBound(0, m_dragOrigin.left() + delta.x(), m_dragOrigin.right() - 39));
            if (m_activeHandle == Right || m_activeHandle == TopRight || m_activeHandle == BottomRight)
                next.setRight(qBound(m_dragOrigin.left() + 39, m_dragOrigin.right() + delta.x(), m_canvas.width() - 1));
            if (m_activeHandle == Top || m_activeHandle == TopLeft || m_activeHandle == TopRight)
                next.setTop(qBound(0, m_dragOrigin.top() + delta.y(), m_dragOrigin.bottom() - 39));
            if (m_activeHandle == Bottom || m_activeHandle == BottomLeft || m_activeHandle == BottomRight)
                next.setBottom(qBound(m_dragOrigin.top() + 39, m_dragOrigin.bottom() + delta.y(), m_canvas.height() - 1));
        }
        if (next == m_rect) return;
        m_rect = next; update(); if (m_callback) m_callback(m_rect);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && m_activeHandle != None) {
            m_activeHandle = None; applyCursor(hitTest(event->position())); event->accept(); return;
        }
        QLabel::mouseReleaseEvent(event);
    }
    void leaveEvent(QEvent *event) override { if (m_activeHandle == None) unsetCursor(); QLabel::leaveEvent(event); }
    void focusOutEvent(QFocusEvent *event) override
    {
        m_transformSelected = false;
        m_activeHandle = None;
        unsetCursor();
        update();
        QLabel::focusOutEvent(event);
    }

private:
    enum Handle { None, Move, Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };
    QRectF imageRect() const
    {
        if (pixmap().isNull()) return {};
        const QSizeF size = pixmap().deviceIndependentSize();
        qreal x = 0, y = 0;
        if (alignment() & Qt::AlignHCenter) x = (width() - size.width()) / 2.0;
        else if (alignment() & Qt::AlignRight) x = width() - size.width();
        if (alignment() & Qt::AlignVCenter) y = (height() - size.height()) / 2.0;
        else if (alignment() & Qt::AlignBottom) y = height() - size.height();
        return QRectF(x, y, size.width(), size.height());
    }
    QRectF displayRect(const QRect &rect) const
    {
        const QRectF image = imageRect();
        const qreal sx = image.width() / qMax(1, m_canvas.width());
        const qreal sy = image.height() / qMax(1, m_canvas.height());
        const QPointF topLeft(qBound(image.left() + 3, image.left() + rect.left() * sx, image.right() - 3),
                              qBound(image.top() + 3, image.top() + rect.top() * sy, image.bottom() - 3));
        const QPointF bottomRight(qBound(image.left() + 3, image.left() + (rect.right() + 1) * sx, image.right() - 3),
                                  qBound(image.top() + 3, image.top() + (rect.bottom() + 1) * sy, image.bottom() - 3));
        return QRectF(topLeft, bottomRight);
    }
    QList<QPointF> handlePoints(const QRectF &box) const
    {
        return {box.topLeft(), QPointF(box.center().x(), box.top()), box.topRight(),
                QPointF(box.left(), box.center().y()), QPointF(box.right(), box.center().y()),
                box.bottomLeft(), QPointF(box.center().x(), box.bottom()), box.bottomRight()};
    }
    Handle hitTest(const QPointF &point) const
    {
        if (!m_canvas.isValid() || pixmap().isNull()) return None;
        const QRectF box = displayRect(m_rect);
        const qreal handleRadius = 28.0; // 只扩大命中热区，控制点视觉尺寸保持不变
        const qreal edgeRadius = 22.0;
        const QList<QPointF> points = handlePoints(box);
        const Handle handles[] = {TopLeft, Top, TopRight, Left, Right, BottomLeft, Bottom, BottomRight};
        for (int i = 0; i < points.size(); ++i)
            if (QLineF(point, points[i]).length() <= handleRadius) return handles[i];
        if (QRectF(box.left() - edgeRadius, box.top(), edgeRadius * 2, box.height()).contains(point)) return Left;
        if (QRectF(box.right() - edgeRadius, box.top(), edgeRadius * 2, box.height()).contains(point)) return Right;
        if (QRectF(box.left(), box.top() - edgeRadius, box.width(), edgeRadius * 2).contains(point)) return Top;
        if (QRectF(box.left(), box.bottom() - edgeRadius, box.width(), edgeRadius * 2).contains(point)) return Bottom;
        return box.contains(point) ? Move : None;
    }
    void applyCursor(Handle handle)
    {
        switch (handle) {
        case Move: setCursor(Qt::SizeAllCursor); break;
        case Left: case Right: setCursor(Qt::SizeHorCursor); break;
        case Top: case Bottom: setCursor(Qt::SizeVerCursor); break;
        case TopLeft: case BottomRight: setCursor(Qt::SizeFDiagCursor); break;
        case TopRight: case BottomLeft: setCursor(Qt::SizeBDiagCursor); break;
        default: unsetCursor(); break;
        }
    }
    QSize m_canvas; QRect m_rect; Handle m_activeHandle = None;
    bool m_transformSelected = false;
    QPointF m_dragStart; QRect m_dragOrigin;
    std::function<void(const QRect &)> m_callback;
};

// ===================== A4 打印预览模拟 (二级界面) =====================
namespace {

// A4 纸尺寸 (mm)
constexpr qreal A4_W_MM = 210.0;
constexpr qreal A4_H_MM = 297.0;
// 胸卡固定尺寸 (mm)
constexpr qreal CARD_W_MM = 70.1;
constexpr qreal CARD_H_MM = 105.1;

// 预览缩放: 2 像素/mm, A4 预览 = 420x594 px
constexpr qreal PREVIEW_SCALE = 2.0;

// ---- A4 纸预览区 (可拖拽胸卡) ----
class PrintPreviewWidget : public QWidget {
public:
    explicit PrintPreviewWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(int(A4_W_MM * PREVIEW_SCALE), int(A4_H_MM * PREVIEW_SCALE));
        setMouseTracking(true);
        // 默认中置靠上
        m_xMm = (A4_W_MM - CARD_W_MM) / 2.0;
        m_yMm = 5.0;
    }

    void setCardImage(const QImage &img) { m_cardImage = img; update(); }

    void setOffsetMm(qreal xMm, qreal yMm)
    {
        m_xMm = qBound(0.0, xMm, A4_W_MM - CARD_W_MM);
        m_yMm = qBound(0.0, yMm, A4_H_MM - CARD_H_MM);
        update();
    }

    qreal offsetXMm() const { return m_xMm; }
    qreal offsetYMm() const { return m_yMm; }

    void setOffsetCallback(std::function<void(qreal, qreal)> cb) { m_cb = std::move(cb); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // A4 纸: 白色背景 + 灰边框
        QRectF paper(0.5, 0.5, A4_W_MM * PREVIEW_SCALE - 1, A4_H_MM * PREVIEW_SCALE - 1);
        p.fillRect(paper, Qt::white);
        QPen pen(QColor(180, 180, 180));
        pen.setWidth(1);
        p.setPen(pen);
        p.drawRect(paper);

        // 画胸卡
        if (!m_cardImage.isNull()) {
            QRectF cardRect(m_xMm * PREVIEW_SCALE, m_yMm * PREVIEW_SCALE,
                            CARD_W_MM * PREVIEW_SCALE, CARD_H_MM * PREVIEW_SCALE);
            p.drawImage(cardRect, m_cardImage);
            // 胸卡边框
            p.setPen(QPen(QColor(0, 120, 215), 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(cardRect);
        }

        // 标尺刻度 (mm)
        p.setPen(QPen(QColor(200, 200, 200), 1));
        p.setFont(QFont(QStringLiteral("Arial"), 6));
        for (int mm = 0; mm <= int(A4_W_MM); mm += 50) {
            qreal x = mm * PREVIEW_SCALE;
            p.drawLine(QPointF(x, 0), QPointF(x, 8));
            p.drawText(QRectF(x - 15, 8, 30, 12), Qt::AlignCenter, QString::number(mm));
        }
        for (int mm = 0; mm <= int(A4_H_MM); mm += 50) {
            qreal y = mm * PREVIEW_SCALE;
            p.drawLine(QPointF(0, y), QPointF(8, y));
            p.drawText(QRectF(8, y - 6, 30, 12), Qt::AlignLeft, QString::number(mm));
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        QRectF cardRect(m_xMm * PREVIEW_SCALE, m_yMm * PREVIEW_SCALE,
                        CARD_W_MM * PREVIEW_SCALE, CARD_H_MM * PREVIEW_SCALE);
        if (cardRect.contains(e->pos())) {
            m_dragging = true;
            m_dragStart = e->pos();
            m_dragOrigX = m_xMm;
            m_dragOrigY = m_yMm;
            setCursor(Qt::SizeAllCursor);
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!m_dragging) return;
        qreal dxMm = (e->pos().x() - m_dragStart.x()) / PREVIEW_SCALE;
        qreal dyMm = (e->pos().y() - m_dragStart.y()) / PREVIEW_SCALE;
        setOffsetMm(m_dragOrigX + dxMm, m_dragOrigY + dyMm);
        if (m_cb) m_cb(m_xMm, m_yMm);
    }

    void mouseReleaseEvent(QMouseEvent *) override
    {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
    }

private:
    QImage m_cardImage;
    qreal m_xMm = 0, m_yMm = 0;
    QPointF m_dragStart;
    qreal m_dragOrigX = 0, m_dragOrigY = 0;
    bool m_dragging = false;
    std::function<void(qreal, qreal)> m_cb;
};

// ---- 打印预览对话框 (二级界面) ----
class PrintPreviewDialog : public QDialog {
public:
    PrintPreviewDialog(const QVector<QImage> &images, const QStringList &names,
                       QWidget *parent = nullptr)
        : QDialog(parent), m_images(images), m_names(names)
    {
        setWindowTitle(QStringLiteral("打印预览 - A4 纸模拟"));
        setMinimumSize(720, 660);

        auto *root = new QHBoxLayout(this);

        // 左侧: A4 预览区 (可滚动)
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        m_preview = new PrintPreviewWidget;
        scroll->setWidget(m_preview);
        scroll->setMinimumWidth(440);
        root->addWidget(scroll, 1);

        // 右侧: 控制面板
        auto *panel = new QVBoxLayout;
        panel->setSpacing(8);

        // 学生导航
        auto *navBox = new QGroupBox(QStringLiteral("学生导航"));
        auto *navLay = new QHBoxLayout(navBox);
        auto *prevBtn = new QPushButton(QStringLiteral("<< 上一个"));
        m_nameLabel = new QLabel;
        m_nameLabel->setAlignment(Qt::AlignCenter);
        m_nameLabel->setStyleSheet(QStringLiteral("font-weight:bold;font-size:14px;"));
        auto *nextBtn = new QPushButton(QStringLiteral("下一个 >>"));
        navLay->addWidget(prevBtn);
        navLay->addWidget(m_nameLabel, 1);
        navLay->addWidget(nextBtn);
        panel->addWidget(navBox);

        // 打印位置
        auto *posBox = new QGroupBox(QStringLiteral("打印位置 (mm)"));
        auto *posLay = new QFormLayout(posBox);
        m_xSpin = new QDoubleSpinBox;
        m_xSpin->setRange(0.0, A4_W_MM - CARD_W_MM);
        m_xSpin->setDecimals(1);
        m_xSpin->setSuffix(QStringLiteral(" mm"));
        m_ySpin = new QDoubleSpinBox;
        m_ySpin->setRange(0.0, A4_H_MM - CARD_H_MM);
        m_ySpin->setDecimals(1);
        m_ySpin->setSuffix(QStringLiteral(" mm"));
        posLay->addRow(QStringLiteral("X 偏移:"), m_xSpin);
        posLay->addRow(QStringLiteral("Y 偏移:"), m_ySpin);

        auto *resetBtn = new QPushButton(QStringLiteral("重置为中置靠上"));
        posLay->addRow(resetBtn);
        panel->addWidget(posBox);

        // 打印设置
        auto *printerBox = new QGroupBox(QStringLiteral("打印设置"));
        auto *printerLay = new QFormLayout(printerBox);
        m_printerCombo = new QComboBox;
        QStringList printers = QPrinterInfo::availablePrinterNames();
        if (printers.isEmpty())
            m_printerCombo->addItem(QStringLiteral("(未检测到打印机)"));
        else
            m_printerCombo->addItems(printers);
        m_copiesSpin = new QSpinBox;
        m_copiesSpin->setRange(1, 999);
        m_copiesSpin->setValue(1);
        printerLay->addRow(QStringLiteral("打印机:"), m_printerCombo);
        printerLay->addRow(QStringLiteral("份数:"), m_copiesSpin);
        panel->addWidget(printerBox);

        // 读取上次使用的打印机
        {
            QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            QFile f(QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json")));
            if (f.open(QIODevice::ReadOnly)) {
                QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
                QString last = obj.value(QStringLiteral("last_printer")).toString();
                if (!last.isEmpty()) {
                    int idx = m_printerCombo->findText(last);
                    if (idx >= 0) m_printerCombo->setCurrentIndex(idx);
                }
            }
        }

        // 提示
        auto *tip = new QLabel(QStringLiteral(
            "提示:\n"
            "- 鼠标拖拽预览中的胸卡可调整位置\n"
            "- 胸卡固定尺寸 7.01 x 10.51 cm\n"
            "- A4 纸 21.0 x 29.7 cm\n"
            "- 每张胸卡打印在一页 A4 上\n"
            "- X/Y 偏移 = 胸卡左上角在纸上的坐标"));
        tip->setWordWrap(true);
        tip->setStyleSheet(QStringLiteral("color:#666;font-size:11px;"));
        panel->addWidget(tip);

        panel->addStretch();

        // 底部按钮
        auto *btnRow = new QHBoxLayout;
        auto *printBtn = new QPushButton(QStringLiteral("  打  印  "));
        printBtn->setStyleSheet(QStringLiteral("font-size:14px;font-weight:bold;padding:6px 24px;"));
        auto *closeBtn = new QPushButton(QStringLiteral("关闭"));
        btnRow->addStretch();
        btnRow->addWidget(printBtn);
        btnRow->addWidget(closeBtn);
        panel->addLayout(btnRow);

        root->addLayout(panel);

        // --- 连接 ---
        connect(prevBtn, &QPushButton::clicked, this, [this]{ showCard(m_curIdx - 1); });
        connect(nextBtn, &QPushButton::clicked, this, [this]{ showCard(m_curIdx + 1); });
        connect(m_xSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double v){ m_preview->setOffsetMm(v, m_ySpin->value()); });
        connect(m_ySpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double v){ m_preview->setOffsetMm(m_xSpin->value(), v); });
        connect(resetBtn, &QPushButton::clicked, this, [this]{
            qreal cx = (A4_W_MM - CARD_W_MM) / 2.0;
            m_xSpin->setValue(cx);
            m_ySpin->setValue(5.0);
            m_preview->setOffsetMm(cx, 5.0);
        });
        connect(printBtn, &QPushButton::clicked, this, [this]{
            // 保存打印机选择 + 打印位置偏移量
            QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            QString path = QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json"));
            QJsonObject obj;
            QFile fIn(path);
            if (fIn.open(QIODevice::ReadOnly))
                obj = QJsonDocument::fromJson(fIn.readAll()).object();
            obj[QStringLiteral("last_printer")] = m_printerCombo->currentText();
            obj[QStringLiteral("last_print_x")] = m_xSpin->value();
            obj[QStringLiteral("last_print_y")] = m_ySpin->value();
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile fOut(path);
            if (fOut.open(QIODevice::WriteOnly))
                fOut.write(QJsonDocument(obj).toJson());
            accept();
        });
        connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);

        // 拖拽 → 回写 SpinBox
        m_preview->setOffsetCallback([this](qreal xMm, qreal yMm){
            m_xSpin->blockSignals(true);
            m_ySpin->blockSignals(true);
            m_xSpin->setValue(xMm);
            m_ySpin->setValue(yMm);
            m_xSpin->blockSignals(false);
            m_ySpin->blockSignals(false);
        });

        // 初始化: 读取上次保存的打印位置, 没有则用默认中置靠上
        qreal defaultX = (A4_W_MM - CARD_W_MM) / 2.0;
        qreal defaultY = 5.0;
        {
            QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            QFile f(QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json")));
            if (f.open(QIODevice::ReadOnly)) {
                QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
                if (obj.contains(QStringLiteral("last_print_x")))
                    defaultX = obj.value(QStringLiteral("last_print_x")).toDouble();
                if (obj.contains(QStringLiteral("last_print_y")))
                    defaultY = obj.value(QStringLiteral("last_print_y")).toDouble();
            }
        }
        m_xSpin->setValue(defaultX);
        m_ySpin->setValue(defaultY);
        m_preview->setOffsetMm(defaultX, defaultY);
        showCard(0);
    }

private:
    PrintPreviewWidget *m_preview;
    QDoubleSpinBox *m_xSpin;
    QDoubleSpinBox *m_ySpin;
    QComboBox *m_printerCombo;
    QSpinBox *m_copiesSpin;
    QLabel *m_nameLabel;
    QVector<QImage> m_images;
    QStringList m_names;
    int m_curIdx = 0;

    void showCard(int idx)
    {
        if (m_images.isEmpty()) return;
        m_curIdx = qBound(0, idx, m_images.size() - 1);
        m_preview->setCardImage(m_images[m_curIdx]);
        QString name = (m_curIdx < m_names.size()) ? m_names[m_curIdx] : QString();
        m_nameLabel->setText(QStringLiteral("[%1/%2] %3")
            .arg(m_curIdx + 1).arg(m_images.size()).arg(name));
    }

public:
    qreal offsetXMm() const { return m_preview->offsetXMm(); }
    qreal offsetYMm() const { return m_preview->offsetYMm(); }
    int cardCount() const { return m_images.size(); }
    QString printerName() const { return m_printerCombo->currentText(); }
    int copies() const { return m_copiesSpin->value(); }
};

// 本机局域网 IPv4 地址汇总 (联网后自动获取)
static QStringList localIpv4Addresses()
{
    QStringList ips;
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const auto &ifc : ifaces) {
        if (!ifc.flags().testFlag(QNetworkInterface::IsUp) ||
            !ifc.flags().testFlag(QNetworkInterface::IsRunning) ||
            ifc.flags().testFlag(QNetworkInterface::IsLoopBack))
            continue;
        for (const auto &e : ifc.addressEntries()) {
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                ips << e.ip().toString();
        }
    }
    return ips;
}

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

// ---- 启动角色选择对话框: 管理端 / 登记端 ----
class RoleDialog : public QDialog {
public:
    RoleDialog(int &role, int masterPort, QString &slaveHost, int slavePort,
               bool masterAvailable, bool slaveAvailable,
               QWidget *parent = nullptr)
        : QDialog(parent), m_role(role), m_slaveHost(slaveHost)
    {
        setWindowTitle(QStringLiteral("选择本机角色"));
        setMinimumWidth(420);

        auto *vl = new QVBoxLayout(this);

        auto *roleGrp = new QGroupBox(QStringLiteral("角色"));
        auto *rl = new QVBoxLayout(roleGrp);
        m_rbMaster = new QRadioButton(QStringLiteral("管理端 — 接收登记信息、管理人员档案并打印胸卡"));
        m_rbSlave  = new QRadioButton(QStringLiteral("登记端 — 登记或导入学生信息并提交打印任务"));
        rl->addWidget(m_rbMaster);
        if (!masterAvailable) {
            m_rbMaster->setEnabled(false);
            auto *hint = new QLabel(QStringLiteral("管理端已在运行，本次不可重复选择"));
            hint->setStyleSheet(QStringLiteral("color:#e5484d;font-size:11px;margin-left:22px;"));
            rl->addWidget(hint);
        }
        rl->addWidget(m_rbSlave);
        if (!slaveAvailable) {
            m_rbSlave->setEnabled(false);
            auto *hint = new QLabel(QStringLiteral("登记端已在运行，本次不可重复选择"));
            hint->setStyleSheet(QStringLiteral("color:#e5484d;font-size:11px;margin-left:22px;"));
            rl->addWidget(hint);
        }
        vl->addWidget(roleGrp);

        // 主机设置: 自动显示本机 IP 供从机填写, 端口只读显示
        auto *masterGrp = new QGroupBox(QStringLiteral("管理端设置"));
        auto *ml = new QFormLayout(masterGrp);
        m_localIpLabel = new QLabel;
        m_localIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        ml->addRow(QStringLiteral("本机 IP (自动获取):"), m_localIpLabel);
        ml->addRow(QStringLiteral("端口:"), new QLabel(QStringLiteral("%1（设置中可修改）").arg(masterPort)));
        vl->addWidget(masterGrp);

        // 从机设置: 只需填写主机 IP, 端口只读显示
        auto *slaveGrp = new QGroupBox(QStringLiteral("登记端设置"));
        auto *sl = new QFormLayout(slaveGrp);
        m_hostEdit = new QLineEdit(m_slaveHost);
        m_hostEdit->setPlaceholderText(QStringLiteral("管理端的局域网 IP，如 192.168.1.100"));
        sl->addRow(QStringLiteral("管理端 IP:"), m_hostEdit);
        sl->addRow(QStringLiteral("端口:"), new QLabel(QStringLiteral("%1（设置中可修改）").arg(slavePort)));
        vl->addWidget(slaveGrp);

        auto *tip = new QLabel(QStringLiteral(
            "说明:\n"
            " • 管理端连接打印机，负责人员管理、任务审核与胸卡打印\n"
            " • 登记端用于采集信息，可部署多台，提交后自动进入管理端队列\n"
            " • 两端需使用相同端口，登记端填写管理端 IP 后即可连接\n"
            " • 两台电脑需在同一局域网, 记得放行 Windows 防火墙端口"));
        tip->setWordWrap(true);
        tip->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        vl->addWidget(tip);

        auto *btnRow = new QHBoxLayout;
        auto *okBtn = new QPushButton(QStringLiteral("确  定"));
        okBtn->setStyleSheet(QStringLiteral("font-weight:bold;padding:6px 24px;"));
        okBtn->setDefault(true);   // 回车即确认, 提升操作流畅度
        okBtn->setAutoDefault(true);
        auto *cancelBtn = new QPushButton(QStringLiteral("取消"));
        btnRow->addStretch();
        btnRow->addWidget(okBtn);
        btnRow->addWidget(cancelBtn);
        vl->addLayout(btnRow);

        // 按角色互斥启停设置组; 主机时自动刷新本机 IP
        auto syncGroups = [this, masterGrp, slaveGrp]{
            masterGrp->setEnabled(m_rbMaster->isChecked());
            slaveGrp->setEnabled(m_rbSlave->isChecked());
            if (m_rbMaster->isChecked()) {
                const QStringList ips = localIpv4Addresses();
                m_localIpLabel->setText(ips.isEmpty() ? QStringLiteral("(未检测到局域网 IP, 请检查网线/WiFi)")
                                                      : ips.join(QStringLiteral("  ")));
            }
        };
        connect(m_rbMaster, &QRadioButton::toggled, this, syncGroups);
        connect(m_rbSlave, &QRadioButton::toggled, this, syncGroups);
        if (m_role == 0 && masterAvailable) m_rbMaster->setChecked(true);
        else if (m_role == 1 && slaveAvailable) m_rbSlave->setChecked(true);
        else if (masterAvailable) m_rbMaster->setChecked(true);
        else m_rbSlave->setChecked(true);
        syncGroups();

        connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    }

    void apply()
    {
        m_role = m_rbMaster->isChecked() ? 0 : 1;
        m_slaveHost = m_hostEdit->text().trimmed();
    }

private:
    int &m_role; QString &m_slaveHost;
    QRadioButton *m_rbMaster = nullptr;
    QRadioButton *m_rbSlave = nullptr;
    QLabel *m_localIpLabel = nullptr;
    QLineEdit *m_hostEdit = nullptr;
};

static QString defaultDatabaseDirectory()
{
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(documents).filePath(QStringLiteral("badge_system"));
}

static QString databasePathForRole(const QString &directory, int role)
{
    return QDir(directory).filePath(role == 0 ? QStringLiteral("students.db")
                                               : QStringLiteral("slave.db"));
}

} // anonymous namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    resize(1240, 780);
    setWindowTitle(QStringLiteral("人员管理与胸卡制作 v2.4"));
    m_startedFromAutoStart = QCoreApplication::arguments().contains(QStringLiteral("--autostart"));

    loadSettings(); // 先读取设置, 供角色对话框/设置页回显

    const bool uiPreview = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH");
    m_instanceGuardEnabled = !uiPreview;
    if (uiPreview) {
        m_databaseDir = QFileInfo(qEnvironmentVariable("BADGE_UI_PREVIEW_PATH")).absolutePath();
        m_role = qEnvironmentVariable("BADGE_UI_PREVIEW_ROLE").compare(
                     QStringLiteral("management"), Qt::CaseInsensitive) == 0 ? 0 : 1;
        m_themeMode = qEnvironmentVariable("BADGE_UI_PREVIEW_THEME").compare(
                          QStringLiteral("light"), Qt::CaseInsensitive) == 0 ? 0 : 1;
        m_backdropType = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_BACKDROP")
            ? qBound(0, qEnvironmentVariableIntValue("BADGE_UI_PREVIEW_BACKDROP"), 5)
            : 0;
        m_slaveHost.clear(); // UI 截图不对局域网主机发起连接
    }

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
    }
    m_db.initSchema();
    m_dbPath = dbPath;

    buildUi();
    onRefresh();
    refreshFilters();
    updateStatus();
    ensureDailyDatabaseBackup();
    auto *backupTimer = new QTimer(this);
    backupTimer->setInterval(60 * 60 * 1000); // 长时间运行时每小时检查一次是否已跨过 24 小时
    connect(backupTimer, &QTimer::timeout, this, &MainWindow::ensureDailyDatabaseBackup);
    backupTimer->start();

    // 加载历史操作日志 (最多保留最近 5000 条)
    {
        QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        QString logPath = QDir(docDir).filePath(QStringLiteral("badge_system/operation_log.txt"));
        QFile f(logPath);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QStringList all = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
            int start = qMax(0, all.size() - 5000);
            for (int i = start; i < all.size(); ++i)
                m_logEdit->appendPlainText(all[i]);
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

    // 临时状态栏提示 3 秒后自动恢复当前页常驻信息
    m_statusResetTimer.setSingleShot(true);
    m_statusResetTimer.setInterval(3000);
    connect(&m_statusResetTimer, &QTimer::timeout, this, &MainWindow::updateTabStatus);

    // 从机姓名搜索防抖
    m_regSearchTimer.setSingleShot(true);
    m_regSearchTimer.setInterval(250);
    connect(&m_regSearchTimer, &QTimer::timeout, this, &MainWindow::doRegSearch);

    refreshLayoutPresets();
    // 自动加载上次使用的版面方案 (若存在且在列表里)
    {
        QString last = readLastLayoutPreset();
        if (!last.isEmpty()) {
            int idx = m_layoutPresetCombo->findText(last);
            if (idx >= 0) {
                m_layoutPresetCombo->setCurrentIndex(idx);
                onLoadLayoutPreset();
            }
        }
    }

    // 应用已保存的外观设置 (主题 + Windows 窗口背景)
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
    if (uiPreview && qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_CHANGE_REQUESTS")
        && m_tabIndexTask >= 0 && m_taskListsTabs) {
        m_tabs->setCurrentIndex(m_tabIndexTask);
        m_taskListsTabs->setCurrentIndex(1);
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
            m_trayIcon->showMessage(QStringLiteral("人员管理与胸卡制作"),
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
    saveSettings();
    logOperation(QStringLiteral("系统退出"));
    QMainWindow::closeEvent(e);
}

void MainWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F11 && m_role == 1 && m_tabs
        && m_tabs->currentIndex() == m_tabIndexReg) {
        if (isFullScreen()) showNormal();
        else showFullScreen();
        if (m_regFullscreenBtn)
            m_regFullscreenBtn->setText(isFullScreen()
                ? QStringLiteral("退出全屏  Esc") : QStringLiteral("全屏登记  F11"));
        e->accept();
        return;
    }
    if (e->key() == Qt::Key_Escape && isFullScreen()) {
        showNormal();
        if (m_regFullscreenBtn)
            m_regFullscreenBtn->setText(QStringLiteral("全屏登记  F11"));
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
                if (me->button() == Qt::LeftButton && col == 0) {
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
            }
            break;
        }
        default:
            break;
        }
    }
    return QMainWindow::eventFilter(obj, ev);
}

void MainWindow::showPhotoHoverPreview(const QString &path, const QPoint &globalPos)
{
    if (!m_photoHoverPreview) return;
    const QString normalizedPath = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    const QString pathKey = normalizedPath.toLower();
#else
    const QString pathKey = normalizedPath;
#endif
    const QString cacheKey = QStringLiteral("%1|%2").arg(pathKey).arg(m_photoHoverWidth);
    m_photoHoverGlobalPos = globalPos;
    positionPhotoHoverPreview(globalPos);

    if (const QImage *cached = m_photoHoverCache.object(cacheKey)) {
        m_photoHoverPath = normalizedPath;
        m_photoHoverRequestedKey = cacheKey;
        m_photoHoverLoadTimer.stop();
        displayPhotoHoverImage(cacheKey, *cached);
        return;
    }

    // 鼠标在同一个单元格内移动时只更新浮窗位置，不反复重启解码。
    if (m_photoHoverRequestedKey == cacheKey) return;
    m_photoHoverPath = normalizedPath;
    m_photoHoverRequestedKey = cacheKey;
    m_photoHoverRenderedKey.clear();
    m_photoHoverPreview->hide(); // 不让上一张照片短暂冒充当前悬停项。
    m_photoHoverLoadTimer.start(45); // 快速掠过多行时只读取最后停留的照片。
}

void MainWindow::startPhotoHoverLoad()
{
    if (!m_photoHoverLoadWatcher || m_photoHoverRequestedKey.isEmpty()) return;
    if (m_photoHoverLoadWatcher->isRunning()) return; // 串行解码，避免磁盘和线程池拥塞。
    if (const QImage *cached = m_photoHoverCache.object(m_photoHoverRequestedKey)) {
        displayPhotoHoverImage(m_photoHoverRequestedKey, *cached);
        return;
    }

    const QString path = m_photoHoverPath;
    const int width = m_photoHoverWidth;
    m_photoHoverLoadingKey = m_photoHoverRequestedKey;
    m_photoHoverLoadWatcher->setFuture(QtConcurrent::run([path, width] {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QSize target(width, qRound(width * 1.25));
        const QSize sourceSize = reader.size();
        if (sourceSize.isValid()) {
            const QSize decodeSize = sourceSize.scaled(target, Qt::KeepAspectRatio);
            if (decodeSize.width() < sourceSize.width() || decodeSize.height() < sourceSize.height())
                reader.setScaledSize(decodeSize); // JPEG 等格式直接按预览尺寸解码，避免先读巨幅原图。
        }
        QImage image = reader.read();
        if (!image.isNull()
            && (image.width() > target.width() || image.height() > target.height()))
            image = image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    }));
}

void MainWindow::displayPhotoHoverImage(const QString &cacheKey, const QImage &image)
{
    if (!m_photoHoverPreview || image.isNull() || cacheKey != m_photoHoverRequestedKey) return;
    if (m_photoHoverRenderedKey != cacheKey) {
        m_photoHoverPreview->setPixmap(QPixmap::fromImage(image));
        m_photoHoverPreview->adjustSize();
        m_photoHoverRenderedKey = cacheKey;
    }
    positionPhotoHoverPreview(m_photoHoverGlobalPos);
    if (!m_photoHoverPreview->isVisible()) m_photoHoverPreview->show();
    m_photoHoverPreview->raise();
}

void MainWindow::positionPhotoHoverPreview(const QPoint &globalPos)
{
    if (!m_photoHoverPreview) return;
    QPoint position = globalPos + QPoint(18, 18);
    if (QScreen *screen = QGuiApplication::screenAt(globalPos)) {
        const QRect available = screen->availableGeometry();
        if (position.x() + m_photoHoverPreview->width() > available.right())
            position.setX(globalPos.x() - m_photoHoverPreview->width() - 18);
        if (position.y() + m_photoHoverPreview->height() > available.bottom())
            position.setY(globalPos.y() - m_photoHoverPreview->height() - 18);
        position.setX(qMax(available.left(), position.x()));
        position.setY(qMax(available.top(), position.y()));
    }
    m_photoHoverPreview->move(position);
}

void MainWindow::updatePhotoHoverTarget(QTableWidgetItem *item, const QPoint &globalPos)
{
    m_photoHoverGlobalPos = globalPos;
    if (item == m_hoveredPhotoItem) {
        setPhotoHoverUnderline(QApplication::keyboardModifiers().testFlag(Qt::ControlModifier));
        return;
    }
    setPhotoHoverUnderline(false);
    m_hoveredPhotoItem = item;
    setPhotoHoverUnderline(QApplication::keyboardModifiers().testFlag(Qt::ControlModifier));
    QToolTip::hideText();
    m_photoHoverHintTimer.stop();
    if (m_hoveredPhotoItem) m_photoHoverHintTimer.start(1000);
}

void MainWindow::setPhotoHoverUnderline(bool underline)
{
    if (!m_hoveredPhotoItem) return;
    QFont font = m_hoveredPhotoItem->font();
    font.setUnderline(underline);
    m_hoveredPhotoItem->setFont(font);
}

void MainWindow::hidePhotoHoverPreview()
{
    setPhotoHoverUnderline(false);
    m_hoveredPhotoItem = nullptr;
    m_photoHoverHintTimer.stop();
    QToolTip::hideText();
    if (m_photoHoverPreview) m_photoHoverPreview->hide();
    m_photoHoverLoadTimer.stop();
    m_photoHoverPath.clear();
    m_photoHoverRequestedKey.clear();
    m_photoHoverRenderedKey.clear();
}

void MainWindow::captureProofWithCamera()
{
    const QList<QCameraDevice> devices = QMediaDevices::videoInputs();
    if (devices.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("本地摄像头"),
                                 QStringLiteral("没有检测到可用摄像头。请连接摄像头并允许 Windows 相机权限后重试。"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("拍摄证明图片"));
    dialog.resize(820, 650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(QStringLiteral("摄像头:")));
    auto *deviceCombo = new QComboBox;
    for (const QCameraDevice &device : devices)
        deviceCombo->addItem(device.description());
    top->addWidget(deviceCombo, 1);
    auto *stateLabel = new QLabel(QStringLiteral("正在启动摄像头…"));
    stateLabel->setStyleSheet(QStringLiteral("color:#888;"));
    top->addWidget(stateLabel);
    layout->addLayout(top);

    auto *stack = new QStackedWidget;
    auto *video = new QVideoWidget;
    video->setMinimumSize(720, 460);
    video->setAspectRatioMode(Qt::KeepAspectRatio);
    auto *photoPreview = new QLabel;
    photoPreview->setMinimumSize(720, 460);
    photoPreview->setAlignment(Qt::AlignCenter);
    photoPreview->setStyleSheet(QStringLiteral("background:#161616;color:#aaa;"));
    stack->addWidget(video);
    stack->addWidget(photoPreview);
    layout->addWidget(stack, 1);

    auto *buttons = new QHBoxLayout;
    auto *captureButton = new QPushButton(QStringLiteral("拍摄"));
    auto *retryButton = new QPushButton(QStringLiteral("重拍"));
    auto *useButton = new QPushButton(QStringLiteral("使用照片"));
    auto *cancelButton = new QPushButton(QStringLiteral("取消"));
    captureButton->setEnabled(false);
    captureButton->setFixedSize(88, 88);
    captureButton->setMask(QRegion(captureButton->rect(), QRegion::Ellipse));
    captureButton->setToolTip(QStringLiteral("拍摄"));
    captureButton->setAccessibleName(QStringLiteral("拍摄证明照片"));
    captureButton->setCursor(Qt::PointingHandCursor);
    captureButton->setStyleSheet(QStringLiteral(
        "QPushButton{color:white;font-size:15px;font-weight:700;"
        "border:6px solid rgba(255,255,255,225);border-radius:44px;"
        "background:#2f7cd6;padding:0;}"
        "QPushButton:hover{background:#438ee3;border-color:#ffffff;}"
        "QPushButton:pressed{background:#1f66b5;border-width:9px;}"
        "QPushButton:disabled{color:rgba(255,255,255,165);background:#8997a6;"
        "border-color:rgba(255,255,255,110);}"));
    retryButton->setEnabled(false);
    useButton->setEnabled(false);
    useButton->setStyleSheet(QStringLiteral(
        "QPushButton{font-weight:bold;color:white;background:#2f7cd6;padding:6px 20px;border-radius:3px;}"));
    buttons->addWidget(retryButton);
    buttons->addStretch(1);
    buttons->addWidget(captureButton, 0, Qt::AlignCenter);
    buttons->addStretch(1);
    buttons->addWidget(cancelButton);
    buttons->addWidget(useButton);
    layout->addLayout(buttons);

    QMediaCaptureSession session(&dialog);
    QImageCapture imageCapture(&dialog);
    session.setVideoOutput(video);
    session.setImageCapture(&imageCapture);
    QCamera *camera = nullptr;
    QImage capturedImage;

    const auto startCamera = [&](int index) {
        if (camera) {
            camera->stop();
            session.setCamera(nullptr);
            camera->deleteLater();
        }
        capturedImage = QImage();
        stack->setCurrentWidget(video);
        retryButton->setEnabled(false);
        useButton->setEnabled(false);
        captureButton->setEnabled(false);
        stateLabel->setText(QStringLiteral("正在启动摄像头…"));
        camera = new QCamera(devices.at(qBound(0, index, devices.size() - 1)), &dialog);
        session.setCamera(camera);
        connect(camera, &QCamera::errorOccurred, &dialog,
                [stateLabel](QCamera::Error, const QString &message) {
            stateLabel->setText(QStringLiteral("摄像头错误：%1").arg(message));
        });
        camera->start();
    };

    connect(&imageCapture, &QImageCapture::readyForCaptureChanged, &dialog,
            [captureButton, stateLabel](bool ready) {
        captureButton->setEnabled(ready);
        if (ready) stateLabel->setText(QStringLiteral("摄像头已就绪"));
    });
    connect(&imageCapture, &QImageCapture::imageCaptured, &dialog,
            [&](int, const QImage &image) {
        capturedImage = image;
        if (camera) camera->stop();
        photoPreview->setPixmap(QPixmap::fromImage(image).scaled(
            photoPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        stack->setCurrentWidget(photoPreview);
        stateLabel->setText(QStringLiteral("已拍摄，请确认清晰度"));
        captureButton->setEnabled(false);
        retryButton->setEnabled(true);
        useButton->setEnabled(true);
    });
    connect(&imageCapture, &QImageCapture::errorOccurred, &dialog,
            [stateLabel](int, QImageCapture::Error, const QString &message) {
        stateLabel->setText(QStringLiteral("拍摄失败：%1").arg(message));
    });
    connect(captureButton, &QPushButton::clicked, &dialog, [&] {
        if (imageCapture.isReadyForCapture()) imageCapture.capture();
    });
    connect(retryButton, &QPushButton::clicked, &dialog, [&] {
        startCamera(deviceCombo->currentIndex());
    });
    connect(deviceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            &dialog, startCamera);
    connect(useButton, &QPushButton::clicked, &dialog, [&] {
        if (!capturedImage.isNull()) dialog.accept();
    });
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);

    startCamera(0);
    if (dialog.exec() != QDialog::Accepted || capturedImage.isNull()) {
        if (camera) camera->stop();
        return;
    }
    if (camera) camera->stop();

    QImage normalized = capturedImage;
    if (normalized.width() > 1600 || normalized.height() > 1600)
        normalized = normalized.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray encoded;
    for (int quality : {84, 76, 68, 60, 52}) {
        encoded.clear();
        QBuffer buffer(&encoded);
        buffer.open(QIODevice::WriteOnly);
        if (normalized.save(&buffer, "JPG", quality) && encoded.size() <= 550 * 1024) break;
    }
    if (encoded.isEmpty() || encoded.size() > 550 * 1024) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("拍摄图片压缩后仍然过大，请调整摄像头分辨率后重试。"));
        return;
    }
    QDir proofDirectory(m_databaseDir);
    if (!proofDirectory.mkpath(QStringLiteral(".proof-inbox"))) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("无法创建证明图片收件目录。"));
        return;
    }
    const QString target = proofDirectory.filePath(QStringLiteral(".proof-inbox/camera-%1.jpg")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(encoded) != encoded.size()) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             QStringLiteral("无法保存摄像头照片：%1").arg(target));
        return;
    }
    file.close();
    deleteManagedProofImage(m_regProofEdit->text());
    m_regProofEdit->setText(QDir::cleanPath(target));
    showTempStatus(QStringLiteral("已拍摄并填入证明图片"));
}

// ========== 辅助 ==========

// 事件过滤器: 装在 completer 所属的 QLineEdit 上 (焦点一直在输入框, 装弹窗上拦不到)
//   上下键: 只移动列表高亮 —— 输入框文字保持用户输入不动, 列表保持打开;
//           (绝不把候选串预览进输入框: 否则 textChanged 触发重新搜索, 名单会变空白)
//   Enter : 才把高亮候选确认进输入框 —— 关列表、填入候选串并走 _q_complete
//           (与鼠标点击同一逻辑: emit activated → 从机带出专业部/班级/性别/住宿)
// 候选开着但未高亮任何项时按 Enter: 关列表并放行 (视为提交表单)
class ComboKeyFilter : public QObject
{
    QCompleter *m_comp;
    QLineEdit *m_le;
    std::function<void(const QString &)> m_confirmed;
public:
    explicit ComboKeyFilter(QLineEdit *target, QCompleter *comp,
                            std::function<void(const QString &)> confirmed = {})
        : QObject(target), m_comp(comp), m_le(target), m_confirmed(std::move(confirmed)) {}
protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() != QEvent::KeyPress) return false;
        auto *ke = static_cast<QKeyEvent*>(event);
        if (ke->key() != Qt::Key_Up && ke->key() != Qt::Key_Down
            && ke->key() != Qt::Key_Return && ke->key() != Qt::Key_Enter
            && ke->key() != Qt::Key_Tab) return false;
        auto *popup = m_comp ? m_comp->popup() : nullptr;
        if (!popup || !popup->model()) return false;

        // Enter/Tab: 确认当前高亮项 (Tab 候选关着时放行走默认切换焦点)
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter
            || ke->key() == Qt::Key_Tab) {
            if (!popup->isVisible()) return false; // 候选关着: 放行 (提交表单/切换焦点)
            QModelIndex idx = popup->currentIndex();
            popup->hide();   // 先关弹窗, 避免 hide 时把输入框文字恢复为前缀
            if (!idx.isValid()) return false; // 没高亮任何项: 放行 (提交表单)
            const QString selected = idx.data(Qt::DisplayRole).toString();
            if (m_confirmed) {
                // 多标签框由这里唯一确认候选，避免 QComboBox activated、QCompleter 和
                // returnPressed 三条链路重复写入，造成“标签 + 普通文字”并存。
                m_confirmed(selected);
                if (ke->key() == Qt::Key_Tab && m_le) {
                    QTimer::singleShot(0, m_le, [lineEdit = m_le] {
                        QWidget *owner = lineEdit->parentWidget();
                        while (owner && !qobject_cast<QComboBox *>(owner)) owner = owner->parentWidget();
                        if (!owner) owner = lineEdit;
                        QWidget *next = owner->nextInFocusChain();
                        while (next && next != owner
                               && (owner->isAncestorOf(next)
                                   || !(next->focusPolicy() & Qt::TabFocus)
                                   || !next->isEnabled() || !next->isVisible()))
                            next = next->nextInFocusChain();
                        if (next && next != owner) next->setFocus(Qt::TabFocusReason);
                    });
                }
                return true;
            }
            // 填入候选显示串 (屏蔽信号避免 textChanged 触发再次搜索;
            // _q_complete emit activated → 应用槽会重置为纯姓名/联动班级)
            if (m_le) {
                const bool prev = m_le->blockSignals(true);
                m_le->setText(idx.data(Qt::DisplayRole).toString());
                m_le->blockSignals(prev);
            }
            QMetaObject::invokeMethod(m_comp, "_q_complete", Qt::DirectConnection,
                                      Q_ARG(QModelIndex, idx));
            return true;
        }

        // 只移动高亮, 输入框文字不动:
        // 必须屏蔽 selectionModel 信号, 否则 completer emit highlighted 会把候选串
        // 自动填进输入框 (等同预览, 会触发重新搜索导致名单变空白) 并导致列表关闭。
        auto moveHighlight = [popup](int row) {
            const QModelIndex idx = popup->model()->index(row, 0);
            auto *sel = popup->selectionModel();
            if (sel) {
                const bool blocked = sel->blockSignals(true);
                popup->setCurrentIndex(idx);
                sel->blockSignals(blocked);
            } else {
                popup->setCurrentIndex(idx);
            }
        };

        if (!popup->isVisible()) {
            // 候选未弹出: 自己弹出并高亮首项(按下)或末项(按上)
            m_comp->complete();
            const int n = popup->model()->rowCount();
            if (n > 0) moveHighlight(ke->key() == Qt::Key_Down ? 0 : n - 1);
            return true;
        }

        // 候选已弹出: 只移动高亮, 列表保持打开, 输入框文字不变
        const int n = popup->model()->rowCount();
        if (n <= 0) return true;
        int row = popup->currentIndex().isValid() ? popup->currentIndex().row() : -1;
        if (ke->key() == Qt::Key_Up) row = (row <= 0) ? n - 1 : row - 1;
        else                        row = (row >= n - 1) ? 0 : row + 1;
        moveHighlight(row);
        return true;
    }
};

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

// 让下拉菜单支持"点击后直接输入文字过滤候选" (子串匹配), 选择/回车后生效
static void enableComboFilter(QComboBox *cb)
{
    cb->setEditable(true);
    cb->setInsertPolicy(QComboBox::NoInsert); // 输入内容不加入列表
    auto *completer = new QCompleter(cb->model(), cb);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    completer->setFilterMode(Qt::MatchContains); // 输入的子串匹配候选
    cb->setCompleter(completer);
    // 下拉项被重建(clear/addItem)后同步 completer 的数据源
    QObject::connect(cb->model(), &QAbstractItemModel::modelReset, cb, [cb, completer]{
        completer->setModel(cb->model());
    });
    // 上下键只移动高亮, 不立即填充到 combo (按 Enter/Tab 才确认选中)
    // 注意: 过滤器必须装在 combo 的 lineEdit 上 (焦点在那里, 装 popup 上拦不到 completer)
    if (auto *le = cb->lineEdit()) {
        std::function<void(const QString &)> confirmed;
        if (auto *tag = comboTagEdit(cb)) {
            confirmed = [cb, tag](const QString &value) {
                cb->blockSignals(true);
                cb->setCurrentIndex(-1);
                cb->clearEditText();
                cb->blockSignals(false);
                tag->addTag(value);
            };
            QObject::connect(completer, QOverload<const QString &>::of(&QCompleter::activated),
                             cb, confirmed);
        }
        le->installEventFilter(new ComboKeyFilter(le, completer, std::move(confirmed)));
    }
}

// 读取筛选下拉的值: 已选中项用其 data; 直接输入未选中时在候选中做包含匹配取首个匹配项
// (allLabel 为该下拉"全部"项的显示文本)
static QString comboFilterValue(QComboBox *cb, const QString &allLabel)
{
    if (cb->currentIndex() >= 0)
        return cb->currentData().toString();
    QString t = cb->currentText().trimmed();
    if (t.isEmpty() || t == allLabel) return QString();
    for (int i = 0; i < cb->count(); ++i) {
        if (cb->itemText(i).contains(t, Qt::CaseInsensitive))
            return cb->itemData(i).toString();
    }
    return QString(); // 输入无匹配候选, 视为"全部"
}

void MainWindow::logOperation(const QString &op, const QString &detail)
{
    if (!m_logEdit) return;
    QString time = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QString line;
    if (detail.isEmpty())
        line = QStringLiteral("[%1] %2").arg(time, op);
    else
        line = QStringLiteral("[%1] %2 - %3").arg(time, op, detail);
    m_logEdit->appendPlainText(line);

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
        int pending = 0;
        auto tasks = m_db.printTasks();
        for (const auto &t : tasks)
            if (t.status == QStringLiteral("待打印")) ++pending;
        statusBar()->showMessage(QStringLiteral("打印任务: 共 %1 条, 待打印 %2 条 (走读/住宿可切换筛选)")
                                     .arg(tasks.size()).arg(pending));
    } else if (idx == m_tabIndexReg) {
        statusBar()->showMessage(QStringLiteral("登记：录入或导入学生信息并提交至管理端；连接后自动同步状态"));
    } else if (idx == 4) {
        statusBar()->showMessage(QStringLiteral("操作日志: 记录所有操作 (最多保留最近 5000 条)"));
    } else if (idx == 5) {
        statusBar()->showMessage(QStringLiteral("设置：主题 / 窗口背景 / 客户端角色设置"));
    }
}

// 临时提示: 显示 msg, 3 秒后自动恢复当前页常驻信息
void MainWindow::showTempStatus(const QString &msg)
{
    statusBar()->showMessage(msg);
    m_statusResetTimer.start();
}

void MainWindow::buildUi()
{
    m_tabs = new QTabWidget;
    m_tabs->setObjectName(QStringLiteral("mainWorkspaceTabs"));
    // Mica/Acrylic 会让顶层窗口透明；标签栏右侧的空白区域必须由 QTabWidget
    // 自己绘制实色背景，否则亮暗主题切换后会露出上一帧的白色后备缓冲。
    m_tabs->setAttribute(Qt::WA_StyledBackground, true);
    setCentralWidget(m_tabs);
    const auto enableHeaderSelectAll = [](QTableWidget *table) {
        enableCheckableHeaderToggle(table);
    };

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
        enableHeaderSelectAll(m_table);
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
        enableHeaderSelectAll(m_badgeTable);
        leftL->addWidget(m_badgeTable, 1);

        // 底部按钮
        auto *btnRow1 = new QHBoxLayout;
        m_selectAllBadge = new QPushButton(QStringLiteral("全选"));
        m_clearBadge = new QPushButton(QStringLiteral("清空选择"));
        m_batchEditBtn = new QPushButton(QStringLiteral("编辑学生"));
        btnRow1->addWidget(m_selectAllBadge);
        btnRow1->addWidget(m_clearBadge);
        btnRow1->addWidget(m_batchEditBtn);
        btnRow1->addStretch(1);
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
        auto *ll = new QGridLayout(layoutGrp);
        m_photoXEdit = makeSpin(268, 0, 2000); m_photoYEdit = makeSpin(80, 0, 2000);
        m_photoWEdit = makeSpin(300, 50, 2000); m_photoHEdit = makeSpin(400, 50, 2000);
        m_deptXEdit = makeSpin(295, 0, 2000); m_deptYEdit = makeSpin(965, 0, 2000);
        m_classXEdit = makeSpin(702, 0, 2000); m_classYEdit = makeSpin(965, 0, 2000);
        m_nameXEdit = makeSpin(280, 0, 2000); m_nameYEdit = makeSpin(1052, 0, 2000);
        m_nameSizeEdit = makeSpin(40, 10, 200); m_deptSizeEdit = makeSpin(32, 10, 200);
        int r = 0;
        ll->addWidget(new QLabel(QStringLiteral("照片X:")), r, 0); ll->addWidget(m_photoXEdit, r, 1);
        ll->addWidget(new QLabel(QStringLiteral("照片Y:")), r, 2); ll->addWidget(m_photoYEdit, r, 3); r++;
        ll->addWidget(new QLabel(QStringLiteral("照片宽:")), r, 0); ll->addWidget(m_photoWEdit, r, 1);
        ll->addWidget(new QLabel(QStringLiteral("照片高:")), r, 2); ll->addWidget(m_photoHEdit, r, 3); r++;
        ll->addWidget(new QLabel(QStringLiteral("专业部X:")), r, 0); ll->addWidget(m_deptXEdit, r, 1);
        ll->addWidget(new QLabel(QStringLiteral("专业部Y:")), r, 2); ll->addWidget(m_deptYEdit, r, 3); r++;
        ll->addWidget(new QLabel(QStringLiteral("班级X:")), r, 0); ll->addWidget(m_classXEdit, r, 1);
        ll->addWidget(new QLabel(QStringLiteral("班级Y:")), r, 2); ll->addWidget(m_classYEdit, r, 3); r++;
        ll->addWidget(new QLabel(QStringLiteral("姓名X:")), r, 0); ll->addWidget(m_nameXEdit, r, 1);
        ll->addWidget(new QLabel(QStringLiteral("姓名Y:")), r, 2); ll->addWidget(m_nameYEdit, r, 3); r++;
        ll->addWidget(new QLabel(QStringLiteral("姓名字号:")), r, 0); ll->addWidget(m_nameSizeEdit, r, 1);
        ll->addWidget(new QLabel(QStringLiteral("专业部字号:")), r, 2); ll->addWidget(m_deptSizeEdit, r, 3); r++;

        // 版面方案: 保存/加载/删除
        m_layoutPresetCombo = new QComboBox;
        m_layoutPresetCombo->setMinimumWidth(140);
        auto *savePresetBtn = new QPushButton(QStringLiteral("保存方案"));
        auto *loadPresetBtn = new QPushButton(QStringLiteral("加载"));
        auto *delPresetBtn = new QPushButton(QStringLiteral("删除"));
        auto *exportPresetCodeBtn = new QPushButton(QStringLiteral("导出码"));
        auto *importPresetCodeBtn = new QPushButton(QStringLiteral("导入码"));
        ll->addWidget(new QLabel(QStringLiteral("版面方案:")), r, 0);
        ll->addWidget(m_layoutPresetCombo, r, 1);
        ll->addWidget(savePresetBtn, r, 2);
        ll->addWidget(loadPresetBtn, r, 3); r++;
        ll->addWidget(delPresetBtn, r, 1);
        ll->addWidget(exportPresetCodeBtn, r, 2);
        ll->addWidget(importPresetCodeBtn, r, 3); r++;

        // 版面预览背景: 走读/住宿/自适应(默认, 按学生走读住宿自动切换)
        m_bgModeCombo = new QComboBox;
        m_bgModeCombo->addItem(QStringLiteral("自适应"), 0);
        m_bgModeCombo->addItem(QStringLiteral("走读"), 2);
        m_bgModeCombo->addItem(QStringLiteral("住宿"), 3);
        m_bgModeCombo->setCurrentIndex(0);
        m_maker.setBgMode(0); // 初始化同步, 确保预览立即按学生类型加载背景
        ll->addWidget(new QLabel(QStringLiteral("版面预览背景:")), r, 0);
        ll->addWidget(m_bgModeCombo, r, 1);
        auto *resetBgTransformBtn = new QPushButton(QStringLiteral("重置背景区域"));
        ll->addWidget(resetBgTransformBtn, r, 2, 1, 2); r++;

        grpL->addWidget(layoutGrp);

        // 预览
        m_badgePreview = new BadgeTransformPreview;
        m_badgePreview->setAlignment(Qt::AlignCenter);
        m_badgePreview->setMinimumSize(500, 740);
        m_badgePreview->setStyleSheet(QStringLiteral("QLabel { background-color: #444; }"));
        m_badgePreview->setText(QStringLiteral("选择或勾选学生后自动显示胸卡预览"));
        m_badgePreview->setTransformCallback([this](const QRect &rect) {
            BadgeLayout layout = m_maker.layout();
            layout.bgX = rect.x(); layout.bgY = rect.y();
            layout.bgW = rect.width(); layout.bgH = rect.height();
            m_maker.setLayout(layout);
            autoPreview();
            updateTaskPreview();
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
        });
        connect(m_browsePhotoBtn, &QPushButton::clicked, this, &MainWindow::onBrowsePhotoDir);
        connect(m_exportSelectedBtn, &QPushButton::clicked, this, &MainWindow::onExportSingle);
        connect(m_printBtn, &QPushButton::clicked, this, &MainWindow::onPrint);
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
        auto onLayoutChg = [this]{ onLayoutChanged(); };
        for (QSpinBox *s : {m_photoXEdit, m_photoYEdit, m_photoWEdit, m_photoHEdit,
             m_deptXEdit, m_deptYEdit, m_classXEdit, m_classYEdit,
             m_nameXEdit, m_nameYEdit, m_nameSizeEdit, m_deptSizeEdit}) {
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
            autoPreview();
            updateTaskPreview();
        });
        connect(resetBgTransformBtn, &QPushButton::clicked, this, [this] {
            BadgeLayout layout = m_maker.layout();
            layout.bgX = 0; layout.bgY = 0;
            layout.bgW = layout.canvasW; layout.bgH = layout.canvasH;
            m_maker.setLayout(layout);
            m_badgePreview->setCanvasTransform(QRect(0, 0, layout.canvasW, layout.canvasH),
                                               QSize(layout.canvasW, layout.canvasH));
            autoPreview();
            updateTaskPreview();
        });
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
        connL->addWidget(new QLabel(QStringLiteral("本机 IP（登记端填写此地址）:")));
        m_localIpLabel = new QLabel(QStringLiteral("-"));
        m_localIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        connL->addWidget(m_localIpLabel, 1);
        connL->addWidget(new QLabel(QStringLiteral("已连接登记端:")));
        m_slaveList = new QListWidget;
        m_slaveList->setFixedSize(240, 56);
        connL->addWidget(m_slaveList);
        root->addWidget(connGrp);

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
        m_taskTable->horizontalHeader()->setSortIndicator(1, Qt::AscendingOrder);
        m_taskTable->sortItems(1, Qt::AscendingOrder);
        enableHeaderSelectAll(m_taskTable);
        m_taskTable->viewport()->installEventFilter(this);
        m_taskTable->viewport()->setMouseTracking(true);
        m_taskListsTabs = new QTabWidget;
        auto *printListPage = new QWidget;
        auto *printListLayout = new QVBoxLayout(printListPage);
        printListLayout->setContentsMargins(0, 0, 0, 0);
        printListLayout->addWidget(m_taskTable);
        m_taskListsTabs->addTab(printListPage, QStringLiteral("打印任务列表"));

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
        enableHeaderSelectAll(m_regTable);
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

    // ======================= TAB5 操作日志 =======================
    {
        m_logEdit = new QPlainTextEdit;
        m_logEdit->setReadOnly(true);
        m_logEdit->setMaximumBlockCount(5000);
        m_tabs->addTab(m_logEdit, QStringLiteral("操作日志"));
    }

    // ======================= TAB6 设置 =======================
    {
        auto *w = new QWidget;
        auto *vl = new QVBoxLayout(w);

        auto *grp = new CollapsibleGroupBox(QStringLiteral("外观设置"));
        auto *fl = new QFormLayout(grp);

        m_themeCombo = new QComboBox;
        m_themeCombo->addItem(QStringLiteral("亮色"), 0);
        m_themeCombo->addItem(QStringLiteral("暗色"), 1);
        m_themeCombo->addItem(QStringLiteral("跟随系统"), 2);
        fl->addRow(QStringLiteral("主题模式:"), m_themeCombo);

        m_backdropCombo = new QComboBox;
        m_backdropCombo->addItem(QStringLiteral("无"), 0);
        m_backdropCombo->addItem(QStringLiteral("Mica"), 1);
        m_backdropCombo->addItem(QStringLiteral("Mica Alt"), 2);
        m_backdropCombo->addItem(QStringLiteral("Acrylic(亚克力)"), 3);
        m_backdropCombo->addItem(QStringLiteral("Tabbed(选项卡)"), 4);
        m_backdropCombo->addItem(QStringLiteral("自动(系统默认)"), 5);
        fl->addRow(QStringLiteral("窗口背景(Windows 11):"), m_backdropCombo);
        vl->addWidget(grp);

        auto *systemGrp = new CollapsibleGroupBox(QStringLiteral("系统集成"));
        auto *systemLayout = new QVBoxLayout(systemGrp);
        m_trayEnabledCheck = new QCheckBox(QStringLiteral("启用系统托盘"));
        m_closeToTrayCheck = new QCheckBox(QStringLiteral("关闭主窗口时最小化到托盘"));
        m_autoStartCheck = new QCheckBox(QStringLiteral("登录 Windows 后自动启动（后台运行）"));
        m_trayEnabledCheck->setChecked(m_trayEnabled);
        m_closeToTrayCheck->setChecked(m_closeToTray);
        m_autoStartCheck->setChecked(m_autoStart);
        systemLayout->addWidget(m_trayEnabledCheck);
        systemLayout->addWidget(m_closeToTrayCheck);
        systemLayout->addWidget(m_autoStartCheck);
        auto *systemHint = new QLabel(QStringLiteral(
            "托盘菜单可恢复窗口、打开设置或彻底退出；开机启动时不会再次弹出角色选择。"));
        systemHint->setWordWrap(true);
        systemHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        systemLayout->addWidget(systemHint);
        vl->addWidget(systemGrp);

        auto *networkGrp = new CollapsibleGroupBox(QStringLiteral("网络设置"));
        auto *networkForm = new QFormLayout(networkGrp);
        m_networkPortSpin = new QSpinBox;
        m_networkPortSpin->setRange(1024, 65535);
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
        m_networkPortSpin->setMaximumWidth(220);
        m_networkPortSpin->setToolTip(QStringLiteral(
            "管理端与登记端必须使用相同端口；保存后会自动重启当前网络连接"));
        networkForm->addRow(QStringLiteral("局域网监听端口:"), m_networkPortSpin);
        m_settingsConnectionHost = new QWidget;
        auto *settingsConnectionLayout = new QVBoxLayout(m_settingsConnectionHost);
        settingsConnectionLayout->setContentsMargins(0, 0, 0, 0);
        m_settingsConnectionHost->hide();
        networkForm->addRow(m_settingsConnectionHost);
        m_deleteTaskPasswordEdit = new QLineEdit(m_deleteTaskPassword);
        m_deleteTaskPasswordEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        m_deleteTaskPasswordEdit->setClearButtonEnabled(true);
        m_deleteTaskPasswordEdit->setMaximumWidth(320);
        m_deleteTaskPasswordEdit->setPlaceholderText(QStringLiteral("留空则登记端删除时不验证"));
        m_deleteTaskPasswordEdit->setToolTip(QStringLiteral(
            "由管理端设置并下发；登记端删除本机任务时需要输入"));
        m_deleteTaskPasswordEdit->setEnabled(m_role == 0);
        networkForm->addRow(QStringLiteral("登记端删除密码:"), m_deleteTaskPasswordEdit);
        auto *networkHint = new QLabel(QStringLiteral(
            "管理端在此端口监听登记请求；登记端使用同一端口连接管理端。"));
        networkHint->setWordWrap(true);
        networkHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        networkForm->addRow(QString(), networkHint);
        vl->addWidget(networkGrp);

        auto *storageGrp = new CollapsibleGroupBox(QStringLiteral("数据存储"));
        auto *storageForm = new QFormLayout(storageGrp);
        auto *pathRow = new QWidget;
        auto *pathLayout = new QHBoxLayout(pathRow);
        pathLayout->setContentsMargins(0, 0, 0, 0);
        pathLayout->setSpacing(6);
        m_databaseDirEdit = new QLineEdit(QDir::toNativeSeparators(m_databaseDir));
        m_databaseDirEdit->setObjectName(QStringLiteral("databaseDirectoryEdit"));
        m_databaseDirEdit->setPlaceholderText(QStringLiteral("选择数据库存储目录"));
        m_databaseDirEdit->setToolTip(QStringLiteral("管理端保存 students.db，登记端保存 slave.db"));
        auto *browseDatabaseDirBtn = new QPushButton(QStringLiteral("浏览…"));
        auto *resetDatabaseDirBtn = new QPushButton(QStringLiteral("恢复默认"));
        pathLayout->addWidget(m_databaseDirEdit, 1);
        pathLayout->addWidget(browseDatabaseDirBtn);
        pathLayout->addWidget(resetDatabaseDirBtn);
        storageForm->addRow(QStringLiteral("数据库目录:"), pathRow);
        auto *storageHint = new QLabel(QStringLiteral(
            "管理端使用 students.db，登记端使用 slave.db。切换到空目录时会自动迁移当前数据库。"));
        storageHint->setWordWrap(true);
        storageHint->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        storageForm->addRow(QString(), storageHint);
        vl->addWidget(storageGrp);

        connect(browseDatabaseDirBtn, &QPushButton::clicked, this, [this] {
            const QString start = m_databaseDirEdit->text().trimmed().isEmpty()
                ? defaultDatabaseDirectory() : m_databaseDirEdit->text().trimmed();
            const QString selected = QFileDialog::getExistingDirectory(
                this, QStringLiteral("选择数据库存储目录"), start);
            if (!selected.isEmpty()) m_databaseDirEdit->setText(QDir::toNativeSeparators(selected));
        });
        connect(resetDatabaseDirBtn, &QPushButton::clicked, this, [this] {
            m_databaseDirEdit->setText(QDir::toNativeSeparators(defaultDatabaseDirectory()));
        });

        m_paymentSettingsGroup = new CollapsibleGroupBox(QStringLiteral("收费设置 · 管理端统一下发"));
        auto *paymentForm = new QFormLayout(m_paymentSettingsGroup);
        auto makePriceSpin = [](int cents) {
            auto *spin = new QDoubleSpinBox;
            spin->setRange(0.0, 999.0);
            spin->setDecimals(2);
            spin->setSingleStep(0.5);
            spin->setSuffix(QStringLiteral(" 元"));
            spin->setValue(cents / 100.0);
            spin->setMaximumWidth(220);
            return spin;
        };
        m_cardPriceSpin = makePriceSpin(m_cardPriceCents);
        m_shellPriceSpin = makePriceSpin(m_shellPriceCents);
        m_ropePriceSpin = makePriceSpin(m_ropePriceCents);
        m_photoPriceSpin = makePriceSpin(m_photoPriceCents);
        paymentForm->addRow(QStringLiteral("基础卡片:"), m_cardPriceSpin);
        paymentForm->addRow(QStringLiteral("卡壳:"), m_shellPriceSpin);
        paymentForm->addRow(QStringLiteral("挂绳:"), m_ropePriceSpin);
        paymentForm->addRow(QStringLiteral("打印照片:"), m_photoPriceSpin);
        vl->addWidget(m_paymentSettingsGroup);

        // --- 客户端角色切换 (立即生效) ---
        auto *roleGrp = new CollapsibleGroupBox(QStringLiteral("客户端角色"));
        auto *roleL = new QFormLayout(roleGrp);
        m_roleCombo = new QComboBox;
        m_roleCombo->addItem(QStringLiteral("管理端"), 0);
        m_roleCombo->addItem(QStringLiteral("登记端"), 1);
        m_roleCombo->setCurrentIndex(m_role);
        roleL->addRow(QStringLiteral("本机角色:"), m_roleCombo);
        auto *applyRoleBtn = new QPushButton(QStringLiteral("应用角色"));
        applyRoleBtn->setStyleSheet(QStringLiteral("font-weight:bold;padding:5px 18px;"));
        applyRoleBtn->setToolTip(QStringLiteral("切换后立即生效: 选项卡/数据库/网络按新角色重组"));
        roleL->addRow(applyRoleBtn);
        vl->addWidget(roleGrp);

        m_applySettingsBtn = new QPushButton(QStringLiteral("保存并应用"));
        m_applySettingsBtn->setStyleSheet(QStringLiteral("font-weight:bold;padding:6px 20px;"));
        vl->addWidget(m_applySettingsBtn, 0, Qt::AlignLeft);

        auto *tip = new QLabel(QStringLiteral(
            "说明:\n"
            " • 主题模式支持 亮色 / 暗色 / 跟随系统(自动检测 Windows 深浅色设置), 配色参考 VSCode\n"
            " • 窗口背景: Mica / Mica Alt / Acrylic(亚克力) / Tabbed 均为 Windows 11 的 DWM 材质效果\n"
            " • Acrylic 在 Windows 10 1803+ 也可用; 部分旧显卡/远程桌面下可能不显示, 可切回\"无\"\n"
            " • 数据库目录可自定义；管理端与登记端的数据文件按角色分别存储\n"
            " • 设置保存并应用后立即生效, 持久化存储在程序目录下的 settings.json"));
        tip->setWordWrap(true);
        tip->setStyleSheet(QStringLiteral("color:#888;font-size:11px;"));
        vl->addWidget(tip);
        vl->addStretch(1);

        m_tabs->addTab(w, QStringLiteral("设置"));
        m_tabIndexSettings = m_tabs->indexOf(w);

        // 当前值回显
        m_themeCombo->setCurrentIndex(m_themeMode);
        m_backdropCombo->setCurrentIndex(m_backdropType);
        connect(m_applySettingsBtn, &QPushButton::clicked, this, [this]{
            QString databaseError;
            if (!applyDatabaseDirectory(m_databaseDirEdit->text(), &databaseError)) {
                QMessageBox::warning(this, QStringLiteral("数据库路径切换失败"), databaseError);
                m_databaseDirEdit->setText(QDir::toNativeSeparators(m_databaseDir));
                return;
            }
            int theme = m_themeCombo->currentData().toInt();
            int bd = m_backdropCombo->currentData().toInt();
            const bool requestedAutoStart = m_autoStartCheck->isChecked();
            const int requestedPort = m_networkPortSpin->value();
            QString autoStartError;
            if (!setAutoStartEnabled(requestedAutoStart, &autoStartError)) {
                QMessageBox::warning(this, QStringLiteral("开机自启动设置失败"), autoStartError);
                m_autoStartCheck->setChecked(m_autoStart);
                return;
            }
            m_themeMode = theme;
            m_backdropType = bd;
            m_trayEnabled = m_trayEnabledCheck->isChecked();
            m_closeToTray = m_closeToTrayCheck->isChecked();
            m_autoStart = requestedAutoStart;
            m_cardPriceCents = qRound(m_cardPriceSpin->value() * 100.0);
            m_shellPriceCents = qRound(m_shellPriceSpin->value() * 100.0);
            m_ropePriceCents = qRound(m_ropePriceSpin->value() * 100.0);
            m_photoPriceCents = qRound(m_photoPriceSpin->value() * 100.0);
            m_deleteTaskPassword = m_deleteTaskPasswordEdit->text();

            const int previousPort = m_role == 0 ? m_masterPort : m_slavePort;
            const bool portChanged = requestedPort != previousPort
                                     || m_masterPort != m_slavePort;
            m_masterPort = requestedPort;
            m_slavePort = requestedPort;
            if (portChanged && m_role == 0 && m_netServer) {
                const bool wasListening = m_netServer->isListening();
                m_netServer->stop();
                if (wasListening && !m_netServer->start(m_masterPort)) {
                    m_masterPort = previousPort;
                    m_slavePort = previousPort;
                    m_networkPortSpin->setValue(previousPort);
                    m_netServer->start(previousPort);
                    updateListenUi();
                    QMessageBox::warning(this, QStringLiteral("监听端口设置失败"),
                                         QStringLiteral("端口 %1 无法监听，已恢复为 %2。")
                                             .arg(requestedPort).arg(previousPort));
                    return;
                }
                updateListenUi();
            } else if (portChanged && m_role == 1 && m_netClient) {
                m_netClient->disconnectFromServer();
                m_netClient->setServer(m_slaveHost, m_slavePort);
                if (!m_slaveHost.isEmpty()) m_netClient->connectToServer();
                updateConnectUi();
            }
            if (m_connectionPortLabel)
                m_connectionPortLabel->setText(QStringLiteral("端口: %1").arg(m_slavePort));
            applyTheme(theme);
            applyWindowBackdrop(bd);
            applyTraySettings();
            saveSettings();
            if (m_netServer) m_netServer->broadcast(paymentConfigMessage());
            logOperation(QStringLiteral("保存设置"),
                         QStringLiteral("主题=%1 背景=%2")
                             .arg(theme == 0 ? QStringLiteral("亮色")
                                  : theme == 1 ? QStringLiteral("暗色") : QStringLiteral("跟随系统"))
                             .arg(bd == 0 ? QStringLiteral("无")
                                  : bd == 1 ? QStringLiteral("Mica")
                                  : bd == 2 ? QStringLiteral("Mica Alt")
                                  : bd == 3 ? QStringLiteral("Acrylic")
                                  : bd == 4 ? QStringLiteral("Tabbed") : QStringLiteral("自动")));
            updateRegistrationFormState();
            showTempStatus(QStringLiteral("设置已保存并应用"));
        });
        connect(applyRoleBtn, &QPushButton::clicked, this, [this]{
            int newRole = m_roleCombo->currentData().toInt();
            if (newRole == m_role) {
                showTempStatus(QStringLiteral("当前已是该角色"));
                return;
            }
            applyRole(newRole);
            if (m_role != newRole) return;
            logOperation(QStringLiteral("切换角色"),
                          newRole == 0 ? QStringLiteral("登记端 → 管理端") : QStringLiteral("管理端 → 登记端"));
            showTempStatus(newRole == 0 ? QStringLiteral("已切换为管理端") :
                                          QStringLiteral("已切换为登记端"));
        });
    }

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
    makeMenuAction(fileMenu, QStringLiteral("导入 Excel…"), QKeySequence(QStringLiteral("Ctrl+Shift+I")),
                   requireManagement([this] { onImport(); }));
    makeMenuAction(fileMenu, QStringLiteral("导入数据库…"), {},
                   requireManagement([this] { onImportDb(); }));
    fileMenu->addSeparator();
    makeMenuAction(fileMenu, QStringLiteral("导出 Excel…"), QKeySequence(QStringLiteral("Ctrl+Shift+E")),
                   requireManagement([this] { onExportExcel(); }));
    makeMenuAction(fileMenu, QStringLiteral("导出数据库…"), {},
                   requireManagement([this] { onExportDb(); }));
    fileMenu->addSeparator();
    makeMenuAction(fileMenu, QStringLiteral("退出"), QKeySequence::Quit, [this] { close(); });

    QMenu *editMenu = appMenuBar->addMenu(QStringLiteral("编辑"));
    makeMenuAction(editMenu, QStringLiteral("撤销上一次本地操作"), QKeySequence::Undo,
                   [this] { onUndoPersonnel(); });
    makeMenuAction(editMenu, QStringLiteral("重做上一次本地操作"), QKeySequence::Redo,
                   [this] { onRedoPersonnel(); });
    editMenu->addSeparator();
    makeMenuAction(editMenu, QStringLiteral("添加人员…"), QKeySequence(QStringLiteral("Ctrl+N")),
                   requireManagement([this] { onAdd(); }));
    makeMenuAction(editMenu, QStringLiteral("编辑当前人员…"), QKeySequence(QStringLiteral("Ctrl+E")),
                   requireManagement([this] { onEdit(); }));
    makeMenuAction(editMenu, QStringLiteral("删除勾选人员…"), QKeySequence::Delete,
                   requireManagement([this] { onDelete(); }));
    makeMenuAction(editMenu, QStringLiteral("自动化批量删除…"),
                   QKeySequence(QStringLiteral("Ctrl+Shift+Delete")),
                   requireManagement([this] { onBatchDelete(); }));

    QMenu *viewAppMenu = appMenuBar->addMenu(QStringLiteral("视图"));
    makeMenuAction(viewAppMenu, QStringLiteral("刷新当前数据"), QKeySequence::Refresh,
                   requireManagement([this] { onRefresh(); }));
    makeMenuAction(viewAppMenu, QStringLiteral("聚焦搜索框"), QKeySequence::Find, [this] {
        if (m_tabs->currentIndex() == 0 && m_searchEdit) m_searchEdit->setFocus();
        else if (m_tabs->currentIndex() == 1 && m_badgeSearchEdit) m_badgeSearchEdit->setFocus();
        else if (m_tabs->currentIndex() == m_tabIndexTask && m_taskSearchEdit) m_taskSearchEdit->setFocus();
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
    makeMenuAction(dataMenu, QStringLiteral("导入门禁数据…"), {},
                   requireManagement([this] { onImportAccessControl(); }));
    makeMenuAction(dataMenu, QStringLiteral("导入花名册人员…"), {},
                   requireManagement([this] { onImportRoster(); }));
    makeMenuAction(dataMenu, QStringLiteral("导入并匹配图片…"), {},
                   requireManagement([this] { onImportPhotos(); }));
    dataMenu->addSeparator();
    makeMenuAction(dataMenu, QStringLiteral("生成导入模板…"),
                   QKeySequence(QStringLiteral("Ctrl+Shift+T")),
                   requireManagement([this] { onGenerateTemplate(); }));
    makeMenuAction(dataMenu, QStringLiteral("自定义排序…"), {},
                   requireManagement([this] { onCustomSort(); }));
    makeMenuAction(dataMenu, QStringLiteral("人员还原点…"),
                   QKeySequence(QStringLiteral("Ctrl+Alt+Z")),
                   requireManagement([this] { onRestorePoints(); }));

    QMenu *toolsMenu = appMenuBar->addMenu(QStringLiteral("工具"));
    makeMenuAction(toolsMenu, QStringLiteral("制作已勾选人员胸卡"),
                   QKeySequence(QStringLiteral("Ctrl+M")),
                   requireManagement([this] { onMakeBadge(); }));
    makeMenuAction(toolsMenu, QStringLiteral("设置…"), QKeySequence(QStringLiteral("Ctrl+,")),
                   [this] { m_tabs->setCurrentIndex(m_tabs->count() - 1); });

    QMenu *helpMenu = appMenuBar->addMenu(QStringLiteral("帮助"));
    makeMenuAction(helpMenu, QStringLiteral("快捷键说明"), {}, [this] {
        QMessageBox::information(this, QStringLiteral("快捷键说明"),
            QStringLiteral("Ctrl+Z  撤销最近本地操作\nCtrl+Y  重做最近本地操作\n"
                           "Ctrl+Shift+I / Ctrl+Shift+E  导入 / 导出 Excel\n"
                           "Ctrl+N / Ctrl+E / Delete  添加 / 编辑 / 删除\n"
                           "F5  刷新数据\nCtrl+F  聚焦当前页面搜索框\n"
                           "Ctrl+1～4  切换主要工作区\nCtrl+,  打开设置"));
    });
    makeMenuAction(helpMenu, QStringLiteral("关于"), {}, [this] {
        QMessageBox::about(this, QStringLiteral("关于胸卡业务系统"),
                           QStringLiteral("胸卡业务系统\n管理端与登记端一体化工具"));
    });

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
        if (index == 1) refreshBadgeList();
        if (index == m_tabIndexTask) updateTaskPreview();
        m_tabs->update();
        QTimer::singleShot(0, this, [this]{ m_tabs->update(); update(); });
        m_statusResetTimer.stop(); // 取消未决的临时提示恢复
        updateTabStatus();
    });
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
            QFile proof(task.proofPath);
            const QByteArray data = proofData.value(QDir::cleanPath(task.proofPath));
            if (!proof.open(QIODevice::WriteOnly) || proof.write(data) != data.size())
                ok = false;
        }
        if (!m_db.upsertPrintTask(task)
            || !m_db.updatePrintTaskStatus(task.taskKey, task.status, task.finishedAt))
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
        showTempStatus(QStringLiteral("已撤销：%1 · Ctrl+Y 可重做").arg(command.label));
        logOperation(QStringLiteral("撤销本地任务操作"), command.label);
        return;
    }
    if (m_role == 0 && canUndoPerson && m_db.undoPersonHistory()) {
        m_redoDomainOrder.append(0);
        refreshAfterLocalUndo();
        showTempStatus(QStringLiteral("已撤销上一次人员操作 · Ctrl+Y 可重做"));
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

static void fillRow(QTableWidget *t, int row, const Student &s, bool withCheckbox = false)
{
    QStringList cols;
    if (withCheckbox)
        cols = {QString(), s.name, s.className, s.department, s.gender, s.boarding};
    else
        cols = {s.cohort, s.department, s.className, s.name, s.gender, s.boarding, s.photoPath};
    int startCol = withCheckbox ? 0 : 0;
    if (withCheckbox) {
        auto *it = new QTableWidgetItem;
        it->setCheckState(Qt::Unchecked);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        t->setItem(row, startCol, it);
        for (int c = 1; c < cols.size(); ++c) {
            auto *it2 = new QTableWidgetItem(cols[c]);
            t->setItem(row, startCol + c, it2);
        }
    } else {
        for (int c = 0; c < cols.size(); ++c) {
            auto *it = new QTableWidgetItem(cols[c]);
            t->setItem(row, c, it);
        }
    }
    if (withCheckbox)
        t->item(row, 0)->setData(Qt::UserRole, s.id);
    else
        t->item(row, 0)->setData(Qt::UserRole, s.id);
}

static QSet<int> checkedStudentIds(const QTableWidget *table)
{
    QSet<int> ids;
    if (!table) return ids;
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto *item = table->item(row, 0);
        if (item && item->checkState() == Qt::Checked)
            ids.insert(item->data(Qt::UserRole).toInt());
    }
    return ids;
}

static int currentStudentId(const QTableWidget *table)
{
    if (!table || table->currentRow() < 0) return 0;
    const auto *item = table->item(table->currentRow(), 0);
    return item ? item->data(Qt::UserRole).toInt() : 0;
}

static int rowForStudentId(const QTableWidget *table, int id)
{
    if (!table || id <= 0) return -1;
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto *item = table->item(row, 0);
        if (item && item->data(Qt::UserRole).toInt() == id) return row;
    }
    return -1;
}

// 人员管理页刷新: 查询在后台线程执行(独立连接), 避免大数据量下同步查询卡死界面
void MainWindow::onRefresh()
{
    // Tab1 筛选项
    if (m_deptCombo) {
        QString cur = m_deptCombo->currentData().toString();
        m_deptCombo->blockSignals(true);
        m_deptCombo->clear();
        m_deptCombo->addItem(QStringLiteral("全部"), QString());
        for (const QString &d : m_db.distinctDepartments())
            m_deptCombo->addItem(d, d);
        int idx = m_deptCombo->findData(cur);
        if (idx >= 0) m_deptCombo->setCurrentIndex(idx);
        m_deptCombo->blockSignals(false);
    }

    QString dept = m_deptCombo ? comboFilterValue(m_deptCombo, QStringLiteral("全部")) : QString();
    QString gender = m_genderCombo ? comboFilterValue(m_genderCombo, QStringLiteral("全部")) : QString();
    QString boarding = m_boardingCombo ? comboFilterValue(m_boardingCombo, QStringLiteral("全部")) : QString();
    QString keyword = m_searchEdit ? m_searchEdit->text().trimmed() : QString();

    // 后台线程查询 + generation 丢弃过期结果
    const int gen = ++m_personGeneration;
    const QString dbPath = m_dbPath;
    auto *watcher = new QFutureWatcher<QVector<Student>>(this);
    connect(watcher, &QFutureWatcher<QVector<Student>>::finished, this,
            [this, watcher, gen]() {
                QVector<Student> list = watcher->result();
                watcher->deleteLater();
                if (gen != m_personGeneration) return;
                fillPersonnelTable(list);
            });
    watcher->setFuture(QtConcurrent::run([dbPath, keyword, dept, gender, boarding]() {
        return DbManager::queryBackgroundFiltered(dbPath, keyword, QString(), dept, gender, boarding);
    }));
}

// 后台查询结果落地到人员表格
void MainWindow::fillPersonnelTable(const QVector<Student> &list)
{
    hidePhotoHoverPreview(); // 重建表格会销毁旧单元格，先清理悬停引用与延迟提示。
    const QSet<int> checkedIds = checkedStudentIds(m_table);
    const int activeId = currentStudentId(m_table);
    const bool sortingWasEnabled = m_table->isSortingEnabled();
    const int sortSection = m_table->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder sortOrder = m_table->horizontalHeader()->sortIndicatorOrder();
    // 关闭排序避免填充时行位置错乱
    m_table->setSortingEnabled(false);
    m_table->blockSignals(true);
    // 结果显示上限: 避免命中数千人时重建超大表格卡死界面
    const int MAX_ROWS = 2000;
    const int shown = qMin(list.size(), MAX_ROWS);
    m_table->setRowCount(shown);
    for (int i = 0; i < shown; ++i) {
        const Student &s = list[i];
        auto *chk = new QTableWidgetItem;
        chk->setCheckState(checkedIds.contains(s.id) ? Qt::Checked : Qt::Unchecked);
        chk->setFlags(chk->flags() | Qt::ItemIsUserCheckable);
        chk->setData(Qt::UserRole, s.id);
        m_table->setItem(i, 0, chk);
        QStringList cols = {s.cohort, s.department, s.className, s.name, s.gender, s.boarding, s.photoPath};
        for (int c = 0; c < cols.size(); ++c)
            m_table->setItem(i, c + 1, new QTableWidgetItem(cols[c]));
    }
    m_table->blockSignals(false);
    // 恢复用户当前排序；首次进入时默认按届数升序。
    if (sortingWasEnabled) {
        m_table->setSortingEnabled(true);
        m_table->sortItems(sortSection >= 0 ? sortSection : 1, sortOrder);
    }

    const int activeRow = rowForStudentId(m_table, activeId);
    if (activeRow >= 0) {
        m_table->setCurrentCell(activeRow, qMax(1, m_table->currentColumn()));
        m_table->scrollToItem(m_table->item(activeRow, 0));
    }

    updateStatus();
    updateSearchHint();
    if (list.size() > MAX_ROWS) {
        showTempStatus(QStringLiteral("匹配 %1 人, 仅显示前 %2 条, 请输入更精确的关键字")
                           .arg(list.size()).arg(MAX_ROWS));
    }
}

static bool isPureChinese(const QString &s)
{
    if (s.isEmpty()) return false;
    for (QChar ch : s) {
        // 中日韩统一表意文字 (常用汉字范围)
        ushort u = ch.unicode();
        bool cjk = (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3400 && u <= 0x4DBF)
                   || (u >= 0xF900 && u <= 0xFAFF);
        if (!cjk) return false;
    }
    return true;
}

static bool parseStudentRow(const QStringList &row, Student &out)
{
    if (row.size() < 2) return false;
    QString cohort, dept, className, name, gender, boarding;

    auto isIdentified = [&](const QString &c) {
        return c == gender || c == boarding || c == cohort || c == dept || c == className || c == name;
    };

    // 第一遍: 识别确定性高的字段
    for (const QString &cell : row) {
        QString c = cell.trimmed();
        if (c.isEmpty()) continue;

        if (gender.isEmpty() && (c == QStringLiteral("男") || c == QStringLiteral("女"))) {
            gender = c; continue;
        }
        if (boarding.isEmpty() && (c == QStringLiteral("走读") || c == QStringLiteral("住宿"))) {
            boarding = c; continue;
        }
        // 届数: 2-4位纯数字 (1位数字通常是序号, 不作为届数)
        if (cohort.isEmpty() && c.length() >= 2 && c.length() <= 4) {
            bool pureNum = true;
            for (QChar ch : c) if (!ch.isDigit()) { pureNum = false; break; }
            if (pureNum) { cohort = c; continue; }
        }
        if (dept.isEmpty() && c.length() > 2 &&
            (c.contains(QStringLiteral("部")) || c.contains(QStringLiteral("专业")) || c.contains(QStringLiteral("系")) || c.contains(QStringLiteral("学院")))) {
            dept = c; continue;
        }
        // 班级: 含"班"字 (不限长度)
        if (className.isEmpty() && c.contains(QStringLiteral("班"))) {
            className = c; continue;
        }
    }

    // 第二遍: 识别班级(数字开头且含字母/中文, 如 "23计1")
    for (const QString &cell : row) {
        QString c = cell.trimmed();
        if (c.isEmpty() || isIdentified(c)) continue;
        if (className.isEmpty() && c.length() >= 2 &&
            c[0].isDigit() && c.contains(QRegularExpression(QStringLiteral("[A-Za-z\\u4e00-\\u9fa5]")))) {
            className = c; continue;
        }
    }

    // 第三遍: 找姓名 (纯中文 2-6字, 优先 2-4字常见姓名)
    for (int pass = 0; pass < 2 && name.isEmpty(); ++pass) {
        int minLen = 2;
        int maxLen = (pass == 0) ? 4 : 6;
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c)) continue;
            if (name.isEmpty() && c.length() >= minLen && c.length() <= maxLen && isPureChinese(c)) {
                name = c; break;
            }
        }
    }

    // fallback: 姓名仍为空, 取剩余未识别中第一个非纯数字非"走读/住宿/男/女"的字段
    if (name.isEmpty()) {
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c)) continue;
            // 排除纯数字 (可能是届数/序号)
            bool pureNum = !c.isEmpty();
            for (QChar ch : c) if (!ch.isDigit()) { pureNum = false; break; }
            if (pureNum) continue;
            name = c; break;
        }
    }

    // fallback: 班级仍为空
    if (className.isEmpty()) {
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c) || c == name) continue;
            // 跳过纯中文 2-4 字(大概率是姓名)
            if (isPureChinese(c) && c.length() >= 2 && c.length() <= 4 && c != name) continue;
            bool pureNum = !c.isEmpty();
            for (QChar ch : c) if (!ch.isDigit()) { pureNum = false; break; }
            if (pureNum) continue;
            className = c; break;
        }
    }

    // fallback: 专业部仍为空
    if (dept.isEmpty()) {
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c) || c == name || c == className) continue;
            dept = c; break;
        }
    }

    if (name.isEmpty()) return false;
    out.cohort = cohort;
    out.department = dept;
    out.className = className;
    out.name = name;
    out.gender = gender;
    out.boarding = boarding;
    return true;
}

// 按表头列名精确映射: 把第一行表头解析成 字段名->列索引 的映射, 后续数据行直接按列取值
struct HeaderMap {
    int colCohort = -1;   // 届数
    int colDept = -1;     // 专业部
    int colClass = -1;    // 班级
    int colName = -1;     // 姓名 (必须有)
    int colGender = -1;   // 性别
    int colBoarding = -1; // 走读/住宿
    QVector<int> extraCols;    // 未映射到标准字段的额外列索引
    QStringList extraNames;    // 额外列名(表头, 即动态字段名)
    bool valid = false;
};

static int matchHeaderCol(const QStringList &header, std::initializer_list<const wchar_t *> keywords)
{
    for (int i = 0; i < header.size(); ++i) {
        QString h = header[i].trimmed();
        if (h.isEmpty()) continue;
        for (const wchar_t *kw : keywords) {
            if (h.contains(QString::fromWCharArray(kw)))
                return i;
        }
    }
    return -1;
}

static HeaderMap buildHeaderMap(const QStringList &header)
{
    HeaderMap m;
    m.colCohort   = matchHeaderCol(header, {L"届数", L"年级", L"届"});
    m.colDept     = matchHeaderCol(header, {L"专业部", L"专业", L"部", L"院系", L"系", L"学院"});
    m.colClass    = matchHeaderCol(header, {L"班级", L"班"});
    m.colName     = matchHeaderCol(header, {L"姓名", L"名字", L"学生"});
    m.colGender   = matchHeaderCol(header, {L"性别"});
    m.colBoarding = matchHeaderCol(header, {L"走读", L"住宿", L"寄宿", L"住校", L"类型"});
    if (m.colName >= 0) m.valid = true; // 只要姓名列找到了就认为是标准表头

    // 收集未映射到标准字段的列 -> 动态额外字段(如 学号/电话/民族等), 可参与关键字搜索
    QSet<int> used = { m.colCohort, m.colDept, m.colClass, m.colName, m.colGender, m.colBoarding };
    for (int i = 0; i < header.size(); ++i) {
        if (used.contains(i)) continue;
        QString h = header[i].trimmed();
        if (h.isEmpty()) continue;
        m.extraCols.append(i);
        m.extraNames.append(h);
    }
    return m;
}

static bool parseStudentByHeader(const QStringList &row, const HeaderMap &hm, Student &out)
{
    auto cellAt = [&](int idx) -> QString {
        return (idx >= 0 && idx < row.size()) ? row[idx].trimmed() : QString();
    };
    QString name = cellAt(hm.colName);
    if (name.isEmpty()) return false;
    out.name = name;
    out.cohort = cellAt(hm.colCohort);
    out.department = cellAt(hm.colDept);
    out.className = cellAt(hm.colClass);
    out.gender = cellAt(hm.colGender);
    out.boarding = cellAt(hm.colBoarding);
    // 走读住宿列可能写成"走读/住宿"(一整列合并标题), 再精确判断单元格值
    if (!out.boarding.isEmpty()) {
        if (out.boarding.contains(QStringLiteral("走读")) && !out.boarding.contains(QStringLiteral("住宿")))
            out.boarding = QStringLiteral("走读");
        else if (out.boarding.contains(QStringLiteral("住宿")) && !out.boarding.contains(QStringLiteral("走读")))
            out.boarding = QStringLiteral("住宿");
    }
    if (!out.gender.isEmpty()) {
        if (out.gender.contains(QStringLiteral("男")) && !out.gender.contains(QStringLiteral("女")))
            out.gender = QStringLiteral("男");
        else if (out.gender.contains(QStringLiteral("女")))
            out.gender = QStringLiteral("女");
    }
    // 额外字段: 未映射到标准列的表头列, 按列名存入 extras
    for (int i = 0; i < hm.extraCols.size(); ++i) {
        QString v = cellAt(hm.extraCols[i]);
        if (!v.isEmpty())
            out.extras.insert(hm.extraNames[i], v);
    }
    return true;
}

// ========== CSV 解析 (纯文本零依赖, 兼容性 100%) ==========
// 解析一个带引号的 CSV 行, 支持 "" 转义双引号, 支持单元格内换行
static QStringList parseCsvLine(const QString &text, int &pos)
{
    QStringList out;
    QString field;
    bool inQuote = false;
    while (pos < text.size()) {
        QChar ch = text[pos];
        if (inQuote) {
            if (ch == L'"') {
                if (pos + 1 < text.size() && text[pos + 1] == L'"') {
                    // "" 转义为单个 "
                    field.append(L'"');
                    pos += 2;
                    continue;
                }
                inQuote = false;
                ++pos;
                continue;
            }
            field.append(ch);
            ++pos;
            continue;
        }
        // not in quote
        if (ch == L'"') {
            inQuote = true;
            ++pos;
            continue;
        }
        if (ch == L',') {
            out.append(field);
            field.clear();
            ++pos;
            continue;
        }
        if (ch == L'\r' || ch == L'\n') {
            break;
        }
        field.append(ch);
        ++pos;
    }
    out.append(field);
    // 跳到下一行开头
    while (pos < text.size() && (text[pos] == L'\r' || text[pos] == L'\n')) ++pos;
    return out;
}

static QVector<QStringList> readCsv(const QString &filePath)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray raw = f.readAll();
    f.close();
    QString text;
    // 自动检测编码: 带 BOM 用 BOM 指示, 否则尝试 UTF-8, 失败则 GBK
    if (raw.startsWith("\xEF\xBB\xBF")) {
        text = QString::fromUtf8(raw.constData() + 3, raw.size() - 3);
    } else if (raw.startsWith("\xFF\xFE")) {
        text = QString::fromUtf16(reinterpret_cast<const char16_t*>(raw.constData() + 2),
                                  (raw.size() - 2) / 2);
    } else {
        // 先按 UTF-8 解码
        text = QString::fromUtf8(raw);
        // 如果存在大量 replacement char, 当作 GBK (用系统本地 8 位代码页)
        int bad = 0;
        for (QChar c : text) if (c.unicode() == 0xFFFD) ++bad;
        if (bad > text.size() / 10) {
            text = QString::fromLocal8Bit(raw); // Windows 中文系统: GBK
        }
    }
    QVector<QStringList> rows;
    int pos = 0;
    while (pos < text.size()) {
        QStringList line = parseCsvLine(text, pos);
        // 裁剪末尾空列
        while (!line.isEmpty() && line.last().trimmed().isEmpty()) line.removeLast();
        if (!line.isEmpty()) rows.append(line);
    }
    return rows;
}

enum class RosterMatchMode { MatchOnly, ImportDirectly, MatchAndKeep, Cancelled };

static RosterMatchMode chooseRosterMatchMode(QWidget *parent, int pendingCount)
{
    QMessageBox box(QMessageBox::Question, QStringLiteral("选择花名册匹配方式"),
                    QStringLiteral("花名册暂存区现有 %1 人，请选择本次导入数据的处理方式。")
                        .arg(pendingCount), QMessageBox::NoButton, parent);
    auto *matchOnly = box.addButton(QStringLiteral("仅匹配花名册"), QMessageBox::AcceptRole);
    matchOnly->setToolTip(QStringLiteral("只补全匹配成功的暂存人员并放入待分发；导入文件中的多余人员直接舍弃"));
    auto *direct = box.addButton(QStringLiteral("不匹配导入数据"), QMessageBox::ActionRole);
    direct->setToolTip(QStringLiteral("不读取暂存区，直接导入本次文件中的人员"));
    auto *matchKeep = box.addButton(QStringLiteral("匹配并保留未匹配项"), QMessageBox::YesRole);
    matchKeep->setToolTip(QStringLiteral("匹配人员进入待分发，同时把导入文件中的其他人员加入正式库"));
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == matchOnly) return RosterMatchMode::MatchOnly;
    if (box.clickedButton() == direct) return RosterMatchMode::ImportDirectly;
    if (box.clickedButton() == matchKeep) return RosterMatchMode::MatchAndKeep;
    return RosterMatchMode::Cancelled;
}

void MainWindow::onImport()
{
    QString filter = QStringLiteral("表格文件 (*.xlsx *.csv);;Excel 文件 (*.xlsx);;CSV 文本 (*.csv)");
    QString f = QFileDialog::getOpenFileName(this, QStringLiteral("选择导入文件"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        filter);
    if (f.isEmpty()) return;
    QFileInfo fi(f);
    QString ext = fi.suffix().toLower();

    QVector<QStringList> rows;
    QString err;
    if (ext == QStringLiteral("csv")) {
        rows = readCsv(f);
        if (rows.isEmpty()) err = QStringLiteral("CSV 文件为空, 或读取失败。\n\n提示: 请用 Excel/WPS 打开后\"另存为 CSV UTF-8(逗号分隔)\"。");
    } else {
        rows = XlsxReader::read(f, &err);
    }
    if (rows.isEmpty()) {
        QString msg;
        if (!err.isEmpty()) {
            msg = QStringLiteral("文件解析结果为空:\n\n%1\n\n").arg(err);
        } else {
            msg = QStringLiteral("文件为空或无法解析。\n\n");
        }
        msg += QStringLiteral("=== 最快解决方法（推荐 CSV 路线, 1 分钟搞定） ===\n\n");
        msg += QStringLiteral(" 1. 用 Excel 或 WPS 打开你的表格 (走读住宿.xlsx);\n");
        msg += QStringLiteral(" 2. 菜单: 文件 → 另存为 → 选择格式 \"CSV UTF-8(逗号分隔)(*.csv)\";\n");
        msg += QStringLiteral("    (如果没有这个选项就选 \"CSV(逗号分隔)\", 编码无所谓, 程序自动识别)\n");
        msg += QStringLiteral(" 3. 回到本程序, 点\"导入Excel\", 文件类型下拉选 \"CSV 文本(*.csv)\";\n");
        msg += QStringLiteral(" 4. 选择你刚另存的 .csv 文件 → 打开 → 导入成功。\n\n");
        msg += QStringLiteral("CSV 是纯文本格式, 没有任何 xlsx 兼容问题, 100% 能识别。\n");
        msg += QStringLiteral("之后你也可以用\"生成模板\"→选\"CSV 模板 (推荐)\"→直接填完就导入。");
        QMessageBox::warning(this, QStringLiteral("导入失败"), msg);
        return;
    }

    // ========== 解析层异常检测: 列数严重不足时, 不阻断, 把诊断信息附加到后续失败提示 ==========
    int maxCols = 0;
    for (const auto &r : rows) maxCols = qMax(maxCols, r.size());
    QString parsingDiagnosis;
    if (ext != QStringLiteral("csv") && (rows.size() >= 20 || maxCols <= 2 || !err.isEmpty())) {
        QStringList lines;
        if (maxCols <= 2 && rows.size() >= 10)
            lines << QStringLiteral("【注意】检测到 xlsx 解析异常: 共 %1 行, 但最大列数仅 %2 列 (正常应≥6列)。这是解析器未正确读取 xlsx 单元格结构的典型特征。")
                       .arg(rows.size()).arg(maxCols);
        if (!err.isEmpty())
            lines << err;
        parsingDiagnosis = lines.join(QStringLiteral("\n"));
    }

    // ========== 两种解析模式 ==========
    // 先判断第一行是否为标准表头 (走读住宿.xlsx 形式: 届数|专业部|班级|姓名|性别|走读/住宿)
    HeaderMap hm;
    int startRow = 0;
    if (!rows.isEmpty()) {
        hm = buildHeaderMap(rows.first());
        if (hm.valid) startRow = 1;
    }

    QVector<Student> list;
    for (int i = startRow; i < rows.size(); ++i) {
        const QStringList &row = rows[i];
        if (row.isEmpty()) continue;
        Student s;
        bool ok = false;
        if (hm.valid) {
            // 模式A: 按表头精确映射 (优先, 对应"桌面走读住宿.xlsx"这种标准表头形式)
            ok = parseStudentByHeader(row, hm, s);
        }
        if (!ok) {
            // 模式B: fallback 模糊识别 (无表头或自定义格式)
            ok = parseStudentRow(row, s);
        }
        if (ok) list.append(s);
    }
    if (list.isEmpty()) {
        QString diag = QStringLiteral("未识别到任何学生数据。\n\n诊断信息:\n文件共 %1 行, 列数最多 %2 列, 表头模式=%3\n")
                           .arg(rows.size()).arg(maxCols).arg(hm.valid ? QStringLiteral("表头映射") : QStringLiteral("模糊识别"));
        diag += QStringLiteral("\n--- 前 5 行原始内容 ---\n");
        for (int i = 0; i < qMin(5, rows.size()); ++i) {
            diag += QStringLiteral("行%1: ").arg(i + 1);
            const QStringList &r = rows[i];
            if (r.isEmpty()) { diag += QStringLiteral("[空行]\n"); continue; }
            QStringList parts;
            for (int j = 0; j < r.size(); ++j) {
                QString v = r[j];
                if (v.isEmpty()) v = QStringLiteral("(空)");
                else if (v.length() > 16) v = v.left(16) + QStringLiteral("…");
                parts.append(QStringLiteral("[%1]%2").arg(j).arg(v));
            }
            diag += parts.join(" ");
            diag += QStringLiteral("\n");
        }
        if (hm.valid) {
            diag += QStringLiteral("\n表头映射结果:\n");
            auto showCol = [](int c){ return c < 0 ? QStringLiteral("未匹配") : QString::number(c); };
            diag += QStringLiteral(" 届数@列%1  专业部@列%2  班级@列%3  姓名@列%4  性别@列%5  走读住宿@列%6\n")
                       .arg(showCol(hm.colCohort)).arg(showCol(hm.colDept)).arg(showCol(hm.colClass))
                       .arg(showCol(hm.colName)).arg(showCol(hm.colGender)).arg(showCol(hm.colBoarding));
        }
        diag += QStringLiteral("\n操作建议:\n");
        diag += QStringLiteral(" 最稳妥: 点\"生成模板\"→按列复制粘贴到模板→再导入(只需2分钟)。");
        if (!parsingDiagnosis.isEmpty()) {
            diag.prepend(QStringLiteral("========= XLSX 解析诊断 (开发者定位用) =========\n%1\n=============================================\n\n")
                              .arg(parsingDiagnosis));
        }
        QMessageBox::warning(this, QStringLiteral("导入失败"), diag);
        logOperation(QStringLiteral("导入Excel失败"),
                     QStringLiteral("文件=%1 行数=%2 未识别").arg(QFileInfo(f).fileName()).arg(rows.size()));
        return;
    }

    RosterStaging staging;
    RosterReconciliation reconciliation;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    RosterMatchMode matchMode = RosterMatchMode::MatchAndKeep;
    const int pendingRosterCount = stagingReady ? staging.all().size() : 0;
    if (pendingRosterCount > 0) matchMode = chooseRosterMatchMode(this, pendingRosterCount);
    if (matchMode == RosterMatchMode::Cancelled) return;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly)
        reconciliation = staging.reconcile(list);
    else
        reconciliation.formalStudents = list;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly
        && !staging.applyReconciliation(reconciliation, f)) {
        QMessageBox::critical(this, QStringLiteral("导入失败"),
                              QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
        return;
    }
    // 匹配成功项只进入“待分发”；仅“匹配并保留未匹配项”会把多余数据直接写入正式库。
    if (matchMode == RosterMatchMode::MatchOnly)
        reconciliation.formalStudents.clear();
    else if (matchMode == RosterMatchMode::MatchAndKeep)
        reconciliation.formalStudents = reconciliation.unmatchedStudents;
    const int n = m_db.batchInsert(reconciliation.formalStudents);
    if (n != reconciliation.formalStudents.size()) {
        QMessageBox::critical(this, QStringLiteral("导入失败"),
                              QStringLiteral("写入正式数据库失败：%1").arg(m_db.lastError()));
        return;
    }
    onRefresh();
    refreshFilters();
    updateSearchHint(); // 动态刷新搜索提示(检测到新额外字段时)
    logOperation(QStringLiteral("导入Excel"),
                 QStringLiteral("文件=%1 导入=%2 总数=%3 模式=%4")
                     .arg(QFileInfo(f).fileName()).arg(n).arg(m_db.count())
                     .arg(hm.valid ? QStringLiteral("表头映射") : QStringLiteral("模糊识别")));
    QString msg = QStringLiteral("共 %1 行, 成功导入 %2 名学生").arg(rows.size() - startRow).arg(n);
    if (reconciliation.resolvedStudents > 0)
        msg += QStringLiteral("\n其中 %1 名花名册人员已补全住宿信息并进入“待分发”，请在花名册人员暂存中确认加入正式库；性别采用花名册数据。")
                   .arg(reconciliation.resolvedStudents);
    if (reconciliation.incompleteMatches > 0)
        msg += QStringLiteral("\n%1 名匹配人员缺少有效的住宿信息，仍保留在花名册暂存库中。")
                   .arg(reconciliation.incompleteMatches);
    if (reconciliation.ignoredReadyStudents > 0)
        msg += QStringLiteral("\n已跳过 %1 名处于“待分发”的人员，未改动其现有信息。")
                   .arg(reconciliation.ignoredReadyStudents);
    const int malformedRows = qMax(0, rows.size() - startRow - list.size());
    if (malformedRows > 0)
        msg += QStringLiteral("\n(%1 行被跳过: 姓名为空或整行数据异常)").arg(malformedRows);
    if (hm.valid && !hm.extraNames.isEmpty()) {
        msg += QStringLiteral("\n\n检测到额外字段: %1\n已自动纳入关键字搜索(输入该字段内容即可定位学生)。")
                   .arg(hm.extraNames.join(QStringLiteral("、")));
    }
    QMessageBox::information(this, QStringLiteral("导入成功"), msg);
}

void MainWindow::onImportAccessControl()
{
    const QString filePath = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择门禁人员数据"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStringLiteral("Excel 文件 (*.xlsx)"));
    if (filePath.isEmpty()) return;

    QString readError;
    const QVector<QStringList> rows = XlsxReader::read(filePath, &readError);
    if (rows.isEmpty()) {
        const QString detail = readError.isEmpty() ? QStringLiteral("文件为空或无法解析。") : readError;
        QMessageBox::warning(this, QStringLiteral("导入门禁数据失败"), detail);
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 读取失败=%2")
                         .arg(QFileInfo(filePath).fileName(), detail));
        return;
    }

    const AccessControlImportResult parsed = parseAccessControlRows(rows);
    if (!parsed.error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入门禁数据失败"), parsed.error);
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 原因=%2")
                         .arg(QFileInfo(filePath).fileName(), parsed.error));
        return;
    }
    if (parsed.students.isEmpty()) {
        const QString message = QStringLiteral(
            "没有识别到可导入的学生。\n\n已检查 %1 条记录，其中 %2 条为非学生，%3 条学生记录格式不完整。")
                                    .arg(parsed.sourceRows)
                                    .arg(parsed.skippedNonStudents)
                                    .arg(parsed.skippedInvalidStudents);
        QMessageBox::warning(this, QStringLiteral("导入门禁数据失败"), message);
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 学生=0 非学生=%2 无效学生=%3")
                         .arg(QFileInfo(filePath).fileName())
                         .arg(parsed.skippedNonStudents)
                         .arg(parsed.skippedInvalidStudents));
        return;
    }

    RosterStaging staging;
    RosterReconciliation reconciliation;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    RosterMatchMode matchMode = RosterMatchMode::MatchAndKeep;
    const int pendingRosterCount = stagingReady ? staging.all().size() : 0;
    if (pendingRosterCount > 0) matchMode = chooseRosterMatchMode(this, pendingRosterCount);
    if (matchMode == RosterMatchMode::Cancelled) return;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly)
        reconciliation = staging.reconcile(parsed.students);
    else
        reconciliation.formalStudents = parsed.students;
    if (stagingReady && matchMode != RosterMatchMode::ImportDirectly
        && !staging.applyReconciliation(reconciliation, filePath)) {
        QMessageBox::critical(this, QStringLiteral("导入门禁数据失败"),
                              QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
        return;
    }
    if (matchMode == RosterMatchMode::MatchOnly)
        reconciliation.formalStudents.clear();
    else if (matchMode == RosterMatchMode::MatchAndKeep)
        reconciliation.formalStudents = reconciliation.unmatchedStudents;
    const int inserted = m_db.batchInsert(reconciliation.formalStudents);
    if (inserted != reconciliation.formalStudents.size()) {
        QMessageBox::critical(this, QStringLiteral("导入门禁数据失败"),
                              QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
        logOperation(QStringLiteral("导入门禁数据失败"),
                     QStringLiteral("文件=%1 数据库错误=%2")
                         .arg(QFileInfo(filePath).fileName(), m_db.lastError()));
        return;
    }
    onRefresh();
    refreshFilters();
    updateSearchHint();
    QString message = QStringLiteral(
        "成功导入 %1 名学生。\n\n已自动排除 %2 条教师、后勤等非学生记录；另有 %3 条学生记录因组织路径或必填字段不完整而跳过。\n人员编号已保留，可用于搜索。")
                                .arg(inserted)
                                .arg(parsed.skippedNonStudents)
                                .arg(parsed.skippedInvalidStudents);
    if (reconciliation.resolvedStudents > 0)
        message += QStringLiteral("\n\n其中 %1 名花名册人员已补全住宿信息并进入“待分发”；请在花名册人员暂存中人工确认后加入正式库。性别采用花名册数据，照片允许为空。")
                       .arg(reconciliation.resolvedStudents);
    if (reconciliation.incompleteMatches > 0)
        message += QStringLiteral("\n%1 名匹配人员仍缺少有效住宿信息，继续保留在暂存库。")
                       .arg(reconciliation.incompleteMatches);
    if (reconciliation.ignoredReadyStudents > 0)
        message += QStringLiteral("\n已跳过 %1 名处于“待分发”的人员，未改动其现有信息。")
                       .arg(reconciliation.ignoredReadyStudents);
    QMessageBox::information(this, QStringLiteral("导入门禁数据完成"), message);
    logOperation(QStringLiteral("导入门禁数据"),
                 QStringLiteral("文件=%1 导入学生=%2 排除非学生=%3 无效学生=%4")
                     .arg(QFileInfo(filePath).fileName())
                     .arg(inserted)
                     .arg(parsed.skippedNonStudents)
                     .arg(parsed.skippedInvalidStudents));
}

namespace {

QString rosterDefaultDirectory()
{
    const QString besideExe = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("resources/花名册"));
    if (QDir(besideExe).exists()) return besideExe;
    const QString source = QDir(QCoreApplication::applicationDirPath())
                               .filePath(QStringLiteral("../resources/花名册"));
    return QDir(source).exists() ? QDir(source).absolutePath()
                                 : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString formalIdentity(const Student &student)
{
    QString cohort = student.cohort.trimmed();
    cohort.remove(QRegularExpression(QStringLiteral("[届级年]$")));
    QString className = student.className.trimmed();
    if (!cohort.isEmpty() && className.startsWith(cohort)) className.remove(0, cohort.size());
    return cohort + QChar(0x1f) + className
           + QChar(0x1f) + student.name.trimmed();
}

} // namespace

void MainWindow::onImportRoster()
{
    RosterStaging staging;
    const QString stagingPath = QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db"));
    if (!staging.open(stagingPath)) {
        QMessageBox::critical(this, QStringLiteral("花名册暂存库"),
                              QStringLiteral("无法打开暂存数据库：%1").arg(staging.lastError()));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("花名册人员暂存"));
    dialog.resize(980, 620);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(&dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *stagingTabs = new QTabWidget(&dialog);
    auto createStagingTable = [&]() {
        auto *table = new QTableWidget(stagingTabs);
        preserveTableStatusOnSelection(table);
        table->setColumnCount(10);
        table->setHorizontalHeaderLabels({QStringLiteral("届数"), QStringLiteral("专业部"),
                                          QStringLiteral("班级"), QStringLiteral("姓名"),
                                          QStringLiteral("性别"), QStringLiteral("走读/住宿"),
                                          QStringLiteral("照片"), QStringLiteral("花名册来源"),
                                          QStringLiteral("补全来源"), QStringLiteral("更新时间")});
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        const int widths[] = {62, 130, 130, 92, 54, 88, 150, 150, 150, 145};
        for (int column = 0; column < 10; ++column) table->setColumnWidth(column, widths[column]);
        return table;
    };
    auto *pendingTable = createStagingTable();
    auto *readyTable = createStagingTable();
    stagingTabs->addTab(pendingTable, QStringLiteral("待补全"));
    stagingTabs->addTab(readyTable, QStringLiteral("待分发"));
    layout->addWidget(stagingTabs, 1);
    auto *workflowButtons = new QHBoxLayout;
    auto *buttons = new QHBoxLayout;
    auto *importButton = new QPushButton(QStringLiteral("导入花名册…"), &dialog);
    auto *matchAccessButton = new QPushButton(QStringLiteral("导入门禁并匹配…"), &dialog);
    auto *matchExcelButton = new QPushButton(QStringLiteral("导入表格并匹配…"), &dialog);
    auto *matchPhotosButton = new QPushButton(QStringLiteral("导入照片并匹配…"), &dialog);
    auto *deleteButton = new QPushButton(QStringLiteral("删除选中"), &dialog);
    auto *distributeButton = new QPushButton(QStringLiteral("将选中人员加入正式库"), &dialog);
    auto *distributeAllButton = new QPushButton(QStringLiteral("分发全部就绪人员"), &dialog);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    workflowButtons->addWidget(importButton);
    workflowButtons->addWidget(matchAccessButton);
    workflowButtons->addWidget(matchExcelButton);
    workflowButtons->addWidget(matchPhotosButton);
    workflowButtons->addStretch();
    buttons->addWidget(deleteButton);
    buttons->addStretch();
    buttons->addWidget(distributeButton);
    buttons->addWidget(distributeAllButton);
    buttons->addWidget(closeButton);
    layout->addLayout(workflowButtons);
    layout->addLayout(buttons);

    auto reload = [&]() {
        const QVector<StagedRosterStudent> items = staging.all();
        QVector<StagedRosterStudent> pending;
        QVector<StagedRosterStudent> ready;
        for (const auto &item : items) (item.isReady() ? ready : pending).append(item);
        auto populate = [](QTableWidget *table, const QVector<StagedRosterStudent> &rows) {
            table->setRowCount(rows.size());
            for (int row = 0; row < rows.size(); ++row) {
                const auto &item = rows.at(row);
                const QString photo = item.student.photoPath.isEmpty()
                                          ? QStringLiteral("未关联")
                                          : QFileInfo(item.student.photoPath).fileName();
                const QString updated = item.matchedAt.isEmpty() ? item.importedAt : item.matchedAt;
                const QStringList values = {item.student.cohort, item.student.department,
                                            item.student.className, item.student.name,
                                            item.student.gender, item.student.boarding, photo,
                                            item.sourceFile, item.matchedSource, updated};
                for (int column = 0; column < values.size(); ++column) {
                    auto *cellItem = new QTableWidgetItem(values.at(column));
                    if (column == 0) cellItem->setData(Qt::UserRole, item.id);
                    if (column == 6 && !item.student.photoPath.isEmpty())
                        cellItem->setToolTip(item.student.photoPath);
                    table->setItem(row, column, cellItem);
                }
            }
        };
        populate(pendingTable, pending);
        populate(readyTable, ready);
        stagingTabs->setTabText(0, QStringLiteral("待补全 %1").arg(pending.size()));
        stagingTabs->setTabText(1, QStringLiteral("待分发 %1").arg(ready.size()));
        summary->setText(QStringLiteral("共暂存 %1 人 · 待补全 %2 人 · 待分发 %3 人。补全数据只进入待分发，由你确认后才写入正式人员库。")
                             .arg(items.size()).arg(pending.size()).arg(ready.size()));
        distributeButton->setEnabled(!ready.isEmpty());
        distributeAllButton->setEnabled(!ready.isEmpty());
    };
    reload();

    // 不在隐藏的 exec() 模态窗口后面继续打开文件选择器。Windows 会继续把隐藏窗口
    // 当作模态输入接收者，导致文件选择器/结果框关闭后整个进程看似“无法聚焦”。
    std::function<void()> deferredMatchingImport;
    connect(matchAccessButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImportAccessControl(); };
                dialog.accept();
            });
    connect(matchExcelButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImport(); };
                dialog.accept();
            });
    connect(matchPhotosButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImportPhotos(); };
                dialog.accept();
            });

    connect(importButton, &QPushButton::clicked, &dialog, [&]() {
        const QStringList files = QFileDialog::getOpenFileNames(
            &dialog, QStringLiteral("选择花名册（可多选）"), rosterDefaultDirectory(),
            QStringLiteral("Excel 花名册 (*.xlsx *.xls)"));
        if (files.isEmpty()) return;
        struct ParsedRosterFile {
            QString path;
            QVector<Student> students;
        };
        QVector<ParsedRosterFile> parsedFiles;
        QStringList failures;
        QProgressDialog parsingProgress(QStringLiteral("正在解析花名册…"), QStringLiteral("取消"),
                                        0, files.size(), &dialog);
        parsingProgress.setWindowTitle(QStringLiteral("导入花名册"));
        parsingProgress.setWindowModality(Qt::WindowModal);
        parsingProgress.setMinimumDuration(0);
        for (int fileIndex = 0; fileIndex < files.size(); ++fileIndex) {
            const QString file = files.at(fileIndex);
            parsingProgress.setLabelText(QStringLiteral("正在解析 %1\n%2 / %3")
                                             .arg(QFileInfo(file).fileName())
                                             .arg(fileIndex + 1).arg(files.size()));
            parsingProgress.setValue(fileIndex);
            QApplication::processEvents();
            if (parsingProgress.wasCanceled()) break;
            QString error;
            const QVector<XlsxSheet> sheets = XlsxReader::readAllSheets(file, &error);
            const RosterImportResult parsed = parseRosterSheets(sheets, QFileInfo(file).fileName());
            if (!parsed.error.isEmpty()) {
                failures.append(QStringLiteral("%1：%2").arg(QFileInfo(file).fileName(), parsed.error));
                continue;
            }
            parsedFiles.append({file, parsed.students});
        }
        parsingProgress.setValue(files.size());
        if (parsedFiles.isEmpty()) {
            QMessageBox::warning(&dialog, QStringLiteral("花名册导入失败"),
                                 failures.isEmpty() ? QStringLiteral("没有读取到可导入的人员。")
                                                    : failures.join(QLatin1Char('\n')));
            return;
        }

        // 先展示解析结果，再由用户按“届数 → 班级”选择本次导入范围。
        QMap<QString, QMap<QString, int>> groupCounts;
        QMap<QString, QString> groupLabels;
        for (const ParsedRosterFile &parsedFile : std::as_const(parsedFiles)) {
            for (const Student &student : parsedFile.students) {
                const QString key = student.cohort + QChar(0x1f) + student.department
                                    + QChar(0x1f) + student.className;
                ++groupCounts[student.cohort][key];
                groupLabels[key] = student.className + QStringLiteral(" · ") + student.department;
            }
        }
        QDialog selector(&dialog);
        selector.setWindowTitle(QStringLiteral("选择导入的届数与班级"));
        selector.resize(620, 620);
        auto *selectorLayout = new QVBoxLayout(&selector);
        auto *selectorHint = new QLabel(
            QStringLiteral("请选择本次需要导入的届数和班级。取消勾选届数会同时取消其全部班级。"),
            &selector);
        selectorHint->setWordWrap(true);
        selectorLayout->addWidget(selectorHint);
        auto *tree = new QTreeWidget(&selector);
        tree->setHeaderLabels({QStringLiteral("届数 / 班级"), QStringLiteral("人数")});
        tree->setRootIsDecorated(true);
        tree->setAlternatingRowColors(true);
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        for (auto cohortIt = groupCounts.cbegin(); cohortIt != groupCounts.cend(); ++cohortIt) {
            auto *cohortItem = new QTreeWidgetItem(tree);
            cohortItem->setText(0, cohortIt.key() + QStringLiteral("届"));
            cohortItem->setFlags(cohortItem->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
            cohortItem->setCheckState(0, Qt::Checked);
            int cohortCount = 0;
            for (auto classIt = cohortIt.value().cbegin(); classIt != cohortIt.value().cend(); ++classIt) {
                auto *classItem = new QTreeWidgetItem(cohortItem);
                classItem->setText(0, groupLabels.value(classIt.key()));
                classItem->setText(1, QString::number(classIt.value()));
                classItem->setData(0, Qt::UserRole, classIt.key());
                classItem->setFlags(classItem->flags() | Qt::ItemIsUserCheckable);
                classItem->setCheckState(0, Qt::Checked);
                cohortCount += classIt.value();
            }
            cohortItem->setText(1, QString::number(cohortCount));
            cohortItem->setExpanded(true);
        }
        selectorLayout->addWidget(tree, 1);
        auto *selectorActions = new QHBoxLayout;
        auto *selectAllButton = new QPushButton(QStringLiteral("全选"), &selector);
        auto *clearAllButton = new QPushButton(QStringLiteral("清空"), &selector);
        selectorActions->addWidget(selectAllButton);
        selectorActions->addWidget(clearAllButton);
        selectorActions->addStretch();
        auto *selectorButtons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &selector);
        selectorButtons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("导入选中班级"));
        selectorButtons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
        selectorActions->addWidget(selectorButtons);
        selectorLayout->addLayout(selectorActions);
        auto setAllChecked = [tree](Qt::CheckState state) {
            QSignalBlocker blocker(tree);
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                QTreeWidgetItem *cohortItem = tree->topLevelItem(i);
                cohortItem->setCheckState(0, state);
                for (int j = 0; j < cohortItem->childCount(); ++j)
                    cohortItem->child(j)->setCheckState(0, state);
            }
        };
        connect(selectAllButton, &QPushButton::clicked, &selector,
                [setAllChecked]() { setAllChecked(Qt::Checked); });
        connect(clearAllButton, &QPushButton::clicked, &selector,
                [setAllChecked]() { setAllChecked(Qt::Unchecked); });
        connect(selectorButtons, &QDialogButtonBox::accepted, &selector, &QDialog::accept);
        connect(selectorButtons, &QDialogButtonBox::rejected, &selector, &QDialog::reject);
        if (selector.exec() != QDialog::Accepted) return;

        QSet<QString> selectedGroups;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            const QTreeWidgetItem *cohortItem = tree->topLevelItem(i);
            for (int j = 0; j < cohortItem->childCount(); ++j) {
                const QTreeWidgetItem *classItem = cohortItem->child(j);
                if (classItem->checkState(0) == Qt::Checked)
                    selectedGroups.insert(classItem->data(0, Qt::UserRole).toString());
            }
        }
        if (selectedGroups.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("未导入"),
                                     QStringLiteral("没有选择任何届数或班级，本次未写入暂存库。"));
            return;
        }

        int imported = 0;
        int workbooks = 0;
        QProgressDialog writingProgress(QStringLiteral("正在写入选中人员…"), QStringLiteral("取消"),
                                        0, parsedFiles.size(), &dialog);
        writingProgress.setWindowTitle(QStringLiteral("导入花名册"));
        writingProgress.setWindowModality(Qt::WindowModal);
        writingProgress.setMinimumDuration(0);
        for (int fileIndex = 0; fileIndex < parsedFiles.size(); ++fileIndex) {
            const ParsedRosterFile &parsedFile = parsedFiles.at(fileIndex);
            writingProgress.setLabelText(QStringLiteral("正在写入 %1\n%2 / %3")
                                             .arg(QFileInfo(parsedFile.path).fileName())
                                             .arg(fileIndex + 1).arg(parsedFiles.size()));
            writingProgress.setValue(fileIndex);
            QApplication::processEvents();
            if (writingProgress.wasCanceled()) break;
            QVector<Student> selectedStudents;
            for (const Student &student : parsedFile.students) {
                const QString key = student.cohort + QChar(0x1f) + student.department
                                    + QChar(0x1f) + student.className;
                if (selectedGroups.contains(key)) selectedStudents.append(student);
            }
            if (selectedStudents.isEmpty()) continue;
            const int count = staging.upsert(selectedStudents, parsedFile.path);
            if (count != selectedStudents.size()) {
                failures.append(QStringLiteral("%1：写入暂存库失败（%2）")
                                    .arg(QFileInfo(parsedFile.path).fileName(), staging.lastError()));
                continue;
            }
            imported += count;
            ++workbooks;
        }
        writingProgress.setValue(parsedFiles.size());
        reload();
        QString message = QStringLiteral("已从 %1 个花名册导入 %2 个选中班级，共暂存 %3 名学生。重复人员已更新，不会重复新增。")
                              .arg(workbooks).arg(selectedGroups.size()).arg(imported);
        if (!failures.isEmpty()) message += QStringLiteral("\n\n未导入：\n%1").arg(failures.join(QLatin1Char('\n')));
        QMessageBox::information(&dialog, QStringLiteral("花名册导入完成"), message);
        logOperation(QStringLiteral("花名册人员导入"),
                     QStringLiteral("工作簿=%1 暂存=%2 失败=%3")
                         .arg(workbooks).arg(imported).arg(failures.size()));
    });
    connect(deleteButton, &QPushButton::clicked, &dialog, [&]() {
        QVector<int> ids;
        QTableWidget *table = stagingTabs->currentIndex() == 1 ? readyTable : pendingTable;
        const QModelIndexList rows = table->selectionModel()->selectedRows();
        for (const QModelIndex &index : rows)
            ids.append(table->item(index.row(), 0)->data(Qt::UserRole).toInt());
        if (ids.isEmpty()) return;
        if (QMessageBox::question(&dialog, QStringLiteral("删除暂存人员"),
                                  QStringLiteral("确定从暂存库删除选中的 %1 人吗？").arg(ids.size()))
            != QMessageBox::Yes) return;
        if (!staging.removeIds(ids))
            QMessageBox::warning(&dialog, QStringLiteral("删除失败"), staging.lastError());
        reload();
    });
    auto distribute = [&](bool allReady) {
        QVector<int> requestedIds;
        if (allReady) {
            for (int row = 0; row < readyTable->rowCount(); ++row)
                requestedIds.append(readyTable->item(row, 0)->data(Qt::UserRole).toInt());
        } else {
            const QModelIndexList rows = readyTable->selectionModel()->selectedRows();
            for (const QModelIndex &index : rows)
                requestedIds.append(readyTable->item(index.row(), 0)->data(Qt::UserRole).toInt());
        }
        if (requestedIds.isEmpty()) {
            stagingTabs->setCurrentIndex(1);
            QMessageBox::information(&dialog, QStringLiteral("待分发"),
                                     QStringLiteral("请先在“待分发”中选择需要加入正式库的人员。"));
            return;
        }
        const QSet<int> requested(requestedIds.cbegin(), requestedIds.cend());
        QVector<Student> students;
        QVector<int> distributedIds;
        QSet<QString> existing;
        for (const Student &student : m_db.getAll()) existing.insert(formalIdentity(student));
        int duplicateCount = 0;
        for (const StagedRosterStudent &item : staging.all()) {
            if (!requested.contains(item.id) || !item.isReady()) continue;
            if (existing.contains(formalIdentity(item.student))) {
                ++duplicateCount;
                continue;
            }
            students.append(item.student);
            distributedIds.append(item.id);
            existing.insert(formalIdentity(item.student));
        }
        if (students.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("无需分发"),
                                     duplicateCount > 0
                                         ? QStringLiteral("选中人员均已存在于正式库，暂存记录已保留供你核对。")
                                         : QStringLiteral("没有可分发的完整人员。"));
            return;
        }
        if (QMessageBox::question(&dialog, QStringLiteral("确认加入正式库"),
                                  QStringLiteral("将 %1 名已补全人员加入正式数据库？\n\n成功后，这些人员会从待分发列表移除。")
                                      .arg(students.size())) != QMessageBox::Yes) return;
        const int inserted = m_db.batchInsert(students);
        if (inserted != students.size()) {
            QMessageBox::critical(&dialog, QStringLiteral("分发失败"), m_db.lastError());
            return;
        }
        if (!staging.removeIds(distributedIds)) {
            QMessageBox::warning(&dialog, QStringLiteral("暂存库清理失败"), staging.lastError());
            return;
        }
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        reload();
        logOperation(QStringLiteral("分发花名册人员"), QStringLiteral("加入正式库=%1").arg(inserted));
        QString message = QStringLiteral("已将 %1 名人员加入正式库。" ).arg(inserted);
        if (duplicateCount > 0)
            message += QStringLiteral("\n另有 %1 名人员已存在于正式库，未重复加入。" ).arg(duplicateCount);
        QMessageBox::information(&dialog, QStringLiteral("分发完成"), message);
    };
    connect(distributeButton, &QPushButton::clicked, &dialog, [&]() { distribute(false); });
    connect(distributeAllButton, &QPushButton::clicked, &dialog, [&]() { distribute(true); });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
    if (deferredMatchingImport) {
        deferredMatchingImport();
        // 等导入流程及其消息框完全退出后再创建新的模态窗口，避免嵌套模态焦点链。
        QTimer::singleShot(0, this, [this] {
            raise();
            activateWindow();
            onImportRoster();
        });
    }
}

void MainWindow::onImportPhotos()
{
    QFileDialog folderDialog(this, QStringLiteral("选择一个或多个学生图片文件夹"),
                             QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    folderDialog.setFileMode(QFileDialog::Directory);
    folderDialog.setOption(QFileDialog::ShowDirsOnly, true);
    folderDialog.setOption(QFileDialog::DontResolveSymlinks, true);
    // Windows 原生目录选择器不支持多选，使用 Qt 选择器并为目录视图开启扩展选择。
    folderDialog.setOption(QFileDialog::DontUseNativeDialog, true);
    folderDialog.setLabelText(QFileDialog::Accept, QStringLiteral("导入所选文件夹"));
    for (QAbstractItemView *view : folderDialog.findChildren<QAbstractItemView *>())
        view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    if (folderDialog.exec() != QDialog::Accepted) return;
    const QStringList rootDirectories = folderDialog.selectedFiles();
    if (rootDirectories.isEmpty()) return;

    QVector<Student> allStudents = m_db.getAll();
    RosterStaging staging;
    QVector<StagedRosterStudent> stagedStudents;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    if (stagingReady) stagedStudents = staging.all();

    // 已经存在于正式库的同一人员不再作为第二候选，顺便从暂存库清理。
    QSet<QString> formalKeys;
    for (const Student &student : std::as_const(allStudents))
        formalKeys.insert(formalIdentity(student));
    for (const StagedRosterStudent &item : std::as_const(stagedStudents)) {
        // “待分发”是人工确认区，任何后续照片导入都不得再改写。
        if (item.isReady()) continue;
        if (formalKeys.contains(formalIdentity(item.student))) {
            continue;
        }
        Student candidate = item.student;
        candidate.id = -item.id; // 负数 ID 只在本次匹配计划中代表暂存库记录。
        allStudents.append(candidate);
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const PhotoImportPlan plan = buildPhotoImportPlan(allStudents, rootDirectories);
    QApplication::restoreOverrideCursor();
    if (!plan.error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入图片失败"), plan.error);
        return;
    }
    auto openReviewCache = [this, &allStudents, &plan]() {
        const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const PhotoReviewResult review = createPhotoReviewDirectory(allStudents, plan, cacheRoot);
        QApplication::restoreOverrideCursor();
        if (!review.error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("查看图片失败"), review.error);
        } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(review.directory))) {
            QMessageBox::warning(this, QStringLiteral("查看图片失败"),
                                 QStringLiteral("缓存已创建，但无法打开文件夹：\n%1")
                                     .arg(review.directory));
        } else {
            logOperation(QStringLiteral("查看导入图片"),
                         QStringLiteral("缓存目录=%1 已匹配=%2 未匹配=%3 跳过=%4")
                             .arg(review.directory)
                             .arg(review.matchedCopiedFiles)
                             .arg(review.unmatchedCopiedFiles)
                             .arg(review.skippedFiles));
        }
    };
    if (plan.photoPaths.isEmpty()) {
        QString message = QStringLiteral(
            "没有找到可关联的学生图片。\n\n已扫描 %1 张图片，未匹配 %2 张，班级或人员信息有歧义 %3 张。")
                              .arg(plan.imageFiles)
                              .arg(plan.unmatchedFiles)
                              .arg(plan.ambiguousFiles + plan.conflictingFiles);
        if (!plan.unmatchedExamples.isEmpty())
            message += QStringLiteral("\n\n未匹配示例：%1").arg(plan.unmatchedExamples.join(QStringLiteral("、")));
        QMessageBox completed(QMessageBox::Warning, QStringLiteral("导入图片"), message,
                              QMessageBox::NoButton, this);
        QPushButton *viewButton = nullptr;
        if (!plan.unmatchedPhotoPaths.isEmpty())
            viewButton = completed.addButton(QStringLiteral("查看"), QMessageBox::ActionRole);
        completed.addButton(QStringLiteral("关闭"), QMessageBox::AcceptRole);
        completed.exec();
        if (viewButton && completed.clickedButton() == viewButton) openReviewCache();
        return;
    }
    QMap<int, QString> formalPhotoPaths;
    QMap<int, QString> formalBoarding;
    QMap<int, Student> stagedUpdates;
    for (auto it = plan.photoPaths.cbegin(); it != plan.photoPaths.cend(); ++it) {
        if (it.key() > 0) {
            formalPhotoPaths.insert(it.key(), it.value());
            formalBoarding.insert(it.key(), plan.boardingByStudentId.value(it.key()));
            continue;
        }
        const int stagingId = -it.key();
        for (const StagedRosterStudent &item : std::as_const(stagedStudents)) {
            if (item.id != stagingId) continue;
            Student updated = item.student;
            const QString boarding = plan.boardingByStudentId.value(it.key()).trimmed();
            if (boarding == QStringLiteral("住宿") || boarding == QStringLiteral("走读"))
                updated.boarding = boarding;
            updated.photoPath = it.value();
            stagedUpdates.insert(stagingId, updated);
            break;
        }
    }
    if (!m_db.updatePhotoData(formalPhotoPaths, formalBoarding)) {
        QMessageBox::critical(this, QStringLiteral("导入图片失败"),
                              QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
        return;
    }
    if (stagingReady && !stagedUpdates.isEmpty()
        && !staging.updateStudents(stagedUpdates, rootDirectories.join(QStringLiteral("；")))) {
        QMessageBox::critical(this, QStringLiteral("导入图片失败"),
                              QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
        return;
    }

    onRefresh();
    refreshBadgeList();
    QString message = QStringLiteral(
        "已关联 %1 名学生的照片，其中 %2 名花名册暂存人员已更新；住宿信息完整者已进入“待分发”，不会自动写入正式库。\n\n共选择 %3 个来源文件夹，扫描图片 %4 张，匹配图片 %5 张，识别班级目录 %6 个，未匹配 %7 张，冲突或歧义 %8 张。")
                          .arg(plan.photoPaths.size())
                          .arg(stagedUpdates.size())
                          .arg(rootDirectories.size())
                          .arg(plan.imageFiles)
                          .arg(plan.matchedFiles)
                          .arg(plan.matchedClassFolders)
                          .arg(plan.unmatchedFiles)
                          .arg(plan.ambiguousFiles + plan.conflictingFiles);
    if (!plan.unmatchedExamples.isEmpty())
        message += QStringLiteral("\n\n未匹配示例：%1").arg(plan.unmatchedExamples.join(QStringLiteral("、")));
    QMessageBox completed(QMessageBox::Information, QStringLiteral("导入图片完成"), message,
                          QMessageBox::NoButton, this);
    auto *viewButton = completed.addButton(QStringLiteral("查看"), QMessageBox::ActionRole);
    completed.addButton(QStringLiteral("关闭"), QMessageBox::AcceptRole);
    completed.exec();
    if (completed.clickedButton() == viewButton) openReviewCache();
    logOperation(QStringLiteral("导入图片"),
                 QStringLiteral("目录=%1 关联学生=%2 扫描=%3 未匹配=%4 歧义=%5")
                     .arg(rootDirectories.join(QStringLiteral("；")))
                     .arg(plan.photoPaths.size())
                     .arg(plan.imageFiles)
                     .arg(plan.unmatchedFiles)
                     .arg(plan.ambiguousFiles + plan.conflictingFiles));
}

// ========== XLSX 模板生成 ==========
namespace {
    // Raw deflate 压缩 (ZIP 使用 raw deflate, 无 zlib 头尾)
    QByteArray deflateRaw(const QByteArray &data)
    {
        z_stream strm;
        memset(&strm, 0, sizeof(strm));
        if (deflateInit2(&strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                         -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
            return QByteArray();
        strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.constData()));
        strm.avail_in = data.size();
        QByteArray out;
        out.reserve(data.size() + 1024);
        char buf[16384];
        int rc = Z_OK;
        do {
            strm.next_out = reinterpret_cast<Bytef*>(buf);
            strm.avail_out = sizeof(buf);
            rc = deflate(&strm, Z_FINISH);
            out.append(buf, sizeof(buf) - strm.avail_out);
        } while (rc == Z_OK);
        deflateEnd(&strm);
        if (rc != Z_STREAM_END) return QByteArray();
        return out;
    }

    QString xmlEscape(const QString &s)
    {
        QString out;
        out.reserve(s.size());
        for (QChar c : s) {
            switch (c.unicode()) {
            case '<': out += QStringLiteral("&lt;"); break;
            case '>': out += QStringLiteral("&gt;"); break;
            case '&': out += QStringLiteral("&amp;"); break;
            case '"': out += QStringLiteral("&quot;"); break;
            default: out += c;
            }
        }
        return out;
    }

    inline void putLE16(QByteArray &ba, quint16 v)
    { ba.append(char(v & 0xFF)); ba.append(char((v >> 8) & 0xFF)); }
    inline void putLE32(QByteArray &ba, quint32 v)
    { ba.append(char(v & 0xFF)); ba.append(char((v >> 8) & 0xFF));
      ba.append(char((v >> 16) & 0xFF)); ba.append(char((v >> 24) & 0xFF)); }

    struct ZipEntry {
        QString name;
        QByteArray data;
    };

    QByteArray buildZip(const QVector<ZipEntry> &entries)
    {
        QByteArray zip;
        QByteArray centralDir;
        for (const auto &e : entries) {
            QByteArray comp = deflateRaw(e.data);
            bool useDeflate = !comp.isEmpty() && comp.size() < e.data.size();
            QByteArray fileData = useDeflate ? comp : e.data;
            quint16 compMethod = useDeflate ? 8 : 0;
            quint32 crc = crc32(0L, Z_NULL, 0);
            crc = crc32(crc, reinterpret_cast<const Bytef*>(e.data.constData()), e.data.size());
            QByteArray nameUtf8 = e.name.toUtf8();
            quint16 nameLen = quint16(nameUtf8.size());

            qint64 localOffset = zip.size();
            putLE32(zip, 0x04034b50);
            putLE16(zip, 20);
            putLE16(zip, 0);
            putLE16(zip, compMethod);
            putLE16(zip, 0);
            putLE16(zip, 0);
            putLE32(zip, crc);
            putLE32(zip, quint32(fileData.size()));
            putLE32(zip, quint32(e.data.size()));
            putLE16(zip, nameLen);
            putLE16(zip, 0);
            zip.append(nameUtf8);
            zip.append(fileData);

            putLE32(centralDir, 0x02014b50);
            putLE16(centralDir, 20);
            putLE16(centralDir, 20);
            putLE16(centralDir, 0);
            putLE16(centralDir, compMethod);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE32(centralDir, crc);
            putLE32(centralDir, quint32(fileData.size()));
            putLE32(centralDir, quint32(e.data.size()));
            putLE16(centralDir, nameLen);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE32(centralDir, 0);
            putLE32(centralDir, quint32(localOffset));
            centralDir.append(nameUtf8);
        }

        qint64 centralDirOffset = zip.size();
        quint16 numEntries = quint16(entries.size());
        zip.append(centralDir);
        putLE32(zip, 0x06054b50);
        putLE16(zip, 0);
        putLE16(zip, 0);
        putLE16(zip, numEntries);
        putLE16(zip, numEntries);
        putLE32(zip, quint32(centralDir.size()));
        putLE32(zip, quint32(centralDirOffset));
        putLE16(zip, 0);
        return zip;
    }

    QString colLetter(int col)
    {
        QString s;
        while (col > 0) {
            int rem = (col - 1) % 26;
            s.prepend(QChar('A' + rem));
            col = (col - 1) / 26;
        }
        return s;
    }

    QByteArray buildXlsx(const QVector<QStringList> &rows)
    {
        QString sheetXml = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
            "<sheetData>");
        for (int r = 0; r < rows.size(); ++r) {
            sheetXml += QStringLiteral("<row r=\"%1\">").arg(r + 1);
            const QStringList &row = rows[r];
            for (int c = 0; c < row.size(); ++c) {
                QString ref = colLetter(c + 1) + QString::number(r + 1);
                sheetXml += QStringLiteral("<c r=\"%1\" t=\"inlineStr\"><is><t").arg(ref);
                if (row[c].isEmpty() || row[c].startsWith(' ') || row[c].endsWith(' '))
                    sheetXml += QStringLiteral(" xml:space=\"preserve\"");
                sheetXml += QStringLiteral(">%1</t></is></c>").arg(xmlEscape(row[c]));
            }
            sheetXml += QStringLiteral("</row>");
        }
        sheetXml += QStringLiteral("</sheetData></worksheet>");

        QVector<ZipEntry> entries;
        auto addEntry = [&](const QString &name, const QString &content) {
            ZipEntry e;
            e.name = name;
            e.data = content.toUtf8();
            entries.append(e);
        };

        addEntry(QStringLiteral("[Content_Types].xml"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                                "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                                "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                                "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
                                "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
                                "</Types>"));
        addEntry(QStringLiteral("_rels/.rels"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                                "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
                                "</Relationships>"));
        addEntry(QStringLiteral("xl/workbook.xml"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
                                "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
                                "<sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets>"
                                "</workbook>"));
        addEntry(QStringLiteral("xl/_rels/workbook.xml.rels"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                                "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
                                "</Relationships>"));
        addEntry(QStringLiteral("xl/worksheets/sheet1.xml"), sheetXml);

        return buildZip(entries);
    }
}

void MainWindow::onGenerateTemplate()
{
    QStringList headers = {
        QStringLiteral("届数"), QStringLiteral("专业部"), QStringLiteral("班级"),
        QStringLiteral("姓名"), QStringLiteral("性别"), QStringLiteral("走读/住宿")
    };

    // 弹出选择: xlsx 或 csv (CSV 兼容性最好, 推荐)
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("选择模板格式"));
    auto *vl = new QVBoxLayout(&dlg);
    vl->addWidget(new QLabel(QStringLiteral(
        "推荐选择【CSV】格式 (兼容性 100%):\n"
        " • 在任何 Excel/WPS/记事本 中都能正常打开编辑\n"
        " • 导入程序时 100% 不会出现 xlsx 解析不出列的问题\n\n"
        "XLSX 格式仅用于需要美观样式或发送给他人使用时。")));
    auto *btnCsv = new QPushButton(QStringLiteral("生成 CSV 模板 (推荐)"));
    auto *btnXlsx = new QPushButton(QStringLiteral("生成 XLSX 模板"));
    auto *btnCancel = new QPushButton(QStringLiteral("取消"));
    auto *row = new QHBoxLayout;
    row->addWidget(btnCsv);
    row->addWidget(btnXlsx);
    row->addWidget(btnCancel);
    vl->addLayout(row);
    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, [&]{ dlg.reject(); });
    int choice = 0; // 1=CSV, 2=XLSX
    QObject::connect(btnCsv, &QPushButton::clicked, &dlg, [&]{ choice = 1; dlg.accept(); });
    QObject::connect(btnXlsx, &QPushButton::clicked, &dlg, [&]{ choice = 2; dlg.accept(); });
    if (dlg.exec() != QDialog::Accepted || choice == 0) return;

    QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    QString f;
    if (choice == 1) {
        f = QFileDialog::getSaveFileName(this, QStringLiteral("保存 CSV 模板"),
            desktop + QStringLiteral("/人员信息模板.csv"),
            QStringLiteral("CSV 文本 (*.csv)"));
    } else {
        f = QFileDialog::getSaveFileName(this, QStringLiteral("保存 Excel 模板"),
            desktop + QStringLiteral("/人员信息模板.xlsx"),
            QStringLiteral("Excel 文件 (*.xlsx)"));
    }
    if (f.isEmpty()) return;

    bool ok = false;
    QString errMsg;
    if (choice == 1) {
        // CSV: 带 BOM 保证 Excel 打开不乱码; 表头一行, 下面加 3 行示例
        QString csv;
        csv += QStringLiteral("\xEF\xBB\xBF"); // UTF-8 BOM
        csv += headers.join(QStringLiteral(","));
        csv += QStringLiteral("\r\n");
        // 3 行示例
        csv += QStringLiteral("24,信息技术部,24计算机1班,张三,男,住宿\r\n");
        csv += QStringLiteral("23,现代服务部,23商贸班,李四,女,走读\r\n");
        csv += QStringLiteral("25,机电工程部,25机电班,王五,男,住宿\r\n");
        QFile out(f);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(csv.toUtf8());
            out.close();
            ok = true;
        } else {
            errMsg = out.errorString();
        }
    } else {
        QVector<QStringList> rows;
        rows.append(headers);
        QByteArray xlsxData = buildXlsx(rows);
        if (!xlsxData.isEmpty()) {
            QFile out(f);
            if (out.open(QIODevice::WriteOnly)) {
                out.write(xlsxData);
                out.close();
                ok = true;
            } else {
                errMsg = out.errorString();
            }
        } else {
            errMsg = QStringLiteral("构建 xlsx 失败");
        }
    }

    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("失败"),
            QStringLiteral("生成模板失败: %1").arg(errMsg));
        return;
    }
    logOperation(QStringLiteral("生成表格模板"),
                 QStringLiteral("文件=%1 格式=%2").arg(QFileInfo(f).fileName()).arg(choice == 1 ? QStringLiteral("CSV") : QStringLiteral("XLSX")));
    QString tip = choice == 1
        ? QStringLiteral("CSV 模板已生成:\n%1\n\n提示:\n"
                         " • Excel/WPS 打开直接在原文件里改; 如果乱码就用记事本打开→另存为→编码UTF-8\n"
                         " • 填好后, 程序点\"导入Excel\"→文件类型选\"CSV文本\"即可导入。")
        : QStringLiteral("XLSX 模板已生成:\n%1\n\n提示: 如果导入时报\"仅1列\", 就改用 CSV 模板(最稳)。");
    QMessageBox::information(this, QStringLiteral("成功"), tip.arg(f));
}

void MainWindow::onCustomSort()
{
    // 可排序的列 (跳过勾选列0和照片路径列7)
    struct ColDef { const char *name; int col; };
    static const ColDef cols[] = {
        { "届数", 1 }, { "专业部", 2 }, { "班级", 3 }, { "姓名", 4 },
        { "性别", 5 }, { "走读/住宿", 6 }
    };

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("自定义排序"));
    auto *fl = new QFormLayout(&dlg);

    auto *l1 = new QComboBox; auto *l2 = new QComboBox; auto *l3 = new QComboBox;
    auto *o1 = new QComboBox; auto *o2 = new QComboBox; auto *o3 = new QComboBox;
    for (auto *cb : {l1, l2, l3}) {
        cb->addItem(QStringLiteral("(无)"), -1);
        for (const auto &c : cols) cb->addItem(QString::fromLatin1(c.name), c.col);
    }
    for (auto *cb : {o1, o2, o3}) {
        cb->addItem(QStringLiteral("升序"), Qt::AscendingOrder);
        cb->addItem(QStringLiteral("降序"), Qt::DescendingOrder);
    }

    fl->addRow(QStringLiteral("主排序:"), l1);
    fl->addRow(QStringLiteral("  方向:"), o1);
    fl->addRow(QStringLiteral("次排序:"), l2);
    fl->addRow(QStringLiteral("  方向:"), o2);
    fl->addRow(QStringLiteral("第三排序:"), l3);
    fl->addRow(QStringLiteral("  方向:"), o3);
    fl->addRow(new QLabel(QStringLiteral(
        "说明: 点击表头也可单列排序。\n多列排序按优先级依次应用(稳定排序)。")));

    auto *btnBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    fl->addRow(btnBox);
    connect(btnBox, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btnBox, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) return;

    // 收集选中的排序级别 (从低到高应用, 利用稳定排序)
    struct SortLevel { int col; Qt::SortOrder order; };
    QVector<SortLevel> levels;
    if (l3->currentData().toInt() >= 0) levels.append({l3->currentData().toInt(), Qt::SortOrder(o3->currentData().toInt())});
    if (l2->currentData().toInt() >= 0) levels.append({l2->currentData().toInt(), Qt::SortOrder(o2->currentData().toInt())});
    if (l1->currentData().toInt() >= 0) levels.append({l1->currentData().toInt(), Qt::SortOrder(o1->currentData().toInt())});

    if (levels.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("排序"), QStringLiteral("未选择排序字段。"));
        return;
    }

    // 暂时关闭 sortingEnabled 避免干扰, 然后从低到高 sortItems (稳定排序)
    m_table->setSortingEnabled(false);
    for (const auto &lv : levels) {
        m_table->sortItems(lv.col, lv.order);
    }
    // 恢复表头排序指示器显示主排序列
    m_table->horizontalHeader()->setSortIndicator(levels.last().col, levels.last().order);
    m_table->setSortingEnabled(true);

    QStringList desc;
    for (int i = levels.size() - 1; i >= 0; --i) {
        desc << QStringLiteral("%1 %2")
                    .arg(m_table->horizontalHeaderItem(levels[i].col)->text())
                    .arg(levels[i].order == Qt::AscendingOrder ? QStringLiteral("升序") : QStringLiteral("降序"));
    }
    logOperation(QStringLiteral("自定义排序"), desc.join(QStringLiteral(", ")));
}

void MainWindow::onExportDb()
{
    QString defaultName = QStringLiteral("students_%1.db")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出数据库"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))
            .filePath(defaultName),
        QStringLiteral("数据库文件 (*.db);;所有文件 (*.*)"));
    if (path.isEmpty()) return;

    // 关闭数据库连接, 确保所有数据刷盘后再复制
    m_db.close();
    if (QFile::exists(path)) QFile::remove(path);
    if (!QFile::copy(m_dbPath, path)) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("导出失败, 可能是目标路径不可写。"));
        m_db.open(m_dbPath);
        m_db.initSchema();
        return;
    }
    m_db.open(m_dbPath);
    m_db.initSchema();
    QMessageBox::information(this, QStringLiteral("成功"),
        QStringLiteral("数据库已导出到:\n%1").arg(path));
    logOperation(QStringLiteral("导出数据库"), path);
}

void MainWindow::onExportExcel()
{
    if (!m_table || m_table->rowCount() == 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前人员列表为空，没有可导出的数据。"));
        return;
    }

    QString defaultName = QStringLiteral("人员名单_%1.xlsx")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出当前人员列表"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)).filePath(defaultName),
        QStringLiteral("Excel 文件 (*.xlsx)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".xlsx"), Qt::CaseInsensitive)) path += QStringLiteral(".xlsx");

    QVector<QStringList> rows;
    rows.reserve(m_table->rowCount() + 1);
    rows.append({QStringLiteral("届数"), QStringLiteral("专业部"), QStringLiteral("班级"),
                 QStringLiteral("姓名"), QStringLiteral("性别"), QStringLiteral("走读/住宿"),
                 QStringLiteral("照片路径")});
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QStringList values;
        for (int column = 1; column <= 7; ++column)
            values.append(m_table->item(row, column) ? m_table->item(row, column)->text() : QString());
        rows.append(values);
    }

    const QByteArray data = buildXlsx(rows);
    QFile file(path);
    if (data.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        QMessageBox::warning(this, QStringLiteral("导出失败"),
                             QStringLiteral("无法写入 Excel 文件，请检查目标文件是否被占用。"));
        return;
    }
    file.close();
    logOperation(QStringLiteral("导出Excel"),
                 QStringLiteral("%1 人 → %2").arg(m_table->rowCount()).arg(path));
    QMessageBox::information(this, QStringLiteral("导出完成"),
                             QStringLiteral("已导出当前列表中的 %1 人：\n%2")
                                 .arg(m_table->rowCount()).arg(path));
}

void MainWindow::onImportDb()
{
    QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入数据库"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStringLiteral("数据库文件 (*.db);;所有文件 (*.*)"));
    if (path.isEmpty()) return;

    // 二次确认 (导入会覆盖当前数据)
    auto ret = QMessageBox::question(this, QStringLiteral("确认导入"),
        QStringLiteral("导入将覆盖当前所有人员数据；程序会先保留当前数据库备份。\n确定要导入 \"%1\" 吗?")
            .arg(QFileInfo(path).fileName()));
    if (ret != QMessageBox::Yes) return;

    // 关闭当前数据库, 用源文件覆盖, 再重新打开
    m_db.close();
    // 备份当前数据库 (以防用户反悔)
    QString backup = m_dbPath + QStringLiteral(".bak");
    if (QFile::exists(backup)) QFile::remove(backup);
    QFile::copy(m_dbPath, backup);
    // 覆盖
    if (QFile::exists(m_dbPath)) QFile::remove(m_dbPath);
    if (!QFile::copy(path, m_dbPath)) {
        QMessageBox::warning(this, QStringLiteral("失败"),
            QStringLiteral("导入失败, 可能是源文件被占用或目标路径不可写。\n已自动恢复原数据库。"));
        QFile::copy(backup, m_dbPath); // 恢复
    }
    m_db.open(m_dbPath);
    m_db.initSchema();
    onRefresh();
    refreshFilters();
    updateStatus();
    QMessageBox::information(this, QStringLiteral("成功"),
        QStringLiteral("数据库已导入, 共 %1 名学生。\n(原数据库已备份为 students.db.bak)")
            .arg(m_db.count()));
    logOperation(QStringLiteral("导入数据库"), path);
}

void MainWindow::ensureDailyDatabaseBackup()
{
    if (m_dbPath.isEmpty() || !QFileInfo::exists(m_dbPath)) return;
    const QDir databaseDirectory(QFileInfo(m_dbPath).absolutePath());
    const QString backupDirectoryPath = databaseDirectory.filePath(QStringLiteral(".backups"));
    if (!QDir().mkpath(backupDirectoryPath)) return;
    const QString databaseBaseName = QFileInfo(m_dbPath).completeBaseName();
    QDir backupDirectory(backupDirectoryPath);
    const QFileInfoList existing = backupDirectory.entryInfoList(
        {QStringLiteral("*_%1.db").arg(databaseBaseName)}, QDir::Files, QDir::Time);
    if (!existing.isEmpty()
        && existing.first().lastModified().secsTo(QDateTime::currentDateTime()) < 24 * 60 * 60)
        return;

    const QString fileName = QStringLiteral("%1_%2.db")
                                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")),
                                      databaseBaseName);
    const QString target = backupDirectory.filePath(fileName);
    if (m_db.createFullBackup(target)) {
        logOperation(QStringLiteral("每日数据库备份"), target);
    } else {
        showTempStatus(QStringLiteral("每日数据库备份失败：%1").arg(m_db.lastError()));
    }
}

// 还原点图谱使用持续的、与帧率无关的阻尼插值。它不会在鼠标进入/离开时
// 跳到关键帧，而是在每一帧重新计算节点、连线和悬浮支线标题的位置。
class HistoryDotItem final : public QGraphicsPathItem
{
public:
    using QGraphicsPathItem::QGraphicsPathItem;
    QRectF boundingRect() const override { return QRectF(-126, -48, 286, 96); }
    void setDetails(const QString &number, const QString &time, const QString &operation,
                    const QString &meta, const QColor &textColor)
    {
        m_number = number;
        m_time = time;
        m_operation = operation;
        m_meta = meta;
        m_textColor = textColor;
    }
    void setAnimationAmount(qreal amount) { m_amount = amount; update(); }
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
               QWidget *widget = nullptr) override
    {
        QStyleOptionGraphicsItem clean(*option);
        clean.state &= ~QStyle::State_Selected;
        QGraphicsPathItem::paint(painter, &clean, widget);
        if (isSelected()) {
            painter->setRenderHint(QPainter::Antialiasing, true);
            QColor halo = brush().color();
            halo.setAlpha(80);
            painter->setPen(QPen(halo, 3.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(path());
        }
        painter->save();
        painter->setRenderHint(QPainter::TextAntialiasing, true);
        auto smooth = [](qreal from, qreal to, qreal value) {
            const qreal x = qBound(0.0, (value - from) / (to - from), 1.0);
            return x * x * (3.0 - 2.0 * x);
        };
        if (m_amount < 0.58) {
            QColor numberColor = m_textColor;
            numberColor.setAlphaF((1.0 - smooth(0.28, 0.58, m_amount)) * 0.46);
            QFont numberFont = painter->font();
            numberFont.setPointSizeF(qMax(7.5, numberFont.pointSizeF() - 1.0));
            painter->setFont(numberFont);
            painter->setPen(numberColor);
            painter->drawText(QPointF(12.0, 4.0), m_number);
        }
        const qreal dateOnlyAmount = smooth(0.10, 0.22, m_amount)
                                     * (1.0 - smooth(0.30, 0.43, m_amount));
        if (dateOnlyAmount > 0.01) {
            QColor dateColor = m_textColor;
            dateColor.setAlphaF(dateOnlyAmount * 0.72);
            QFont dateFont = painter->font();
            dateFont.setPointSizeF(qMax(7.0, dateFont.pointSizeF() - 1.5));
            painter->setFont(dateFont);
            painter->setPen(dateColor);
            painter->drawText(path().boundingRect(), Qt::AlignCenter, m_time.left(5));
        }
        const qreal summaryAmount = smooth(0.28, 0.42, m_amount)
                                    * (1.0 - smooth(0.58, 0.72, m_amount));
        if (summaryAmount > 0.01) {
            QColor summaryColor = m_textColor;
            summaryColor.setAlphaF(summaryAmount * 0.88);
            QFont summaryFont = painter->font();
            summaryFont.setPointSizeF(qMax(7.0, summaryFont.pointSizeF() - 0.5));
            painter->setFont(summaryFont);
            painter->setPen(summaryColor);
            const QRectF summaryBounds = path().boundingRect().adjusted(10, 3, -10, -3);
            const QString summary = m_time.left(5) + QStringLiteral(" · ") + m_operation;
            painter->drawText(summaryBounds, Qt::AlignCenter,
                              QFontMetrics(summaryFont).elidedText(summary, Qt::ElideRight,
                                                                   qMax(10, qRound(summaryBounds.width()))));
        }
        const qreal headerAmount = smooth(0.60, 0.76, m_amount);
        if (headerAmount > 0.01) {
            QColor secondary = m_textColor;
            secondary.setAlphaF(headerAmount * 0.68);
            QColor primary = m_textColor;
            primary.setAlphaF(smooth(0.64, 0.80, m_amount));
            const QRectF bounds = path().boundingRect().adjusted(15, 9, -15, -8);
            QFont small = painter->font();
            small.setPointSizeF(qMax(7.5, small.pointSizeF() - 1.0));
            painter->setFont(small);
            painter->setPen(secondary);
            painter->drawText(QRectF(bounds.left(), bounds.top(), bounds.width(), 17),
                              Qt::AlignLeft | Qt::AlignVCenter, m_time + QStringLiteral(" · ") + m_number);
            const qreal operationAmount = smooth(0.64, 0.80, m_amount);
            if (operationAmount > 0.01) {
                primary.setAlphaF(operationAmount);
                QFont title = painter->font();
                title.setBold(true);
                title.setPointSizeF(title.pointSizeF() + 1.5);
                painter->setFont(title);
                painter->setPen(primary);
                const QString elided = QFontMetrics(title).elidedText(m_operation, Qt::ElideRight,
                                                                      qMax(10, qRound(bounds.width())));
                painter->drawText(QRectF(bounds.left(), bounds.top() + 19, bounds.width(), 22),
                                  Qt::AlignLeft | Qt::AlignVCenter, elided);
            }
            const qreal metaAmount = smooth(0.82, 0.96, m_amount);
            if (metaAmount > 0.01) {
                secondary.setAlphaF(metaAmount * 0.72);
                painter->setFont(small);
                painter->setPen(secondary);
                painter->drawText(QRectF(bounds.left(), bounds.top() + 43, bounds.width(), 17),
                                  Qt::AlignLeft | Qt::AlignVCenter, m_meta);
            }
        }
        painter->restore();
    }

private:
    QString m_number;
    QString m_time;
    QString m_operation;
    QString m_meta;
    QColor m_textColor;
    qreal m_amount = 0.0;
};

class HistoryMinimap final : public QWidget
{
public:
    explicit HistoryMinimap(QWidget *parent = nullptr) : QWidget(parent)
    {
        setFixedSize(190, 126);
        setMouseTracking(true);
    }

    void setGraph(const QVector<QPointF> &nodes,
                  const QVector<QPair<int, int>> &edges,
                  const QVector<QColor> &colors, const QRectF &bounds)
    {
        m_nodes = nodes;
        m_edges = edges;
        m_colors = colors;
        m_bounds = bounds;
        update();
    }
    void setViewportSceneRect(const QRectF &rect)
    {
        if (m_viewportSceneRect == rect) return;
        m_viewportSceneRect = rect;
        update();
    }
    std::function<void(const QPointF &)> centerRequested;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        QColor panel = dark ? QColor(QStringLiteral("#151821")) : QColor(QStringLiteral("#ffffff"));
        panel.setAlpha(225);
        painter.setPen(QPen(dark ? QColor(QStringLiteral("#555d70"))
                                 : QColor(QStringLiteral("#c9cfdd")), 1.0));
        painter.setBrush(panel);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
        if (m_nodes.isEmpty() || m_bounds.isEmpty()) return;

        painter.setPen(QPen(dark ? QColor(QStringLiteral("#697286"))
                                 : QColor(QStringLiteral("#a9b2c4")), 1.0));
        for (const auto &edge : std::as_const(m_edges)) {
            if (edge.first < 0 || edge.second < 0
                || edge.first >= m_nodes.size() || edge.second >= m_nodes.size()) continue;
            painter.drawLine(mapScenePoint(m_nodes.at(edge.first)),
                             mapScenePoint(m_nodes.at(edge.second)));
        }
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < m_nodes.size(); ++i) {
            painter.setBrush(i < m_colors.size() ? m_colors.at(i) : QColor(QStringLiteral("#4f8cff")));
            painter.drawEllipse(mapScenePoint(m_nodes.at(i)), 2.2, 2.2);
        }

        if (!m_viewportSceneRect.isEmpty()) {
            QColor viewFill(QStringLiteral("#4f8cff"));
            viewFill.setAlpha(30);
            painter.setBrush(viewFill);
            painter.setPen(QPen(QColor(QStringLiteral("#6f9cff")), 1.2));
            painter.drawRoundedRect(mappedViewportRect(), 3, 3);
        }
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton
            || !mappedViewportRect().adjusted(-3, -3, 3, 3).contains(event->position())) {
            QWidget::mousePressEvent(event);
            return;
        }
        m_draggingViewport = true;
        m_dragOffset = unmapWidgetPoint(event->position()) - m_viewportSceneRect.center();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_draggingViewport) {
            if (centerRequested)
                centerRequested(unmapWidgetPoint(event->position()) - m_dragOffset);
            event->accept();
            return;
        }
        setCursor(mappedViewportRect().adjusted(-3, -3, 3, 3).contains(event->position())
                      ? Qt::OpenHandCursor : Qt::ArrowCursor);
        QWidget::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_draggingViewport && event->button() == Qt::LeftButton) {
            m_draggingViewport = false;
            setCursor(Qt::OpenHandCursor);
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QRectF targetRect() const { return QRectF(rect()).adjusted(10, 10, -10, -10); }
    qreal graphScale() const
    {
        const QRectF target = targetRect();
        return qMin(target.width() / qMax<qreal>(1.0, m_bounds.width()),
                    target.height() / qMax<qreal>(1.0, m_bounds.height()));
    }
    QPointF graphOffset() const
    {
        const QRectF target = targetRect();
        const qreal scale = graphScale();
        const QSizeF fitted(m_bounds.width() * scale, m_bounds.height() * scale);
        return QPointF(target.center().x() - fitted.width() * 0.5,
                       target.center().y() - fitted.height() * 0.5);
    }
    QPointF mapScenePoint(const QPointF &point) const
    {
        const qreal scale = graphScale();
        return graphOffset() + QPointF((point.x() - m_bounds.left()) * scale,
                                       (point.y() - m_bounds.top()) * scale);
    }
    QPointF unmapWidgetPoint(const QPointF &point) const
    {
        const qreal scale = qMax<qreal>(0.0001, graphScale());
        const QPointF local = point - graphOffset();
        return m_bounds.topLeft() + QPointF(local.x() / scale, local.y() / scale);
    }
    QRectF mappedViewportRect() const
    {
        if (m_bounds.isEmpty() || m_viewportSceneRect.isEmpty()) return {};
        return QRectF(mapScenePoint(m_viewportSceneRect.topLeft()),
                      mapScenePoint(m_viewportSceneRect.bottomRight()))
            .normalized().intersected(targetRect());
    }
    QVector<QPointF> m_nodes;
    QVector<QPair<int, int>> m_edges;
    QVector<QColor> m_colors;
    QRectF m_bounds;
    QRectF m_viewportSceneRect;
    QPointF m_dragOffset;
    bool m_draggingViewport = false;
};

class HistoryBranchButton final : public QToolButton
{
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (!property("historyCompact").toBool()) {
            QToolButton::paintEvent(event);
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QColor accent = property("historyColor").value<QColor>();
        QColor fill = palette().color(QPalette::Base);
        if (underMouse()) fill = accent;
        if (isDown()) fill = accent.darker(112);
        painter.setPen(QPen(accent, 2.0));
        painter.setBrush(fill);
        painter.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
        const qreal amount = property("historyBubbleAmount").toReal();
        const qreal labelOpacity = qBound(0.0, (amount - 0.60) / 0.40, 1.0);
        if (labelOpacity > 0.001) {
            QFont labelFont = font();
            labelFont.setBold(true);
            painter.setFont(labelFont);
            QColor labelColor = underMouse() ? QColor(Qt::white) : accent;
            labelColor.setAlphaF(labelOpacity);
            painter.setPen(labelColor);
            painter.drawText(rect(), Qt::AlignCenter, text());
        }
    }
};

class HistoryGraphView final : public QGraphicsView
{
public:
    explicit HistoryGraphView(QGraphicsScene *scene, QWidget *parent = nullptr)
        : QGraphicsView(scene, parent)
    {
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
        setRenderHint(QPainter::Antialiasing, true);
        setDragMode(QGraphicsView::NoDrag);
        setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        setFrameShape(QFrame::StyledPanel);
        setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_clock.start();
        m_timer.setTimerType(Qt::PreciseTimer);
        syncRefreshRate();
        connect(&m_timer, &QTimer::timeout, this, [this] { animateFrame(); });
        m_minimap = new HistoryMinimap(viewport());
        m_minimap->centerRequested = [this](const QPointF &center) {
            centerOn(center);
            updateMinimapViewport();
        };
        positionMinimap();
        m_minimap->show();
    }

    struct NodeVisual {
        HistoryDotItem *card = nullptr;
        QPointF center;
        QPointF displayCenter;
        QPointF targetCenter;
        QColor dotColor;
        QColor cardColor;
        QColor textColor;
        QString branchId;
        QString action;
        QPen basePen;
        bool interactive = true;
        qreal amount = 0.0;
        qreal target = 0.0;
        qreal halfHeight = 7.0;
    };
    struct EdgeVisual {
        QGraphicsPathItem *path = nullptr;
        int parent = -1;
        int child = -1;
        QColor baseColor;
    };

    void syncRefreshRate()
    {
        const qreal rate = screen() && screen()->refreshRate() > 0.0
                               ? screen()->refreshRate() : 60.0;
        m_refreshRate = qBound(30.0, rate, 240.0);
        m_timer.setInterval(qMax(4, qRound(1000.0 / m_refreshRate)));
    }

    void resetVisuals()
    {
        for (QToolButton *header : std::as_const(m_headers)) delete header;
        m_headers.clear();
        m_nodes.clear();
        m_edges.clear();
        m_nodeLookup.clear();
        m_edgesByNode.clear();
        m_nearNodes.clear();
        m_animatingNodes.clear();
        m_timer.stop();
        m_pointerInside = false;
        m_contextPinnedIndex = -1;
        m_actionFilter.clear();
        setHoveredNode(0);
        if (m_minimap) m_minimap->setGraph({}, {}, {}, {});
    }
    int addNode(HistoryDotItem *card, const QPointF &center, const QString &branchId,
                const QColor &dotColor, const QColor &cardColor, const QColor &textColor)
    {
        NodeVisual node;
        node.card = card;
        node.center = center;
        node.displayCenter = center;
        node.targetCenter = center;
        node.dotColor = dotColor;
        node.cardColor = cardColor;
        node.textColor = textColor;
        node.branchId = branchId;
        node.action = card->data(1).toString();
        node.basePen = card->pen();
        card->setTransformOriginPoint(QPointF());
        m_nodes.append(node);
        const int index = m_nodes.size() - 1;
        m_nodeLookup.insert(card, index);
        return index;
    }
    void addEdge(QGraphicsPathItem *path, int parent, int child, const QColor &color)
    {
        m_edges.append({path, parent, child, color});
        const int edgeIndex = m_edges.size() - 1;
        m_edgesByNode[parent].append(edgeIndex);
        m_edgesByNode[child].append(edgeIndex);
    }
    void previewExpandedNode(int index)
    {
        if (index < 0 || index >= m_nodes.size() || !m_nodes.at(index).interactive) return;
        for (int nearbyIndex : std::as_const(m_nearNodes)) {
            m_nodes[nearbyIndex].target = 0.0;
            m_nodes[nearbyIndex].targetCenter = m_nodes[nearbyIndex].center;
            m_animatingNodes.insert(nearbyIndex);
        }
        m_nearNodes.clear();
        m_nodes[index].target = 1.0;
        m_nodes[index].targetCenter = m_nodes[index].center;
        m_nearNodes.insert(index);
        m_animatingNodes.insert(index);
        ensureAnimating();
    }
    void previewInfluenceAtNode(int index)
    {
        if (index < 0 || index >= m_nodes.size()) return;
        m_pointerInside = true;
        m_mouseScene = m_nodes.at(index).center;
        updateTargets();
    }
    void focusNode(int index)
    {
        if (index < 0 || index >= m_nodes.size() || !m_nodes.at(index).interactive) return;
        scene()->clearSelection();
        m_nodes[index].card->setSelected(true);
        centerOn(m_nodes[index].displayCenter);
        previewExpandedNode(index);
    }
    void setContentBounds(const QRectF &bounds)
    {
        m_contentBounds = bounds;
        refreshMinimapGraph();
        updateMinimapViewport();
    }
    void fitContent()
    {
        if (m_contentBounds.isEmpty()) return;
        fitInView(m_contentBounds.adjusted(-90, -90, 90, 90), Qt::KeepAspectRatio);
        if (transform().m11() > 1.25) {
            resetTransform();
            scale(1.25, 1.25);
        }
        positionHeaders();
    }
    void resetView()
    {
        resetTransform();
        if (!m_contentBounds.isEmpty()) centerOn(m_contentBounds.center());
        positionHeaders();
    }
    void zoomBy(qreal factor)
    {
        const qreal next = transform().m11() * factor;
        if (next < 0.12 || next > 4.0) return;
        scale(factor, factor);
        positionHeaders();
    }
    void setActionFilter(const QString &action)
    {
        if (m_actionFilter == action) return;
        m_actionFilter = action;
        const QColor muted = palette().color(QPalette::Mid);
        for (int index = 0; index < m_nodes.size(); ++index) {
            NodeVisual &node = m_nodes[index];
            const bool matches = action.isEmpty() || node.action == action;
            node.interactive = matches;
            node.card->setOpacity(matches ? 1.0 : 0.58);
            node.card->setPen(matches ? node.basePen : QPen(muted, 1.3));
            node.card->setAcceptedMouseButtons(matches
                ? Qt::LeftButton | Qt::RightButton : Qt::NoButton);
            node.card->setFlag(QGraphicsItem::ItemIsSelectable, matches);
            if (!matches) {
                node.card->setSelected(false);
                node.target = 0.0;
                node.targetCenter = node.center;
                m_nearNodes.remove(index);
                m_animatingNodes.insert(index);
            }
        }
        refreshMinimapGraph();
        ensureAnimating();
    }
    void addBranchHeader(const QString &branchId, const QString &text, qreal sceneX,
                         const QColor &color, int sequence)
    {
        auto *button = new HistoryBranchButton(viewport());
        button->setText(text);
        button->setCursor(Qt::PointingHandCursor);
        auto *menu = new QMenu(button);
        QAction *locate = menu->addAction(QStringLiteral("定位到支线最新节点"));
        QAction *restore = menu->addAction(QStringLiteral("还原到支线最新节点（新支线）"));
        menu->addSeparator();
        QAction *remove = menu->addAction(QStringLiteral("删除整条支线（不影响现有数据）"));
        connect(locate, &QAction::triggered, this, [this, branchId] {
            if (branchLocateRequested) branchLocateRequested(branchId);
        });
        connect(restore, &QAction::triggered, this, [this, branchId] {
            if (branchRestoreRequested) branchRestoreRequested(branchId);
        });
        connect(remove, &QAction::triggered, this, [this, branchId] {
            if (branchMenuRequested) branchMenuRequested(branchId, QCursor::pos());
        });
        connect(button, &QToolButton::clicked, this, [this, branchId] {
            if (branchLocateRequested) branchLocateRequested(branchId);
        });
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this, [button, menu](const QPoint &pos) {
            menu->exec(button->mapToGlobal(pos));
        });
        button->setProperty("historySceneX", sceneX);
        button->setProperty("historyFullText", text);
        button->setProperty("historySequence", sequence);
        button->setProperty("historyColor", color);
        button->setProperty("historyCompact", false);
        button->setProperty("historyBubbleIndex", -1);
        button->setProperty("historyBubbleAmount", 0.0);
        button->setProperty("historyBubbleTarget", 0.0);
        applyHeaderStyle(button, false);
        button->setMouseTracking(true);
        button->installEventFilter(this);
        button->adjustSize();
        button->show();
        m_headers.append(button);
        positionHeaders();
    }
    void previewBranchInfluence(int sequence)
    {
        positionHeaders();
        for (QToolButton *button : std::as_const(m_headers)) {
            if (button->property("historySequence").toInt() != sequence) continue;
            updateBranchBubbleTargets(button->geometry().center(), true);
            break;
        }
    }

    std::function<void(qint64, const QPoint &)> nodeMenuRequested;
    std::function<void(const QString &, const QPoint &)> branchMenuRequested;
    std::function<void(const QString &)> branchLocateRequested;
    std::function<void(const QString &)> branchRestoreRequested;
    std::function<void(qint64)> nodeHovered;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        auto *button = qobject_cast<QToolButton *>(watched);
        if (!button || !m_headers.contains(button)
            || !button->property("historyCompact").toBool())
            return QGraphicsView::eventFilter(watched, event);
        if (event->type() == QEvent::Enter || event->type() == QEvent::MouseMove) {
            const QPoint viewportPos = viewport()->mapFromGlobal(QCursor::pos());
            updateBranchBubbleTargets(viewportPos, true);
            QToolTip::showText(QCursor::pos(),
                button->property("historyFullText").toString()
                    + QStringLiteral("\n左键定位最新节点 · 右键管理支线"), button);
        } else if (event->type() == QEvent::Leave) {
            QToolTip::hideText();
            const QPoint viewportPos = viewport()->mapFromGlobal(QCursor::pos());
            updateBranchBubbleTargets(viewportPos, viewport()->rect().contains(viewportPos));
        } else if (event->type() == QEvent::ToolTip) {
            QToolTip::showText(QCursor::pos(),
                button->property("historyFullText").toString()
                    + QStringLiteral("\n左键定位最新节点 · 右键管理支线"), button);
            return true;
        }
        return QGraphicsView::eventFilter(watched, event);
    }
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ScreenChangeInternal) syncRefreshRate();
        return QGraphicsView::event(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging) {
            const QPointF current = event->position();
            const QPointF delta = current - m_lastDragPosition;
            const qint64 elapsed = qMax<qint64>(1, m_dragClock.restart());
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - qRound(delta.x()));
            verticalScrollBar()->setValue(verticalScrollBar()->value() - qRound(delta.y()));
            const QPointF instantaneous = delta * (1000.0 / elapsed);
            m_velocity = m_velocity * 0.62 + instantaneous * 0.38;
            m_lastDragPosition = current;
            event->accept();
            return;
        }
        if (m_contextPinnedIndex >= 0) m_contextPinnedIndex = -1;
        m_pointerInside = true;
        m_mouseScene = mapToScene(event->position().toPoint());
        updateTargets();
        updateBranchBubbleTargets(event->position().toPoint(), true);
        QGraphicsView::mouseMoveEvent(event);
    }
    void enterEvent(QEnterEvent *event) override
    {
        m_pointerInside = true;
        QGraphicsView::enterEvent(event);
    }
    void leaveEvent(QEvent *event) override
    {
        m_pointerInside = false;
        updateTargets();
        updateBranchBubbleTargets({}, false);
        setHoveredNode(0);
        QGraphicsView::leaveEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        const int hitIndex = interactiveNodeAt(event->position().toPoint());
        if (event->button() == Qt::LeftButton && hitIndex < 0) {
            m_contextPinnedIndex = -1;
            m_dragging = true;
            m_pointerInside = false;
            updateTargets();
            setHoveredNode(0);
            m_velocity = {};
            m_lastDragPosition = event->position();
            m_dragClock.restart();
            viewport()->setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        m_velocity = {};
        QGraphicsView::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_dragging && event->button() == Qt::LeftButton) {
            m_dragging = false;
            viewport()->unsetCursor();
            // 极短或极慢拖动不触发惯性，避免画布在点按后漂移。
            if (QLineF(QPointF(), m_velocity).length() < 90.0) m_velocity = {};
            ensureAnimating();
            event->accept();
            return;
        }
        QGraphicsView::mouseReleaseEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        const int index = interactiveNodeAt(event->pos());
        if (index >= 0 && nodeMenuRequested) {
            m_contextPinnedIndex = index;
            NodeVisual &node = m_nodes[index];
            node.target = 1.0;
            node.targetCenter = node.center;
            m_nearNodes.insert(index);
            m_animatingNodes.insert(index);
            ensureAnimating();
            const qint64 id = node.card->data(0).toLongLong();
            nodeMenuRequested(id, event->globalPos());
            event->accept();
            return;
        }
        QGraphicsView::contextMenuEvent(event);
    }
    void wheelEvent(QWheelEvent *event) override
    {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            const qreal factor = std::pow(1.0015, event->angleDelta().y());
            zoomBy(factor);
            event->accept();
            return;
        }
        QGraphicsView::wheelEvent(event);
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QGraphicsView::resizeEvent(event);
        positionMinimap();
        positionHeaders();
    }
    void scrollContentsBy(int dx, int dy) override
    {
        QGraphicsView::scrollContentsBy(dx, dy);
        positionHeaders();
    }

private:
    int interactiveNodeAt(const QPoint &viewportPosition) const
    {
        QGraphicsItem *item = itemAt(viewportPosition);
        while (item && !m_nodeLookup.contains(item)) item = item->parentItem();
        if (!item) return -1;
        const int index = m_nodeLookup.value(item, -1);
        return index >= 0 && index < m_nodes.size() && m_nodes.at(index).interactive
            ? index : -1;
    }
    void positionMinimap()
    {
        if (!m_minimap) return;
        constexpr int margin = 14;
        m_minimap->move(qMax(margin, viewport()->width() - m_minimap->width() - margin),
                        qMax(margin, viewport()->height() - m_minimap->height() - margin));
        m_minimap->raise();
    }
    void refreshMinimapGraph()
    {
        if (!m_minimap) return;
        QVector<QPointF> nodes;
        QVector<QColor> colors;
        QVector<QPair<int, int>> edges;
        nodes.reserve(m_nodes.size());
        colors.reserve(m_nodes.size());
        edges.reserve(m_edges.size());
        const QColor muted = palette().color(QPalette::Mid);
        for (const NodeVisual &node : std::as_const(m_nodes)) {
            nodes.append(node.center);
            colors.append(node.interactive ? node.dotColor : muted);
        }
        for (const EdgeVisual &edge : std::as_const(m_edges))
            edges.append({edge.parent, edge.child});
        m_minimap->setGraph(nodes, edges, colors, m_contentBounds);
    }
    void updateMinimapViewport()
    {
        if (!m_minimap) return;
        m_minimap->setViewportSceneRect(mapToScene(viewport()->rect()).boundingRect());
    }
    void applyHeaderStyle(QToolButton *button, bool compact)
    {
        const QColor color = button->property("historyColor").value<QColor>();
        if (compact) {
            button->setStyleSheet(QString());
            button->update();
        } else {
            button->setStyleSheet(QStringLiteral(
                "QToolButton{padding:5px 9px;border-radius:7px;border:1px solid %1;"
                "background:palette(base);font-weight:600;}"
                "QToolButton:hover{background:palette(alternate-base);}")
                .arg(color.name()));
        }
    }
    void updateBranchBubbleTargets(const QPoint &viewportPos, bool active)
    {
        bool needsAnimation = false;
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            qreal target = 0.0;
            if (active) {
                const QPointF delta = QPointF(viewportPos) - button->geometry().center();
                // 左侧轨道形成纵向波峰；横向距离只负责控制波纹是否进入。
                const qreal horizontalGate = std::exp(-qPow(qAbs(delta.x()) / 62.5, 2.0));
                const qreal verticalWave = std::exp(-qPow(qAbs(delta.y()) / 41.0, 2.0));
                target = qBound(0.0, horizontalGate * verticalWave, 1.0);
            }
            button->setProperty("historyBubbleTarget", target);
            if (qAbs(button->property("historyBubbleAmount").toReal() - target) > 0.001)
                needsAnimation = true;
        }
        if (needsAnimation) ensureAnimating();
    }
    void setHoveredNode(qint64 id)
    {
        if (m_hoveredNodeId == id) return;
        m_hoveredNodeId = id;
        if (nodeHovered) nodeHovered(id);
    }
    void updateHoveredNode()
    {
        if (!m_pointerInside || m_dragging) { setHoveredNode(0); return; }
        qint64 bestId = 0;
        qreal bestAmount = -1.0;
        for (int index : std::as_const(m_nearNodes)) {
            const NodeVisual &node = m_nodes.at(index);
            if (!node.card->shape().contains(node.card->mapFromScene(m_mouseScene))) continue;
            if (node.amount > bestAmount) {
                bestAmount = node.amount;
                bestId = node.card->data(0).toLongLong();
            }
        }
        setHoveredNode(bestId);
    }
    void ensureAnimating()
    {
        if (m_timer.isActive()) return;
        m_clock.restart();
        m_timer.start();
    }
    void updateTargets()
    {
        for (int index : std::as_const(m_nearNodes)) {
            m_nodes[index].target = 0.0;
            m_nodes[index].targetCenter = m_nodes[index].center;
            m_animatingNodes.insert(index);
        }
        m_nearNodes.clear();
        if (m_pointerInside) {
            const QRectF influenceArea(m_mouseScene.x() - 920.0, m_mouseScene.y() - 920.0,
                                       1840.0, 1840.0);
            const QList<QGraphicsItem *> nearbyItems = scene()->items(influenceArea);
            QSet<int> visited;
            QVector<QPair<qreal, int>> candidates;
            for (QGraphicsItem *item : nearbyItems) {
                while (item && !m_nodeLookup.contains(item)) item = item->parentItem();
                if (!item) continue;
                const int index = m_nodeLookup.value(item);
                if (visited.contains(index)) continue;
                visited.insert(index);
                const NodeVisual &node = m_nodes.at(index);
                if (!node.interactive) continue;
                const qreal distance = QLineF(node.center, m_mouseScene).length();
                if (distance < 900.0) candidates.append({distance, index});
            }
            std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
                return left.first < right.first;
            });
            // 先由全局最近节点确定鼠标当前所在支线，之后的展开、波纹与位移
            // 都严格限制在该支线内，避免相邻支线被一起推开。
            if (!candidates.isEmpty()) {
                const QString activeBranch = m_nodes.at(candidates.first().second).branchId;
                candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                    [this, &activeBranch](const QPair<qreal, int> &candidate) {
                        return m_nodes.at(candidate.second).branchId != activeBranch;
                    }), candidates.end());
            }
            const std::array<qreal, 3> rankStrength = {1.0, 0.86, 0.72};
            int coreCount = 0;
            while (coreCount < qMin(3, candidates.size())
                   && candidates.at(coreCount).first < 120.0) ++coreCount;
            for (int rank = 0; rank < candidates.size(); ++rank) {
                const qreal distance = candidates.at(rank).first;
                const int index = candidates.at(rank).second;
                NodeVisual &node = m_nodes[index];
                if (rank < coreCount) {
                    node.target = rankStrength.at(rank);
                } else {
                    const qreal tailDistance = qMax(0.0, distance - 260.0);
                    node.target = 0.16 * std::exp(-qPow(tailDistance / 255.0, 2.0));
                }
                if (node.target < 0.003) continue;
                // 只沿支线纵轴腾出空间；横坐标固定，视觉上不会侵入相邻支线。
                const qreal vertical = node.center.y() - m_mouseScene.y();
                node.targetCenter = QPointF(node.center.x(),
                    m_mouseScene.y() + vertical * (1.0 + 0.70 * node.target));
                m_nearNodes.insert(index);
                m_animatingNodes.insert(index);
            }
        }
        if (m_contextPinnedIndex >= 0 && m_contextPinnedIndex < m_nodes.size()
            && m_nodes.at(m_contextPinnedIndex).interactive) {
            NodeVisual &node = m_nodes[m_contextPinnedIndex];
            node.target = 1.0;
            node.targetCenter = node.center;
            m_nearNodes.insert(m_contextPinnedIndex);
            m_animatingNodes.insert(m_contextPinnedIndex);
        }
        if (!m_animatingNodes.isEmpty()) ensureAnimating();
    }
    void updateEdge(EdgeVisual &edge)
    {
        if (edge.parent < 0 || edge.child < 0
            || edge.parent >= m_nodes.size() || edge.child >= m_nodes.size()) return;
        const NodeVisual &parent = m_nodes.at(edge.parent);
        const NodeVisual &child = m_nodes.at(edge.child);
        const qreal parentRadius = parent.halfHeight;
        const qreal childRadius = child.halfHeight;
        const QPointF from = parent.displayCenter + QPointF(0.0, parentRadius);
        const QPointF to = child.displayCenter - QPointF(0.0, childRadius);
        QPainterPath curve(from);
        const qreal middle = (from.y() + to.y()) * 0.5;
        curve.cubicTo(QPointF(from.x(), middle), QPointF(to.x(), middle), to);
        edge.path->setPath(curve);
        const qreal glow = qMax(parent.amount, child.amount);
        QColor color = edge.baseColor;
        color.setAlphaF(0.55 + glow * 0.45);
        edge.path->setPen(QPen(color, 1.6 + glow * 2.2, Qt::SolidLine, Qt::RoundCap));
    }
    void animateFrame()
    {
        const qint64 elapsed = m_clock.restart();
        const qreal seconds = qBound(0.001, elapsed / 1000.0, 0.05);
        // 时间常数约 75ms；无论显示器刷新率如何，视觉速度都保持一致。
        const qreal alpha = 1.0 - std::exp(-seconds / 0.075);
        QSet<int> settled;
        QSet<int> edgesToUpdate;
        for (int index : std::as_const(m_animatingNodes)) {
            NodeVisual &node = m_nodes[index];
            node.amount += (node.target - node.amount) * alpha;
            node.displayCenter += (node.targetCenter - node.displayCenter) * alpha;
            if (qAbs(node.target - node.amount) <= 0.001
                && QLineF(node.displayCenter, node.targetCenter).length() <= 0.08) {
                node.amount = node.target;
                node.displayCenter = node.targetCenter;
                settled.insert(index);
            }
            auto keyed = [amount = node.amount](const std::array<qreal, 6> &values) {
                const qreal scaled = qBound(0.0, amount, 1.0) * 5.0;
                const int segment = qMin(4, int(std::floor(scaled)));
                qreal local = scaled - segment;
                local = local * local * (3.0 - 2.0 * local);
                return values[segment] + (values[segment + 1] - values[segment]) * local;
            };
            const qreal width = keyed({14.0, 54.0, 92.0, 142.0, 194.0, 240.0});
            const qreal height = keyed({14.0, 22.0, 30.0, 44.0, 64.0, 84.0});
            node.halfHeight = height * 0.5;
            QPainterPath shape;
            shape.addRoundedRect(QRectF(-width * 0.5, -height * 0.5, width, height),
                                 qMin(height * 0.5, 7.0 + node.amount * 7.0),
                                 qMin(height * 0.5, 7.0 + node.amount * 7.0));
            node.card->setPath(shape);
            node.card->setPos(node.displayCenter);
            const auto mix = [progress = node.amount](int from, int to) {
                return qRound(from + (to - from) * progress);
            };
            const QColor muted = palette().color(QPalette::Mid);
            const QColor dot = node.interactive ? node.dotColor : muted;
            const QColor card = node.interactive ? node.cardColor : muted;
            node.card->setBrush(QColor(mix(dot.red(), card.red()),
                                       mix(dot.green(), card.green()),
                                       mix(dot.blue(), card.blue())));
            node.card->setZValue(node.amount * 20.0 + (node.card->isSelected() ? 30.0 : 0.0));
            node.card->setAnimationAmount(node.amount);
            for (int edge : m_edgesByNode.value(index)) edgesToUpdate.insert(edge);
        }
        for (int index : std::as_const(settled)) m_animatingNodes.remove(index);
        bool branchAnimationActive = false;
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            qreal amount = button->property("historyBubbleAmount").toReal();
            const qreal target = button->property("historyBubbleTarget").toReal();
            amount += (target - amount) * alpha;
            if (qAbs(target - amount) <= 0.001) amount = target;
            else branchAnimationActive = true;
            button->setProperty("historyBubbleAmount", amount);
        }
        int bubbleHeight = 0;
        int visibleBubbles = 0;
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            bubbleHeight += qRound(14.0 + 30.0
                                   * button->property("historyBubbleAmount").toReal());
            ++visibleBubbles;
        }
        if (visibleBubbles > 1) bubbleHeight += (visibleBubbles - 1) * 7;
        int bubbleTop = qMax(12, (viewport()->height() - bubbleHeight) / 2);
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            const qreal amount = button->property("historyBubbleAmount").toReal();
            const int diameter = qRound(14.0 + 30.0 * amount);
            button->setGeometry(14 + (44 - diameter) / 2, bubbleTop,
                                diameter, diameter);
            bubbleTop += diameter + 7;
            button->update();
        }
        if (!m_dragging && !m_velocity.isNull()) {
            horizontalScrollBar()->setValue(horizontalScrollBar()->value()
                                             - qRound(m_velocity.x() * seconds));
            verticalScrollBar()->setValue(verticalScrollBar()->value()
                                           - qRound(m_velocity.y() * seconds));
            m_velocity *= std::exp(-seconds / 0.42);
            if (QLineF(QPointF(), m_velocity).length() < 8.0) m_velocity = {};
        }
        for (int edge : std::as_const(edgesToUpdate)) updateEdge(m_edges[edge]);
        updateHoveredNode();
        if (!edgesToUpdate.isEmpty()) viewport()->update();
        if (m_animatingNodes.isEmpty() && m_velocity.isNull() && !m_dragging
            && !branchAnimationActive) m_timer.stop();
    }
    void positionHeaders()
    {
        QVector<QToolButton *> ordered = m_headers;
        std::sort(ordered.begin(), ordered.end(), [](QToolButton *left, QToolButton *right) {
            return left->property("historySequence").toInt()
                   < right->property("historySequence").toInt();
        });
        m_headers = ordered;
        int bubbleHeight = 0;
        for (QToolButton *button : std::as_const(ordered))
            bubbleHeight += qRound(14.0 + 30.0
                * button->property("historyBubbleAmount").toReal());
        if (ordered.size() > 1) bubbleHeight += (ordered.size() - 1) * 7;
        int bubbleTop = qMax(12, (viewport()->height() - bubbleHeight) / 2);
        int bubbleIndex = 0;
        for (QToolButton *button : std::as_const(ordered)) {
            button->setMinimumSize(0, 0);
            button->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            if (!button->property("historyCompact").toBool()) applyHeaderStyle(button, true);
            button->setProperty("historyCompact", true);
            button->setProperty("historyBubbleIndex", bubbleIndex++);
            button->setText(QString::number(button->property("historySequence").toInt()));
            const qreal amount = button->property("historyBubbleAmount").toReal();
            const int diameter = qRound(14.0 + 30.0 * amount);
            button->setGeometry(14 + (44 - diameter) / 2, bubbleTop,
                                diameter, diameter);
            bubbleTop += diameter + 7;
            button->setToolTip(QString());
            button->show();
            button->raise();
        }
        updateMinimapViewport();
        positionMinimap();
    }

    QVector<NodeVisual> m_nodes;
    QVector<EdgeVisual> m_edges;
    QHash<QGraphicsItem *, int> m_nodeLookup;
    QHash<int, QVector<int>> m_edgesByNode;
    QSet<int> m_nearNodes;
    QSet<int> m_animatingNodes;
    QVector<QToolButton *> m_headers;
    HistoryMinimap *m_minimap = nullptr;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QElapsedTimer m_dragClock;
    QPointF m_mouseScene;
    QPointF m_lastDragPosition;
    QPointF m_velocity;
    bool m_dragging = false;
    bool m_pointerInside = false;
    int m_contextPinnedIndex = -1;
    qreal m_refreshRate = 60.0;
    qint64 m_hoveredNodeId = 0;
    QString m_actionFilter;
    QRectF m_contentBounds;
};

void MainWindow::onRestorePoints()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("人员还原点与时间支线"));
    dialog.resize(1080, 650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral(
        "从上向下表示时间推进。节点只在最近支线内展开；Ctrl + 滚轮缩放视图。"
        "左侧支线圆点左键定位、右键管理。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *scene = new QGraphicsScene(&dialog);
    auto *view = new HistoryGraphView(scene, &dialog);
    QTimer::singleShot(0, view, [view] { view->syncRefreshRate(); });
    auto *canvasTools = new QHBoxLayout;
    auto *viewMenuButton = new QToolButton(&dialog);
    viewMenuButton->setText(QStringLiteral("视图"));
    auto *viewMenu = new QMenu(viewMenuButton);
    QAction *fitViewAction = viewMenu->addAction(QStringLiteral("适应全部节点"));
    QAction *currentViewAction = viewMenu->addAction(QStringLiteral("定位当前节点"));
    viewMenu->addSeparator();
    QAction *zoomInAction = viewMenu->addAction(QStringLiteral("放大"));
    QAction *zoomOutAction = viewMenu->addAction(QStringLiteral("缩小"));
    QAction *resetViewAction = viewMenu->addAction(QStringLiteral("重置为 100%"));
    connect(viewMenuButton, &QToolButton::clicked, &dialog, [viewMenuButton, viewMenu] {
        viewMenu->exec(viewMenuButton->mapToGlobal(QPoint(0, viewMenuButton->height() + 4)));
    });
    auto *nodeTypeFilter = new QComboBox(&dialog);
    nodeTypeFilter->setMinimumWidth(132);
    nodeTypeFilter->addItem(QStringLiteral("全部节点"), QString());
    nodeTypeFilter->addItem(QStringLiteral("新增人员"), QStringLiteral("insert"));
    nodeTypeFilter->addItem(QStringLiteral("修改人员"), QStringLiteral("update"));
    nodeTypeFilter->addItem(QStringLiteral("删除人员"), QStringLiteral("delete"));
    nodeTypeFilter->addItem(QStringLiteral("导入照片"), QStringLiteral("photo"));
    nodeTypeFilter->addItem(QStringLiteral("创建支线"), QStringLiteral("restore"));
    nodeTypeFilter->addItem(QStringLiteral("撤回操作"), QStringLiteral("revert"));
    nodeTypeFilter->addItem(QStringLiteral("初始基线"), QStringLiteral("baseline"));
    nodeTypeFilter->setToolTip(QStringLiteral("按操作类型筛选；其他节点会灰显且不参与交互"));
    if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_FILTER_UPDATE"))
        nodeTypeFilter->setCurrentIndex(nodeTypeFilter->findData(QStringLiteral("update")));
    auto *historySearch = new QLineEdit(&dialog);
    historySearch->setPlaceholderText(QStringLiteral("查找节点编号、操作、日期或支线…"));
    historySearch->setClearButtonEnabled(true);
    historySearch->setMaximumWidth(390);
    auto *previousMatchButton = new QToolButton(&dialog);
    previousMatchButton->setText(QStringLiteral("‹"));
    previousMatchButton->setToolTip(QStringLiteral("上一个匹配项"));
    auto *nextMatchButton = new QToolButton(&dialog);
    nextMatchButton->setText(QStringLiteral("›"));
    nextMatchButton->setToolTip(QStringLiteral("下一个匹配项（Enter）"));
    auto *matchCountLabel = new QLabel(&dialog);
    matchCountLabel->setMinimumWidth(70);
    canvasTools->addWidget(viewMenuButton);
    canvasTools->addWidget(nodeTypeFilter);
    canvasTools->addStretch();
    canvasTools->addWidget(historySearch);
    canvasTools->addWidget(previousMatchButton);
    canvasTools->addWidget(nextMatchButton);
    canvasTools->addWidget(matchCountLabel);
    layout->addLayout(canvasTools);
    const bool historyDark = palette().color(QPalette::Base).lightness() < 128;
    QRadialGradient canvasGradient(QPointF(430, 210), 920);
    canvasGradient.setColorAt(0.0, historyDark ? QColor(QStringLiteral("#242938"))
                                               : QColor(QStringLiteral("#f7f8ff")));
    canvasGradient.setColorAt(1.0, historyDark ? QColor(QStringLiteral("#181b24"))
                                               : QColor(QStringLiteral("#edf0fa")));
    view->setBackgroundBrush(canvasGradient);
    view->setFrameShape(QFrame::NoFrame);
    view->setStyleSheet(QStringLiteral("QGraphicsView{border-radius:14px;border:1px solid %1;}")
                            .arg(historyDark ? QStringLiteral("#343a4d") : QStringLiteral("#d9deef")));
    layout->addWidget(view, 1);
    auto *details = new QLabel(QStringLiteral("请选择一个时间节点"), &dialog);
    details->setWordWrap(true);
    details->setMinimumHeight(48);
    details->setObjectName(QStringLiteral("historyNodeDetails"));
    details->setStyleSheet(QStringLiteral(
        "QLabel#historyNodeDetails{padding:10px 14px;border:0;border-radius:11px;background:palette(alternate-base);}"));
    layout->addWidget(details);
    auto *actions = new QHBoxLayout;
    auto *restoreButton = new QPushButton(QStringLiteral("还原到此时间点（新支线）"), &dialog);
    auto *revertButton = new QPushButton(QStringLiteral("撤回此操作"), &dialog);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    restoreButton->setStyleSheet(QStringLiteral(
        "QPushButton{padding:7px 14px;border:0;border-radius:8px;background:#557cff;color:white;font-weight:600;}"
        "QPushButton:hover{background:#6c8dff;}QPushButton:pressed{background:#4267dd;}"));
    revertButton->setStyleSheet(QStringLiteral("QPushButton{padding:7px 13px;border-radius:8px;}"));
    closeButton->setStyleSheet(QStringLiteral("QPushButton{padding:7px 18px;border-radius:8px;}"));
    actions->addWidget(restoreButton);
    actions->addWidget(revertButton);
    actions->addStretch();
    actions->addWidget(closeButton);
    layout->addLayout(actions);

    auto actionText = [](const QString &action) -> QString {
        if (action == QStringLiteral("baseline")) return QStringLiteral("初始完整基线");
        if (action == QStringLiteral("restore")) return QStringLiteral("创建还原支线");
        if (action == QStringLiteral("revert")) return QStringLiteral("撤回并合并时间线");
        return QString();
    };
    const QVector<QColor> branchColors = {
        QColor(QStringLiteral("#4f8cff")), QColor(QStringLiteral("#22a06b")),
        QColor(QStringLiteral("#a66cff")), QColor(QStringLiteral("#e67e22")),
        QColor(QStringLiteral("#d84a73")), QColor(QStringLiteral("#00a3a3")),
        QColor(QStringLiteral("#7f8c2f")), QColor(QStringLiteral("#82664a"))};
    auto refreshAll = [&]() {
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        refreshPrintTasks();
        updateStatus();
    };
    QMap<qint64, PersonHistoryPoint> displayedPoints;
    QMap<qint64, int> visualIndices;
    QMap<QString, qint64> branchLatest;
    qint64 currentVisibleId = 0;
    std::function<void()> refreshSearchResults;
    std::function<void()> reload;
    reload = [&]() {
        view->resetVisuals();
        scene->clear();
        details->setText(QStringLiteral("请选择一个时间节点"));
        QVector<PersonHistoryPoint> points = m_db.personHistory();
        std::reverse(points.begin(), points.end());
        displayedPoints.clear();
        visualIndices.clear();
        branchLatest.clear();
        currentVisibleId = 0;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            displayedPoints.insert(point.id, point);
            if (point.current) currentVisibleId = point.id;
        }
        QMap<QString, int> branchLanes;
        QMap<qint64, int> depths;
        QMap<qint64, QPointF> positions;
        QMap<qint64, PersonHistoryPoint> byId;
        QMap<QString, int> branchNodeCounts;
        QMap<QString, int> branchChildren;
        QMap<QString, QString> branchCreated;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            if (!branchLanes.contains(point.branchId))
                branchLanes.insert(point.branchId, branchLanes.size());
            const int depth = point.parentId > 0 ? depths.value(point.parentId, -1) + 1 : 0;
            depths.insert(point.id, depth);
            positions.insert(point.id, QPointF(branchLanes.value(point.branchId) * 195.0 + 185.0,
                                                depth * 58.0 + 155.0));
            byId.insert(point.id, point);
            branchLatest.insert(point.branchId, point.id);
            branchNodeCounts[point.branchId]++;
            if (!branchCreated.contains(point.branchId)) branchCreated.insert(point.branchId, point.createdAt);
            if (point.parentId > 0 && byId.contains(point.parentId)
                && byId.value(point.parentId).branchId != point.branchId)
                branchChildren[byId.value(point.parentId).branchId]++;
        }
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        const QColor lineBase = dark ? QColor(QStringLiteral("#596170")) : QColor(QStringLiteral("#a9b1bd"));

        for (auto it = branchLanes.cbegin(); it != branchLanes.cend(); ++it) {
            const QColor color = branchColors.at(it.value() % branchColors.size());
            const QDateTime created = QDateTime::fromString(branchCreated.value(it.key()), Qt::ISODateWithMs);
            view->addBranchHeader(it.key(),
                QStringLiteral("● 支线 %1  ·  %2 节点  ·  %3 分支  ·  %4")
                    .arg(it.key().left(8)).arg(branchNodeCounts.value(it.key()))
                    .arg(branchChildren.value(it.key()))
                    .arg(created.isValid() ? created.toLocalTime().toString(QStringLiteral("MM-dd HH:mm"))
                                           : branchCreated.value(it.key())),
                it.value() * 195.0 + 50.0, color, it.value() + 1);
        }
        QMap<qint64, int> nodeIndices;
        QMap<qint64, QGraphicsPathItem *> pendingLines;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            if (point.parentId <= 0 || !positions.contains(point.parentId)) continue;
            const QPointF parent = positions.value(point.parentId) + QPointF(0.0, 7.0);
            const QPointF child = positions.value(point.id) - QPointF(0.0, 7.0);
            QPainterPath path(parent);
            const qreal middleY = (parent.y() + child.y()) / 2.0;
            path.cubicTo(QPointF(parent.x(), middleY), QPointF(child.x(), middleY), child);
            auto *line = scene->addPath(path, QPen(lineBase, 2.0, Qt::SolidLine, Qt::RoundCap));
            line->setZValue(-2.0);
            pendingLines.insert(point.id, line);
        }
        QGraphicsItem *currentItem = nullptr;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            const int lane = branchLanes.value(point.branchId);
            const QColor color = branchColors.at(lane % branchColors.size());
            QPainterPath cardPath;
            cardPath.addEllipse(QRectF(-7, -7, 14, 14));
            auto *card = new HistoryDotItem(cardPath);
            card->setPen(QPen(point.current ? QColor(QStringLiteral("#ffffff")) : color,
                              point.current ? 3.0 : 1.5));
            card->setBrush(QBrush(color));
            scene->addItem(card);
            card->setPos(positions.value(point.id));
            card->setFlag(QGraphicsItem::ItemIsSelectable, true);
            card->setData(0, point.id);
            card->setData(1, point.action);
            card->setData(2, point.label);
            card->setData(3, point.branchId);
            card->setData(4, point.changeCount);
            card->setData(5, point.parentId);
            card->setData(6, point.createdAt);
            const QString special = actionText(point.action);
            const QString operation = special.isEmpty() ? point.label : special;
            const QDateTime time = QDateTime::fromString(point.createdAt, Qt::ISODateWithMs);
            const QString shortTime = time.isValid()
                ? time.toLocalTime().toString(QStringLiteral("MM-dd HH:mm")) : point.createdAt;
            const QColor expandedCard = historyDark ? QColor(QStringLiteral("#252a38"))
                                                    : QColor(QStringLiteral("#ffffff"));
            const QColor expandedText = historyDark ? QColor(QStringLiteral("#f3f5ff"))
                                                    : QColor(QStringLiteral("#252b3b"));
            card->setDetails(QStringLiteral("#%1").arg(point.id), shortTime, operation,
                             QStringLiteral("影响 %1 人 · 父节点 %2 · 支线 %3")
                                 .arg(point.changeCount)
                                 .arg(point.parentId > 0 ? QStringLiteral("#%1").arg(point.parentId)
                                                       : QStringLiteral("—"))
                                 .arg(point.branchId.left(8)), expandedText);
            const int index = view->addNode(card, positions.value(point.id), point.branchId, color,
                                            expandedCard, expandedText);
            nodeIndices.insert(point.id, index);
            visualIndices.insert(point.id, index);
            if (point.current) {
                currentItem = card;
                if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_HOVER"))
                    view->previewInfluenceAtNode(index);
            }
        }
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            if (!pendingLines.contains(point.id) || !nodeIndices.contains(point.parentId)) continue;
            view->addEdge(pendingLines.value(point.id), nodeIndices.value(point.parentId),
                          nodeIndices.value(point.id), lineBase);
        }
        const QRectF contentBounds = scene->itemsBoundingRect();
        view->setContentBounds(contentBounds);
        view->setActionFilter(nodeTypeFilter->currentData().toString());
        scene->setSceneRect(contentBounds.adjusted(-520, -280, 620, 350));
        if (currentItem) {
            currentItem->setSelected(true);
            QTimer::singleShot(0, view, [view, currentItem, contentBounds] {
                const bool compactGraph = contentBounds.width() < view->viewport()->width() - 140
                                          && contentBounds.height() < view->viewport()->height() - 140;
                if (compactGraph) view->centerOn(contentBounds.center());
                else view->ensureVisible(currentItem, 120, 120);
                if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_FOLDED"))
                    view->zoomBy(0.55);
                if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_BRANCH_HOVER"))
                    view->previewBranchInfluence(4);
            });
        }
        if (refreshSearchResults) refreshSearchResults();
    };
    auto selectedPoint = [&]() -> qint64 {
        const QList<QGraphicsItem *> selected = scene->selectedItems();
        return selected.isEmpty() ? 0 : selected.first()->data(0).toLongLong();
    };
    auto showDetails = [&](qint64 id) {
        if (id <= 0 || !displayedPoints.contains(id)) {
            details->setText(QStringLiteral("请选择一个时间节点"));
            return;
        }
        const PersonHistoryPoint &point = displayedPoints[id];
        const QDateTime time = QDateTime::fromString(point.createdAt, Qt::ISODateWithMs);
        details->setText(QStringLiteral("节点 #%1　父节点 %2　支线 %3　影响 %4 人\n%5　%6")
            .arg(point.id)
            .arg(point.parentId > 0 ? QStringLiteral("#%1").arg(point.parentId) : QStringLiteral("—"))
            .arg(point.branchId.left(8))
            .arg(point.changeCount)
            .arg(time.isValid() ? time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : point.createdAt,
                 point.label));
    };
    connect(scene, &QGraphicsScene::selectionChanged, &dialog, [&]() {
        showDetails(selectedPoint());
    });
    view->nodeHovered = [&](qint64 id) {
        showDetails(id > 0 ? id : selectedPoint());
    };

    QVector<qint64> searchMatches;
    int searchCursor = -1;
    refreshSearchResults = [&]() {
        searchMatches.clear();
        searchCursor = -1;
        QString term = historySearch->text().trimmed();
        QString numeric = term;
        if (numeric.startsWith(QLatin1Char('#'))) numeric.removeFirst();
        bool numericOk = false;
        const qint64 numericId = numeric.toLongLong(&numericOk);
        if (!term.isEmpty()) {
            const QString actionFilter = nodeTypeFilter->currentData().toString();
            for (auto it = displayedPoints.cbegin(); it != displayedPoints.cend(); ++it) {
                const PersonHistoryPoint &point = it.value();
                if (!actionFilter.isEmpty() && point.action != actionFilter) continue;
                const bool match = (numericOk && point.id == numericId)
                    || point.label.contains(term, Qt::CaseInsensitive)
                    || point.action.contains(term, Qt::CaseInsensitive)
                    || point.createdAt.contains(term, Qt::CaseInsensitive)
                    || point.branchId.contains(term, Qt::CaseInsensitive)
                    || point.branchId.left(8).contains(term, Qt::CaseInsensitive);
                if (match) searchMatches.append(point.id);
            }
        }
        matchCountLabel->setText(term.isEmpty() ? QString() : QStringLiteral("%1 项").arg(searchMatches.size()));
        previousMatchButton->setEnabled(!searchMatches.isEmpty());
        nextMatchButton->setEnabled(!searchMatches.isEmpty());
    };
    auto focusSearchMatch = [&](int direction) {
        if (searchMatches.isEmpty()) { refreshSearchResults(); }
        if (searchMatches.isEmpty()) return;
        searchCursor = (searchCursor + direction + searchMatches.size()) % searchMatches.size();
        const qint64 id = searchMatches.at(searchCursor);
        view->focusNode(visualIndices.value(id, -1));
        showDetails(id);
        matchCountLabel->setText(QStringLiteral("%1 / %2").arg(searchCursor + 1).arg(searchMatches.size()));
    };
    connect(historySearch, &QLineEdit::textChanged, &dialog, [&](const QString &) { refreshSearchResults(); });
    connect(nodeTypeFilter, &QComboBox::currentIndexChanged, &dialog, [&](int) {
        view->setActionFilter(nodeTypeFilter->currentData().toString());
        refreshSearchResults();
        showDetails(selectedPoint());
    });
    connect(historySearch, &QLineEdit::returnPressed, &dialog, [&]() { focusSearchMatch(1); });
    connect(previousMatchButton, &QToolButton::clicked, &dialog, [&]() { focusSearchMatch(-1); });
    connect(nextMatchButton, &QToolButton::clicked, &dialog, [&]() { focusSearchMatch(1); });
    connect(fitViewAction, &QAction::triggered, view, &HistoryGraphView::fitContent);
    connect(resetViewAction, &QAction::triggered, view, &HistoryGraphView::resetView);
    connect(zoomInAction, &QAction::triggered, view, [view] { view->zoomBy(1.20); });
    connect(zoomOutAction, &QAction::triggered, view, [view] { view->zoomBy(1.0 / 1.20); });
    connect(currentViewAction, &QAction::triggered, &dialog, [&]() {
        if (currentVisibleId > 0) view->focusNode(visualIndices.value(currentVisibleId, -1));
        else details->setText(QStringLiteral("当前数据所在节点已从还原点界面隐藏，可在下一次人员修改后定位新的当前节点。"));
    });
    auto *findShortcut = new QShortcut(QKeySequence::Find, &dialog);
    connect(findShortcut, &QShortcut::activated, historySearch, [historySearch] {
        historySearch->setFocus();
        historySearch->selectAll();
    });
    std::function<void(qint64)> performRestore = [&](qint64 id) {
        if (id <= 0) return;
        if (QMessageBox::question(&dialog, QStringLiteral("创建时间支线"),
                                  QStringLiteral("确定还原到节点 #%1，并从该时间点建立一条新支线吗？\n旧时间线会完整保留。")
                                      .arg(id)) != QMessageBox::Yes) return;
        if (!m_db.restorePersonHistory(id)) {
            QMessageBox::critical(&dialog, QStringLiteral("还原失败"), m_db.lastError());
            return;
        }
        invalidatePersonCoupledTaskUndo();
        refreshAll();
        reload();
        logOperation(QStringLiteral("还原人员时间点"), QStringLiteral("节点 #%1，新支线").arg(id));
    };
    std::function<void(qint64)> performRevert = [&](qint64 id) {
        if (id <= 0) return;
        QString action;
        for (const PersonHistoryPoint &point : m_db.personHistory())
            if (point.id == id) { action = point.action; break; }
        if (action == QStringLiteral("baseline")) {
            QMessageBox::information(&dialog, QStringLiteral("不能撤回"),
                                     QStringLiteral("初始完整基线不能单独撤回，可以还原到该时间点创建新支线。"));
            return;
        }
        if (QMessageBox::question(&dialog, QStringLiteral("撤回单次操作"),
                                  QStringLiteral("确定撤回节点 #%1 吗？\n当前支线中此后的操作会重新合并，原时间线仍会保留。")
                                      .arg(id)) != QMessageBox::Yes) return;
        if (!m_db.revertPersonHistory(id)) {
            QMessageBox::critical(&dialog, QStringLiteral("撤回失败"), m_db.lastError());
            return;
        }
        invalidatePersonCoupledTaskUndo();
        refreshAll();
        reload();
        logOperation(QStringLiteral("撤回人员操作"), QStringLiteral("节点 #%1").arg(id));
    };
    view->branchLocateRequested = [&](const QString &branchId) {
        const qint64 id = branchLatest.value(branchId, 0);
        if (id <= 0) return;
        view->focusNode(visualIndices.value(id, -1));
        showDetails(id);
    };
    view->branchRestoreRequested = [&](const QString &branchId) {
        performRestore(branchLatest.value(branchId, 0));
    };
    view->nodeMenuRequested = [&](qint64 id, const QPoint &globalPos) {
        QMenu menu(&dialog);
        QAction *restore = menu.addAction(QStringLiteral("还原到此节点（新支线）"));
        QAction *revert = menu.addAction(QStringLiteral("撤回到此节点（合并后续）"));
        menu.addSeparator();
        QAction *removeOne = menu.addAction(QStringLiteral("删除此节点"));
        QAction *removeAfter = menu.addAction(QStringLiteral("删除到此节点（同支线后续）"));
        QAction *removeSubtree = menu.addAction(QStringLiteral("删除此节点及全部后续分支"));
        QAction *chosen = menu.exec(globalPos);
        if (chosen == restore) { performRestore(id); return; }
        if (chosen == revert) { performRevert(id); return; }
        if (chosen != removeOne && chosen != removeAfter && chosen != removeSubtree) return;
        const bool range = chosen == removeAfter;
        const bool subtree = chosen == removeSubtree;
        const QString prompt = subtree
            ? QStringLiteral("节点 #%1、它的全部后续节点及由它派生的所有支线都将隐藏，且不能再用于还原。当前人员数据不会变化，确定继续吗？").arg(id)
            : range
            ? QStringLiteral("节点 #%1 及同支线后续节点将不再显示、也不能被选中还原。当前人员数据不会变化，确定继续吗？").arg(id)
            : QStringLiteral("节点 #%1 将从还原点界面隐藏且不能再被选中还原。当前人员数据不会变化，确定继续吗？").arg(id);
        if (QMessageBox::warning(&dialog, QStringLiteral("删除时间节点"), prompt,
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        const bool ok = subtree ? m_db.deletePersonHistorySubtree(id)
                                : range ? m_db.deletePersonHistoryTo(id)
                                        : m_db.deletePersonHistoryNode(id);
        if (!ok) { QMessageBox::critical(&dialog, QStringLiteral("删除失败"), m_db.lastError()); return; }
        invalidatePersonCoupledTaskUndo();
        refreshAll(); reload();
        logOperation(subtree ? QStringLiteral("删除还原点子树")
                             : range ? QStringLiteral("删除后续还原点")
                                     : QStringLiteral("删除还原点"),
                     QStringLiteral("节点 #%1").arg(id));
    };
    view->branchMenuRequested = [&](const QString &branchId, const QPoint &) {
        if (QMessageBox::warning(&dialog, QStringLiteral("删除整条支线"),
            QStringLiteral("支线 %1 的节点将不再显示，也不能被选中还原。\n当前人员数据、初始基线和子支线均不会受到影响。")
                .arg(branchId.left(8)), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (!m_db.deletePersonHistoryBranch(branchId)) {
            QMessageBox::critical(&dialog, QStringLiteral("删除失败"), m_db.lastError()); return;
        }
        invalidatePersonCoupledTaskUndo();
        refreshAll(); reload();
        logOperation(QStringLiteral("删除人员时间支线"), branchId);
    };
    reload();
    connect(restoreButton, &QPushButton::clicked, &dialog, [&]() { performRestore(selectedPoint()); });
    connect(revertButton, &QPushButton::clicked, &dialog, [&]() { performRevert(selectedPoint());
    });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
}

static QString inferredCohortFromClassName(const QString &className)
{
    const QRegularExpressionMatch match =
        QRegularExpression(QStringLiteral("^(\\d{2})")).match(className.trimmed());
    return match.hasMatch() ? match.captured(1) : QString();
}

// focusField: 打开后自动聚焦的字段(人员表列号: 1届数 2专业部 3班级 4姓名 5性别 6走读住宿 7照片; -1=不聚焦)
static Student studentDialog(QWidget *parent, DbManager &db, const Student *src = nullptr,
                             int focusField = -1)
{
    Student s;
    if (src) s = *src;

    auto *dlg = new QDialog(parent);
    dlg->setWindowTitle(src ? QStringLiteral("编辑学生") : QStringLiteral("添加学生"));
    dlg->resize(440, 400);
    auto *fl = new QFormLayout(dlg);
    auto *eCohort = new QLineEdit(s.cohort);
    if (!src)
        eCohort->setPlaceholderText(QStringLiteral("留空时自动取班级开头两位数字"));

    // 专业部: 下拉（从已有专业部选，支持输入过滤候选）
    auto *eDept = new QComboBox;
    eDept->setMinimumWidth(220);
    enableComboFilter(eDept);
    for (const QString &d : db.distinctDepartments())
        eDept->addItem(d);
    if (!s.department.isEmpty()) {
        int idx = eDept->findText(s.department);
        if (idx >= 0) eDept->setCurrentIndex(idx);
        else eDept->setCurrentText(s.department);
    }

    // 班级: 下拉（从已有班级选，支持输入过滤候选）
    auto *eClass = new QComboBox;
    eClass->setMinimumWidth(220);
    enableComboFilter(eClass);
    // 初始: 显示所有班级 (按专业部筛选更友好, 先填全部, 专业部变化后再筛)
    for (const QString &c : db.distinctClasses())
        eClass->addItem(c);
    if (!s.className.isEmpty()) {
        int idx = eClass->findText(s.className);
        if (idx >= 0) eClass->setCurrentIndex(idx);
        else eClass->setCurrentText(s.className);
    }

    auto *deptHint = new QLabel;
    deptHint->setStyleSheet(QStringLiteral("color: gray; font-size: 11px;"));
    deptHint->setText(QStringLiteral("提示: 选择班级后将自动匹配专业部"));

    auto *eName = new QLineEdit(s.name);
    auto *eGender = new QComboBox;
    eGender->addItem(QStringLiteral("男")); eGender->addItem(QStringLiteral("女"));
    if (s.gender == QStringLiteral("女")) eGender->setCurrentIndex(1);
    auto *eBoarding = new QComboBox;
    eBoarding->addItem(QStringLiteral("走读")); eBoarding->addItem(QStringLiteral("住宿"));
    if (s.boarding == QStringLiteral("住宿")) eBoarding->setCurrentIndex(1);
    auto *ePhoto = new QLineEdit(s.photoPath);

    fl->addRow(QStringLiteral("届数:"), eCohort);
    fl->addRow(QStringLiteral("专业部:"), eDept);
    fl->addRow(QStringLiteral("班级:"), eClass);
    fl->addRow(QString(), deptHint);
    fl->addRow(QStringLiteral("姓名:"), eName);
    fl->addRow(QStringLiteral("性别:"), eGender);
    fl->addRow(QStringLiteral("走读/住宿:"), eBoarding);
    fl->addRow(QStringLiteral("照片路径:"), ePhoto);

    // 额外字段(导入表格中的自定义表头列)编辑区: 每个已有字段一行
    QStringList extraFieldNames;
    QVector<QLineEdit*> extraFieldEdits;
    QStringList efs = db.extraFields();
    QMap<QString, QString> srcExtras = src ? db.extrasOf(src->id) : QMap<QString, QString>();
    for (const QString &fn : efs) {
        auto *le = new QLineEdit(srcExtras.value(fn));
        fl->addRow(fn + QStringLiteral(":"), le);
        extraFieldNames.append(fn);
        extraFieldEdits.append(le);
    }

    // 专业部变化 → 只过滤属于该专业部的班级
    QObject::connect(eDept, &QComboBox::currentTextChanged, dlg, [&](const QString &newDept){
        QString curClass = eClass->currentText();
        eClass->blockSignals(true);
        eClass->clear();
        QStringList classes = db.distinctClasses(newDept.trimmed());
        // 加上全部班级, 但优先展示该专业部下的
        QSet<QString> seen;
        for (const QString &c : classes) { seen.insert(c); eClass->addItem(c); }
        for (const QString &c : db.distinctClasses())
            if (!seen.contains(c)) eClass->addItem(c);
        int idx = eClass->findText(curClass);
        if (idx >= 0) eClass->setCurrentIndex(idx);
        else if (!curClass.isEmpty()) eClass->setCurrentText(curClass);
        eClass->blockSignals(false);
    });

    // 班级变化 → 自动查询对应专业部并回填 (若唯一)
    QObject::connect(eClass, &QComboBox::currentTextChanged, dlg, [&](const QString &newClass){
        QString cls = newClass.trimmed();
        if (!src && eCohort->text().trimmed().isEmpty())
            eCohort->setText(inferredCohortFromClassName(cls));
        if (cls.isEmpty()) { deptHint->setText(QStringLiteral("提示: 选择班级后将自动匹配专业部")); return; }
        QSqlQuery q(db.database());
        q.prepare(QStringLiteral("SELECT DISTINCT department FROM students WHERE class_name=? AND department<>''"));
        q.addBindValue(cls);
        QStringList depts;
        if (q.exec()) while (q.next()) depts << q.value(0).toString();
        if (depts.size() == 1) {
            deptHint->setText(QStringLiteral("已自动匹配专业部: %1").arg(depts[0]));
            deptHint->setStyleSheet(QStringLiteral("color: green; font-size: 11px;"));
            if (eDept->currentText().trimmed() != depts[0]) {
                int idx = eDept->findText(depts[0]);
                eDept->blockSignals(true);
                if (idx >= 0) eDept->setCurrentIndex(idx);
                else eDept->setCurrentText(depts[0]);
                eDept->blockSignals(false);
            }
        } else if (depts.size() > 1) {
            deptHint->setText(QStringLiteral("该班级对应多个专业部: %1").arg(depts.join(QStringLiteral("、"))));
            deptHint->setStyleSheet(QStringLiteral("color: orange; font-size: 11px;"));
        } else {
            deptHint->setText(QStringLiteral("新班级: 请确认专业部填写正确"));
            deptHint->setStyleSheet(QStringLiteral("color: blue; font-size: 11px;"));
        }
    });

    auto *ok = new QPushButton(QStringLiteral("确定"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    auto *row = new QHBoxLayout;
    row->addStretch(1); row->addWidget(cancel); row->addWidget(ok);
    fl->addRow(row);

    Student out;
    QObject::connect(ok, &QPushButton::clicked, dlg, [&]{
        if (eName->text().trimmed().isEmpty()) {
            QMessageBox::warning(dlg, QStringLiteral("提示"), QStringLiteral("姓名不能为空"));
            return;
        }
        out.cohort = eCohort->text().trimmed();
        out.department = eDept->currentText().trimmed();
        out.className = eClass->currentText().trimmed();
        // 新增人员允许省略届数：优先保留手填值，仅在空值时从班级开头提取两位数字。
        if (!src && out.cohort.isEmpty())
            out.cohort = inferredCohortFromClassName(out.className);
        // 保存前再做一次班级→专业部联动兜底, 确保关联正确
        if (!out.className.isEmpty() && out.department.isEmpty()) {
            QSqlQuery q(db.database());
            q.prepare(QStringLiteral("SELECT DISTINCT department FROM students WHERE class_name=? AND department<>''"));
            q.addBindValue(out.className);
            if (q.exec() && q.next()) out.department = q.value(0).toString();
        }
        out.name = eName->text().trimmed();
        out.gender = eGender->currentText();
        out.boarding = eBoarding->currentText();
        out.photoPath = ePhoto->text().trimmed();
        // 额外字段: 非空值才保存
        for (int i = 0; i < extraFieldNames.size(); ++i) {
            QString v = extraFieldEdits[i]->text().trimmed();
            if (!v.isEmpty()) out.extras.insert(extraFieldNames[i], v);
        }
        dlg->accept();
    });
    QObject::connect(cancel, &QPushButton::clicked, dlg, &QDialog::reject);

    // 双击字段联动: 打开后自动聚焦到对应字段的可编辑控件并全选文本, 便于直接输入替换
    if (focusField >= 1 && focusField <= 7) {
        QWidget *fw = nullptr;
        switch (focusField) {
        case 1: fw = eCohort; break;
        case 2: fw = eDept; break;
        case 3: fw = eClass; break;
        case 4: fw = eName; break;
        case 5: fw = eGender; break;
        case 6: fw = eBoarding; break;
        case 7: fw = ePhoto; break;
        }
        if (fw) {
            fw->setFocus();
            if (auto *le = qobject_cast<QLineEdit*>(fw))
                le->selectAll();
            else if (auto *cb = qobject_cast<QComboBox*>(fw)) {
                if (cb->lineEdit()) cb->lineEdit()->selectAll();
            }
        }
    }

    if (dlg->exec() != QDialog::Accepted) { Student empty; empty.id = -1; return empty; }
    return out;
}

void MainWindow::onAdd()
{
    Student s = studentDialog(this, m_db);
    if (s.id == -1 || s.name.isEmpty()) return;
    if (m_db.insertOne(s)) {
        onRefresh();
        refreshFilters();
        logOperation(QStringLiteral("添加学生"), QStringLiteral("%1 %2 %3").arg(s.department, s.className, s.name));
    }
}

void MainWindow::onEdit()
{
    int r = m_table->currentRow();
    if (r < 0) { QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一行")); return; }
    int id = m_table->item(r, 0)->data(Qt::UserRole).toInt();
    const int focusField = m_editFocusField;
    m_editFocusField = -1; // 一次性聚焦, 使用后复位
    editStudentById(id, focusField);
}

void MainWindow::onDelete()
{
    const QSet<int> checkedIds = checkedStudentIds(m_table);
    if (checkedIds.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("删除勾选人员"),
                                 QStringLiteral("请先勾选需要删除的人员。\n仅选中单元格不会触发删除。"));
        return;
    }
    QStringList examples;
    for (int id : checkedIds) {
        const Student student = m_db.get(id);
        if (examples.size() < 8) examples.append(student.className + QStringLiteral(" · ") + student.name);
    }
    QString message = QStringLiteral("确定删除已勾选的 %1 名人员吗？").arg(checkedIds.size());
    if (!examples.isEmpty()) message += QStringLiteral("\n\n%1").arg(examples.join(QLatin1Char('\n')));
    if (checkedIds.size() > examples.size())
        message += QStringLiteral("\n……另有 %1 人").arg(checkedIds.size() - examples.size());
    if (QMessageBox::question(this, QStringLiteral("确认删除勾选人员"), message)
        != QMessageBox::Yes) return;
    QVector<int> idsToRemove;
    idsToRemove.reserve(checkedIds.size());
    for (int id : checkedIds) idsToRemove.append(id);
    int removed = 0;
    // 人工勾选删除逐人提交，确保每名人员都保留独立还原节点。
    for (int id : std::as_const(idsToRemove))
        if (m_db.removeOne(id)) ++removed;
    onRefresh();
    refreshFilters();
    refreshBadgeList();
    updateStatus();
    logOperation(QStringLiteral("删除勾选人员"),
                 QStringLiteral("勾选=%1 成功=%2").arg(checkedIds.size()).arg(removed));
    if (removed != checkedIds.size())
        QMessageBox::warning(this, QStringLiteral("部分删除失败"),
                             QStringLiteral("已删除 %1 人，%2 人删除失败：%3")
                                 .arg(removed).arg(checkedIds.size() - removed).arg(m_db.lastError()));
}

void MainWindow::onBatchDelete()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("批量删除"));
    dlg.resize(420, 300);
    auto *vl = new QVBoxLayout(&dlg);

    // 删除方式
    auto *modeGroup = new QGroupBox(QStringLiteral("删除方式"));
    auto *modeLay = new QVBoxLayout(modeGroup);
    auto *rbChecked = new QRadioButton(QStringLiteral("按勾选/选中行删除"));
    auto *rbCondition = new QRadioButton(QStringLiteral("按条件删除"));
    rbChecked->setChecked(true);
    modeLay->addWidget(rbChecked);
    modeLay->addWidget(rbCondition);
    vl->addWidget(modeGroup);

    // 条件区
    auto *condGroup = new QGroupBox(QStringLiteral("删除条件 (全部满足)"));
    condGroup->setEnabled(false);
    auto *fl = new QFormLayout(condGroup);

    auto *condCohort = new QComboBox;
    condCohort->addItem(QStringLiteral("不限"), QString());
    for (const QString &c : m_db.distinctCohorts()) condCohort->addItem(c, c);

    auto *condDept = new QComboBox;
    enableComboFilter(condDept);
    condDept->addItem(QStringLiteral("不限"), QString());
    for (const QString &d : m_db.distinctDepartments()) condDept->addItem(d, d);

    auto *condClass = new QComboBox;
    enableComboFilter(condClass);
    condClass->addItem(QStringLiteral("不限"), QString());

    auto *condGender = new QComboBox;
    condGender->addItem(QStringLiteral("不限"), QString());
    condGender->addItem(QStringLiteral("男"), QStringLiteral("男"));
    condGender->addItem(QStringLiteral("女"), QStringLiteral("女"));

    auto *condBoarding = new QComboBox;
    condBoarding->addItem(QStringLiteral("不限"), QString());
    condBoarding->addItem(QStringLiteral("走读"), QStringLiteral("走读"));
    condBoarding->addItem(QStringLiteral("住宿"), QStringLiteral("住宿"));

    fl->addRow(QStringLiteral("届数:"), condCohort);
    fl->addRow(QStringLiteral("专业部:"), condDept);
    fl->addRow(QStringLiteral("班级:"), condClass);
    fl->addRow(QStringLiteral("性别:"), condGender);
    fl->addRow(QStringLiteral("走读/住宿:"), condBoarding);
    vl->addWidget(condGroup);

    // 专业部→班级联动
    connect(condDept, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [&, condClass]{
        QString dept = condDept->currentData().toString();
        condClass->blockSignals(true);
        condClass->clear();
        condClass->addItem(QStringLiteral("不限"), QString());
        for (const QString &c : m_db.distinctClasses(dept)) condClass->addItem(c, c);
        condClass->blockSignals(false);
    });

    // 预览结果数
    auto *previewLabel = new QLabel(QStringLiteral(""));
    previewLabel->setStyleSheet(QStringLiteral("color: gray;"));
    vl->addWidget(previewLabel);

    // 预览按钮: 查询符合条件的数量
    auto *previewBtn = new QPushButton(QStringLiteral("预览匹配结果"));
    vl->addWidget(previewBtn);

    // 存放查询到的待删学生
    QVector<Student> matched;

    connect(rbCondition, &QRadioButton::toggled, condGroup, &QWidget::setEnabled);
    connect(previewBtn, &QPushButton::clicked, this, [&]{
        if (rbChecked->isChecked()) {
            int n = 0;
            for (int r = 0; r < m_table->rowCount(); ++r) {
                auto *chk = m_table->item(r, 0);
                if (chk && chk->checkState() == Qt::Checked) n++;
            }
            if (n == 0) {
                // 单元格级选择下统计唯一行数
                QSet<int> rows;
                for (const auto &rg : m_table->selectedRanges())
                    for (int r = rg.topRow(); r <= rg.bottomRow(); ++r)
                        rows.insert(r);
                n = rows.size();
            }
            previewLabel->setText(QStringLiteral("勾选/选中 %1 人").arg(n));
            previewLabel->setStyleSheet(QStringLiteral("color: blue;"));
        } else {
            QString cohort = condCohort->currentData().toString();
            QString dept = condDept->currentData().toString();
            QString cls = condClass->currentData().toString();
            QString gender = condGender->currentData().toString();
            QString boarding = condBoarding->currentData().toString();
            matched = m_db.query(QString(), cohort, dept, gender, boarding);
            // 班级需要额外过滤 (query 不支持 className 参数)
            if (!cls.isEmpty()) {
                QVector<Student> filtered;
                for (const Student &s : matched) if (s.className == cls) filtered.append(s);
                matched = filtered;
            }
            QStringList previewNames;
            for (int i = 0; i < qMin(5, matched.size()); ++i) previewNames << matched[i].name;
            previewLabel->setText(QStringLiteral("符合条件 %1 人: %2")
                .arg(matched.size())
                .arg(matched.isEmpty() ? QString() : QStringLiteral("前5: ") + previewNames.join(QStringLiteral("、"))));
            previewLabel->setStyleSheet(matched.isEmpty()
                ? QStringLiteral("color: gray;") : QStringLiteral("color: red; font-weight: bold;"));
        }
    });

    auto *ok = new QPushButton(QStringLiteral("确定删除"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    auto *row = new QHBoxLayout;
    row->addStretch(1); row->addWidget(cancel); row->addWidget(ok);
    vl->addLayout(row);

    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, [&]{
        QVector<int> ids;
        QStringList names;

        if (rbChecked->isChecked()) {
            for (int r = 0; r < m_table->rowCount(); ++r) {
                auto *chk = m_table->item(r, 0);
                if (chk && chk->checkState() == Qt::Checked) {
                    int id = chk->data(Qt::UserRole).toInt();
                    if (id > 0) { ids.push_back(id); names.push_back(m_table->item(r, 4)->text()); }
                }
            }
            if (ids.isEmpty()) {
                // 单元格级选择下同一行可能出现在多个选中范围, 去重
                QSet<int> seen;
                for (const auto &rg : m_table->selectedRanges()) {
                    for (int r = rg.topRow(); r <= rg.bottomRow(); ++r) {
                        int id = m_table->item(r, 0)->data(Qt::UserRole).toInt();
                        if (id > 0 && !seen.contains(id)) {
                            seen.insert(id);
                            ids.push_back(id);
                            names.push_back(m_table->item(r, 4)->text());
                        }
                    }
                }
            }
            if (ids.isEmpty()) {
                QMessageBox::warning(&dlg, QStringLiteral("提示"), QStringLiteral("请先勾选或选中要删除的行"));
                return;
            }
        } else {
            if (matched.isEmpty()) {
                QMessageBox::warning(&dlg, QStringLiteral("提示"), QStringLiteral("请先点击「预览匹配结果」查看待删人员"));
                return;
            }
            for (const Student &s : matched) { ids.push_back(s.id); names.push_back(s.name); }
        }

        QString preview = names.mid(0, 10).join(QStringLiteral("、"));
        if (names.size() > 10) preview += QStringLiteral(" 等%1人").arg(names.size());
        if (QMessageBox::question(&dlg, QStringLiteral("确认删除"),
            QStringLiteral("共 %1 名学生:\n%2\n\n确定执行自动化批量删除吗？可通过 Ctrl+Z 撤回。")
                .arg(ids.size()).arg(preview)) != QMessageBox::Yes) return;

        // 自动化批量删除一次提交整组变更，对应一个历史节点。
        const int cnt = m_db.removeMany(ids);
        onRefresh();
        refreshFilters();
        logOperation(QStringLiteral("批量删除"),
                     QStringLiteral("共%1人 成功%2人: %3").arg(ids.size()).arg(cnt).arg(names.join(QStringLiteral(","))));
        QMessageBox::information(&dlg, QStringLiteral("完成"),
                                 QStringLiteral("共 %1 人, 成功删除 %2 人").arg(ids.size()).arg(cnt));
        dlg.accept();
    });

    dlg.exec();
}

// ========== TAB2 胸卡制作 ==========
void MainWindow::prepareFiltersForEditedStudent(const Student &student)
{
    auto clearToAll = [](QComboBox *combo) {
        if (!combo) return;
        combo->blockSignals(true);
        const int allIndex = combo->findData(QString());
        combo->setCurrentIndex(allIndex >= 0 ? allIndex : -1);
        if (allIndex < 0) combo->clearEditText();
        combo->blockSignals(false);
    };

    // 人员管理：只清除实际排斥修改后学生的条件，保留其余筛选。
    const QString personKeyword = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    if (!studentMatchesKeyword(student, personKeyword) && m_searchEdit) {
        m_searchEdit->blockSignals(true);
        m_searchEdit->clear();
        m_searchEdit->blockSignals(false);
    }
    const QString personBoarding = comboFilterValue(m_boardingCombo, QStringLiteral("全部"));
    if (!personBoarding.isEmpty() && personBoarding != student.boarding) clearToAll(m_boardingCombo);
    const QString personGender = comboFilterValue(m_genderCombo, QStringLiteral("全部"));
    if (!personGender.isEmpty() && personGender != student.gender) clearToAll(m_genderCombo);
    const QString personDept = comboFilterValue(m_deptCombo, QStringLiteral("全部"));
    if (!personDept.isEmpty() && personDept != student.department) clearToAll(m_deptCombo);

    // 胸卡制作：从最具体的姓名/关键字向班级、专业部检查，仅清除失配层级。
    QStringList departments = comboTags(m_badgeDeptCombo);
    QStringList classes = comboTags(m_badgeClassCombo);
    QString name = comboFilterValue(m_badgeNameCombo, QString());
    const QString badgeKeyword = m_badgeSearchEdit ? m_badgeSearchEdit->text().trimmed() : QString();
    const QString boarding = m_boardingFilter();

    if (!name.isEmpty() && name != student.name) {
        name.clear();
        m_badgeNameCombo->blockSignals(true);
        m_badgeNameCombo->setCurrentIndex(-1);
        m_badgeNameCombo->clearEditText();
        m_badgeNameCombo->blockSignals(false);
    }
    if (!studentMatchesKeyword(student, badgeKeyword) && m_badgeSearchEdit) {
        m_badgeSearchEdit->blockSignals(true);
        m_badgeSearchEdit->clear();
        m_badgeSearchEdit->blockSignals(false);
    }
    if (!boarding.isEmpty() && boarding != student.boarding) {
        m_chkDay->blockSignals(true);
        m_chkBoard->blockSignals(true);
        m_chkDay->setChecked(false);
        m_chkBoard->setChecked(false);
        m_chkDay->blockSignals(false);
        m_chkBoard->blockSignals(false);
    }
    if (!matchesAnyTag(student.className, classes)) {
        if (auto *tags = comboTagEdit(m_badgeClassCombo)) tags->clearTags(false);
        classes.clear();
    }
    if (!matchesAnyTag(student.department, departments)) {
        if (auto *tags = comboTagEdit(m_badgeDeptCombo)) tags->clearTags(false);
        departments.clear();
    }

    const QVector<Student> all = m_db.getAll();
    auto uniqueSorted = [](QStringList values) {
        values.removeAll(QString());
        values.removeDuplicates();
        values.sort(Qt::CaseInsensitive);
        return values;
    };
    QStringList departmentCandidates;
    QStringList classCandidates;
    QStringList nameCandidates;
    for (const Student &candidate : all) {
        departmentCandidates << candidate.department;
        if (matchesAnyTag(candidate.department, departments))
            classCandidates << candidate.className;
        if (matchesAnyTag(candidate.department, departments)
            && matchesAnyTag(candidate.className, classes)
            && (m_boardingFilter().isEmpty() || candidate.boarding == m_boardingFilter()))
            nameCandidates << candidate.name;
    }
    departmentCandidates = uniqueSorted(departmentCandidates);
    classCandidates = uniqueSorted(classCandidates);
    nameCandidates = uniqueSorted(nameCandidates);

    auto refill = [](QComboBox *combo, const QStringList &values, const QString &selected = QString()) {
        combo->blockSignals(true);
        combo->clear();
        for (const QString &value : values) combo->addItem(value, value);
        const int index = selected.isEmpty() ? -1 : combo->findData(selected);
        combo->setCurrentIndex(index);
        if (index < 0) combo->clearEditText();
        combo->blockSignals(false);
    };
    refill(m_badgeDeptCombo, departmentCandidates);
    refill(m_badgeClassCombo, classCandidates);
    refill(m_badgeNameCombo, nameCandidates, name);
}

void MainWindow::refreshFilters()
{
    // “全部”仅作为输入框提示；下拉列表只展示数据库中的真实候选。
    if (auto *tags = comboTagEdit(m_badgeDeptCombo)) tags->clearTags(false);
    m_badgeDeptCombo->blockSignals(true);
    m_badgeDeptCombo->clear();
    for (const QString &d : m_db.distinctDepartments())
        m_badgeDeptCombo->addItem(d, d);
    m_badgeDeptCombo->setCurrentIndex(-1);
    m_badgeDeptCombo->clearEditText();
    m_badgeDeptCombo->blockSignals(false);

    if (auto *tags = comboTagEdit(m_badgeClassCombo)) tags->clearTags(false);
    m_badgeClassCombo->blockSignals(true);
    m_badgeClassCombo->clear();
    for (const QString &c : m_db.distinctClasses()) m_badgeClassCombo->addItem(c, c);
    m_badgeClassCombo->setCurrentIndex(-1);
    m_badgeClassCombo->clearEditText();
    m_badgeClassCombo->blockSignals(false);

    m_badgeNameCombo->blockSignals(true);
    m_badgeNameCombo->clear();
    for (const QString &n : m_db.distinctNames()) m_badgeNameCombo->addItem(n, n);
    m_badgeNameCombo->setCurrentIndex(-1);
    m_badgeNameCombo->clearEditText();
    m_badgeNameCombo->blockSignals(false);
    refreshBadgeList();
}

QString MainWindow::m_boardingFilter() const
{
    bool d = m_chkDay->isChecked();
    bool b = m_chkBoard->isChecked();
    if (d && !b) return QStringLiteral("走读");
    if (!d && b) return QStringLiteral("住宿");
    return QString();
}

// 专业部变化：刷新当前范围内可选班级与姓名。DISTINCT 查询有索引，直接执行更稳定。
void MainWindow::onBadgeDeptChanged()
{
    const QStringList departments = comboTags(m_badgeDeptCombo);
    QStringList classes;
    if (departments.isEmpty()) {
        classes = m_db.distinctClasses();
    } else {
        for (const Student &student : m_db.getAll())
            if (matchesAnyTag(student.department, departments) && !classes.contains(student.className))
                classes.append(student.className);
        classes.sort(Qt::CaseInsensitive);
    }
    m_badgeClassCombo->blockSignals(true);
    m_badgeClassCombo->clear();
    for (const QString &c : classes) m_badgeClassCombo->addItem(c, c);
    m_badgeClassCombo->setCurrentIndex(-1);
    m_badgeClassCombo->clearEditText();
    m_badgeClassCombo->blockSignals(false);
    onBadgeClassChanged();
}

// 班级或住宿类型变化：姓名下拉始终包含当前筛选范围内的全部真实候选。
void MainWindow::onBadgeClassChanged()
{
    const QStringList departments = comboTags(m_badgeDeptCombo);
    const QStringList classes = comboTags(m_badgeClassCombo);
    const QString boarding = m_boardingFilter();
    QStringList names;
    for (const Student &student : m_db.getAll()) {
        if (!matchesAnyTag(student.department, departments)) continue;
        if (!matchesAnyTag(student.className, classes)) continue;
        if (!boarding.isEmpty() && student.boarding != boarding) continue;
        if (!names.contains(student.name)) names.append(student.name);
    }
    names.sort(Qt::CaseInsensitive);
    m_badgeNameCombo->blockSignals(true);
    m_badgeNameCombo->clear();
    for (const QString &n : names) m_badgeNameCombo->addItem(n, n);
    m_badgeNameCombo->setCurrentIndex(-1);
    m_badgeNameCombo->clearEditText();
    m_badgeNameCombo->blockSignals(false);
    onBadgeNameChanged();
}

void MainWindow::onBadgeBoardingChanged() { onBadgeClassChanged(); }

void MainWindow::onBadgeNameChanged() { refreshBadgeList(); }

// 胸卡制作页列表刷新: 后台线程查询(SQLite 独立连接), 完成后回到主线程重建表格,
// 避免大数据量下界面卡死; generation 计数器丢弃过期结果(用户快速输入时)
void MainWindow::refreshBadgeList()
{
    const QStringList departments = comboTags(m_badgeDeptCombo);
    const QStringList classes = comboTags(m_badgeClassCombo);
    QString boarding = m_boardingFilter();
    QString name = comboFilterValue(m_badgeNameCombo, QString());
    QString kw = m_badgeSearchEdit ? m_badgeSearchEdit->text().trimmed() : QString();

    const int gen = ++m_searchGeneration;
    const QString dbPath = m_dbPath;
    auto *watcher = new QFutureWatcher<QVector<Student>>(this);
    connect(watcher, &QFutureWatcher<QVector<Student>>::finished, this,
            [this, watcher, gen]() {
                QVector<Student> list = watcher->result();
                watcher->deleteLater();
                if (gen != m_searchGeneration) return; // 已过期, 丢弃
                applyBadgeList(list);
            });
    watcher->setFuture(QtConcurrent::run([dbPath, departments, classes, boarding, name, kw]() {
        QVector<Student> rows = DbManager::queryBackground(dbPath, QString(), QString(), boarding, kw, name);
        if (departments.isEmpty() && classes.isEmpty()) return rows;
        QVector<Student> filtered;
        filtered.reserve(rows.size());
        for (const Student &student : rows) {
            if (!matchesAnyTag(student.department, departments)) continue;
            if (!matchesAnyTag(student.className, classes)) continue;
            filtered.append(student);
        }
        return filtered;
    }));
}

// 后台搜索结果落地到胸卡列表
void MainWindow::applyBadgeList(const QVector<Student> &list)
{
    const QSet<int> checkedIds = checkedStudentIds(m_badgeTable);
    const int activeId = currentStudentId(m_badgeTable);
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
        fillRow(m_badgeTable, i, list[i], true);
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
    if (!comboFilterValue(m_badgeNameCombo, QString()).isEmpty() && list.size() == 1)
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
    const int focusId = m_pendingBadgeFocusId > 0 ? m_pendingBadgeFocusId : activeId;
    const int activeRow = rowForStudentId(m_badgeTable, focusId);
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
    auto *watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this,
            [this, watcher, gen]() {
                QImage img = watcher->result();
                watcher->deleteLater();
                if (gen != m_previewGeneration) return; // 过期预览丢弃
                showBadgePreview(img);
            });
    watcher->setFuture(QtConcurrent::run([s, photoDir, L, tmpl, bgMode]() {
        BadgeMaker maker;
        maker.setTemplateImage(tmpl);
        maker.setLayout(L);
        maker.setBgMode(bgMode);
        return maker.makeBadge(s, photoDir, true, true); // 版面预览专属：显示底图与人员照片
    }));
}

void MainWindow::onBrowsePhotoDir()
{
    QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("选择照片目录"),
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    if (!d.isEmpty()) {
        m_photoDirEdit->setText(d);
        logOperation(QStringLiteral("设置照片目录"), d);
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
    L.classSize = L.deptSize;
    m_maker.setLayout(L);
    autoPreview();
    updateTaskPreview(); // 版面变更时同步刷新打印任务页右侧预览
}

static QString layoutPresetsPath()
{
    QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(docDir).filePath(QStringLiteral("badge_system/layout_presets.json"));
}

static QString appSettingsPath()
{
    QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json"));
}

QString MainWindow::readLastLayoutPreset() const
{
    QFile f(appSettingsPath());
    if (!f.open(QIODevice::ReadOnly)) return QString();
    QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    return obj.value(QStringLiteral("last_layout_preset")).toString();
}

void MainWindow::writeLastLayoutPreset(const QString &name) const
{
    QJsonObject obj;
    QFile fIn(appSettingsPath());
    if (fIn.open(QIODevice::ReadOnly))
        obj = QJsonDocument::fromJson(fIn.readAll()).object();
    obj[QStringLiteral("last_layout_preset")] = name;
    QDir().mkpath(QFileInfo(appSettingsPath()).absolutePath());
    QFile fOut(appSettingsPath());
    if (fOut.open(QIODevice::WriteOnly))
        fOut.write(QJsonDocument(obj).toJson());
}

void MainWindow::refreshLayoutPresets()
{
    m_layoutPresetCombo->blockSignals(true);
    m_layoutPresetCombo->clear();
    QFile f(layoutPresetsPath());
    if (f.open(QIODevice::ReadOnly)) {
        QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
        for (const QJsonValue &v : arr)
            m_layoutPresetCombo->addItem(v.toObject().value("name").toString());
    }
    m_layoutPresetCombo->blockSignals(false);
}

QJsonObject MainWindow::currentLayoutSettings(const QString &name) const
{
    const BadgeLayout &layout = m_maker.layout();
    QJsonObject obj;
    if (!name.isEmpty()) obj[QStringLiteral("name")] = name;
    obj[QStringLiteral("photoX")] = m_photoXEdit->value();
    obj[QStringLiteral("photoY")] = m_photoYEdit->value();
    obj[QStringLiteral("photoW")] = m_photoWEdit->value();
    obj[QStringLiteral("photoH")] = m_photoHEdit->value();
    obj[QStringLiteral("deptX")] = m_deptXEdit->value();
    obj[QStringLiteral("deptY")] = m_deptYEdit->value();
    obj[QStringLiteral("classX")] = m_classXEdit->value();
    obj[QStringLiteral("classY")] = m_classYEdit->value();
    obj[QStringLiteral("nameX")] = m_nameXEdit->value();
    obj[QStringLiteral("nameY")] = m_nameYEdit->value();
    obj[QStringLiteral("nameSize")] = m_nameSizeEdit->value();
    obj[QStringLiteral("deptSize")] = m_deptSizeEdit->value();
    obj[QStringLiteral("classSize")] = layout.classSize;
    obj[QStringLiteral("bgX")] = layout.bgX;
    obj[QStringLiteral("bgY")] = layout.bgY;
    obj[QStringLiteral("bgW")] = layout.bgW;
    obj[QStringLiteral("bgH")] = layout.bgH;
    obj[QStringLiteral("canvasW")] = layout.canvasW;
    obj[QStringLiteral("canvasH")] = layout.canvasH;
    obj[QStringLiteral("genderY")] = layout.genderY;
    obj[QStringLiteral("cohortY")] = layout.cohortY;
    obj[QStringLiteral("centerX")] = layout.centerX;
    obj[QStringLiteral("fieldSize")] = layout.fieldSize;
    obj[QStringLiteral("showLabels")] = layout.showLabels;
    obj[QStringLiteral("fontFamily")] = layout.fontFamily;
    obj[QStringLiteral("textColor")] = layout.textColor.name(QColor::HexArgb);
    obj[QStringLiteral("bgColor")] = layout.bgColor.name(QColor::HexArgb);
    obj[QStringLiteral("bgMode")] = m_bgModeCombo ? m_bgModeCombo->currentData().toInt()
                                                   : m_maker.bgMode();
    return obj;
}

bool MainWindow::applyLayoutSettings(const QJsonObject &obj, QString *error)
{
    const QStringList required = {QStringLiteral("photoX"), QStringLiteral("photoY"),
                                  QStringLiteral("photoW"), QStringLiteral("photoH"),
                                  QStringLiteral("deptX"), QStringLiteral("deptY"),
                                  QStringLiteral("classX"), QStringLiteral("classY"),
                                  QStringLiteral("nameX"), QStringLiteral("nameY"),
                                  QStringLiteral("nameSize"), QStringLiteral("deptSize")};
    for (const QString &key : required) {
        if (!obj.value(key).isDouble()) {
            if (error) *error = QStringLiteral("版面码缺少或损坏字段：%1").arg(key);
            return false;
        }
    }
    const int canvasW = obj.value(QStringLiteral("canvasW")).toInt(m_maker.layout().canvasW);
    const int canvasH = obj.value(QStringLiteral("canvasH")).toInt(m_maker.layout().canvasH);
    const int bgW = obj.value(QStringLiteral("bgW")).toInt(canvasW);
    const int bgH = obj.value(QStringLiteral("bgH")).toInt(canvasH);
    if (canvasW < 100 || canvasW > 10000 || canvasH < 100 || canvasH > 10000
        || bgW < 1 || bgW > 20000 || bgH < 1 || bgH > 20000) {
        if (error) *error = QStringLiteral("版面码中的画布或背景尺寸超出有效范围。");
        return false;
    }

    auto spin = [&obj](QSpinBox *widget, const char *key) {
        QSignalBlocker blocker(widget);
        widget->setValue(obj.value(QLatin1String(key)).toInt());
    };
    spin(m_photoXEdit, "photoX"); spin(m_photoYEdit, "photoY");
    spin(m_photoWEdit, "photoW"); spin(m_photoHEdit, "photoH");
    spin(m_deptXEdit, "deptX"); spin(m_deptYEdit, "deptY");
    spin(m_classXEdit, "classX"); spin(m_classYEdit, "classY");
    spin(m_nameXEdit, "nameX"); spin(m_nameYEdit, "nameY");
    spin(m_nameSizeEdit, "nameSize"); spin(m_deptSizeEdit, "deptSize");

    BadgeLayout layout = m_maker.layout();
    layout.canvasW = canvasW; layout.canvasH = canvasH;
    layout.bgX = obj.value(QStringLiteral("bgX")).toInt(0);
    layout.bgY = obj.value(QStringLiteral("bgY")).toInt(0);
    layout.bgW = bgW; layout.bgH = bgH;
    layout.classSize = obj.value(QStringLiteral("classSize")).toInt(layout.classSize);
    layout.genderY = obj.value(QStringLiteral("genderY")).toInt(layout.genderY);
    layout.cohortY = obj.value(QStringLiteral("cohortY")).toInt(layout.cohortY);
    layout.centerX = obj.value(QStringLiteral("centerX")).toInt(layout.centerX);
    layout.fieldSize = obj.value(QStringLiteral("fieldSize")).toInt(layout.fieldSize);
    layout.showLabels = obj.value(QStringLiteral("showLabels")).toBool(layout.showLabels);
    layout.fontFamily = obj.value(QStringLiteral("fontFamily")).toString(layout.fontFamily);
    const QColor textColor(obj.value(QStringLiteral("textColor")).toString());
    const QColor bgColor(obj.value(QStringLiteral("bgColor")).toString());
    if (textColor.isValid()) layout.textColor = textColor;
    if (bgColor.isValid()) layout.bgColor = bgColor;
    m_maker.setLayout(layout);
    const int bgMode = obj.value(QStringLiteral("bgMode")).toInt(m_maker.bgMode());
    if (bgMode >= BadgeMaker::BgAuto && bgMode <= BadgeMaker::BgBoard) {
        m_maker.setBgMode(bgMode);
        if (m_bgModeCombo) {
            QSignalBlocker blocker(m_bgModeCombo);
            const int index = m_bgModeCombo->findData(bgMode);
            if (index >= 0) m_bgModeCombo->setCurrentIndex(index);
        }
    }
    onLayoutChanged();
    return true;
}

void MainWindow::onSaveLayoutPreset()
{
    bool ok = false;
    QString name = QInputDialog::getText(this, QStringLiteral("保存版面方案"),
        QStringLiteral("方案名称:"), QLineEdit::Normal,
        m_layoutPresetCombo->currentText().isEmpty()
            ? QStringLiteral("方案%1").arg(m_layoutPresetCombo->count() + 1)
            : m_layoutPresetCombo->currentText(),
        &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    name = name.trimmed();

    // 读取已有方案
    QJsonArray presets;
    QFile f(layoutPresetsPath());
    if (f.open(QIODevice::ReadOnly))
        presets = QJsonDocument::fromJson(f.readAll()).array();

    QJsonObject obj = currentLayoutSettings(name);

    // 替换同名或追加
    bool found = false;
    for (int i = 0; i < presets.size(); ++i) {
        if (presets[i].toObject().value("name").toString() == name) {
            presets[i] = obj; found = true; break;
        }
    }
    if (!found) presets.append(obj);

    QDir().mkpath(QFileInfo(layoutPresetsPath()).absolutePath());
    QFile f2(layoutPresetsPath());
    if (f2.open(QIODevice::WriteOnly)) {
        f2.write(QJsonDocument(presets).toJson());
        f2.close();
    }
    refreshLayoutPresets();
    m_layoutPresetCombo->setCurrentText(name);
    writeLastLayoutPreset(name);
    logOperation(QStringLiteral("保存版面方案"), name);
}

void MainWindow::onLoadLayoutPreset()
{
    QString name = m_layoutPresetCombo->currentText();
    if (name.isEmpty()) return;

    QFile f(layoutPresetsPath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonArray presets = QJsonDocument::fromJson(f.readAll()).array();
    QJsonObject obj;
    for (const QJsonValue &v : presets) {
        if (v.toObject().value("name").toString() == name) { obj = v.toObject(); break; }
    }
    if (obj.isEmpty()) return;

    QString error;
    if (!applyLayoutSettings(obj, &error)) {
        QMessageBox::warning(this, QStringLiteral("加载版面方案失败"), error);
        return;
    }
    writeLastLayoutPreset(name);
    logOperation(QStringLiteral("加载版面方案"), name);
}

void MainWindow::onDeleteLayoutPreset()
{
    QString name = m_layoutPresetCombo->currentText();
    if (name.isEmpty()) return;
    if (QMessageBox::question(this, QStringLiteral("确认"), QStringLiteral("删除方案 \"%1\"?").arg(name)) != QMessageBox::Yes) return;

    QFile f(layoutPresetsPath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonArray presets = QJsonDocument::fromJson(f.readAll()).array();
    QJsonArray newArr;
    for (const QJsonValue &v : presets)
        if (v.toObject().value("name").toString() != name) newArr.append(v);

    QFile f2(layoutPresetsPath());
    if (f2.open(QIODevice::WriteOnly)) { f2.write(QJsonDocument(newArr).toJson()); f2.close(); }
    refreshLayoutPresets();
    // 如果删掉的就是上次记住的方案, 清空记忆
    if (readLastLayoutPreset() == name) writeLastLayoutPreset(QString());
    logOperation(QStringLiteral("删除版面方案"), name);
}

void MainWindow::onExportLayoutCode()
{
    QJsonObject envelope;
    envelope[QStringLiteral("kind")] = QStringLiteral("badge-layout");
    envelope[QStringLiteral("version")] = 1;
    envelope[QStringLiteral("layout")] = currentLayoutSettings();
    const QByteArray payload = QJsonDocument(envelope).toJson(QJsonDocument::Compact);
    const QString code = QStringLiteral("BGL1.")
        + QString::fromLatin1(payload.toBase64(QByteArray::Base64UrlEncoding
                                               | QByteArray::OmitTrailingEquals));

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("导出版面码"));
    dialog.resize(620, 230);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral(
        "复制下面的版面码，在另一台客户端点击“导入码”即可应用相同版面。码中不包含人员或照片数据。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *codeEdit = new QPlainTextEdit(code, &dialog);
    codeEdit->setReadOnly(true);
    codeEdit->setMaximumBlockCount(1);
    codeEdit->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    layout->addWidget(codeEdit, 1);
    auto *buttons = new QDialogButtonBox(&dialog);
    auto *copyButton = buttons->addButton(QStringLiteral("复制版面码"), QDialogButtonBox::ActionRole);
    auto *closeButton = buttons->addButton(QStringLiteral("关闭"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    connect(copyButton, &QPushButton::clicked, &dialog, [code, codeEdit]() {
        QApplication::clipboard()->setText(code);
        codeEdit->selectAll();
    });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
    logOperation(QStringLiteral("导出版面码"),
                 QStringLiteral("版本=1 字符数=%1").arg(code.size()));
}

void MainWindow::onImportLayoutCode()
{
    bool ok = false;
    QString code = QInputDialog::getMultiLineText(
        this, QStringLiteral("导入版面码"),
        QStringLiteral("粘贴以 BGL1. 开头的版面码："), QString(), &ok);
    if (!ok) return;
    code = code.trimmed();
    code.remove(QRegularExpression(QStringLiteral("\\s+")));
    if (!code.startsWith(QStringLiteral("BGL1.")) || code.size() > 12000) {
        QMessageBox::warning(this, QStringLiteral("导入版面码失败"),
                             QStringLiteral("版面码格式不正确或长度异常。"));
        return;
    }
    const QByteArray encoded = code.mid(5).toLatin1();
    const QByteArray payload = QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    const QJsonObject envelope = document.object();
    if (parseError.error != QJsonParseError::NoError
        || envelope.value(QStringLiteral("kind")).toString() != QStringLiteral("badge-layout")
        || envelope.value(QStringLiteral("version")).toInt() != 1
        || !envelope.value(QStringLiteral("layout")).isObject()) {
        QMessageBox::warning(this, QStringLiteral("导入版面码失败"),
                             QStringLiteral("无法解析该版面码，可能已损坏或版本不受支持。"));
        return;
    }
    QString error;
    if (!applyLayoutSettings(envelope.value(QStringLiteral("layout")).toObject(), &error)) {
        QMessageBox::warning(this, QStringLiteral("导入版面码失败"), error);
        return;
    }
    logOperation(QStringLiteral("导入版面码"), QStringLiteral("版本=1"));
    QMessageBox::information(this, QStringLiteral("导入版面码"),
                             QStringLiteral("版面码已应用。需要长期保留时，可点击“保存方案”。"));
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
    const int checkedCount = checkedStudentIds(m_badgeTable).size();
    const bool batch = checkedCount > 1;
    m_batchEditBtn->setText(batch ? QStringLiteral("批量修改")
                                   : QStringLiteral("编辑学生"));
    m_batchEditBtn->setToolTip(batch
        ? QStringLiteral("批量修改已勾选学生的班级、专业部或住宿类型")
        : QStringLiteral("编辑唯一勾选的学生；未勾选时编辑当前行"));
    m_batchEditBtn->setEnabled(checkedCount > 0 || currentStudentId(m_badgeTable) > 0);
}

void MainWindow::loadBadgePreview(const Student &s)
{
    // 同步合成(用户主动点击"预览选中"时), 显示逻辑与异步预览共用
    QImage img = m_maker.makeBadge(s, m_photoDirEdit->text().trimmed(), true, true);
    showBadgePreview(img);
}

// 胸卡制作页与打印任务页共用同一套预览缩放逻辑。
static void showScaledBadgePreview(QLabel *label, const QImage &img,
                                   int fallbackWidth, int fallbackHeight, int zoomPercent = 100)
{
    if (!label || img.isNull()) return;
    QWidget *parent = label->parentWidget();
    while (parent && !qobject_cast<QScrollArea *>(parent)) parent = parent->parentWidget();
    int availW = fallbackWidth, availH = fallbackHeight;
    if (auto *scroll = qobject_cast<QScrollArea *>(parent)) {
        availW = scroll->viewport()->width() - 4;
        availH = scroll->viewport()->height() - 4;
    }
    if (availW < 50) availW = fallbackWidth;
    if (availH < 50) availH = fallbackHeight;
    const QSize fitSize = img.size().scaled(availW, availH, Qt::KeepAspectRatio);
    const QSize displaySize(qMax(1, fitSize.width() * zoomPercent / 100),
                            qMax(1, fitSize.height() * zoomPercent / 100));
    label->setPixmap(QPixmap::fromImage(img).scaled(displaySize, Qt::KeepAspectRatio,
                                                     Qt::SmoothTransformation));
    label->resize(displaySize);
}

void MainWindow::showBadgePreview(const QImage &img)
{
    if (img.isNull()) return;
    m_badgePreviewSource = img;
    refreshBadgePreviewZoom();
    if (m_badgeZoomOverlay) m_badgeZoomOverlay->bringToFront();
    const BadgeLayout &layout = m_maker.layout();
    m_badgePreview->setCanvasTransform(QRect(layout.bgX, layout.bgY, layout.bgW, layout.bgH),
                                       QSize(layout.canvasW, layout.canvasH));
}

void MainWindow::refreshBadgePreviewZoom()
{
    if (m_badgePreviewSource.isNull()) return;
    // 缩放只重采样已生成的预览图，不再等待后台重新制卡；拖动和点击动画逐帧可见。
    showScaledBadgePreview(m_badgePreview, m_badgePreviewSource,
                           500, 740, m_badgePreviewZoom);
    if (m_badgeZoomOverlay) m_badgeZoomOverlay->bringToFront();
}

void MainWindow::onBatchEdit()
{
    auto list = selectedBadgeStudents();
    if (list.size() <= 1) {
        const int id = list.size() == 1 ? list.first().id : currentStudentId(m_badgeTable);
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
    auto *fl = new QFormLayout(&dlg);

    // 新班级: 从已有班级中选择(支持输入过滤)
    auto *classCombo = new QComboBox;
    classCombo->setMinimumWidth(200);
    enableComboFilter(classCombo);
    classCombo->addItem(QStringLiteral("不修改"), QString());
    for (const QString &c : m_db.distinctClasses())
        classCombo->addItem(c, c);

    // 选择班级后显示对应专业部
    auto *deptLabel = new QLabel(QStringLiteral("（专业部将自动匹配）"));
    deptLabel->setStyleSheet(QStringLiteral("color: gray;"));

    auto *boardingCombo = new QComboBox;
    boardingCombo->addItem(QStringLiteral("不修改"), QString());
    boardingCombo->addItem(QStringLiteral("走读"), QStringLiteral("走读"));
    boardingCombo->addItem(QStringLiteral("住宿"), QStringLiteral("住宿"));

    fl->addRow(QStringLiteral("新班级:"), classCombo);
    fl->addRow(QStringLiteral("对应专业部:"), deptLabel);
    fl->addRow(QStringLiteral("新住宿类型:"), boardingCombo);

    // 选择班级时查询对应专业部
    connect(classCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&, deptLabel]{
        QString cls = classCombo->currentData().toString();
        if (cls.isEmpty()) {
            deptLabel->setText(QStringLiteral("（专业部将自动匹配）"));
            deptLabel->setStyleSheet(QStringLiteral("color: gray;"));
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
            deptLabel->setStyleSheet(QStringLiteral("color: green; font-weight: bold;"));
        } else if (depts.size() > 1) {
            deptLabel->setText(depts.join(QStringLiteral(" / ")));
            deptLabel->setStyleSheet(QStringLiteral("color: orange;"));
        } else {
            deptLabel->setText(QStringLiteral("（无对应专业部）"));
            deptLabel->setStyleSheet(QStringLiteral("color: red;"));
        }
    });

    auto *ok = new QPushButton(QStringLiteral("确定"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    auto *row = new QHBoxLayout;
    row->addStretch(1); row->addWidget(cancel); row->addWidget(ok);
    fl->addRow(row);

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
    PrintPreviewDialog dlg(images, names, this);
    if (dlg.exec() != QDialog::Accepted) return;

    // 使用用户在预览中设置的偏移量和打印机
    qreal offXmm = dlg.offsetXMm();
    qreal offYmm = dlg.offsetYMm();
    QString printerName = dlg.printerName();
    int copies = dlg.copies();

    QString err;
    if (!sendBadgesToPrinter(images, printerName, copies, offXmm, offYmm, &err)) {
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
                                     qreal offXmm, qreal offYmm, QString *err)
{
    if (printerName.isEmpty() || printerName == QStringLiteral("(未检测到打印机)")) {
        if (err) *err = QStringLiteral("未检测到可用打印机, 请先安装打印机驱动。");
        return false;
    }
    // 直接创建 QPrinter, 不弹系统打印对话框
    QPrinter printer(QPrinter::HighResolution);
    printer.setPrinterName(printerName);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setPageOrientation(QPageLayout::Portrait);
    printer.setResolution(300);
    printer.setCopyCount(copies);

    QPainter p(&printer);
    if (!p.isActive()) {
        if (err) *err = QStringLiteral("打印机 \"%1\" 无法启动打印任务").arg(printerName);
        return false;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 胸卡固定尺寸: 7.01cm x 10.51cm
    constexpr qreal cardWmm = 70.1;
    constexpr qreal cardHmm = 105.1;
    qreal dpi = printer.resolution();
    qreal cardW = cardWmm / 25.4 * dpi;
    qreal cardH = cardHmm / 25.4 * dpi;

    for (int i = 0; i < images.size(); ++i) {
        if (i > 0) printer.newPage();
        const QImage &img = images[i];
        QRectF pageRect = printer.pageRect(QPrinter::DevicePixel);
        qreal x = pageRect.x() + offXmm / 25.4 * dpi;
        qreal y = pageRect.y() + offYmm / 25.4 * dpi;
        p.drawImage(QRectF(x, y, cardW, cardH), img);
    }
    p.end();
    return true;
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
        // 非模态提示, 避免弹窗阻塞造成"未响应"观感
        showTempStatus(QStringLiteral("请先勾选要制作胸卡的学生"));
        return;
    }

    // 记录待勾选学生姓名: 异步列表刷新完成后按姓名自动勾选(姓名是数据本身的键, 匹配最可靠)
    m_pendingBadgeNames.clear();
    for (const QString &n : names) m_pendingBadgeNames.insert(n);

    // 重置 Tab2 全部筛选为"全部" —— 全程屏蔽信号, 不触发任何同步级联查询(避免大数据库卡死)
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

    refreshBadgeList(); // 后台查询全部学生(异步), UI 永不阻塞
    if (m_tabs) m_tabs->setCurrentIndex(1);
    // 立即清空旧列表, 避免用户看到上一次的旧内容(无勾选)产生误解; 新列表刷新完成后自动勾选
    m_badgeTable->setRowCount(0);
    showTempStatus(QStringLiteral("正在加载 %1 名学生到胸卡制作页, 将自动勾选...").arg(ids.size()));
    logOperation(QStringLiteral("人员→胸卡联动"),
                 QStringLiteral("发送 %1 人到胸卡制作: %2").arg(ids.size()).arg(names.join(QStringLiteral("、"))));

    // 兜底: 若异步刷新 3 秒内未完成(pending 未清空), 同步查询并勾选, 保证联动一定生效
    QTimer::singleShot(3000, this, [this]{
        if (!m_pendingBadgeNames.isEmpty()) {
            ++m_searchGeneration; // 使在途异步查询过期, 避免与兜底结果竞争导致勾选被重建清掉
            QVector<Student> list = DbManager::queryBackground(
                m_dbPath, QString(), QString(), QString(), QString(), QString());
            applyBadgeList(list);
        }
    });
}

// 胸卡制作页关键字搜索: 停止输入 200ms 后刷新
void MainWindow::onBadgeSearchChanged()
{
    m_badgeSearchTimer.start();
}

// 人员管理页关键字实时搜索: 停止输入 250ms 后刷新
void MainWindow::onPersonSearchChanged()
{
    m_personSearchTimer.start();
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
    QList<int> rows;
    if (fromBadge) {
        for (int r = 0; r < t->rowCount(); ++r) {
            auto *it = t->item(r, 0);
            if (it && it->checkState() == Qt::Checked) rows.append(r);
        }
    } else {
        for (const auto &rg : t->selectedRanges())
            for (int r = rg.topRow(); r <= rg.bottomRow(); ++r) rows.append(r);
        if (rows.isEmpty() && t->currentRow() >= 0) rows.append(t->currentRow());
    }
    // 去重 (QSet 保持唯一性, 顺序按首次出现)
    QList<int> uniq;
    QSet<int> seen;
    for (int r : rows) {
        if (!seen.contains(r)) { seen.insert(r); uniq.append(r); }
    }
    rows = uniq;
    if (rows.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("没有可复制的行"));
        return;
    }
    QStringList lines;
    for (int r : rows) {
        QStringList cells;
        for (int c = 1; c < t->columnCount(); ++c) { // 跳过第0列勾选/标记
            auto *it = t->item(r, c);
            if (it) cells << it->text();
        }
        lines << cells.join(QStringLiteral("\t"));
    }
    QApplication::clipboard()->setText(lines.join(QStringLiteral("\n")));
    showTempStatus(QStringLiteral("已复制 %1 行学生信息到剪贴板").arg(rows.size()));
    logOperation(QStringLiteral("复制信息"), QStringLiteral("%1 行").arg(rows.size()));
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

// 根据数据库中的额外字段动态更新胸卡搜索框提示
void MainWindow::updateSearchHint()
{
    if (!m_badgeSearchEdit) return;
    QStringList f = m_db.extraFields();
    QString tip = QStringLiteral("空格分隔多词组合搜索, 如: 计 张 (班级含\"计\"且姓名含\"张\")");
    if (!f.isEmpty()) {
        tip += QStringLiteral("\n额外字段(可搜索): %1").arg(f.join(QStringLiteral("、")));
        m_badgeSearchEdit->setPlaceholderText(
            QStringLiteral("可搜额外字段: %1 (或姓名/班级/专业部)").arg(f.join(QStringLiteral("/"))));
    } else {
        m_badgeSearchEdit->setPlaceholderText(
            QStringLiteral("输入关键字实时过滤，空格分隔多词(如: 计 张)"));
    }
    m_badgeSearchEdit->setToolTip(tip);
}

// 按列索引修改 Student 的对应字段 (badgeTable=true 时按胸卡列表列序)
static void setStudentFieldByCol(Student &s, int col, const QString &v, bool badgeTable)
{
    if (badgeTable) {
        // 胸卡表: 0选 1姓名 2班级 3专业部 4性别 5走读/住宿
        switch (col) {
        case 1: s.name = v; break;
        case 2: s.className = v; break;
        case 3: s.department = v; break;
        case 4: s.gender = v; break;
        case 5: s.boarding = v; break;
        default: break;
        }
    } else {
        // 人员表: 0勾选 1届数 2专业部 3班级 4姓名 5性别 6走读/住宿 7照片路径
        switch (col) {
        case 1: s.cohort = v; break;
        case 2: s.department = v; break;
        case 3: s.className = v; break;
        case 4: s.name = v; break;
        case 5: s.gender = v; break;
        case 6: s.boarding = v; break;
        case 7: s.photoPath = v; break;
        default: break;
        }
    }
}

// 按 id 打开学生编辑对话框 (胸卡列表右键"编辑该学生"用)
void MainWindow::editStudentById(int id, int focusField)
{
    if (id <= 0) return;
    Student src = m_db.get(id);
    if (src.id == 0) return;
    Student s = studentDialog(this, m_db, &src, focusField);
    if (s.id == -1 || s.name.isEmpty()) return;
    s.id = id;
    if (m_db.updateOne(s)) {
        prepareFiltersForEditedStudent(s);
        m_pendingBadgeFocusId = id;
        onRefresh();
        refreshBadgeList();
        logOperation(QStringLiteral("编辑学生"),
                     QStringLiteral("id=%1 -> %2 %3 %4").arg(id).arg(s.department, s.className, s.name));
    }
}

// 复制选中的单元格值: 单个值直接复制文本; 多个值以表格格式复制(纯文本 TSV + HTML 表格,
// 粘贴到 Excel/WPS 自动还原表格)
void MainWindow::copySelectedCells(QTableWidget *t)
{
    QList<QTableWidgetItem*> cells;
    for (auto *it : t->selectedItems())
        if (it->column() != 0 && !it->text().isEmpty()) cells.append(it);
    if (cells.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选中要复制的单元格"));
        return;
    }
    if (cells.size() == 1) {
        QApplication::clipboard()->setText(cells.first()->text());
        showTempStatus(QStringLiteral("已复制: %1").arg(cells.first()->text()));
    } else {
        // 按 行->列 组织网格
        QMap<int, QMap<int, QString>> grid;
        QList<int> rows;
        QList<int> colList;
        for (auto *it : cells) {
            grid[it->row()][it->column()] = it->text();
            if (!rows.contains(it->row())) rows.append(it->row());
            if (!colList.contains(it->column())) colList.append(it->column());
        }
        std::sort(rows.begin(), rows.end());
        std::sort(colList.begin(), colList.end());

        // 纯文本 TSV (粘贴到 Excel 可自动分列)
        QStringList tsvLines;
        for (int r : rows) {
            QStringList vals;
            for (int c : colList) vals << grid.value(r).value(c);
            tsvLines << vals.join(QStringLiteral("\t"));
        }
        // HTML 表格 (粘贴到 Excel/WPS 保留表格结构)
        QString html = QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"2\"><tr>");
        for (int c : colList) {
            QString h = t->horizontalHeaderItem(c) ? t->horizontalHeaderItem(c)->text() : QString();
            html += QStringLiteral("<th>%1</th>").arg(h.toHtmlEscaped());
        }
        html += QStringLiteral("</tr>");
        for (int r : rows) {
            html += QStringLiteral("<tr>");
            for (int c : colList)
                html += QStringLiteral("<td>%1</td>").arg(grid.value(r).value(c).toHtmlEscaped());
            html += QStringLiteral("</tr>");
        }
        html += QStringLiteral("</table>");

        auto *mime = new QMimeData;
        mime->setText(tsvLines.join(QStringLiteral("\n")));
        mime->setHtml(html);
        QApplication::clipboard()->setMimeData(mime);
        showTempStatus(QStringLiteral("已以表格格式复制 %1 个单元格值").arg(cells.size()));
    }
    logOperation(QStringLiteral("复制单元格"), QStringLiteral("%1 个值").arg(cells.size()));
}

// 批量修改选中的单元格值: 要求同一列(如同一批"姓名"或"走读/住宿"), 统一改为输入的新值
void MainWindow::batchEditCells(QTableWidget *t, bool fromBadge)
{
    QList<QTableWidgetItem*> cells;
    for (auto *it : t->selectedItems())
        if (it->column() != 0) cells.append(it);
    if (cells.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选中要修改的单元格"));
        return;
    }
    int col = cells.first()->column();
    for (auto *it : cells) {
        if (it->column() != col) {
            QMessageBox::warning(this, QStringLiteral("提示"),
                                 QStringLiteral("选中的单元格不在同一列, 无法统一批量修改。\n请只选择同一字段的多个值(如多个姓名)。"));
            return;
        }
    }
    QString colName = t->horizontalHeaderItem(col) ? t->horizontalHeaderItem(col)->text()
                                                   : QStringLiteral("该字段");
    bool ok = false;
    QString newVal = QInputDialog::getText(this, QStringLiteral("批量修改"),
        QStringLiteral("将选中 %1 个单元格的「%2」统一修改为:").arg(cells.size()).arg(colName),
        QLineEdit::Normal, QString(), &ok);
    if (!ok) return;
    newVal = newVal.trimmed();
    // 枚举字段校验
    if (colName == QStringLiteral("性别") && newVal != QStringLiteral("男") && newVal != QStringLiteral("女")) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("性别只能填: 男 或 女"));
        return;
    }
    if (colName == QStringLiteral("走读/住宿")
        && newVal != QStringLiteral("走读") && newVal != QStringLiteral("住宿")) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("走读/住宿只能填: 走读 或 住宿"));
        return;
    }

    int cnt = 0;
    QSet<int> done;
    for (auto *it : cells) {
        int id = t->item(it->row(), 0)->data(Qt::UserRole).toInt();
        if (id <= 0 || done.contains(id)) continue;
        done.insert(id);
        Student s = m_db.get(id);
        setStudentFieldByCol(s, col, newVal, fromBadge);
        if (m_db.updateOne(s)) cnt++;
    }
    onRefresh();
    refreshFilters();
    logOperation(QStringLiteral("批量修改单元格"),
                 QStringLiteral("字段=%1 新值=%2 成功=%3").arg(colName, newVal).arg(cnt));
    QMessageBox::information(this, QStringLiteral("完成"),
                             QStringLiteral("共 %1 个单元格, 成功修改 %2 处").arg(cells.size()).arg(cnt));
}

// ========== 设置: 主题 / Windows 窗口背景 / settings.json ==========

static QString settingsFilePath()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/settings.json");
}

void MainWindow::setupSystemTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        if (m_trayEnabledCheck) {
            m_trayEnabledCheck->setChecked(false);
            m_trayEnabledCheck->setEnabled(false);
            m_trayEnabledCheck->setToolTip(QStringLiteral("当前系统未提供可用的托盘区域"));
        }
        return;
    }
    if (!m_trayIcon) {
        m_trayIcon = new QSystemTrayIcon(this);
        QIcon icon = windowIcon();
        if (icon.isNull()) icon = style()->standardIcon(QStyle::SP_ComputerIcon);
        m_trayIcon->setIcon(icon);
        m_trayIcon->setToolTip(QStringLiteral("人员管理与胸卡制作 · %1")
                                   .arg(m_role == 0 ? QStringLiteral("管理端")
                                                    : QStringLiteral("登记端")));
        auto *menu = new QMenu(this);
        QAction *restore = menu->addAction(QStringLiteral("显示主窗口"));
        QAction *settings = menu->addAction(QStringLiteral("打开设置"));
        menu->addSeparator();
        QAction *quit = menu->addAction(QStringLiteral("退出程序"));
        connect(restore, &QAction::triggered, this, [this] {
            showNormal(); raise(); activateWindow();
        });
        connect(settings, &QAction::triggered, this, [this] {
            showNormal();
            if (m_tabs && m_tabIndexSettings >= 0) m_tabs->setCurrentIndex(m_tabIndexSettings);
            raise(); activateWindow();
        });
        connect(quit, &QAction::triggered, this, [this] {
            m_forceQuit = true;
            if (close()) qApp->quit();
            else m_forceQuit = false;
        });
        connect(m_trayIcon, &QSystemTrayIcon::activated, this,
                [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason != QSystemTrayIcon::Trigger
                && reason != QSystemTrayIcon::DoubleClick) return;
            if (isVisible() && !isMinimized()) hide();
            else { showNormal(); raise(); activateWindow(); }
        });
        m_trayIcon->setContextMenu(menu);
    }
    applyTraySettings();
    if (m_role == 0 && m_lastPendingChangeCount > 0)
        updatePendingChangeIndicators(m_lastPendingChangeCount);
}

void MainWindow::applyTraySettings()
{
    if (!m_trayIcon && m_trayEnabled) setupSystemTray();
    if (!m_trayIcon) return;
    m_trayIcon->setToolTip(QStringLiteral("人员管理与胸卡制作 · %1")
                               .arg(m_role == 0 ? QStringLiteral("管理端")
                                                : QStringLiteral("登记端")));
    m_trayIcon->setVisible(m_trayEnabled);
}

bool MainWindow::setAutoStartEnabled(bool enabled, QString *error)
{
#ifdef Q_OS_WIN
    QSettings runKey(QStringLiteral(
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        QSettings::NativeFormat);
    const QString valueName = QStringLiteral("BadgeSystem");
    if (enabled) {
        const QString command = QStringLiteral("\"%1\" --autostart")
                                    .arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
        runKey.setValue(valueName, command);
    } else {
        runKey.remove(valueName);
    }
    runKey.sync();
    if (runKey.status() != QSettings::NoError) {
        if (error) *error = QStringLiteral("无法写入当前用户的 Windows 启动项。请检查注册表权限。");
        return false;
    }
    return true;
#else
    Q_UNUSED(enabled);
    if (error) *error = QStringLiteral("当前版本仅实现 Windows 开机自启动。");
    return false;
#endif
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

bool MainWindow::settingsHaveUnsavedChanges() const
{
    if (!m_themeCombo || !m_applySettingsBtn) return false;
    const auto normalizedPath = [](const QString &path) {
        return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed())).toLower();
    };
    return m_themeCombo->currentData().toInt() != m_themeMode
        || m_backdropCombo->currentData().toInt() != m_backdropType
        || m_trayEnabledCheck->isChecked() != m_trayEnabled
        || m_closeToTrayCheck->isChecked() != m_closeToTray
        || m_autoStartCheck->isChecked() != m_autoStart
        || normalizedPath(m_databaseDirEdit->text()) != normalizedPath(m_databaseDir)
        || qRound(m_cardPriceSpin->value() * 100.0) != m_cardPriceCents
        || qRound(m_shellPriceSpin->value() * 100.0) != m_shellPriceCents
        || qRound(m_ropePriceSpin->value() * 100.0) != m_ropePriceCents
        || qRound(m_photoPriceSpin->value() * 100.0) != m_photoPriceCents
        || (m_deleteTaskPasswordEdit
            && m_deleteTaskPasswordEdit->text() != m_deleteTaskPassword)
        || (m_networkPortSpin
            && m_networkPortSpin->value() != (m_role == 0 ? m_masterPort : m_slavePort));
}

void MainWindow::restoreSettingsEditors()
{
    if (!m_themeCombo) return;
    m_themeCombo->setCurrentIndex(m_themeCombo->findData(m_themeMode));
    m_backdropCombo->setCurrentIndex(m_backdropCombo->findData(m_backdropType));
    m_trayEnabledCheck->setChecked(m_trayEnabled);
    m_closeToTrayCheck->setChecked(m_closeToTray);
    m_autoStartCheck->setChecked(m_autoStart);
    m_databaseDirEdit->setText(QDir::toNativeSeparators(m_databaseDir));
    m_cardPriceSpin->setValue(m_cardPriceCents / 100.0);
    m_shellPriceSpin->setValue(m_shellPriceCents / 100.0);
    m_ropePriceSpin->setValue(m_ropePriceCents / 100.0);
    m_photoPriceSpin->setValue(m_photoPriceCents / 100.0);
    if (m_deleteTaskPasswordEdit) m_deleteTaskPasswordEdit->setText(m_deleteTaskPassword);
    if (m_networkPortSpin)
        m_networkPortSpin->setValue(m_role == 0 ? m_masterPort : m_slavePort);
}

bool MainWindow::confirmPendingSettings()
{
    if (!settingsHaveUnsavedChanges()) return true;
    QMessageBox box(QMessageBox::Question, QStringLiteral("设置尚未保存"),
                    QStringLiteral("设置中的项目已经修改，是否保存并应用？"),
                    QMessageBox::NoButton, this);
    QPushButton *save = box.addButton(QStringLiteral("保存并应用"), QMessageBox::AcceptRole);
    QPushButton *discard = box.addButton(QStringLiteral("放弃修改"), QMessageBox::DestructiveRole);
    box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    box.setDefaultButton(save);
    box.exec();
    if (box.clickedButton() == save) {
        m_applySettingsBtn->click();
        return !settingsHaveUnsavedChanges();
    }
    if (box.clickedButton() == discard) {
        restoreSettingsEditors();
        return true;
    }
    return false;
}

void MainWindow::loadSettings()
{
    QFile f(settingsFilePath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    if (obj.contains(QStringLiteral("theme_mode")))
        m_themeMode = obj.value(QStringLiteral("theme_mode")).toInt();
    if (obj.contains(QStringLiteral("backdrop_type")))
        m_backdropType = obj.value(QStringLiteral("backdrop_type")).toInt();
    if (m_themeMode < 0 || m_themeMode > 2) m_themeMode = 2;
    if (m_backdropType < 0 || m_backdropType > 5) m_backdropType = 0;
    // 主从机角色相关
    if (obj.contains(QStringLiteral("role")))
        m_role = obj.value(QStringLiteral("role")).toInt() == 1 ? 1 : 0;
    if (obj.contains(QStringLiteral("master_port")))
        m_masterPort = obj.value(QStringLiteral("master_port")).toInt();
    if (m_masterPort < 1024 || m_masterPort > 65535) m_masterPort = 17777;
    m_slaveHost = obj.value(QStringLiteral("slave_host")).toString().trimmed();
    if (obj.contains(QStringLiteral("slave_port")))
        m_slavePort = obj.value(QStringLiteral("slave_port")).toInt();
    if (m_slavePort < 1024 || m_slavePort > 65535) m_slavePort = 17777;
    m_slaveId = obj.value(QStringLiteral("slave_id")).toString();
    auto readPrice = [&obj](const char *key, int fallback) {
        const int value = obj.value(QLatin1String(key)).toInt(fallback);
        return qBound(0, value, 99900);
    };
    m_cardPriceCents = readPrice("card_price_cents", 500);
    m_shellPriceCents = readPrice("shell_price_cents", 300);
    m_ropePriceCents = readPrice("rope_price_cents", 200);
    m_photoPriceCents = readPrice("photo_price_cents", 500);
    m_deleteTaskPassword = obj.value(QStringLiteral("delete_task_password")).toString();
    m_databaseDir = obj.value(QStringLiteral("database_directory")).toString().trimmed();
    m_trayEnabled = obj.value(QStringLiteral("tray_enabled")).toBool(true);
    m_closeToTray = obj.value(QStringLiteral("close_to_tray")).toBool(true);
    m_autoStart = obj.value(QStringLiteral("auto_start")).toBool(false);
}

void MainWindow::saveSettings()
{
    QJsonObject obj;
    obj[QStringLiteral("theme_mode")] = m_themeMode;
    obj[QStringLiteral("backdrop_type")] = m_backdropType;
    obj[QStringLiteral("role")] = m_role;
    obj[QStringLiteral("master_port")] = m_masterPort;
    obj[QStringLiteral("slave_host")] = m_slaveHost;
    obj[QStringLiteral("slave_port")] = m_slavePort;
    obj[QStringLiteral("slave_id")] = m_slaveId;
    obj[QStringLiteral("card_price_cents")] = m_cardPriceCents;
    obj[QStringLiteral("shell_price_cents")] = m_shellPriceCents;
    obj[QStringLiteral("rope_price_cents")] = m_ropePriceCents;
    obj[QStringLiteral("photo_price_cents")] = m_photoPriceCents;
    obj[QStringLiteral("delete_task_password")] = m_deleteTaskPassword;
    obj[QStringLiteral("database_directory")] = m_databaseDir;
    obj[QStringLiteral("tray_enabled")] = m_trayEnabled;
    obj[QStringLiteral("close_to_tray")] = m_closeToTray;
    obj[QStringLiteral("auto_start")] = m_autoStart;
    QFile f(settingsFilePath());
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(obj).toJson());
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

// 应用主题: 0=亮色 1=暗色 2=跟随系统
void MainWindow::applyTheme(int themeMode)
{
    bool dark = false;
    if (themeMode == 1) {
        dark = true;
    } else if (themeMode == 2) {
        // 跟随系统: 自动检测 Windows 深浅色设置
        Qt::ColorScheme cs = QGuiApplication::styleHints()->colorScheme();
        dark = (cs == Qt::ColorScheme::Dark);
    }
    // 仅在需要时切换样式, 避免每次都强制全应用 polish 造成控件重排/重叠
    if (qApp->style()->objectName() != QStringLiteral("fusion"))
        qApp->setStyle(QStringLiteral("Fusion"));

    // 透明背景(Mica/Acrylic等)下切换主题容易残留旧帧导致文字/控件重叠:
    // 先恢复不透明 -> 应用配色 -> 强制全窗口重绘 -> 再恢复透明并重设背景材质
    bool wasTranslucent = testAttribute(Qt::WA_TranslucentBackground);
    if (wasTranslucent)
        setAttribute(Qt::WA_TranslucentBackground, false);

    if (dark) {
        // VSCode 暗色风格: 以纯黑(#1e1e1e)为主
        QPalette p = qApp->style()->standardPalette();
        p.setColor(QPalette::Window, QColor(30, 30, 30));          // #1e1e1e
        p.setColor(QPalette::WindowText, QColor(212, 212, 212));   // #d4d4d4
        p.setColor(QPalette::Base, QColor(37, 37, 38));            // #252526 输入/表格底
        p.setColor(QPalette::AlternateBase, QColor(45, 45, 48));
        p.setColor(QPalette::Text, QColor(212, 212, 212));
        p.setColor(QPalette::Button, QColor(51, 51, 51));          // #333333
        p.setColor(QPalette::ButtonText, QColor(212, 212, 212));
        p.setColor(QPalette::BrightText, QColor(255, 100, 100));
        p.setColor(QPalette::Highlight, QColor(0, 122, 204));      // #007acc VSCode 蓝
        p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipBase, QColor(37, 37, 38));
        p.setColor(QPalette::ToolTipText, QColor(212, 212, 212));
        p.setColor(QPalette::PlaceholderText, QColor(128, 128, 128));
        p.setColor(QPalette::Link, QColor(79, 140, 201));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(110, 110, 110));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(110, 110, 110));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(110, 110, 110));
        qApp->setPalette(p);
        // QSS 补充细节: 仅设置结构型控件(菜单/表头/滚动条/下拉弹窗等),
        // 不再给 QLineEdit/QComboBox/QSpinBox 设置背景边框,
        // 避免 editable 下拉框/数字框的内嵌编辑框被二次套用样式导致文字与边框重叠
        qApp->setStyleSheet(QStringLiteral(
            "QTabWidget#mainWorkspaceTabs{background:#1e1e1e;}"
            "QMenuBar{background:#1e1e1e;color:#d4d4d4;}"
            "QMenuBar::item:selected{background:#3c3c3c;}"
            "QMenu{background:#252526;color:#d4d4d4;border:1px solid #3c3c3c;}"
            "QMenu::item:selected{background:#094771;}"
            "QHeaderView::section{background:#252526;color:#d4d4d4;border:none;border-right:1px solid #3c3c3c;border-bottom:1px solid #3c3c3c;}"
            "QTableWidget,QTableView{gridline-color:#3c3c3c;}"
            // 表格选中柔和色(VSCode 风格), 替代刺眼的纯蓝填充
            "QTableView::item:selected{background:#264f78;color:#ffffff;}"
            "QTableView::item:selected:!active{background:#37373d;color:#d4d4d4;}"
            // 页面容器必须填充实心背景: 透明背景(Mica/Acrylic)下若 pane 透明, 切换标签页时
            // 旧页面内容不擦除会残留堆叠(日志页在最底层/控件相互覆盖)
            "QTabWidget::pane{background:#1e1e1e;border:1px solid #3c3c3c;}"
            "QTabBar{background:#1e1e1e;}"
            "QTabBar::tab{background:#2d2d30;color:#969696;padding:6px 14px;border:none;}"
            "QTabBar::tab:selected{background:#1e1e1e;color:#ffffff;}"
            "QComboBox QAbstractItemView{background:#252526;color:#d4d4d4;selection-background-color:#094771;}"
            "QGroupBox{border:1px solid #3c3c3c;margin-top:12px;}"
            "QGroupBox::title{subcontrol-origin:margin;left:8px;padding:0 4px;color:#d4d4d4;}"
            "QScrollBar:vertical{background:#1e1e1e;width:12px;margin:0;}"
            "QScrollBar::handle:vertical{background:#3c3c3c;min-height:30px;border-radius:6px;}"
            "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}"
            "QScrollBar:horizontal{background:#1e1e1e;height:12px;margin:0;}"
            "QScrollBar::handle:horizontal{background:#3c3c3c;min-width:30px;border-radius:6px;}"
            "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{width:0;}"
            "QStatusBar{background:#007acc;color:#ffffff;}"
            "QFrame#badgeZoomOverlay{background:rgba(30,30,30,225);border:1px solid #666;border-radius:7px;}"
            "QToolTip{background:#252526;color:#d4d4d4;border:1px solid #3c3c3c;}"));
    } else {
        // VSCode 亮色风格: 以白色为主
        // 从 Fusion 标准调色板重新开始，避免暗色主题中未显式覆盖的 Mid/Dark/Shadow
        // 等角色残留在 TabBar、边框和滑块上。
        QPalette p = qApp->style()->standardPalette();
        p.setColor(QPalette::Window, QColor(255, 255, 255));
        p.setColor(QPalette::WindowText, QColor(51, 51, 51));
        p.setColor(QPalette::Base, QColor(255, 255, 255));
        p.setColor(QPalette::AlternateBase, QColor(245, 245, 245));
        p.setColor(QPalette::Text, QColor(51, 51, 51));
        p.setColor(QPalette::Button, QColor(243, 243, 243));
        p.setColor(QPalette::ButtonText, QColor(51, 51, 51));
        p.setColor(QPalette::BrightText, QColor(200, 0, 0));
        p.setColor(QPalette::Highlight, QColor(0, 122, 204));
        p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipBase, QColor(255, 255, 255));
        p.setColor(QPalette::ToolTipText, QColor(51, 51, 51));
        p.setColor(QPalette::PlaceholderText, QColor(150, 150, 150));
        p.setColor(QPalette::Link, QColor(0, 102, 204));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(160, 160, 160));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(160, 160, 160));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(160, 160, 160));
        qApp->setPalette(p);
        // 亮色: 状态栏 VSCode 蓝 + 页面容器实心白底(防止透明背景下切换标签页残留覆盖)
        //       + 表格选中柔和淡蓝
        qApp->setStyleSheet(QStringLiteral(
            "QTabWidget#mainWorkspaceTabs{background:#ffffff;}"
            "QStatusBar{background:#007acc;color:#ffffff;}"
            "QTabWidget::pane{background:#ffffff;border:1px solid #e0e0e0;}"
            "QTabBar{background:#f3f3f3;}"
            "QTabBar::tab{background:#e7e7e7;color:#555;padding:6px 14px;border:none;border-right:1px solid #d6d6d6;}"
            "QTabBar::tab:selected{background:#ffffff;color:#111;}"
            "QTabBar::tab:hover:!selected{background:#ededed;color:#222;}"
            "QMenuBar{background:#f3f3f3;color:#333;}"
            "QMenu{background:#ffffff;color:#333;border:1px solid #ccc;}"
            "QMenu::item:selected{background:#cce8ff;}"
            "QHeaderView::section{background:#f3f3f3;color:#333;border:none;border-right:1px solid #ddd;border-bottom:1px solid #ddd;}"
            "QComboBox QAbstractItemView{background:#ffffff;color:#333;selection-background-color:#cce8ff;selection-color:#111;}"
            "QGroupBox{border:1px solid #d4d4d4;margin-top:12px;}"
            "QGroupBox::title{subcontrol-origin:margin;left:8px;padding:0 4px;color:#333;}"
            "QTableView::item:selected{background:#cce8ff;color:#1a1a1a;}"
            "QTableView::item:selected:!active{background:#e8f1fa;color:#333333;}"
            "QFrame#badgeZoomOverlay{background:rgba(255,255,255,235);border:1px solid #aaa;border-radius:7px;}"));
    }

    if (m_tabs && m_tabs->tabBar()) {
        QPalette tabPalette = m_tabs->palette();
        const QColor workspaceColor = dark ? QColor(30, 30, 30) : QColor(255, 255, 255);
        tabPalette.setColor(QPalette::Window, workspaceColor);
        tabPalette.setColor(QPalette::Base, workspaceColor);
        m_tabs->setPalette(tabPalette);
        m_tabs->setAutoFillBackground(true);
        m_tabs->tabBar()->setPalette(tabPalette);
        m_tabs->tabBar()->setAutoFillBackground(true);
        m_tabs->tabBar()->style()->unpolish(m_tabs->tabBar());
        m_tabs->tabBar()->style()->polish(m_tabs->tabBar());
        m_tabs->style()->unpolish(m_tabs);
        m_tabs->style()->polish(m_tabs);
        m_tabs->tabBar()->update();
        m_tabs->update();
    }

    // 强制全窗口(含子控件)重绘, 消除切换残留/重叠
    const auto widgets = findChildren<QWidget*>();
    for (QWidget *w : widgets) w->update();
    update();

    // 同步 DWM 标题栏/边框深浅色
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    BOOL dm = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm)); // DWMWA_USE_IMMERSIVE_DARK_MODE
#endif

    // 恢复透明背景并重设窗口背景材质
    if (wasTranslucent) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        applyWindowBackdrop(m_backdropType);
    }
}

// 应用 Windows 窗口背景材质:
//   0=无  1=Mica  2=Mica Alt  3=Acrylic(亚克力)  4=Tabbed(选项卡背景)  5=自动(系统默认)
void MainWindow::applyWindowBackdrop(int type)
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    bool transparent = false;
    bool ok = true;

    // 根据当前主题选择亚克力着色(暗色=黑色着色, 亮色=白色着色)
    bool dark = (m_themeMode == 1)
        || (m_themeMode == 2 && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);

    if (type == 0) {
        // 无: DWM None
        DWORD b = 1; // DWMSBT_NONE
        DwmSetWindowAttribute(hwnd, 38, &b, sizeof(b));
    } else if (type == 5) {
        // 自动: 系统默认
        DWORD b = 0; // DWMSBT_AUTO
        DwmSetWindowAttribute(hwnd, 38, &b, sizeof(b));
    } else if (type == 1 || type == 2 || type == 4) {
        // Mica=2 / Mica Alt=3 / Tabbed=4 (DWMWA_SYSTEMBACKDROP_TYPE=38, Win11 22000+)
        DWORD b = (type == 1) ? 2 : (type == 2) ? 3 : 4;
        HRESULT hr = DwmSetWindowAttribute(hwnd, 38, &b, sizeof(b));
        if (FAILED(hr)) {
            ok = false;
        } else {
            transparent = true;
        }
    } else if (type == 3) {
        // Acrylic(亚克力): SetWindowCompositionAttribute / WCA_ACCENT_POLICY(19) / ACCENT_ENABLE_ACRYLICBLURBEHIND(4)
        // (Win10 1803+ 可用, Win11 继续支持)
        typedef struct { DWORD nAccentState; DWORD nFlags; DWORD nColor; DWORD nAnimationId; } AcrylicAccentPolicy;
        typedef struct { DWORD nAttribute; PVOID pData; ULONG ulDataSize; } AcrylicAttrData;
        typedef BOOL (WINAPI *FnSetWindowCompositionAttribute)(HWND, AcrylicAttrData*);
        HMODULE hUser = GetModuleHandleW(L"user32.dll");
        if (hUser) {
            FnSetWindowCompositionAttribute fn =
                (FnSetWindowCompositionAttribute)GetProcAddress(hUser, "SetWindowCompositionAttribute");
            if (fn) {
                // 0x00AABBGGRR: alpha 0xCC(80%) + 着色色(暗色黑/亮色白)
                AcrylicAccentPolicy policy = { 4, 2, dark ? 0xCC000000u : 0xCCFFFFFFu, 0 };
                AcrylicAttrData data = { 19, &policy, sizeof(policy) };
                if (!fn(hwnd, &data)) ok = false;
                else transparent = true;
            } else {
                ok = false;
            }
        } else {
            ok = false;
        }
    }

    setAttribute(Qt::WA_TranslucentBackground, transparent);
    if (!ok) {
        showTempStatus(QStringLiteral("当前系统不支持该背景效果(需 Windows 11 / Win10 1803+)"));
    }
    update();
#else
    Q_UNUSED(type);
#endif
}

// ========== 主从机: 角色 / 网络 ==========

// 配件列表显示文本
static QString accessoriesText(const QStringList &acc)
{
    return acc.isEmpty() ? QStringLiteral("-") : acc.join(QStringLiteral("、"));
}

static void applyTaskRowStatusColor(QTableWidget *table, int row, const QString &status)
{
    if (!table || row < 0) return;
    const QColor color = status == QStringLiteral("已完成")
        ? QColor(42, 170, 96, 76)      // 已完成：绿色
        : QColor(235, 143, 38, 76);    // 所有待完成状态：橙色
    for (int column = 0; column < table->columnCount(); ++column) {
        if (QTableWidgetItem *item = table->item(row, column))
            item->setBackground(color);
    }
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
    setWindowTitle(QStringLiteral("人员管理与胸卡制作 v2.4 · %1")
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
    if (m_paymentSettingsGroup) m_paymentSettingsGroup->setVisible(m_role == 0);
    if (m_deleteTaskPasswordEdit) m_deleteTaskPasswordEdit->setEnabled(m_role == 0);
    if (m_masterIpEdit) m_masterIpEdit->setText(m_slaveHost);
    if (m_connectionPortLabel)
        m_connectionPortLabel->setText(QStringLiteral("端口: %1").arg(m_slavePort));

    ensureNetworkObjects();
    if (m_role == 0) {
        if (!m_netServer->start(m_masterPort))
            showTempStatus(QStringLiteral("监听端口 %1 失败，端口可能已被占用").arg(m_masterPort));
        updateListenUi();
        refreshSlaveList();
        refreshPrintTasks();
        onRefresh(); // 主机人员库可能已变化
    } else {
        updateListenUi();
        m_netClient->setServer(m_slaveHost, m_slavePort);
        m_netClient->setIdentity(m_slaveId, m_slaveName);
        if (!m_slaveHost.isEmpty())
            m_netClient->connectToServer(); // 上线自动连主机 (断线指数退避重连)
        updateConnectUi();
        refreshRegRecords();
        if (!m_proofUploadServer) {
            m_proofUploadServer = new ProofUploadServer(this);
            connect(m_proofUploadServer, &ProofUploadServer::proofReceived, this,
                    [this](const QString &path, const QString &originalName) {
                if (m_role != 1 || !m_regProofEdit) return;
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
                m_proofUploadStateLabel->setStyleSheet(listening
                    ? QStringLiteral("color:#4caf50;") : QStringLiteral("color:#d88a35;"));
            });
        }
        if (!m_proofUploadServer->start(m_slaveId, m_slaveName, m_databaseDir)
            && m_proofUploadStateLabel) {
            m_proofUploadStateLabel->setText(
                QStringLiteral("手机证明上传：%1").arg(m_proofUploadServer->lastError()));
        }
        // 等收到 welcome 后由 onClientReadyChanged 统一拉取，
        // 避免 TCP 连接中连续弹“未连接主机”提示。
    }

    updateRegistrationConnectionPlacement();

    saveSettings();
    if (m_trayIcon) applyTraySettings();
    updateTabStatus();
}

bool MainWindow::ensureNetworkObjects()
{
    bool created = false;
    if (!m_netServer) {
        m_netServer = new NetServer(this);
        connect(m_netServer, &NetServer::slaveConnected, this, &MainWindow::onSlaveConnected);
        connect(m_netServer, &NetServer::slaveDisconnected, this, &MainWindow::onSlaveDisconnected);
        connect(m_netServer, &NetServer::messageReceived, this, &MainWindow::onMasterMessage);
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
        created = true;
    }
    return created;
}

QString MainWindow::localIpSummary() const
{
    const QStringList ips = localIpv4Addresses();
    return ips.isEmpty() ? QStringLiteral("(未检测到局域网 IP)") : ips.join(QStringLiteral("  "));
}

void MainWindow::updateListenUi()
{
    if (!m_listenBtn) return;
    bool on = m_netServer && m_netServer->isListening();
    m_listenBtn->setText(on ? QStringLiteral("停止监听") : QStringLiteral("开始监听"));
    if (m_localIpLabel) m_localIpLabel->setText(localIpSummary()); // 联网后自动获取本机 IP
    if (on) {
        m_serverStateLabel->setStyleSheet(QStringLiteral("color:#4caf50;font-weight:bold;"));
        m_serverStateLabel->setText(QStringLiteral("● 监听中 :%1 · 等待登记端接入").arg(m_masterPort));
    } else {
        m_serverStateLabel->setStyleSheet(QStringLiteral("color:#888;"));
        m_serverStateLabel->setText(QStringLiteral("● 未监听"));
    }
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

void MainWindow::refreshSlaveList()
{
    if (!m_slaveList) return;
    m_slaveList->clear();
    if (m_netServer)
        m_slaveList->addItems(m_netServer->connectedSlaveNames());
}

void MainWindow::onSlaveConnected(const QString &id, const QString &name, const QString &peer)
{
    refreshSlaveList();
    if (m_netServer) m_netServer->pushToSlave(id, paymentConfigMessage());
    logOperation(QStringLiteral("登记端接入"),
                  QStringLiteral("%1 (%2) @ %3").arg(name, id.left(8), peer));
    showTempStatus(QStringLiteral("登记端「%1」已接入").arg(name));
}

void MainWindow::onSlaveDisconnected(const QString &id)
{
    refreshSlaveList();
    logOperation(QStringLiteral("登记端断开"), id.left(8));
}

// ========== 主机: 打印任务页 ==========

// 打印任务页右侧胸卡预览: 当前选中任务 → 用胸卡制作同一版面(m_maker)生成预览
void MainWindow::updateTaskPreview()
{
    if (!m_taskPreviewLabel) return;
    int r = m_taskTable->currentRow();
    if (r < 0) {
        m_taskPreviewLabel->setText(QStringLiteral("选中左侧任务行查看胸卡预览"));
        m_taskPreviewLabel->setPixmap(QPixmap());
        return;
    }
    auto *nameItem = m_taskTable->item(r, 1);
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
    QSet<QString> checkedTaskKeys;
    for (int row = 0; row < m_taskTable->rowCount(); ++row) {
        const auto *item = m_taskTable->item(row, 0);
        if (item && item->checkState() == Qt::Checked)
            checkedTaskKeys.insert(item->data(Qt::UserRole).toString());
    }
    QString activeTaskKey;
    if (m_taskTable->currentRow() >= 0) {
        const auto *item = m_taskTable->item(m_taskTable->currentRow(), 1);
        if (item) activeTaskKey = item->data(Qt::UserRole).toString();
    }
    const bool sortingWasEnabled = m_taskTable->isSortingEnabled();
    const int sortSection = m_taskTable->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder sortOrder = m_taskTable->horizontalHeader()->sortIndicatorOrder();
    QString boarding;
    if (m_btnBoardingDay->isChecked()) boarding = QStringLiteral("走读");
    else if (m_btnBoardingBoard->isChecked()) boarding = QStringLiteral("住宿");
    QString status = m_taskStatusCombo->currentData().toString();
    const QString reason = m_taskReasonCombo ? m_taskReasonCombo->currentData().toString()
                                              : QString();
    QString kw = m_taskSearchEdit->text().trimmed();

    const QVector<TaskProto::PrintTask> allTasks = m_db.printTasks();
    if (m_taskTabDot) {
        bool hasPendingTask = false;
        for (const TaskProto::PrintTask &task : allTasks) {
            if (task.status != QStringLiteral("已完成")
                && task.status != QStringLiteral("已覆盖")
                && task.status != QStringLiteral("审核驳回")) {
                hasPendingTask = true;
                break;
            }
        }
        m_taskTabDot->setVisible(hasPendingTask);
    }
    QVector<TaskProto::PrintTask> tasks;
    for (const TaskProto::PrintTask &task : allTasks) {
        if (!status.isEmpty() && task.status != status) continue;
        if (task.status == QStringLiteral("待审核")
            || task.status == QStringLiteral("已覆盖")) continue;
        if (!reason.isEmpty() && task.reason != reason) continue;
        Student linked = task.studentId > 0 ? m_db.get(task.studentId) : Student{};
        const QString liveName = linked.id > 0 ? linked.name : task.name;
        const QString liveClass = linked.id > 0 ? linked.className : task.className;
        const QString liveDepartment = linked.id > 0 ? linked.department : task.department;
        const QString liveBoarding = linked.id > 0 ? linked.boarding : task.boarding;
        if (!boarding.isEmpty() && liveBoarding != boarding) continue;
        if (!kw.isEmpty() && !liveName.contains(kw, Qt::CaseInsensitive)
            && !liveClass.contains(kw, Qt::CaseInsensitive)
            && !liveDepartment.contains(kw, Qt::CaseInsensitive)
            && !task.source.contains(kw, Qt::CaseInsensitive)) continue;
        tasks.append(task);
    }
    m_taskTable->blockSignals(true);
    m_taskTable->setSortingEnabled(false);
    m_taskTable->setRowCount(tasks.size());
    for (int i = 0; i < tasks.size(); ++i) {
        const auto &t = tasks[i];
        const Student linked = t.studentId > 0 ? m_db.get(t.studentId) : Student{};
        const QString liveName = linked.id > 0 ? linked.name : t.name;
        const QString liveClass = linked.id > 0 ? linked.className : t.className;
        const QString liveDepartment = linked.id > 0 ? linked.department : t.department;
        const QString liveBoarding = linked.id > 0 ? linked.boarding : t.boarding;
        auto *chk = new QTableWidgetItem;
        chk->setCheckState(checkedTaskKeys.contains(t.taskKey) ? Qt::Checked : Qt::Unchecked);
        chk->setFlags(chk->flags() | Qt::ItemIsUserCheckable);
        chk->setData(Qt::UserRole, t.taskKey);
        m_taskTable->setItem(i, 0, chk);
        auto *name = new QTableWidgetItem(liveName);
        name->setData(Qt::UserRole, t.taskKey);
        m_taskTable->setItem(i, 1, name);
        m_taskTable->setItem(i, 2, new QTableWidgetItem(liveClass));
        m_taskTable->setItem(i, 3, new QTableWidgetItem(liveDepartment));
        m_taskTable->setItem(i, 4, new QTableWidgetItem(liveBoarding));
        m_taskTable->setItem(i, 5, new QTableWidgetItem(accessoriesText(t.accessories)));
        m_taskTable->setItem(i, 6, new QTableWidgetItem(t.paid ? QStringLiteral("是") : QStringLiteral("否")));
        m_taskTable->setItem(i, 7, new QTableWidgetItem(t.remark));
        m_taskTable->setItem(i, 8, new QTableWidgetItem(t.reason));
        auto *proof = new QTableWidgetItem(t.proofPath.isEmpty()
                                               ? QString()
                                               : QFileInfo(t.proofPath).fileName());
        proof->setData(Qt::UserRole, t.proofPath);
        m_taskTable->setItem(i, 9, proof);
        m_taskTable->setItem(i, 10, new QTableWidgetItem(t.source));
        auto *st = new QTableWidgetItem(t.status);
        m_taskTable->setItem(i, 11, st);
        m_taskTable->setItem(i, 12, new QTableWidgetItem(t.submittedAt));
        applyTaskRowStatusColor(m_taskTable, i, t.status);
    }
    if (sortingWasEnabled) {
        m_taskTable->setSortingEnabled(true);
        if (sortSection >= 0) m_taskTable->sortItems(sortSection, sortOrder);
    }
    m_taskTable->blockSignals(false);
    int activeRow = -1;
    if (!activeTaskKey.isEmpty()) {
        for (int row = 0; row < m_taskTable->rowCount(); ++row) {
            const auto *item = m_taskTable->item(row, 1);
            if (item && item->data(Qt::UserRole).toString() == activeTaskKey) {
                activeRow = row;
                break;
            }
        }
    }
    if (activeRow >= 0) m_taskTable->setCurrentCell(activeRow, 0);
    else if (!tasks.isEmpty()) m_taskTable->setCurrentCell(0, 0);
    if (m_tabs->currentIndex() == m_tabIndexTask)
        updateTabStatus();
    updateTaskPreview(); // 刷新表格后同步右侧预览
    refreshChangeRequests();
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

void MainWindow::updatePendingChangeIndicators(int count)
{
    count = qMax(0, count);
    if (m_changeRequestBadge) {
        m_changeRequestBadge->setText(count > 99 ? QStringLiteral("99+")
                                                  : QString::number(count));
        m_changeRequestBadge->setToolTip(
            QStringLiteral("有 %1 条人员信息变更待审核").arg(count));
        m_changeRequestBadge->setVisible(count > 0);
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
    PrintPreviewDialog dlg(images, names, this);
    if (dlg.exec() != QDialog::Accepted) return;

    QString err;
    if (!sendBadgesToPrinter(images, dlg.printerName(), dlg.copies(),
                             dlg.offsetXMm(), dlg.offsetYMm(), &err)) {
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
    okBtn->setStyleSheet(QStringLiteral("font-weight:bold;color:#fff;background:#2f7cd6;padding:4px 16px;border-radius:3px;"));
    QPushButton *errBtn = box.addButton(QStringLiteral("打印出错"), QMessageBox::NoRole);
    box.exec();

    if (box.clickedButton() == okBtn) {
        markTasksFinished(printable, true); // 同步从机 → 已完成
        logOperation(QStringLiteral("打印任务完成"),
                     QStringLiteral("%1 张 (打印机:%2 份数:%3) 人员明细=%4 任务明细=%5")
                         .arg(printable.size()).arg(dlg.printerName()).arg(dlg.copies())
                         .arg(studentPrintDetails(printableStudents), taskPrintDetails(printable)));
        showTempStatus(QStringLiteral("%1 个任务已完成，已同步登记端").arg(printable.size()));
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
                              QStringLiteral("将 %1 个任务标记为“已完成”并同步登记端？").arg(tasks.size()))
        != QMessageBox::Yes)
        return;
    markTasksFinished(tasks, true);
    logOperation(QStringLiteral("手动标记已完成"), QStringLiteral("%1 个任务").arg(tasks.size()));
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
    const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString proofRoot = QDir::cleanPath(QDir(m_databaseDir).filePath(QStringLiteral(".proofs")));
    const QString inboxRoot = QDir::cleanPath(QDir(m_databaseDir).filePath(QStringLiteral(".proof-inbox")));
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity sensitivity = Qt::CaseSensitive;
#endif
    const auto within = [&](const QString &root) {
        return absolute.startsWith(root + QDir::separator(), sensitivity);
    };
    if (!within(proofRoot) && !within(inboxRoot)) return; // 永不删除用户自行选择的源图片。
    for (const auto &other : m_db.printTasks()) {
        if (QDir::cleanPath(QFileInfo(other.proofPath).absoluteFilePath())
            .compare(absolute, sensitivity) == 0)
            return; // 仍被其他任务引用。
    }
    QFile::remove(absolute);
}

void MainWindow::onDeleteTasks()
{
    auto tasks = checkedPrintTasks(false);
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
}

void MainWindow::markTasksFinished(const QVector<TaskProto::PrintTask> &tasks, bool pushSlave)
{
    QString now = TaskProto::nowString();
    for (const auto &t : tasks) {
        m_db.updatePrintTaskStatus(t.taskKey, QStringLiteral("已完成"), now);
        if (pushSlave && !t.slaveId.isEmpty() && m_netServer) {
            // 从机离线也没关系: 上线 sync_request 会拿到权威状态
            m_netServer->pushToSlave(t.slaveId,
                                     TaskProto::makeTaskStatus(t.taskKey, QStringLiteral("已完成"), now));
        }
    }
    QVector<TaskProto::PrintTask> completed;
    for (const auto &task : tasks) {
        const TaskProto::PrintTask stored = m_db.printTask(task.taskKey);
        if (!stored.taskKey.isEmpty()) completed.append(stored);
    }
    if (!completed.isEmpty())
        recordTaskUndo(QStringLiteral("标记任务已完成"), tasks, completed);
    refreshPrintTasks();
}

// 主机收到从机提交的登记任务: 幂等入库 + 冲突检测(需管理员确认)
void MainWindow::handleMasterSubmit(const QString &slaveId, const QJsonObject &msg)
{
    TaskProto::PrintTask t = TaskProto::taskFromJson(msg.value(QStringLiteral("task")).toObject());
    if (t.taskKey.isEmpty()) t.taskKey = TaskProto::newTaskKey();
    if (!t.paid) {
        if (m_netServer)
            m_netServer->pushToSlave(slaveId, TaskProto::makeAckTask(
                t.taskKey, false, QString(), QStringLiteral("任务尚未确认付款")));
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
        QFile proofFile(target);
        if (!proofFile.open(QIODevice::WriteOnly)
            || proofFile.write(t.proofImageData) != t.proofImageData.size()) {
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
    if (t.status.isEmpty() || t.status == QStringLiteral("已提交"))
        t.status = QStringLiteral("待打印");
    t.slaveId = slaveId;
    if (t.source.isEmpty() && m_netServer) t.source = m_netServer->slaveName(slaveId);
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
    if (item.type >= 0) m_conflictQueue.append(item);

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
    if (!saved)
        logOperation(QStringLiteral("任务保存失败"),
                     QStringLiteral("%1: %2").arg(t.name, m_db.lastError()));
    if (saved) {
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
                     .arg(t.name, t.className, t.boarding, accessoriesText(t.accessories), t.source));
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
        if (t.taskKey.isEmpty()) {
            u.insert(QStringLiteral("status"), QStringLiteral("resend")); // 主机没有: 让从机重发
        } else {
            u.insert(QStringLiteral("status"), t.status);
            u.insert(QStringLiteral("finished_at"), t.finishedAt);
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

        if (item.type == 0) {
            // 信息不一致: 走读↔住宿 / 班级变更
            const Student &s = item.candidates.first();
            QStringList diffs;
            if (s.className != t.className)
                diffs << QStringLiteral("班级: 数据库「%1」→ 登记「%2」").arg(s.className, t.className);
            if (s.boarding != t.boarding)
                diffs << QStringLiteral("走读/住宿: 数据库「%1」→ 登记「%2」").arg(s.boarding, t.boarding);
            QMessageBox box(this);
            box.setWindowTitle(QStringLiteral("数据不一致 - 需管理员确认"));
            box.setIcon(QMessageBox::Warning);
            box.setText(QStringLiteral("登记端「%1」提交的信息与人员数据库不一致:\n\n  %2\n\n是否以登记端信息为准修改数据库？")
                             .arg(t.source, diffs.join(QStringLiteral("\n  "))));
            QPushButton *upd = box.addButton(QStringLiteral("以登记端信息更新"), QMessageBox::YesRole);
            QPushButton *keep = box.addButton(QStringLiteral("仅登记打印, 数据库不变"), QMessageBox::NoRole);
            upd->setStyleSheet(QStringLiteral("font-weight:bold;"));
            box.exec();
            if (box.clickedButton() == upd) {
                Student ns = s;
                if (!t.className.isEmpty()) ns.className = t.className;
                if (!t.boarding.isEmpty()) ns.boarding = t.boarding;
                m_db.updateOne(ns);
                logOperation(QStringLiteral("管理员确认-更新数据库"),
                             QStringLiteral("%1: %2").arg(t.name, diffs.join(QStringLiteral("; "))));
            } else if (box.clickedButton() == keep) {
                logOperation(QStringLiteral("管理员选择-数据库不变"),
                             QStringLiteral("%1: %2").arg(t.name, diffs.join(QStringLiteral("; "))));
            }
        } else if (item.type == 1) {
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
            add->setStyleSheet(QStringLiteral("font-weight:bold;"));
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
            bool ok = false;
            QString sel = QInputDialog::getItem(this, QStringLiteral("多名同名学生"),
                                                 QStringLiteral("「%1」在数据库中有多条记录，请选择要核对的记录\n选定后将按登记端信息更新班级与住宿类型，取消则跳过：").arg(t.name),
                                                options, 0, false, &ok);
            if (ok && sel.toInt() >= 0) {
                int idx = options.indexOf(sel);
                if (idx >= 0 && idx < item.candidates.size()) {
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
        m_regRecordSummary->setText(QStringLiteral("本机登记 %1 条  ·  待处理 %2 条")
                                        .arg(tasks.size()).arg(pending));
    }
    m_regTable->setRowCount(tasks.size());
    for (int i = 0; i < tasks.size(); ++i) {
        const auto &t = tasks[i];
        auto *chk = new QTableWidgetItem;
        chk->setCheckState(Qt::Unchecked);
        chk->setFlags(chk->flags() | Qt::ItemIsUserCheckable);
        chk->setData(Qt::UserRole, t.taskKey);
        m_regTable->setItem(i, 0, chk);
        auto *name = new QTableWidgetItem(t.name);
        name->setData(Qt::UserRole, t.taskKey);
        m_regTable->setItem(i, 1, name);
        m_regTable->setItem(i, 2, new QTableWidgetItem(t.department));
        m_regTable->setItem(i, 3, new QTableWidgetItem(t.className));
        m_regTable->setItem(i, 4, new QTableWidgetItem(t.boarding));
        m_regTable->setItem(i, 5, new QTableWidgetItem(accessoriesText(t.accessories)));
        m_regTable->setItem(i, 6, new QTableWidgetItem(t.reason));
        auto *proof = new QTableWidgetItem(t.proofPath.isEmpty()
                                               ? QString()
                                               : QFileInfo(t.proofPath).fileName());
        proof->setData(Qt::UserRole, t.proofPath);
        m_regTable->setItem(i, 7, proof);
        auto *st = new QTableWidgetItem(t.status);
        QFont statusFont = st->font();
        statusFont.setBold(true);
        st->setFont(statusFont);
        m_regTable->setItem(i, 8, st);
        auto *paid = new QTableWidgetItem(t.paid ? QStringLiteral("是") : QStringLiteral("否"));
        paid->setForeground(QColor(t.paid ? QStringLiteral("#32b777") : QStringLiteral("#e99537")));
        m_regTable->setItem(i, 9, paid);
        m_regTable->setItem(i, 10, new QTableWidgetItem(t.submittedAt));
        m_regTable->setItem(i, 11, new QTableWidgetItem(t.remark));
        applyTaskRowStatusColor(m_regTable, i, t.status);
    }
}

void MainWindow::onRegNameChanged()
{
    m_regPickedId = 0;
    applyRegistrationReasonDefaults();
    updateRegistrationFormState();
    if (m_regSearchHint)
        m_regSearchHint->setText(m_regNameEdit->text().trimmed().isEmpty()
            ? QStringLiteral("输入姓名搜索，并从候选中选择人员档案")
            : QStringLiteral("正在搜索管理端档案…"));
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
            m_regSearchHint->setText(kw.isEmpty()
                ? QStringLiteral("输入姓名搜索，并从候选中选择人员档案")
                : QStringLiteral("当前离线：可继续登记，重连后自动同步"));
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
            if (m_regSearchHint)
                m_regSearchHint->setText(QStringLiteral("未找到“%1”，请先在管理端人员库中添加").arg(kw));
            hideRegSuggestions();
        } else {
            m_regSuggestionList->setCurrentRow(0);
            if (m_regSearchHint)
                m_regSearchHint->setText(QStringLiteral("找到 %1 个候选  ·  ↑↓ 选择，Enter 确认，Esc 关闭")
                                              .arg(m_regMatches.size()));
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
    QWidget *anchor = m_regSearchHint ? static_cast<QWidget*>(m_regSearchHint)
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
    if (m_regSearchHint)
        m_regSearchHint->setText(QStringLiteral("已选择管理端档案：%1  ·  %2  ·  %3")
                                     .arg(s.name,
                                          s.className.isEmpty() ? QStringLiteral("未填班级") : s.className,
                                          s.boarding.isEmpty() ? QStringLiteral("未填住宿类型") : s.boarding));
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
    QString key = taskKey.trimmed();
    key.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));
    key = key.left(96);
    return key.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : key;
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
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        if (error) *error = QStringLiteral("无法保存证明图片：%1").arg(target);
        return false;
    }
    file.close();
    // 手机上传的收件箱文件只是提交前临时件；转入任务专属 .proofs 后立即清理，
    // 避免任务删除时还残留一份不可追踪的重复证明。
    const QString inboxRoot = QDir::cleanPath(
        QDir(databaseDir).filePath(QStringLiteral(".proof-inbox"))) + QDir::separator();
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity pathSensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity pathSensitivity = Qt::CaseSensitive;
#endif
    if (sourcePath.compare(QDir::cleanPath(target), pathSensitivity) != 0
        && sourcePath.startsWith(inboxRoot, pathSensitivity))
        QFile::remove(sourcePath);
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

    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    auto setRequiredState = [dark](QWidget *field, bool required, bool complete) {
        if (!field) return;
        const QString state = !required ? QStringLiteral("optional")
                              : complete ? QStringLiteral("complete")
                                         : QStringLiteral("missing");
        field->setProperty("registrationState", state);
        if (!required) {
            field->setStyleSheet(QString());
            field->setToolTip(QString());
            return;
        }
        const QString border = complete ? QStringLiteral("#2ea866")
                                        : QStringLiteral("#d98216");
        const QString background = complete
            ? (dark ? QStringLiteral("rgba(46,168,102,0.14)")
                    : QStringLiteral("rgba(46,168,102,0.08)"))
            : (dark ? QStringLiteral("rgba(217,130,22,0.15)")
                    : QStringLiteral("rgba(217,130,22,0.09)"));
        field->setStyleSheet(QStringLiteral(
            "border:2px solid %1;border-radius:7px;background:%2;padding:5px 9px;")
                .arg(border, background));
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
            m_regCompletionLabel->setStyleSheet(QStringLiteral(
                "color:#2ea866;font-size:12px;font-weight:700;padding:2px 0 8px 0;"));
        } else {
            m_regCompletionLabel->setText(
                QStringLiteral("还需填写：%1").arg(missing.join(QStringLiteral("、"))));
            m_regCompletionLabel->setStyleSheet(QStringLiteral(
                "color:#d98216;font-size:12px;font-weight:700;padding:2px 0 8px 0;"));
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
        : QStringLiteral("已保存为未付款记录，可在“登记记录”中继续处理");
    m_regSuccessBanner->setText(
        QStringLiteral("✓ 登记成功\n%1 · %2").arg(name, state));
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
    dlg.setWindowTitle(QStringLiteral("付款确认 · %1").arg(task.name));
    dlg.setMinimumWidth(430);
    auto *layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);

    auto *amount = new QLabel(QStringLiteral("需支付  ¥ %1")
                                  .arg(task.amountCents / 100.0, 0, 'f', 2));
    amount->setAlignment(Qt::AlignCenter);
    amount->setStyleSheet(QStringLiteral("font-size:26px;font-weight:bold;color:#2f7cd6;"));
    layout->addWidget(amount);

    QStringList details;
    details << QStringLiteral("卡片 ¥%1").arg(m_cardPriceCents / 100.0, 0, 'f', 2);
    if (task.accessories.contains(QStringLiteral("卡壳")))
        details << QStringLiteral("卡壳 ¥%1").arg(m_shellPriceCents / 100.0, 0, 'f', 2);
    if (task.accessories.contains(QStringLiteral("挂绳")))
        details << QStringLiteral("挂绳 ¥%1").arg(m_ropePriceCents / 100.0, 0, 'f', 2);
    if (task.accessories.contains(QStringLiteral("打印照片")))
        details << QStringLiteral("打印照片 ¥%1").arg(m_photoPriceCents / 100.0, 0, 'f', 2);
    auto *detail = new QLabel(QStringLiteral("%1  ·  %2\n%3")
                                  .arg(task.name, task.className, details.join(QStringLiteral("  +  "))));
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

    auto *tip = new QLabel(QStringLiteral("请扫码完成付款，再选择下方付款状态"));
    tip->setAlignment(Qt::AlignCenter);
    tip->setStyleSheet(QStringLiteral("color:#888;"));
    layout->addWidget(tip);

    auto *buttons = new QHBoxLayout;
    auto *unpaidButton = new QPushButton(QStringLiteral("未付款"));
    auto *paidButton = new QPushButton(QStringLiteral("已付款"));
    paidButton->setDefault(true);
    paidButton->setStyleSheet(QStringLiteral(
        "QPushButton { font-weight:bold;color:#fff;background:#2f7cd6;padding:7px 28px;border-radius:3px; }"
        "QPushButton:hover { background:#3a8ae0; }"));
    buttons->addWidget(unpaidButton);
    buttons->addStretch(1);
    buttons->addWidget(paidButton);
    layout->addLayout(buttons);
    connect(paidButton, &QPushButton::clicked, &dlg, [&dlg]{ dlg.done(1); });
    connect(unpaidButton, &QPushButton::clicked, &dlg, [&dlg]{ dlg.done(2); });
    return dlg.exec();
}

bool MainWindow::processRegistrationPayment(TaskProto::PrintTask task, bool resetForm)
{
    task.amountCents = paymentAmountCents(task.accessories);
    const int choice = showPaymentDialog(task);
    if (choice != 1 && choice != 2) return false;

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
    if (task.paid && online) m_netClient->sendSubmitTask(task);

    refreshRegRecords();
    logOperation(task.paid ? QStringLiteral("付款并提交登记") : QStringLiteral("暂存待付款登记"),
                 QStringLiteral("%1 %2 ¥%3 %4")
                     .arg(task.name, task.className)
                     .arg(task.amountCents / 100.0, 0, 'f', 2)
                     .arg(accessoriesText(task.accessories)));
    if (task.paid) {
        showTempStatus(online ? QStringLiteral("「%1」已付款并发送至管理端").arg(task.name)
                              : QStringLiteral("已确认付款，登记已保存，连接后自动同步"));
    } else {
        showTempStatus(QStringLiteral("未付款记录已暂存在登记端，双击该记录可继续付款"));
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
        if (m_regSearchHint)
            m_regSearchHint->setText(QStringLiteral("已登记“%1”，可继续输入下一位学生").arg(task.name));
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
    const QString ext = QFileInfo(f).suffix().toLower();

    QVector<QStringList> rows;
    QString err;
    if (ext == QStringLiteral("csv"))
        rows = readCsv(f);
    else
        rows = XlsxReader::read(f, &err);
    if (rows.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("文件为空或无法解析。\n%1").arg(err));
        return;
    }

    // 与人员管理导入共用解析: 标准表头映射优先, 模糊识别兜底
    HeaderMap hm;
    int startRow = 0;
    if (!rows.isEmpty()) {
        hm = buildHeaderMap(rows.first());
        if (hm.valid) startRow = 1;
    }
    QVector<Student> list;
    for (int i = startRow; i < rows.size(); ++i) {
        const QStringList &row = rows[i];
        if (row.isEmpty()) continue;
        Student s;
        bool ok = false;
        if (hm.valid) ok = parseStudentByHeader(row, hm, s);
        if (!ok) ok = parseStudentRow(row, s);
        if (ok) list.append(s);
    }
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
        bool accepted = false;
        const QString password = QInputDialog::getText(
            this, QStringLiteral("验证删除密码"),
            QStringLiteral("请输入管理端设置的删除密码："),
            QLineEdit::Password, QString(), &accepted);
        if (!accepted) return;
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
        if (t.taskKey.isEmpty() || !t.paid || t.status == QStringLiteral("已完成")) continue;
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
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("没有已付款且可重发的记录"));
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
        m_slaveHost = m_masterIpEdit->text().trimmed();
        saveSettings();
        if (m_slaveHost.isEmpty()) {
            showTempStatus(QStringLiteral("请先填写管理端 IP"));
            return;
        }
        m_netClient->setServer(m_slaveHost, m_slavePort);
        m_netClient->setIdentity(m_slaveId, m_slaveName);
        m_netClient->connectToServer();
        logOperation(QStringLiteral("连接管理端"),
                     QStringLiteral("%1:%2").arg(m_slaveHost).arg(m_slavePort));
    }
    updateConnectUi();
}

void MainWindow::onClientReadyChanged(bool up)
{
    updateConnectUi();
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
        if (m_regSearchHint)
            m_regSearchHint->setText(QStringLiteral("当前离线：可继续登记，重连后自动同步"));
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
            if (st == QStringLiteral("已覆盖")) {
                TaskProto::PrintTask old = m_db.printTask(key);
                if (!old.taskKey.isEmpty()) {
                    m_db.deletePrintTask(key);
                    deleteManagedProofImage(old.proofPath);
                    changed = true;
                }
            } else if (st == QStringLiteral("已完成")) {
                m_db.updatePrintTaskStatus(key, st, o.value(QStringLiteral("finished_at")).toString());
                changed = true;
            } else if (st == QStringLiteral("待打印")) {
                // 主机已在排队: 本地未发送的记录改为"已提交"
                TaskProto::PrintTask lt = m_db.printTask(key);
                if (!lt.taskKey.isEmpty() && lt.status == QStringLiteral("待打印"))
                    m_db.updatePrintTaskStatus(key, QStringLiteral("已提交"));
            } else if (st == QStringLiteral("resend")) {
                // 主机没有该任务 (如主机重装): 重发完整登记
                TaskProto::PrintTask lt = m_db.printTask(key);
                if (!lt.taskKey.isEmpty() && lt.paid && m_netClient) {
                    QString proofError;
                    if (!prepareRegistrationProof(&lt, m_databaseDir, &proofError)) {
                        logOperation(QStringLiteral("自动重发登记失败"),
                                     QStringLiteral("%1：%2").arg(lt.name, proofError));
                        continue;
                    }
                    m_netClient->sendSubmitTask(lt);
                    m_db.updatePrintTaskStatus(key, QStringLiteral("已提交"));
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
            if (!lt.taskKey.isEmpty() && lt.status != QStringLiteral("已完成")
                && lt.status != QStringLiteral("已提交")) {
                m_db.updatePrintTaskStatus(key, QStringLiteral("已提交"));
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
            m_db.updatePrintTaskStatus(key, st, msg.value(QStringLiteral("finished_at")).toString());
        }
        refreshRegRecords();
        TaskProto::PrintTask lt = m_db.printTask(key);
        logOperation(QStringLiteral("管理端状态推送"),
                     QStringLiteral("%1 → %2").arg(lt.name, st));
        if (st == QStringLiteral("已完成"))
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
    if (m_masterIpEdit) m_masterIpEdit->setEnabled(!up && !connecting);
    if (m_refreshClassBtn) m_refreshClassBtn->setEnabled(true);
    if (m_regResendBtn) m_regResendBtn->setEnabled(up);
    if (m_submitRegBtn) m_submitRegBtn->setText(QStringLiteral("登记"));

    if (m_connStateLabel) {
        // 与主机监听状态使用同一组颜色和文字风格。
        if (up)
            m_connStateLabel->setStyleSheet(QStringLiteral("color:#4caf50;font-weight:bold;"));
        else if (connecting)
            m_connStateLabel->setStyleSheet(QStringLiteral("color:#e67e22;"));
        else
            m_connStateLabel->setStyleSheet(QStringLiteral("color:#888;"));
    }
    updateRegistrationConnectionPlacement();
}

QVector<QPair<QString, QString>> MainWindow::localTaskPairs() const
{
    QVector<QPair<QString, QString>> out;
    for (const auto &t : m_db.printTasks()) {
        if (t.paid) out.append({t.taskKey, t.status});
    }
    return out;
}
