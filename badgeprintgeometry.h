#pragma once

#include <QPageLayout>
#include <QPrinter>

namespace BadgePrintGeometry {
inline QSizeF defaultSize() { return {70.1, 105.1}; }

inline void configure(QPrinter &printer, const QString &name)
{
    printer.setPrinterName(name);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setPageOrientation(QPageLayout::Portrait);
    printer.setResolution(300);
    printer.setFullPage(true);
}

inline QRectF printableArea(const QPrinter &printer)
{
    QPageLayout layout = printer.pageLayout();
    layout.setMode(QPageLayout::StandardMode);
    layout.setMargins(layout.minimumMargins());
    return layout.paintRect(QPageLayout::Millimeter);
}

inline QRectF deviceRect(const QPointF &offset, const QSizeF &size, int dpi)
{
    const qreal scale = dpi / 25.4;
    return {offset * scale, size * scale};
}
}
