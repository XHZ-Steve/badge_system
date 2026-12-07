#pragma once

#include <QSizeF>
#include <QtMath>

namespace BadgeCardSize {
inline QSizeF defaultSize() { return {70.1, 105.1}; }
inline constexpr double minSide = 10.0;
inline constexpr double maxWidth = 210.0;
inline constexpr double maxHeight = 297.0;

inline bool isValid(const QSizeF &size)
{
    return size.width() >= minSide && size.width() <= maxWidth
        && size.height() >= minSide && size.height() <= maxHeight;
}

inline QSize rasterSize(const QSizeF &size, int dpi = 300)
{
    return {qRound(size.width() * dpi / 25.4), qRound(size.height() * dpi / 25.4)};
}
}
