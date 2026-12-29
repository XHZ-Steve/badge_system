#pragma once

#include <QFrame>
#include <QLabel>
#include <functional>
#include "badgemaker.h"

class CenteredZoomSlider;
class QGraphicsOpacityEffect;
class QPropertyAnimation;
class QVariantAnimation;

class BadgeZoomOverlay : public QFrame
{
public:
    explicit BadgeZoomOverlay(QWidget *viewport);
    void setZoomChangedCallback(std::function<void(int)> callback);
    void bringToFront();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void updatePositions(bool force = false, bool moveToState = true);
    void setExpanded(bool expanded, bool animated);
    CenteredZoomSlider *m_slider = nullptr;
    QLabel *m_value = nullptr;
    QGraphicsOpacityEffect *m_opacity = nullptr;
    QPropertyAnimation *m_opacityAnimation = nullptr;
    QPropertyAnimation *m_positionAnimation = nullptr;
    QPoint m_expandedPos;
    QPoint m_collapsedPos;
    bool m_expanded = false;
    std::function<void(int)> m_changed;
};

class AnimatedBadgePreviewLabel : public QLabel
{
public:
    explicit AnimatedBadgePreviewLabel(QWidget *parent = nullptr);
    void playEnterAnimation();
    void resetEnterAnimation();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    qreal m_enterProgress = 1.0;
    QVariantAnimation *m_enterAnim = nullptr;
};

class BadgeTransformPreview : public QLabel
{
public:
    explicit BadgeTransformPreview(QWidget *parent = nullptr);
    void setCanvasTransform(const QRect &rect, const QSize &canvas);
    void setCanvasElements(const QList<BadgeElementBounds> &elements, const QSize &canvas);
    void setTransformCallback(std::function<void(const QRect &)> callback);
    void setElementCallback(std::function<void(BadgeElement, const QRect &, const QRect &, bool)> callback);
    bool isDragging() const { return m_activeHandle != None; }
    void playEnterAnimation();
    void resetEnterAnimation();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    enum Handle { None, Move, Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };
    QRectF imageRect() const;
    QRectF displayRect(const QRect &rect) const;
    QList<QPointF> handlePoints(const QRectF &box) const;
    Handle hitTest(const QPointF &point) const;
    void applyCursor(Handle handle);
    QSize m_canvas;
    QRect m_rect;
    QList<BadgeElementBounds> m_elements;
    BadgeElement m_element = BadgeElement::Background;
    QPoint m_snap{-1, -1};
    Handle m_activeHandle = None;
    bool m_transformSelected = false;
    QPointF m_dragStart;
    QRect m_dragOrigin;
    std::function<void(const QRect &)> m_callback;
    std::function<void(BadgeElement, const QRect &, const QRect &, bool)> m_elementCallback;
    qreal m_enterProgress = 1.0;
    QVariantAnimation *m_enterAnim = nullptr;
};
