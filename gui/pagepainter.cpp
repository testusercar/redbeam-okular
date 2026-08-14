/*
    SPDX-FileCopyrightText: 2005 Enrico Ros <eros.kde@email.it>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "pagepainter.h"

// qt / kde includes
#include <QApplication>
#include <QDebug>
#include <QFontMetrics>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QRect>
#include <QTransform>
#include <QVarLengthArray>

// system includes
#include <math.h>
#include <memory>

// local includes
#include "core/annotations.h"
#include "core/observer.h"
#include "core/page.h"
#include "core/page_p.h"
#include "core/tile.h"
#include "core/utils.h"
#include "debug_ui.h"
#include "guiutils.h"
#include "settings.h"
#include "settings_core.h"
#include "part/redbeamoverlaymanager.h"
#include "part/redbeamperflog.h"

Q_GLOBAL_STATIC_WITH_ARGS(QPixmap, busyPixmap, (QIcon::fromTheme(QLatin1String("okular")).pixmap(48)))

#define TEXTANNOTATION_ICONSIZE 24

inline QPen buildPen(const Okular::Annotation *ann, double width, const QColor &color)
{
    QColor c = color;
    c.setAlphaF(ann->style().opacity());
    QPen p(QBrush(c), width, ann->style().lineStyle() == Okular::Annotation::Dashed ? Qt::DashLine : Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
    return p;
}

static bool redbeamAnnotationContentsMatch(const Okular::Annotation *annotation, const QString &needle)
{
    return annotation && annotation->contents().contains(QStringLiteral("Redbeam"), Qt::CaseInsensitive) && annotation->contents().contains(needle, Qt::CaseInsensitive);
}

// Mask classification is queried many times per annotation per paint; the
// case-insensitive contents scans made it one of the hottest spots in the
// paint profile. A markup's class never changes once named, so memoize by
// uniqueName (paint runs on the UI thread only).
enum RedbeamMaskClassBits : quint8 {
    RedbeamMaskClassArea = 1u << 0,
    RedbeamMaskClassCutout = 1u << 1,
};

static quint8 redbeamComputeMaskClass(const Okular::Annotation *annotation)
{
    const QString uniqueName = annotation->uniqueName();
    quint8 result = 0;
    if (uniqueName.startsWith(QStringLiteral("redbeam-area-")) || redbeamAnnotationContentsMatch(annotation, QStringLiteral("Area"))) {
        result |= RedbeamMaskClassArea;
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-")) || redbeamAnnotationContentsMatch(annotation, QStringLiteral("Cutout"))) {
        result |= RedbeamMaskClassCutout;
    }
    return result;
}

static quint8 redbeamMaskClass(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return 0;
    }
    const QString uniqueName = annotation->uniqueName();
    if (uniqueName.isEmpty()) {
        return redbeamComputeMaskClass(annotation);
    }
    static QHash<QString, quint8> cache;
    const auto cached = cache.constFind(uniqueName);
    if (cached != cache.constEnd()) {
        return *cached;
    }
    const quint8 result = redbeamComputeMaskClass(annotation);
    if (cache.size() > 8192) {
        cache.clear();
    }
    cache.insert(uniqueName, result);
    return result;
}

static bool redbeamIsCutoutAnnotation(const Okular::Annotation *annotation)
{
    return redbeamMaskClass(annotation) & RedbeamMaskClassCutout;
}

static bool redbeamIsAreaMaskAnnotation(const Okular::Annotation *annotation)
{
    return redbeamMaskClass(annotation) & RedbeamMaskClassArea;
}

static bool redbeamIsMaskAnnotation(const Okular::Annotation *annotation)
{
    return redbeamMaskClass(annotation) != 0;
}

static QPainterPath redbeamAnnotationPath(const Okular::Annotation *annotation, int scaledWidth, int scaledHeight, const QRect &scaledCrop)
{
    QPainterPath path;
    if (!annotation) {
        return path;
    }

    if (annotation->subType() == Okular::Annotation::ALine) {
        const auto *line = static_cast<const Okular::LineAnnotation *>(annotation);
        QList<Okular::NormalizedPoint> points = line->transformedLinePoints();
        if (points.isEmpty()) {
            points = line->linePoints();
        }
        if (!points.isEmpty()) {
            path.moveTo(points.first().x * scaledWidth - scaledCrop.left(), points.first().y * scaledHeight - scaledCrop.top());
            for (int i = 1; i < points.count(); ++i) {
                path.lineTo(points[i].x * scaledWidth - scaledCrop.left(), points[i].y * scaledHeight - scaledCrop.top());
            }
            path.closeSubpath();
        }
        if (path.isEmpty()) {
            const QRectF rect = annotation->transformedBoundingRectangle().geometry(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft());
            if (!rect.isEmpty()) {
                path.addRect(rect);
            }
        }
    } else if (annotation->subType() == Okular::Annotation::AGeom) {
        const QRectF rect = annotation->transformedBoundingRectangle().geometry(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft());
        const auto *geom = static_cast<const Okular::GeomAnnotation *>(annotation);
        if (geom->geometricalType() == Okular::GeomAnnotation::InscribedSquare) {
            path.addRect(rect);
        } else {
            path.addEllipse(rect);
        }
    }

    return path;
}

static QColor redbeamMaskFillColor(const Okular::Annotation *annotation)
{
    QColor color;
    if (annotation->subType() == Okular::Annotation::ALine) {
        const auto *line = static_cast<const Okular::LineAnnotation *>(annotation);
        color = line->lineInnerColor().isValid() ? line->lineInnerColor() : line->style().color();
    } else if (annotation->subType() == Okular::Annotation::AGeom) {
        const auto *geom = static_cast<const Okular::GeomAnnotation *>(annotation);
        color = geom->geometricalInnerColor().isValid() ? geom->geometricalInnerColor() : geom->style().color();
    } else {
        color = annotation->style().color();
    }
    if (!color.isValid()) {
        color = QColor(QStringLiteral("#007eee"));
    }
    color.setAlphaF(qBound(0.04, annotation->style().opacity(), 0.26));
    return color;
}

static QString redbeamAnnotationMeasurementLabel(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return QString();
    }
    QString contents = annotation->contents().simplified();
    if (!contents.startsWith(QStringLiteral("Redbeam "), Qt::CaseInsensitive) || !contents.contains(QLatin1Char(':'))) {
        return QString();
    }
    contents.remove(0, QStringLiteral("Redbeam ").size());
    return contents;
}

// Nudge a label box off any box already placed on this page. Coincident anchors are common
// and legitimate -- a cutout centred in its area has the same bounding-box centre as the area
// -- and without this an opaque label chip silently hides the one underneath it.
static QRectF redbeamResolveLabelCollision(const QRectF &preferred, const QPainterPath &path, const QList<QRectF> &placed)
{
    const auto collides = [&placed](const QRectF &candidate) {
        for (const QRectF &taken : placed) {
            if (candidate.intersects(taken)) {
                return true;
            }
        }
        return false;
    };

    if (!collides(preferred)) {
        return preferred;
    }

    // Ladder outwards from the anchor, preferring placements whose centre still lies inside
    // the shape so the label keeps reading as belonging to it.
    const double step = preferred.height() + 3.0;
    QRectF firstFree;
    bool haveFirstFree = false;
    for (int rung = 1; rung <= 12; ++rung) {
        for (const double direction : {-1.0, 1.0}) {
            const QRectF candidate = preferred.translated(0.0, direction * rung * step);
            if (collides(candidate)) {
                continue;
            }
            if (path.contains(candidate.center())) {
                return candidate;
            }
            if (!haveFirstFree) {
                firstFree = candidate;
                haveFirstFree = true;
            }
        }
    }
    return haveFirstFree ? firstFree : preferred;
}

static void redbeamDrawMeasurementLabel(QPainter *painter, const QPainterPath &path, const QString &label, QList<QRectF> *placedBoxes = nullptr)
{
    if (!painter || path.isEmpty() || label.isEmpty()) {
        return;
    }

    // A trailing warning sentinel means the area still needs a pattern
    // direction; render it as a small amber glyph instead of literal text.
    QString displayLabel = label;
    bool needsOrientation = false;
    if (displayLabel.endsWith(QStringLiteral(" ⚠"))) {
        needsOrientation = true;
        displayLabel.chop(2);
        displayLabel = displayLabel.trimmed();
    }

    const QPointF center = path.boundingRect().center();
    QFont labelFont = painter->font();
    labelFont.setBold(true);
    labelFont.setPointSizeF(qMax(7.0, labelFont.pointSizeF() > 0.0 ? labelFont.pointSizeF() * 0.88 : 8.0));

    painter->save();
    painter->setFont(labelFont);
    const QFontMetricsF metrics(labelFont);
    const QRectF textRect = metrics.boundingRect(displayLabel);
    const double glyphDiameter = needsOrientation ? metrics.height() * 0.82 : 0.0;
    const double glyphSlot = needsOrientation ? glyphDiameter + 4.0 : 0.0;
    QRectF box(center.x() - (textRect.width() + glyphSlot) / 2.0 - 5.0, center.y() - textRect.height() / 2.0 - 3.0, textRect.width() + glyphSlot + 10.0, textRect.height() + 6.0);
    if (placedBoxes) {
        box = redbeamResolveLabelCollision(box, path, *placedBoxes);
        placedBoxes->append(box);
    }
    QColor bg(Qt::white);
    bg.setAlphaF(0.78);
    QColor border(QStringLiteral("#1b5f9e"));
    border.setAlphaF(0.85);
    painter->setPen(QPen(border, 1.0));
    painter->setBrush(bg);
    painter->drawRoundedRect(box, 4.0, 4.0);
    if (needsOrientation) {
        const QRectF glyphRect(box.left() + 5.0, box.center().y() - glyphDiameter / 2.0, glyphDiameter, glyphDiameter);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(QStringLiteral("#F2B33D")));
        painter->drawEllipse(glyphRect);
        QFont glyphFont = labelFont;
        glyphFont.setPointSizeF(qMax(6.0, labelFont.pointSizeF() * 0.78));
        glyphFont.setBold(true);
        painter->setFont(glyphFont);
        painter->setPen(QColor(QStringLiteral("#3A2A00")));
        painter->drawText(glyphRect, Qt::AlignCenter, QStringLiteral("!"));
        painter->setFont(labelFont);
        painter->setPen(QColor(QStringLiteral("#12324a")));
        painter->drawText(box.adjusted(glyphSlot + 5.0, 0.0, -5.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, displayLabel);
    } else {
        painter->setPen(QColor(QStringLiteral("#12324a")));
        painter->drawText(box, Qt::AlignCenter, displayLabel);
    }
    painter->restore();
}

static QList<Okular::Annotation *> redbeamCombinedAnnotations(const QList<Okular::Annotation *> &bufferedAnnotations, const QList<Okular::Annotation *> &unbufferedAnnotations)
{
    QList<Okular::Annotation *> annotations = bufferedAnnotations;
    annotations.append(unbufferedAnnotations);
    return annotations;
}

// Geometry caching for the markup mask painting. Paths and the boolean ops
// (cutout union, per-area subtraction) are stable for a given zoom, crop, and
// annotation set, but the paint runs once per damaged rect — on a page with
// dozens of markups the rebuild cost dominated the whole paint. All of this
// runs on the UI thread only.
struct RedbeamPathCacheEntry {
    int scaledWidth = 0;
    int scaledHeight = 0;
    QRect scaledCrop;
    Okular::NormalizedRect boundary;
    QPainterPath path;
};

static bool redbeamSameNormalizedBoundary(const Okular::NormalizedRect &a, const Okular::NormalizedRect &b)
{
    return qAbs(a.left - b.left) < 1e-9 && qAbs(a.top - b.top) < 1e-9 && qAbs(a.right - b.right) < 1e-9 && qAbs(a.bottom - b.bottom) < 1e-9;
}

static QPainterPath redbeamCachedAnnotationPath(const Okular::Annotation *annotation, int scaledWidth, int scaledHeight, const QRect &scaledCrop)
{
    if (!annotation || annotation->uniqueName().isEmpty()) {
        return redbeamAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
    }
    static QHash<QString, RedbeamPathCacheEntry> cache;
    const QString uniqueName = annotation->uniqueName();
    const Okular::NormalizedRect boundary = annotation->transformedBoundingRectangle();
    const auto cached = cache.constFind(uniqueName);
    if (cached != cache.constEnd() && cached->scaledWidth == scaledWidth && cached->scaledHeight == scaledHeight && cached->scaledCrop == scaledCrop && redbeamSameNormalizedBoundary(cached->boundary, boundary)) {
        return cached->path;
    }
    if (cache.size() > 4096) {
        cache.clear();
    }
    const RedbeamPathCacheEntry entry{scaledWidth, scaledHeight, scaledCrop, boundary, redbeamAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop)};
    cache.insert(uniqueName, entry);
    return entry.path;
}

struct RedbeamMaskGeometryCache {
    QString signature;
    QPainterPath cutoutUnion;
    QHash<QString, QPainterPath> visibleAreaByName;
};

static QString redbeamMaskSignature(const QList<Okular::Annotation *> &annotations, int scaledWidth, int scaledHeight, const QRect &scaledCrop)
{
    QString signature;
    signature.reserve(64 + annotations.size() * 64);
    signature += QString::number(scaledWidth);
    signature += QLatin1Char('x');
    signature += QString::number(scaledHeight);
    signature += QLatin1Char('@');
    signature += QString::number(scaledCrop.x()) + QLatin1Char(',') + QString::number(scaledCrop.y()) + QLatin1Char(',') + QString::number(scaledCrop.width()) + QLatin1Char(',') + QString::number(scaledCrop.height());
    for (const Okular::Annotation *annotation : annotations) {
        if (!redbeamIsMaskAnnotation(annotation)) {
            continue;
        }
        const Okular::NormalizedRect boundary = annotation->transformedBoundingRectangle();
        signature += QLatin1Char('|');
        signature += annotation->uniqueName();
        signature += QString::number(boundary.left, 'g', 9) + QLatin1Char(':') + QString::number(boundary.top, 'g', 9) + QLatin1Char(':') + QString::number(boundary.right, 'g', 9) + QLatin1Char(':') + QString::number(boundary.bottom, 'g', 9);
    }
    return signature;
}

static RedbeamMaskGeometryCache &redbeamMaskGeometry(const QList<Okular::Annotation *> &annotations, int scaledWidth, int scaledHeight, const QRect &scaledCrop)
{
    static RedbeamMaskGeometryCache cache;
    const QString signature = redbeamMaskSignature(annotations, scaledWidth, scaledHeight, scaledCrop);
    if (cache.signature == signature) {
        return cache;
    }
    cache.signature = signature;
    cache.cutoutUnion = QPainterPath();
    cache.visibleAreaByName.clear();
    for (const Okular::Annotation *annotation : annotations) {
        if (redbeamIsCutoutAnnotation(annotation)) {
            cache.cutoutUnion = cache.cutoutUnion.united(redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop));
        }
    }
    for (const Okular::Annotation *annotation : annotations) {
        if (!redbeamIsAreaMaskAnnotation(annotation)) {
            continue;
        }
        const QPainterPath areaPath = redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
        if (areaPath.isEmpty()) {
            continue;
        }
        cache.visibleAreaByName.insert(annotation->uniqueName(), cache.cutoutUnion.isEmpty() ? areaPath : areaPath.subtracted(cache.cutoutUnion));
    }
    return cache;
}

static void redbeamDrawMaskAnnotations(QPainter *painter,
                                       const QList<Okular::Annotation *> &bufferedAnnotations,
                                       const QList<Okular::Annotation *> &unbufferedAnnotations,
                                       int scaledWidth,
                                       int scaledHeight,
                                       const QRect &scaledCrop)
{
    if (!painter) {
        return;
    }

    QList<Okular::Annotation *> annotations = redbeamCombinedAnnotations(bufferedAnnotations, unbufferedAnnotations);
    const RedbeamMaskGeometryCache &geometry = redbeamMaskGeometry(annotations, scaledWidth, scaledHeight, scaledCrop);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    for (const auto *annotation : std::as_const(annotations)) {
        if (!redbeamIsAreaMaskAnnotation(annotation)) {
            continue;
        }
        const QPainterPath areaPath = redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
        if (areaPath.isEmpty()) {
            continue;
        }
        const QPainterPath visibleArea = geometry.visibleAreaByName.value(annotation->uniqueName(), areaPath);
        painter->setPen(QPen(annotation->style().color().isValid() ? annotation->style().color() : QColor(QStringLiteral("#007eee")), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(redbeamMaskFillColor(annotation));
        painter->drawPath(visibleArea);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(areaPath);
    }

    for (const auto *annotation : std::as_const(annotations)) {
        if (!redbeamIsCutoutAnnotation(annotation)) {
            continue;
        }
        const QPainterPath path = redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
        if (path.isEmpty()) {
            continue;
        }
        QColor cutoutColor = annotation->style().color().isValid() ? annotation->style().color() : QColor(QStringLiteral("#ff6a00"));
        cutoutColor.setAlphaF(0.95);
        QPen cutoutPen(cutoutColor, 2, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin);
        cutoutPen.setDashPattern({6.0, 4.0});
        painter->setPen(cutoutPen);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(path);
    }

    // Measurement labels are drawn once, by redbeamDrawMaskAnnotationOutlines,
    // which runs after the layout overlays; drawing them here as well doubled
    // the font-metrics and collision work for pixels the second pass repaints.

    painter->restore();
}

static void redbeamDrawMaskAnnotationOutlines(QPainter *painter,
                                              const QList<Okular::Annotation *> &bufferedAnnotations,
                                              const QList<Okular::Annotation *> &unbufferedAnnotations,
                                              int scaledWidth,
                                              int scaledHeight,
                                              const QRect &scaledCrop)
{
    if (!painter) {
        return;
    }

    const QList<Okular::Annotation *> annotations = redbeamCombinedAnnotations(bufferedAnnotations, unbufferedAnnotations);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    for (const auto *annotation : std::as_const(annotations)) {
        if (!redbeamIsAreaMaskAnnotation(annotation)) {
            continue;
        }
        const QPainterPath areaPath = redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
        if (areaPath.isEmpty()) {
            continue;
        }
        QColor color = annotation->style().color().isValid() ? annotation->style().color() : QColor(QStringLiteral("#007eee"));
        color.setAlphaF(0.95);
        painter->setPen(QPen(color, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(areaPath);
    }

    for (const auto *annotation : std::as_const(annotations)) {
        if (!redbeamIsCutoutAnnotation(annotation)) {
            continue;
        }
        const QPainterPath path = redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
        if (path.isEmpty()) {
            continue;
        }
        QColor cutoutColor = annotation->style().color().isValid() ? annotation->style().color() : QColor(QStringLiteral("#ff6a00"));
        cutoutColor.setAlphaF(0.95);
        QPen cutoutPen(cutoutColor, 2, Qt::DashLine, Qt::SquareCap, Qt::MiterJoin);
        cutoutPen.setDashPattern({6.0, 4.0});
        painter->setPen(cutoutPen);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(path);
    }

    QList<QRectF> placedLabelBoxes;
    for (const auto *annotation : std::as_const(annotations)) {
        const QString label = redbeamAnnotationMeasurementLabel(annotation);
        if (label.isEmpty()) {
            continue;
        }
        const QPainterPath path = redbeamCachedAnnotationPath(annotation, scaledWidth, scaledHeight, scaledCrop);
        redbeamDrawMeasurementLabel(painter, path, label, &placedLabelBoxes);
    }

    painter->restore();
}

void PagePainter::paintPageOnPainter(QPainter *destPainter, const Okular::Page *page, Okular::DocumentObserver *observer, int flags, int scaledWidth, int scaledHeight, const QRect limits)
{
    paintCroppedPageOnPainter(destPainter, page, observer, flags, scaledWidth, scaledHeight, limits, Okular::NormalizedRect(0, 0, 1, 1), nullptr);
}

void PagePainter::paintCroppedPageOnPainter(QPainter *destPainter,
                                            const Okular::Page *page,
                                            Okular::DocumentObserver *observer,
                                            int flags,
                                            int scaledWidth,
                                            int scaledHeight,
                                            const QRect limits,
                                            const Okular::NormalizedRect &crop,
                                            Okular::NormalizedPoint *viewPortPoint)
{
    const qreal dpr = destPainter->device()->devicePixelRatioF();

    /* Calculate the cropped geometry of the page */
    const QRect scaledCrop = crop.geometry(scaledWidth, scaledHeight);

    /* variables prefixed with d are in the device pixels coordinate system, which translates to the rendered output - that means,
     * multiplied with the device pixel ratio of the target PaintDevice */
    const QRect dScaledCrop(QRectF(scaledCrop.x() * dpr, scaledCrop.y() * dpr, scaledCrop.width() * dpr, scaledCrop.height() * dpr).toAlignedRect());

    const int croppedWidth = scaledCrop.width();
    const int croppedHeight = scaledCrop.height();

    const int dScaledWidth = ceil(scaledWidth * dpr);
    const int dScaledHeight = ceil(scaledHeight * dpr);
    const QRect dLimits(QRectF(limits.x() * dpr, limits.y() * dpr, limits.width() * dpr, limits.height() * dpr).toAlignedRect());

    QColor paperColor = Qt::white;
    QColor backgroundColor = paperColor;
    if (Okular::SettingsCore::changeColors()) {
        switch (Okular::SettingsCore::renderMode()) {
        case Okular::SettingsCore::EnumRenderMode::Inverted:
        case Okular::SettingsCore::EnumRenderMode::InvertLightness:
        case Okular::SettingsCore::EnumRenderMode::InvertLuma:
        case Okular::SettingsCore::EnumRenderMode::InvertLumaSymmetric:
            backgroundColor = Qt::black;
            break;
        case Okular::SettingsCore::EnumRenderMode::Paper:
            paperColor = Okular::SettingsCore::paperColor();
            backgroundColor = paperColor;
            break;
        case Okular::SettingsCore::EnumRenderMode::Recolor:
            backgroundColor = Okular::Settings::recolorBackground();
            break;
        default:;
        }
    }
    destPainter->fillRect(limits, backgroundColor);

    const bool hasTilesManager = page->hasTilesManager(observer);
    QPixmap pixmap;

    if (!hasTilesManager) {
        /** 1 - RETRIEVE THE 'PAGE+ID' PIXMAP OR A SIMILAR 'PAGE' ONE **/
        if (const auto *p = page->_o_nearestPixmap(observer, dScaledWidth, dScaledHeight)) {
            pixmap = *p;
        }

        /** 1B - IF NO PIXMAP, DRAW EMPTY PAGE **/
        const double pixmapRescaleRatio = !pixmap.isNull() ? dScaledWidth / (double)pixmap.width() : -1;
        const long pixmapPixels = !pixmap.isNull() ? (long)pixmap.width() * (long)pixmap.height() : 0;
        if (pixmap.isNull() || pixmapRescaleRatio > 20.0 || pixmapRescaleRatio < 0.25 || (dScaledWidth > pixmap.width() && pixmapPixels > 60000000L)) {
            // draw something on the blank page: the okular icon or a cross (as a fallback)
            if (!busyPixmap()->isNull()) {
                busyPixmap->setDevicePixelRatio(dpr);
                destPainter->drawPixmap(QPoint(10, 10), *busyPixmap());
            } else {
                destPainter->setPen(Qt::gray);
                destPainter->drawLine(0, 0, croppedWidth - 1, croppedHeight - 1);
                destPainter->drawLine(0, croppedHeight - 1, croppedWidth - 1, 0);
            }
            return;
        }
    }

    // tiles manages and this pixmap are mutually exclusive (!= is the same as XOR)
    Q_ASSERT(hasTilesManager != !pixmap.isNull());

    /** 2 - FIND OUT WHAT TO PAINT (Flags + Configuration + Presence) **/
    const bool canDrawHighlights = (flags & Highlights) && !page->m_highlights.isEmpty();
    const bool canDrawTextSelection = (flags & TextSelection) && page->textSelection();
    const bool canDrawAnnotations = (flags & Annotations) && !page->m_annotations.isEmpty();
    const bool enhanceLinks = (flags & EnhanceLinks) && Okular::Settings::highlightLinks();
    const bool enhanceImages = (flags & EnhanceImages) && Okular::Settings::highlightImages();

    // vectors containing objects to draw
    // make this a qcolor, rect map, since we don't need
    // to know s_id here! we are only drawing this right?
    QList<QPair<QColor, Okular::NormalizedRect>> bufferedHighlights;
    QList<Okular::Annotation *> bufferedAnnotations;
    QList<Okular::Annotation *> unbufferedAnnotations;
    Okular::Annotation *boundingRectOnlyAnn = nullptr; // Paint the bounding rect of this annotation
    // fill up lists with visible annotation/highlight objects/text selections
    if (canDrawHighlights || canDrawTextSelection || canDrawAnnotations) {
        // precalc normalized 'limits rect' for intersection
        const double nXMin = ((double)limits.left() / scaledWidth) + crop.left;
        const double nXMax = ((double)limits.right() / scaledWidth) + crop.left;
        const double nYMin = ((double)limits.top() / scaledHeight) + crop.top;
        const double nYMax = ((double)limits.bottom() / scaledHeight) + crop.top;
        const Okular::NormalizedRect limitRect(nXMin, nYMin, nXMax, nYMax);
        // append all highlights inside limits to their list
        if (canDrawHighlights) {
            for (const Okular::HighlightAreaRect *highlight : std::as_const(page->m_highlights)) {
                for (const auto &rect : std::as_const(*highlight)) {
                    if (rect.intersects(limitRect)) {
                        bufferedHighlights.append(qMakePair(highlight->color, rect));
                    }
                }
            }
        }
        if (canDrawTextSelection) {
            const Okular::RegularAreaRect *textSelection = page->textSelection();
            for (const auto &rect : std::as_const(*textSelection)) {
                if (rect.intersects(limitRect)) {
                    bufferedHighlights.append(qMakePair(page->textSelectionColor(), rect));
                }
            }
        }
        // append annotations inside limits to the un/buffered list
        if (canDrawAnnotations) {
            for (Okular::Annotation *ann : std::as_const(page->m_annotations)) {
                const int annFlags = ann->flags();
                const Okular::NormalizedRect boundary = ann->transformedBoundingRectangle();

                if (annFlags & Okular::Annotation::Hidden) {
                    continue;
                }

                if ((annFlags & Okular::Annotation::ExternallyDrawn) && !redbeamIsMaskAnnotation(ann)) {
                    // ExternallyDrawn annots are never rendered by PagePainter.
                    // Just paint the boundingRect if the annot is moved or resized.
                    if (annFlags & (Okular::Annotation::BeingMoved | Okular::Annotation::BeingResized)) {
                        boundingRectOnlyAnn = ann;
                    }
                    continue;
                }

                bool intersects = boundary.intersects(limitRect);
                if (ann->subType() == Okular::Annotation::AText) {
                    Okular::TextAnnotation *ta = static_cast<Okular::TextAnnotation *>(ann);
                    if (ta->textType() == Okular::TextAnnotation::Linked) {
                        const Okular::NormalizedRect iconrect( //
                            boundary.left,
                            boundary.top,
                            boundary.left + TEXTANNOTATION_ICONSIZE / page->width(),
                            boundary.top + TEXTANNOTATION_ICONSIZE / page->height());
                        intersects = iconrect.intersects(limitRect);
                    }
                }
                if (intersects) {
                    const Okular::Annotation::SubType type = ann->subType();
                    if (redbeamIsMaskAnnotation(ann)) {
                        // REDBEAM masks are drawn as vector geometry by
                        // redbeamDrawMaskAnnotations(); both raster loops skip
                        // them. They still have to travel in one of the lists,
                        // but keeping them out of bufferedAnnotations avoids
                        // forcing the whole back-buffer image round-trip on
                        // every damaged rect of a page carrying a markup mask.
                        unbufferedAnnotations.append(ann);
                    } else if (type == Okular::Annotation::ALine || type == Okular::Annotation::AHighlight || type == Okular::Annotation::AInk /*|| (type == Annotation::AGeom && ann->style().opacity() < 0.99)*/) {
                        bufferedAnnotations.append(ann);
                    } else {
                        unbufferedAnnotations.append(ann);
                    }
                }
            }
        }
        // end of intersections checking
    }

    /** 3 - ENABLE BACKBUFFERING IF DIRECT IMAGE MANIPULATION IS NEEDED **/
    const bool bufferAccessibility = (flags & Accessibility) && Okular::SettingsCore::changeColors() && (Okular::SettingsCore::renderMode() != Okular::SettingsCore::EnumRenderMode::Paper);
    const bool useBackBuffer = bufferAccessibility || !bufferedHighlights.isEmpty() || !bufferedAnnotations.isEmpty() || viewPortPoint;
    QPixmap backPixmap; // order of declarations is important: ownedPainter should be destroyed before its pixmap
    std::unique_ptr<QPainter> ownedPainter;
    QPainter *mixedPainter = nullptr; // Will point to either a provided destPainter or the ownedPainter
    const QRect limitsInPixmap = limits.translated(scaledCrop.topLeft());
    const QRect dLimitsInPixmap = dLimits.translated(dScaledCrop.topLeft());

    // limits within full (scaled but uncropped) pixmap

    /** 4A -- REGULAR FLOW. PAINT PIXMAP NORMAL OR RESCALED USING GIVEN QPAINTER **/
    if (!useBackBuffer) {
        if (hasTilesManager) {
            const Okular::NormalizedRect normalizedLimits(limitsInPixmap, scaledWidth, scaledHeight);
            const QList<Okular::Tile> tiles = page->tilesAt(observer, normalizedLimits);
            for (const Okular::Tile &tile : tiles) {
                const QRectF tileRect = tile.rect().geometryF(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft());
                const QRect dTileRect = tile.rect().geometry(dScaledWidth, dScaledHeight).translated(-dScaledCrop.topLeft());
                const QRectF limitsInTile = QRectF(limits) & tileRect;
                const QRect dLimitsInTile = dLimits & dTileRect;

                if (!limitsInTile.isEmpty()) {
                    QPixmap *tilePixmap = tile.pixmap();

                    if (tilePixmap->width() == dTileRect.width() && tilePixmap->height() == dTileRect.height()) {
                        destPainter->drawPixmap(limitsInTile, *tilePixmap, dLimitsInTile.translated(-dTileRect.topLeft()));
                    } else {
                        destPainter->drawPixmap(tileRect, *tilePixmap, tilePixmap->rect());
                    }
                }
            }
        } else {
            destPainter->drawPixmap(limits, pixmap.scaled(dScaledWidth, dScaledHeight), dLimitsInPixmap);
        }

        // 4A.2. active painter is the one passed to this method
        mixedPainter = destPainter;
    }
    /** 4B -- BUFFERED FLOW. IMAGE PAINTING + OPERATIONS. QPAINTER OVER PIXMAP  **/
    else {
        // the image over which we are going to draw
        QImage backImage = QImage(dLimits.width(), dLimits.height(), QImage::Format_ARGB32_Premultiplied);
        backImage.setDevicePixelRatio(dpr);
        backImage.fill(paperColor);
        QPainter p(&backImage);

        if (hasTilesManager) {
            const Okular::NormalizedRect normalizedLimits(limitsInPixmap, scaledWidth, scaledHeight);
            const QList<Okular::Tile> tiles = page->tilesAt(observer, normalizedLimits);
            for (const Okular::Tile &tile : tiles) {
                const QRectF tileRect = tile.rect().geometryF(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft());
                const QRect dTileRect = tile.rect().geometry(dScaledWidth, dScaledHeight).translated(-dScaledCrop.topLeft());
                const QRectF limitsInTile = QRectF(limits) & tileRect;
                const QRect dLimitsInTile = dLimits & dTileRect;

                if (!limitsInTile.isEmpty()) {
                    QPixmap *tilePixmap = tile.pixmap();

                    if (tilePixmap->width() == dTileRect.width() && tilePixmap->height() == dTileRect.height()) {
                        p.drawPixmap(limitsInTile.translated(-limits.topLeft()), *tilePixmap, dLimitsInTile.translated(-dTileRect.topLeft()));
                    } else {
                        const double xScale = tilePixmap->width() / (double)dTileRect.width();
                        const double yScale = tilePixmap->height() / (double)dTileRect.height();
                        const QTransform transform(xScale, 0, 0, yScale, 0, 0);
                        p.drawPixmap(limitsInTile.translated(-limits.topLeft()), *tilePixmap, transform.mapRect(dLimitsInTile).translated(-transform.mapRect(dTileRect).topLeft()));
                    }
                }
            }
        } else {
            // 4B.1. draw the page pixmap: normal or scaled

            p.drawPixmap(QRectF(0, 0, limits.width(), limits.height()), pixmap.scaled(dScaledWidth, dScaledHeight), dLimitsInPixmap);
        }

        p.end();

        // 4B.2. modify pixmap following accessibility settings
        if (bufferAccessibility) {
            switch (Okular::SettingsCore::renderMode()) {
            case Okular::SettingsCore::EnumRenderMode::Inverted:
                // Invert image pixels using QImage internal function
                backImage.invertPixels(QImage::InvertRgb);
                break;
            case Okular::SettingsCore::EnumRenderMode::Recolor:
                recolor(&backImage, Okular::Settings::recolorForeground(), Okular::Settings::recolorBackground());
                break;
            case Okular::SettingsCore::EnumRenderMode::BlackWhite:
                blackWhite(&backImage, Okular::Settings::bWContrast(), Okular::Settings::bWThreshold());
                break;
            case Okular::SettingsCore::EnumRenderMode::InvertLightness:
                invertLightness(&backImage);
                break;
            case Okular::SettingsCore::EnumRenderMode::InvertLuma:
                invertLuma(&backImage, 0.2126, 0.7152, 0.0722); // sRGB / Rec. 709 luma coefficients
                break;
            case Okular::SettingsCore::EnumRenderMode::InvertLumaSymmetric:
                invertLuma(&backImage, 0.3333, 0.3334, 0.3333); // Symmetric coefficients, to keep colors saturated.
                break;
            case Okular::SettingsCore::EnumRenderMode::HueShiftPositive:
                hueShiftPositive(&backImage);
                break;
            case Okular::SettingsCore::EnumRenderMode::HueShiftNegative:
                hueShiftNegative(&backImage);
                break;
            }
        }

        // 4B.3. highlight rects in page
        // draw highlights that are inside the 'limits' paint region
        for (const auto &highlight : std::as_const(bufferedHighlights)) {
            // CompositionMode_Multiply still looks good on white bg so
            // change nothing if render colors are not changed
            QPainter::CompositionMode compMode = QPainter::CompositionMode_Multiply;
            QColor frameColor = highlight.first.darker(150);
            if (Okular::SettingsCore::changeColors()) {
                switch (Okular::SettingsCore::renderMode()) {
                case Okular::SettingsCore::EnumRenderMode::Paper:
                    compMode = QPainter::CompositionMode_Difference;
                    break;
                case Okular::SettingsCore::EnumRenderMode::Inverted: // fall through
                case Okular::SettingsCore::EnumRenderMode::Recolor:
                    // CompositionMode_Multiply makes highlights invisible when background
                    // color is close to dark
                    compMode = QPainter::CompositionMode_Difference;
                    frameColor.setRgb((frameColor.red() - 255) * -1, (frameColor.green() - 255) * -1, (frameColor.blue() - 255) * -1);
                    break;
                }
            }

            const Okular::NormalizedRect &r = highlight.second;
            // find out the rect to highlight on pixmap
            QRect highlightRect = r.geometry(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft()).intersected(limits);
            highlightRect.translate(-limits.left(), -limits.top());

            const QColor highlightColor = highlight.first;
            QPainter painter(&backImage);
            painter.setCompositionMode(compMode);
            painter.fillRect(highlightRect, highlightColor);

            const QRect frameRect = r.geometry(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft()).translated(-limits.left(), -limits.top());
            painter.setPen(frameColor);
            painter.drawRect(frameRect);
        }

        // 4B.4. paint annotations [COMPOSITED ONES]
        // Albert: This is quite "heavy" but all the backImage that reach here are QImage::Format_ARGB32_Premultiplied
        // and have to be so that the QPainter::CompositionMode_Multiply works
        // we could also put a
        // backImage = backImage.convertToFormat(QImage::Format_ARGB32_Premultiplied)
        // that would be almost a noop, but we'll leave the assert for now
        Q_ASSERT(backImage.format() == QImage::Format_ARGB32_Premultiplied);
        // precalc constants for normalizing [0,1] page coordinates into normalized [0,1] limit rect coordinates
        const double pageScale = (double)croppedWidth / page->width();
        const double xOffset = (double)limits.left() / (double)scaledWidth + crop.left;
        const double xScale = (double)scaledWidth / (double)limits.width();
        const double yOffset = (double)limits.top() / (double)scaledHeight + crop.top;
        const double yScale = (double)scaledHeight / (double)limits.height();

        // paint all buffered annotations in the page
        for (Okular::Annotation *a : std::as_const(bufferedAnnotations)) {
            if (redbeamIsMaskAnnotation(a)) {
                continue;
            }
            const Okular::Annotation::SubType type = a->subType();
            QColor acolor = a->style().color();
            if (!acolor.isValid()) {
                acolor = Qt::yellow;
            }
            acolor.setAlphaF(a->style().opacity());

            // draw LineAnnotation MISSING: caption, dash pattern, endings for multipoint lines
            if (type == Okular::Annotation::ALine) {
                const LineAnnotPainter linepainter {static_cast<Okular::LineAnnotation *>(a), {page->width(), page->height()}, pageScale, {xScale, 0., 0., yScale, -xOffset * xScale, -yOffset * yScale}};
                linepainter.draw(backImage);
            }
            // draw HighlightAnnotation MISSING: under/strike width, feather, capping
            else if (type == Okular::Annotation::AHighlight) {
                // get the annotation
                const Okular::HighlightAnnotation *ha = static_cast<Okular::HighlightAnnotation *>(a);
                const Okular::HighlightAnnotation::HighlightType hlType = ha->highlightType();

                // draw each quad of the annotation
                const int quads = ha->highlightQuads().size();
                for (int q = 0; q < quads; q++) {
                    NormalizedPath path;
                    const Okular::HighlightAnnotation::Quad &quad = ha->highlightQuads()[q];
                    // normalize page point to image
                    for (int i = 0; i < 4; i++) {
                        const Okular::NormalizedPoint point( //
                            (quad.transformedPoint(i).x - xOffset) * xScale,
                            (quad.transformedPoint(i).y - yOffset) * yScale);
                        path.append(point);
                    }
                    // draw the normalized path into image
                    switch (hlType) {
                    // highlight the whole rect
                    case Okular::HighlightAnnotation::Highlight:
                        drawShapeOnImage(backImage, path, true, Qt::NoPen, acolor, pageScale, Multiply);
                        break;
                    // highlight the bottom part of the rect
                    case Okular::HighlightAnnotation::Squiggly:
                        path[3].x = (path[0].x + path[3].x) / 2.0;
                        path[3].y = (path[0].y + path[3].y) / 2.0;
                        path[2].x = (path[1].x + path[2].x) / 2.0;
                        path[2].y = (path[1].y + path[2].y) / 2.0;
                        drawShapeOnImage(backImage, path, true, Qt::NoPen, acolor, pageScale, Multiply);
                        break;
                    // make a line at 3/4 of the height
                    case Okular::HighlightAnnotation::Underline:
                        path[0].x = (3 * path[0].x + path[3].x) / 4.0;
                        path[0].y = (3 * path[0].y + path[3].y) / 4.0;
                        path[1].x = (3 * path[1].x + path[2].x) / 4.0;
                        path[1].y = (3 * path[1].y + path[2].y) / 4.0;
                        path.pop_back();
                        path.pop_back();
                        drawShapeOnImage(backImage, path, false, QPen(acolor, 2), QBrush(), pageScale);
                        break;
                    // make a line at 1/2 of the height
                    case Okular::HighlightAnnotation::StrikeOut:
                        path[0].x = (path[0].x + path[3].x) / 2.0;
                        path[0].y = (path[0].y + path[3].y) / 2.0;
                        path[1].x = (path[1].x + path[2].x) / 2.0;
                        path[1].y = (path[1].y + path[2].y) / 2.0;
                        path.pop_back();
                        path.pop_back();
                        drawShapeOnImage(backImage, path, false, QPen(acolor, 2), QBrush(), pageScale);
                        break;
                    }
                }
            }
            // draw InkAnnotation MISSING:invar width, PENTRACER
            else if (type == Okular::Annotation::AInk) {
                // get the annotation
                Okular::InkAnnotation *ia = static_cast<Okular::InkAnnotation *>(a);

                // draw each ink path
                const QList<QList<Okular::NormalizedPoint>> transformedInkPaths = ia->transformedInkPaths();

                const QPen inkPen = buildPen(a, a->style().width(), acolor);

                for (const QList<Okular::NormalizedPoint> &inkPath : transformedInkPaths) {
                    // normalize page point to image
                    NormalizedPath path;
                    for (const Okular::NormalizedPoint &inkPoint : inkPath) {
                        const Okular::NormalizedPoint point( //
                            (inkPoint.x - xOffset) * xScale,
                            (inkPoint.y - yOffset) * yScale);
                        path.append(point);
                    }
                    // draw the normalized path into image
                    drawShapeOnImage(backImage, path, false, inkPen, QBrush(), pageScale);
                }
            }
        } // end current annotation drawing
        if (viewPortPoint) {
            QPainter painter(&backImage);
            painter.translate(-limits.left(), -limits.top());
            painter.setPen(QApplication::palette().color(QPalette::Active, QPalette::Highlight));
            painter.drawLine(0, viewPortPoint->y * scaledHeight + 1, scaledWidth - 1, viewPortPoint->y * scaledHeight + 1);
            // ROTATION CURRENTLY NOT IMPLEMENTED
            /*
            if( page->rotation() == Okular::Rotation0)
            {

            }
            else if(page->rotation() == Okular::Rotation270)
            {
                painter.drawLine( viewPortPoint->y * scaledHeight + 1, 0, viewPortPoint->y * scaledHeight + 1, scaledWidth - 1);
            }
            else if(page->rotation() == Okular::Rotation180)
            {
                painter.drawLine( 0, (1.0 - viewPortPoint->y) * scaledHeight - 1, scaledWidth - 1, (1.0 - viewPortPoint->y) * scaledHeight - 1 );
            }
            else if(page->rotation() == Okular::Rotation90) // not right, rotation clock-wise
            {
                painter.drawLine( scaledWidth - (viewPortPoint->y * scaledHeight + 1), 0, scaledWidth - (viewPortPoint->y * scaledHeight + 1), scaledWidth - 1);
            }
            */
        }

        // 4B.5. create the back pixmap converting from the local image
        backPixmap = QPixmap::fromImage(backImage);
        backPixmap.setDevicePixelRatio(dpr);

        // 4B.6. create a painter over the pixmap and set it as the active one
        ownedPainter = std::make_unique<QPainter>(&backPixmap);
        mixedPainter = ownedPainter.get();
        mixedPainter->translate(-limits.left(), -limits.top());
    }

    /** 5 -- MIXED FLOW. Draw ANNOTATIONS [OPAQUE ONES] on ACTIVE PAINTER  **/
    // iterate over annotations and paint AText, AGeom, AStamp
    for (Okular::Annotation *a : std::as_const(unbufferedAnnotations)) {
        if (redbeamIsMaskAnnotation(a)) {
            continue;
        }
        // honor opacity settings on supported types
        const float opacity = a->style().color().alphaF() * a->style().opacity();
        // skip the annotation drawing if all the annotation is fully
        // transparent, but not with text annotations
        if (opacity <= 0 && a->subType() != Okular::Annotation::AText) {
            continue;
        }

        QColor acolor = a->style().color();
        if (!acolor.isValid()) {
            acolor = Qt::yellow;
        }
        acolor.setAlphaF(opacity);

        // Annotation boundary in destPainter coordinates:
        const QRect annotBoundary = a->transformedBoundingRectangle().geometry(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft());
        const QRect annotRect = annotBoundary.intersected(limits);
        // Visible portion of the annotation at annotBoundary size:
        const QRect innerRect = annotRect.translated(-annotBoundary.topLeft());
        const QRectF dInnerRect(innerRect.x() * dpr, innerRect.y() * dpr, innerRect.width() * dpr, innerRect.height() * dpr);

        const Okular::Annotation::SubType type = a->subType();

        // draw TextAnnotation
        if (type == Okular::Annotation::AText) {
            Okular::TextAnnotation *text = static_cast<Okular::TextAnnotation *>(a);
            if (text->textType() == Okular::TextAnnotation::InPlace) {
                QImage image(annotBoundary.size(), QImage::Format_ARGB32);
                image.fill(acolor.rgba());
                QPainter painter(&image);
                painter.setFont(text->textFont());
                painter.setPen(text->textColor());
                const Qt::AlignmentFlag hAlign = (text->inplaceAlignment() == 1 ? Qt::AlignHCenter : (text->inplaceAlignment() == 2 ? Qt::AlignRight : Qt::AlignLeft));
                const double invXScale = (double)page->width() / scaledWidth;
                const double invYScale = (double)page->height() / scaledHeight;
                const double borderWidth = text->style().width();
                painter.scale(1 / invXScale, 1 / invYScale);
                painter.drawText(borderWidth * invXScale, borderWidth * invYScale, (image.width() - 2 * borderWidth) * invXScale, (image.height() - 2 * borderWidth) * invYScale, Qt::AlignTop | hAlign | Qt::TextWordWrap, text->contents());
                painter.resetTransform();
                // Required as asking for a zero width pen results
                // in a default width pen (1.0) being created
                if (borderWidth != 0) {
                    QColor borderColor = a->uniqueName().startsWith(QStringLiteral("redbeam-markup-callout")) && a->style().color().isValid() ? a->style().color() : QColor(Qt::black);
                    borderColor.setAlpha(255);
                    QPen pen(borderColor, borderWidth);
                    painter.setPen(pen);
                    painter.drawRect(0, 0, image.width() - 1, image.height() - 1);
                }
                painter.end();

                mixedPainter->drawImage(annotBoundary.topLeft(), image);
            } else if (text->textType() == Okular::TextAnnotation::Linked) {
                // get pixmap, colorize and alpha-blend it
                QPixmap iconPixmap = QIcon::fromTheme(text->textIcon().toLower()).pixmap(32);

                QPixmap scaledCroppedPixmap = iconPixmap.scaled(TEXTANNOTATION_ICONSIZE * dpr, TEXTANNOTATION_ICONSIZE * dpr).copy(dInnerRect.toAlignedRect());
                scaledCroppedPixmap.setDevicePixelRatio(dpr);
                QImage scaledCroppedImage = scaledCroppedPixmap.toImage();

                // if the annotation color is valid (ie it was set), then
                // use it to colorize the icon, otherwise the icon will be
                // "gray"
                if (a->style().color().isValid()) {
                    GuiUtils::colorizeImage(scaledCroppedImage, a->style().color(), opacity);
                }
                iconPixmap = QPixmap::fromImage(scaledCroppedImage);

                // draw the mangled image to painter
                mixedPainter->drawPixmap(annotRect.topLeft(), iconPixmap);
            }

        }
        // draw StampAnnotation
        else if (type == Okular::Annotation::AStamp) {
            Okular::StampAnnotation *stamp = static_cast<Okular::StampAnnotation *>(a);

            // get pixmap and alpha blend it if needed
            const QPixmap stampPixmap = Okular::AnnotationUtils::loadStamp(stamp->stampIconName(), annotBoundary.size() * dpr);
            if (!stampPixmap.isNull()) // should never happen but can happen on huge sizes
            {
                // Draw pixmap with opacity:
                mixedPainter->save();
                mixedPainter->setOpacity(mixedPainter->opacity() * opacity / 255.0);

                mixedPainter->drawPixmap(annotRect.topLeft(), stampPixmap.scaled(annotBoundary.width() * dpr, annotBoundary.height() * dpr), dInnerRect.toAlignedRect());

                mixedPainter->restore();
            }
        }
        // draw GeomAnnotation
        else if (type == Okular::Annotation::AGeom) {
            Okular::GeomAnnotation *geom = static_cast<Okular::GeomAnnotation *>(a);
            // check whether there's anything to draw
            if (geom->style().width() || geom->geometricalInnerColor().isValid()) {
                mixedPainter->save();
                const double width = geom->style().width() * Okular::Utils::realDpi(nullptr).width() / (72.0 * 2.0) * scaledWidth / page->width();
                QRectF r(.0, .0, annotBoundary.width(), annotBoundary.height());
                r.adjust(width, width, -width, -width);
                r.translate(annotBoundary.topLeft());
                if (geom->geometricalInnerColor().isValid()) {
                    r.adjust(width, width, -width, -width);
                    const QColor color = geom->geometricalInnerColor();
                    mixedPainter->setPen(Qt::NoPen);
                    if (redbeamIsCutoutAnnotation(geom)) {
                        QColor hatchColor(color.red(), color.green(), color.blue(), std::max(72, int(opacity / 2)));
                        mixedPainter->setBrush(QBrush(hatchColor, Qt::BDiagPattern));
                    } else {
                        mixedPainter->setBrush(QColor(color.red(), color.green(), color.blue(), opacity));
                    }
                    if (geom->geometricalType() == Okular::GeomAnnotation::InscribedSquare) {
                        mixedPainter->drawRect(r);
                    } else {
                        mixedPainter->drawEllipse(r);
                    }
                    r.adjust(-width, -width, width, width);
                }
                if (geom->style().width()) // need to check the original size here..
                {
                    mixedPainter->setPen(buildPen(a, width * 2, acolor));
                    mixedPainter->setBrush(Qt::NoBrush);
                    if (geom->geometricalType() == Okular::GeomAnnotation::InscribedSquare) {
                        mixedPainter->drawRect(r);
                    } else {
                        mixedPainter->drawEllipse(r);
                    }
                }
                mixedPainter->restore();
            }
        }

        // draw extents rectangle
        if (Okular::Settings::debugDrawAnnotationRect()) {
            mixedPainter->setPen(a->style().color());
            mixedPainter->drawRect(annotBoundary);
        }
    }

    {
        RB_PERF_SCOPE("pagepainter.redbeamOverlays", 4);
        redbeamDrawMaskAnnotations(mixedPainter, bufferedAnnotations, unbufferedAnnotations, scaledWidth, scaledHeight, scaledCrop);
        RedbeamOverlayManager::paint(mixedPainter, page, scaledWidth, scaledHeight, scaledCrop, limits);
        redbeamDrawMaskAnnotationOutlines(mixedPainter, bufferedAnnotations, unbufferedAnnotations, scaledWidth, scaledHeight, scaledCrop);
    }

    if (boundingRectOnlyAnn) {
        const QRect annotBoundary = boundingRectOnlyAnn->transformedBoundingRectangle().geometry(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft());
        mixedPainter->setPen(Qt::DashLine);
        mixedPainter->drawRect(annotBoundary);
    }

    /** 6 -- MIXED FLOW. Draw LINKS+IMAGES BORDER on ACTIVE PAINTER  **/
    if (enhanceLinks || enhanceImages) {
        mixedPainter->save();
        mixedPainter->scale(scaledWidth, scaledHeight);
        mixedPainter->translate(-crop.left, -crop.top);

        const QColor normalColor = QApplication::palette().color(QPalette::Active, QPalette::Highlight);
        // enlarging limits for intersection is like growing the 'rectGeometry' below
        const QRect limitsEnlarged = limits.adjusted(-2, -2, 2, 2);
        // draw rects that are inside the 'limits' paint region as opaque rects
        for (Okular::ObjectRect *rect : std::as_const(page->m_rects)) {
            if ((enhanceLinks && rect->objectType() == Okular::ObjectRect::Action) || (enhanceImages && rect->objectType() == Okular::ObjectRect::Image)) {
                if (limitsEnlarged.intersects(rect->boundingRect(scaledWidth, scaledHeight).translated(-scaledCrop.topLeft()))) {
                    mixedPainter->strokePath(rect->region(), QPen(normalColor, 0));
                }
            }
        }
        mixedPainter->restore();
    }

    /** 7 -- BUFFERED FLOW. Copy BACKPIXMAP on DESTINATION PAINTER **/
    if (useBackBuffer) {
        destPainter->drawPixmap(limits.left(), limits.top(), backPixmap);
    }
}

void PagePainter::recolor(QImage *image, const QColor &foreground, const QColor &background)
{
    if (image->format() != QImage::Format_ARGB32_Premultiplied) {
        qCWarning(OkularUiDebug) << "Wrong image format! Converting...";
        *image = image->convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    Q_ASSERT(image->format() == QImage::Format_ARGB32_Premultiplied);

    const float scaleRed = background.redF() - foreground.redF();
    const float scaleGreen = background.greenF() - foreground.greenF();
    const float scaleBlue = background.blueF() - foreground.blueF();

    const int foreground_red = foreground.red();
    const int foreground_green = foreground.green();
    const int foreground_blue = foreground.blue();

    QRgb *data = reinterpret_cast<QRgb *>(image->bits());
    const int pixels = image->width() * image->height();

    for (int i = 0; i < pixels; ++i) {
        const int lightness = qGray(data[i]);

        const float r = scaleRed * lightness + foreground_red;
        const float g = scaleGreen * lightness + foreground_green;
        const float b = scaleBlue * lightness + foreground_blue;

        const unsigned a = qAlpha(data[i]);
        data[i] = qRgba(r, g, b, a);
    }
}

void PagePainter::blackWhite(QImage *image, int contrast, int threshold)
{
    unsigned int *data = reinterpret_cast<unsigned int *>(image->bits());
    int con = contrast;
    int thr = 255 - threshold;

    int pixels = image->width() * image->height();
    for (int i = 0; i < pixels; ++i) {
        // Piecewise linear function of val, through (0, 0), (thr, 128), (255, 255)
        int val = qGray(data[i]);
        if (val > thr) {
            val = 128 + (127 * (val - thr)) / (255 - thr);
        } else if (val < thr) {
            val = (128 * val) / thr;
        }

        // Linear contrast stretching through (thr, thr)
        if (con > 2) {
            val = thr + (val - thr) * con / 2;
            val = qBound(0, val, 255);
        }

        const unsigned a = qAlpha(data[i]);
        data[i] = qRgba(val, val, val, a);
    }
}

void PagePainter::invertLightness(QImage *image)
{
    if (image->format() != QImage::Format_ARGB32_Premultiplied) {
        qCWarning(OkularUiDebug) << "Wrong image format! Converting...";
        *image = image->convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    Q_ASSERT(image->format() == QImage::Format_ARGB32_Premultiplied);

    QRgb *data = reinterpret_cast<QRgb *>(image->bits());
    int pixels = image->width() * image->height();
    for (int i = 0; i < pixels; ++i) {
        // Invert lightness of the pixel using the cylindric HSL color model.
        // Algorithm is based on https://en.wikipedia.org/wiki/HSL_and_HSV#HSL_to_RGB (2019-03-17).
        // Important simplifications are that inverting lightness does not change chroma and hue.
        // This means the sector (of the chroma/hue plane) is not changed,
        // so we can use a linear calculation after determining the sector using qMin() and qMax().
        uchar R = qRed(data[i]);
        uchar G = qGreen(data[i]);
        uchar B = qBlue(data[i]);

        // Get only the needed HSL components. These are chroma C and the common component m.
        // Get common component m
        uchar m = qMin(R, qMin(G, B));
        // Remove m from color components
        R -= m;
        G -= m;
        B -= m;
        // Get chroma C
        uchar C = qMax(R, qMax(G, B));

        // Get common component m' after inverting lightness L.
        // Hint: Lightness L = m + C / 2; L' = 255 - L = 255 - (m + C / 2) => m' = 255 - C - m
        uchar m_ = 255 - C - m;

        // Add m' to color components
        R += m_;
        G += m_;
        B += m_;

        // Save new color
        const unsigned A = qAlpha(data[i]);
        data[i] = qRgba(R, G, B, A);
    }
}

void PagePainter::invertLuma(QImage *image, float Y_R, float Y_G, float Y_B)
{
    if (image->format() != QImage::Format_ARGB32_Premultiplied) {
        qCWarning(OkularUiDebug) << "Wrong image format! Converting...";
        *image = image->convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    Q_ASSERT(image->format() == QImage::Format_ARGB32_Premultiplied);

    QRgb *data = reinterpret_cast<QRgb *>(image->bits());
    int pixels = image->width() * image->height();
    for (int i = 0; i < pixels; ++i) {
        uchar R = qRed(data[i]);
        uchar G = qGreen(data[i]);
        uchar B = qBlue(data[i]);

        invertLumaPixel(R, G, B, Y_R, Y_G, Y_B);

        // Save new color
        const unsigned A = qAlpha(data[i]);
        data[i] = qRgba(R, G, B, A);
    }
}

void PagePainter::invertLumaPixel(uchar &R, uchar &G, uchar &B, float Y_R, float Y_G, float Y_B)
{
    // Invert luma of the pixel using the bicone HCY color model, stretched to cylindric HSY.
    // Algorithm is based on https://en.wikipedia.org/wiki/HSL_and_HSV#Luma,_chroma_and_hue_to_RGB (2019-03-19).
    // For an illustration see https://experilous.com/1/product/make-it-colorful/ (2019-03-19).

    // Special case: The algorithm does not work when hue is undefined.
    if (R == G && G == B) {
        R = 255 - R;
        G = 255 - G;
        B = 255 - B;
        return;
    }

    // Get input and output luma Y, Y_inv in range 0..255
    float Y = R * Y_R + G * Y_G + B * Y_B;
    float Y_inv = 255 - Y;

    // Get common component m and remove from color components.
    // This moves us to the bottom faces of the HCY bicone, i. e. we get C and X in R, G, B.
    uint_fast8_t m = qMin(R, qMin(G, B));
    R -= m;
    G -= m;
    B -= m;

    // We operate in a hue plane of the luma/chroma/hue bicone.
    // The hue plane is a triangle.
    // This bicone is distorted, so we can not simply mirror the triangle.
    // We need to stretch it to a luma/saturation rectangle, so we need to stretch chroma C and the proportional X.

    // First, we need to calculate luma Y_full_C for the outer corner of the triangle.
    // Then we can interpolate the max chroma C_max, C_inv_max for our luma Y, Y_inv.
    // Then we calculate C_inv and X_inv by scaling them by the ratio of C_max and C_inv_max.

    // Calculate luma Y_full_C (in range equivalent to gray 0..255) for chroma = 1 at this hue.
    // Piecewise linear, with the corners of the bicone at the sum of one or two luma coefficients.
    float Y_full_C;
    if (R >= B && B >= G) {
        Y_full_C = 255 * Y_R + 255 * Y_B * B / R;
    } else if (R >= G && G >= B) {
        Y_full_C = 255 * Y_R + 255 * Y_G * G / R;
    } else if (G >= R && R >= B) {
        Y_full_C = 255 * Y_G + 255 * Y_R * R / G;
    } else if (G >= B && B >= R) {
        Y_full_C = 255 * Y_G + 255 * Y_B * B / G;
    } else if (B >= G && G >= R) {
        Y_full_C = 255 * Y_B + 255 * Y_G * G / B;
    } else {
        Y_full_C = 255 * Y_B + 255 * Y_R * R / B;
    }

    // Calculate C_max, C_inv_max, to scale C and X.
    float C_max, C_inv_max;
    if (Y >= Y_full_C) {
        C_max = Y_inv / (255 - Y_full_C);
    } else {
        C_max = Y / Y_full_C;
    }
    if (Y_inv >= Y_full_C) {
        C_inv_max = Y / (255 - Y_full_C);
    } else {
        C_inv_max = Y_inv / Y_full_C;
    }

    // Scale C and X. C and X already lie in R, G, B.
    float C_scale = C_inv_max / C_max;
    float R_ = R * C_scale;
    float G_ = G * C_scale;
    float B_ = B * C_scale;

    // Calculate missing luma (in range 0..255), to get common component m_inv
    float m_inv = Y_inv - (Y_R * R_ + Y_G * G_ + Y_B * B_);

    // Add m_inv to color components
    R_ += m_inv;
    G_ += m_inv;
    B_ += m_inv;

    // Return colors rounded
    R = R_ + 0.5;
    G = G_ + 0.5;
    B = B_ + 0.5;
}

void PagePainter::hueShiftPositive(QImage *image)
{
    if (image->format() != QImage::Format_ARGB32_Premultiplied) {
        qCWarning(OkularUiDebug) << "Wrong image format! Converting...";
        *image = image->convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    Q_ASSERT(image->format() == QImage::Format_ARGB32_Premultiplied);

    QRgb *data = reinterpret_cast<QRgb *>(image->bits());
    int pixels = image->width() * image->height();
    for (int i = 0; i < pixels; ++i) {
        uchar R = qRed(data[i]);
        uchar G = qGreen(data[i]);
        uchar B = qBlue(data[i]);

        // Save new color
        const unsigned A = qAlpha(data[i]);
        data[i] = qRgba(B, R, G, A);
    }
}

void PagePainter::hueShiftNegative(QImage *image)
{
    if (image->format() != QImage::Format_ARGB32_Premultiplied) {
        qCWarning(OkularUiDebug) << "Wrong image format! Converting...";
        *image = image->convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    Q_ASSERT(image->format() == QImage::Format_ARGB32_Premultiplied);

    QRgb *data = reinterpret_cast<QRgb *>(image->bits());
    int pixels = image->width() * image->height();
    for (int i = 0; i < pixels; ++i) {
        uchar R = qRed(data[i]);
        uchar G = qGreen(data[i]);
        uchar B = qBlue(data[i]);

        // Save new color
        const unsigned A = qAlpha(data[i]);
        data[i] = qRgba(G, B, R, A);
    }
}

void PagePainter::drawShapeOnImage(QImage &image, const NormalizedPath &normPath, bool closeShape, const QPen &pen, const QBrush &brush, double penWidthMultiplier, RasterOperation op
                                   // float antiAliasRadius
)
{
    // safety checks
    int pointsNumber = normPath.size();
    if (pointsNumber < 2) {
        return;
    }

    const double dpr = image.devicePixelRatio();
    const double fImageWidth = image.width() / dpr;
    const double fImageHeight = image.height() / dpr;

    // stroke outline
    double penWidth = (double)pen.width() * penWidthMultiplier;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen2 = pen;
    pen2.setWidthF(penWidth);
    painter.setPen(pen2);
    painter.setBrush(brush);

    if (op == Multiply) {
        painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    }

    if (brush.style() == Qt::NoBrush) {
        // create a polygon
        QPolygonF poly(closeShape ? pointsNumber + 1 : pointsNumber);
        for (int i = 0; i < pointsNumber; ++i) {
            poly[i] = QPointF(normPath[i].x * fImageWidth, normPath[i].y * fImageHeight);
        }
        if (closeShape) {
            poly[pointsNumber] = poly[0];
        }

        painter.drawPolyline(poly);
    } else {
        // create a 'path'
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);

        path.moveTo(normPath[0].x * fImageWidth, normPath[0].y * fImageHeight);
        for (int i = 1; i < pointsNumber; i++) {
            path.lineTo(normPath[i].x * fImageWidth, normPath[i].y * fImageHeight);
        }
        if (closeShape) {
            path.closeSubpath();
        }

        painter.drawPath(path);
    }
}

void PagePainter::drawEllipseOnImage(QImage &image, const NormalizedPath &rect, const QPen &pen, const QBrush &brush, double penWidthMultiplier, RasterOperation op)
{
    const double dpr = image.devicePixelRatio();
    const double fImageWidth = image.width() / dpr;
    const double fImageHeight = image.height() / dpr;

    // stroke outline
    const double penWidth = (double)pen.width() * penWidthMultiplier;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen2 = pen;
    pen2.setWidthF(penWidth);
    painter.setPen(pen2);
    painter.setBrush(brush);

    if (op == Multiply) {
        painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    }

    const QPointF &topLeft {rect[0].x * fImageWidth, rect[0].y * fImageHeight};
    const QSizeF &size {(rect[1].x - rect[0].x) * fImageWidth, (rect[1].y - rect[0].y) * fImageHeight};
    const QRectF imgRect {topLeft, size};
    if (brush.style() == Qt::NoBrush) {
        painter.drawArc(imgRect, 0, 16 * 360);
    } else {
        painter.drawEllipse(imgRect);
    }
}

LineAnnotPainter::LineAnnotPainter(const Okular::LineAnnotation *a, QSizeF pageSize, double pageScale, const QTransform &toNormalizedImage)
    : la {a}
    , pageSize {pageSize}
    , pageScale {pageScale}
    , toNormalizedImage {toNormalizedImage}
    , aspectRatio {pageSize.height() / pageSize.width()}
    , linePen {buildPen(a, a->style().width(), a->style().color())}
{
    if ((la->lineClosed() || la->transformedLinePoints().count() == 2) && la->lineInnerColor().isValid()) {
        if (redbeamIsCutoutAnnotation(la)) {
            QColor hatchColor = la->lineInnerColor();
            hatchColor.setAlpha(72);
            fillBrush = QBrush(hatchColor, Qt::BDiagPattern);
        } else {
            fillBrush = QBrush(la->lineInnerColor());
        }
    }
}

void LineAnnotPainter::draw(QImage &image) const
{
    const QList<Okular::NormalizedPoint> transformedLinePoints = la->transformedLinePoints();
    if (transformedLinePoints.count() == 2) {
        const Okular::NormalizedPoint delta {transformedLinePoints.last().x - transformedLinePoints.first().x, transformedLinePoints.first().y - transformedLinePoints.last().y};
        const double angle {atan2(delta.y * aspectRatio, delta.x)};
        const double cosA {cos(-angle)};
        const double sinA {sin(-angle)};
        const QTransform tmpMatrix = QTransform {cosA, sinA / aspectRatio, -sinA, cosA / aspectRatio, transformedLinePoints.first().x, transformedLinePoints.first().y};
        const double deaspectedY {delta.y * aspectRatio};
        const double mainSegmentLength {sqrt(delta.x * delta.x + deaspectedY * deaspectedY)};
        const double lineendSize {std::min(6. * la->style().width() / pageSize.width(), mainSegmentLength / 2.)};

        drawShortenedLine(mainSegmentLength, lineendSize, image, tmpMatrix);
        drawLineEnds(mainSegmentLength, lineendSize, image, tmpMatrix);
        drawLeaderLine(0., image, tmpMatrix);
        drawLeaderLine(mainSegmentLength, image, tmpMatrix);
    } else if (transformedLinePoints.count() > 2) {
        drawMainLine(image);
    }
}

void LineAnnotPainter::drawMainLine(QImage &image) const
{
    // draw the line as normalized path into image
    PagePainter::drawShapeOnImage(image, transformPath(la->transformedLinePoints(), toNormalizedImage), la->lineClosed(), linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawShortenedLine(double mainSegmentLength, double size, QImage &image, const QTransform &toNormalizedPage) const
{
    const QTransform combinedTransform {toNormalizedPage * toNormalizedImage};
    const QList<Okular::NormalizedPoint> path {{shortenForArrow(size, la->lineStartStyle()), 0}, {mainSegmentLength - shortenForArrow(size, la->lineEndStyle()), 0}};
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), la->lineClosed(), linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLineEnds(double mainSegmentLength, double size, QImage &image, const QTransform &transform) const
{
    switch (la->lineStartStyle()) {
    case Okular::LineAnnotation::Square:
        drawLineEndSquare(0, -size, transform, image);
        break;
    case Okular::LineAnnotation::Circle:
        drawLineEndCircle(0, -size, transform, image);
        break;
    case Okular::LineAnnotation::Diamond:
        drawLineEndDiamond(0, -size, transform, image);
        break;
    case Okular::LineAnnotation::OpenArrow:
        drawLineEndArrow(0, -size, 1., false, transform, image);
        break;
    case Okular::LineAnnotation::ClosedArrow:
        drawLineEndArrow(0, -size, 1., true, transform, image);
        break;
    case Okular::LineAnnotation::None:
        break;
    case Okular::LineAnnotation::Butt:
        drawLineEndButt(0, size, transform, image);
        break;
    case Okular::LineAnnotation::ROpenArrow:
        drawLineEndArrow(0, size, 1., false, transform, image);
        break;
    case Okular::LineAnnotation::RClosedArrow:
        drawLineEndArrow(0, size, 1., true, transform, image);
        break;
    case Okular::LineAnnotation::Slash:
        drawLineEndSlash(0, -size, transform, image);
        break;
    }
    switch (la->lineEndStyle()) {
    case Okular::LineAnnotation::Square:
        drawLineEndSquare(mainSegmentLength, size, transform, image);
        break;
    case Okular::LineAnnotation::Circle:
        drawLineEndCircle(mainSegmentLength, size, transform, image);
        break;
    case Okular::LineAnnotation::Diamond:
        drawLineEndDiamond(mainSegmentLength, size, transform, image);
        break;
    case Okular::LineAnnotation::OpenArrow:
        drawLineEndArrow(mainSegmentLength, size, 1., false, transform, image);
        break;
    case Okular::LineAnnotation::ClosedArrow:
        drawLineEndArrow(mainSegmentLength, size, 1., true, transform, image);
        break;
    case Okular::LineAnnotation::None:
        break;
    case Okular::LineAnnotation::Butt:
        drawLineEndButt(mainSegmentLength, size, transform, image);
        break;
    case Okular::LineAnnotation::ROpenArrow:
        drawLineEndArrow(mainSegmentLength, size, -1., false, transform, image);
        break;
    case Okular::LineAnnotation::RClosedArrow:
        drawLineEndArrow(mainSegmentLength, size, -1., true, transform, image);
        break;
    case Okular::LineAnnotation::Slash:
        drawLineEndSlash(mainSegmentLength, size, transform, image);
        break;
    }
}

void LineAnnotPainter::drawLineEndArrow(double xEndPos, double size, double flipX, bool close, const QTransform &toNormalizedPage, QImage &image) const
{
    const QTransform combinedTransform {toNormalizedPage * toNormalizedImage};
    const QList<Okular::NormalizedPoint> path {
        {xEndPos - size * flipX, size / 2.},
        {xEndPos, 0},
        {xEndPos - size * flipX, -size / 2.},
    };
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), close, linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLineEndButt(double xEndPos, double size, const QTransform &toNormalizedPage, QImage &image) const
{
    const QTransform combinedTransform {toNormalizedPage * toNormalizedImage};
    const double halfSize {size / 2.};
    const QList<Okular::NormalizedPoint> path {
        {xEndPos, halfSize},
        {xEndPos, -halfSize},
    };
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), true, linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLineEndCircle(double xEndPos, double size, const QTransform &toNormalizedPage, QImage &image) const
{
    /* transform the circle midpoint to intermediate normalized coordinates
     * where it's easy to construct the bounding rect of the circle */
    Okular::NormalizedPoint center;
    toNormalizedPage.map(xEndPos - size / 2., 0, &center.x, &center.y);
    const double halfSize {size / 2.};
    const QList<Okular::NormalizedPoint> path {
        {center.x - halfSize, center.y - halfSize / aspectRatio},
        {center.x + halfSize, center.y + halfSize / aspectRatio},
    };

    /* then transform bounding rect with toNormalizedImage */
    PagePainter::drawEllipseOnImage(image, transformPath(path, toNormalizedImage), linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLineEndSquare(double xEndPos, double size, const QTransform &toNormalizedPage, QImage &image) const
{
    const QTransform combinedTransform {toNormalizedPage * toNormalizedImage};
    const QList<Okular::NormalizedPoint> path {{xEndPos, size / 2.}, {xEndPos - size, size / 2.}, {xEndPos - size, -size / 2.}, {xEndPos, -size / 2.}};
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), true, linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLineEndDiamond(double xEndPos, double size, const QTransform &toNormalizedPage, QImage &image) const
{
    const QTransform combinedTransform {toNormalizedPage * toNormalizedImage};
    const QList<Okular::NormalizedPoint> path {{xEndPos, 0}, {xEndPos - size / 2., size / 2.}, {xEndPos - size, 0}, {xEndPos - size / 2., -size / 2.}};
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), true, linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLineEndSlash(double xEndPos, double size, const QTransform &toNormalizedPage, QImage &image) const
{
    const QTransform combinedTransform {toNormalizedPage * toNormalizedImage};
    const double halfSize {size / 2.};
    const double xOffset {cos(M_PI / 3.) * halfSize};
    const QList<Okular::NormalizedPoint> path {
        {xEndPos - xOffset, halfSize},
        {xEndPos + xOffset, -halfSize},
    };
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), true, linePen, fillBrush, pageScale);
}

void LineAnnotPainter::drawLeaderLine(double xEndPos, QImage &image, const QTransform &toNormalizedPage) const
{
    const QTransform combinedTransform = toNormalizedPage * toNormalizedImage;
    const double ll = aspectRatio * la->lineLeadingForwardPoint() / pageSize.height();
    const double lle = aspectRatio * la->lineLeadingBackwardPoint() / pageSize.height();
    const int sign {ll > 0 ? -1 : 1};
    QList<Okular::NormalizedPoint> path;

    if (fabs(ll) > 0) {
        path.append({xEndPos, ll});
        // do we have the extension on the "back"?
        if (fabs(lle) > 0) {
            path.append({xEndPos, sign * lle});
        } else {
            path.append({xEndPos, 0});
        }
    }
    PagePainter::drawShapeOnImage(image, transformPath(path, combinedTransform), false, linePen, fillBrush, pageScale);
}

double LineAnnotPainter::shortenForArrow(double size, Okular::LineAnnotation::TermStyle endStyle)
{
    double shortenBy {0};

    if (endStyle == Okular::LineAnnotation::Square || endStyle == Okular::LineAnnotation::Circle || endStyle == Okular::LineAnnotation::Diamond || endStyle == Okular::LineAnnotation::ClosedArrow) {
        shortenBy = size;
    }

    return shortenBy;
}

/* kate: replace-tabs on; indent-width 4; */
