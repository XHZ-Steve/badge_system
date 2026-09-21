#include "tableheaderbehavior.h"

#include <QApplication>
#include <QHeaderView>
#include <QMouseEvent>
#include <QTableWidget>

#include <iostream>

static void sendHeaderMouse(QWidget *viewport, QEvent::Type type, const QPoint &position)
{
    QMouseEvent event(type, QPointF(position), QPointF(viewport->mapToGlobal(position)),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &event);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTableWidget table(3, 2);
    table.setHorizontalHeaderLabels({QStringLiteral("勾选"), QStringLiteral("姓名")});
    for (int row = 0; row < table.rowCount(); ++row) {
        auto *check = new QTableWidgetItem;
        check->setFlags(check->flags() | Qt::ItemIsUserCheckable);
        check->setCheckState(Qt::Unchecked);
        table.setItem(row, 0, check);
        table.setItem(row, 1, new QTableWidgetItem(QString::number(row)));
    }
    table.setSortingEnabled(true);
    table.horizontalHeader()->setSortIndicator(1, Qt::AscendingOrder);
    enableCheckableHeaderToggle(&table);
    table.resize(360, 220);
    table.show();
    QApplication::processEvents();

    QWidget *viewport = table.horizontalHeader()->viewport();
    const QPoint checkboxHeader(table.horizontalHeader()->sectionViewportPosition(0)
                                    + table.horizontalHeader()->sectionSize(0) / 2,
                                table.horizontalHeader()->height() / 2);
    sendHeaderMouse(viewport, QEvent::MouseButtonPress, checkboxHeader);
    sendHeaderMouse(viewport, QEvent::MouseButtonRelease, checkboxHeader);
    if (table.horizontalHeader()->sortIndicatorSection() != 1) {
        std::cerr << "FAILED: checkbox header changed sort section\n";
        return 1;
    }
    sendHeaderMouse(viewport, QEvent::MouseButtonDblClick, checkboxHeader);
    for (int row = 0; row < table.rowCount(); ++row) {
        if (table.item(row, 0)->checkState() != Qt::Checked) {
            std::cerr << "FAILED: double click did not select all\n";
            return 1;
        }
    }
    sendHeaderMouse(viewport, QEvent::MouseButtonDblClick, checkboxHeader);
    for (int row = 0; row < table.rowCount(); ++row) {
        if (table.item(row, 0)->checkState() != Qt::Unchecked) {
            std::cerr << "FAILED: second double click did not clear all\n";
            return 1;
        }
    }
    std::cout << "Checkable header toggle passed\n";
    return 0;
}
