#pragma once

#include "student.h"
#include <QStringList>

namespace StudentFilter {

bool matchesAnyTag(const QString &value, const QStringList &tags);
bool studentMatchesKeyword(const Student &student, const QString &keyword);

} // namespace StudentFilter
