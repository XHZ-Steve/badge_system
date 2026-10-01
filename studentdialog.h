#pragma once

#include "student.h"

class QWidget;
class DbManager;

// focusField uses the personnel table column number; -1 keeps default focus.
Student studentDialog(QWidget *parent, DbManager &db, const Student *source = nullptr,
                      int focusField = -1);
