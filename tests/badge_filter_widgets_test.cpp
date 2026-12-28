#include "badgetaglineedit.h"
#include "combofilter.h"

#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>

#include <iostream>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QComboBox combo;
    combo.setEditable(true);
    combo.addItem(QStringLiteral("计算机"), QStringLiteral("cs"));
    combo.addItem(QStringLiteral("机械"), QStringLiteral("me"));
    auto *edit = new BadgeTagLineEdit(&combo);
    combo.setLineEdit(edit);
    enableComboFilter(&combo);

    int changes = 0;
    edit->setTagsChangedCallback([&changes] { ++changes; });
    edit->addTag(QStringLiteral("计算机"));
    edit->addTag(QStringLiteral("计算机"));
    if (edit->tags() != QStringList{QStringLiteral("计算机")} || changes != 1
        || !edit->text().isEmpty() || comboTagEdit(&combo) != edit
        || comboTags(&combo) != edit->tags()) {
        std::cerr << "FAILED: tag insertion or deduplication\n";
        return 1;
    }

    QKeyEvent backspace(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
    QApplication::sendEvent(edit, &backspace);
    if (!edit->tags().isEmpty() || changes != 2) {
        std::cerr << "FAILED: keyboard tag removal\n";
        return 1;
    }

    combo.setCurrentIndex(1);
    if (comboFilterValue(&combo, QStringLiteral("全部")) != QStringLiteral("me")) {
        std::cerr << "FAILED: selected combo value\n";
        return 1;
    }
    combo.setCurrentIndex(-1);
    combo.setEditText(QStringLiteral("计算"));
    if (comboFilterValue(&combo, QStringLiteral("全部")) != QStringLiteral("cs")) {
        std::cerr << "FAILED: typed combo search\n";
        return 1;
    }
    // Verify English and Chinese comma splitting in BadgeTagLineEdit.
    edit->clearTags(false);
    edit->setText(QStringLiteral("张三,李四，王五"));
    emit edit->textEdited(edit->text());
    if (edit->tags() != QStringList{QStringLiteral("张三"), QStringLiteral("李四")}
        || edit->text() != QStringLiteral("王五")) {
        std::cerr << "FAILED: comma tag splitting (ASCII and Chinese)\n";
        return 1;
    }
    return 0;
}
