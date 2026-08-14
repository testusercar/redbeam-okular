/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamoverlaymanager.h"

#include "core/document.h"
#include "core/page.h"

#include <QGlobalStatic>
#include <QHash>
#include <QPainter>
#include <QPen>
#include <QRect>

namespace RedbeamOverlayManager
{
namespace
{
struct PageOverlayData {
    QList<LineOverlay> lines;
    QList<DotOverlay> dots;
    QList<PolygonOverlay> polygons;
    bool dimPageContent = false;
};
using PageOverlayHash = QHash<quintptr, PageOverlayData>;

Q_GLOBAL_STATIC(PageOverlayHash, s_pageOverlays)

quintptr pageKey(const Okular::Page *page)
{
    return reinterpret_cast<quintptr>(page);
}
}

void clearAll()
{
    if (s_pageOverlays.exists()) {
        s_pageOverlays->clear();
    }
}

void clearDocument(const Okular::Document *document)
{
    if (!document || !s_pageOverlays.exists()) {
        return;
    }
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        s_pageOverlays->remove(pageKey(document->page(pageIndex)));
    }
}

void setDocumentOverlay(const Okular::Document *document, const QList<LineOverlay> &lines, const QList<DotOverlay> &dots, const QList<PolygonOverlay> &polygons, const QList<const Okular::Page *> &dimmedPages)
{
    if (!document) {
        return;
    }

    clearDocument(document);

    for (const Okular::Page *dimmedPage : dimmedPages) {
        if (!dimmedPage) {
            continue;
        }
        (*s_pageOverlays)[pageKey(dimmedPage)].dimPageContent = true;
    }

    for (const LineOverlay &line : lines) {
        if (!line.page) {
            continue;
        }
        (*s_pageOverlays)[pageKey(line.page)].lines.append(line);
    }

    for (const PolygonOverlay &polygon : polygons) {
        if (!polygon.page || polygon.normalizedPolygon.size() < 3) {
            continue;
        }
        (*s_pageOverlays)[pageKey(polygon.page)].polygons.append(polygon);
    }

    for (const DotOverlay &dot : dots) {
        if (!dot.page) {
            continue;
        }
        (*s_pageOverlays)[pageKey(dot.page)].dots.append(dot);
    }
}

void paint(QPainter *painter, const Okular::Page *page, int scaledWidth, int scaledHeight, const QRect &scaledCrop, const QRect &limits)
{
    if (!painter || !page || !s_pageOverlays.exists()) {
        return;
    }

    const auto it = s_pageOverlays->constFind(pageKey(page));
    if (it == s_pageOverlays->constEnd()) {
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    if (it->dimPageContent) {
        painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(255, 255, 255, 128));
        painter->drawRect(QRectF(0, 0, scaledCrop.width(), scaledCrop.height()));
    }

    // A markup-heavy page carries thousands of overlay primitives while the
    // paint runs once per damaged rect; cull everything outside the damaged
    // rect so panning only pays for what the rect actually shows.
    const bool hasClip = limits.isValid() && !limits.isNull();
    const QRectF clipBounds = hasClip ? QRectF(limits).adjusted(-32, -32, 32, 32) : QRectF();

    painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
    for (const PolygonOverlay &polygon : it->polygons) {
        QPolygonF scaledPolygon;
        scaledPolygon.reserve(polygon.normalizedPolygon.size());
        for (const QPointF &point : polygon.normalizedPolygon) {
            scaledPolygon << QPointF(point.x() * scaledWidth - scaledCrop.left(), point.y() * scaledHeight - scaledCrop.top());
        }
        if (hasClip && !clipBounds.intersects(scaledPolygon.boundingRect())) {
            continue;
        }
        QColor fill = polygon.fillColor.isValid() ? polygon.fillColor : QColor(QStringLiteral("#2d9cdb"));
        fill.setAlphaF(qBound<qreal>(0.0, polygon.fillOpacity, 1.0));
        QColor stroke = polygon.strokeColor.isValid() ? polygon.strokeColor : fill.darker(160);
        stroke.setAlphaF(qBound<qreal>(0.0, polygon.strokeOpacity, 1.0));
        painter->setBrush(fill);
        QPen polygonPen(stroke, qMax<qreal>(0.8, polygon.strokeWidth), polygon.dashed ? Qt::DashLine : Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
        if (polygon.dashed) {
            polygonPen.setDashPattern({5.0, 3.5});
        }
        painter->setPen(polygonPen);
        painter->drawPolygon(scaledPolygon);
    }

    painter->setCompositionMode(QPainter::CompositionMode_Multiply);
    for (const LineOverlay &line : it->lines) {
        const QPointF start(line.normalizedSegment.x1() * scaledWidth - scaledCrop.left(), line.normalizedSegment.y1() * scaledHeight - scaledCrop.top());
        const QPointF end(line.normalizedSegment.x2() * scaledWidth - scaledCrop.left(), line.normalizedSegment.y2() * scaledHeight - scaledCrop.top());
        if (hasClip && !clipBounds.intersects(QRectF(start, end).normalized().adjusted(-8, -8, 8, 8))) {
            continue;
        }
        QColor color = line.color.isValid() ? line.color : QColor(QStringLiteral("#00a651"));
        color.setAlphaF(qBound<qreal>(0.0, line.opacity, 1.0));
        qreal widthPixels = line.width;
        if (line.widthPdfPoints > 0.0 && page->width() > 0.0 && page->height() > 0.0) {
            const qreal xScale = qreal(scaledWidth) / page->width();
            const qreal yScale = qreal(scaledHeight) / page->height();
            widthPixels = qMax<qreal>(1.2, line.widthPdfPoints * (xScale + yScale) * 0.5);
        }
        QPen pen(color, widthPixels, line.dashed ? Qt::DashLine : Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
        if (line.dashed) {
            pen.setDashPattern({6.0, 4.0});
        }
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawLine(start, end);
    }

    painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
    for (const DotOverlay &dot : it->dots) {
        const QPointF center(dot.normalizedCenter.x() * scaledWidth - scaledCrop.left(), dot.normalizedCenter.y() * scaledHeight - scaledCrop.top());
        if (hasClip && !clipBounds.contains(center)) {
            continue;
        }
        QColor color = dot.color.isValid() ? dot.color : QColor(QStringLiteral("#ff2a2a"));
        color.setAlphaF(qBound<qreal>(0.0, dot.opacity, 1.0));
        // End caps, joiners, and connectors must stay visible at every zoom:
        // the radius scales with the rendered page the same way line widths
        // do. The old cap at 1.0 left a <=2 px dot that the zoom-scaled piece
        // line swallowed entirely.
        const qreal zoomScale = qBound<qreal>(0.5, qMin(scaledWidth, scaledHeight) / 1800.0, 6.0);
        const qreal r = qMax<qreal>(2.0, dot.radiusPixels * zoomScale);
        // A contrast ring keeps the dot readable over a same-hue piece line.
        QColor ring = color.lightness() < 140 ? QColor(Qt::white) : QColor(Qt::black);
        ring.setAlphaF(qBound<qreal>(0.0, dot.opacity * 0.9, 1.0));
        painter->setPen(QPen(ring, qMax<qreal>(1.0, r * 0.3)));
        painter->setBrush(color);
        switch (dot.shape) {
        case DotShape::Square:
            painter->drawRect(QRectF(center.x() - r, center.y() - r, r * 2.0, r * 2.0));
            break;
        case DotShape::Diamond: {
            QPainterPath path;
            path.moveTo(center.x(), center.y() - r);
            path.lineTo(center.x() + r, center.y());
            path.lineTo(center.x(), center.y() + r);
            path.lineTo(center.x() - r, center.y());
            path.closeSubpath();
            painter->drawPath(path);
            break;
        }
        case DotShape::Circle:
        default:
            painter->drawEllipse(center, r, r);
            break;
        }
    }

    painter->restore();
}
}
