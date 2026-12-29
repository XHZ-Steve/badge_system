#include "badgepreviewwidgets.h"
#include "uikit.h"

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
#include <QVariantAnimation>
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
    const int posDur = UiKit::scaledDuration(280, 130);
    const int opDur = UiKit::scaledDuration(240, 110);
    if (!animated || posDur <= 0) {
        move(targetPos);
        m_opacity->setOpacity(targetOpacity);
        return;
    }
    m_positionAnimation->setDuration(posDur);
    m_opacityAnimation->setDuration(opDur);
    m_positionAnimation->setStartValue(startPos);
    m_positionAnimation->setEndValue(targetPos);
    m_opacityAnimation->setStartValue(startOpacity);
    m_opacityAnimation->setEndValue(targetOpacity);
    m_positionAnimation->start();
    m_opacityAnimation->start();
}

AnimatedBadgePreviewLabel::AnimatedBadgePreviewLabel(QWidget *parent) : QLabel(parent)
{
    m_enterAnim = new QVariantAnimation(this);
    m_enterAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_enterAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_enterProgress = v.toReal();
        update();
    });
    connect(m_enterAnim, &QVariantAnimation::finished, this, [this] {
        m_enterProgress = 1.0;
        update();
    });
}

void AnimatedBadgePreviewLabel::playEnterAnimation()
{
    m_enterAnim->stop();
    const int dur = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")
        ? 0
        : UiKit::scaledDuration(240, 130);
    if (dur <= 0) {
        m_enterProgress = 1.0;
        update();
        return;
    }
    m_enterProgress = 0.0;
    m_enterAnim->setDuration(dur);
    m_enterAnim->setStartValue(0.0);
    m_enterAnim->setEndValue(1.0);
    m_enterAnim->start();
    update();
}

void AnimatedBadgePreviewLabel::resetEnterAnimation()
{
    m_enterAnim->stop();
    m_enterProgress = 1.0;
    update();
}

void AnimatedBadgePreviewLabel::paintEvent(QPaintEvent *event)
{
    const qreal p = qBound(0.0, m_enterProgress, 1.0);
    if (p >= 0.999) {
        QLabel::paintEvent(event);
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const qreal liftPx = (UiKit::animationLevel() == UiKit::AnimationLevel::Full) ? 26.0 : 14.0;
    const qreal dy = (1.0 - p) * liftPx;
    painter.setOpacity(p);
    painter.translate(0.0, dy);

    const QPixmap pm = pixmap();
    if (!pm.isNull()) {
        const QSizeF sz = pm.deviceIndependentSize();
        qreal x = 0.0, y = 0.0;
        if (alignment() & Qt::AlignHCenter) x = (width() - sz.width()) / 2.0;
        else if (alignment() & Qt::AlignRight) x = width() - sz.width();
        if (alignment() & Qt::AlignVCenter) y = (height() - sz.height()) / 2.0;
        else if (alignment() & Qt::AlignBottom) y = height() - sz.height();
        painter.drawPixmap(QRectF(x, y, sz.width(), sz.height()), pm, QRectF(pm.rect()));
    } else if (!text().isEmpty()) {
        painter.setFont(font());
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(rect(), int(alignment()) | Qt::TextWordWrap, text());
    }
}

BadgeTransformPreview::BadgeTransformPreview(QWidget *parent) : QLabel(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    m_enterAnim = new QVariantAnimation(this);
    m_enterAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_enterAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_enterProgress = v.toReal();
        update();
    });
    connect(m_enterAnim, &QVariantAnimation::finished, this, [this] {
        m_enterProgress = 1.0;
        update();
    });
}

void BadgeTransformPreview::playEnterAnimation()
{
    m_enterAnim->stop();
    const int dur = qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")
        ? 0
        : UiKit::scaledDuration(240, 130);
    if (dur <= 0) {
        m_enterProgress = 1.0;
        update();
        return;
    }
    m_enterProgress = 0.0;
    m_enterAnim->setDuration(dur);
    m_enterAnim->setStartValue(0.0);
    m_enterAnim->setEndValue(1.0);
    m_enterAnim->start();
    update();
}

void BadgeTransformPreview::resetEnterAnimation()
{
    m_enterAnim->stop();
    m_enterProgress = 1.0;
    update();
}

void BadgeTransformPreview::setCanvasTransform(const QRect &rect, const QSize &canvas)
{ setCanvasElements({{BadgeElement::Background, rect}}, canvas); }

void BadgeTransformPreview::setCanvasElements(const QList<BadgeElementBounds> &elements, const QSize &canvas)
{
    m_canvas = canvas;
    m_elements = elements;
    if (m_activeHandle == None) {
        m_rect = {};
        for (const auto &element : elements)
            if (element.element == m_element) { m_rect = element.rect; break; }
        if (m_rect.isEmpty()) m_transformSelected = false;
    }
    update();
}

void BadgeTransformPreview::setTransformCallback(std::function<void(const QRect &)> callback)
{ m_callback = std::move(callback); }

void BadgeTransformPreview::setElementCallback(std::function<void(BadgeElement, const QRect &, const QRect &, bool)> callback)
{ m_elementCallback = std::move(callback); }

void BadgeTransformPreview::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    // 胸卡制作预览底色跟随当前主题背景色（亮色纯白，暗色 #1e1e1e），任何缩放比例下都不出现灰底框。
    painter.fillRect(rect(), palette().color(QPalette::Window));

    const qreal p = qBound(0.0, m_enterProgress, 1.0);
    const qreal liftPx = (UiKit::animationLevel() == UiKit::AnimationLevel::Full) ? 26.0 : 14.0;
    const qreal dy = (1.0 - p) * liftPx;

    painter.save();
    painter.setOpacity(p);
    painter.translate(0.0, dy);

    const QPixmap pm = pixmap();
    if (!pm.isNull()) {
        painter.drawPixmap(imageRect(), pm, QRectF(pm.rect()));
    } else if (!text().isEmpty()) {
        painter.setFont(font());
        painter.setPen(UiKit::isDarkPalette(this)
                           ? QColor(QStringLiteral("#8a8a8a"))
                           : QColor(QStringLiteral("#6e6e6e")));
        painter.drawText(rect(), int(alignment()) | Qt::TextWordWrap, text());
    }

    if (m_transformSelected && !pm.isNull() && m_canvas.isValid()) {
        const QRectF box = displayRect(m_rect);
        const auto area = imageRect();
        painter.setPen(QPen(QColor(70, 220, 220), 1));
        if (m_snap.x() >= 0) {
            const auto x = area.x() + area.width() * m_snap.x() / m_canvas.width();
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
        if (m_snap.y() >= 0) {
            const auto y = area.y() + area.height() * m_snap.y() / m_canvas.height();
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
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
    painter.restore();
}

void BadgeTransformPreview::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QLabel::mousePressEvent(event); return;
    }
    setFocus(Qt::MouseFocusReason);
    if (pixmap().isNull()) {
        event->accept();
        return;
    }
    auto handle = m_transformSelected ? hitTest(event->position()) : None;
    if (handle == None || handle == Move) {
        for (auto it = m_elements.crbegin(); it != m_elements.crend(); ++it) {
            if (!displayRect(it->rect).adjusted(-3, -3, 3, 3).contains(event->position())) continue;
            m_element = it->element;
            m_rect = it->rect;
            handle = Move;
            break;
        }
    }
    if (handle == None) {
        m_transformSelected = false;
        m_activeHandle = None;
        unsetCursor();
        update();
        event->accept();
        return;
    }
    m_transformSelected = true;
    m_activeHandle = handle;
    update();
    m_dragStart = event->position(); m_dragOrigin = m_rect; event->accept();
    if (m_elementCallback) m_elementCallback(m_element, m_dragOrigin, m_dragOrigin, false);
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
    m_snap = QPoint(-1, -1);
    const bool left = m_activeHandle == Left || m_activeHandle == TopLeft || m_activeHandle == BottomLeft;
    const bool right = m_activeHandle == Right || m_activeHandle == TopRight || m_activeHandle == BottomRight;
    const bool top = m_activeHandle == Top || m_activeHandle == TopLeft || m_activeHandle == TopRight;
    const bool bottom = m_activeHandle == Bottom || m_activeHandle == BottomLeft || m_activeHandle == BottomRight;
    const bool move = m_activeHandle == Move;
    if (move) next.translate(delta);
    if (left) next.setLeft(next.left() + delta.x());
    if (right) next.setRight(next.right() + delta.x());
    if (top) next.setTop(next.top() + delta.y());
    if (bottom) next.setBottom(next.bottom() + delta.y());
    if (event->modifiers() & Qt::ShiftModifier) {
        QList<int> xs{0, m_canvas.width() / 2, m_canvas.width()};
        QList<int> ys{0, m_canvas.height() / 2, m_canvas.height()};
        for (const auto &element : m_elements) {
            if (element.element == m_element) continue;
            xs << element.rect.left() << element.rect.center().x() << element.rect.right() + 1;
            ys << element.rect.top() << element.rect.center().y() << element.rect.bottom() + 1;
        }
        auto snap = [](const QList<int> &targets, const QList<int> &edges, int tolerance, int &guide) {
            int correction = 0;
            int closest = tolerance + 1;
            for (int target : targets)
                for (int edge : edges)
                    if (qAbs(target - edge) < closest) {
                        closest = qAbs(target - edge);
                        correction = target - edge;
                        guide = target;
                    }
            return correction;
        };
        int x = -1, y = -1;
        const QList<int> horizontal = move ? QList<int>{next.left(), next.center().x(), next.right() + 1}
            : left ? QList<int>{next.left()} : right ? QList<int>{next.right() + 1} : QList<int>{};
        const QList<int> vertical = move ? QList<int>{next.top(), next.center().y(), next.bottom() + 1}
            : top ? QList<int>{next.top()} : bottom ? QList<int>{next.bottom() + 1} : QList<int>{};
        const int dx = snap(xs, horizontal, qRound(8 * sx), x);
        const int dy = snap(ys, vertical, qRound(8 * sy), y);
        if (move) next.translate(dx, dy);
        if (left) next.setLeft(next.left() + dx);
        if (right) next.setRight(next.right() + dx);
        if (top) next.setTop(next.top() + dy);
        if (bottom) next.setBottom(next.bottom() + dy);
        m_snap = QPoint(x, y);
    }
    const QRect unclamped = next;
    if (move) {
        next.moveLeft(qBound(0, next.left(), qMax(0, m_canvas.width() - next.width())));
        next.moveTop(qBound(0, next.top(), qMax(0, m_canvas.height() - next.height())));
    } else {
        const int minWidth = qMin(16, m_dragOrigin.width());
        const int minHeight = qMin(16, m_dragOrigin.height());
        if (left) next.setLeft(qBound(0, next.left(), qMax(0, next.right() - minWidth + 1)));
        if (right) next.setRight(qMin(m_canvas.width() - 1, qMax(next.left() + minWidth - 1, next.right())));
        if (top) next.setTop(qBound(0, next.top(), qMax(0, next.bottom() - minHeight + 1)));
        if (bottom) next.setBottom(qMin(m_canvas.height() - 1, qMax(next.top() + minHeight - 1, next.bottom())));
    }
    if (next.x() != unclamped.x() || next.width() != unclamped.width()) m_snap.setX(-1);
    if (next.y() != unclamped.y() || next.height() != unclamped.height()) m_snap.setY(-1);
    update();
    if (next == m_rect || next.isEmpty()) return;
    m_rect = next;
    for (auto &element : m_elements)
        if (element.element == m_element) { element.rect = next; break; }
    if (m_callback) m_callback(m_rect);
    if (m_elementCallback) m_elementCallback(m_element, m_dragOrigin, m_rect, false);
}

void BadgeTransformPreview::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_activeHandle != None) {
        m_activeHandle = None;
        m_snap = QPoint(-1, -1);
        if (m_elementCallback) m_elementCallback(m_element, m_dragOrigin, m_rect, true);
        update();
        applyCursor(hitTest(event->position())); event->accept(); return;
    }
    QLabel::mouseReleaseEvent(event);
}

void BadgeTransformPreview::leaveEvent(QEvent *event)
{ if (m_activeHandle == None) unsetCursor(); QLabel::leaveEvent(event); }

void BadgeTransformPreview::focusOutEvent(QFocusEvent *event)
{
    m_transformSelected = false;
    const bool dragging = m_activeHandle != None;
    m_activeHandle = None;
    if (dragging && m_elementCallback) m_elementCallback(m_element, m_dragOrigin, m_rect, true);
    m_snap = QPoint(-1, -1);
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
    const qreal handleRadius = 6.0;
    const qreal edgeRadius = 4.0;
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
