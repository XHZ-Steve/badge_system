#include "printpreviewdialog.h"
#include "badgeprintgeometry.h"
#include "appsettingsfile.h"
#include "uikit.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QTimer>
#include <QWheelEvent>

#include <iostream>

int main(int argc, char **argv)
{
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    UiKit::installWheelFocusGuard(&app);

    QImage first(70, 105, QImage::Format_RGB32);
    QImage second(70, 105, QImage::Format_RGB32);
    first.fill(Qt::red);
    second.fill(Qt::blue);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    const QString settings = dir.filePath(QStringLiteral("app_settings.json"));
    if (!AppSettingsFile::update(settings, {{QStringLiteral("last_layout_preset"), QStringLiteral("保留方案")},
                                           {QStringLiteral("last_card_width"), 70.1},
                                           {QStringLiteral("last_card_height"), 105.1}}))
        return 1;
    const QSizeF layoutSize(54, 85.6);
    PrintPreviewDialog dialog({first, second}, {QStringLiteral("甲"), QStringLiteral("乙")}, layoutSize, nullptr, settings);

    auto labelFor = [&dialog](const QString &text) {
        for (QLabel *label : dialog.findChildren<QLabel *>()) {
            if (label->text().contains(text)) return label;
        }
        return static_cast<QLabel *>(nullptr);
    };
    auto buttonFor = [&dialog](const QString &text) {
        for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
            if (button->text().contains(text)) return button;
        }
        return static_cast<QPushButton *>(nullptr);
    };

    QPushButton *next = buttonFor(QStringLiteral("下一个"));
    QPushButton *previous = buttonFor(QStringLiteral("上一个"));
    QPushButton *reset = buttonFor(QStringLiteral("重置为中置靠上"));
    if (dialog.cardCount() != 2 || !labelFor(QStringLiteral("[1/2] 甲"))
        || !next || !previous || !reset) {
        std::cerr << "FAILED: print preview initial state\n";
        return 1;
    }
    next->click();
    if (!labelFor(QStringLiteral("[2/2] 乙"))) {
        std::cerr << "FAILED: print preview next card\n";
        return 1;
    }
    previous->click();
    if (!labelFor(QStringLiteral("[1/2] 甲"))) {
        std::cerr << "FAILED: print preview previous card\n";
        return 1;
    }

    auto spins = dialog.findChildren<QDoubleSpinBox *>();
    if (spins.size() != 2) {
        std::cerr << "FAILED: print preview position controls\n";
        return 1;
    }
    spins.at(0)->setValue(20.0);
    spins.at(1)->setValue(30.0);
    if (dialog.offsetXMm() != 20.0 || dialog.offsetYMm() != 30.0) {
        std::cerr << "FAILED: print preview position update\n";
        return 1;
    }
    reset->click();
    if (qAbs(dialog.offsetXMm() - (210 - dialog.cardSizeMm().width()) / 2) > 0.1
        || dialog.offsetYMm() < 5.0) {
        std::cerr << "FAILED: print preview reset position\n";
        return 1;
    }
    if (dialog.cardSizeMm() != layoutSize || spins[0]->minimum() >= 0 || spins[1]->minimum() >= 0
        || spins[0]->maximum() != 210 || spins[1]->maximum() != 297
        || !labelFor(QStringLiteral("54 × 85.6 mm")) || dialog.findChildren<QComboBox *>().size() != 1) {
        std::cerr << "FAILED: print preview uses read-only layout size and unrestricted offsets\n";
        return 1;
    }
    spins[1]->setValue(0.0);
    if (dialog.offsetYMm() != 0.0) {
        std::cerr << "FAILED: print preview zero Y offset\n";
        return 1;
    }
    spins[1]->setValue(-5.5);
    if (dialog.offsetYMm() != -5.5) {
        std::cerr << "FAILED: print preview negative Y offset\n";
        return 1;
    }
    reset->click();
    if (dialog.offsetXMm() != 78) return 1;
    const QRectF output = BadgePrintGeometry::deviceRect({25.4, 50.8}, dialog.cardSizeMm(), 300);
    if (qAbs(output.x() - 300) > 0.01 || qAbs(output.y() - 600) > 0.01
        || qAbs(output.width() * 25.4 / 300 - 54) > 0.01
        || qAbs(output.height() * 25.4 / 300 - 85.6) > 0.01) return 1;

    QEventLoop loop;
    QTimer::singleShot(700, &loop, &QEventLoop::quit);
    loop.exec();
    auto *status = dialog.findChild<QStatusBar *>();
    const QJsonObject saved = AppSettingsFile::read(settings);
    if (saved.value(QStringLiteral("last_card_width")).toDouble() != 70.1
        || saved.value(QStringLiteral("last_print_x")).toDouble() != 78
        || saved.value(QStringLiteral("last_layout_preset")).toString() != QStringLiteral("保留方案")
        || !status || status->currentMessage() != QStringLiteral("打印设置已自动保存")) {
        std::cerr << "FAILED: print settings live autosave and status\n";
        return 1;
    }

    auto *copies = dialog.findChild<QSpinBox *>();
    if (!copies) return 1;
    // Wheel focus guard: unfocused spinbox must ignore mouse wheel; focused spinbox responds.
    dialog.show();
    app.processEvents();
    copies->setValue(5);
    copies->clearFocus();
    QWheelEvent wheelUp(QPointF(10, 10), QPointF(10, 10), QPoint(0, 0), QPoint(0, 120),
                        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(copies, &wheelUp);
    if (copies->value() != 5) {
        std::cerr << "FAILED: unfocused spinbox changed on wheel event\n";
        return 1;
    }
    // Wheel focus guard: unfocused combo box ignores mouse wheel; focused combo responds.
    QComboBox wheelCombo(&dialog);
    wheelCombo.addItems({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")});
    wheelCombo.setCurrentIndex(1);
    wheelCombo.show();
    app.processEvents();
    wheelCombo.clearFocus();
    QApplication::sendEvent(&wheelCombo, &wheelUp);
    if (wheelCombo.currentIndex() != 1) {
        std::cerr << "FAILED: unfocused combo box changed on wheel event\n";
        return 1;
    }
    wheelCombo.setFocus(Qt::MouseFocusReason);
    app.processEvents();
    QApplication::sendEvent(&wheelCombo, &wheelUp);
    if (wheelCombo.currentIndex() == 1) {
        std::cerr << "FAILED: focused combo box ignored wheel event\n";
        return 1;
    }
    spins[0]->setValue(12.25);
    spins[1]->setValue(16.5);
    copies->setValue(3);
    dialog.reject();
    const QSizeF customSize(67.25, 91.5);
    PrintPreviewDialog reopened({first}, {QStringLiteral("甲")}, customSize, nullptr, settings);
    if (reopened.cardSizeMm() != customSize || reopened.copies() != 3
        || reopened.offsetXMm() != 12.25 || reopened.offsetYMm() != 16.5) {
        std::cerr << "FAILED: print settings flushed on close without printing\n";
        return 1;
    }
    return 0;
}
