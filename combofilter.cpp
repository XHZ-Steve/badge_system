#include "combofilter.h"
#include "badgetaglineedit.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTimer>
#include <functional>
#include <utility>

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

// 让下拉菜单支持"点击后直接输入文字过滤候选" (子串匹配), 选择/回车后生效
void enableComboFilter(QComboBox *cb)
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
QString comboFilterValue(QComboBox *cb, const QString &allLabel)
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
