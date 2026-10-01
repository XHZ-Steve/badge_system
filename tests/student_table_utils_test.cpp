#include "studenttableutils.h"
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QTableWidget>
#include <iostream>

static bool require(bool ok, const char *message)
{
    if (!ok) std::cerr << "FAILED: " << message << '\n';
    return ok;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    using namespace StudentTableUtils;
    Student s;
    s.id = 42;
    s.cohort = "26";
    s.department = "D";
    s.className = "C";
    s.name = "N";
    s.gender = "G";
    s.boarding = "B";
    s.photoPath = "P";
    s.extras.insert("extra", "keep");
    for (bool badge : {false, true}) {
        const QStringList expected = badge ? QStringList{"N", "C", "D", "G", "B"}
                                           : QStringList{"26", "D", "C", "N", "G", "B", "P"};
        const QList<QString Student::*> members = badge
            ? QList<QString Student::*>{&Student::name, &Student::className, &Student::department,
                                         &Student::gender, &Student::boarding}
            : QList<QString Student::*>{&Student::cohort, &Student::department, &Student::className,
                                         &Student::name, &Student::gender, &Student::boarding, &Student::photoPath};
        QTableWidget table(2, expected.size() + 1);
        fillStudentRow(&table, 0, s, badge, true);
        Student second = s; second.id = 43;
        fillStudentRow(&table, 1, second, badge);
        for (int i = 0; i < expected.size(); ++i) {
            if (!require(table.item(0, i + 1)->text() == expected[i], "rendered column order")) return 1;
            Student changed = s;
            setStudentFieldByCol(changed, i + 1, "new", badge);
            for (int j = 0; j < members.size(); ++j)
                if (!require(changed.*members[j] == (i == j ? QString("new") : expected[j]),
                             "editing changes only mapped field")) return 1;
            if (!require(changed.id == 42 && changed.extras == s.extras
                             && (badge ? changed.cohort == s.cohort && changed.photoPath == s.photoPath : true),
                         "editing preserves identity and unrelated fields")) return 1;
        }
        for (int col : {-1, 0, 99}) {
            Student changed = s;
            setStudentFieldByCol(changed, col, "ignored", badge);
            if (!require(changed.name == s.name && changed.photoPath == s.photoPath
                             && changed.cohort == s.cohort, "invalid columns ignored")) return 1;
        }
        table.setCurrentCell(1, 1);
        if (!require(checkedStudentIds(&table) == QSet<int>{42} && currentStudentId(&table) == 43
                         && rowForStudentId(&table, 42) == 0 && rowForStudentId(&table, 43) == 1
                         && rowForStudentId(&table, 0) == -1 && rowForStudentId(&table, 99) == -1,
                     "checkbox identity and row lookup")) return 1;
        const auto copied = rowsData(&table, true);
        if (!require(copied.count == 1 && copied.text == expected.join('\t'), "checked row copy")) return 1;
        table.clearSelection();
        if (!require(rowsData(&table, false).count == 1, "current row copy fallback")) return 1;
        table.setRangeSelected(QTableWidgetSelectionRange(0, 1, 0, 1), true);
        table.setRangeSelected(QTableWidgetSelectionRange(0, 3, 0, 3), true);
        if (!require(rowsData(&table, false).count == 1, "duplicate selected rows copied once")) return 1;
        table.item(0, 1)->setText("Z");
        table.item(1, 1)->setText("A");
        table.setSortingEnabled(true);
        table.sortItems(1, Qt::AscendingOrder);
        if (!require(rowForStudentId(&table, 42) == 1 && rowForStudentId(&table, 43) == 0
                         && checkedStudentIds(&table) == QSet<int>{42},
                     "sorting preserves checkbox identity and lookup")) return 1;
    }
    QTableWidget table(2, 4);
    table.setHorizontalHeaderLabels({"select", "<Name>", "empty", "Note&"});
    table.setItem(0, 0, new QTableWidgetItem("ignored"));
    table.setItem(0, 1, new QTableWidgetItem("A&B"));
    table.setItem(0, 3, new QTableWidgetItem("<x>"));
    table.setItem(1, 3, new QTableWidgetItem("last"));
    table.setRangeSelected(QTableWidgetSelectionRange(0, 0, 1, 3), true);
    const auto data = selectedCellsData(&table);
    if (!require(data.count == 3 && data.text == "A&B\t<x>\n\tlast"
                     && data.html.contains("<th>&lt;Name&gt;</th>")
                     && data.html.contains("<th>Note&amp;</th>")
                     && data.html.contains("<td>A&amp;B</td><td>&lt;x&gt;</td>")
                     && data.html.contains("<td></td><td>last</td>"),
                 "sparse selection, column zero exclusion and HTML escaping")) return 1;
    QApplication::clipboard()->setMimeData(createMimeData(data));
    if (!require(QApplication::clipboard()->text() == data.text
                     && QApplication::clipboard()->mimeData()->html() == data.html,
                 "real clipboard carries TSV and HTML")) return 1;
    table.clearSelection();
    table.item(0, 1)->setSelected(true);
    const auto single = selectedCellsData(&table);
    if (!require(single.count == 1 && single.text == "A&B" && single.html.isEmpty(), "single cell copy")) return 1;
    table.clearSelection();
    if (!require(selectedCellsData(&table).count == 0 && selectedCellsData(nullptr).count == 0
                     && rowsData(nullptr, false).count == 0 && checkedStudentIds(nullptr).isEmpty()
                     && currentStudentId(nullptr) == 0 && rowForStudentId(nullptr, 42) == -1,
                 "empty selection and missing tables")) return 1;
    std::cout << "Student table checks passed\n";
    return 0;
}
