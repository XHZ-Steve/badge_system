#pragma once

#include "student.h"
#include <QStringList>

namespace StudentFilter {

bool matchesTerm(const QString &value, const QString &term);
bool matchesAnyTag(const QString &value, const QStringList &tags);
bool containsAdvancedFilter(const QString &keyword);
bool studentMatchesKeyword(const Student &student, const QString &keyword);

} // namespace StudentFilter
