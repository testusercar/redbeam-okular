/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMICONS_H
#define REDBEAMICONS_H

#include <QIcon>
#include <QString>

class QColor;

namespace RedbeamIcons
{
enum class Role {
    Default,
    Muted,
    Selected,
    Disabled,
    ScopeAccent,
    OnAccent,
};

/**
 * Returns a neutral Lucide Line icon for a REDBEAM action.
 *
 * Every visual state is rendered from the same source SVG so hover, selected,
 * and disabled controls retain identical geometry. Unknown action names
 * return a null icon so tests can catch incomplete mappings.
 */
QIcon icon(const QString &name);
QIcon icon(const QString &name, Role role);
QIcon icon(const QString &name, const QColor &color);
bool hasAsset(const QString &name);
}

#endif
