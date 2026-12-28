#include "tablestatusdelegate.h"

#include <QAbstractItemView>
#include <QPainter>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QTableWidget>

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

void preserveTableStatusOnSelection(QTableWidget *table)
{
    if (table) table->setItemDelegate(new StatusPreservingSelectionDelegate(table));
}
