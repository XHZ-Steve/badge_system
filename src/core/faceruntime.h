#pragma once

#include <QDir>

struct FaceRuntime {
    QString python;
    QString script;
    QDir models;
    bool ready() const;
    QStringList arguments(const QString &database, const QString &mode) const;
};

FaceRuntime faceRuntime();
