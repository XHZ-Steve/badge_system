#include "rosterimporter.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace {

QString compact(QString value)
{
    value.remove(QRegularExpression(QStringLiteral("\\s+")));
    return value.trimmed();
}

QString departmentFromFile(QString fileName)
{
    fileName = QFileInfo(fileName).completeBaseName();
    const int marker = fileName.indexOf(QStringLiteral("登分"));
    if (marker > 0) fileName = fileName.left(marker);
    fileName.remove(QRegularExpression(QStringLiteral("[（(].*$")));
    fileName = fileName.trimmed();
    if (fileName == QStringLiteral("汽修工程专业部"))
        return QStringLiteral("汽车工程部");
    if (fileName == QStringLiteral("职教高考专业部"))
        return QStringLiteral("职教高考部");
    return fileName;
}

QString classFromSheet(QString name)
{
    name = compact(name);
    if (name.endsWith(QStringLiteral("班"))) name.chop(1);
    return name.trimmed();
}

QString cell(const QStringList &row, int column)
{
    return column >= 0 && column < row.size() ? compact(row.at(column)) : QString();
}

bool isSerial(const QString &value)
{
    bool ok = false;
    const double number = value.toDouble(&ok);
    return ok && number >= 1 && number < 1000;
}

bool plausibleName(const QString &name)
{
    if (name.size() < 2 || name.size() > 8) return false;
    static const QRegularExpression pattern(QStringLiteral("^[\\p{Han}·•]+$"));
    return pattern.match(name).hasMatch();
}

} // namespace

RosterImportResult parseRosterSheets(const QVector<XlsxSheet> &sheets,
                                     const QString &sourceFileName)
{
    RosterImportResult result;
    const QString department = departmentFromFile(sourceFileName);
    if (sheets.isEmpty()) {
        result.error = QStringLiteral("工作簿中没有可读取的工作表。");
        return result;
    }
    QSet<QString> seen;
    for (const XlsxSheet &sheet : sheets) {
        const QString className = classFromSheet(sheet.name);
        const auto cohortMatch = QRegularExpression(QStringLiteral("^(\\d{2})")).match(className);
        if (!cohortMatch.hasMatch()) {
            ++result.skippedRows;
            continue;
        }
        QVector<QPair<int, int>> columns;
        int headerRow = -1;
        const int scanRows = qMin(10, sheet.rows.size());
        for (int rowIndex = 0; rowIndex < scanRows && columns.isEmpty(); ++rowIndex) {
            const QStringList &row = sheet.rows.at(rowIndex);
            for (int column = 0; column < row.size(); ++column) {
                if (compact(row.at(column)) != QStringLiteral("姓名")) continue;
                int genderColumn = -1;
                for (int next = column + 1; next < qMin(column + 3, row.size()); ++next) {
                    if (compact(row.at(next)) == QStringLiteral("性别")) {
                        genderColumn = next;
                        break;
                    }
                }
                columns.append({column, genderColumn});
            }
            if (!columns.isEmpty()) headerRow = rowIndex;
        }
        if (headerRow < 0) {
            ++result.skippedRows;
            continue;
        }
        ++result.sheets;
        for (int rowIndex = headerRow + 1; rowIndex < sheet.rows.size(); ++rowIndex) {
            const QStringList &row = sheet.rows.at(rowIndex);
            for (const auto &pair : columns) {
                const int nameColumn = pair.first;
                const QString name = cell(row, nameColumn);
                const bool hasSerial = isSerial(cell(row, nameColumn - 1))
                                       || isSerial(cell(row, nameColumn - 2));
                if (!hasSerial || !plausibleName(name)) continue;
                Student student;
                student.cohort = cohortMatch.captured(1);
                student.department = department;
                student.className = className;
                student.name = name;
                student.gender = cell(row, pair.second);
                if (student.gender != QStringLiteral("男") && student.gender != QStringLiteral("女"))
                    student.gender.clear();
                const QString key = student.cohort + QChar(0x1f) + student.className
                                    + QChar(0x1f) + student.name;
                if (seen.contains(key)) continue;
                seen.insert(key);
                result.students.append(student);
            }
        }
    }
    if (result.students.isEmpty())
        result.error = QStringLiteral("未识别到学生。请确认每个工作表包含“姓名/性别”表头，且工作表名以两位届数开头。");
    return result;
}
