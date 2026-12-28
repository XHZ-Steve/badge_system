#pragma once

#include <QLineEdit>
#include <QStringList>
#include <functional>

class QComboBox;

class BadgeTagLineEdit : public QLineEdit
{
public:
    explicit BadgeTagLineEdit(QWidget *parent = nullptr);
    const QStringList &tags() const;
    void addTag(const QString &value);
    void clearTags(bool notify = true);
    void setTagsChangedCallback(std::function<void()> callback);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QRect tagRect(int index) const;
    void updateTagGeometry();
    QStringList m_tags;
    QString m_savedPlaceholder;
    std::function<void()> m_changed;
};

BadgeTagLineEdit *comboTagEdit(QComboBox *combo);
QStringList comboTags(QComboBox *combo);
