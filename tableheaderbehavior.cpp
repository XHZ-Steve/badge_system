#include "tableheaderbehavior.h"

#include <QEvent>
#include <QHeaderView>
#include <QMouseEvent>
#include <QTableWidget>

namespace {
class CheckableHeaderFilter final : public QObject
{
public:
    explicit CheckableHeaderFilter(QTableWidget *table)
        : QObject(table), m_table(table), m_header(table->horizontalHeader()) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (!m_header || !m_table || watched != m_header->viewport())
            return QObject::eventFilter(watched, event);
        const auto type = event->type();
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease
            && type != QEvent::MouseButtonDblClick)
            return QObject::eventFilter(watched, event);
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton
            || m_header->logicalIndexAt(mouse->position().toPoint()) != 0)
            return QObject::eventFilter(watched, event);
        if (type == QEvent::MouseButtonDblClick) {
            bool allChecked = true;
            bool hasCheckable = false;
            for (int row = 0; row < m_table->rowCount(); ++row) {
                QTableWidgetItem *item = m_table->item(row, 0);
                if (!item || !(item->flags() & Qt::ItemIsUserCheckable)) continue;
                hasCheckable = true;
                if (item->checkState() != Qt::Checked) allChecked = false;
            }
            if (hasCheckable) {
                const bool sorting = m_table->isSortingEnabled();
                m_table->setSortingEnabled(false);
                for (int row = 0; row < m_table->rowCount(); ++row) {
                    QTableWidgetItem *item = m_table->item(row, 0);
                    if (item && (item->flags() & Qt::ItemIsUserCheckable))
                        item->setCheckState(allChecked ? Qt::Unchecked : Qt::Checked);
                }
                m_table->setSortingEnabled(sorting);
            }
        }
        return true; // 首列表头永远不传给 QHeaderView，因此不会排序或显示排序箭头。
    }

private:
    QTableWidget *m_table = nullptr;
    QHeaderView *m_header = nullptr;
};
}

void enableCheckableHeaderToggle(QTableWidget *table)
{
    if (!table || !table->horizontalHeader() || !table->horizontalHeaderItem(0)) return;
    auto *filter = new CheckableHeaderFilter(table);
    table->horizontalHeader()->viewport()->installEventFilter(filter);
    table->horizontalHeaderItem(0)->setToolTip(
        QStringLiteral("双击全选当前列表；再次双击取消全选（此列不排序）"));
}
