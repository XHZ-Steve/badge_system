#include "printpreviewdialog.h"
#include "badgeprintgeometry.h"
#include "appsettingsfile.h"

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

#include <iostream>

int main(int argc, char **argv)
{
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);

    QImage first(70, 105, QImage::Format_RGB32);
    QImage second(70, 105, QImage::Format_RGB32);
    first.fill(Qt::red);
    second.fill(Qt::blue);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    const QString settings = dir.filePath(QStringLiteral("app_settings.json"));
    if (!AppSettingsFile::update(settings, {{QStringLiteral("last_layout_preset"), QStringLiteral("保留方案")}}))
        return 1;
    PrintPreviewDialog dialog({first, second}, {QStringLiteral("甲"), QStringLiteral("乙")}, nullptr, settings);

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
    spins.removeAll(dialog.findChild<QDoubleSpinBox *>(QStringLiteral("printCardWidth")));
    spins.removeAll(dialog.findChild<QDoubleSpinBox *>(QStringLiteral("printCardHeight")));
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
    auto *preset = dialog.findChild<QComboBox *>(QStringLiteral("printCardSize"));
    if (!preset) return 1;
    preset->setCurrentIndex(1);
    if (dialog.cardSizeMm() != QSizeF(54, 85.6) || spins[0]->maximum() != 156) return 1;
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
    if (saved.value(QStringLiteral("last_card_width")).toDouble() != 54
        || saved.value(QStringLiteral("last_print_x")).toDouble() != 78
        || saved.value(QStringLiteral("last_layout_preset")).toString() != QStringLiteral("保留方案")
        || !status || status->currentMessage() != QStringLiteral("打印设置已自动保存")) {
        std::cerr << "FAILED: print settings live autosave and status\n";
        return 1;
    }

    preset->setCurrentIndex(preset->count() - 1);
    auto *width = dialog.findChild<QDoubleSpinBox *>(QStringLiteral("printCardWidth"));
    auto *height = dialog.findChild<QDoubleSpinBox *>(QStringLiteral("printCardHeight"));
    auto *copies = dialog.findChild<QSpinBox *>();
    if (!width || !height || !copies) return 1;
    width->setValue(67.25);
    height->setValue(91.5);
    spins[0]->setValue(12.25);
    spins[1]->setValue(16.5);
    copies->setValue(3);
    dialog.reject();
    PrintPreviewDialog reopened({first}, {QStringLiteral("甲")}, nullptr, settings);
    if (reopened.cardSizeMm() != QSizeF(67.25, 91.5) || reopened.copies() != 3
        || reopened.offsetXMm() != 12.25 || reopened.offsetYMm() != 16.5) {
        std::cerr << "FAILED: print settings flushed on close without printing\n";
        return 1;
    }
    return 0;
}
