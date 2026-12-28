#ifndef COMMANDPALETTE_H
#define COMMANDPALETTE_H

#include <QFrame>
#include <QVector>
#include <functional>

class QLineEdit;
class QListWidget;
class QListWidgetItem;

struct CommandEntry {
    QString category;
    QString title;
    QString shortcut;
    QString keywords;
    std::function<bool()> isEnabled;
    std::function<void()> trigger;
};

class CommandPalette final : public QFrame
{
    Q_OBJECT
public:
    explicit CommandPalette(QWidget *hostWindow);

    void setCommands(const QVector<CommandEntry> &commands);
    void togglePalette();
    void openPalette();
    void closePalette();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void reposition();
    void refreshList(const QString &query);
    void executeCurrent();

    QWidget *m_host = nullptr;
    QLineEdit *m_input = nullptr;
    QListWidget *m_list = nullptr;
    QVector<CommandEntry> m_commands;
    QVector<int> m_visibleIndices;
};

#endif // COMMANDPALETTE_H
