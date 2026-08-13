/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMANNOTATIONADAPTER_H
#define REDBEAMANNOTATIONADAPTER_H

#include <QJsonObject>
#include <QList>
#include <QString>

struct RedbeamScopeDefinition;

namespace Okular
{
class Annotation;
}

namespace RedbeamAnnotationAdapter
{
bool isManaged(const Okular::Annotation *annotation);
QString markupId(const Okular::Annotation *annotation, const QString &projectId);
QString kind(const Okular::Annotation *annotation);
QString scopeId(const Okular::Annotation *annotation, const QList<RedbeamScopeDefinition> &scopes);
QJsonObject geometry(const Okular::Annotation *annotation);
QJsonObject style(const Okular::Annotation *annotation);
QJsonObject content(const Okular::Annotation *annotation);
/// The uniqueName a materialized annotation for this record must carry so the
/// scope panel can attribute its kind and scope (record content.uniqueName
/// wins; otherwise the canonical name is derived from kind/scope/id).
QString expectedUniqueName(const QJsonObject &record);
Okular::Annotation *fromProjectRecord(const QJsonObject &record);
}

#endif
