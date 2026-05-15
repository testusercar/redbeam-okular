/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAM_TAKEOFF_EXPORTER_H
#define REDBEAM_TAKEOFF_EXPORTER_H

#include "okularpart_export.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

namespace RedbeamTakeoffExport
{

struct TableColumn {
    QString key;
    QString label;
};

struct TableRow {
    QStringList cells;
    bool total = false;
};

struct ScopeTable {
    QString scopeId;
    QString scopeLabel;
    QString productType;
    QString title;
    QVector<TableColumn> columns;
    QVector<TableRow> rows;
    QStringList notes;
};

struct RenderedPage {
    int pageIndex = -1;
    QString label;
    QImage image;
    QStringList scopeTitles;
};

struct Package {
    QString sourceDocumentPath;
    QString generatedAtText;
    QVector<ScopeTable> scopes;
    QVector<RenderedPage> renderedPages;
    QStringList warnings;
};

struct WriteResult {
    bool ok = false;
    QString pdfPath;
    QString tsvPath;
    QString errorMessage;
};

OKULARPART_EXPORT WriteResult writePackage(const Package &package, const QString &pdfPath);

} // namespace RedbeamTakeoffExport

#endif
