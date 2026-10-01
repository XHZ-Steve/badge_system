#include "studentfilter.h"
#include <QRegularExpression>

namespace StudentFilter {

bool matchesAnyTag(const QString &value, const QStringList &tags)
{
    if (tags.isEmpty()) return true;
    for (const QString &tag : tags)
        if (value.contains(tag, Qt::CaseInsensitive)) return true;
    return false;
}

bool studentMatchesKeyword(const Student &student, const QString &keyword)
{
    const QStringList terms = keyword.split(
        QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (terms.isEmpty()) return true;
    QStringList fields = {student.name, student.className, student.department,
                          student.cohort, student.gender, student.boarding,
                          student.photoPath};
    for (auto it = student.extras.constBegin(); it != student.extras.constEnd(); ++it)
        fields << it.key() << it.value();
    for (const QString &term : terms) {
        bool matched = false;
        for (const QString &field : fields) {
            if (field.contains(term, Qt::CaseInsensitive)) {
                matched = true;
                break;
            }
        }
        if (!matched) return false;
    }
    return true;
}

} // namespace StudentFilter
