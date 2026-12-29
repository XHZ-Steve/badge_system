#ifndef UIKIT_H
#define UIKIT_H

#include <QList>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QAbstractButton;
class QApplication;
class QDialog;
class QLabel;
class QMenu;
class QPropertyAnimation;
class QTabBar;
class QTabWidget;
class QTableWidget;
class QVBoxLayout;

namespace UiKit {

enum class AnimationLevel {
    Full = 0,     // 完全动画
    Reduced = 1,  // 更少动画
    Off = 2       // 关闭动画
};

void setAnimationLevel(AnimationLevel level);
AnimationLevel animationLevel();
int scaledDuration(int fullMs, int reducedMs = -1);

struct ColumnSpec {
    int logicalColumn = 0;
    int minWidth = 60;
    int weight = 10;
    int fixedWidth = 0;
    bool defaultVisible = true;
};

// Dynamic property variant helpers (single source of truth, replaces scattered setStyleSheet calls).
void setButtonVariant(QAbstractButton *button, const QString &variant);
void setTone(QWidget *widget, const QString &tone);
void setRole(QWidget *widget, const QString &role);
void setFieldState(QWidget *widget, const QString &state);

// Apply unified single-accent VSCode wireframe palette + QSS.
void applyTheme(QApplication *app, QWidget *mainWindow, bool dark, bool translucentBackdrop = false);
bool isDarkPalette(const QWidget *widget = nullptr);
void applyWindowTitleBarTheme(QWidget *window, bool dark);

// Smooth wheel scrolling, smooth hover transitions, rounded popup menus & animated tab transitions.
void installSmoothScroll(QApplication *app);
void installSmoothHover(QApplication *app);
void applyPopupMenuStyle(QMenu *menu);
void installAnimatedTabWidget(QTabWidget *tabs);

// Tab focus chain helpers (keep Tab focused on interactive inputs & primary actions).
void setTabStop(QWidget *widget, bool enabled);
void optimizeTabChain(QWidget *root);

// Frosted-glass translucent floating panel that blurs pixels from its backdrop source widget.
class FrostedPanel : public QWidget
{
    Q_OBJECT
public:
    explicit FrostedPanel(QWidget *parent = nullptr);
    void setBackdropSource(QWidget *source);
    QWidget *backdropSource() const { return m_backdropSource; }
    void setGhostMode(bool ghost);
    bool isGhostMode() const { return m_ghostMode; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QWidget *m_backdropSource = nullptr;
    bool m_sampling = false;
    bool m_ghostMode = false;
};

// Responsive table setup with proportional auto-fit widths, right-click column picker, and reset.
void configureTable(QTableWidget *table, const QVector<ColumnSpec> &specs, bool checkable = false);

// Zero-space rounded red capsule underline painted directly under a tab bar title.
void setTabAlert(QTabBar *tabBar, int index, bool active, const QString &tooltip = QString());

// Ignore mouse wheel adjustments on unfocused spin boxes and forward scrolling to parent views.
void installWheelFocusGuard(QApplication *app);

// Ctrl+Wheel view scaling on any QTableView/QTableWidget across the app.
void installTableZoom(QApplication *app);

// Flat VSCode-style collapsible wireframe section.
class CollapsibleSection : public QWidget
{
    Q_OBJECT
public:
    explicit CollapsibleSection(const QString &title, bool expanded = true, QWidget *parent = nullptr);

    QWidget *contentWidget() const { return m_content; }
    void setExpanded(bool expanded, bool animated = true);
    bool isExpanded() const { return m_expanded; }
    void setStretchable(bool stretchable);
    QString title() const { return m_title; }
    bool matchesFilter(const QString &query) const;

signals:
    void expandedChanged(bool expanded);

private:
    void updateHeaderText();
    void applySizePolicy();

    QString m_title;
    bool m_expanded = true;
    bool m_stretchable = false;
    QPushButton *m_headerBtn = nullptr;
    QWidget *m_content = nullptr;
    QPropertyAnimation *m_expandAnim = nullptr;
};

// Subtle icon button that fades in when the pointer approaches and fades out when it leaves.
class ProximityIconButton : public QPushButton
{
    Q_OBJECT
    Q_PROPERTY(qreal visualOpacity READ visualOpacity WRITE setVisualOpacity)
public:
    explicit ProximityIconButton(QWidget *hostPage, QWidget *parent = nullptr);

    qreal visualOpacity() const { return m_visualOpacity; }
    void setVisualOpacity(qreal opacity);
    void setForceVisible(bool force);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void setTargetVisible(bool visible);

    QWidget *m_hostPage = nullptr;
    qreal m_visualOpacity = 0.0;
    bool m_hovered = false;
    bool m_forceVisible = false;
    bool m_targetVisible = false;
    QPropertyAnimation *m_fadeAnim = nullptr;
};

// Standardized dialog helpers & footers.
void polishDialog(QDialog *dialog, int margin = 16, int spacing = 10);
QWidget *makeDialogFooter(QPushButton *primary,
                          QPushButton *secondary = nullptr,
                          const QList<QWidget *> &leftWidgets = {});

bool promptText(QWidget *parent,
                const QString &title,
                const QString &label,
                QString *outValue,
                const QString &placeholder = QString(),
                bool password = false);

bool promptMultiLine(QWidget *parent,
                     const QString &title,
                     const QString &label,
                     QString *outValue,
                     const QString &placeholder = QString());

int promptChoice(QWidget *parent,
                 const QString &title,
                 const QString &label,
                 const QStringList &items,
                 int defaultIndex = 0);

} // namespace UiKit

#endif // UIKIT_H
