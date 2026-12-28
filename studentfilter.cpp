#include "studentfilter.h"
#include <QRegularExpression>

namespace StudentFilter {

namespace {
bool looksLikeRegex(const QString &term)
{
    static const QRegularExpression meta(QStringLiteral("[\\^\\$\\[\\]\\(\\)\\|\\\\\\*\\+\\?]"));
    return meta.match(term).hasMatch();
}
} // namespace

bool matchesTerm(const QString &value, const QString &term)
{
    const QString t = term.trimmed();
    if (t.isEmpty()) return true;
    if (t.size() >= 2 && t.startsWith(QLatin1Char('/')) && t.endsWith(QLatin1Char('/'))) {
        const QRegularExpression re(t.mid(1, t.size() - 2), QRegularExpression::CaseInsensitiveOption);
        if (re.isValid()) return re.match(value).hasMatch();
        return value.contains(t, Qt::CaseInsensitive);
    }
    if (looksLikeRegex(t)) {
        const QRegularExpression re(t, QRegularExpression::CaseInsensitiveOption);
        if (re.isValid()) return re.match(value).hasMatch();
    }
    return value.contains(t, Qt::CaseInsensitive);
}

bool matchesAnyTag(const QString &value, const QStringList &tags)
{
    if (tags.isEmpty()) return true;
    for (const QString &tag : tags)
        if (matchesTerm(value, tag)) return true;
    return false;
}

bool containsAdvancedFilter(const QString &keyword)
{
    if (keyword.contains(QLatin1Char(',')) || keyword.contains(QChar(0xFF0C)))
        return true;
    const QStringList terms = keyword.split(
        QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (const QString &term : terms) {
        if ((term.size() >= 2 && term.startsWith(QLatin1Char('/')) && term.endsWith(QLatin1Char('/')))
            || looksLikeRegex(term))
            return true;
    }
    return false;
}

bool studentMatchesKeyword(const Student &student, const QString &keyword)
{
    const QString trimmed = keyword.trimmed();
    if (trimmed.isEmpty()) return true;

    // Comma (English ',' or Chinese '，') separates OR groups; whitespace separates AND terms.
    const QStringList groups = trimmed.split(
        QRegularExpression(QStringLiteral("[,，]")), Qt::SkipEmptyParts);
    bool hasNonEmptyGroup = false;
    QStringList fields = {student.name, student.className, student.department,
                          student.cohort, student.gender, student.boarding,
                          student.photoPath};
    for (auto it = student.extras.constBegin(); it != student.extras.constEnd(); ++it)
        fields << it.key() << it.value();

    for (const QString &group : groups) {
        const QStringList terms = group.split(
            QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (terms.isEmpty()) continue;
        hasNonEmptyGroup = true;
        bool allMatched = true;
        for (const QString &term : terms) {
            bool matched = false;
            for (const QString &field : std::as_const(fields)) {
                if (matchesTerm(field, term)) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                allMatched = false;
                break;
            }
        }
        if (allMatched) return true;
    }
    return !hasNonEmptyGroup;
}

} // namespace StudentFilter
