#pragma once

#include "dbmanager.h"

class QWidget;

// focusField uses the personnel table column number; -1 keeps default focus.
Student studentDialog(QWidget *parent, DbManager &db, const Student *source = nullptr,
                      int focusField = -1);
