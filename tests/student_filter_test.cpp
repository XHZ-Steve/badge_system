#include "studentfilter.h"
#include <QCoreApplication>
#include <iostream>

static bool require(bool ok, const char *message)
{
    if (!ok) std::cerr << "FAILED: " << message << '\n';
    return ok;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace StudentFilter;
    if (!require(matchesAnyTag("Computer Department", {})
                     && matchesAnyTag("Computer Department", {"missing", "COMPUTER"})
                     && matchesAnyTag("Computer Department", {"part"})
                     && !matchesAnyTag("Computer Department", {"missing", "other"})
                     && matchesAnyTag("", {}) && !matchesAnyTag("", {"name"}),
                 "tags use OR, case-insensitive substring matching and empty means unrestricted")) return 1;
    Student s;
    s.name = QStringLiteral("张三");
    s.className = "26Computer1";
    s.department = QStringLiteral("信息部");
    s.cohort = "26";
    s.gender = QStringLiteral("女");
    s.boarding = QStringLiteral("住宿");
    s.photoPath = "C:/Photos/student.jpg";
    s.extras.insert(QStringLiteral("学号"), "ST-001");
    const QStringList matching = {QString(), " \t\n ", QStringLiteral("张 信息"), "COMPUTER 26",
        QStringLiteral("女 住宿"), "photos JPG", QStringLiteral("学号 st-001"),
        QStringLiteral("张\tCOMPUTER\n信息 26 女 住宿 photos 学号 ST-001")};
    for (const QString &keyword : matching)
        if (!require(studentMatchesKeyword(s, keyword), "every term may match a different field")) return 1;
    if (!require(!studentMatchesKeyword(s, QStringLiteral("张 missing"))
                     && !studentMatchesKeyword(s, "missing")
                     && !studentMatchesKeyword(Student{}, QStringLiteral("张"))
                     && studentMatchesKeyword(Student{}, " "),
                 "keywords use AND and reject any missing term")) return 1;
    s.name = QStringLiteral("李四");
    if (!require(!studentMatchesKeyword(s, QStringLiteral("张"))
                     && studentMatchesKeyword(s, QStringLiteral("李 信息")),
                 "matching reflects edited fields")) return 1;
    // Comma (English / Chinese) OR groups & regex support
    if (!require(studentMatchesKeyword(s, QStringLiteral("王五, 李四"))
                     && studentMatchesKeyword(s, QStringLiteral("王五，李四"))
                     && !studentMatchesKeyword(s, QStringLiteral("王五, 赵六")),
                 "comma splits OR groups for both ASCII and Chinese comma")) return 1;
    if (!require(studentMatchesKeyword(s, QStringLiteral("^李"))
                     && !studentMatchesKeyword(s, QStringLiteral("^四"))
                     && studentMatchesKeyword(s, QStringLiteral("26(Computer|Math)"))
                     && studentMatchesKeyword(s, QStringLiteral("/st-0+1/"))
                     && containsAdvancedFilter(QStringLiteral("a,b"))
                     && containsAdvancedFilter(QStringLiteral("a，b"))
                     && containsAdvancedFilter(QStringLiteral("^张"))
                     && !containsAdvancedFilter(QStringLiteral("张 信息"))
                     && matchesAnyTag(QStringLiteral("26Computer1"), {QStringLiteral("^26Comp")})
                     && !studentMatchesKeyword(s, QStringLiteral("[invalid-regex")),
                 "regex matching and graceful invalid-regex fallback")) return 1;
    std::cout << "Student filter checks passed\n";
    return 0;
}
