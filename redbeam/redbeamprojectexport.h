/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPROJECTEXPORT_H
#define REDBEAMPROJECTEXPORT_H

#include <QtCore/qglobal.h>

#if defined(Q_OS_WIN)
#if defined(redbeamproject_EXPORTS)
#define REDBEAMPROJECT_EXPORT Q_DECL_EXPORT
#else
#define REDBEAMPROJECT_EXPORT Q_DECL_IMPORT
#endif
#else
#define REDBEAMPROJECT_EXPORT
#endif

#endif
