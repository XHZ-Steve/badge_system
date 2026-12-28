#pragma once

#include <QString>

class QComboBox;

void enableComboFilter(QComboBox *combo);
QString comboFilterValue(QComboBox *combo, const QString &allLabel);
