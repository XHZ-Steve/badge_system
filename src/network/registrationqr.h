#pragma once

#include "third_party/qrcodegen/qrcodegen.hpp"

#include <QImage>
#include <QUrl>

class QPainter;

using RegistrationQr = qrcodegen::QrCode;

RegistrationQr encodeRegistrationQr(const QUrl &url);
void drawRegistrationQr(QPainter &painter, const QRectF &square, const RegistrationQr &code);
QImage registrationQrImage(const RegistrationQr &code, int maxPixels);
