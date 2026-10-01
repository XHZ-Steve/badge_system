#include "dbmanager.h"
#include "studentimport.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>

static bool require(bool ok, const char *message)
{
    if (!ok) std::cerr << message << '\n';
    return ok;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace StudentImport;
    const auto mapped = parseRows({
        {"年级", "院系", "班级", "学生姓名", "性别", "住校类型", "配件", "备注", "原因", "证明"},
        {" 26 ", "计算机部", "一班", " 张三 ", "男性", "住宿生", "挂绳", "备注内容", "遗失", "证明.jpg"},
        {}, {"26"}
    });
    if (!require(mapped.header.valid && mapped.startRow == 1 && mapped.students.size() == 1,
                 "header aliases and invalid rows")) return 1;
    const Student &s = mapped.students.first();
    if (!require(s.cohort == "26" && s.department == QStringLiteral("计算机部")
                     && s.className == QStringLiteral("一班") && s.name == QStringLiteral("张三")
                     && s.gender == QStringLiteral("男") && s.boarding == QStringLiteral("住宿")
                     && s.extras.size() == 4 && s.extras.value(QStringLiteral("配件")) == QStringLiteral("挂绳")
                     && s.extras.value(QStringLiteral("证明")) == QStringLiteral("证明.jpg"),
                 "normalized fields and registration extras")) return 1;
    const auto heuristic = parseRows({{"26", "计算机部", "23计1", "李四", "女", "走读"}});
    if (!require(!heuristic.header.valid && heuristic.startRow == 0 && heuristic.students.size() == 1
                     && heuristic.students.first().name == QStringLiteral("李四")
                     && heuristic.students.first().className == QStringLiteral("23计1"),
                 "headerless heuristic")) return 1;
    const auto fallback = parseRows({{"姓名", "备注"}, {"", "王五"}});
    if (!require(fallback.students.size() == 1 && fallback.students.first().name == QStringLiteral("王五")
                     && fallback.students.first().extras.isEmpty() && parseRows({}).students.isEmpty(),
                 "empty-name fallback and empty input")) return 1;

    QTemporaryDir dir;
    if (!require(dir.isValid(), "temporary directory")) return 1;
    const QString csv = QStringLiteral("姓名,备注,,\r\n张三,\"逗号,引号\"\"和\n换行\",,\r\n,,,\r\n");
    const QString path = dir.filePath("sample.CSV");
    QFile file(path);
    if (!require(file.open(QIODevice::WriteOnly), "create csv")) return 1;
    const QByteArray utf8 = QByteArray::fromHex("efbbbf") + csv.toUtf8();
    if (!require(file.write(utf8) == utf8.size(), "write csv")) return 1;
    file.close();
    const auto rows = readRows(path);
    const auto quoted = parseRows(rows);
    if (!require(rows.size() == 2 && rows.first().size() == 2 && quoted.students.size() == 1
                     && quoted.students.first().extras.value(QStringLiteral("备注"))
                            == QStringLiteral("逗号,引号\"和\n换行"),
                 "UTF8 BOM, uppercase extension, quotes, newline and empty columns")) return 1;
    if (!require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "rewrite csv")) return 1;
    const QByteArray utf16 = QByteArray::fromHex("fffe")
        + QByteArray(reinterpret_cast<const char *>(csv.utf16()), csv.size() * 2);
    if (!require(file.write(utf16) == utf16.size(), "write UTF16 csv")) return 1;
    file.close();
    if (!require(readRows(path) == rows && readRows(dir.filePath("missing.csv")).isEmpty(),
                 "UTF16 BOM and missing csv")) return 1;
    // Use the production reader, parser and database against disposable files.
    DbManager db;
    if (!require(db.open(dir.filePath("import.db")) && db.initSchema(),
                 "initialize isolated import database")) return 1;
    const auto imported = parseRows(readRows(path));
    if (!require(db.batchInsert(imported.students) == imported.students.size() && db.count() == 1,
                 "persist parsed import")) return 1;
    const auto stored = db.getAll();
    if (!require(stored.size() == 1 && stored.first().name == QStringLiteral("张三")
                     && db.extrasOf(stored.first().id) == imported.students.first().extras,
                 "read back imported name and extras")) return 1;
    const auto searched = db.query(QStringLiteral("逗号"));
    if (!require(searched.size() == 1 && searched.first().id == stored.first().id,
                 "find imported student through extra-field search")) return 1;
    db.close();
    if (!require(db.open(dir.filePath("import.db")) && db.initSchema() && db.count() == 1
                     && db.extrasOf(stored.first().id) == imported.students.first().extras,
                 "import persists after reopening database")) return 1;
    db.close();
    std::cout << "Student import checks passed\n";
    return 0;
}
