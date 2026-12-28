#ifndef OPERATIONLOGVIEW_H
#define OPERATIONLOGVIEW_H

#include <QWidget>
#include <QStringList>

class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QSortFilterProxyModel;
class QVariantAnimation;

class OperationLogView final : public QWidget
{
    Q_OBJECT
public:
    explicit OperationLogView(QWidget *parent = nullptr);

    void setLines(const QStringList &lines);
    void appendLine(const QString &line);
    void focusSearch();
    void playEnterAnimation();
    int count() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void adjustDensity(int deltaPx);
    void updateCountLabel();
    void copySelected();
    void updateScrollBottomButtonPosition();
    void setScrollBottomButtonVisible(bool visible);

    class LogListModel;
    class LogItemDelegate;
    LogListModel *m_model = nullptr;
    LogItemDelegate *m_delegate = nullptr;
    QSortFilterProxyModel *m_proxy = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_countLabel = nullptr;
    QPushButton *m_copyBtn = nullptr;
    QPushButton *m_scrollBottomBtn = nullptr;
    QListView *m_listView = nullptr;
    QVariantAnimation *m_enterAnim = nullptr;
    int m_enterStartScroll = 0;
    int m_enterEndScroll = 0;
    int m_lastScrollValue = 0;
    int m_rowHeight = 32;
};

#endif // OPERATIONLOGVIEW_H
