#include "badgepreviewwidgets.h"

#include <QFocusEvent>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <utility>

class CenteredZoomSlider : public QSlider
{
public:
    explicit CenteredZoomSlider(QWidget *parent = nullptr) : QSlider(Qt::Horizontal, parent)
    {
        setRange(-100, 100);
        setValue(0);
        setSingleStep(5);
        setPageStep(20);
        setCursor(Qt::PointingHandCursor);
        m_valueAnimation = new QPropertyAnimation(this, "value", this);
        m_valueAnimation->setDuration(220);
        m_valueAnimation->setEasingCurve(QEasingCurve::OutCubic);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        constexpr int radius = 6;
        const int usable = qMax(1, width() - radius * 2);
        const int centerX = radius + QStyle::sliderPositionFromValue(minimum(), maximum(), 0, usable);
        const int handleX = radius + QStyle::sliderPositionFromValue(minimum(), maximum(), value(), usable);
        const qreal centerY = height() / 2.0;

        painter.setPen(Qt::NoPen);
        QColor idleTrack;
        if (palette().color(QPalette::Window).lightnessF() > 0.6) {
            // 亮色模式不使用 Fusion 默认的深色 Mid，改为更轻的半透明白轨道。
            idleTrack = QColor(255, 255, 255, 82);
        } else {
            idleTrack = palette().color(QPalette::Mid);
        }
        painter.setBrush(idleTrack);
        painter.drawRoundedRect(QRectF(radius, centerY - 2, usable, 4), 2, 2);
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.drawRoundedRect(QRectF(qMin(centerX, handleX), centerY - 2,
                                       qMax(2, qAbs(handleX - centerX)), 4), 2, 2);
        // 滑块与进度均直接取应用 Highlight 色，亮/暗主题切换时自动同步。
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.setPen(QPen(palette().color(QPalette::HighlightedText), 1));
        painter.drawEllipse(QPointF(handleX, centerY), radius, radius);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_valueAnimation->stop();
            if (qAbs(event->position().x() - handleCenterX()) <= 10) {
                // 按住圆形滑块时进入实时拖动，不在按下瞬间产生跳变。
                setSliderDown(true);
            } else {
                // 点击轨道时，滑块和预览通过 valueChanged 一起缓动到目标比例。
                m_valueAnimation->setStartValue(value());
                m_valueAnimation->setEndValue(valueFromPosition(event->position().x()));
                m_valueAnimation->start();
            }
            event->accept();
            return;
        }
        QSlider::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (isSliderDown()) { setFromPosition(event->position().x()); event->accept(); return; }
        QSlider::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            if (isSliderDown()) {
                setFromPosition(event->position().x());
                setSliderDown(false);
            }
            // 轨道点击的松开事件不交还给 QSlider，避免覆盖仍在运行的缓动值。
            event->accept();
            return;
        }
        QSlider::mouseReleaseEvent(event);
    }

private:
    int handleCenterX() const
    {
        constexpr int radius = 6;
        const int usable = qMax(1, width() - radius * 2);
        return radius + QStyle::sliderPositionFromValue(minimum(), maximum(), value(), usable);
    }

    int valueFromPosition(qreal x) const
    {
        constexpr int radius = 6;
        const int usable = qMax(1, width() - radius * 2);
        return QStyle::sliderValueFromPosition(minimum(), maximum(),
                                                qBound(0, qRound(x) - radius, usable), usable);
    }

    void setFromPosition(qreal x)
    {
        setValue(valueFromPosition(x));
    }

    QPropertyAnimation *m_valueAnimation = nullptr;
};

BadgeZoomOverlay::BadgeZoomOverlay(QWidget *viewport) : QFrame(viewport)
{
    setObjectName(QStringLiteral("badgeZoomOverlay"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedSize(310, 38);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 4, 10, 4);
    layout->setSpacing(7);
    layout->addWidget(new QLabel(QStringLiteral("−")));
    m_slider = new CenteredZoomSlider;
    m_slider->setToolTip(QStringLiteral("拖动调整预览缩放比例"));
    layout->addWidget(m_slider, 1);
    layout->addWidget(new QLabel(QStringLiteral("+")));
    m_value = new QLabel(QStringLiteral("100%"));
    m_value->setMinimumWidth(42);
    m_value->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_value);
    connect(m_slider, &QSlider::valueChanged, this, [this](int value) {
        const int zoom = value < 0 ? 100 + value * 3 / 4 : 100 + value * 3 / 2;
        m_value->setText(QStringLiteral("%1%").arg(zoom));
        if (m_changed) m_changed(zoom);
    });
    m_opacity = new QGraphicsOpacityEffect(this);
    setGraphicsEffect(m_opacity);
    m_opacityAnimation = new QPropertyAnimation(m_opacity, "opacity", this);
    m_opacityAnimation->setDuration(240);
    m_opacityAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    m_positionAnimation = new QPropertyAnimation(this, "pos", this);
    m_positionAnimation->setDuration(280);
    m_positionAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    m_opacity->setOpacity(0.14);
    if (viewport) viewport->installEventFilter(this);
    QTimer::singleShot(0, this, [this] {
        updatePositions(false, false);
        setExpanded(parentWidget() && parentWidget()->underMouse(), false);
    });
}

void BadgeZoomOverlay::setZoomChangedCallback(std::function<void(int)> callback)
{ m_changed = std::move(callback); }

void BadgeZoomOverlay::bringToFront()
{ updatePositions(); raise(); }

bool BadgeZoomOverlay::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget()) {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
            updatePositions(true);
        } else if (event->type() == QEvent::Enter) {
            setExpanded(true, true);
        } else if (event->type() == QEvent::Leave) {
            setExpanded(false, true);
        }
    }
    return QFrame::eventFilter(watched, event);
}

void BadgeZoomOverlay::updatePositions(bool force, bool moveToState)
{
    if (!parentWidget()) return;
    const int x = qMax(8, (parentWidget()->width() - width()) / 2);
    m_expandedPos = QPoint(x, qMax(8, parentWidget()->height() - height() - 12));
    // 收起后保留 5px 的轻微提示边缘，重新进入预览区即完整浮出。
    m_collapsedPos = QPoint(x, qMax(8, parentWidget()->height() - 5));
    if (moveToState && (force || m_positionAnimation->state() != QAbstractAnimation::Running))
        move(m_expanded ? m_expandedPos : m_collapsedPos);
    raise();
}


void BadgeZoomOverlay::setExpanded(bool expanded, bool animated)
{
    // 这里只重新计算关键帧，绝不能提前 move 到终点，否则动画会退化成瞬移。
    updatePositions(false, false);
    const QPoint startPos = pos();
    const qreal startOpacity = m_opacity->opacity();
    m_expanded = expanded;
    m_positionAnimation->stop();
    m_opacityAnimation->stop();
    const QPoint targetPos = expanded ? m_expandedPos : m_collapsedPos;
    const qreal targetOpacity = expanded ? 1.0 : 0.14;
    if (!animated) {
        move(targetPos);
        m_opacity->setOpacity(targetOpacity);
        return;
    }
    m_positionAnimation->setStartValue(startPos);
    m_positionAnimation->setEndValue(targetPos);
    m_opacityAnimation->setStartValue(startOpacity);
    m_opacityAnimation->setEndValue(targetOpacity);
    m_positionAnimation->start();
    m_opacityAnimation->start();
}

BadgeTransformPreview::BadgeTransformPreview(QWidget *parent) : QLabel(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
}

void BadgeTransformPreview::setCanvasTransform(const QRect &rect, const QSize &canvas)
{ m_canvas = canvas; m_rect = rect; update(); }

void BadgeTransformPreview::setTransformCallback(std::function<void(const QRect &)> callback)
{ m_callback = std::move(callback); }

void BadgeTransformPreview::paintEvent(QPaintEvent *event)
{
    QLabel::paintEvent(event);
    if (!m_transformSelected || pixmap().isNull() || !m_canvas.isValid()) return;
    const QRectF box = displayRect(m_rect);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(10, 15, 25, 180), 3));
    painter.drawRect(box);
    painter.setPen(QPen(QColor(90, 174, 255), 1, Qt::DashLine));
    painter.drawRect(box);
    painter.setPen(QPen(QColor(25, 32, 45), 1));
    painter.setBrush(QColor(235, 246, 255));
    for (const QPointF &point : handlePoints(box))
        painter.drawRect(QRectF(point.x() - 4, point.y() - 4, 8, 8));
}

void BadgeTransformPreview::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || pixmap().isNull()) {
        QLabel::mousePressEvent(event); return;
    }
    const QRectF box = displayRect(m_rect);
    if (!box.contains(event->position())) {
        m_transformSelected = false;
        m_activeHandle = None;
        unsetCursor();
        clearFocus();
        update();
        event->accept();
        return;
    }
    if (!m_transformSelected) {
        m_transformSelected = true;
        setFocus(Qt::MouseFocusReason);
        update();
        event->accept();
        return;
    }
    m_activeHandle = hitTest(event->position());
    if (m_activeHandle == None) return;
    m_dragStart = event->position(); m_dragOrigin = m_rect; event->accept();
}

void BadgeTransformPreview::mouseMoveEvent(QMouseEvent *event)
{
    if (m_activeHandle == None) {
        if (!m_transformSelected) {
            setCursor(displayRect(m_rect).contains(event->position()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        } else {
            applyCursor(hitTest(event->position()));
        }
        return;
    }
    const QRectF image = imageRect();
    const qreal sx = qreal(m_canvas.width()) / qMax(1.0, image.width());
    const qreal sy = qreal(m_canvas.height()) / qMax(1.0, image.height());
    const QPoint delta(qRound((event->position().x() - m_dragStart.x()) * sx),
                       qRound((event->position().y() - m_dragStart.y()) * sy));
    QRect next = m_dragOrigin;
    if (m_activeHandle == Move) {
        next.moveTo(m_dragOrigin.topLeft() + delta);
        next.moveLeft(qBound(0, next.left(), m_canvas.width() - next.width()));
        next.moveTop(qBound(0, next.top(), m_canvas.height() - next.height()));
    } else {
        if (m_activeHandle == Left || m_activeHandle == TopLeft || m_activeHandle == BottomLeft)
            next.setLeft(qBound(0, m_dragOrigin.left() + delta.x(), m_dragOrigin.right() - 39));
        if (m_activeHandle == Right || m_activeHandle == TopRight || m_activeHandle == BottomRight)
            next.setRight(qBound(m_dragOrigin.left() + 39, m_dragOrigin.right() + delta.x(), m_canvas.width() - 1));
        if (m_activeHandle == Top || m_activeHandle == TopLeft || m_activeHandle == TopRight)
            next.setTop(qBound(0, m_dragOrigin.top() + delta.y(), m_dragOrigin.bottom() - 39));
        if (m_activeHandle == Bottom || m_activeHandle == BottomLeft || m_activeHandle == BottomRight)
            next.setBottom(qBound(m_dragOrigin.top() + 39, m_dragOrigin.bottom() + delta.y(), m_canvas.height() - 1));
    }
    if (next == m_rect) return;
    m_rect = next; update(); if (m_callback) m_callback(m_rect);
}

void BadgeTransformPreview::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_activeHandle != None) {
        m_activeHandle = None; applyCursor(hitTest(event->position())); event->accept(); return;
    }
    QLabel::mouseReleaseEvent(event);
}

void BadgeTransformPreview::leaveEvent(QEvent *event)
{ if (m_activeHandle == None) unsetCursor(); QLabel::leaveEvent(event); }

void BadgeTransformPreview::focusOutEvent(QFocusEvent *event)
{
    m_transformSelected = false;
    m_activeHandle = None;
    unsetCursor();
    update();
    QLabel::focusOutEvent(event);
}

QRectF BadgeTransformPreview::imageRect() const
{
    if (pixmap().isNull()) return {};
    const QSizeF size = pixmap().deviceIndependentSize();
    qreal x = 0, y = 0;
    if (alignment() & Qt::AlignHCenter) x = (width() - size.width()) / 2.0;
    else if (alignment() & Qt::AlignRight) x = width() - size.width();
    if (alignment() & Qt::AlignVCenter) y = (height() - size.height()) / 2.0;
    else if (alignment() & Qt::AlignBottom) y = height() - size.height();
    return QRectF(x, y, size.width(), size.height());
}

QRectF BadgeTransformPreview::displayRect(const QRect &rect) const
{
    const QRectF image = imageRect();
    const qreal sx = image.width() / qMax(1, m_canvas.width());
    const qreal sy = image.height() / qMax(1, m_canvas.height());
    const QPointF topLeft(qBound(image.left() + 3, image.left() + rect.left() * sx, image.right() - 3),
                          qBound(image.top() + 3, image.top() + rect.top() * sy, image.bottom() - 3));
    const QPointF bottomRight(qBound(image.left() + 3, image.left() + (rect.right() + 1) * sx, image.right() - 3),
                              qBound(image.top() + 3, image.top() + (rect.bottom() + 1) * sy, image.bottom() - 3));
    return QRectF(topLeft, bottomRight);
}

QList<QPointF> BadgeTransformPreview::handlePoints(const QRectF &box) const
{
    return {box.topLeft(), QPointF(box.center().x(), box.top()), box.topRight(),
            QPointF(box.left(), box.center().y()), QPointF(box.right(), box.center().y()),
            box.bottomLeft(), QPointF(box.center().x(), box.bottom()), box.bottomRight()};
}

BadgeTransformPreview::Handle BadgeTransformPreview::hitTest(const QPointF &point) const
{
    if (!m_canvas.isValid() || pixmap().isNull()) return None;
    const QRectF box = displayRect(m_rect);
    const qreal handleRadius = 28.0; // 只扩大命中热区，控制点视觉尺寸保持不变
    const qreal edgeRadius = 22.0;
    const QList<QPointF> points = handlePoints(box);
    const Handle handles[] = {TopLeft, Top, TopRight, Left, Right, BottomLeft, Bottom, BottomRight};
    for (int i = 0; i < points.size(); ++i)
        if (QLineF(point, points[i]).length() <= handleRadius) return handles[i];
    if (QRectF(box.left() - edgeRadius, box.top(), edgeRadius * 2, box.height()).contains(point)) return Left;
    if (QRectF(box.right() - edgeRadius, box.top(), edgeRadius * 2, box.height()).contains(point)) return Right;
    if (QRectF(box.left(), box.top() - edgeRadius, box.width(), edgeRadius * 2).contains(point)) return Top;
    if (QRectF(box.left(), box.bottom() - edgeRadius, box.width(), edgeRadius * 2).contains(point)) return Bottom;
    return box.contains(point) ? Move : None;
}

void BadgeTransformPreview::applyCursor(Handle handle)
{
    switch (handle) {
    case Move: setCursor(Qt::SizeAllCursor); break;
    case Left: case Right: setCursor(Qt::SizeHorCursor); break;
    case Top: case Bottom: setCursor(Qt::SizeVerCursor); break;
    case TopLeft: case BottomRight: setCursor(Qt::SizeFDiagCursor); break;
    case TopRight: case BottomLeft: setCursor(Qt::SizeBDiagCursor); break;
    default: unsetCursor(); break;
    }
}
