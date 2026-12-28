#include "registrationqr.h"

#include <QPainter>

namespace {
constexpr int quietZone = 4;
}

RegistrationQr encodeRegistrationQr(const QUrl &url)
{
    return RegistrationQr::encodeText(url.toEncoded().constData(), RegistrationQr::Ecc::MEDIUM);
}

void drawRegistrationQr(QPainter &painter, const QRectF &square, const RegistrationQr &code)
{
    const int modules = code.getSize() + 2 * quietZone;
    const qreal unit = square.width() / modules;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.fillRect(square, Qt::white);
    for (int y = 0; y < code.getSize(); ++y) {
        for (int x = 0; x < code.getSize(); ++x) {
            if (code.getModule(x, y))
                painter.fillRect(QRectF(square.x() + (x + quietZone) * unit,
                                        square.y() + (y + quietZone) * unit, unit, unit), Qt::black);
        }
    }
    painter.restore();
}

QImage registrationQrImage(const RegistrationQr &code, int maxPixels)
{
    const int modules = code.getSize() + 2 * quietZone;
    const int side = modules * qMax(1, maxPixels / modules);
    QImage image(side, side, QImage::Format_RGB32);
    QPainter painter(&image);
    drawRegistrationQr(painter, QRectF(0, 0, side, side), code);
    return image;
}
