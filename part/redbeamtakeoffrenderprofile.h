/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMTAKEOFFRENDERPROFILE_H
#define REDBEAMTAKEOFFRENDERPROFILE_H

#include "okularpart_export.h"
#include "../core/observer.h"
#include "../redbeam/redbeamtakeoffinference.h"

#include <QJsonObject>
#include <QObject>
#include <QRect>
#include <QStringList>

class QImage;

namespace Okular
{
class Document;
class Page;
}

struct RedbeamTakeoffRenderArtifact {
    int pageNumber = 0;
    QString cacheKey;
    QString semanticImagePath;
    QString metadataPath;
    QStringList boundaryTilePaths;
    int semanticWidth = 0;
    int semanticHeight = 0;
    int boundaryWidth = 0;
    int boundaryHeight = 0;
    QJsonObject coordinateTransform;
};

class OKULARPART_EXPORT RedbeamTakeoffRenderService : public QObject, public Okular::DocumentObserver
{
    Q_OBJECT

public:
    explicit RedbeamTakeoffRenderService(Okular::Document *document, QObject *parent = nullptr);
    ~RedbeamTakeoffRenderService() override;

    /// Renders one candidate page's semantic image and boundary tile pyramid.
    /// With a non-negative timeBudgetMs the call stops after the budget and
    /// sets *completed=false; call again to continue (already-written tiles
    /// are skipped, so slices resume where they stopped). The artifact is
    /// only filled once *completed is true.
    bool renderPage(int zeroBasedPageIndex,
                    const QString &documentSha256,
                    const QString &cacheRoot,
                    const RedbeamTakeoffRenderProfile &profile,
                    RedbeamTakeoffRenderArtifact *artifact,
                    QString *errorMessage = nullptr,
                    int timeBudgetMs = -1,
                    bool *completed = nullptr);

    static bool isProtectedSharePointPath(const QString &path);
    static QString cacheKey(const QString &documentSha256, int zeroBasedPageIndex, const RedbeamTakeoffRenderProfile &profile);

private:
    QImage renderFullPage(const Okular::Page *page, int pageIndex, int width, int height, QString *errorMessage);
    QImage renderTile(const Okular::Page *page,
                      int pageIndex,
                      int pageWidth,
                      int pageHeight,
                      const QRect &tilePixels,
                      QString *errorMessage);
    QJsonObject pageMetadata(const Okular::Page *page,
                             int pageIndex,
                             int semanticWidth,
                             int semanticHeight,
                             int boundaryWidth,
                             int boundaryHeight,
                             const RedbeamTakeoffRenderProfile &profile) const;

    Okular::Document *m_document = nullptr;
};

#endif
