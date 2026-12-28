#include "operationlogview.h"
#include "uikit.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace {

struct LogRecord {
    QString rawLine;
    QString formattedTime;
    QString operation;
    QString detail;
};

LogRecord parseLogLine(const QString &raw)
{
    LogRecord rec;
    rec.rawLine = raw;

    static const QRegularExpression re(QStringLiteral("^\\[([^\\]]+)\\]\\s*(.*)$"));
    const QRegularExpressionMatch match = re.match(raw);
    QString body = raw;
    if (match.hasMatch()) {
        const QString tsText = match.captured(1).trimmed();
        QDateTime dt = QDateTime::fromString(tsText, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (!dt.isValid()) dt = QDateTime::fromString(tsText, Qt::ISODate);
        rec.formattedTime = dt.isValid()
            ? dt.toString(QStringLiteral("yyyy/MM/dd HH:mm:ss"))
            : tsText;
        body = match.captured(2);
    }

    const int sep = body.indexOf(QStringLiteral(" - "));
    if (sep >= 0) {
        rec.operation = body.left(sep).trimmed();
        rec.detail = body.mid(sep + 3).trimmed();
    } else {
        rec.operation = body.trimmed();
    }
    return rec;
}

class ScrollBottomCircleButton final : public QPushButton
{
public:
    explicit ScrollBottomCircleButton(QWidget *parent = nullptr) : QPushButton(parent)
    {
        UiKit::setRole(this, QStringLiteral("circleIconButton"));
        setFixedSize(36, 36);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(QStringLiteral("滚到底部"));
        setAttribute(Qt::WA_Hover, true);
        m_anim = new QVariantAnimation(this);
        connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            m_opacity = v.toReal();
            update();
        });
        connect(m_anim, &QVariantAnimation::finished, this, [this] {
            if (!m_targetVisible) hide();
        });
        hide();
    }

    void setTargetVisible(bool visible, bool instant = false)
    {
        if (!instant && visible == m_targetVisible) return;
        m_targetVisible = visible;
        m_anim->stop();
        const int dur = instant ? 0 : UiKit::scaledDuration(180, 100);
        if (dur <= 0) {
            m_opacity = visible ? 1.0 : 0.0;
            setVisible(visible);
            if (visible) raise();
            update();
            return;
        }
        if (visible) {
            show();
            raise();
        }
        m_anim->setDuration(dur);
        m_anim->setEasingCurve(QEasingCurve::OutCubic);
        m_anim->setStartValue(m_opacity);
        m_anim->setEndValue(visible ? 1.0 : 0.0);
        m_anim->start();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (m_opacity <= 0.005) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setOpacity(m_opacity);

        const qreal d = qMin(width(), height()) - 4.0;
        const QPointF center = QRectF(rect()).center();
        const QRectF outer(center.x() - d / 2.0, center.y() - d / 2.0, d, d);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 56));
        painter.drawEllipse(outer.translated(0.0, 1.5));

        const QColor bg = isDown() ? QColor(QStringLiteral("#0062a3"))
                        : underMouse() ? QColor(QStringLiteral("#118ad8"))
                                       : QColor(QStringLiteral("#007acc"));
        painter.setBrush(bg);
        painter.drawEllipse(outer);

        // 向下的 > 箭头（居中、利落）
        QPen pen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        const QPointF c = outer.center();
        painter.drawLine(QPointF(c.x() - 5.2, c.y() - 2.2), QPointF(c.x(), c.y() + 3.0));
        painter.drawLine(QPointF(c.x(), c.y() + 3.0), QPointF(c.x() + 5.2, c.y() - 2.2));
    }

private:
    QVariantAnimation *m_anim = nullptr;
    qreal m_opacity = 0.0;
    bool m_targetVisible = false;
};

} // namespace

class OperationLogView::LogItemDelegate final : public QStyledItemDelegate
{
public:
    explicit LogItemDelegate(QListView *view) : QStyledItemDelegate(view), m_view(view) {}

    void setRowHeight(int height) { m_rowHeight = qBound(22, height, 48); }
    int rowHeight() const { return m_rowHeight; }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return QSize(0, m_rowHeight);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::TextAntialiasing, true);

        // 仅对最下方两条日志应用基于滚动距离的持续右→左渐入动效
        const UiKit::AnimationLevel level = UiKit::animationLevel();
        if (level != UiKit::AnimationLevel::Off
            && !qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")
            && m_view && m_view->viewport()) {
            const int vpH = m_view->viewport()->height();
            QScrollBar *vbar = m_view->verticalScrollBar();
            const int maxScroll = vbar ? vbar->maximum() : 0;
            const int remainingScroll = vbar ? qMax(0, maxScroll - vbar->value()) : 0;
            if (maxScroll > 0 && vpH > 0) {
                const qreal zone = 2.0 * m_rowHeight;
                const qreal tailRelax = qBound(0.0, 1.0 - qreal(remainingScroll) / zone, 1.0);
                const qreal dist = (vpH + tailRelax * (m_rowHeight + 2.0)) - option.rect.top();
                if (dist < zone) {
                    const qreal u = qBound(0.0, dist / zone, 1.0);
                    const qreal inv = 1.0 - u;
                    const qreal eased = 1.0 - inv * inv * inv;
                    const qreal maxSlide = (level == UiKit::AnimationLevel::Full) ? 28.0 : 16.0;
                    const qreal dx = (1.0 - eased) * maxSlide;
                    const qreal alpha = 0.12 + 0.88 * eased;
                    painter->setOpacity(alpha);
                    painter->translate(dx, 0.0);
                }
            }
        }

        const QRect r = option.rect;
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        const QPalette &pal = option.palette;

        QColor bg = (index.row() % 2 == 0) ? pal.color(QPalette::Base)
                                           : pal.color(QPalette::AlternateBase);
        if (selected) {
            bg = pal.color(QPalette::Highlight);
            bg.setAlpha(pal.color(QPalette::Window).lightness() < 128 ? 64 : 38);
        } else if (hovered) {
            bg = pal.color(QPalette::Text);
            bg.setAlpha(14);
        }
        painter->fillRect(r, bg);

        QColor sepColor = pal.color(QPalette::Mid);
        sepColor.setAlpha(45);
        painter->setPen(sepColor);
        painter->drawLine(r.left() + 8, r.bottom(), r.right() - 8, r.bottom());

        const qreal dotD = qBound(4.5, m_rowHeight * 0.19, 8.0);
        const QRectF dotRect(r.left() + 12.0, r.center().y() - dotD / 2.0 + 0.5, dotD, dotD);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(QStringLiteral("#007acc")));
        painter->drawEllipse(dotRect);

        const QString timeStr = index.data(Qt::UserRole + 1).toString();
        const QString opStr = index.data(Qt::UserRole + 2).toString();
        const QString detailStr = index.data(Qt::UserRole + 3).toString();
        const int basePx = qBound(10, qRound(m_rowHeight * 0.40), 17);

        int x = r.left() + 28;
        const int maxX = r.right() - 12;

        if (!timeStr.isEmpty()) {
            QFont timeFont = option.font;
            timeFont.setFamily(QStringLiteral("Consolas"));
            if (!QFontInfo(timeFont).fixedPitch())
                timeFont.setStyleHint(QFont::Monospace);
            timeFont.setPixelSize(qMax(10, basePx - 1));
            timeFont.setHintingPreference(QFont::PreferFullHinting);
            painter->setFont(timeFont);
            painter->setPen(pal.color(QPalette::PlaceholderText));
            const int timeColW = QFontMetrics(timeFont).horizontalAdvance(
                QStringLiteral("2026/12/28 00:00:00")) + 12;
            painter->drawText(QRect(x, r.top(), timeColW, r.height()),
                              Qt::AlignLeft | Qt::AlignVCenter, timeStr);
            x += timeColW + 8;
        }

        QFont opFont = option.font;
        opFont.setPixelSize(basePx);
        opFont.setWeight(QFont::Medium);
        opFont.setHintingPreference(QFont::PreferFullHinting);
        painter->setFont(opFont);
        painter->setPen(pal.color(QPalette::Text));
        const QFontMetrics opFm(opFont);
        const int avail = qMax(0, maxX - x);
        const int opW = qMin(avail, opFm.horizontalAdvance(opStr) + 8);
        painter->drawText(QRect(x, r.top(), opW, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          opFm.elidedText(opStr, Qt::ElideRight, avail));
        x += opW + 10;

        if (!detailStr.isEmpty() && x < maxX) {
            QFont detailFont = option.font;
            detailFont.setPixelSize(basePx);
            detailFont.setHintingPreference(QFont::PreferFullHinting);
            painter->setFont(detailFont);
            QColor detailColor = pal.color(QPalette::Text);
            detailColor.setAlpha(185);
            painter->setPen(detailColor);
            const QFontMetrics detailFm(detailFont);
            const int detailW = maxX - x;
            painter->drawText(QRect(x, r.top(), detailW, r.height()),
                              Qt::AlignLeft | Qt::AlignVCenter,
                              detailFm.elidedText(detailStr, Qt::ElideRight, detailW));
        }

        painter->restore();
    }

private:
    QListView *m_view = nullptr;
    int m_rowHeight = 32;
};

class OperationLogView::LogListModel final : public QAbstractListModel
{
public:
    explicit LogListModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : m_records.size();
    }

    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_records.size())
            return {};
        const LogRecord &rec = m_records.at(index.row());
        switch (role) {
        case Qt::DisplayRole:
            return rec.rawLine;
        case Qt::ToolTipRole:
            return rec.detail.isEmpty()
                ? QStringLiteral("%1  %2").arg(rec.formattedTime, rec.operation)
                : QStringLiteral("%1  %2\n%3").arg(rec.formattedTime, rec.operation, rec.detail);
        case Qt::UserRole + 1:
            return rec.formattedTime;
        case Qt::UserRole + 2:
            return rec.operation;
        case Qt::UserRole + 3:
            return rec.detail;
        default:
            return {};
        }
    }

    void setLines(const QStringList &lines)
    {
        beginResetModel();
        m_records.clear();
        const int maxCount = 5000;
        const int start = qMax(0, lines.size() - maxCount);
        m_records.reserve(lines.size() - start);
        for (int i = start; i < lines.size(); ++i)
            m_records.append(parseLogLine(lines.at(i)));
        endResetModel();
    }

    void appendLine(const QString &line)
    {
        constexpr int maxCount = 5000;
        if (m_records.size() >= maxCount) {
            beginRemoveRows(QModelIndex(), 0, 0);
            m_records.removeFirst();
            endRemoveRows();
        }
        const int row = m_records.size();
        beginInsertRows(QModelIndex(), row, row);
        m_records.append(parseLogLine(line));
        endInsertRows();
    }

private:
    QVector<LogRecord> m_records;
};

OperationLogView::OperationLogView(QWidget *parent) : QWidget(parent)
{
    setProperty("customEnterAnimation", true);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(8);
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索日志…"));
    m_searchEdit->setClearButtonEnabled(true);
    toolbar->addWidget(m_searchEdit, 1);

    m_countLabel = new QLabel(QStringLiteral("共 0 条"), this);
    m_countLabel->setProperty("tone", QStringLiteral("muted"));
    toolbar->addWidget(m_countLabel);

    m_copyBtn = new QPushButton(QStringLiteral("复制选中"), this);
    UiKit::setTabStop(m_copyBtn, false);
    toolbar->addWidget(m_copyBtn);
    root->addLayout(toolbar);

    m_model = new LogListModel(this);
    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setFilterRole(Qt::DisplayRole);

    m_listView = new QListView(this);
    m_listView->setModel(m_proxy);
    m_delegate = new LogItemDelegate(m_listView);
    m_listView->setItemDelegate(m_delegate);
    m_listView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_listView->setUniformItemSizes(true);
    m_listView->setMouseTracking(true);
    m_listView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_listView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_listView->installEventFilter(this);
    m_listView->viewport()->installEventFilter(this);

    auto *scrollBtn = new ScrollBottomCircleButton(m_listView);
    m_scrollBottomBtn = scrollBtn;
    connect(m_scrollBottomBtn, &QPushButton::clicked, this, [this] {
        QScrollBar *vbar = m_listView->verticalScrollBar();
        if (!vbar) return;
        const int target = vbar->maximum();
        const int dur = UiKit::scaledDuration(320, 180);
        if (dur <= 0) {
            vbar->setValue(target);
            setScrollBottomButtonVisible(false);
            return;
        }
        if (!m_enterAnim) {
            m_enterAnim = new QVariantAnimation(this);
            m_enterAnim->setEasingCurve(QEasingCurve::OutCubic);
            connect(m_enterAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
                if (QScrollBar *sb = m_listView->verticalScrollBar())
                    sb->setValue(v.toInt());
            });
        }
        m_enterAnim->stop();
        m_enterStartScroll = vbar->value();
        m_enterEndScroll = target;
        m_enterAnim->setDuration(dur);
        m_enterAnim->setStartValue(m_enterStartScroll);
        m_enterAnim->setEndValue(m_enterEndScroll);
        m_enterAnim->start();
    });
    if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_LOG_SCROLL_BTN")) {
        updateScrollBottomButtonPosition();
        scrollBtn->setTargetVisible(true, true);
    }

    connect(m_listView->verticalScrollBar(), &QAbstractSlider::valueChanged, this, [this](int val) {
        QScrollBar *vbar = m_listView->verticalScrollBar();
        const bool atBottom = !vbar || val >= vbar->maximum() - 4;
        const bool scrollingDown = val > m_lastScrollValue;
        const bool scrollingUp = val < m_lastScrollValue;
        m_lastScrollValue = val;
        if (atBottom || scrollingUp) {
            if (!qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_LOG_SCROLL_BTN"))
                setScrollBottomButtonVisible(false);
        } else if (scrollingDown) {
            updateScrollBottomButtonPosition();
            setScrollBottomButtonVisible(true);
        }
        // 仅局部重绘最下方两条渐入区域，避免整页重绘导致平滑滚动卡顿
        if (UiKit::animationLevel() != UiKit::AnimationLevel::Off && m_listView->viewport()) {
            QWidget *vp = m_listView->viewport();
            const int zoneH = m_rowHeight * 2 + 16;
            vp->update(0, qMax(0, vp->height() - zoneH), vp->width(), zoneH);
        }
    });
    connect(m_listView->verticalScrollBar(), &QAbstractSlider::sliderPressed, this, [this] {
        if (m_enterAnim && m_enterAnim->state() == QAbstractAnimation::Running)
            m_enterAnim->stop();
    });
    root->addWidget(m_listView, 1);

    auto *resetDensity = new QShortcut(QKeySequence(QStringLiteral("Ctrl+0")), this);
    resetDensity->setContext(Qt::WidgetWithChildrenShortcut);
    connect(resetDensity, &QShortcut::activated, this, [this] {
        m_rowHeight = 32;
        if (m_delegate) m_delegate->setRowHeight(m_rowHeight);
        m_listView->doItemsLayout();
        m_listView->viewport()->update();
        updateCountLabel();
    });

    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &query) {
        m_proxy->setFilterFixedString(query.trimmed());
        updateCountLabel();
    });
    connect(m_copyBtn, &QPushButton::clicked, this, &OperationLogView::copySelected);
    auto *copyShortcut = new QShortcut(QKeySequence::Copy, m_listView);
    copyShortcut->setContext(Qt::WidgetShortcut);
    connect(copyShortcut, &QShortcut::activated, this, &OperationLogView::copySelected);
    connect(m_listView, &QListView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(m_listView);
        QAction *copyAct = menu.addAction(QStringLiteral("复制选中日志"));
        copyAct->setEnabled(!m_listView->selectionModel()->selectedIndexes().isEmpty());
        connect(copyAct, &QAction::triggered, this, &OperationLogView::copySelected);
        menu.exec(m_listView->viewport()->mapToGlobal(pos));
    });
}

void OperationLogView::setLines(const QStringList &lines)
{
    m_model->setLines(lines);
    updateCountLabel();
    if (m_proxy->rowCount() > 0)
        m_listView->scrollToBottom();
}

void OperationLogView::appendLine(const QString &line)
{
    QScrollBar *sb = m_listView->verticalScrollBar();
    const bool stickBottom = !sb || sb->value() >= sb->maximum() - 4;
    m_model->appendLine(line);
    updateCountLabel();
    if (stickBottom && m_proxy->rowCount() > 0)
        m_listView->scrollToBottom();
}

void OperationLogView::focusSearch()
{
    if (m_searchEdit) {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    }
}

void OperationLogView::playEnterAnimation()
{
    if (!m_listView) return;
    if (!m_enterAnim) {
        m_enterAnim = new QVariantAnimation(this);
        m_enterAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_enterAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            if (QScrollBar *vbar = m_listView->verticalScrollBar())
                vbar->setValue(v.toInt());
        });
    }

    m_enterAnim->stop();
    const int dur = UiKit::scaledDuration(380, 220);
    if (dur <= 0 || qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")) {
        if (m_proxy->rowCount() > 0) m_listView->scrollToBottom();
        m_listView->viewport()->update();
        return;
    }

    m_listView->doItemsLayout();
    QScrollBar *vbar = m_listView->verticalScrollBar();
    m_enterEndScroll = vbar ? vbar->maximum() : 0;
    const int vpH = qMax(120, m_listView->viewport()->height());
    const int scrollSpan = qMin(m_enterEndScroll, qMax(120, vpH / 2));
    m_enterStartScroll = qMax(0, m_enterEndScroll - scrollSpan);
    if (vbar) vbar->setValue(m_enterStartScroll);
    if (m_enterStartScroll == m_enterEndScroll) return;

    m_enterAnim->setDuration(dur);
    m_enterAnim->setStartValue(m_enterStartScroll);
    m_enterAnim->setEndValue(m_enterEndScroll);
    m_enterAnim->start();
}

int OperationLogView::count() const
{
    return m_model->rowCount();
}

bool OperationLogView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_listView
        && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        updateScrollBottomButtonPosition();
    }
    if ((watched == m_listView || watched == m_listView->viewport())
        && event->type() == QEvent::Wheel) {
        auto *we = static_cast<QWheelEvent *>(event);
        if (we->modifiers().testFlag(Qt::ControlModifier)) {
            const int delta = we->angleDelta().y();
            if (delta != 0)
                adjustDensity(delta > 0 ? 1 : -1);
            return true;
        }
        if (m_enterAnim && m_enterAnim->state() == QAbstractAnimation::Running)
            m_enterAnim->stop();
    }
    return QWidget::eventFilter(watched, event);
}

void OperationLogView::adjustDensity(int direction)
{
    // 固定离散档位且严格包含 32px (100%)，保证 Ctrl+滚轮缩放后可准确回到 100%
    static constexpr int kRowStops[] = {22, 24, 26, 29, 32, 35, 38, 42, 45, 48};
    constexpr int kCount = int(sizeof(kRowStops) / sizeof(kRowStops[0]));
    int nearestIdx = 4; // 32px
    int bestDiff = qAbs(m_rowHeight - kRowStops[nearestIdx]);
    for (int i = 0; i < kCount; ++i) {
        const int diff = qAbs(m_rowHeight - kRowStops[i]);
        if (diff < bestDiff) {
            bestDiff = diff;
            nearestIdx = i;
        }
    }
    const int step = (direction >= 0) ? 1 : -1;
    const int nextIdx = qBound(0, nearestIdx + step, kCount - 1);
    const int next = kRowStops[nextIdx];
    if (next == m_rowHeight) return;
    m_rowHeight = next;
    if (m_delegate) m_delegate->setRowHeight(m_rowHeight);
    m_listView->doItemsLayout();
    m_listView->viewport()->update();
    updateCountLabel();
}

void OperationLogView::updateScrollBottomButtonPosition()
{
    if (!m_scrollBottomBtn || !m_listView) return;
    QScrollBar *vbar = m_listView->verticalScrollBar();
    const int sbW = (vbar && vbar->isVisible()) ? vbar->width() : 0;
    const int x = qMax(12, m_listView->width() - sbW - m_scrollBottomBtn->width() - 18);
    const int y = qMax(12, m_listView->height() - m_scrollBottomBtn->height() - 16);
    m_scrollBottomBtn->move(x, y);
    if (m_scrollBottomBtn->isVisible())
        m_scrollBottomBtn->raise();
}

void OperationLogView::setScrollBottomButtonVisible(bool visible)
{
    if (!m_scrollBottomBtn) return;
    static_cast<ScrollBottomCircleButton *>(m_scrollBottomBtn)->setTargetVisible(visible);
}

void OperationLogView::updateCountLabel()
{
    const int total = m_model->rowCount();
    const int shown = m_proxy->rowCount();
    const QString countText = (shown == total)
        ? QStringLiteral("共 %1 条").arg(total)
        : QStringLiteral("匹配 %1 / %2 条").arg(shown).arg(total);
    if (m_rowHeight != 32) {
        const int pct = qRound(m_rowHeight * 100.0 / 32.0);
        m_countLabel->setText(QStringLiteral("%1  %2%").arg(countText).arg(pct));
    } else {
        m_countLabel->setText(countText);
    }
}

void OperationLogView::copySelected()
{
    QModelIndexList selected = m_listView->selectionModel()->selectedIndexes();
    if (selected.isEmpty()) return;
    std::sort(selected.begin(), selected.end(), [](const QModelIndex &a, const QModelIndex &b) {
        return a.row() < b.row();
    });
    QStringList lines;
    lines.reserve(selected.size());
    for (const QModelIndex &idx : std::as_const(selected))
        lines.append(idx.data(Qt::DisplayRole).toString());
    if (auto *cb = QApplication::clipboard())
        cb->setText(lines.join(QLatin1Char('\n')));
}
