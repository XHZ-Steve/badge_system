#include "badgepreviewwidgets.h"

#include <QApplication>
#include <QMouseEvent>
#include <QSlider>
#include <iostream>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QWidget viewport;
    viewport.resize(600, 800);
    BadgeZoomOverlay overlay(&viewport);
    int zoom = 0;
    overlay.setZoomChangedCallback([&zoom](int value) { zoom = value; });
    auto *slider = overlay.findChild<QSlider *>();
    if (!slider) return 1;
    slider->setValue(-100);
    if (zoom != 25) return 1;
    slider->setValue(100);
    if (zoom != 250) return 1;
    slider->setValue(0);
    if (zoom != 100) return 1;

    BadgeTransformPreview preview;
    preview.resize(400, 400);
    QPixmap image(400, 400);
    image.fill(Qt::white);
    preview.setPixmap(image);
    preview.setCanvasTransform(QRect(100, 100, 200, 200), QSize(400, 400));
    QRect result;
    preview.setTransformCallback([&result](const QRect &rect) { result = rect; });
    auto mouse = [&preview](QEvent::Type type, QPointF position,
                            Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, position, position, button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&preview, &event);
    };
    // First click selects the transform; the next press starts dragging it.
    mouse(QEvent::MouseButtonPress, {200, 200}, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, {200, 200}, Qt::LeftButton, Qt::NoButton);
    mouse(QEvent::MouseButtonPress, {200, 200}, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, {220, 230}, Qt::NoButton, Qt::LeftButton);
    if (result != QRect(120, 130, 200, 200)) {
        std::cerr << "FAILED: background drag coordinates\n";
        return 1;
    }
    mouse(QEvent::MouseMove, {600, 600}, Qt::NoButton, Qt::LeftButton);
    if (result != QRect(200, 200, 200, 200)) {
        std::cerr << "FAILED: background drag canvas bounds\n";
        return 1;
    }
    mouse(QEvent::MouseButtonRelease, {600, 600}, Qt::LeftButton, Qt::NoButton);
    return 0;
}
