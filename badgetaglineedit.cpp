#include "badgetaglineedit.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QTimer>
#include <utility>

BadgeTagLineEdit::BadgeTagLineEdit(QWidget *parent) : QLineEdit(parent)
{
    setMouseTracking(true);
    updateTagGeometry();
    connect(this, &QLineEdit::textEdited, this, [this](const QString &raw) {
        static const QRegularExpression commaRe(QStringLiteral("[,，]"));
        if (!commaRe.match(raw).hasMatch()) return;
        const QStringList parts = raw.split(commaRe);
        const QString tail = parts.last();
        bool added = false;
        for (int i = 0; i + 1 < parts.size(); ++i) {
            const QString tag = parts.at(i).trimmed();
            if (!tag.isEmpty()) {
                if (m_tags.isEmpty()) {
                    m_savedPlaceholder = placeholderText();
                    setPlaceholderText(QString());
                }
                if (!m_tags.contains(tag)) {
                    m_tags.append(tag);
                    added = true;
                }
            }
        }
        setText(tail.trimmed());
        updateTagGeometry();
        if (added && m_changed) m_changed();
    });
}

const QStringList &BadgeTagLineEdit::tags() const
{ return m_tags; }

void BadgeTagLineEdit::addTag(const QString &value)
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

void BadgeTagLineEdit::clearTags(bool notify)
{
    if (m_tags.isEmpty()) return;
    m_tags.clear();
    setPlaceholderText(m_savedPlaceholder);
    updateTagGeometry();
    if (notify && m_changed) m_changed();
}

void BadgeTagLineEdit::setTagsChangedCallback(std::function<void()> callback)
{ m_changed = std::move(callback); }

void BadgeTagLineEdit::paintEvent(QPaintEvent *event)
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

void BadgeTagLineEdit::mousePressEvent(QMouseEvent *event)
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

void BadgeTagLineEdit::mouseMoveEvent(QMouseEvent *event)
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

void BadgeTagLineEdit::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Comma && !text().trimmed().isEmpty()) {
        addTag(text());
        event->accept();
        return;
    }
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

void BadgeTagLineEdit::focusOutEvent(QFocusEvent *event)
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

void BadgeTagLineEdit::resizeEvent(QResizeEvent *event)
{ QLineEdit::resizeEvent(event); updateTagGeometry(); }

QRect BadgeTagLineEdit::tagRect(int index) const
{
    int x = 6;
    for (int i = 0; i < index; ++i)
        x += fontMetrics().horizontalAdvance(m_tags[i]) + 34;
    const int wanted = fontMetrics().horizontalAdvance(m_tags.value(index)) + 30;
    const int widthLeft = qMax(30, width() - x - 6);
    return QRect(x, 2, qMin(wanted, widthLeft), qMax(20, height() - 6));
}

void BadgeTagLineEdit::updateTagGeometry()
{
    int occupied = 5;
    for (const QString &tag : m_tags)
        occupied += fontMetrics().horizontalAdvance(tag) + 34;
    setTextMargins(qMin(occupied, qMax(5, width() - 36)), 0, 0, 0);
    update();
}

BadgeTagLineEdit *comboTagEdit(QComboBox *combo)
{
    return dynamic_cast<BadgeTagLineEdit *>(combo ? combo->lineEdit() : nullptr);
}

QStringList comboTags(QComboBox *combo)
{
    if (auto *edit = comboTagEdit(combo)) return edit->tags();
    return {};
}
