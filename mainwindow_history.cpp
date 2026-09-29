#include "mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionGraphicsItem>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <utility>

// 还原点图谱使用持续的、与帧率无关的阻尼插值。它不会在鼠标进入/离开时
// 跳到关键帧，而是在每一帧重新计算节点、连线和悬浮支线标题的位置。
class HistoryDotItem final : public QGraphicsPathItem
{
public:
    using QGraphicsPathItem::QGraphicsPathItem;
    QRectF boundingRect() const override { return QRectF(-126, -48, 286, 96); }
    void setDetails(const QString &number, const QString &time, const QString &operation,
                    const QString &meta, const QColor &textColor)
    {
        m_number = number;
        m_time = time;
        m_operation = operation;
        m_meta = meta;
        m_textColor = textColor;
    }
    void setAnimationAmount(qreal amount) { m_amount = amount; update(); }
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
               QWidget *widget = nullptr) override
    {
        QStyleOptionGraphicsItem clean(*option);
        clean.state &= ~QStyle::State_Selected;
        QGraphicsPathItem::paint(painter, &clean, widget);
        if (isSelected()) {
            painter->setRenderHint(QPainter::Antialiasing, true);
            QColor halo = brush().color();
            halo.setAlpha(80);
            painter->setPen(QPen(halo, 3.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(path());
        }
        painter->save();
        painter->setRenderHint(QPainter::TextAntialiasing, true);
        auto smooth = [](qreal from, qreal to, qreal value) {
            const qreal x = qBound(0.0, (value - from) / (to - from), 1.0);
            return x * x * (3.0 - 2.0 * x);
        };
        if (m_amount < 0.58) {
            QColor numberColor = m_textColor;
            numberColor.setAlphaF((1.0 - smooth(0.28, 0.58, m_amount)) * 0.46);
            QFont numberFont = painter->font();
            numberFont.setPointSizeF(qMax(7.5, numberFont.pointSizeF() - 1.0));
            painter->setFont(numberFont);
            painter->setPen(numberColor);
            painter->drawText(QPointF(12.0, 4.0), m_number);
        }
        const qreal dateOnlyAmount = smooth(0.10, 0.22, m_amount)
                                     * (1.0 - smooth(0.30, 0.43, m_amount));
        if (dateOnlyAmount > 0.01) {
            QColor dateColor = m_textColor;
            dateColor.setAlphaF(dateOnlyAmount * 0.72);
            QFont dateFont = painter->font();
            dateFont.setPointSizeF(qMax(7.0, dateFont.pointSizeF() - 1.5));
            painter->setFont(dateFont);
            painter->setPen(dateColor);
            painter->drawText(path().boundingRect(), Qt::AlignCenter, m_time.left(5));
        }
        const qreal summaryAmount = smooth(0.28, 0.42, m_amount)
                                    * (1.0 - smooth(0.58, 0.72, m_amount));
        if (summaryAmount > 0.01) {
            QColor summaryColor = m_textColor;
            summaryColor.setAlphaF(summaryAmount * 0.88);
            QFont summaryFont = painter->font();
            summaryFont.setPointSizeF(qMax(7.0, summaryFont.pointSizeF() - 0.5));
            painter->setFont(summaryFont);
            painter->setPen(summaryColor);
            const QRectF summaryBounds = path().boundingRect().adjusted(10, 3, -10, -3);
            const QString summary = m_time.left(5) + QStringLiteral(" · ") + m_operation;
            painter->drawText(summaryBounds, Qt::AlignCenter,
                              QFontMetrics(summaryFont).elidedText(summary, Qt::ElideRight,
                                                                   qMax(10, qRound(summaryBounds.width()))));
        }
        const qreal headerAmount = smooth(0.60, 0.76, m_amount);
        if (headerAmount > 0.01) {
            QColor secondary = m_textColor;
            secondary.setAlphaF(headerAmount * 0.68);
            QColor primary = m_textColor;
            primary.setAlphaF(smooth(0.64, 0.80, m_amount));
            const QRectF bounds = path().boundingRect().adjusted(15, 9, -15, -8);
            QFont small = painter->font();
            small.setPointSizeF(qMax(7.5, small.pointSizeF() - 1.0));
            painter->setFont(small);
            painter->setPen(secondary);
            painter->drawText(QRectF(bounds.left(), bounds.top(), bounds.width(), 17),
                              Qt::AlignLeft | Qt::AlignVCenter, m_time + QStringLiteral(" · ") + m_number);
            const qreal operationAmount = smooth(0.64, 0.80, m_amount);
            if (operationAmount > 0.01) {
                primary.setAlphaF(operationAmount);
                QFont title = painter->font();
                title.setBold(true);
                title.setPointSizeF(title.pointSizeF() + 1.5);
                painter->setFont(title);
                painter->setPen(primary);
                const QString elided = QFontMetrics(title).elidedText(m_operation, Qt::ElideRight,
                                                                      qMax(10, qRound(bounds.width())));
                painter->drawText(QRectF(bounds.left(), bounds.top() + 19, bounds.width(), 22),
                                  Qt::AlignLeft | Qt::AlignVCenter, elided);
            }
            const qreal metaAmount = smooth(0.82, 0.96, m_amount);
            if (metaAmount > 0.01) {
                secondary.setAlphaF(metaAmount * 0.72);
                painter->setFont(small);
                painter->setPen(secondary);
                painter->drawText(QRectF(bounds.left(), bounds.top() + 43, bounds.width(), 17),
                                  Qt::AlignLeft | Qt::AlignVCenter, m_meta);
            }
        }
        painter->restore();
    }

private:
    QString m_number;
    QString m_time;
    QString m_operation;
    QString m_meta;
    QColor m_textColor;
    qreal m_amount = 0.0;
};

class HistoryMinimap final : public QWidget
{
public:
    explicit HistoryMinimap(QWidget *parent = nullptr) : QWidget(parent)
    {
        setFixedSize(190, 126);
        setMouseTracking(true);
    }

    void setGraph(const QVector<QPointF> &nodes,
                  const QVector<QPair<int, int>> &edges,
                  const QVector<QColor> &colors, const QRectF &bounds)
    {
        m_nodes = nodes;
        m_edges = edges;
        m_colors = colors;
        m_bounds = bounds;
        update();
    }
    void setViewportSceneRect(const QRectF &rect)
    {
        if (m_viewportSceneRect == rect) return;
        m_viewportSceneRect = rect;
        update();
    }
    std::function<void(const QPointF &)> centerRequested;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        QColor panel = dark ? QColor(QStringLiteral("#151821")) : QColor(QStringLiteral("#ffffff"));
        panel.setAlpha(225);
        painter.setPen(QPen(dark ? QColor(QStringLiteral("#555d70"))
                                 : QColor(QStringLiteral("#c9cfdd")), 1.0));
        painter.setBrush(panel);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
        if (m_nodes.isEmpty() || m_bounds.isEmpty()) return;

        painter.setPen(QPen(dark ? QColor(QStringLiteral("#697286"))
                                 : QColor(QStringLiteral("#a9b2c4")), 1.0));
        for (const auto &edge : std::as_const(m_edges)) {
            if (edge.first < 0 || edge.second < 0
                || edge.first >= m_nodes.size() || edge.second >= m_nodes.size()) continue;
            painter.drawLine(mapScenePoint(m_nodes.at(edge.first)),
                             mapScenePoint(m_nodes.at(edge.second)));
        }
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < m_nodes.size(); ++i) {
            painter.setBrush(i < m_colors.size() ? m_colors.at(i) : QColor(QStringLiteral("#4f8cff")));
            painter.drawEllipse(mapScenePoint(m_nodes.at(i)), 2.2, 2.2);
        }

        if (!m_viewportSceneRect.isEmpty()) {
            QColor viewFill(QStringLiteral("#4f8cff"));
            viewFill.setAlpha(30);
            painter.setBrush(viewFill);
            painter.setPen(QPen(QColor(QStringLiteral("#6f9cff")), 1.2));
            painter.drawRoundedRect(mappedViewportRect(), 3, 3);
        }
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton
            || !mappedViewportRect().adjusted(-3, -3, 3, 3).contains(event->position())) {
            QWidget::mousePressEvent(event);
            return;
        }
        m_draggingViewport = true;
        m_dragOffset = unmapWidgetPoint(event->position()) - m_viewportSceneRect.center();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_draggingViewport) {
            if (centerRequested)
                centerRequested(unmapWidgetPoint(event->position()) - m_dragOffset);
            event->accept();
            return;
        }
        setCursor(mappedViewportRect().adjusted(-3, -3, 3, 3).contains(event->position())
                      ? Qt::OpenHandCursor : Qt::ArrowCursor);
        QWidget::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_draggingViewport && event->button() == Qt::LeftButton) {
            m_draggingViewport = false;
            setCursor(Qt::OpenHandCursor);
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QRectF targetRect() const { return QRectF(rect()).adjusted(10, 10, -10, -10); }
    qreal graphScale() const
    {
        const QRectF target = targetRect();
        return qMin(target.width() / qMax<qreal>(1.0, m_bounds.width()),
                    target.height() / qMax<qreal>(1.0, m_bounds.height()));
    }
    QPointF graphOffset() const
    {
        const QRectF target = targetRect();
        const qreal scale = graphScale();
        const QSizeF fitted(m_bounds.width() * scale, m_bounds.height() * scale);
        return QPointF(target.center().x() - fitted.width() * 0.5,
                       target.center().y() - fitted.height() * 0.5);
    }
    QPointF mapScenePoint(const QPointF &point) const
    {
        const qreal scale = graphScale();
        return graphOffset() + QPointF((point.x() - m_bounds.left()) * scale,
                                       (point.y() - m_bounds.top()) * scale);
    }
    QPointF unmapWidgetPoint(const QPointF &point) const
    {
        const qreal scale = qMax<qreal>(0.0001, graphScale());
        const QPointF local = point - graphOffset();
        return m_bounds.topLeft() + QPointF(local.x() / scale, local.y() / scale);
    }
    QRectF mappedViewportRect() const
    {
        if (m_bounds.isEmpty() || m_viewportSceneRect.isEmpty()) return {};
        return QRectF(mapScenePoint(m_viewportSceneRect.topLeft()),
                      mapScenePoint(m_viewportSceneRect.bottomRight()))
            .normalized().intersected(targetRect());
    }
    QVector<QPointF> m_nodes;
    QVector<QPair<int, int>> m_edges;
    QVector<QColor> m_colors;
    QRectF m_bounds;
    QRectF m_viewportSceneRect;
    QPointF m_dragOffset;
    bool m_draggingViewport = false;
};

class HistoryBranchButton final : public QToolButton
{
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (!property("historyCompact").toBool()) {
            QToolButton::paintEvent(event);
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QColor accent = property("historyColor").value<QColor>();
        QColor fill = palette().color(QPalette::Base);
        if (underMouse()) fill = accent;
        if (isDown()) fill = accent.darker(112);
        painter.setPen(QPen(accent, 2.0));
        painter.setBrush(fill);
        painter.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
        const qreal amount = property("historyBubbleAmount").toReal();
        const qreal labelOpacity = qBound(0.0, (amount - 0.60) / 0.40, 1.0);
        if (labelOpacity > 0.001) {
            QFont labelFont = font();
            labelFont.setBold(true);
            painter.setFont(labelFont);
            QColor labelColor = underMouse() ? QColor(Qt::white) : accent;
            labelColor.setAlphaF(labelOpacity);
            painter.setPen(labelColor);
            painter.drawText(rect(), Qt::AlignCenter, text());
        }
    }
};

class HistoryGraphView final : public QGraphicsView
{
public:
    explicit HistoryGraphView(QGraphicsScene *scene, QWidget *parent = nullptr)
        : QGraphicsView(scene, parent)
    {
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
        setRenderHint(QPainter::Antialiasing, true);
        setDragMode(QGraphicsView::NoDrag);
        setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        setFrameShape(QFrame::StyledPanel);
        setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_clock.start();
        m_timer.setTimerType(Qt::PreciseTimer);
        syncRefreshRate();
        connect(&m_timer, &QTimer::timeout, this, [this] { animateFrame(); });
        m_minimap = new HistoryMinimap(viewport());
        m_minimap->centerRequested = [this](const QPointF &center) {
            centerOn(center);
            updateMinimapViewport();
        };
        positionMinimap();
        m_minimap->show();
    }

    struct NodeVisual {
        HistoryDotItem *card = nullptr;
        QPointF center;
        QPointF displayCenter;
        QPointF targetCenter;
        QColor dotColor;
        QColor cardColor;
        QColor textColor;
        QString branchId;
        QString action;
        QPen basePen;
        bool interactive = true;
        qreal amount = 0.0;
        qreal target = 0.0;
        qreal halfHeight = 7.0;
    };
    struct EdgeVisual {
        QGraphicsPathItem *path = nullptr;
        int parent = -1;
        int child = -1;
        QColor baseColor;
    };

    void syncRefreshRate()
    {
        const qreal rate = screen() && screen()->refreshRate() > 0.0
                               ? screen()->refreshRate() : 60.0;
        m_refreshRate = qBound(30.0, rate, 240.0);
        m_timer.setInterval(qMax(4, qRound(1000.0 / m_refreshRate)));
    }

    void resetVisuals()
    {
        for (QToolButton *header : std::as_const(m_headers)) delete header;
        m_headers.clear();
        m_nodes.clear();
        m_edges.clear();
        m_nodeLookup.clear();
        m_edgesByNode.clear();
        m_nearNodes.clear();
        m_animatingNodes.clear();
        m_timer.stop();
        m_pointerInside = false;
        m_contextPinnedIndex = -1;
        m_actionFilter.clear();
        setHoveredNode(0);
        if (m_minimap) m_minimap->setGraph({}, {}, {}, {});
    }
    int addNode(HistoryDotItem *card, const QPointF &center, const QString &branchId,
                const QColor &dotColor, const QColor &cardColor, const QColor &textColor)
    {
        NodeVisual node;
        node.card = card;
        node.center = center;
        node.displayCenter = center;
        node.targetCenter = center;
        node.dotColor = dotColor;
        node.cardColor = cardColor;
        node.textColor = textColor;
        node.branchId = branchId;
        node.action = card->data(1).toString();
        node.basePen = card->pen();
        card->setTransformOriginPoint(QPointF());
        m_nodes.append(node);
        const int index = m_nodes.size() - 1;
        m_nodeLookup.insert(card, index);
        return index;
    }
    void addEdge(QGraphicsPathItem *path, int parent, int child, const QColor &color)
    {
        m_edges.append({path, parent, child, color});
        const int edgeIndex = m_edges.size() - 1;
        m_edgesByNode[parent].append(edgeIndex);
        m_edgesByNode[child].append(edgeIndex);
    }
    void previewExpandedNode(int index)
    {
        if (index < 0 || index >= m_nodes.size() || !m_nodes.at(index).interactive) return;
        for (int nearbyIndex : std::as_const(m_nearNodes)) {
            m_nodes[nearbyIndex].target = 0.0;
            m_nodes[nearbyIndex].targetCenter = m_nodes[nearbyIndex].center;
            m_animatingNodes.insert(nearbyIndex);
        }
        m_nearNodes.clear();
        m_nodes[index].target = 1.0;
        m_nodes[index].targetCenter = m_nodes[index].center;
        m_nearNodes.insert(index);
        m_animatingNodes.insert(index);
        ensureAnimating();
    }
    void previewInfluenceAtNode(int index)
    {
        if (index < 0 || index >= m_nodes.size()) return;
        m_pointerInside = true;
        m_mouseScene = m_nodes.at(index).center;
        updateTargets();
    }
    void focusNode(int index)
    {
        if (index < 0 || index >= m_nodes.size() || !m_nodes.at(index).interactive) return;
        scene()->clearSelection();
        m_nodes[index].card->setSelected(true);
        centerOn(m_nodes[index].displayCenter);
        previewExpandedNode(index);
    }
    void setContentBounds(const QRectF &bounds)
    {
        m_contentBounds = bounds;
        refreshMinimapGraph();
        updateMinimapViewport();
    }
    void fitContent()
    {
        if (m_contentBounds.isEmpty()) return;
        fitInView(m_contentBounds.adjusted(-90, -90, 90, 90), Qt::KeepAspectRatio);
        if (transform().m11() > 1.25) {
            resetTransform();
            scale(1.25, 1.25);
        }
        positionHeaders();
    }
    void resetView()
    {
        resetTransform();
        if (!m_contentBounds.isEmpty()) centerOn(m_contentBounds.center());
        positionHeaders();
    }
    void zoomBy(qreal factor)
    {
        const qreal next = transform().m11() * factor;
        if (next < 0.12 || next > 4.0) return;
        scale(factor, factor);
        positionHeaders();
    }
    void setActionFilter(const QString &action)
    {
        if (m_actionFilter == action) return;
        m_actionFilter = action;
        const QColor muted = palette().color(QPalette::Mid);
        for (int index = 0; index < m_nodes.size(); ++index) {
            NodeVisual &node = m_nodes[index];
            const bool matches = action.isEmpty() || node.action == action;
            node.interactive = matches;
            node.card->setOpacity(matches ? 1.0 : 0.58);
            node.card->setPen(matches ? node.basePen : QPen(muted, 1.3));
            node.card->setAcceptedMouseButtons(matches
                ? Qt::LeftButton | Qt::RightButton : Qt::NoButton);
            node.card->setFlag(QGraphicsItem::ItemIsSelectable, matches);
            if (!matches) {
                node.card->setSelected(false);
                node.target = 0.0;
                node.targetCenter = node.center;
                m_nearNodes.remove(index);
                m_animatingNodes.insert(index);
            }
        }
        refreshMinimapGraph();
        ensureAnimating();
    }
    void addBranchHeader(const QString &branchId, const QString &text, qreal sceneX,
                         const QColor &color, int sequence)
    {
        auto *button = new HistoryBranchButton(viewport());
        button->setText(text);
        button->setCursor(Qt::PointingHandCursor);
        auto *menu = new QMenu(button);
        QAction *locate = menu->addAction(QStringLiteral("定位到支线最新节点"));
        QAction *restore = menu->addAction(QStringLiteral("还原到支线最新节点（新支线）"));
        menu->addSeparator();
        QAction *remove = menu->addAction(QStringLiteral("删除整条支线（不影响现有数据）"));
        connect(locate, &QAction::triggered, this, [this, branchId] {
            if (branchLocateRequested) branchLocateRequested(branchId);
        });
        connect(restore, &QAction::triggered, this, [this, branchId] {
            if (branchRestoreRequested) branchRestoreRequested(branchId);
        });
        connect(remove, &QAction::triggered, this, [this, branchId] {
            if (branchMenuRequested) branchMenuRequested(branchId, QCursor::pos());
        });
        connect(button, &QToolButton::clicked, this, [this, branchId] {
            if (branchLocateRequested) branchLocateRequested(branchId);
        });
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this, [button, menu](const QPoint &pos) {
            menu->exec(button->mapToGlobal(pos));
        });
        button->setProperty("historySceneX", sceneX);
        button->setProperty("historyFullText", text);
        button->setProperty("historySequence", sequence);
        button->setProperty("historyColor", color);
        button->setProperty("historyCompact", false);
        button->setProperty("historyBubbleIndex", -1);
        button->setProperty("historyBubbleAmount", 0.0);
        button->setProperty("historyBubbleTarget", 0.0);
        applyHeaderStyle(button, false);
        button->setMouseTracking(true);
        button->installEventFilter(this);
        button->adjustSize();
        button->show();
        m_headers.append(button);
        positionHeaders();
    }
    void previewBranchInfluence(int sequence)
    {
        positionHeaders();
        for (QToolButton *button : std::as_const(m_headers)) {
            if (button->property("historySequence").toInt() != sequence) continue;
            updateBranchBubbleTargets(button->geometry().center(), true);
            break;
        }
    }

    std::function<void(qint64, const QPoint &)> nodeMenuRequested;
    std::function<void(const QString &, const QPoint &)> branchMenuRequested;
    std::function<void(const QString &)> branchLocateRequested;
    std::function<void(const QString &)> branchRestoreRequested;
    std::function<void(qint64)> nodeHovered;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        auto *button = qobject_cast<QToolButton *>(watched);
        if (!button || !m_headers.contains(button)
            || !button->property("historyCompact").toBool())
            return QGraphicsView::eventFilter(watched, event);
        if (event->type() == QEvent::Enter || event->type() == QEvent::MouseMove) {
            const QPoint viewportPos = viewport()->mapFromGlobal(QCursor::pos());
            updateBranchBubbleTargets(viewportPos, true);
            QToolTip::showText(QCursor::pos(),
                button->property("historyFullText").toString()
                    + QStringLiteral("\n左键定位最新节点 · 右键管理支线"), button);
        } else if (event->type() == QEvent::Leave) {
            QToolTip::hideText();
            const QPoint viewportPos = viewport()->mapFromGlobal(QCursor::pos());
            updateBranchBubbleTargets(viewportPos, viewport()->rect().contains(viewportPos));
        } else if (event->type() == QEvent::ToolTip) {
            QToolTip::showText(QCursor::pos(),
                button->property("historyFullText").toString()
                    + QStringLiteral("\n左键定位最新节点 · 右键管理支线"), button);
            return true;
        }
        return QGraphicsView::eventFilter(watched, event);
    }
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ScreenChangeInternal) syncRefreshRate();
        return QGraphicsView::event(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging) {
            const QPointF current = event->position();
            const QPointF delta = current - m_lastDragPosition;
            const qint64 elapsed = qMax<qint64>(1, m_dragClock.restart());
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - qRound(delta.x()));
            verticalScrollBar()->setValue(verticalScrollBar()->value() - qRound(delta.y()));
            const QPointF instantaneous = delta * (1000.0 / elapsed);
            m_velocity = m_velocity * 0.62 + instantaneous * 0.38;
            m_lastDragPosition = current;
            event->accept();
            return;
        }
        if (m_contextPinnedIndex >= 0) m_contextPinnedIndex = -1;
        m_pointerInside = true;
        m_mouseScene = mapToScene(event->position().toPoint());
        updateTargets();
        updateBranchBubbleTargets(event->position().toPoint(), true);
        QGraphicsView::mouseMoveEvent(event);
    }
    void enterEvent(QEnterEvent *event) override
    {
        m_pointerInside = true;
        QGraphicsView::enterEvent(event);
    }
    void leaveEvent(QEvent *event) override
    {
        m_pointerInside = false;
        updateTargets();
        updateBranchBubbleTargets({}, false);
        setHoveredNode(0);
        QGraphicsView::leaveEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        const int hitIndex = interactiveNodeAt(event->position().toPoint());
        if (event->button() == Qt::LeftButton && hitIndex < 0) {
            m_contextPinnedIndex = -1;
            m_dragging = true;
            m_pointerInside = false;
            updateTargets();
            setHoveredNode(0);
            m_velocity = {};
            m_lastDragPosition = event->position();
            m_dragClock.restart();
            viewport()->setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        m_velocity = {};
        QGraphicsView::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_dragging && event->button() == Qt::LeftButton) {
            m_dragging = false;
            viewport()->unsetCursor();
            // 极短或极慢拖动不触发惯性，避免画布在点按后漂移。
            if (QLineF(QPointF(), m_velocity).length() < 90.0) m_velocity = {};
            ensureAnimating();
            event->accept();
            return;
        }
        QGraphicsView::mouseReleaseEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        const int index = interactiveNodeAt(event->pos());
        if (index >= 0 && nodeMenuRequested) {
            m_contextPinnedIndex = index;
            NodeVisual &node = m_nodes[index];
            node.target = 1.0;
            node.targetCenter = node.center;
            m_nearNodes.insert(index);
            m_animatingNodes.insert(index);
            ensureAnimating();
            const qint64 id = node.card->data(0).toLongLong();
            nodeMenuRequested(id, event->globalPos());
            event->accept();
            return;
        }
        QGraphicsView::contextMenuEvent(event);
    }
    void wheelEvent(QWheelEvent *event) override
    {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            const qreal factor = std::pow(1.0015, event->angleDelta().y());
            zoomBy(factor);
            event->accept();
            return;
        }
        QGraphicsView::wheelEvent(event);
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QGraphicsView::resizeEvent(event);
        positionMinimap();
        positionHeaders();
    }
    void scrollContentsBy(int dx, int dy) override
    {
        QGraphicsView::scrollContentsBy(dx, dy);
        positionHeaders();
    }

private:
    int interactiveNodeAt(const QPoint &viewportPosition) const
    {
        QGraphicsItem *item = itemAt(viewportPosition);
        while (item && !m_nodeLookup.contains(item)) item = item->parentItem();
        if (!item) return -1;
        const int index = m_nodeLookup.value(item, -1);
        return index >= 0 && index < m_nodes.size() && m_nodes.at(index).interactive
            ? index : -1;
    }
    void positionMinimap()
    {
        if (!m_minimap) return;
        constexpr int margin = 14;
        m_minimap->move(qMax(margin, viewport()->width() - m_minimap->width() - margin),
                        qMax(margin, viewport()->height() - m_minimap->height() - margin));
        m_minimap->raise();
    }
    void refreshMinimapGraph()
    {
        if (!m_minimap) return;
        QVector<QPointF> nodes;
        QVector<QColor> colors;
        QVector<QPair<int, int>> edges;
        nodes.reserve(m_nodes.size());
        colors.reserve(m_nodes.size());
        edges.reserve(m_edges.size());
        const QColor muted = palette().color(QPalette::Mid);
        for (const NodeVisual &node : std::as_const(m_nodes)) {
            nodes.append(node.center);
            colors.append(node.interactive ? node.dotColor : muted);
        }
        for (const EdgeVisual &edge : std::as_const(m_edges))
            edges.append({edge.parent, edge.child});
        m_minimap->setGraph(nodes, edges, colors, m_contentBounds);
    }
    void updateMinimapViewport()
    {
        if (!m_minimap) return;
        m_minimap->setViewportSceneRect(mapToScene(viewport()->rect()).boundingRect());
    }
    void applyHeaderStyle(QToolButton *button, bool compact)
    {
        const QColor color = button->property("historyColor").value<QColor>();
        if (compact) {
            button->setStyleSheet(QString());
            button->update();
        } else {
            button->setStyleSheet(QStringLiteral(
                "QToolButton{padding:5px 9px;border-radius:7px;border:1px solid %1;"
                "background:palette(base);font-weight:600;}"
                "QToolButton:hover{background:palette(alternate-base);}")
                .arg(color.name()));
        }
    }
    void updateBranchBubbleTargets(const QPoint &viewportPos, bool active)
    {
        bool needsAnimation = false;
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            qreal target = 0.0;
            if (active) {
                const QPointF delta = QPointF(viewportPos) - button->geometry().center();
                // 左侧轨道形成纵向波峰；横向距离只负责控制波纹是否进入。
                const qreal horizontalGate = std::exp(-qPow(qAbs(delta.x()) / 62.5, 2.0));
                const qreal verticalWave = std::exp(-qPow(qAbs(delta.y()) / 41.0, 2.0));
                target = qBound(0.0, horizontalGate * verticalWave, 1.0);
            }
            button->setProperty("historyBubbleTarget", target);
            if (qAbs(button->property("historyBubbleAmount").toReal() - target) > 0.001)
                needsAnimation = true;
        }
        if (needsAnimation) ensureAnimating();
    }
    void setHoveredNode(qint64 id)
    {
        if (m_hoveredNodeId == id) return;
        m_hoveredNodeId = id;
        if (nodeHovered) nodeHovered(id);
    }
    void updateHoveredNode()
    {
        if (!m_pointerInside || m_dragging) { setHoveredNode(0); return; }
        qint64 bestId = 0;
        qreal bestAmount = -1.0;
        for (int index : std::as_const(m_nearNodes)) {
            const NodeVisual &node = m_nodes.at(index);
            if (!node.card->shape().contains(node.card->mapFromScene(m_mouseScene))) continue;
            if (node.amount > bestAmount) {
                bestAmount = node.amount;
                bestId = node.card->data(0).toLongLong();
            }
        }
        setHoveredNode(bestId);
    }
    void ensureAnimating()
    {
        if (m_timer.isActive()) return;
        m_clock.restart();
        m_timer.start();
    }
    void updateTargets()
    {
        for (int index : std::as_const(m_nearNodes)) {
            m_nodes[index].target = 0.0;
            m_nodes[index].targetCenter = m_nodes[index].center;
            m_animatingNodes.insert(index);
        }
        m_nearNodes.clear();
        if (m_pointerInside) {
            const QRectF influenceArea(m_mouseScene.x() - 920.0, m_mouseScene.y() - 920.0,
                                       1840.0, 1840.0);
            const QList<QGraphicsItem *> nearbyItems = scene()->items(influenceArea);
            QSet<int> visited;
            QVector<QPair<qreal, int>> candidates;
            for (QGraphicsItem *item : nearbyItems) {
                while (item && !m_nodeLookup.contains(item)) item = item->parentItem();
                if (!item) continue;
                const int index = m_nodeLookup.value(item);
                if (visited.contains(index)) continue;
                visited.insert(index);
                const NodeVisual &node = m_nodes.at(index);
                if (!node.interactive) continue;
                const qreal distance = QLineF(node.center, m_mouseScene).length();
                if (distance < 900.0) candidates.append({distance, index});
            }
            std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
                return left.first < right.first;
            });
            // 先由全局最近节点确定鼠标当前所在支线，之后的展开、波纹与位移
            // 都严格限制在该支线内，避免相邻支线被一起推开。
            if (!candidates.isEmpty()) {
                const QString activeBranch = m_nodes.at(candidates.first().second).branchId;
                candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                    [this, &activeBranch](const QPair<qreal, int> &candidate) {
                        return m_nodes.at(candidate.second).branchId != activeBranch;
                    }), candidates.end());
            }
            const std::array<qreal, 3> rankStrength = {1.0, 0.86, 0.72};
            int coreCount = 0;
            while (coreCount < qMin(3, candidates.size())
                   && candidates.at(coreCount).first < 120.0) ++coreCount;
            for (int rank = 0; rank < candidates.size(); ++rank) {
                const qreal distance = candidates.at(rank).first;
                const int index = candidates.at(rank).second;
                NodeVisual &node = m_nodes[index];
                if (rank < coreCount) {
                    node.target = rankStrength.at(rank);
                } else {
                    const qreal tailDistance = qMax(0.0, distance - 260.0);
                    node.target = 0.16 * std::exp(-qPow(tailDistance / 255.0, 2.0));
                }
                if (node.target < 0.003) continue;
                // 只沿支线纵轴腾出空间；横坐标固定，视觉上不会侵入相邻支线。
                const qreal vertical = node.center.y() - m_mouseScene.y();
                node.targetCenter = QPointF(node.center.x(),
                    m_mouseScene.y() + vertical * (1.0 + 0.70 * node.target));
                m_nearNodes.insert(index);
                m_animatingNodes.insert(index);
            }
        }
        if (m_contextPinnedIndex >= 0 && m_contextPinnedIndex < m_nodes.size()
            && m_nodes.at(m_contextPinnedIndex).interactive) {
            NodeVisual &node = m_nodes[m_contextPinnedIndex];
            node.target = 1.0;
            node.targetCenter = node.center;
            m_nearNodes.insert(m_contextPinnedIndex);
            m_animatingNodes.insert(m_contextPinnedIndex);
        }
        if (!m_animatingNodes.isEmpty()) ensureAnimating();
    }
    void updateEdge(EdgeVisual &edge)
    {
        if (edge.parent < 0 || edge.child < 0
            || edge.parent >= m_nodes.size() || edge.child >= m_nodes.size()) return;
        const NodeVisual &parent = m_nodes.at(edge.parent);
        const NodeVisual &child = m_nodes.at(edge.child);
        const qreal parentRadius = parent.halfHeight;
        const qreal childRadius = child.halfHeight;
        const QPointF from = parent.displayCenter + QPointF(0.0, parentRadius);
        const QPointF to = child.displayCenter - QPointF(0.0, childRadius);
        QPainterPath curve(from);
        const qreal middle = (from.y() + to.y()) * 0.5;
        curve.cubicTo(QPointF(from.x(), middle), QPointF(to.x(), middle), to);
        edge.path->setPath(curve);
        const qreal glow = qMax(parent.amount, child.amount);
        QColor color = edge.baseColor;
        color.setAlphaF(0.55 + glow * 0.45);
        edge.path->setPen(QPen(color, 1.6 + glow * 2.2, Qt::SolidLine, Qt::RoundCap));
    }
    void animateFrame()
    {
        const qint64 elapsed = m_clock.restart();
        const qreal seconds = qBound(0.001, elapsed / 1000.0, 0.05);
        // 时间常数约 75ms；无论显示器刷新率如何，视觉速度都保持一致。
        const qreal alpha = 1.0 - std::exp(-seconds / 0.075);
        QSet<int> settled;
        QSet<int> edgesToUpdate;
        for (int index : std::as_const(m_animatingNodes)) {
            NodeVisual &node = m_nodes[index];
            node.amount += (node.target - node.amount) * alpha;
            node.displayCenter += (node.targetCenter - node.displayCenter) * alpha;
            if (qAbs(node.target - node.amount) <= 0.001
                && QLineF(node.displayCenter, node.targetCenter).length() <= 0.08) {
                node.amount = node.target;
                node.displayCenter = node.targetCenter;
                settled.insert(index);
            }
            auto keyed = [amount = node.amount](const std::array<qreal, 6> &values) {
                const qreal scaled = qBound(0.0, amount, 1.0) * 5.0;
                const int segment = qMin(4, int(std::floor(scaled)));
                qreal local = scaled - segment;
                local = local * local * (3.0 - 2.0 * local);
                return values[segment] + (values[segment + 1] - values[segment]) * local;
            };
            const qreal width = keyed({14.0, 54.0, 92.0, 142.0, 194.0, 240.0});
            const qreal height = keyed({14.0, 22.0, 30.0, 44.0, 64.0, 84.0});
            node.halfHeight = height * 0.5;
            QPainterPath shape;
            shape.addRoundedRect(QRectF(-width * 0.5, -height * 0.5, width, height),
                                 qMin(height * 0.5, 7.0 + node.amount * 7.0),
                                 qMin(height * 0.5, 7.0 + node.amount * 7.0));
            node.card->setPath(shape);
            node.card->setPos(node.displayCenter);
            const auto mix = [progress = node.amount](int from, int to) {
                return qRound(from + (to - from) * progress);
            };
            const QColor muted = palette().color(QPalette::Mid);
            const QColor dot = node.interactive ? node.dotColor : muted;
            const QColor card = node.interactive ? node.cardColor : muted;
            node.card->setBrush(QColor(mix(dot.red(), card.red()),
                                       mix(dot.green(), card.green()),
                                       mix(dot.blue(), card.blue())));
            node.card->setZValue(node.amount * 20.0 + (node.card->isSelected() ? 30.0 : 0.0));
            node.card->setAnimationAmount(node.amount);
            for (int edge : m_edgesByNode.value(index)) edgesToUpdate.insert(edge);
        }
        for (int index : std::as_const(settled)) m_animatingNodes.remove(index);
        bool branchAnimationActive = false;
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            qreal amount = button->property("historyBubbleAmount").toReal();
            const qreal target = button->property("historyBubbleTarget").toReal();
            amount += (target - amount) * alpha;
            if (qAbs(target - amount) <= 0.001) amount = target;
            else branchAnimationActive = true;
            button->setProperty("historyBubbleAmount", amount);
        }
        int bubbleHeight = 0;
        int visibleBubbles = 0;
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            bubbleHeight += qRound(14.0 + 30.0
                                   * button->property("historyBubbleAmount").toReal());
            ++visibleBubbles;
        }
        if (visibleBubbles > 1) bubbleHeight += (visibleBubbles - 1) * 7;
        int bubbleTop = qMax(12, (viewport()->height() - bubbleHeight) / 2);
        for (QToolButton *button : std::as_const(m_headers)) {
            if (!button->isVisible() || !button->property("historyCompact").toBool()) continue;
            const qreal amount = button->property("historyBubbleAmount").toReal();
            const int diameter = qRound(14.0 + 30.0 * amount);
            button->setGeometry(14 + (44 - diameter) / 2, bubbleTop,
                                diameter, diameter);
            bubbleTop += diameter + 7;
            button->update();
        }
        if (!m_dragging && !m_velocity.isNull()) {
            horizontalScrollBar()->setValue(horizontalScrollBar()->value()
                                             - qRound(m_velocity.x() * seconds));
            verticalScrollBar()->setValue(verticalScrollBar()->value()
                                           - qRound(m_velocity.y() * seconds));
            m_velocity *= std::exp(-seconds / 0.42);
            if (QLineF(QPointF(), m_velocity).length() < 8.0) m_velocity = {};
        }
        for (int edge : std::as_const(edgesToUpdate)) updateEdge(m_edges[edge]);
        updateHoveredNode();
        if (!edgesToUpdate.isEmpty()) viewport()->update();
        if (m_animatingNodes.isEmpty() && m_velocity.isNull() && !m_dragging
            && !branchAnimationActive) m_timer.stop();
    }
    void positionHeaders()
    {
        QVector<QToolButton *> ordered = m_headers;
        std::sort(ordered.begin(), ordered.end(), [](QToolButton *left, QToolButton *right) {
            return left->property("historySequence").toInt()
                   < right->property("historySequence").toInt();
        });
        m_headers = ordered;
        int bubbleHeight = 0;
        for (QToolButton *button : std::as_const(ordered))
            bubbleHeight += qRound(14.0 + 30.0
                * button->property("historyBubbleAmount").toReal());
        if (ordered.size() > 1) bubbleHeight += (ordered.size() - 1) * 7;
        int bubbleTop = qMax(12, (viewport()->height() - bubbleHeight) / 2);
        int bubbleIndex = 0;
        for (QToolButton *button : std::as_const(ordered)) {
            button->setMinimumSize(0, 0);
            button->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            if (!button->property("historyCompact").toBool()) applyHeaderStyle(button, true);
            button->setProperty("historyCompact", true);
            button->setProperty("historyBubbleIndex", bubbleIndex++);
            button->setText(QString::number(button->property("historySequence").toInt()));
            const qreal amount = button->property("historyBubbleAmount").toReal();
            const int diameter = qRound(14.0 + 30.0 * amount);
            button->setGeometry(14 + (44 - diameter) / 2, bubbleTop,
                                diameter, diameter);
            bubbleTop += diameter + 7;
            button->setToolTip(QString());
            button->show();
            button->raise();
        }
        updateMinimapViewport();
        positionMinimap();
    }

    QVector<NodeVisual> m_nodes;
    QVector<EdgeVisual> m_edges;
    QHash<QGraphicsItem *, int> m_nodeLookup;
    QHash<int, QVector<int>> m_edgesByNode;
    QSet<int> m_nearNodes;
    QSet<int> m_animatingNodes;
    QVector<QToolButton *> m_headers;
    HistoryMinimap *m_minimap = nullptr;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QElapsedTimer m_dragClock;
    QPointF m_mouseScene;
    QPointF m_lastDragPosition;
    QPointF m_velocity;
    bool m_dragging = false;
    bool m_pointerInside = false;
    int m_contextPinnedIndex = -1;
    qreal m_refreshRate = 60.0;
    qint64 m_hoveredNodeId = 0;
    QString m_actionFilter;
    QRectF m_contentBounds;
};

void MainWindow::onRestorePoints()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("人员还原点与时间支线"));
    dialog.resize(1080, 650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral(
        "从上向下表示时间推进。节点只在最近支线内展开；Ctrl + 滚轮缩放视图。"
        "左侧支线圆点左键定位、右键管理。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *scene = new QGraphicsScene(&dialog);
    auto *view = new HistoryGraphView(scene, &dialog);
    QTimer::singleShot(0, view, [view] { view->syncRefreshRate(); });
    auto *canvasTools = new QHBoxLayout;
    auto *viewMenuButton = new QToolButton(&dialog);
    viewMenuButton->setText(QStringLiteral("视图"));
    auto *viewMenu = new QMenu(viewMenuButton);
    QAction *fitViewAction = viewMenu->addAction(QStringLiteral("适应全部节点"));
    QAction *currentViewAction = viewMenu->addAction(QStringLiteral("定位当前节点"));
    viewMenu->addSeparator();
    QAction *zoomInAction = viewMenu->addAction(QStringLiteral("放大"));
    QAction *zoomOutAction = viewMenu->addAction(QStringLiteral("缩小"));
    QAction *resetViewAction = viewMenu->addAction(QStringLiteral("重置为 100%"));
    connect(viewMenuButton, &QToolButton::clicked, &dialog, [viewMenuButton, viewMenu] {
        viewMenu->exec(viewMenuButton->mapToGlobal(QPoint(0, viewMenuButton->height() + 4)));
    });
    auto *nodeTypeFilter = new QComboBox(&dialog);
    nodeTypeFilter->setMinimumWidth(132);
    nodeTypeFilter->addItem(QStringLiteral("全部节点"), QString());
    nodeTypeFilter->addItem(QStringLiteral("新增人员"), QStringLiteral("insert"));
    nodeTypeFilter->addItem(QStringLiteral("修改人员"), QStringLiteral("update"));
    nodeTypeFilter->addItem(QStringLiteral("删除人员"), QStringLiteral("delete"));
    nodeTypeFilter->addItem(QStringLiteral("导入照片"), QStringLiteral("photo"));
    nodeTypeFilter->addItem(QStringLiteral("创建支线"), QStringLiteral("restore"));
    nodeTypeFilter->addItem(QStringLiteral("撤回操作"), QStringLiteral("revert"));
    nodeTypeFilter->addItem(QStringLiteral("初始基线"), QStringLiteral("baseline"));
    nodeTypeFilter->setToolTip(QStringLiteral("按操作类型筛选；其他节点会灰显且不参与交互"));
    if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_FILTER_UPDATE"))
        nodeTypeFilter->setCurrentIndex(nodeTypeFilter->findData(QStringLiteral("update")));
    auto *historySearch = new QLineEdit(&dialog);
    historySearch->setPlaceholderText(QStringLiteral("查找节点编号、操作、日期或支线…"));
    historySearch->setClearButtonEnabled(true);
    historySearch->setMaximumWidth(390);
    auto *previousMatchButton = new QToolButton(&dialog);
    previousMatchButton->setText(QStringLiteral("‹"));
    previousMatchButton->setToolTip(QStringLiteral("上一个匹配项"));
    auto *nextMatchButton = new QToolButton(&dialog);
    nextMatchButton->setText(QStringLiteral("›"));
    nextMatchButton->setToolTip(QStringLiteral("下一个匹配项（Enter）"));
    auto *matchCountLabel = new QLabel(&dialog);
    matchCountLabel->setMinimumWidth(70);
    canvasTools->addWidget(viewMenuButton);
    canvasTools->addWidget(nodeTypeFilter);
    canvasTools->addStretch();
    canvasTools->addWidget(historySearch);
    canvasTools->addWidget(previousMatchButton);
    canvasTools->addWidget(nextMatchButton);
    canvasTools->addWidget(matchCountLabel);
    layout->addLayout(canvasTools);
    const bool historyDark = palette().color(QPalette::Base).lightness() < 128;
    QRadialGradient canvasGradient(QPointF(430, 210), 920);
    canvasGradient.setColorAt(0.0, historyDark ? QColor(QStringLiteral("#242938"))
                                               : QColor(QStringLiteral("#f7f8ff")));
    canvasGradient.setColorAt(1.0, historyDark ? QColor(QStringLiteral("#181b24"))
                                               : QColor(QStringLiteral("#edf0fa")));
    view->setBackgroundBrush(canvasGradient);
    view->setFrameShape(QFrame::NoFrame);
    view->setStyleSheet(QStringLiteral("QGraphicsView{border-radius:14px;border:1px solid %1;}")
                            .arg(historyDark ? QStringLiteral("#343a4d") : QStringLiteral("#d9deef")));
    layout->addWidget(view, 1);
    auto *details = new QLabel(QStringLiteral("请选择一个时间节点"), &dialog);
    details->setWordWrap(true);
    details->setMinimumHeight(48);
    details->setObjectName(QStringLiteral("historyNodeDetails"));
    details->setStyleSheet(QStringLiteral(
        "QLabel#historyNodeDetails{padding:10px 14px;border:0;border-radius:11px;background:palette(alternate-base);}"));
    layout->addWidget(details);
    auto *actions = new QHBoxLayout;
    auto *restoreButton = new QPushButton(QStringLiteral("还原到此时间点（新支线）"), &dialog);
    auto *revertButton = new QPushButton(QStringLiteral("撤回此操作"), &dialog);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    restoreButton->setStyleSheet(QStringLiteral(
        "QPushButton{padding:7px 14px;border:0;border-radius:8px;background:#557cff;color:white;font-weight:600;}"
        "QPushButton:hover{background:#6c8dff;}QPushButton:pressed{background:#4267dd;}"));
    revertButton->setStyleSheet(QStringLiteral("QPushButton{padding:7px 13px;border-radius:8px;}"));
    closeButton->setStyleSheet(QStringLiteral("QPushButton{padding:7px 18px;border-radius:8px;}"));
    actions->addWidget(restoreButton);
    actions->addWidget(revertButton);
    actions->addStretch();
    actions->addWidget(closeButton);
    layout->addLayout(actions);

    auto actionText = [](const QString &action) -> QString {
        if (action == QStringLiteral("baseline")) return QStringLiteral("初始完整基线");
        if (action == QStringLiteral("restore")) return QStringLiteral("创建还原支线");
        if (action == QStringLiteral("revert")) return QStringLiteral("撤回并合并时间线");
        return QString();
    };
    const QVector<QColor> branchColors = {
        QColor(QStringLiteral("#4f8cff")), QColor(QStringLiteral("#22a06b")),
        QColor(QStringLiteral("#a66cff")), QColor(QStringLiteral("#e67e22")),
        QColor(QStringLiteral("#d84a73")), QColor(QStringLiteral("#00a3a3")),
        QColor(QStringLiteral("#7f8c2f")), QColor(QStringLiteral("#82664a"))};
    auto refreshAll = [&]() {
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        refreshPrintTasks();
        updateStatus();
    };
    QMap<qint64, PersonHistoryPoint> displayedPoints;
    QMap<qint64, int> visualIndices;
    QMap<QString, qint64> branchLatest;
    qint64 currentVisibleId = 0;
    std::function<void()> refreshSearchResults;
    std::function<void()> reload;
    reload = [&]() {
        view->resetVisuals();
        scene->clear();
        details->setText(QStringLiteral("请选择一个时间节点"));
        QVector<PersonHistoryPoint> points = m_db.personHistory();
        std::reverse(points.begin(), points.end());
        displayedPoints.clear();
        visualIndices.clear();
        branchLatest.clear();
        currentVisibleId = 0;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            displayedPoints.insert(point.id, point);
            if (point.current) currentVisibleId = point.id;
        }
        QMap<QString, int> branchLanes;
        QMap<qint64, int> depths;
        QMap<qint64, QPointF> positions;
        QMap<qint64, PersonHistoryPoint> byId;
        QMap<QString, int> branchNodeCounts;
        QMap<QString, int> branchChildren;
        QMap<QString, QString> branchCreated;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            if (!branchLanes.contains(point.branchId))
                branchLanes.insert(point.branchId, branchLanes.size());
            const int depth = point.parentId > 0 ? depths.value(point.parentId, -1) + 1 : 0;
            depths.insert(point.id, depth);
            positions.insert(point.id, QPointF(branchLanes.value(point.branchId) * 195.0 + 185.0,
                                                depth * 58.0 + 155.0));
            byId.insert(point.id, point);
            branchLatest.insert(point.branchId, point.id);
            branchNodeCounts[point.branchId]++;
            if (!branchCreated.contains(point.branchId)) branchCreated.insert(point.branchId, point.createdAt);
            if (point.parentId > 0 && byId.contains(point.parentId)
                && byId.value(point.parentId).branchId != point.branchId)
                branchChildren[byId.value(point.parentId).branchId]++;
        }
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        const QColor lineBase = dark ? QColor(QStringLiteral("#596170")) : QColor(QStringLiteral("#a9b1bd"));

        for (auto it = branchLanes.cbegin(); it != branchLanes.cend(); ++it) {
            const QColor color = branchColors.at(it.value() % branchColors.size());
            const QDateTime created = QDateTime::fromString(branchCreated.value(it.key()), Qt::ISODateWithMs);
            view->addBranchHeader(it.key(),
                QStringLiteral("● 支线 %1  ·  %2 节点  ·  %3 分支  ·  %4")
                    .arg(it.key().left(8)).arg(branchNodeCounts.value(it.key()))
                    .arg(branchChildren.value(it.key()))
                    .arg(created.isValid() ? created.toLocalTime().toString(QStringLiteral("MM-dd HH:mm"))
                                           : branchCreated.value(it.key())),
                it.value() * 195.0 + 50.0, color, it.value() + 1);
        }
        QMap<qint64, int> nodeIndices;
        QMap<qint64, QGraphicsPathItem *> pendingLines;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            if (point.parentId <= 0 || !positions.contains(point.parentId)) continue;
            const QPointF parent = positions.value(point.parentId) + QPointF(0.0, 7.0);
            const QPointF child = positions.value(point.id) - QPointF(0.0, 7.0);
            QPainterPath path(parent);
            const qreal middleY = (parent.y() + child.y()) / 2.0;
            path.cubicTo(QPointF(parent.x(), middleY), QPointF(child.x(), middleY), child);
            auto *line = scene->addPath(path, QPen(lineBase, 2.0, Qt::SolidLine, Qt::RoundCap));
            line->setZValue(-2.0);
            pendingLines.insert(point.id, line);
        }
        QGraphicsItem *currentItem = nullptr;
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            const int lane = branchLanes.value(point.branchId);
            const QColor color = branchColors.at(lane % branchColors.size());
            QPainterPath cardPath;
            cardPath.addEllipse(QRectF(-7, -7, 14, 14));
            auto *card = new HistoryDotItem(cardPath);
            card->setPen(QPen(point.current ? QColor(QStringLiteral("#ffffff")) : color,
                              point.current ? 3.0 : 1.5));
            card->setBrush(QBrush(color));
            scene->addItem(card);
            card->setPos(positions.value(point.id));
            card->setFlag(QGraphicsItem::ItemIsSelectable, true);
            card->setData(0, point.id);
            card->setData(1, point.action);
            card->setData(2, point.label);
            card->setData(3, point.branchId);
            card->setData(4, point.changeCount);
            card->setData(5, point.parentId);
            card->setData(6, point.createdAt);
            const QString special = actionText(point.action);
            const QString operation = special.isEmpty() ? point.label : special;
            const QDateTime time = QDateTime::fromString(point.createdAt, Qt::ISODateWithMs);
            const QString shortTime = time.isValid()
                ? time.toLocalTime().toString(QStringLiteral("MM-dd HH:mm")) : point.createdAt;
            const QColor expandedCard = historyDark ? QColor(QStringLiteral("#252a38"))
                                                    : QColor(QStringLiteral("#ffffff"));
            const QColor expandedText = historyDark ? QColor(QStringLiteral("#f3f5ff"))
                                                    : QColor(QStringLiteral("#252b3b"));
            card->setDetails(QStringLiteral("#%1").arg(point.id), shortTime, operation,
                             QStringLiteral("影响 %1 人 · 父节点 %2 · 支线 %3")
                                 .arg(point.changeCount)
                                 .arg(point.parentId > 0 ? QStringLiteral("#%1").arg(point.parentId)
                                                       : QStringLiteral("—"))
                                 .arg(point.branchId.left(8)), expandedText);
            const int index = view->addNode(card, positions.value(point.id), point.branchId, color,
                                            expandedCard, expandedText);
            nodeIndices.insert(point.id, index);
            visualIndices.insert(point.id, index);
            if (point.current) {
                currentItem = card;
                if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_HOVER"))
                    view->previewInfluenceAtNode(index);
            }
        }
        for (const PersonHistoryPoint &point : std::as_const(points)) {
            if (!pendingLines.contains(point.id) || !nodeIndices.contains(point.parentId)) continue;
            view->addEdge(pendingLines.value(point.id), nodeIndices.value(point.parentId),
                          nodeIndices.value(point.id), lineBase);
        }
        const QRectF contentBounds = scene->itemsBoundingRect();
        view->setContentBounds(contentBounds);
        view->setActionFilter(nodeTypeFilter->currentData().toString());
        scene->setSceneRect(contentBounds.adjusted(-520, -280, 620, 350));
        if (currentItem) {
            currentItem->setSelected(true);
            QTimer::singleShot(0, view, [view, currentItem, contentBounds] {
                const bool compactGraph = contentBounds.width() < view->viewport()->width() - 140
                                          && contentBounds.height() < view->viewport()->height() - 140;
                if (compactGraph) view->centerOn(contentBounds.center());
                else view->ensureVisible(currentItem, 120, 120);
                if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_FOLDED"))
                    view->zoomBy(0.55);
                if (qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_HISTORY_BRANCH_HOVER"))
                    view->previewBranchInfluence(4);
            });
        }
        if (refreshSearchResults) refreshSearchResults();
    };
    auto selectedPoint = [&]() -> qint64 {
        const QList<QGraphicsItem *> selected = scene->selectedItems();
        return selected.isEmpty() ? 0 : selected.first()->data(0).toLongLong();
    };
    auto showDetails = [&](qint64 id) {
        if (id <= 0 || !displayedPoints.contains(id)) {
            details->setText(QStringLiteral("请选择一个时间节点"));
            return;
        }
        const PersonHistoryPoint &point = displayedPoints[id];
        const QDateTime time = QDateTime::fromString(point.createdAt, Qt::ISODateWithMs);
        details->setText(QStringLiteral("节点 #%1　父节点 %2　支线 %3　影响 %4 人\n%5　%6")
            .arg(point.id)
            .arg(point.parentId > 0 ? QStringLiteral("#%1").arg(point.parentId) : QStringLiteral("—"))
            .arg(point.branchId.left(8))
            .arg(point.changeCount)
            .arg(time.isValid() ? time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : point.createdAt,
                 point.label));
    };
    connect(scene, &QGraphicsScene::selectionChanged, &dialog, [&]() {
        showDetails(selectedPoint());
    });
    view->nodeHovered = [&](qint64 id) {
        showDetails(id > 0 ? id : selectedPoint());
    };

    QVector<qint64> searchMatches;
    int searchCursor = -1;
    refreshSearchResults = [&]() {
        searchMatches.clear();
        searchCursor = -1;
        QString term = historySearch->text().trimmed();
        QString numeric = term;
        if (numeric.startsWith(QLatin1Char('#'))) numeric.removeFirst();
        bool numericOk = false;
        const qint64 numericId = numeric.toLongLong(&numericOk);
        if (!term.isEmpty()) {
            const QString actionFilter = nodeTypeFilter->currentData().toString();
            for (auto it = displayedPoints.cbegin(); it != displayedPoints.cend(); ++it) {
                const PersonHistoryPoint &point = it.value();
                if (!actionFilter.isEmpty() && point.action != actionFilter) continue;
                const bool match = (numericOk && point.id == numericId)
                    || point.label.contains(term, Qt::CaseInsensitive)
                    || point.action.contains(term, Qt::CaseInsensitive)
                    || point.createdAt.contains(term, Qt::CaseInsensitive)
                    || point.branchId.contains(term, Qt::CaseInsensitive)
                    || point.branchId.left(8).contains(term, Qt::CaseInsensitive);
                if (match) searchMatches.append(point.id);
            }
        }
        matchCountLabel->setText(term.isEmpty() ? QString() : QStringLiteral("%1 项").arg(searchMatches.size()));
        previousMatchButton->setEnabled(!searchMatches.isEmpty());
        nextMatchButton->setEnabled(!searchMatches.isEmpty());
    };
    auto focusSearchMatch = [&](int direction) {
        if (searchMatches.isEmpty()) { refreshSearchResults(); }
        if (searchMatches.isEmpty()) return;
        searchCursor = (searchCursor + direction + searchMatches.size()) % searchMatches.size();
        const qint64 id = searchMatches.at(searchCursor);
        view->focusNode(visualIndices.value(id, -1));
        showDetails(id);
        matchCountLabel->setText(QStringLiteral("%1 / %2").arg(searchCursor + 1).arg(searchMatches.size()));
    };
    connect(historySearch, &QLineEdit::textChanged, &dialog, [&](const QString &) { refreshSearchResults(); });
    connect(nodeTypeFilter, &QComboBox::currentIndexChanged, &dialog, [&](int) {
        view->setActionFilter(nodeTypeFilter->currentData().toString());
        refreshSearchResults();
        showDetails(selectedPoint());
    });
    connect(historySearch, &QLineEdit::returnPressed, &dialog, [&]() { focusSearchMatch(1); });
    connect(previousMatchButton, &QToolButton::clicked, &dialog, [&]() { focusSearchMatch(-1); });
    connect(nextMatchButton, &QToolButton::clicked, &dialog, [&]() { focusSearchMatch(1); });
    connect(fitViewAction, &QAction::triggered, view, &HistoryGraphView::fitContent);
    connect(resetViewAction, &QAction::triggered, view, &HistoryGraphView::resetView);
    connect(zoomInAction, &QAction::triggered, view, [view] { view->zoomBy(1.20); });
    connect(zoomOutAction, &QAction::triggered, view, [view] { view->zoomBy(1.0 / 1.20); });
    connect(currentViewAction, &QAction::triggered, &dialog, [&]() {
        if (currentVisibleId > 0) view->focusNode(visualIndices.value(currentVisibleId, -1));
        else details->setText(QStringLiteral("当前数据所在节点已从还原点界面隐藏，可在下一次人员修改后定位新的当前节点。"));
    });
    auto *findShortcut = new QShortcut(QKeySequence::Find, &dialog);
    connect(findShortcut, &QShortcut::activated, historySearch, [historySearch] {
        historySearch->setFocus();
        historySearch->selectAll();
    });
    std::function<void(qint64)> performRestore = [&](qint64 id) {
        if (id <= 0) return;
        if (QMessageBox::question(&dialog, QStringLiteral("创建时间支线"),
                                  QStringLiteral("确定还原到节点 #%1，并从该时间点建立一条新支线吗？\n旧时间线会完整保留。")
                                      .arg(id)) != QMessageBox::Yes) return;
        if (!m_db.restorePersonHistory(id)) {
            QMessageBox::critical(&dialog, QStringLiteral("还原失败"), m_db.lastError());
            return;
        }
        invalidatePersonCoupledTaskUndo();
        refreshAll();
        reload();
        logOperation(QStringLiteral("还原人员时间点"), QStringLiteral("节点 #%1，新支线").arg(id));
    };
    std::function<void(qint64)> performRevert = [&](qint64 id) {
        if (id <= 0) return;
        QString action;
        for (const PersonHistoryPoint &point : m_db.personHistory())
            if (point.id == id) { action = point.action; break; }
        if (action == QStringLiteral("baseline")) {
            QMessageBox::information(&dialog, QStringLiteral("不能撤回"),
                                     QStringLiteral("初始完整基线不能单独撤回，可以还原到该时间点创建新支线。"));
            return;
        }
        if (QMessageBox::question(&dialog, QStringLiteral("撤回单次操作"),
                                  QStringLiteral("确定撤回节点 #%1 吗？\n当前支线中此后的操作会重新合并，原时间线仍会保留。")
                                      .arg(id)) != QMessageBox::Yes) return;
        if (!m_db.revertPersonHistory(id)) {
            QMessageBox::critical(&dialog, QStringLiteral("撤回失败"), m_db.lastError());
            return;
        }
        invalidatePersonCoupledTaskUndo();
        refreshAll();
        reload();
        logOperation(QStringLiteral("撤回人员操作"), QStringLiteral("节点 #%1").arg(id));
    };
    view->branchLocateRequested = [&](const QString &branchId) {
        const qint64 id = branchLatest.value(branchId, 0);
        if (id <= 0) return;
        view->focusNode(visualIndices.value(id, -1));
        showDetails(id);
    };
    view->branchRestoreRequested = [&](const QString &branchId) {
        performRestore(branchLatest.value(branchId, 0));
    };
    view->nodeMenuRequested = [&](qint64 id, const QPoint &globalPos) {
        QMenu menu(&dialog);
        QAction *restore = menu.addAction(QStringLiteral("还原到此节点（新支线）"));
        QAction *revert = menu.addAction(QStringLiteral("撤回到此节点（合并后续）"));
        menu.addSeparator();
        QAction *removeOne = menu.addAction(QStringLiteral("删除此节点"));
        QAction *removeAfter = menu.addAction(QStringLiteral("删除到此节点（同支线后续）"));
        QAction *removeSubtree = menu.addAction(QStringLiteral("删除此节点及全部后续分支"));
        QAction *chosen = menu.exec(globalPos);
        if (chosen == restore) { performRestore(id); return; }
        if (chosen == revert) { performRevert(id); return; }
        if (chosen != removeOne && chosen != removeAfter && chosen != removeSubtree) return;
        const bool range = chosen == removeAfter;
        const bool subtree = chosen == removeSubtree;
        const QString prompt = subtree
            ? QStringLiteral("节点 #%1、它的全部后续节点及由它派生的所有支线都将隐藏，且不能再用于还原。当前人员数据不会变化，确定继续吗？").arg(id)
            : range
            ? QStringLiteral("节点 #%1 及同支线后续节点将不再显示、也不能被选中还原。当前人员数据不会变化，确定继续吗？").arg(id)
            : QStringLiteral("节点 #%1 将从还原点界面隐藏且不能再被选中还原。当前人员数据不会变化，确定继续吗？").arg(id);
        if (QMessageBox::warning(&dialog, QStringLiteral("删除时间节点"), prompt,
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        const bool ok = subtree ? m_db.deletePersonHistorySubtree(id)
                                : range ? m_db.deletePersonHistoryTo(id)
                                        : m_db.deletePersonHistoryNode(id);
        if (!ok) { QMessageBox::critical(&dialog, QStringLiteral("删除失败"), m_db.lastError()); return; }
        invalidatePersonCoupledTaskUndo();
        refreshAll(); reload();
        logOperation(subtree ? QStringLiteral("删除还原点子树")
                             : range ? QStringLiteral("删除后续还原点")
                                     : QStringLiteral("删除还原点"),
                     QStringLiteral("节点 #%1").arg(id));
    };
    view->branchMenuRequested = [&](const QString &branchId, const QPoint &) {
        if (QMessageBox::warning(&dialog, QStringLiteral("删除整条支线"),
            QStringLiteral("支线 %1 的节点将不再显示，也不能被选中还原。\n当前人员数据、初始基线和子支线均不会受到影响。")
                .arg(branchId.left(8)), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (!m_db.deletePersonHistoryBranch(branchId)) {
            QMessageBox::critical(&dialog, QStringLiteral("删除失败"), m_db.lastError()); return;
        }
        invalidatePersonCoupledTaskUndo();
        refreshAll(); reload();
        logOperation(QStringLiteral("删除人员时间支线"), branchId);
    };
    reload();
    connect(restoreButton, &QPushButton::clicked, &dialog, [&]() { performRestore(selectedPoint()); });
    connect(revertButton, &QPushButton::clicked, &dialog, [&]() { performRevert(selectedPoint());
    });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
}
