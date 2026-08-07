/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMDIAGNOSTICS_H
#define REDBEAMDIAGNOSTICS_H

#include <QString>
#include <QStringList>

namespace RedbeamDiagnostics
{
void initialize(const QStringList &arguments);
QString logFilePath();
QString logDirectoryPath();
void writeEvent(const QString &category, const QString &message);
}

#endif
