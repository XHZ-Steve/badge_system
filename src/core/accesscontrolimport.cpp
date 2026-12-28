#include "accesscontrolimport.h"

#include <QRegularExpression>

namespace {

QString cleanCell(QString value)
{
    value = value.trimmed();
    while (value.startsWith(QLatin1Char('\'')))
        value.remove(0, 1);
    return value.trimmed();
}

QString normalizedHeader(QString value)
{
    value = cleanCell(value);
    value.remove(QRegularExpression(QStringLiteral("[\\s*＊]+")));
    return value;
}

int findColumn(const QStringList &headers, const QStringList &names)
{
    for (int column = 0; column < headers.size(); ++column) {
        const QString header = normalizedHeader(headers.at(column));
        if (names.contains(header)) return column;
    }
    return -1;
}

QString cellAt(const QStringList &row, int column)
{
    return column >= 0 && column < row.size() ? cleanCell(row.at(column)) : QString();
}

QString decodeGender(const QString &source)
{
    const QString value = cleanCell(source);
    if (value == QStringLiteral("1") || value == QStringLiteral("男"))
        return QStringLiteral("男");
    if (value == QStringLiteral("2") || value == QStringLiteral("女"))
        return QStringLiteral("女");
    return value;
}

bool isEmptyRow(const QStringList &row)
{
    for (const QString &cell : row) {
        if (!cleanCell(cell).isEmpty()) return false;
    }
    return true;
}

} // namespace

AccessControlImportResult parseAccessControlRows(const QVector<QStringList> &rows)
{
    AccessControlImportResult result;
    if (rows.isEmpty()) {
        result.error = QStringLiteral("文件中没有可读取的数据。");
        return result;
    }

    int headerRow = -1;
    int numberColumn = -1;
    int organizationColumn = -1;
    int nameColumn = -1;
    int genderColumn = -1;
    const int scanRows = qMin(rows.size(), 10);
    for (int row = 0; row < scanRows; ++row) {
        const QStringList &headers = rows.at(row);
        const int number = findColumn(headers, {QStringLiteral("人员编号")});
        const int organization = findColumn(headers, {QStringLiteral("组织名称")});
        const int name = findColumn(headers, {QStringLiteral("人员名称"), QStringLiteral("姓名")});
        const int gender = findColumn(headers, {QStringLiteral("性别")});
        if (number >= 0 && organization >= 0 && name >= 0 && gender >= 0) {
            headerRow = row;
            numberColumn = number;
            organizationColumn = organization;
            nameColumn = name;
            genderColumn = gender;
            break;
        }
    }

    if (headerRow < 0) {
        result.error = QStringLiteral(
            "未找到门禁数据表头。文件必须包含：人员编号、组织名称、人员名称、性别。");
        return result;
    }

    static const QRegularExpression studentGroupPattern(QStringLiteral("^([0-9]+)级学生$"));
    for (int rowIndex = headerRow + 1; rowIndex < rows.size(); ++rowIndex) {
        const QStringList &row = rows.at(rowIndex);
        if (isEmptyRow(row)) continue;
        ++result.sourceRows;

        const QString organization = cellAt(row, organizationColumn);
        QStringList parts;
        for (const QString &part : organization.split(QLatin1Char('/'))) {
            const QString cleaned = cleanCell(part);
            if (!cleaned.isEmpty()) parts.append(cleaned);
        }

        int studentGroupIndex = -1;
        QRegularExpressionMatch studentGroupMatch;
        for (int i = 0; i < parts.size(); ++i) {
            const auto match = studentGroupPattern.match(parts.at(i));
            if (match.hasMatch()) {
                studentGroupIndex = i;
                studentGroupMatch = match;
                break;
            }
        }
        if (studentGroupIndex < 0) {
            ++result.skippedNonStudents;
            continue;
        }

        if (studentGroupIndex + 3 >= parts.size()) {
            ++result.skippedInvalidStudents;
            continue;
        }
        const QString department = parts.at(studentGroupIndex + 1);
        const QString sourceClassName = parts.at(studentGroupIndex + 2);
        const QString cohort = studentGroupMatch.captured(1);
        const QString className = sourceClassName.startsWith(cohort)
                                      ? sourceClassName
                                      : cohort + sourceClassName;
        const QString boarding = parts.at(studentGroupIndex + 3);
        const QString name = cellAt(row, nameColumn);
        if (name.isEmpty() || department.isEmpty() || className.isEmpty()
            || (boarding != QStringLiteral("走读") && boarding != QStringLiteral("住宿"))) {
            ++result.skippedInvalidStudents;
            continue;
        }

        Student student;
        student.cohort = cohort;
        student.department = department;
        student.className = className;
        student.name = name;
        student.gender = decodeGender(cellAt(row, genderColumn));
        student.boarding = boarding;
        const QString personnelNumber = cellAt(row, numberColumn);
        if (!personnelNumber.isEmpty())
            student.extras.insert(QStringLiteral("人员编号"), personnelNumber);
        result.students.append(student);
    }
    return result;
}
