#include "dbmanager.h"
#include "studentdialog.h"
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

static bool require(bool ok, const char *message)
{
    if (!ok) std::cerr << "FAILED: " << message << '\n';
    return ok;
}

static QWidget *field(QDialog *dialog, const QString &label)
{
    auto *form = qobject_cast<QFormLayout *>(dialog->layout());
    if (!form) return nullptr;
    for (int row = 0; row < form->rowCount(); ++row) {
        auto *item = form->itemAt(row, QFormLayout::LabelRole);
        auto *text = item ? qobject_cast<QLabel *>(item->widget()) : nullptr;
        auto *value = form->itemAt(row, QFormLayout::FieldRole);
        if (text && text->text() == label && value) return value->widget();
    }
    return nullptr;
}

static QPushButton *button(QDialog *dialog, const QString &text)
{
    for (auto *b : dialog->findChildren<QPushButton *>())
        if (b->text() == text) return b;
    return nullptr;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir temp;
    DbManager db;
    if (!require(temp.isValid() && db.open(temp.filePath("dialog.db")) && db.initSchema(),
                 "isolated dialog database")) return 1;
    Student seed;
    seed.name = QStringLiteral("原姓名");
    seed.department = QStringLiteral("信息部");
    seed.className = QStringLiteral("26计算机班");
    seed.cohort = "25";
    seed.gender = QStringLiteral("女");
    seed.boarding = QStringLiteral("住宿");
    seed.photoPath = "original.jpg";
    seed.extras.insert(QStringLiteral("学号"), "001");
    if (!require(db.insertOne(seed), "seed existing student")) return 1;
    const Student source = db.getAll().first();
    QWidget parent;
    bool handled = false;
    QTimer::singleShot(0, &parent, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        auto *name = qobject_cast<QLineEdit *>(field(dialog, QStringLiteral("姓名:")));
        auto *cohort = qobject_cast<QLineEdit *>(field(dialog, QStringLiteral("届数:")));
        auto *cls = qobject_cast<QComboBox *>(field(dialog, QStringLiteral("班级:")));
        auto *ok = button(dialog, QStringLiteral("确定"));
        auto *pickPhoto = button(dialog, QStringLiteral("选择照片…"));
        if (!name || !cohort || !cls || !ok || !pickPhoto) { dialog->reject(); return; }
        name->setText(QStringLiteral(" 新姓名 "));
        cls->setCurrentText(QStringLiteral("26计算机班"));
        cohort->clear();
        handled = true;
        ok->click();
    });
    const Student added = studentDialog(&parent, db);
    if (!require(handled && added.name == QStringLiteral("新姓名") && added.cohort == "26"
                     && added.department == seed.department && db.count() == 1,
                 "add dialog trims name, infers cohort and department without saving on its own")) return 1;
    handled = false;
    QTimer::singleShot(0, &parent, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        auto *name = qobject_cast<QLineEdit *>(field(dialog, QStringLiteral("姓名:")));
        auto *extra = qobject_cast<QLineEdit *>(field(dialog, QStringLiteral("学号:")));
        auto *ok = button(dialog, QStringLiteral("确定"));
        if (!name || !extra || !ok) { dialog->reject(); return; }
        name->setText(QStringLiteral(" 编辑姓名 "));
        extra->setText(" 002 ");
        handled = true;
        ok->click();
    });
    Student edited = studentDialog(&parent, db, &source, 4);
    if (!require(handled && edited.name == QStringLiteral("编辑姓名") && edited.cohort == "25"
                     && edited.gender == source.gender && edited.boarding == source.boarding
                     && edited.photoPath == source.photoPath
                     && edited.extras.value(QStringLiteral("学号")) == "002",
                 "edit dialog preserves unchanged fields and trims extras")) return 1;
    edited.id = source.id;
    if (!require(db.updateOne(edited) && db.get(source.id).name == edited.name
                     && db.extrasOf(source.id) == edited.extras, "persist edited dialog result")) return 1;
    handled = false;
    QTimer::singleShot(0, &parent, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *cancel = dialog ? button(dialog, QStringLiteral("取消")) : nullptr;
        if (cancel) { handled = true; cancel->click(); }
    });
    const Student cancelled = studentDialog(&parent, db, &edited);
    if (!require(handled && cancelled.id == -1 && db.count() == 1
                     && db.get(source.id).name == edited.name, "cancel leaves stored student unchanged")) return 1;

    Student emptyGenderStudent = edited;
    emptyGenderStudent.gender.clear();
    handled = false;
    QTimer::singleShot(0, &parent, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *ok = dialog ? button(dialog, QStringLiteral("确定")) : nullptr;
        if (ok) { handled = true; ok->click(); }
    });
    const Student keptEmptyGender = studentDialog(&parent, db, &emptyGenderStudent);
    if (!require(handled && keptEmptyGender.gender.isEmpty(),
                 "edit dialog preserves empty gender on accept")) return 1;

    db.close();
    std::cout << "Student dialog checks passed\n";
    return 0;
}
