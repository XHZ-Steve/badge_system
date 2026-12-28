#include "commandpalette.h"
#include "uikit.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QEvent>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPropertyAnimation>
#include <QVBoxLayout>

namespace {

QWidget *makeRowWidget(const CommandEntry &entry, QWidget *parent)
{
    auto *row = new QWidget(parent);
    row->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(6, 2, 6, 2);
    layout->setSpacing(8);

    const QString text = entry.category.isEmpty()
        ? entry.title
        : QStringLiteral("%1: %2").arg(entry.category, entry.title);
    auto *title = new QLabel(text, row);
    title->setTextFormat(Qt::PlainText);
    layout->addWidget(title, 1);

    if (!entry.shortcut.isEmpty()) {
        auto *shortcut = new QLabel(entry.shortcut, row);
        shortcut->setProperty("tone", QStringLiteral("muted"));
        shortcut->setTextFormat(Qt::PlainText);
        layout->addWidget(shortcut);
    }
    return row;
}

} // namespace

CommandPalette::CommandPalette(QWidget *hostWindow)
    : QFrame(hostWindow), m_host(hostWindow)
{
    setObjectName(QStringLiteral("commandPalette"));
    setAttribute(Qt::WA_StyledBackground, true);
    hide();

    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(24);
    shadow->setOffset(0, 8);
    shadow->setColor(QColor(0, 0, 0, 90));
    setGraphicsEffect(shadow);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    m_input = new QLineEdit(this);
    m_input->setPlaceholderText(QStringLiteral("输入命令…"));
    m_input->setClearButtonEnabled(true);
    m_input->installEventFilter(this);
    root->addWidget(m_input);

    m_list = new QListWidget(this);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setUniformItemSizes(true);
    root->addWidget(m_list, 1);

    connect(m_input, &QLineEdit::textChanged, this, &CommandPalette::refreshList);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *) {
        executeCurrent();
    });

    if (m_host)
        m_host->installEventFilter(this);
}

void CommandPalette::setCommands(const QVector<CommandEntry> &commands)
{
    m_commands = commands;
}

void CommandPalette::togglePalette()
{
    if (isVisible()) closePalette();
    else openPalette();
}

void CommandPalette::openPalette()
{
    m_input->clear();
    refreshList(QString());
    reposition();
    show();
    raise();
    const int dur = UiKit::scaledDuration(140, 75);
    if (dur > 0) {
        const QPoint endPos = pos();
        auto *glide = new QPropertyAnimation(this, "pos", this);
        glide->setDuration(dur);
        glide->setEasingCurve(QEasingCurve::OutCubic);
        glide->setStartValue(endPos - QPoint(0, 8));
        glide->setEndValue(endPos);
        glide->start(QAbstractAnimation::DeleteWhenStopped);
    }
    m_input->setFocus(Qt::ShortcutFocusReason);
    if (qApp) qApp->installEventFilter(this);
}

void CommandPalette::closePalette()
{
    if (!isVisible()) return;
    if (qApp) qApp->removeEventFilter(this);
    hide();
}

void CommandPalette::reposition()
{
    if (!m_host) return;
    const int w = qBound(420, int(m_host->width() * 0.52), 620);
    const int visibleRows = qBound(1, m_list->count(), 10);
    const int rowH = 30;
    const int h = 16 + 34 + 6 + visibleRows * rowH + 8;
    const int x = qMax(12, (m_host->width() - w) / 2);
    const int y = 32;
    setGeometry(x, y, w, h);
}

void CommandPalette::refreshList(const QString &query)
{
    m_list->clear();
    m_visibleIndices.clear();

    const QStringList tokens = query.trimmed().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int i = 0; i < m_commands.size(); ++i) {
        const CommandEntry &entry = m_commands.at(i);
        if (entry.isEnabled && !entry.isEnabled()) continue;
        if (!tokens.isEmpty()) {
            const QString haystack = QStringLiteral("%1 %2 %3 %4")
                .arg(entry.category, entry.title, entry.shortcut, entry.keywords)
                .toLower();
            bool match = true;
            for (const QString &token : tokens) {
                if (!haystack.contains(token)) {
                    match = false;
                    break;
                }
            }
            if (!match) continue;
        }
        m_visibleIndices.append(i);
        auto *item = new QListWidgetItem(m_list);
        item->setSizeHint(QSize(0, 30));
        m_list->addItem(item);
        m_list->setItemWidget(item, makeRowWidget(entry, m_list));
    }

    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
    if (isVisible())
        reposition();
}

void CommandPalette::executeCurrent()
{
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_visibleIndices.size()) return;
    const auto trigger = m_commands.at(m_visibleIndices.at(row)).trigger;
    closePalette();
    if (trigger) trigger();
}

bool CommandPalette::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_host && event->type() == QEvent::Resize && isVisible()) {
        reposition();
    }
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        const int count = m_list->count();
        if (ke->key() == Qt::Key_Escape) {
            closePalette();
            return true;
        }
        if ((ke->key() == Qt::Key_Down || ke->key() == Qt::Key_Up) && count > 0) {
            int row = m_list->currentRow();
            if (row < 0) row = ke->key() == Qt::Key_Down ? 0 : count - 1;
            else if (ke->key() == Qt::Key_Down) row = (row + 1) % count;
            else row = (row - 1 + count) % count;
            m_list->setCurrentRow(row);
            m_list->scrollToItem(m_list->item(row));
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            executeCurrent();
            return true;
        }
    }
    if (isVisible() && event->type() == QEvent::MouseButtonPress) {
        auto *me = static_cast<QMouseEvent *>(event);
        const QPoint globalPos = me->globalPosition().toPoint();
        const QRect paletteGlobal(mapToGlobal(QPoint(0, 0)), size());
        if (!paletteGlobal.contains(globalPos)) {
            closePalette();
        }
    }
    return QFrame::eventFilter(watched, event);
}
