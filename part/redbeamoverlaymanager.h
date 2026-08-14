/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAM_OVERLAY_MANAGER_H
#define REDBEAM_OVERLAY_MANAGER_H

#include <QColor>
#include <QLineF>
#include <QPointF>
#include <QList>
#include <QPolygonF>

class QPainter;
class QRect;

namespace Okular
{
class Document;
class Page;
}

namespace RedbeamOverlayManager
{
struct LineOverlay {
    const Okular::Page *page = nullptr;
    QLineF normalizedSegment;
    QColor color;
    qreal opacity = 1.0;
    qreal width = 1.8;
    bool dashed = false;
    qreal widthPdfPoints = 0.0;
};

struct PolygonOverlay {
    const Okular::Page *page = nullptr;
    QPolygonF normalizedPolygon;
    QColor fillColor;
    QColor strokeColor;
    qreal fillOpacity = 0.16;
    qreal strokeOpacity = 0.85;
    qreal strokeWidth = 1.2;
    bool dashed = false;
};

enum class DotShape { Circle, Square, Diamond };

struct DotOverlay {
    const Okular::Page *page = nullptr;
    QPointF normalizedCenter;
    QColor color;
    qreal opacity = 1.0;
    qreal radiusPixels = 4.0;
    DotShape shape = DotShape::Circle;
};

void clearAll();
void clearDocument(const Okular::Document *document);
void setDocumentOverlay(const Okular::Document *document,
                        const QList<LineOverlay> &lines,
                        const QList<DotOverlay> &dots,
                        const QList<PolygonOverlay> &polygons = {},
                        const QList<const Okular::Page *> &dimmedPages = {});
/// @p limits is the damaged rect in cropped-page paint coordinates; primitives
/// outside it are culled. Pass a null rect to draw everything.
void paint(QPainter *painter, const Okular::Page *page, int scaledWidth, int scaledHeight, const QRect &scaledCrop, const QRect &limits = QRect());
}

#endif
