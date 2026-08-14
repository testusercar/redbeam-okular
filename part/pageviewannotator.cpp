/*
    SPDX-FileCopyrightText: 2005 Enrico Ros <eros.kde@email.it>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "pageviewannotator.h"
#include "redbeamperflog.h"

// qt / kde includes
#include <KLocalizedString>
#include <KMessageBox>
#include <QApplication>
#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QList>
#include <QLoggingCategory>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QImage>
#include <QUuid>
#include <QVariant>

#include <KUser>
#include <QDebug>
#include <QMenu>

// system includes
#include <QKeyEvent>
#include <QStandardPaths>
#include <QTabletEvent>
#include <algorithm>
#include <cmath>
#include <math.h>
#include <memory>
#include <limits>

// local includes
#include "annotationactionhandler.h"
#include "core/annotations.h"
#include "core/area.h"
#include "core/document.h"
#include "core/page.h"
#include "core/signatureutils.h"
#include "core/tile.h"
#include "editannottooldialog.h"
#include "gui/debug_ui.h"
#include "gui/guiutils.h"
#include "pageview.h"
#include "redbeamscalecontext.h"
#include "settings.h"
#include "signaturepartutils.h"

namespace
{

static void redbeamSnapLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-snap.log"));
    static qint64 lastHoverLogMs = 0;

    const bool hoverLog = message.startsWith(QStringLiteral("hover-snap"));
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (hoverLog && nowMs - lastHoverLogMs < 250) {
        return;
    }
    if (hoverLog) {
        lastHoverLogMs = nowMs;
    }

    if (!logFile.isOpen()) {
        logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" ") + message + QLatin1Char('\n')).toUtf8());
        if (!hoverLog) {
            logFile.flush();
        }
    }
}

static constexpr double redbeamSnapPreviewRadiusView = 14.0;
static constexpr double redbeamSnapCommitRadiusView = 12.0;
static constexpr double redbeamClickToleranceView = 12.0;

static QRect redbeamSnapMarkerRect(const Okular::NormalizedPoint &point, double xScale, double yScale)
{
    return QRect(qRound(point.x * xScale) - 11, qRound(point.y * yScale) - 11, 22, 22);
}

static QRect redbeamCrosshairRect(const Okular::NormalizedPoint &point, double xScale, double yScale)
{
    return QRect(qRound(point.x * xScale) - 14, qRound(point.y * yScale) - 14, 28, 28);
}

static bool redbeamIsCutoutUniqueName(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-cutout-"));
}

static bool redbeamIsAreaUniqueName(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-area-"));
}

static bool redbeamIsMaskUniqueName(const QString &uniqueName)
{
    return redbeamIsAreaUniqueName(uniqueName) || redbeamIsCutoutUniqueName(uniqueName);
}

static bool redbeamElementContentsMatch(const QDomElement &element, const QString &needle)
{
    const QString contents = element.attribute(QStringLiteral("contents"));
    return contents.contains(QStringLiteral("Redbeam"), Qt::CaseInsensitive) && contents.contains(needle, Qt::CaseInsensitive);
}

static bool redbeamIsMaskToolElement(const QDomElement &element)
{
    return redbeamIsMaskUniqueName(element.attribute(QStringLiteral("uniqueName"))) || redbeamElementContentsMatch(element, QStringLiteral("Area")) || redbeamElementContentsMatch(element, QStringLiteral("Cutout"));
}

static QString redbeamScopeSlug(const QString &scopeId)
{
    QString slug = scopeId.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return slug.left(64);
}

static QString redbeamUniqueAnnotationName(const QString &baseName, const QString &scopeId = QString())
{
    if (baseName.startsWith(QStringLiteral("redbeam-area-")) || baseName.startsWith(QStringLiteral("redbeam-cutout-")) || baseName.startsWith(QStringLiteral("redbeam-measure-"))
        || baseName.startsWith(QStringLiteral("redbeam-calibration")) || baseName.startsWith(QStringLiteral("redbeam-pattern-")) || baseName.startsWith(QStringLiteral("redbeam-markup-"))) {
        const QString scopeSlug = redbeamScopeSlug(scopeId);
        const QString scopeSuffix = scopeSlug.isEmpty() ? QString() : QStringLiteral("-scope-") + scopeSlug;
        return baseName + scopeSuffix + QLatin1Char('-') + QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    return baseName;
}

static QString redbeamScopeSlugFromUniqueName(const QString &uniqueName)
{
    const QRegularExpression scopeRe(QStringLiteral("-scope-(.+)-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QRegularExpressionMatch match = scopeRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1) : QString();
}

static QString redbeamTerminalUuidFromUniqueName(const QString &uniqueName)
{
    const QRegularExpression uuidRe(QStringLiteral("([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
    const QRegularExpressionMatch match = uuidRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static QString redbeamDirectionShapeKeyFromUniqueName(const QString &uniqueName)
{
    const QRegularExpression shapeRe(QStringLiteral("^redbeam-pattern-direction-shape-([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})-scope-"));
    const QRegularExpressionMatch match = shapeRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static bool redbeamDirectionIsExplicitPageName(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction-page-scope-"));
}

static bool redbeamDirectionIsScopeDefaultName(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction-default-scope-"));
}

static QPainterPath redbeamNormalizedPolygonPath(const QList<Okular::NormalizedPoint> &points)
{
    QPainterPath path;
    if (points.isEmpty()) {
        return path;
    }
    path.moveTo(points.constFirst().x, points.constFirst().y);
    for (int i = 1; i < points.count(); ++i) {
        path.lineTo(points.at(i).x, points.at(i).y);
    }
    path.closeSubpath();
    return path;
}

static double redbeamNormalizedDistanceToSegment(const QPointF &point, const QPointF &a, const QPointF &b)
{
    const QPointF ab = b - a;
    const double len2 = QPointF::dotProduct(ab, ab);
    if (len2 <= 1e-12) {
        return QLineF(point, a).length();
    }
    double t = QPointF::dotProduct(point - a, ab) / len2;
    t = qBound(0.0, t, 1.0);
    return QLineF(point, a + ab * t).length();
}

static bool redbeamPointNearNormalizedPolygonEdge(const QPointF &point, const QList<Okular::NormalizedPoint> &polygonPoints, double tolerance)
{
    for (int i = 0; i < polygonPoints.count(); ++i) {
        const Okular::NormalizedPoint &a = polygonPoints.at(i);
        const Okular::NormalizedPoint &b = polygonPoints.at((i + 1) % polygonPoints.count());
        if (redbeamNormalizedDistanceToSegment(point, QPointF(a.x, a.y), QPointF(b.x, b.y)) <= tolerance) {
            return true;
        }
    }
    return false;
}

static bool redbeamLineTouchesAreaShape(const Okular::LineAnnotation *direction, const Okular::LineAnnotation *area)
{
    if (!direction || !area || direction->linePoints().count() < 2 || area->linePoints().count() < 3 || !area->lineClosed()) {
        return false;
    }
    const QList<Okular::NormalizedPoint> directionPoints = direction->linePoints();
    const QList<Okular::NormalizedPoint> areaPoints = area->linePoints();
    const QPainterPath areaPath = redbeamNormalizedPolygonPath(areaPoints);
    const QPointF p1(directionPoints.at(0).x, directionPoints.at(0).y);
    const QPointF p2(directionPoints.at(1).x, directionPoints.at(1).y);
    const QPointF mid((p1.x() + p2.x()) * 0.5, (p1.y() + p2.y()) * 0.5);
    constexpr double edgeTolerance = 0.0025;
    return areaPath.contains(mid) || areaPath.contains(p1) || areaPath.contains(p2) || redbeamPointNearNormalizedPolygonEdge(mid, areaPoints, edgeTolerance)
        || (redbeamPointNearNormalizedPolygonEdge(p1, areaPoints, edgeTolerance) && redbeamPointNearNormalizedPolygonEdge(p2, areaPoints, edgeTolerance));
}

static bool redbeamLegacyDirectionTouchesAnyScopeArea(const Okular::Page *page, const Okular::LineAnnotation *direction, const QString &scopeNeedle)
{
    if (!page || !direction || scopeNeedle.isEmpty()) {
        return false;
    }
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-")) || !annotation->uniqueName().contains(scopeNeedle)) {
            continue;
        }
        if (redbeamLineTouchesAreaShape(direction, dynamic_cast<const Okular::LineAnnotation *>(annotation))) {
            return true;
        }
    }
    return false;
}

static QString redbeamAreaShapeKeyForExplicitTarget(const Okular::Page *page, int pageNumber, const QString &targetAreaName, int targetPage, const QString &scopeSlug)
{
    if (!page || pageNumber < 0 || targetAreaName.isEmpty() || targetPage != pageNumber || scopeSlug.isEmpty()) {
        return QString();
    }
    const QString scopeNeedle = QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-');
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (!annotation || annotation->uniqueName() != targetAreaName || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-"))
            || !annotation->uniqueName().contains(scopeNeedle)) {
            continue;
        }
        return redbeamTerminalUuidFromUniqueName(annotation->uniqueName());
    }
    return QString();
}

enum class RedbeamOrientationAssignment { Area, Page, Scope, InvalidArea };

static RedbeamOrientationAssignment redbeamReplaceExistingDirectionsForNewDirection(Okular::Document *document,
                                                                                    int pageNumber,
                                                                                    Okular::LineAnnotation *newDirection,
                                                                                    const QString &targetAreaName,
                                                                                    int targetAreaPage,
                                                                                    bool targetScope)
{
    if (!document || pageNumber < 0 || !newDirection || !newDirection->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction"))) {
        return RedbeamOrientationAssignment::InvalidArea;
    }
    const Okular::Page *page = document->page(pageNumber);
    if (!page) {
        return RedbeamOrientationAssignment::InvalidArea;
    }
    const QString scopeSlug = redbeamScopeSlugFromUniqueName(newDirection->uniqueName());
    if (scopeSlug.isEmpty()) {
        return RedbeamOrientationAssignment::InvalidArea;
    }

    if (targetScope) {
        newDirection->setUniqueName(QStringLiteral("redbeam-pattern-direction-default-scope-%1-%2").arg(scopeSlug, QUuid::createUuid().toString(QUuid::WithoutBraces)));
        newDirection->setContents(i18n("Redbeam Orientation (Scope Default)"));

        const QString scopeNeedle = QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-');
        for (uint existingPageIndex = 0; existingPageIndex < document->pages(); ++existingPageIndex) {
            const Okular::Page *existingPage = document->page(existingPageIndex);
            if (!existingPage) {
                continue;
            }
            QList<Okular::Annotation *> toRemove;
            for (Okular::Annotation *annotation : existingPage->annotations()) {
                if (annotation && redbeamDirectionIsScopeDefaultName(annotation->uniqueName()) && annotation->uniqueName().contains(scopeNeedle)) {
                    toRemove.append(annotation);
                }
            }
            for (Okular::Annotation *annotation : std::as_const(toRemove)) {
                document->removePageAnnotation(existingPageIndex, annotation);
            }
        }
        return RedbeamOrientationAssignment::Scope;
    }

    const QString shapeKey = redbeamAreaShapeKeyForExplicitTarget(page, pageNumber, targetAreaName, targetAreaPage, scopeSlug);
    if (!targetAreaName.isEmpty() && shapeKey.isEmpty()) {
        return RedbeamOrientationAssignment::InvalidArea;
    }
    const bool shapeOnly = !shapeKey.isEmpty();
    newDirection->setUniqueName(shapeOnly ? QStringLiteral("redbeam-pattern-direction-shape-%1-scope-%2-%3").arg(shapeKey, scopeSlug, QUuid::createUuid().toString(QUuid::WithoutBraces))
                                          : QStringLiteral("redbeam-pattern-direction-page-scope-%1-%2").arg(scopeSlug, QUuid::createUuid().toString(QUuid::WithoutBraces)));
    newDirection->setContents(shapeOnly ? i18n("Redbeam Orientation (Area)") : i18n("Redbeam Orientation (Page)"));

    QList<Okular::Annotation *> toRemove;
    const QString scopeNeedle = QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-');
    const Okular::LineAnnotation *targetShapeArea = nullptr;
    if (shapeOnly) {
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (annotation && annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-")) && annotation->uniqueName().contains(scopeNeedle)
                && redbeamTerminalUuidFromUniqueName(annotation->uniqueName()) == shapeKey) {
                targetShapeArea = dynamic_cast<const Okular::LineAnnotation *>(annotation);
                break;
            }
        }
    }
    for (Okular::Annotation *annotation : page->annotations()) {
        if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction")) || !annotation->uniqueName().contains(scopeNeedle)) {
            continue;
        }
        const QString uniqueName = annotation->uniqueName();
        if (shapeOnly) {
            const QString existingShapeKey = redbeamDirectionShapeKeyFromUniqueName(uniqueName);
            if (existingShapeKey == shapeKey || (existingShapeKey.isEmpty() && !redbeamDirectionIsExplicitPageName(uniqueName) && !redbeamDirectionIsScopeDefaultName(uniqueName)
                    && redbeamLineTouchesAreaShape(dynamic_cast<const Okular::LineAnnotation *>(annotation), targetShapeArea))) {
                toRemove.append(annotation);
            }
        } else {
            const QString existingShapeKey = redbeamDirectionShapeKeyFromUniqueName(uniqueName);
            const auto *existingDirection = dynamic_cast<const Okular::LineAnnotation *>(annotation);
            const bool legacyPageDirection = existingShapeKey.isEmpty() && !redbeamDirectionIsExplicitPageName(uniqueName) && !redbeamDirectionIsScopeDefaultName(uniqueName)
                && !redbeamLegacyDirectionTouchesAnyScopeArea(page, existingDirection, scopeNeedle);
            if (redbeamDirectionIsExplicitPageName(uniqueName) || legacyPageDirection) {
                toRemove.append(annotation);
            }
        }
    }
    for (Okular::Annotation *annotation : std::as_const(toRemove)) {
        document->removePageAnnotation(pageNumber, annotation);
    }
    return shapeOnly ? RedbeamOrientationAssignment::Area : RedbeamOrientationAssignment::Page;
}

static QString redbeamDocumentPathForPageView(PageView *pageView)
{
    return pageView ? pageView->property("redbeamDocumentPath").toString() : QString();
}

static Redbeam::ScaleContext redbeamScaleContextForPageView(PageView *pageView, int pageNumber)
{
    return Redbeam::scaleContextForPage(pageView ? pageView->document() : nullptr, pageNumber);
}

static double redbeamCalibrationFeetPerPdfPoint(PageView *pageView = nullptr, int pageNumber = -1)
{
    const Redbeam::ScaleContext context = redbeamScaleContextForPageView(pageView, pageNumber);
    return Redbeam::calibrationFeetPerPdfPoint(redbeamDocumentPathForPageView(pageView), pageNumber, context);
}

static void redbeamSetCalibrationFeetPerPdfPoint(PageView *pageView, int pageNumber, double value, const QString &reason)
{
    const Redbeam::ScaleContext context = redbeamScaleContextForPageView(pageView, pageNumber);
    Redbeam::setCalibrationFeetPerPdfPoint(redbeamDocumentPathForPageView(pageView), pageNumber, value, reason, context);
}

static double redbeamParseNumberOrFraction(const QString &input, bool *ok)
{
    QString text = input.trimmed();
    text.replace(QLatin1Char('-'), QLatin1Char(' '));
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    double total = 0.0;
    bool any = false;
    for (const QString &part : parts) {
        if (part.contains(QLatin1Char('/'))) {
            const QStringList fraction = part.split(QLatin1Char('/'));
            if (fraction.count() != 2) {
                continue;
            }
            bool numeratorOk = false;
            bool denominatorOk = false;
            const double numerator = fraction[0].toDouble(&numeratorOk);
            const double denominator = fraction[1].toDouble(&denominatorOk);
            if (numeratorOk && denominatorOk && denominator != 0.0) {
                total += numerator / denominator;
                any = true;
            }
            continue;
        }

        bool partOk = false;
        const double value = part.toDouble(&partOk);
        if (partOk) {
            total += value;
            any = true;
        }
    }
    if (ok) {
        *ok = any;
    }
    return total;
}

static bool redbeamParseLengthFeet(const QString &input, double *feet)
{
    if (!feet) {
        return false;
    }
    QString text = input.trimmed().toLower();
    if (text.isEmpty()) {
        return false;
    }

    auto firstNumber = [](const QString &value, bool *ok) -> double {
        const QRegularExpression numberRe(QStringLiteral("[-+]?[0-9]*\\.?[0-9]+"));
        const QRegularExpressionMatch match = numberRe.match(value);
        if (!match.hasMatch()) {
            if (ok) {
                *ok = false;
            }
            return 0.0;
        }
        bool numberOk = false;
        const double number = match.captured(0).toDouble(&numberOk);
        if (ok) {
            *ok = numberOk;
        }
        return number;
    };

    bool metricOk = false;
    if (text.contains(QStringLiteral("mm"))) {
        const double mm = firstNumber(text, &metricOk);
        if (metricOk && mm > 0.0) {
            *feet = mm / 304.8;
            return true;
        }
    }
    if (text.contains(QStringLiteral("cm"))) {
        const double cm = firstNumber(text, &metricOk);
        if (metricOk && cm > 0.0) {
            *feet = cm / 30.48;
            return true;
        }
    }
    if (text.contains(QLatin1Char('m')) && !text.contains(QStringLiteral("mm")) && !text.contains(QStringLiteral("cm"))) {
        const double meters = firstNumber(text, &metricOk);
        if (metricOk && meters > 0.0) {
            *feet = meters * 3.280839895;
            return true;
        }
    }

    text.replace(QStringLiteral("feet"), QStringLiteral("'"));
    text.replace(QStringLiteral("foot"), QStringLiteral("'"));
    text.replace(QStringLiteral("ft"), QStringLiteral("'"));
    text.replace(QStringLiteral("inches"), QStringLiteral("\""));
    text.replace(QStringLiteral("inch"), QStringLiteral("\""));
    text.replace(QStringLiteral("in"), QStringLiteral("\""));

    if (text.contains(QLatin1Char('\''))) {
        const int footIndex = text.indexOf(QLatin1Char('\''));
        bool feetOk = false;
        const double footPart = redbeamParseNumberOrFraction(text.left(footIndex), &feetOk);
        QString inchText = text.mid(footIndex + 1);
        inchText.remove(QLatin1Char('"'));
        bool inchOk = false;
        const double inchPart = redbeamParseNumberOrFraction(inchText, &inchOk);
        if (feetOk || inchOk) {
            *feet = footPart + inchPart / 12.0;
            return *feet > 0.0;
        }
    }

    if (text.contains(QLatin1Char('"'))) {
        text.remove(QLatin1Char('"'));
        bool inchOk = false;
        const double inchPart = redbeamParseNumberOrFraction(text, &inchOk);
        if (inchOk && inchPart > 0.0) {
            *feet = inchPart / 12.0;
            return true;
        }
    }

    text.remove(QStringLiteral("lf"));
    bool feetOk = false;
    const double feetPart = redbeamParseNumberOrFraction(text, &feetOk);
    if (feetOk && feetPart > 0.0) {
        *feet = feetPart;
        return true;
    }
    return false;
}

static QString redbeamFormatFeetInches(double feet)
{
    if (feet < 0.0 || !std::isfinite(feet)) {
        return QStringLiteral("--");
    }
    int totalEighths = qRound(feet * 12.0 * 8.0);
    const int feetPart = totalEighths / (12 * 8);
    totalEighths -= feetPart * 12 * 8;
    const int inchPart = totalEighths / 8;
    int eighthPart = totalEighths % 8;
    if (eighthPart == 0) {
        return QStringLiteral("%1' - %2\"").arg(feetPart).arg(inchPart);
    }
    int denominator = 8;
    while (eighthPart % 2 == 0 && denominator > 1) {
        eighthPart /= 2;
        denominator /= 2;
    }
    return QStringLiteral("%1' - %2 %3/%4\"").arg(feetPart).arg(inchPart).arg(eighthPart).arg(denominator);
}

static QString redbeamFormatDecimal(double value, int precision)
{
    return QString::number(value, 'f', precision);
}

static double redbeamDistancePdfPoints(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b, double pageWidth, double pageHeight)
{
    const double dx = (a.x - b.x) * pageWidth;
    const double dy = (a.y - b.y) * pageHeight;
    return std::sqrt(dx * dx + dy * dy);
}

static double redbeamPolylineLengthPdfPoints(const QList<Okular::NormalizedPoint> &linePoints, bool closed, double pageWidth, double pageHeight)
{
    if (linePoints.count() < 2) {
        return 0.0;
    }
    double length = 0.0;
    for (int i = 1; i < linePoints.count(); ++i) {
        length += redbeamDistancePdfPoints(linePoints[i - 1], linePoints[i], pageWidth, pageHeight);
    }
    if (closed && linePoints.count() > 2) {
        length += redbeamDistancePdfPoints(linePoints.last(), linePoints.first(), pageWidth, pageHeight);
    }
    return length;
}

static double redbeamPolygonAreaPdfPointsSquared(const QList<Okular::NormalizedPoint> &polygonPoints, double pageWidth, double pageHeight)
{
    if (polygonPoints.count() < 3) {
        return 0.0;
    }
    double twiceArea = 0.0;
    for (int i = 0; i < polygonPoints.count(); ++i) {
        const Okular::NormalizedPoint &a = polygonPoints[i];
        const Okular::NormalizedPoint &b = polygonPoints[(i + 1) % polygonPoints.count()];
        twiceArea += (a.x * pageWidth) * (b.y * pageHeight) - (b.x * pageWidth) * (a.y * pageHeight);
    }
    return qAbs(twiceArea) / 2.0;
}

static double redbeamRectAreaPdfPointsSquared(const Okular::NormalizedRect &rect, double pageWidth, double pageHeight)
{
    return qAbs(rect.width() * pageWidth * rect.height() * pageHeight);
}

static QString redbeamAreaContents(double areaPdfPointsSquared, bool cutout, PageView *pageView, int pageNumber)
{
    const double feetPerPoint = redbeamCalibrationFeetPerPdfPoint(pageView, pageNumber);
    if (feetPerPoint <= 0.0) {
        return cutout ? QStringLiteral("Redbeam Cutout: set scale first") : QStringLiteral("Redbeam Area: set scale first");
    }
    const double squareFeet = areaPdfPointsSquared * feetPerPoint * feetPerPoint;
    const int precision = squareFeet >= 100.0 ? 0 : 1;
    return QStringLiteral("Redbeam %1: %2 SF").arg(cutout ? QStringLiteral("Cutout") : QStringLiteral("Area"), redbeamFormatDecimal(squareFeet, precision));
}

static QString redbeamLengthContents(double lengthPdfPoints, const QString &kind, PageView *pageView, int pageNumber)
{
    const double feetPerPoint = redbeamCalibrationFeetPerPdfPoint(pageView, pageNumber);
    if (feetPerPoint <= 0.0) {
        return QStringLiteral("Redbeam %1: set scale first").arg(kind);
    }
    const double feet = lengthPdfPoints * feetPerPoint;
    if (kind == QLatin1String("Dimension")) {
        return QStringLiteral("Redbeam Dimension: %1").arg(redbeamFormatFeetInches(feet));
    }
    return QStringLiteral("Redbeam %1: %2 LF").arg(kind, redbeamFormatDecimal(feet, feet >= 100.0 ? 0 : 1));
}

static double redbeamDistanceInView(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b, double xScale, double yScale)
{
    const double dx = (a.x - b.x) * xScale;
    const double dy = (a.y - b.y) * yScale;
    return sqrt(dx * dx + dy * dy);
}

static QRect redbeamOverlayRect(const Okular::NormalizedPoint &cursorPoint, bool cursorValid, const Okular::NormalizedPoint &snapPoint, bool snapped, double xScale, double yScale)
{
    if (!cursorValid) {
        return QRect();
    }

    QRect overlay = redbeamCrosshairRect(cursorPoint, xScale, yScale);
    if (snapped) {
        overlay |= redbeamSnapMarkerRect(snapPoint, xScale, yScale);
        const QRect lineRect(QPoint(qRound(cursorPoint.x * xScale), qRound(cursorPoint.y * yScale)), QPoint(qRound(snapPoint.x * xScale), qRound(snapPoint.y * yScale)));
        overlay |= lineRect.normalized().adjusted(-4, -4, 4, 4);
    }
    return overlay;
}

static void redbeamDrawOverlay(QPainter *painter, const Okular::NormalizedPoint &cursorPoint, bool cursorValid, const Okular::NormalizedPoint &snapPoint, bool snapped, double xScale, double yScale)
{
    if (!cursorValid) {
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const QPointF cursor(cursorPoint.x * xScale, cursorPoint.y * yScale);
    const QColor cursorHalo(QStringLiteral("#101820"));
    const QColor cursorColor(QStringLiteral("#f8fafc"));

    painter->setPen(QPen(cursorHalo, 4, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(QPointF(cursor.x() - 8, cursor.y()), QPointF(cursor.x() + 8, cursor.y()));
    painter->drawLine(QPointF(cursor.x(), cursor.y() - 8), QPointF(cursor.x(), cursor.y() + 8));
    painter->setPen(QPen(cursorColor, 2, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(QPointF(cursor.x() - 8, cursor.y()), QPointF(cursor.x() + 8, cursor.y()));
    painter->drawLine(QPointF(cursor.x(), cursor.y() - 8), QPointF(cursor.x(), cursor.y() + 8));

    if (snapped) {
        const QPointF snap(snapPoint.x * xScale, snapPoint.y * yScale);
        painter->setPen(QPen(QColor(QStringLiteral("#001b2e")), 3, Qt::DashLine, Qt::RoundCap));
        painter->drawLine(cursor, snap);

        painter->setPen(QPen(QColor(QStringLiteral("#00c8ff")), 2, Qt::SolidLine, Qt::RoundCap));
        painter->setBrush(QColor(0, 200, 255, 38));
        painter->drawEllipse(snap, 6, 6);
        painter->setBrush(QColor(QStringLiteral("#00c8ff")));
        painter->drawEllipse(snap, 2.5, 2.5);
        painter->setBrush(Qt::NoBrush);
        painter->drawLine(QPointF(snap.x() - 9, snap.y()), QPointF(snap.x() + 9, snap.y()));
        painter->drawLine(QPointF(snap.x(), snap.y() - 9), QPointF(snap.x(), snap.y() + 9));
    }

    painter->restore();
}

static QRect redbeamPathRect(const QList<Okular::NormalizedPoint> &points, const Okular::NormalizedPoint *extraPoint, double xScale, double yScale, int padding = 8)
{
    if (points.isEmpty() && !extraPoint) {
        return QRect();
    }

    bool first = true;
    QRectF bounds;
    const auto includePoint = [&](const Okular::NormalizedPoint &point) {
        const QPointF p(point.x * xScale, point.y * yScale);
        if (first) {
            bounds = QRectF(p, QSizeF(1, 1));
            first = false;
        } else {
            bounds = bounds.united(QRectF(p, QSizeF(1, 1)));
        }
    };

    for (const auto &point : points) {
        includePoint(point);
    }
    if (extraPoint) {
        includePoint(*extraPoint);
    }

    return bounds.toAlignedRect().adjusted(-padding, -padding, padding, padding);
}

static QList<Okular::NormalizedPoint> redbeamRectanglePolygon(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b)
{
    const double left = qMin(a.x, b.x);
    const double right = qMax(a.x, b.x);
    const double top = qMin(a.y, b.y);
    const double bottom = qMax(a.y, b.y);
    return {Okular::NormalizedPoint(left, top), Okular::NormalizedPoint(right, top), Okular::NormalizedPoint(right, bottom), Okular::NormalizedPoint(left, bottom)};
}

static int redbeamContentDarkness(const QImage &image, int x, int y)
{
    if (x < 0 || y < 0 || x >= image.width() || y >= image.height()) {
        return 0;
    }
    // The snap engine reads hundreds of thousands of pixels per mouse move;
    // the raster is always Format_ARGB32 (see redbeamCachedRasterImage), so a
    // scanline read avoids QImage::pixel()'s per-call conversion overhead.
    const QRgb pixel = reinterpret_cast<const QRgb *>(image.constScanLine(y))[x];
    if (qAlpha(pixel) < 24) {
        return 0;
    }
    const int gray = qGray(pixel);
    return qBound(0, 255 - gray, 255);
}

struct RedbeamSnapRaster
{
    QImage image;
    Okular::NormalizedRect rect;
    QString source;
};

static bool redbeamSameNormalizedRect(const Okular::NormalizedRect &a, const Okular::NormalizedRect &b)
{
    return qAbs(a.left - b.left) < 1e-12 && qAbs(a.top - b.top) < 1e-12 && qAbs(a.right - b.right) < 1e-12 && qAbs(a.bottom - b.bottom) < 1e-12;
}

static QImage redbeamCachedRasterImage(const QPixmap *pixmap, const Okular::NormalizedRect &rect)
{
    // Keyed by QPixmap::cacheKey(), never by pointer: tile pixmaps are owned
    // by the TilesManager and freed during scrolling, so a raw pointer can be
    // freed and reallocated at the same address and would validate a stale
    // image (the crash-adjacent pattern from the remediation report).
    static qint64 cachedKey = 0;
    static Okular::NormalizedRect cachedRect;
    static QImage cachedImage;

    if (!pixmap || pixmap->isNull()) {
        return QImage();
    }

    const qint64 pixmapKey = pixmap->cacheKey();
    if (cachedKey == pixmapKey && redbeamSameNormalizedRect(cachedRect, rect) && !cachedImage.isNull()) {
        return cachedImage;
    }

    cachedKey = pixmapKey;
    cachedRect = rect;
    cachedImage = pixmap->toImage().convertToFormat(QImage::Format_ARGB32);
    return cachedImage;
}

static RedbeamSnapRaster redbeamSnapRasterForPoint(const Okular::Page *page, Okular::DocumentObserver *observer, double x, double y, double xScale, double yScale)
{
    RedbeamSnapRaster fallback {QImage(), Okular::NormalizedRect(0, 0, 1, 1), QStringLiteral("none")};

    const QPixmap *pixmap = page->redbeamNearestPixmap(observer, (int)xScale, (int)yScale);
    bool preferTileRaster = true;
    if (pixmap && !pixmap->isNull()) {
        fallback.image = redbeamCachedRasterImage(pixmap, fallback.rect);
        fallback.source = QStringLiteral("pixmap");
        const double pixmapToViewX = xScale > 0.0 ? double(pixmap->width()) / xScale : 1.0;
        const double pixmapToViewY = yScale > 0.0 ? double(pixmap->height()) / yScale : 1.0;
        preferTileRaster = pixmapToViewX < 0.55 || pixmapToViewY < 0.55;
        if (!preferTileRaster) {
            return fallback;
        }
    }

    const double queryRadiusX = qBound(0.001, 48.0 / xScale, 0.06);
    const double queryRadiusY = qBound(0.001, 48.0 / yScale, 0.06);
    const Okular::NormalizedRect query(qMax(0.0, x - queryRadiusX), qMax(0.0, y - queryRadiusY), qMin(1.0, x + queryRadiusX), qMin(1.0, y + queryRadiusY));
    const QList<Okular::Tile> tiles = page->tilesAt(observer, query);

    const QPixmap *bestPixmap = nullptr;
    Okular::NormalizedRect bestRect;
    double bestScore = -std::numeric_limits<double>::max();
    for (const Okular::Tile &tile : tiles) {
        QPixmap *tilePixmap = tile.pixmap();
        const Okular::NormalizedRect tileRect = tile.rect();
        if (!tile.isValid() || !tilePixmap || tilePixmap->isNull() || tileRect.width() <= 0.0 || tileRect.height() <= 0.0) {
            continue;
        }
        const bool containsPoint = tileRect.contains(x, y);
        const double dist = tileRect.distanceSqr(x, y, xScale, yScale);
        const double tilePixelsPerPage = (double(tilePixmap->width()) / tileRect.width()) * (double(tilePixmap->height()) / tileRect.height());
        const double score = (containsPoint ? 1.0e12 : 0.0) + tilePixelsPerPage - dist * 1000.0;
        if (score > bestScore) {
            bestScore = score;
            bestPixmap = tilePixmap;
            bestRect = tileRect;
        }
    }

    if (bestPixmap && !bestPixmap->isNull()) {
        RedbeamSnapRaster raster {QImage(), bestRect, QStringLiteral("tile")};
        raster.image = redbeamCachedRasterImage(bestPixmap, raster.rect);
        return raster;
    }
    return fallback;
}

static Okular::NormalizedPoint redbeamSnapToPageContent(const Okular::Page *page,
                                                        Okular::DocumentObserver *observer,
                                                        double x,
                                                        double y,
                                                        double xScale,
                                                        double yScale,
                                                        bool *snapped,
                                                        bool enableLog = false,
                                                        const char *phase = nullptr,
                                                        bool preferLinear = false)
{
    RB_PERF_SCOPE("annotator.snapToContent", 4);
    if (snapped) {
        *snapped = false;
    }
    if (!page || xScale <= 0 || yScale <= 0) {
        return Okular::NormalizedPoint(x, y);
    }

    const RedbeamSnapRaster raster = redbeamSnapRasterForPoint(page, observer, x, y, xScale, yScale);
    const QImage image = raster.image;
    if (image.isNull() || image.width() < 6 || image.height() < 6 || raster.rect.width() <= 0.0 || raster.rect.height() <= 0.0) {
        if (enableLog) {
            redbeamSnapLog(QStringLiteral("nosnap[%1] reason=no-raster source=%2 in=(%3,%4)")
                               .arg(QString::fromLatin1(phase ? phase : "unknown"))
                               .arg(raster.source)
                               .arg(x, 0, 'f', 6)
                               .arg(y, 0, 'f', 6));
        }
        return Okular::NormalizedPoint(x, y);
    }

    const double imageScaleX = image.width();
    const double imageScaleY = image.height();
    const double localX = qBound(0.0, (x - raster.rect.left) / raster.rect.width(), 1.0);
    const double localY = qBound(0.0, (y - raster.rect.top) / raster.rect.height(), 1.0);
    const int cx = qBound(2, qRound(localX * imageScaleX), image.width() - 3);
    const int cy = qBound(2, qRound(localY * imageScaleY), image.height() - 3);
    const double xRatio = imageScaleX / (raster.rect.width() * xScale);
    const double yRatio = imageScaleY / (raster.rect.height() * yScale);
    if (xRatio <= 0 || yRatio <= 0 || std::max(xRatio, yRatio) / std::min(xRatio, yRatio) > 1.15) {
        if (enableLog) {
            redbeamSnapLog(QStringLiteral("skip[%1] reason=aspect-mismatch in=(%2,%3) view=(%4,%5) image=(%6,%7) ratio=(%8,%9)")
                               .arg(QString::fromLatin1(phase ? phase : "unknown"))
                               .arg(x, 0, 'f', 6)
                               .arg(y, 0, 'f', 6)
                               .arg(xScale)
                               .arg(yScale)
                               .arg(image.width())
                               .arg(image.height())
                               .arg(xRatio, 0, 'f', 3)
                               .arg(yRatio, 0, 'f', 3));
        }
        return Okular::NormalizedPoint(x, y);
    }

    const double snapViewRadius = enableLog ? redbeamSnapCommitRadiusView : redbeamSnapPreviewRadiusView;
    const double rasterPixelViewX = raster.rect.width() * xScale / imageScaleX;
    const double rasterPixelViewY = raster.rect.height() * yScale / imageScaleY;
    const double effectiveSnapViewRadius = snapViewRadius + qMin(36.0, 0.75 * std::max(rasterPixelViewX, rasterPixelViewY));
    const int radius = qMax(6, qRound(effectiveSnapViewRadius * std::max(xRatio, yRatio)));
    const int radiusSqr = radius * radius;

    int bestX = cx;
    int bestY = cy;
    double bestScore = -1e9;
    double bestCornerness = 0.0;
    double bestEndpointness = 0.0;
    double bestEdgeStrength = 0.0;

    const int left = qMax(2, cx - radius);
    const int right = qMin(image.width() - 3, cx + radius);
    const int top = qMax(2, cy - radius);
    const int bottom = qMin(image.height() - 3, cy + radius);

    const auto supportRun = [&](int px, int py, int stepX, int stepY) {
        int run = 0;
        for (int step = 1; step <= 4; ++step) {
            const int darkness = redbeamContentDarkness(image, px + stepX * step, py + stepY * step);
            if (darkness < 34) {
                break;
            }
            ++run;
        }
        return run;
    };

    for (int py = top; py <= bottom; ++py) {
        for (int px = left; px <= right; ++px) {
            const int dx0 = px - cx;
            const int dy0 = py - cy;
            const int distanceSqr = dx0 * dx0 + dy0 * dy0;
            if (distanceSqr > radiusSqr) {
                continue;
            }

            const int center = redbeamContentDarkness(image, px, py);
            if (center < 24) {
                continue;
            }

            const int leftDark = redbeamContentDarkness(image, px - 1, py);
            const int rightDark = redbeamContentDarkness(image, px + 1, py);
            const int upDark = redbeamContentDarkness(image, px, py - 1);
            const int downDark = redbeamContentDarkness(image, px, py + 1);
            const int nwDark = redbeamContentDarkness(image, px - 1, py - 1);
            const int neDark = redbeamContentDarkness(image, px + 1, py - 1);
            const int swDark = redbeamContentDarkness(image, px - 1, py + 1);
            const int seDark = redbeamContentDarkness(image, px + 1, py + 1);

            const int gx = (rightDark + 2 * rightDark + neDark + seDark) - (leftDark + 2 * leftDark + nwDark + swDark);
            const int gy = (downDark + 2 * downDark + swDark + seDark) - (upDark + 2 * upDark + nwDark + neDark);
            const double edgeStrength = qAbs(gx) + qAbs(gy);

            const double horizontal = (leftDark + rightDark) * 0.5;
            const double vertical = (upDark + downDark) * 0.5;
            const double diagonalA = (nwDark + seDark) * 0.5;
            const double diagonalB = (neDark + swDark) * 0.5;
            const double supportHorizontal = supportRun(px, py, -1, 0) + supportRun(px, py, 1, 0);
            const double supportVertical = supportRun(px, py, 0, -1) + supportRun(px, py, 0, 1);
            const double supportDiagonalA = supportRun(px, py, -1, -1) + supportRun(px, py, 1, 1);
            const double supportDiagonalB = supportRun(px, py, 1, -1) + supportRun(px, py, -1, 1);
            double directions[4] = {horizontal, vertical, diagonalA, diagonalB};
            std::sort(std::begin(directions), std::end(directions), std::greater<double>());
            const double cornerness = directions[0] + directions[1] - qAbs(directions[0] - directions[1]) * 0.35;
            const double endpointness = std::max(std::max(qAbs(leftDark - rightDark), qAbs(upDark - downDark)), std::max(qAbs(nwDark - seDark), qAbs(neDark - swDark)));

            double localPeakBonus = 0.0;
            bool localPeak = true;
            const double centerStrength = center + edgeStrength * 0.20;
            for (int oy = -1; oy <= 1 && localPeak; ++oy) {
                for (int ox = -1; ox <= 1; ++ox) {
                    if (ox == 0 && oy == 0) {
                        continue;
                    }
                    const double neighborStrength = redbeamContentDarkness(image, px + ox, py + oy);
                    if (centerStrength + 2.0 < neighborStrength) {
                        localPeak = false;
                        break;
                    }
                }
            }
            if (localPeak) {
                localPeakBonus = 28.0;
            }

            double supports[4] = {supportHorizontal, supportVertical, supportDiagonalA, supportDiagonalB};
            std::sort(std::begin(supports), std::end(supports), std::greater<double>());
            const double structuralSupport = supports[0] + supports[1] * 1.35;

            const bool cornerCandidate = cornerness >= 84.0 && structuralSupport >= 4.0;
            const bool endpointCandidate = endpointness >= 70.0 && center >= 38 && supports[0] >= 3.0;
            const bool strongEdgeCandidate = edgeStrength >= (preferLinear ? 92.0 : 140.0)
                && center >= (preferLinear ? 30.0 : 54.0)
                && structuralSupport >= (preferLinear ? 3.5 : 5.5)
                && (preferLinear || localPeak);
            if (!cornerCandidate && !endpointCandidate && !strongEdgeCandidate) {
                continue;
            }

            const double score = cornerness * (preferLinear ? 1.15 : 2.25)
                + endpointness * (preferLinear ? 0.90 : 1.60)
                + edgeStrength * (preferLinear ? 1.10 : 0.30)
                + center * (preferLinear ? 0.18 : 0.30)
                + structuralSupport * (preferLinear ? 36.0 : 24.0)
                + localPeakBonus - sqrt((double)distanceSqr) * (preferLinear ? 7.0 : 9.5);
            if (score > bestScore) {
                bestScore = score;
                bestX = px;
                bestY = py;
                bestCornerness = cornerness;
                bestEndpointness = endpointness;
                bestEdgeStrength = edgeStrength;
            }
        }
    }

    double bestDistView = -1.0;
    double bestOutX = x;
    double bestOutY = y;
    if (bestScore > 112.0) {
        const double outX = raster.rect.left + ((double)bestX / imageScaleX) * raster.rect.width();
        const double outY = raster.rect.top + ((double)bestY / imageScaleY) * raster.rect.height();
        bestOutX = outX;
        bestOutY = outY;
        const double dxView = (outX - x) * xScale;
        const double dyView = (outY - y) * yScale;
        const double distView = sqrt(dxView * dxView + dyView * dyView);
        bestDistView = distView;
        if (distView <= effectiveSnapViewRadius) {
            if (snapped) {
                *snapped = true;
            }
            if (enableLog) {
                redbeamSnapLog(QStringLiteral("snap[%1] source=%2 in=(%3,%4) out=(%5,%6) distView=%7 score=%8 corner=%9 endpoint=%10 edge=%11 view=(%12,%13) image=(%14,%15) radiusPx=%16")
                                   .arg(QString::fromLatin1(phase ? phase : "unknown"))
                                   .arg(raster.source)
                                   .arg(x, 0, 'f', 6)
                                   .arg(y, 0, 'f', 6)
                                   .arg(outX, 0, 'f', 6)
                                   .arg(outY, 0, 'f', 6)
                                   .arg(distView, 0, 'f', 2)
                                   .arg(bestScore, 0, 'f', 1)
                                   .arg(bestCornerness, 0, 'f', 1)
                                   .arg(bestEndpointness, 0, 'f', 1)
                                   .arg(bestEdgeStrength, 0, 'f', 1)
                                   .arg(xScale)
                                   .arg(yScale)
                                   .arg(image.width())
                                   .arg(image.height())
                                   .arg(radius));
            }
            return Okular::NormalizedPoint(outX, outY);
        }
    }

    if (enableLog) {
        redbeamSnapLog(QStringLiteral("nosnap[%1] source=%2 in=(%3,%4) best=(%5,%6) distView=%7 score=%8 view=(%9,%10) image=(%11,%12) radiusPx=%13 effectiveRadius=%14")
                           .arg(QString::fromLatin1(phase ? phase : "unknown"))
                           .arg(raster.source)
                           .arg(x, 0, 'f', 6)
                           .arg(y, 0, 'f', 6)
                           .arg(bestOutX, 0, 'f', 6)
                           .arg(bestOutY, 0, 'f', 6)
                           .arg(bestDistView, 0, 'f', 2)
                           .arg(bestScore, 0, 'f', 1)
                           .arg(xScale)
                           .arg(yScale)
                           .arg(image.width())
                           .arg(image.height())
                           .arg(radius)
                           .arg(effectiveSnapViewRadius, 0, 'f', 2));
    }
    return Okular::NormalizedPoint(x, y);
}

}

/** @short PickPointEngine */
class PickPointEngine : public AnnotatorEngine
{
public:
    explicit PickPointEngine(PageView *pageView, const QDomElement &engineElement)
        : AnnotatorEngine(engineElement)
        , clicked(false)
        , xscale(1.0)
        , yscale(1.0)
        , hoverIconName {engineElement.attribute(QStringLiteral("hoverIcon"))}
        , iconName {m_annotElement.attribute(QStringLiteral("icon"))}
        , pagewidth(1.0)
        , pageheight(1.0)
        , pageView(pageView)
    {
        // parse engine specific attributes
        if (m_annotElement.attribute(QStringLiteral("type")) == QLatin1String("Stamp") && !iconName.simplified().isEmpty()) {
            hoverIconName = iconName;
        }
        center = QVariant(engineElement.attribute(QStringLiteral("center"))).toBool();
        bool ok = true;
        size = engineElement.attribute(QStringLiteral("size"), QStringLiteral("32")).toInt(&ok);
        if (!ok) {
            size = 32;
        }
        m_block = QVariant(engineElement.attribute(QStringLiteral("block"))).toBool();

        // create engine objects
        if (!hoverIconName.simplified().isEmpty()) {
            pixmap = Okular::AnnotationUtils::loadStamp(hoverIconName, QSize(size, size));
        }
    }

    QRect event(EventType type, Button button, Modifiers modifiers, double nX, double nY, double xScale, double yScale, const Okular::Page *page) override
    {
        xscale = xScale;
        yscale = yScale;
        pagewidth = page->width();
        pageheight = page->height();

        const QRect oldOverlayRect = redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
        QRect oldBlockPreviewRect;
        if (clicked && m_block) {
            const Okular::NormalizedRect oldRect(qMin(startpoint.x, point.x), qMin(startpoint.y, point.y), qMax(startpoint.x, point.x), qMax(startpoint.y, point.y));
            oldBlockPreviewRect = oldRect.geometry((int)xScale, (int)yScale).adjusted(-2, -2, 2, 2);
        }

        if (type == Move && button == None) {
            bool snapped = false;
            const Okular::NormalizedPoint hoverSnapPoint = redbeamSnapToPageContent(page, pageView, nX, nY, xScale, yScale, &snapped, false, "hover");
            cursorPointValid = true;
            cursorPoint = Okular::NormalizedPoint(nX, nY);
            snapPoint = hoverSnapPoint;
            pointSnapped = snapped;
            if (snapped) {
                redbeamSnapLog(QStringLiteral("hover-snap pickpoint in=(%1,%2) out=(%3,%4)")
                                   .arg(nX, 0, 'f', 6)
                                   .arg(nY, 0, 'f', 6)
                                   .arg(hoverSnapPoint.x, 0, 'f', 6)
                                   .arg(hoverSnapPoint.y, 0, 'f', 6));
            }
            return oldOverlayRect | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
        }

        if (button != Left) {
            return QRect();
        }

        bool snapped = false;
        const char *phase = type == Press ? "press" : (type == Release ? "release" : "drag");
        const Okular::NormalizedPoint snappedPointLocal = redbeamSnapToPageContent(page, pageView, nX, nY, xScale, yScale, &snapped, type != Move, phase);
        nX = snappedPointLocal.x;
        nY = snappedPointLocal.y;
        cursorPointValid = true;
        cursorPoint = Okular::NormalizedPoint(nX, nY);
        snapPoint = snappedPointLocal;
        pointSnapped = snapped;

        if (type == Press && clicked == false) {
            clicked = true;
            startpoint.x = nX;
            startpoint.y = nY;
            redbeamSnapLog(QStringLiteral("pickpoint-press point=(%1,%2) snapped=%3 type=%4")
                               .arg(startpoint.x, 0, 'f', 6)
                               .arg(startpoint.y, 0, 'f', 6)
                               .arg(pointSnapped ? QStringLiteral("true") : QStringLiteral("false"))
                               .arg(m_annotElement.attribute(QStringLiteral("type"))));
        } else if (type == Move && clicked == true) {
        } else if (type == Release && clicked == true) {
            m_creationCompleted = true;
            redbeamSnapLog(QStringLiteral("pickpoint-release point=(%1,%2) snapped=%3 type=%4")
                               .arg(nX, 0, 'f', 6)
                               .arg(nY, 0, 'f', 6)
                               .arg(pointSnapped ? QStringLiteral("true") : QStringLiteral("false"))
                               .arg(m_annotElement.attribute(QStringLiteral("type"))));
        } else {
            return oldOverlayRect | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
        }

        if (modifiers.constrainRatioAndAngle) {
            double side = qMin(qAbs(nX - startpoint.x) * xScale, qAbs(nY - startpoint.y) * yScale);
            nX = qBound(startpoint.x - side / xScale, nX, startpoint.x + side / xScale);
            nY = qBound(startpoint.y - side / yScale, nY, startpoint.y + side / yScale);
        }

        point.x = nX;
        point.y = nY;
        if (center) {
            rect.left = nX - (size / (xScale * 2.0));
            rect.top = nY - (size / (yScale * 2.0));
        } else {
            rect.left = nX;
            rect.top = nY;
        }
        rect.right = rect.left + size;
        rect.bottom = rect.top + size;

        QRect boundrect = rect.geometry((int)xScale, (int)yScale).adjusted(0, 0, 1, 1);
        if (m_block) {
            const Okular::NormalizedRect tmprect(qMin(startpoint.x, point.x), qMin(startpoint.y, point.y), qMax(startpoint.x, point.x), qMax(startpoint.y, point.y));
            boundrect |= oldBlockPreviewRect;
            boundrect |= tmprect.geometry((int)xScale, (int)yScale).adjusted(-2, -2, 2, 2);
        }
        boundrect |= oldOverlayRect;
        boundrect |= redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
        return boundrect;
    }

    void paint(QPainter *painter, double xScale, double yScale, const QRect & /*clipRect*/) override
    {
        if (clicked) {
            if (m_block) {
                const Okular::NormalizedRect tmprect(qMin(startpoint.x, point.x), qMin(startpoint.y, point.y), qMax(startpoint.x, point.x), qMax(startpoint.y, point.y));
                const QRect realrect = tmprect.geometry((int)xScale, (int)yScale);
                const QString typeString = m_annotElement.attribute(QStringLiteral("type"));
                if (typeString == QLatin1String("GeomSquare") || typeString == QLatin1String("GeomCircle")) {
                    QColor fillColor = m_annotElement.hasAttribute(QStringLiteral("innerColor")) ? QColor(m_annotElement.attribute(QStringLiteral("innerColor"))) : m_engineColor;
                    const qreal opacity = m_annotElement.attribute(QStringLiteral("opacity"), QStringLiteral("0.20")).toDouble();
                    const bool isCutout = redbeamIsCutoutUniqueName(m_annotElement.attribute(QStringLiteral("uniqueName")));
                    fillColor.setAlphaF(qBound(0.04, opacity, 0.28));
                    painter->save();
                    painter->setRenderHint(QPainter::Antialiasing);
                    QPen shapePen(m_engineColor, 2, isCutout ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                    if (isCutout) {
                        shapePen.setDashPattern({6.0, 4.0});
                    }
                    painter->setPen(shapePen);
                    // Redbeam mask annotations are custom-rendered after completion. During creation,
                    // keep previews outline-only so old translucent fills cannot smear into tile-like ribbons.
                    painter->setBrush(redbeamIsMaskToolElement(m_annotElement) ? QBrush(Qt::NoBrush) : (isCutout ? QBrush(fillColor, Qt::BDiagPattern) : QBrush(fillColor)));
                    if (typeString == QLatin1String("GeomCircle")) {
                        painter->drawEllipse(realrect);
                    } else {
                        painter->drawRect(realrect);
                    }
                    painter->restore();
                } else {
                    const QPen origpen = painter->pen();
                    QPen pen = painter->pen();
                    const QColor baseColor = QApplication::palette().base().color();
                    const QColor textColor = QApplication::palette().text().color();
                    const QColor highlightColor = QApplication::palette().highlight().color();
                    const qreal penWidth = pen.widthF();
                    pen.setDashPattern({penWidth * 5, penWidth * 10});
                    pen.setColor(baseColor);
                    painter->setPen(pen);
                    painter->drawLine(realrect.topLeft(), realrect.topRight());
                    painter->drawLine(realrect.topLeft(), realrect.bottomLeft());
                    painter->drawLine(realrect.topRight(), realrect.bottomRight());
                    painter->drawLine(realrect.bottomLeft(), realrect.bottomRight());

                    pen.setDashOffset(penWidth * 5);
                    pen.setColor(textColor);
                    painter->setPen(pen);
                    painter->drawLine(realrect.topLeft(), realrect.topRight());
                    painter->drawLine(realrect.topLeft(), realrect.bottomLeft());
                    painter->drawLine(realrect.topRight(), realrect.bottomRight());
                    painter->drawLine(realrect.bottomLeft(), realrect.bottomRight());

                    pen.setDashOffset(penWidth * 10);
                    pen.setColor(highlightColor);
                    painter->setPen(pen);
                    painter->drawLine(realrect.topLeft(), realrect.topRight());
                    painter->drawLine(realrect.topLeft(), realrect.bottomLeft());
                    painter->drawLine(realrect.topRight(), realrect.bottomRight());
                    painter->drawLine(realrect.bottomLeft(), realrect.bottomRight());

                    pen.setStyle(Qt::DashLine);
                    pen.setColor(highlightColor);
                    painter->setPen(pen);
                    const QPoint rectTopLeft = realrect.topLeft();
                    const QPoint rectBottomRight = realrect.bottomRight();
                    const int yHorizontal1 = rectTopLeft.y() + (realrect.height() + 2) / 3;
                    const int yHorizontal2 = rectTopLeft.y() + (realrect.height() + 2) / 3 * 2;
                    painter->drawLine(rectTopLeft.x(), yHorizontal1, rectBottomRight.x(), yHorizontal1);
                    painter->drawLine(rectTopLeft.x(), yHorizontal2, rectBottomRight.x(), yHorizontal2);
                    const int xVertical1 = rectTopLeft.x() + (realrect.width() + 2) / 3;
                    const int xVertical2 = rectTopLeft.x() + (realrect.width() + 2) / 3 * 2;
                    painter->drawLine(xVertical1, rectTopLeft.y(), xVertical1, rectBottomRight.y());
                    painter->drawLine(xVertical2, rectTopLeft.y(), xVertical2, rectBottomRight.y());
                    painter->setPen(origpen);
                }
            }
            if (!pixmap.isNull()) {
                painter->drawPixmap(QPointF(rect.left * xScale, rect.top * yScale), pixmap);
            }
        }

        redbeamDrawOverlay(painter, cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
    }

    void addInPlaceTextAnnotation(Okular::Annotation *&ann, const QString &summary, const QString &content, Okular::TextAnnotation::InplaceIntent inplaceIntent)
    {
        Okular::TextAnnotation *ta = new Okular::TextAnnotation();
        ann = ta;
        ta->setFlags(ta->flags() | Okular::Annotation::FixedRotation);
        ta->setContents(content);
        ta->setTextType(Okular::TextAnnotation::InPlace);
        ta->setInplaceIntent(inplaceIntent);
        // set alignment
        if (m_annotElement.hasAttribute(QStringLiteral("align"))) {
            ta->setInplaceAlignment(m_annotElement.attribute(QStringLiteral("align")).toInt());
        }
        // set font
        if (m_annotElement.hasAttribute(QStringLiteral("font"))) {
            QFont f;
            // Workaround broken old code that saved fonts incorrectly with extra backslashes
            QString fontString = m_annotElement.attribute(QStringLiteral("font"));
            if (fontString.count(QStringLiteral("\\\\,")) > 9) {
                fontString.replace(QStringLiteral("\\\\,"), QStringLiteral(","));
            }
            f.fromString(fontString);
            ta->setTextFont(f);
        }
        // set font color
        if (m_annotElement.hasAttribute(QStringLiteral("textColor"))) {
            if (inplaceIntent == Okular::TextAnnotation::TypeWriter || inplaceIntent == Okular::TextAnnotation::Callout) {
                ta->setTextColor(m_annotElement.attribute(QStringLiteral("textColor")));
            } else {
                ta->setTextColor(Qt::black);
            }
        }
        // set width
        if (m_annotElement.hasAttribute(QStringLiteral("width"))) {
            ta->style().setWidth(m_annotElement.attribute(QStringLiteral("width")).toDouble());
        }
        // set boundary
        rect.left = qMin(startpoint.x, point.x);
        rect.top = qMin(startpoint.y, point.y);
        rect.right = qMax(startpoint.x, point.x);
        rect.bottom = qMax(startpoint.y, point.y);
        qCDebug(OkularUiDebug).nospace() << "xyScale=" << xscale << "," << yscale;
        static const int padding = 2;
        const QFontMetricsF mf(ta->textFont());
        const QRectF rcf =
            mf.boundingRect(Okular::NormalizedRect(rect.left, rect.top, 1.0, 1.0).geometry((int)pagewidth, (int)pageheight).adjusted(padding, padding, -padding, -padding), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, ta->contents());
        rect.right = qMax(rect.right, rect.left + (rcf.width() + padding * 2) / pagewidth);
        rect.bottom = qMax(rect.bottom, rect.top + (rcf.height() + padding * 2) / pageheight);
        ta->window().setSummary(summary);
    }

    QList<Okular::Annotation *> end() override
    {
        // find out annotation's description node
        if (m_annotElement.isNull()) {
            m_creationCompleted = false;
            clicked = false;
            return QList<Okular::Annotation *>();
        }

        // find out annotation's type
        Okular::Annotation *ann = nullptr;
        const QString typeString = m_annotElement.attribute(QStringLiteral("type"));
        // create InPlace TextAnnotation from path
        if (typeString == QLatin1String("FreeText")) {
            addInPlaceTextAnnotation(ann, i18n("Inline Note"), QString(), Okular::TextAnnotation::Unknown);
        } else if (typeString == QLatin1String("Typewriter") || typeString == QLatin1String("Callout")) {
            const bool redbeamCallout = m_annotElement.attribute(QStringLiteral("uniqueName")).startsWith(QStringLiteral("redbeam-markup-callout")) || typeString == QLatin1String("Callout");
            bool resok;
            const QString content = QInputDialog::getMultiLineText(pageView,
                                                                   redbeamCallout ? i18n("New Redbeam Callout") : i18n("New Text Note"),
                                                                   redbeamCallout ? i18n("Text of the new Redbeam callout:") : i18n("Text of the new note:"),
                                                                   QString(),
                                                                   &resok);
            if (resok) {
                addInPlaceTextAnnotation(ann, redbeamCallout ? i18n("Redbeam Callout") : i18n("Typewriter"), content, redbeamCallout ? Okular::TextAnnotation::Callout : Okular::TextAnnotation::TypeWriter);
            }
        } else if (typeString == QLatin1String("Text")) {
            Okular::TextAnnotation *ta = new Okular::TextAnnotation();
            ann = ta;
            ta->setTextType(Okular::TextAnnotation::Linked);
            ta->setTextIcon(iconName);
            // ta->window.flags &= ~(Okular::Annotation::Hidden);
            const double iconhei = 0.03;
            rect.left = point.x;
            rect.top = point.y;
            rect.right = rect.left + iconhei;
            rect.bottom = rect.top + iconhei * xscale / yscale;
            ta->window().setSummary(i18n("Pop-up Note"));
        }
        // create StampAnnotation from path
        else if (typeString == QLatin1String("Stamp")) {
            Okular::StampAnnotation *sa = new Okular::StampAnnotation();
            ann = sa;
            sa->setStampIconName(iconName);
            // set boundary
            rect.left = qMin(startpoint.x, point.x);
            rect.top = qMin(startpoint.y, point.y);
            rect.right = qMax(startpoint.x, point.x);
            rect.bottom = qMax(startpoint.y, point.y);
            const QRectF rcf = rect.geometry((int)xscale, (int)yscale);
            const int ml = (rcf.bottomRight() - rcf.topLeft()).toPoint().manhattanLength();
            if (ml <= QApplication::startDragDistance()) {
                const double stampxscale = pixmap.width() / xscale;
                const double stampyscale = pixmap.height() / yscale;
                if (center) {
                    rect.left = point.x - stampxscale / 2;
                    rect.top = point.y - stampyscale / 2;
                } else {
                    rect.left = point.x;
                    rect.top = point.y;
                }
                rect.right = rect.left + stampxscale;
                rect.bottom = rect.top + stampyscale;
            }
        }
        // create GeomAnnotation
        else if (typeString == QLatin1String("GeomSquare") || typeString == QLatin1String("GeomCircle")) {
            Okular::GeomAnnotation *ga = new Okular::GeomAnnotation();
            ann = ga;
            // set the type
            if (typeString == QLatin1String("GeomSquare")) {
                ga->setGeometricalType(Okular::GeomAnnotation::InscribedSquare);
            } else {
                ga->setGeometricalType(Okular::GeomAnnotation::InscribedCircle);
            }
            if (m_annotElement.hasAttribute(QStringLiteral("width"))) {
                ann->style().setWidth(m_annotElement.attribute(QStringLiteral("width")).toDouble());
            }
            if (m_annotElement.hasAttribute(QStringLiteral("innerColor"))) {
                ga->setGeometricalInnerColor(QColor(m_annotElement.attribute(QStringLiteral("innerColor"))));
            }
            // For click-point geometry tools (for example Redbeam Pattern Origin), preserve the
            // sized rect computed during interaction instead of collapsing back to a zero-size point.
            if (m_block) {
                rect.left = qMin(startpoint.x, point.x);
                rect.top = qMin(startpoint.y, point.y);
                rect.right = qMax(startpoint.x, point.x);
                rect.bottom = qMax(startpoint.y, point.y);
            }
        }

        m_creationCompleted = false;
        clicked = false;

        // safety check
        if (!ann) {
            return QList<Okular::Annotation *>();
        }

        // set common attributes
        ann->style().setColor(m_annotElement.hasAttribute(QStringLiteral("color")) ? m_annotElement.attribute(QStringLiteral("color")) : m_engineColor);
        if (m_annotElement.hasAttribute(QStringLiteral("opacity"))) {
            ann->style().setOpacity(m_annotElement.attribute(QStringLiteral("opacity"), QStringLiteral("1.0")).toDouble());
        }
        if (m_annotElement.hasAttribute(QStringLiteral("innerColor"))) {
            if (auto geomAnn = dynamic_cast<Okular::GeomAnnotation *>(ann)) {
                geomAnn->setGeometricalInnerColor(QColor(m_annotElement.attribute(QStringLiteral("innerColor"))));
            }
        }
        if (m_annotElement.hasAttribute(QStringLiteral("contents"))) {
            ann->setContents(m_annotElement.attribute(QStringLiteral("contents")));
        }
        if (m_annotElement.hasAttribute(QStringLiteral("uniqueName"))) {
            ann->setUniqueName(redbeamUniqueAnnotationName(m_annotElement.attribute(QStringLiteral("uniqueName")), pageView ? pageView->property("redbeamScopeId").toString() : QString()));
        }

        // set the bounding rectangle, and make sure that the newly created
        // annotation lies within the page by translating it if necessary
        if (rect.right > 1) {
            rect.left -= rect.right - 1;
            rect.right = 1;
        }
        if (rect.bottom > 1) {
            rect.top -= rect.bottom - 1;
            rect.bottom = 1;
        }

        if (redbeamIsMaskToolElement(m_annotElement) && (typeString == QLatin1String("GeomSquare") || typeString == QLatin1String("GeomCircle"))) {
            const int pageNumber = item() ? item()->pageNumber() : -1;
            const Redbeam::ScaleContext scaleContext = redbeamScaleContextForPageView(pageView, pageNumber);
            const double canonicalPageWidth = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : pagewidth;
            const double canonicalPageHeight = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : pageheight;
            ann->setContents(redbeamAreaContents(redbeamRectAreaPdfPointsSquared(rect, canonicalPageWidth, canonicalPageHeight), redbeamIsCutoutUniqueName(m_annotElement.attribute(QStringLiteral("uniqueName"))), pageView, pageNumber));
        }

        ann->setBoundingRectangle(rect);

        // return annotation
        return QList<Okular::Annotation *>() << ann;
    }

public:
    bool creationInProgress() const override
    {
        return clicked;
    }

protected:
    bool clicked;
    bool m_block;
    double xscale, yscale;
    Okular::NormalizedRect rect;
    Okular::NormalizedPoint startpoint;
    Okular::NormalizedPoint point;
    Okular::NormalizedPoint cursorPoint;
    Okular::NormalizedPoint snapPoint;
    bool pointSnapped = false;
    bool cursorPointValid = false;

private:
    QPixmap pixmap;
    QString hoverIconName, iconName;
    int size;
    double pagewidth, pageheight;
    bool center;
    PageView *pageView = nullptr;
};

class PickPointEngineSignature : public PickPointEngine
{
#if HAVE_NEW_SIGNATURE_API
public:
    explicit PickPointEngineSignature(SignaturePartUtils::SigningInformation *info)
        : PickPointEngine(nullptr, {})
        , m_page(nullptr)
        , m_aborted(false)
        , m_signingInformation(info)
    {
        m_block = true;
    }

    QRect event(EventType type, Button button, Modifiers modifiers, double nX, double nY, double xScale, double yScale, const Okular::Page *page) override
    {
        m_page = page;
        return PickPointEngine::event(type, button, modifiers, nX, nY, xScale, yScale, page);
    }

    QList<Okular::Annotation *> end() override
    {
        rect.left = qMin(startpoint.x, point.x);
        rect.top = qMin(startpoint.y, point.y);
        rect.right = qMax(startpoint.x, point.x);
        rect.bottom = qMax(startpoint.y, point.y);

        clicked = false;

        // find out annotation's type
        Okular::SignatureAnnotation *ann = new Okular::SignatureAnnotation();
        ann->setFlags(ann->flags() | Okular::Annotation::FixedRotation);

        const QString certSubjectCommonName = m_signingInformation->certificate->subjectInfo(Okular::CertificateInfo::CommonName, Okular::CertificateInfo::EmptyString::TranslatedNotAvailable);
        const QString datetime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss t"));
        const QString signatureText = i18n("Signed by: %1\n\nDate: %2", certSubjectCommonName, datetime);

        m_creationCompleted = false;
        clicked = false;
        // safety check
        if (!ann) {
            return QList<Okular::Annotation *>();
        }

        ann->setLeftText(certSubjectCommonName);
        ann->setText(signatureText);
        ann->setImagePath(m_signingInformation->backgroundImagePath);

#if HAVE_AUTOMATIC_SIGNATURE_FONT_SIZE
        // 0 means "Chose an appropriate size"
        ann->setLeftFontSize(0);
        ann->setFontSize(0);
#endif

        // set the bounding rectangle, and make sure that the newly created
        // annotation lies within the page by translating it if necessary
        if (rect.right > 1) {
            rect.left -= rect.right - 1;
            rect.right = 1;
        }
        if (rect.bottom > 1) {
            rect.top -= rect.bottom - 1;
            rect.bottom = 1;
        }
        ann->setBoundingRectangle(rect);

        return QList<Okular::Annotation *>() << ann;
    }

    bool isAccepted() const
    {
        return !m_aborted && !m_signingInformation->certificate->nickName().isEmpty();
    }

    bool isAborted() const
    {
        return m_aborted;
    }

private:
    const Okular::Page *m_page;

    bool m_aborted;
    SignaturePartUtils::SigningInformation *m_signingInformation;
#else
public:
    PickPointEngineSignature(Okular::Document *document, PageView *pageView, SignaturePartUtils::SigningInformation *info)
        : PickPointEngine(pageView, {})
        , m_document(document)
        , m_page(nullptr)
        , m_pageView(pageView)
        , m_startOver(false)
        , m_aborted(false)
        , m_signingInformation(info)
    {
        m_block = true;
    }

    QRect event(EventType type, Button button, Modifiers modifiers, double nX, double nY, double xScale, double yScale, const Okular::Page *page) override
    {
        m_page = page;
        return PickPointEngine::event(type, button, modifiers, nX, nY, xScale, yScale, page);
    }

    QList<Okular::Annotation *> end() override
    {
        m_startOver = false;
        rect.left = qMin(startpoint.x, point.x);
        rect.top = qMin(startpoint.y, point.y);
        rect.right = qMax(startpoint.x, point.x);
        rect.bottom = qMax(startpoint.y, point.y);

        // FIXME this is a bit arbitrary, try to figure out a better rule, potentially based in cm and not pixels?
        if (rect.width() * m_page->width() < 100 || rect.height() * m_page->height() < 100) {
            const KMessageBox::ButtonCode answer = KMessageBox::questionTwoActions(
                m_pageView,
                xi18nc("@info", "A signature of this size may be too small to read. If you would like to create a potentially more readable signature, press <interface>Start over</interface> and draw a bigger rectangle."),
                QString(),
                KGuiItem(i18nc("@action:button", "Start Over")),
                KGuiItem(i18nc("@action:button", "Sign")),
                QStringLiteral("TooSmallDigitalSignatureQuestion"));
            if (answer == KMessageBox::PrimaryAction) {
                m_startOver = true;
                return {};
            }
        }
        m_creationCompleted = false;
        clicked = false;

        return {};
    }

    bool isAccepted() const
    {
        return !m_aborted && !m_signingInformation->certificate->nickName().isEmpty();
    }

    bool userWantsToStartOver() const
    {
        return m_startOver;
    }

    bool isAborted() const
    {
        return m_aborted;
    }

    std::pair<Okular::SigningResult, QString> sign(const QString &newFilePath)
    {
        Okular::NewSignatureData data;
        data.setCertNickname(m_signingInformation->certificate->nickName());
        data.setCertSubjectCommonName(m_signingInformation->certificate->subjectInfo(Okular::CertificateInfo::CommonName, Okular::CertificateInfo::EmptyString::TranslatedNotAvailable));
        data.setPassword(m_signingInformation->certificatePassword);
        data.setDocumentPassword(m_signingInformation->documentPassword);
        data.setPage(m_page->number());
        data.setBoundingRectangle(rect);
        data.setReason(m_signingInformation->reason);
        data.setLocation(m_signingInformation->location);
        data.setBackgroundImagePath(m_signingInformation->backgroundImagePath);
        return m_document->sign(data, newFilePath);
    }

    SignaturePartUtils::SigningInformation *signingInformation() const
    {
        return m_signingInformation;
    }

private:
    Okular::Document *m_document;
    const Okular::Page *m_page;
    PageView *m_pageView;

    bool m_startOver;
    bool m_aborted;
    SignaturePartUtils::SigningInformation *m_signingInformation;
#endif
};

/** @short PolyLineEngine */
class PolyLineEngine : public AnnotatorEngine
{
public:
    explicit PolyLineEngine(const QDomElement &engineElement, PageView *pageView)
        : AnnotatorEngine(engineElement)
        , pointSnapped(false)
        , last(false)
        , m_pageView(pageView)
    {
        // parse engine specific attributes
        m_block = engineElement.attribute(QStringLiteral("block")) == QLatin1String("true");
        bool ok = true;
        // numofpoints represents the max number of points for the current
        // polygon/polyline, with a pair of exceptions:
        // -1 means: the polyline must close on the first point (polygon)
        // 0 means: construct as many points as you want, right-click
        //   to construct the last point
        numofpoints = engineElement.attribute(QStringLiteral("points")).toInt(&ok);
        if (!ok) {
            numofpoints = -1;
        }
    }

    static Okular::NormalizedPoint constrainAngle(const Okular::NormalizedPoint &p1, double x, double y, double xScale, double yScale, double angleIncrement)
    {
        // given the normalized point (x, y), return the closest point such that the line segment from p1 forms an angle
        // with the horizontal axis which is an integer multiple of angleIncrement on a reference area of size xScale x yScale
        double dist = sqrt(p1.distanceSqr(x, y, xScale, yScale));
        double angle = atan2((y - p1.y) * yScale, (x - p1.x) * xScale);
        double constrainedAngle = round(angle / angleIncrement) * angleIncrement;
        double offset = dist * sin(angle - constrainedAngle);
        x += offset * sin(constrainedAngle) / xScale;
        y -= offset * cos(constrainedAngle) / yScale;
        return Okular::NormalizedPoint(x, y);
    }

    static Okular::NormalizedPoint constrainOrthogonal(const Okular::NormalizedPoint &p1, double x, double y, double xScale, double yScale)
    {
        const double dx = (x - p1.x) * xScale;
        const double dy = (y - p1.y) * yScale;
        if (qAbs(dx) >= qAbs(dy)) {
            return Okular::NormalizedPoint(x, p1.y);
        }
        return Okular::NormalizedPoint(p1.x, y);
    }

    QRect event(EventType type, Button button, Modifiers modifiers, double nX, double nY, double xScale, double yScale, const Okular::Page *page) override
    {
        if (page) {
            pagewidth = page->width();
            pageheight = page->height();
        }

        const QRect oldOverlayRect = redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
        const QRect oldMovingRect = movingrect;

        const bool preferLinearSnap = m_engineElement.attribute(QStringLiteral("redbeamSnapMode")) == QLatin1String("line")
            || m_annotElement.attribute(QStringLiteral("uniqueName")).startsWith(QStringLiteral("redbeam-pattern-direction"));

        if (type == Move && button == None) {
            bool snapped = false;
            const Okular::NormalizedPoint hoverSnapPoint = redbeamSnapToPageContent(page, m_pageView, nX, nY, xScale, yScale, &snapped, false, "hover", preferLinearSnap);
            cursorPointValid = true;
            cursorPoint = Okular::NormalizedPoint(nX, nY);
            Okular::NormalizedPoint previewPoint = hoverSnapPoint;
            const bool constrainHover = (modifiers.constrainRatioAndAngle || (pressActive && pressConstrained)) && (!points.isEmpty() || pressActive);
            if (constrainHover) {
                const Okular::NormalizedPoint anchorPoint = points.isEmpty() ? newPoint : points.constLast();
                previewPoint = constrainOrthogonal(anchorPoint, hoverSnapPoint.x, hoverSnapPoint.y, xScale, yScale);
            }
            snapPoint = previewPoint;
            pointSnapped = snapped;
            if (snapped || constrainHover) {
                redbeamSnapLog(QStringLiteral("hover-snap polyline in=(%1,%2) out=(%3,%4) count=%5 constrained=%6 snapped=%7")
                                   .arg(nX, 0, 'f', 6)
                                   .arg(nY, 0, 'f', 6)
                                   .arg(previewPoint.x, 0, 'f', 6)
                                   .arg(previewPoint.y, 0, 'f', 6)
                                   .arg(points.count())
                                   .arg(constrainHover ? QStringLiteral("true") : QStringLiteral("false"))
                                   .arg(snapped ? QStringLiteral("true") : QStringLiteral("false")));
            }
            QList<Okular::NormalizedPoint> previewBasePoints = points;
            if (pressActive && previewBasePoints.isEmpty()) {
                previewBasePoints.append(pressPoint);
            }
            if (!previewBasePoints.isEmpty()) {
                movingpoint = previewPoint;
            }
            movingrect = redbeamPathRect(previewBasePoints, !previewBasePoints.isEmpty() ? &movingpoint : nullptr, xScale, yScale)
                         | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
            return oldOverlayRect | oldMovingRect | movingrect;
        }

        if (button != Left) {
            return oldOverlayRect | oldMovingRect | redbeamPathRect(points, points.isEmpty() ? nullptr : &movingpoint, xScale, yScale);
        }

        bool snapped = false;
        const char *phase = type == Press ? "press" : (type == Release ? "release" : "drag");
        const Okular::NormalizedPoint snappedPointLocal = redbeamSnapToPageContent(page, m_pageView, nX, nY, xScale, yScale, &snapped, type != Move, phase, preferLinearSnap);
        nX = snappedPointLocal.x;
        nY = snappedPointLocal.y;
        cursorPointValid = true;
        cursorPoint = Okular::NormalizedPoint(nX, nY);
        pointSnapped = snapped;
        snapPoint = snappedPointLocal;

        const bool polygonMode = numofpoints == -1;
        const bool constrainNow = modifiers.constrainRatioAndAngle || (pressActive && pressConstrained);
        const Okular::NormalizedPoint anchorPoint = points.isEmpty() ? newPoint : points.constLast();
        if (constrainNow && (!points.isEmpty() || pressActive)) {
            const Okular::NormalizedPoint constrainedPoint = constrainOrthogonal(anchorPoint, nX, nY, xScale, yScale);
            nX = constrainedPoint.x;
            nY = constrainedPoint.y;
            cursorPoint = constrainedPoint;
            snapPoint = constrainedPoint;
        }

        if (type == DoubleClick) {
            pressActive = false;
            pressConstrained = false;
            if (polygonMode) {
                const Okular::NormalizedPoint doubleClickPoint(nX, nY);
                if (points.count() >= 2 && redbeamDistanceInView(points.constLast(), doubleClickPoint, xScale, yScale) > redbeamClickToleranceView) {
                    points.append(doubleClickPoint);
                }
                if (points.count() >= 3) {
                    movingpoint = points.constFirst();
                    rect = redbeamPathRect(points, nullptr, xScale, yScale);
                    normRect = Okular::NormalizedRect(rect, xScale, yScale);
                    m_creationCompleted = true;
                    redbeamSnapLog(QStringLiteral("polygon-double-click-close point=(%1,%2) total=%3")
                                       .arg(doubleClickPoint.x, 0, 'f', 6)
                                       .arg(doubleClickPoint.y, 0, 'f', 6)
                                       .arg(points.count()));
                }
            }
            return oldOverlayRect | oldMovingRect | rect | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
        } else if (type == Press) {
            pressActive = true;
            pressConstrained = modifiers.constrainRatioAndAngle;
            pressPoint = Okular::NormalizedPoint(nX, nY);
            newPoint = pressPoint;
            movingpoint = pressPoint;
            redbeamSnapLog(QStringLiteral("polyline-press point=(%1,%2) snapped=%3 count=%4")
                               .arg(newPoint.x, 0, 'f', 6)
                               .arg(newPoint.y, 0, 'f', 6)
                               .arg(pointSnapped ? QStringLiteral("true") : QStringLiteral("false"))
                               .arg(points.count()));
        } else if (type == Move) {
            movingpoint = Okular::NormalizedPoint(nX, nY);
            movingrect = redbeamPathRect(points, &movingpoint, xScale, yScale)
                         | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
            return oldOverlayRect | oldMovingRect | movingrect;
        } else if (type == Release) {
            const Okular::NormalizedPoint releasePoint(nX, nY);
            const double dragDistanceView = redbeamDistanceInView(releasePoint, pressPoint, xScale, yScale);
            pressActive = false;
            pressConstrained = false;

            if (polygonMode && points.isEmpty() && dragDistanceView > redbeamClickToleranceView) {
                points = redbeamRectanglePolygon(pressPoint, releasePoint);
                movingpoint = points.constFirst();
                last = false;
                rect = redbeamPathRect(points, nullptr, xScale, yScale);
                normRect = Okular::NormalizedRect(rect, xScale, yScale);
                m_creationCompleted = true;
                redbeamSnapLog(QStringLiteral("polygon-drag-rectangle p1=(%1,%2) p2=(%3,%4) distView=%5")
                                   .arg(pressPoint.x, 0, 'f', 6)
                                   .arg(pressPoint.y, 0, 'f', 6)
                                   .arg(releasePoint.x, 0, 'f', 6)
                                   .arg(releasePoint.y, 0, 'f', 6)
                                   .arg(dragDistanceView, 0, 'f', 2));
                return oldOverlayRect | oldMovingRect | rect | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
            }

            if (!polygonMode && dragDistanceView > redbeamClickToleranceView) {
                movingpoint = releasePoint;
                if (numofpoints == 2 && points.isEmpty()) {
                    points = {pressPoint, releasePoint};
                    rect = redbeamPathRect(points, nullptr, xScale, yScale);
                    normRect = Okular::NormalizedRect(rect, xScale, yScale);
                    m_creationCompleted = true;
                    redbeamSnapLog(QStringLiteral("polyline-release drag-commit press=(%1,%2) release=(%3,%4) distView=%5 constrained=%6")
                                       .arg(pressPoint.x, 0, 'f', 6)
                                       .arg(pressPoint.y, 0, 'f', 6)
                                       .arg(releasePoint.x, 0, 'f', 6)
                                       .arg(releasePoint.y, 0, 'f', 6)
                                       .arg(dragDistanceView, 0, 'f', 2)
                                       .arg(constrainNow ? QStringLiteral("true") : QStringLiteral("false")));
                    return oldOverlayRect | oldMovingRect | rect | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
                }
                movingrect = redbeamPathRect(points, &movingpoint, xScale, yScale)
                             | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
                redbeamSnapLog(QStringLiteral("polyline-release drag-preview press=(%1,%2) release=(%3,%4) distView=%5 constrained=%6")
                                   .arg(pressPoint.x, 0, 'f', 6)
                                   .arg(pressPoint.y, 0, 'f', 6)
                                   .arg(releasePoint.x, 0, 'f', 6)
                                   .arg(releasePoint.y, 0, 'f', 6)
                                   .arg(dragDistanceView, 0, 'f', 2)
                                   .arg(constrainNow ? QStringLiteral("true") : QStringLiteral("false")));
                return oldOverlayRect | oldMovingRect | movingrect;
            }

            Okular::NormalizedPoint commitPoint = releasePoint;
            if (polygonMode && points.count() > 1 && redbeamDistanceInView(points[0], commitPoint, xScale, yScale) <= redbeamSnapPreviewRadiusView) {
                commitPoint = points[0];
                last = true;
            } else {
                points.append(commitPoint);
            }
            movingpoint = commitPoint;
            rect = redbeamPathRect(points, nullptr, xScale, yScale);
            normRect = Okular::NormalizedRect(rect, xScale, yScale);
            redbeamSnapLog(QStringLiteral("polyline-release commit=(%1,%2) closed=%3 total=%4")
                               .arg(commitPoint.x, 0, 'f', 6)
                               .arg(commitPoint.y, 0, 'f', 6)
                               .arg(last ? QStringLiteral("true") : QStringLiteral("false"))
                               .arg(points.count()));
            if (last || points.count() == numofpoints) {
                m_creationCompleted = true;
                last = false;
            }
        }

        return oldOverlayRect | oldMovingRect | rect | redbeamOverlayRect(cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
    }

    bool keyEvent(QKeyEvent *event) override
    {
        if (event->type() != QEvent::KeyPress || !(event == QKeySequence::Undo) || pressActive || points.isEmpty()) {
            return false;
        }

        points.removeLast();
        last = false;
        if (points.isEmpty()) {
            rect = QRect();
            normRect = Okular::NormalizedRect();
            movingpoint = cursorPointValid ? cursorPoint : Okular::NormalizedPoint();
        } else {
            const double xScale = item() ? item()->uncroppedWidth() : 1.0;
            const double yScale = item() ? item()->uncroppedHeight() : 1.0;
            movingpoint = points.constLast();
            rect = redbeamPathRect(points, nullptr, xScale, yScale);
            normRect = Okular::NormalizedRect(rect, xScale, yScale);
        }
        redbeamSnapLog(QStringLiteral("polyline-undo-point remaining=%1").arg(points.count()));
        return true;
    }

    void paint(QPainter *painter, double xScale, double yScale, const QRect & /*clipRect*/) override
    {
        const bool polygonMode = numofpoints == -1;
        const bool redbeamMaskTool = redbeamIsMaskToolElement(m_annotElement);
        const bool filledPolygon = polygonMode && m_annotElement.hasAttribute(QStringLiteral("innerColor")) && !redbeamMaskTool;

        QList<Okular::NormalizedPoint> previewPoints = points;
        bool rectangleDragPreview = false;
        if (pressActive && polygonMode && points.isEmpty() && redbeamDistanceInView(pressPoint, movingpoint, xScale, yScale) > redbeamClickToleranceView) {
            previewPoints = redbeamRectanglePolygon(pressPoint, movingpoint);
            rectangleDragPreview = true;
        } else if (!points.isEmpty()) {
            previewPoints.append(movingpoint);
        }

        if (!previewPoints.isEmpty()) {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(m_engineColor, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));

            if (filledPolygon && rectangleDragPreview && previewPoints.count() >= 3) {
                QColor fillColor(m_annotElement.attribute(QStringLiteral("innerColor")));
                const qreal opacity = m_annotElement.attribute(QStringLiteral("opacity"), QStringLiteral("0.20")).toDouble();
                const bool isCutout = redbeamIsCutoutUniqueName(m_annotElement.attribute(QStringLiteral("uniqueName")));
                fillColor.setAlphaF(qBound(0.04, opacity, 0.28));
                QPainterPath previewPath;
                previewPath.moveTo(previewPoints[0].x * xScale, previewPoints[0].y * yScale);
                for (int i = 1; i < previewPoints.count(); ++i) {
                    previewPath.lineTo(previewPoints[i].x * xScale, previewPoints[i].y * yScale);
                }
                previewPath.closeSubpath();
                painter->setBrush(isCutout ? QBrush(fillColor, Qt::BDiagPattern) : QBrush(fillColor));
                painter->drawPath(previewPath);
                painter->setBrush(Qt::NoBrush);
            }

            if (redbeamIsCutoutUniqueName(m_annotElement.attribute(QStringLiteral("uniqueName")))) {
                QPen cutoutPen = painter->pen();
                cutoutPen.setStyle(Qt::DashLine);
                cutoutPen.setDashPattern({6.0, 4.0});
                painter->setPen(cutoutPen);
            }

            for (int i = 1; i < previewPoints.count(); ++i) {
                painter->drawLine(QPointF(previewPoints[i - 1].x * xScale, previewPoints[i - 1].y * yScale), QPointF(previewPoints[i].x * xScale, previewPoints[i].y * yScale));
            }
            const bool closePreview = polygonMode && previewPoints.count() >= 3
                && (rectangleDragPreview || (!points.isEmpty() && redbeamDistanceInView(points.first(), movingpoint, xScale, yScale) <= redbeamSnapPreviewRadiusView));
            if (closePreview) {
                painter->drawLine(QPointF(previewPoints.last().x * xScale, previewPoints.last().y * yScale), QPointF(previewPoints.first().x * xScale, previewPoints.first().y * yScale));
            }
            painter->restore();
        }

        redbeamDrawOverlay(painter, cursorPoint, cursorPointValid, snapPoint, pointSnapped, xScale, yScale);
    }

    QList<Okular::Annotation *> end() override
    {
        m_creationCompleted = false;

        // find out annotation's description node
        if (m_annotElement.isNull()) {
            return QList<Okular::Annotation *>();
        }

        // find out annotation's type
        Okular::Annotation *ann = nullptr;
        const QString typeString = m_annotElement.attribute(QStringLiteral("type"));

        // create LineAnnotation from path
        if (typeString == QLatin1String("Line") || typeString == QLatin1String("Polyline") || typeString == QLatin1String("Polygon")) {
            if (points.count() < 2 || (numofpoints == -1 && points.count() < 3)) {
                return QList<Okular::Annotation *>();
            }

            // add note
            Okular::LineAnnotation *la = new Okular::LineAnnotation();
            ann = la;

            la->setLinePoints(points);

            if (numofpoints == -1) {
                la->setLineClosed(true);
                if (m_annotElement.hasAttribute(QStringLiteral("innerColor"))) {
                    la->setLineInnerColor(QColor(m_annotElement.attribute(QStringLiteral("innerColor"))));
                }
            } else if (numofpoints == 2) {
                if (m_annotElement.hasAttribute(QStringLiteral("leadFwd"))) {
                    la->setLineLeadingForwardPoint(m_annotElement.attribute(QStringLiteral("leadFwd")).toDouble());
                }
                if (m_annotElement.hasAttribute(QStringLiteral("leadBack"))) {
                    la->setLineLeadingBackwardPoint(m_annotElement.attribute(QStringLiteral("leadBack")).toDouble());
                }
            }
            if (m_annotElement.hasAttribute(QStringLiteral("startStyle"))) {
                la->setLineStartStyle((Okular::LineAnnotation::TermStyle)m_annotElement.attribute(QStringLiteral("startStyle")).toInt());
            }
            if (m_annotElement.hasAttribute(QStringLiteral("endStyle"))) {
                la->setLineEndStyle((Okular::LineAnnotation::TermStyle)m_annotElement.attribute(QStringLiteral("endStyle")).toInt());
            }
            if (m_annotElement.hasAttribute(QStringLiteral("showCaption"))) {
                la->setShowCaption(m_annotElement.attribute(QStringLiteral("showCaption")).toInt() != 0);
            }
            if (m_annotElement.hasAttribute(QStringLiteral("intent"))) {
                la->setLineIntent((Okular::LineAnnotation::LineIntent)m_annotElement.attribute(QStringLiteral("intent")).toInt());
            }
            if (m_annotElement.hasAttribute(QStringLiteral("contents"))) {
                la->setContents(m_annotElement.attribute(QStringLiteral("contents")));
            }

            la->setBoundingRectangle(normRect);
        }

        // safety check
        if (!ann) {
            return QList<Okular::Annotation *>();
        }

        if (m_annotElement.hasAttribute(QStringLiteral("width"))) {
            ann->style().setWidth(m_annotElement.attribute(QStringLiteral("width")).toDouble());
        }

        // set common attributes
        ann->style().setColor(m_annotElement.hasAttribute(QStringLiteral("color")) ? m_annotElement.attribute(QStringLiteral("color")) : m_engineColor);
        if (m_annotElement.hasAttribute(QStringLiteral("opacity"))) {
            ann->style().setOpacity(m_annotElement.attribute(QStringLiteral("opacity"), QStringLiteral("1.0")).toDouble());
        }
        if (m_annotElement.hasAttribute(QStringLiteral("uniqueName"))) {
            ann->setUniqueName(redbeamUniqueAnnotationName(m_annotElement.attribute(QStringLiteral("uniqueName")), m_pageView ? m_pageView->property("redbeamScopeId").toString() : QString()));
        }

        if (auto *lineAnn = dynamic_cast<Okular::LineAnnotation *>(ann)) {
            const QString measureKind = m_annotElement.attribute(QStringLiteral("redbeamMeasure"));
            const int pageNumber = item() ? item()->pageNumber() : -1;
            const Redbeam::ScaleContext scaleContext = redbeamScaleContextForPageView(m_pageView, pageNumber);
            const double canonicalPageWidth = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : pagewidth;
            const double canonicalPageHeight = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : pageheight;
            if (redbeamIsMaskToolElement(m_annotElement) && numofpoints == -1) {
                ann->setContents(redbeamAreaContents(redbeamPolygonAreaPdfPointsSquared(points, canonicalPageWidth, canonicalPageHeight), redbeamIsCutoutUniqueName(m_annotElement.attribute(QStringLiteral("uniqueName"))), m_pageView, pageNumber));
            } else if (measureKind == QLatin1String("calibration")) {
                const double pdfLength = redbeamPolylineLengthPdfPoints(points, false, canonicalPageWidth, canonicalPageHeight);
                bool ok = false;
                bool calibrated = false;
                double realFeet = 0.0;
                if (pdfLength > 0.0) {
                    const double currentFeetPerPoint = redbeamCalibrationFeetPerPdfPoint(m_pageView, pageNumber);
                    const QString defaultLength = currentFeetPerPoint > 0.0 ? redbeamFormatFeetInches(pdfLength * currentFeetPerPoint) : QStringLiteral("10'-0\"");
                    const QString entered = QInputDialog::getText(m_pageView,
                                                                  i18n("Calibrate Scale"),
                                                                  i18n("Enter the real-world length for this line (examples: 10'-0\", 12 ft, 3.5 m):"),
                                                                  QLineEdit::Normal,
                                                                  defaultLength,
                                                                  &ok);
                    if (ok && redbeamParseLengthFeet(entered, &realFeet)) {
                        redbeamSetCalibrationFeetPerPdfPoint(m_pageView, pageNumber, realFeet / pdfLength, QStringLiteral("pageview-manual-calibration"));
                        calibrated = true;
                    }
                }
                if (calibrated) {
                    ann->setContents(QStringLiteral("Redbeam Scale: %1").arg(redbeamFormatFeetInches(realFeet)));
                    lineAnn->setShowCaption(true);
                    KMessageBox::information(m_pageView,
                                             i18n("Scale calibrated: %1 (%2 LF). New Redbeam area, length, and dimension markups will use this scale.", redbeamFormatFeetInches(realFeet), redbeamFormatDecimal(realFeet, 2)),
                                             i18n("Redbeam Scale"));
                } else {
                    ann->setContents(QStringLiteral("Redbeam Scale: not calibrated"));
                    lineAnn->setShowCaption(true);
                }
            } else if (measureKind == QLatin1String("length")) {
                ann->setContents(redbeamLengthContents(redbeamPolylineLengthPdfPoints(points, false, canonicalPageWidth, canonicalPageHeight), QStringLiteral("Length"), m_pageView, pageNumber));
                lineAnn->setShowCaption(true);
            } else if (measureKind == QLatin1String("dimension")) {
                ann->setContents(redbeamLengthContents(redbeamPolylineLengthPdfPoints(points, false, canonicalPageWidth, canonicalPageHeight), QStringLiteral("Dimension"), m_pageView, pageNumber));
                lineAnn->setShowCaption(true);
            }
        }
        // return annotation

        return QList<Okular::Annotation *>() << ann;
    }

public:
    bool creationInProgress() const override
    {
        return pressActive || !points.isEmpty();
    }

private:
    QList<Okular::NormalizedPoint> points;
    Okular::NormalizedPoint newPoint;
    Okular::NormalizedPoint pressPoint;
    Okular::NormalizedPoint movingpoint;
    Okular::NormalizedPoint cursorPoint;
    Okular::NormalizedPoint snapPoint;
    QRect rect;
    QRect movingrect;
    Okular::NormalizedRect normRect;
    bool m_block;
    bool pointSnapped;
    bool last;
    bool pressActive = false;
    bool pressConstrained = false;
    bool cursorPointValid = false;
    int numofpoints;
    double pagewidth = 1.0;
    double pageheight = 1.0;
    PageView *m_pageView = nullptr;
};

/** @short TextSelectorEngine */
class TextSelectorEngine : public AnnotatorEngine
{
public:
    TextSelectorEngine(const QDomElement &engineElement, PageView *pageView)
        : AnnotatorEngine(engineElement)
        , m_pageView(pageView)
    {
        // parse engine specific attributes
    }

    QRect event(EventType type, Button button, Modifiers /*modifiers*/, double nX, double nY, double xScale, double yScale, const Okular::Page * /*page*/) override
    {
        // only proceed if pressing left button
        if (button != Left) {
            return QRect();
        }

        if (type == Press) {
            lastPoint.x = nX;
            lastPoint.y = nY;
            const QRect oldrect = rect;
            rect = QRect();
            return oldrect;
        } else if (type == Move) {
            if (item()) {
                const QPoint selectionStart((int)(lastPoint.x * item()->uncroppedWidth()), (int)(lastPoint.y * item()->uncroppedHeight()));
                const QPoint selectionEnd((int)(nX * item()->uncroppedWidth()), (int)(nY * item()->uncroppedHeight()));
                selection.reset();
                std::unique_ptr<Okular::RegularAreaRect> newselection = m_pageView->textSelectionForItem(item(), selectionStart, selectionEnd);
                if (newselection && !newselection->isEmpty()) {
                    const QList<QRect> geom = newselection->geometry((int)xScale, (int)yScale);
                    QRect newrect;
                    for (const QRect &r : geom) {
                        if (newrect.isNull()) {
                            newrect = r;
                        } else {
                            newrect |= r;
                        }
                    }
                    rect |= newrect;
                    selection = std::move(newselection);
                }
            }
        } else if (type == Release) {
            m_creationCompleted = true;
        }
        return rect;
    }

    void paint(QPainter *painter, double xScale, double yScale, const QRect & /*clipRect*/) override
    {
        if (selection) {
            painter->setPen(Qt::NoPen);
            QColor col = m_engineColor;
            col.setAlphaF(0.5);
            painter->setBrush(col);
            for (const Okular::NormalizedRect &r : std::as_const(*selection)) {
                painter->drawRect(r.geometry((int)xScale, (int)yScale));
            }
        }
    }

    QList<Okular::Annotation *> end() override
    {
        m_creationCompleted = false;

        // safety checks
        if (m_annotElement.isNull() || !selection) {
            return QList<Okular::Annotation *>();
        }

        // find out annotation's type
        Okular::Annotation *ann = nullptr;
        const QString typeString = m_annotElement.attribute(QStringLiteral("type"));

        Okular::HighlightAnnotation::HighlightType type = Okular::HighlightAnnotation::Highlight;
        bool typevalid = false;
        // create HighlightAnnotation's from the selected area
        if (typeString == QLatin1String("Highlight")) {
            type = Okular::HighlightAnnotation::Highlight;
            typevalid = true;
        } else if (typeString == QLatin1String("Squiggly")) {
            type = Okular::HighlightAnnotation::Squiggly;
            typevalid = true;
        } else if (typeString == QLatin1String("Underline")) {
            type = Okular::HighlightAnnotation::Underline;
            typevalid = true;
        } else if (typeString == QLatin1String("StrikeOut")) {
            type = Okular::HighlightAnnotation::StrikeOut;
            typevalid = true;
        }
        if (typevalid) {
            Okular::HighlightAnnotation *ha = new Okular::HighlightAnnotation();
            ha->setHighlightType(type);
            ha->setBoundingRectangle(Okular::NormalizedRect(rect, item()->uncroppedWidth(), item()->uncroppedHeight()));
            for (const Okular::NormalizedRect &r : std::as_const(*selection)) {
                Okular::HighlightAnnotation::Quad q;
                q.setCapStart(false);
                q.setCapEnd(false);
                q.setFeather(1.0);
                q.setPoint(Okular::NormalizedPoint(r.left, r.bottom), 0);
                q.setPoint(Okular::NormalizedPoint(r.right, r.bottom), 1);
                q.setPoint(Okular::NormalizedPoint(r.right, r.top), 2);
                q.setPoint(Okular::NormalizedPoint(r.left, r.top), 3);
                ha->highlightQuads().append(q);
            }
            ann = ha;
        }

        selection.reset();

        // safety check
        if (!ann) {
            return QList<Okular::Annotation *>();
        }

        // set common attributes
        ann->style().setColor(m_annotElement.hasAttribute(QStringLiteral("color")) ? m_annotElement.attribute(QStringLiteral("color")) : m_engineColor);
        if (m_annotElement.hasAttribute(QStringLiteral("opacity"))) {
            ann->style().setOpacity(m_annotElement.attribute(QStringLiteral("opacity"), QStringLiteral("1.0")).toDouble());
        }
        if (m_annotElement.hasAttribute(QStringLiteral("contents"))) {
            ann->setContents(m_annotElement.attribute(QStringLiteral("contents")));
        }
        if (m_annotElement.hasAttribute(QStringLiteral("uniqueName"))) {
            ann->setUniqueName(redbeamUniqueAnnotationName(m_annotElement.attribute(QStringLiteral("uniqueName")), m_pageView ? m_pageView->property("redbeamScopeId").toString() : QString()));
        }

        // return annotations
        return QList<Okular::Annotation *>() << ann;
    }

    QCursor cursor() const override
    {
        return Qt::IBeamCursor;
    }

private:
    // data
    PageView *m_pageView;
    // TODO: support more pages
    std::unique_ptr<Okular::RegularAreaRect> selection;
    Okular::NormalizedPoint lastPoint;
    QRect rect;
};

/** @short AnnotationTools*/
class AnnotationTools
{
public:
    AnnotationTools()
        : m_toolsCount(0)
    {
    }

    void setTools(const QStringList &tools)
    {
        // Populate m_toolsDefinition
        m_toolsCount = 0;
        m_toolsDefinition.clear();
        QDomElement root = m_toolsDefinition.createElement(QStringLiteral("root"));
        m_toolsDefinition.appendChild(root);
        for (const QString &toolXml : tools) {
            QDomDocument entryParser;
            if (entryParser.setContent(toolXml)) {
                root.appendChild(m_toolsDefinition.importNode(entryParser.documentElement(), true));
                m_toolsCount++;
            } else {
                qCWarning(OkularUiDebug) << "Skipping malformed tool XML in AnnotationTools setting";
            }
        }
    }

    QStringList toStringList()
    {
        QStringList tools;
        QDomElement toolElement = m_toolsDefinition.documentElement().firstChildElement();
        QString str;
        QTextStream stream(&str);
        while (!toolElement.isNull()) {
            str.clear();
            toolElement.save(stream, -1 /* indent disabled */);
            tools << str;
            toolElement = toolElement.nextSiblingElement();
        }
        return tools;
    }

    QDomElement tool(int toolId)
    {
        QDomElement toolElement = m_toolsDefinition.documentElement().firstChildElement();
        while (!toolElement.isNull() && toolElement.attribute(QStringLiteral("id")).toInt() != toolId) {
            toolElement = toolElement.nextSiblingElement();
        }
        return toolElement; // can return a null element
    }

    void appendTool(QDomElement toolElement)
    {
        toolElement = toolElement.cloneNode().toElement();
        toolElement.setAttribute(QStringLiteral("id"), ++m_toolsCount);
        m_toolsDefinition.documentElement().appendChild(toolElement);
    }

    bool updateTool(QDomElement newToolElement, int toolId)
    {
        QDomElement toolElement = tool(toolId);
        if (toolElement.isNull()) {
            return false;
        }
        newToolElement = newToolElement.cloneNode().toElement();
        newToolElement.setAttribute(QStringLiteral("id"), toolId);
        QDomNode oldTool = m_toolsDefinition.documentElement().replaceChild(newToolElement, toolElement);
        return !oldTool.isNull();
    }

    int findToolId(const QString &type)
    {
        int toolId = -1;
        if (type.isEmpty()) {
            return -1;
        }
        // FIXME: search from left. currently searching from right side as a workaround to avoid matching
        // straight line tools to the arrow tool, which is also of type straight-line
        QDomElement toolElement = m_toolsDefinition.documentElement().lastChildElement();
        while (!toolElement.isNull() && toolElement.attribute(QStringLiteral("type")) != type) {
            toolElement = toolElement.previousSiblingElement();
        }
        if (!toolElement.isNull() && toolElement.hasAttribute(QStringLiteral("id"))) {
            bool ok;
            toolId = toolElement.attribute(QStringLiteral("id")).toInt(&ok);
            if (!ok) {
                return -1;
            }
        }
        return toolId;
    }

private:
    QDomDocument m_toolsDefinition;
    int m_toolsCount;
};

/** PageViewAnnotator **/
const int PageViewAnnotator::STAMP_TOOL_ID = 16;

static QStringList redbeamScopeToolDefinitions()
{
    return {
        QStringLiteral("<tool default=\"true\" id=\"1\" name=\"Redbeam Scope Area Shape\" type=\"polygon\"><engine color=\"#007eee\" points=\"-1\" type=\"PolyLine\"><annotation color=\"#ff007eee\" contents=\"Redbeam Polygon Area\" innerColor=\"#007eee\" opacity=\"0.20\" type=\"Line\" uniqueName=\"redbeam-area-polygon\" width=\"2\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"2\" name=\"Redbeam Scope Cutout Shape\" type=\"polygon\"><engine color=\"#ff6a00\" points=\"-1\" type=\"PolyLine\"><annotation color=\"#ffff6a00\" contents=\"Redbeam Polygon Cutout\" innerColor=\"#ff6a00\" opacity=\"0.20\" type=\"Line\" uniqueName=\"redbeam-cutout-polygon\" width=\"2\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"3\" name=\"Redbeam Scope Pattern Origin\" type=\"ellipse\"><engine color=\"#00a651\" center=\"true\" size=\"10\" type=\"PickPoint\"><annotation color=\"#ff00a651\" contents=\"Redbeam Pattern Origin\" innerColor=\"#00a651\" opacity=\"0.95\" type=\"GeomCircle\" uniqueName=\"redbeam-pattern-origin\" width=\"1.5\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"4\" name=\"Redbeam Scope Orientation\" type=\"straight-line\"><engine color=\"#8a2be2\" points=\"2\" redbeamSnapMode=\"line\" type=\"PolyLine\"><annotation color=\"#ff8a2be2\" contents=\"Redbeam Orientation\" type=\"Line\" uniqueName=\"redbeam-pattern-direction\" width=\"2\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"5\" name=\"Redbeam Scope Polygon Markup\" type=\"polygon\"><engine color=\"#2d9cdb\" points=\"-1\" type=\"PolyLine\"><annotation color=\"#ff2d9cdb\" contents=\"Redbeam Polygon Markup\" innerColor=\"#2d9cdb\" opacity=\"0.22\" type=\"Line\" uniqueName=\"redbeam-markup-polygon\" width=\"2\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"6\" name=\"Redbeam Scope Text Highlight\" type=\"highlight\"><engine color=\"#2d9cdb\" type=\"TextSelector\"><annotation color=\"#ff2d9cdb\" contents=\"Redbeam Text Highlight\" opacity=\"0.35\" type=\"Highlight\" uniqueName=\"redbeam-markup-highlight\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"7\" name=\"Redbeam Scope Text Callout\" type=\"typewriter\"><engine color=\"#2d9cdb\" block=\"true\" type=\"PickPoint\"><annotation color=\"#ff2d9cdb\" opacity=\"0.18\" textColor=\"#000000\" type=\"Callout\" uniqueName=\"redbeam-markup-callout\" width=\"1.2\" font=\"Noto Sans,10,-1,5,50,0,0,0,0,0,Regular\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"8\" name=\"Redbeam Scope Linear Takeoff\" type=\"straight-line\"><engine color=\"#2d9cdb\" points=\"2\" redbeamSnapMode=\"line\" type=\"PolyLine\"><annotation color=\"#ff2d9cdb\" contents=\"Redbeam Linear Takeoff\" type=\"Line\" uniqueName=\"redbeam-markup-linear\" width=\"2\"/></engine></tool>"),
        QStringLiteral("<tool default=\"true\" id=\"9\" name=\"Redbeam Scope Count Takeoff\" type=\"ellipse\"><engine color=\"#2d9cdb\" center=\"true\" size=\"9\" type=\"PickPoint\"><annotation color=\"#ff2d9cdb\" contents=\"Redbeam Count Takeoff\" innerColor=\"#2d9cdb\" opacity=\"0.95\" type=\"GeomCircle\" uniqueName=\"redbeam-markup-count\" width=\"1.5\"/></engine></tool>"),
    };
}

PageViewAnnotator::PageViewAnnotator(PageView *parent, Okular::Document *storage)
    : QObject(parent)
    , m_document(storage)
    , m_pageView(parent)
    , m_actionHandler(nullptr)
    , m_engine(nullptr)
    , m_builtinToolsDefinition(nullptr)
    , m_quickToolsDefinition(nullptr)
    , m_redbeamScopeToolsDefinition(nullptr)
    , m_continuousMode(true)
    , m_constrainRatioAndAngle(false)
    , m_signatureMode(false)
    , m_lastToolsDefinition(nullptr)
    , m_lastToolId(-1)
    , m_lockedItem(nullptr)
{
    reparseConfig();
    reparseBuiltinToolsConfig();
    reparseQuickToolsConfig();
    m_redbeamScopeToolsDefinition = new AnnotationTools();
    m_redbeamScopeToolsDefinition->setTools(redbeamScopeToolDefinitions());
    connect(Okular::Settings::self(), &Okular::Settings::builtinAnnotationToolsChanged, this, &PageViewAnnotator::reparseBuiltinToolsConfig);
    connect(Okular::Settings::self(), &Okular::Settings::quickAnnotationToolsChanged, this, &PageViewAnnotator::reparseQuickToolsConfig, Qt::QueuedConnection);
}

void PageViewAnnotator::reparseConfig()
{
    m_continuousMode = Okular::Settings::annotationContinuousMode();

    if (Okular::Settings::identityAuthor().isEmpty()) {
        detachAnnotation();
    }
}

void PageViewAnnotator::reparseBuiltinToolsConfig()
{
    // Read tool list from configuration. It's a list of XML <tool></tool> elements
    if (!m_builtinToolsDefinition) {
        m_builtinToolsDefinition = new AnnotationTools();
    }
    m_builtinToolsDefinition->setTools(Okular::Settings::builtinAnnotationTools());

    if (m_actionHandler) {
        m_actionHandler->reparseBuiltinToolsConfig();
    }
}

void PageViewAnnotator::reparseQuickToolsConfig()
{
    // Read tool list from configuration. It's a list of XML <tool></tool> elements
    if (!m_quickToolsDefinition) {
        m_quickToolsDefinition = new AnnotationTools();
    }
    m_quickToolsDefinition->setTools(Okular::Settings::quickAnnotationTools());

    if (m_actionHandler) {
        m_actionHandler->reparseQuickToolsConfig();
    }
}

PageViewAnnotator::~PageViewAnnotator()
{
    delete m_engine;
    delete m_builtinToolsDefinition;
    delete m_quickToolsDefinition;
    delete m_redbeamScopeToolsDefinition;
}

void PageViewAnnotator::setSignatureMode(bool enabled)
{
    m_signatureMode = enabled;
}

bool PageViewAnnotator::signatureMode() const
{
    return m_signatureMode;
}

void PageViewAnnotator::startSigning(SignaturePartUtils::SigningInformation *info)
{
    m_signatureMode = true;
#if HAVE_NEW_SIGNATURE_API
    m_engine = new PickPointEngineSignature(info);
#else
    m_engine = new PickPointEngineSignature(m_document, m_pageView, info);
#endif
}

bool PageViewAnnotator::active() const
{
    return (m_engine != nullptr) || m_signatureMode;
}

bool PageViewAnnotator::annotating() const
{
    return active() && m_lockedItem;
}

bool PageViewAnnotator::annotationInProgress() const
{
    return m_engine && m_lockedItem && m_engine->creationInProgress();
}

QCursor PageViewAnnotator::cursor() const
{
    return m_engine ? m_engine->cursor() : Qt::CrossCursor;
}

void PageViewAnnotator::resetSnapAfterViewTransform()
{
    if (!m_engine) {
        return;
    }
    if (m_lastDrawnRect.isValid()) {
        m_pageView->viewport()->update(m_lastDrawnRect.translated(-m_pageView->contentAreaPosition()));
        m_lastDrawnRect = QRect();
    }
    m_lockedItem = nullptr;
    m_engine->setItem(nullptr);
    redbeamSnapLog(QStringLiteral("snap-reset view-transform"));
}

QRect PageViewAnnotator::performRouteMouseOrTabletEvent(const AnnotatorEngine::EventType eventType, const AnnotatorEngine::Button button, const AnnotatorEngine::Modifiers modifiers, const QPointF pos, PageViewItem *item)
{
    // creationCompleted is intended to be set by event(), handled subsequently by end(), and cleared within end().
    // If it's set here, we recursed for some reason (e.g., stacked event loop).
    // Just bail out, all we want to do is already on stack.
    if (m_engine && m_engine->creationCompleted()) {
        return QRect();
    }

    // if the right mouse button was pressed, we simply do nothing. In this way, we are still editing the annotation
    // and so this function will receive and process the right mouse button release event too. If we detach now the annotation tool,
    // the release event will be processed by the PageView class which would create the annotation property widget, and we do not want this.
    if (button == AnnotatorEngine::Right) {
        if (eventType == AnnotatorEngine::Release) {
            detachAnnotation();
        }
        return QRect();
    }

    // 1. lock engine to current item. Redbeam: also allow a hover lock so
    // snap targets can be previewed before the first click.
    if ((!m_lockedItem && (eventType == AnnotatorEngine::Press || (eventType == AnnotatorEngine::Move && button == AnnotatorEngine::None && item)))
        || (eventType == AnnotatorEngine::Move && button == AnnotatorEngine::None && item && item != m_lockedItem)) {
        m_lockedItem = item;
        m_engine->setItem(m_lockedItem);
    }
    if (!m_lockedItem) {
        return QRect();
    }

    // find out normalized mouse coords inside current item
    const QRect &itemRect = m_lockedItem->uncroppedGeometry();
    const QPointF eventPos = m_pageView->contentAreaPoint(pos);
    const double nX = qBound(0.0, m_lockedItem->absToPageX(eventPos.x()), 1.0);
    const double nY = qBound(0.0, m_lockedItem->absToPageY(eventPos.y()), 1.0);

    QRect modifiedRect;

    // 2. use engine to perform operations
    const QRect paintRect = m_engine->event(eventType, button, modifiers, nX, nY, itemRect.width(), itemRect.height(), m_lockedItem->page());

    // 3. update absolute extents rect and send paint event(s)
    if (paintRect.isValid()) {
        // 3.1. unite old and new painting regions
        QRegion compoundRegion(m_lastDrawnRect);
        m_lastDrawnRect = paintRect;
        m_lastDrawnRect.translate(itemRect.left(), itemRect.top());
        // 3.2. decompose paint region in rects and send paint events
        const QRegion rgn = compoundRegion.united(m_lastDrawnRect);
        const QPoint areaPos = m_pageView->contentAreaPosition();
        for (const QRect &r : rgn) {
            m_pageView->viewport()->update(r.translated(-areaPos));
        }
        modifiedRect = compoundRegion.boundingRect() | m_lastDrawnRect;
    }

    // 4. if engine has finished, apply Annotation to the page
    if (m_engine->creationCompleted()) {
        // apply engine data to the Annotation's and reset engine
        const QList<Okular::Annotation *> annotations = m_engine->end();
        // attach the newly filled annotations to the page
        for (Okular::Annotation *annotation : annotations) {
            if (!annotation) {
                continue;
            }

            annotation->setCreationDate(QDateTime::currentDateTime());
            annotation->setModificationDate(QDateTime::currentDateTime());
            annotation->setAuthor(Okular::Settings::identityAuthor());
            if (auto *direction = dynamic_cast<Okular::LineAnnotation *>(annotation); direction && direction->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction"))) {
                const RedbeamOrientationAssignment assignment = redbeamReplaceExistingDirectionsForNewDirection(
                    m_document,
                    m_lockedItem->pageNumber(),
                    direction,
                    m_redbeamOrientationTargetAreaName,
                    m_redbeamOrientationTargetPage,
                    m_redbeamOrientationTargetsScope);
                if (assignment == RedbeamOrientationAssignment::InvalidArea) {
                    delete annotation;
                    m_pageView->displayMessage(i18n("Area orientation not placed."),
                                               i18n("Draw on the same page as the selected area, or choose Page Orientation."),
                                               PageViewMessage::Warning,
                                               4500);
                    continue;
                }
                const bool areaOrientation = assignment == RedbeamOrientationAssignment::Area;
                const bool scopeOrientation = assignment == RedbeamOrientationAssignment::Scope;
                m_pageView->displayMessage(areaOrientation ? i18n("Area orientation set.")
                                                           : scopeOrientation ? i18n("Scope default orientation set.") : i18n("Page orientation set."),
                                           areaOrientation ? i18n("This orientation applies only to the selected area.")
                                                           : scopeOrientation ? i18n("This orientation applies to every marked page without a Page or Area override.")
                                                                              : i18n("This orientation applies to areas on this page without an area override."),
                                           PageViewMessage::Info,
                                           3200);
            }
            m_document->addPageAnnotation(m_lockedItem->pageNumber(), annotation);

#if HAVE_NEW_SIGNATURE_API
            if (auto signatureAnnotation = dynamic_cast<Okular::SignatureAnnotation *>(annotation)) {
                m_pageView->startSigning(signatureAnnotation);
                // We cannot undo adding a signature annotation
                // clear the undo stack so we don't offer it to the user
                m_document->clearHistory();
            }
#endif

            if (annotation->openDialogAfterCreation()) {
                m_pageView->openAnnotationWindow(annotation, m_lockedItem->pageNumber());
            }
        }

        if (signatureMode()) {
            const auto signEngine = static_cast<PickPointEngineSignature *>(m_engine);

#if !HAVE_NEW_SIGNATURE_API
            if (signEngine->userWantsToStartOver()) {
                auto singingInfo = signEngine->signingInformation();
                delete m_engine;
                m_engine = new PickPointEngineSignature(m_document, m_pageView, singingInfo);
                return {};
            } else if (signEngine->isAccepted()) {
                const QString newFilePath = SignaturePartUtils::getFileNameForNewSignedFile(m_pageView, m_document);

                if (!newFilePath.isEmpty()) {
                    const std::pair<Okular::SigningResult, QString> result = static_cast<PickPointEngineSignature *>(m_engine)->sign(newFilePath);
                    switch (result.first) {
                    case Okular::SigningSuccess: {
                        Q_EMIT m_pageView->requestOpenNewlySignedFile(newFilePath, m_lockedItem->pageNumber() + 1);
                        break;
                    }
                    case Okular::FieldAlreadySigned: // We should not end up here
                    case Okular::KeyMissing:         // unless the user modified the key store after opening the dialog, this should not happen
                    case Okular::InternalSigningError:
                        KMessageBox::detailedError(m_pageView, errorString(result.first, static_cast<int>(result.first)), result.second);
                        break;
                    case Okular::GenericSigningError:
                        KMessageBox::detailedError(m_pageView, errorString(result.first, newFilePath), result.second);
                        break;
                    case Okular::UserCancelled:
                        break;
                    case Okular::BadPassphrase:
                        KMessageBox::detailedError(m_pageView, errorString(result.first, {}), result.second);
                        break;
                    case Okular::SignatureWriteFailed:
                        KMessageBox::detailedError(m_pageView, errorString(result.first, newFilePath), result.second);
                        break;
                    }
                }
                // Exit the signature mode.
                setSignatureMode(false);
                selectBuiltinTool(-1, ShowTip::No);
            }
#else
            if (signEngine->isAccepted()) {
                // Exit the signature mode.
                setSignatureMode(false);
                selectBuiltinTool(-1, ShowTip::No);
            }
#endif

            else if (signEngine->isAborted()) {
                // Exit the signature mode.
                setSignatureMode(false);
                selectBuiltinTool(-1, ShowTip::No);
            }
            m_continuousMode = false;
        }

        if (m_continuousMode) {
            selectLastTool();
        } else {
            detachAnnotation();
        }
    }

    return modifiedRect;
}

QRect PageViewAnnotator::routeMouseEvent(QMouseEvent *e, PageViewItem *item)
{
    // Move events arrive at cursor rate; logging (and flushing) each one
    // stalls drawing. Only presses/releases carry diagnostic value.
    if (e->type() != QEvent::MouseMove) {
        redbeamSnapLog(QStringLiteral("route-mouse-event type=%1 button=%2 item=%3 active=%4 engine=%5")
                           .arg(int(e->type()))
                           .arg(int(e->button()))
                           .arg(item ? QStringLiteral("yes") : QStringLiteral("no"))
                           .arg(active() ? QStringLiteral("true") : QStringLiteral("false"))
                           .arg(m_engine ? QStringLiteral("set") : QStringLiteral("null")));
    }
    AnnotatorEngine::EventType eventType;
    AnnotatorEngine::Button button;
    AnnotatorEngine::Modifiers modifiers;

    // figure out the event type and button
    AnnotatorEngine::decodeEvent(e, &eventType, &button);

    // Redbeam: Shift should always force constrained lines; the toolbar action can also keep constraints on.
    modifiers.constrainRatioAndAngle = (bool(constrainRatioAndAngleActive()) || bool(e->modifiers() & Qt::ShiftModifier));

    return performRouteMouseOrTabletEvent(eventType, button, modifiers, e->position(), item);
}

QRect PageViewAnnotator::routeTabletEvent(QTabletEvent *e, PageViewItem *item, const QPoint localOriginInGlobal)
{
    // Unlike routeMouseEvent, routeTabletEvent must explicitly ignore events it doesn't care about so that
    // the corresponding mouse event will later be delivered.
    if (!item) {
        e->ignore();
        return QRect();
    }

    AnnotatorEngine::EventType eventType;
    AnnotatorEngine::Button button;
    AnnotatorEngine::Modifiers modifiers;

    // figure out the event type and button
    AnnotatorEngine::decodeEvent(e, &eventType, &button);

    // Redbeam: Shift should always force constrained lines; the toolbar action can also keep constraints on.
    modifiers.constrainRatioAndAngle = (bool(constrainRatioAndAngleActive()) || bool(e->modifiers() & Qt::ShiftModifier));

    const QPointF globalPosF = e->globalPosition();
    const QPointF localPosF = globalPosF - localOriginInGlobal;
    return performRouteMouseOrTabletEvent(eventType, button, modifiers, localPosF, item);
}

bool PageViewAnnotator::routeKeyEvent(QKeyEvent *event)
{
    if (m_engine && m_engine->keyEvent(event)) {
        if (m_lastDrawnRect.isValid()) {
            m_pageView->viewport()->update(m_lastDrawnRect.translated(-m_pageView->contentAreaPosition()).adjusted(-6, -6, 6, 6));
        } else {
            m_pageView->viewport()->update();
        }
        return true;
    }
    if (event->key() == Qt::Key_Escape) {
        detachAnnotation();
        return true;
    }
    return false;
}

bool PageViewAnnotator::routePaints(const QRect wantedRect) const
{
    return m_engine && m_lockedItem && (!m_lastDrawnRect.isValid() || wantedRect.intersects(m_lastDrawnRect.adjusted(-6, -6, 6, 6)));
}

void PageViewAnnotator::routePaint(QPainter *painter, const QRect paintRect)
{
    // if there's no locked item, then there's no decided place to draw on
    if (!m_lockedItem) {
        return;
    }

#ifndef NDEBUG
    // [DEBUG] draw the paint region if enabled
    if (Okular::Settings::debugDrawAnnotationRect()) {
        painter->drawRect(paintRect);
    }
#endif
    // move painter to current itemGeometry rect
    const QRect &itemRect = m_lockedItem->uncroppedGeometry();
    painter->save();
    painter->translate(itemRect.topLeft());
    // TODO: Clip annotation painting to cropped page.

    // transform cliprect from absolute to item relative coords
    QRect annotRect = paintRect.intersected(m_lastDrawnRect);
    annotRect.translate(-itemRect.topLeft());

    // use current engine for painting (in virtual page coordinates)
    m_engine->paint(painter, m_lockedItem->uncroppedWidth(), m_lockedItem->uncroppedHeight(), annotRect);
    painter->restore();
}

void PageViewAnnotator::selectBuiltinTool(int toolId, ShowTip showTip)
{
    selectTool(m_builtinToolsDefinition, toolId, showTip);
}

bool PageViewAnnotator::activateBuiltinTool(int toolId, ShowTip showTip)
{
    if (m_actionHandler && m_actionHandler->activateBuiltinTool(toolId)) {
        return active();
    }

    selectBuiltinTool(toolId, showTip);
    return active();
}

void PageViewAnnotator::setRedbeamOrientationTarget(RedbeamOrientationTarget target)
{
    m_redbeamOrientationTarget = target;
}

void PageViewAnnotator::selectRedbeamScopeTool(RedbeamScopeTool tool, ShowTip showTip)
{
    if (tool == RedbeamScopeTool::PatternDirection) {
        m_redbeamOrientationTargetAreaName.clear();
        m_redbeamOrientationTargetPage = -1;
        m_redbeamOrientationTargetsScope = m_redbeamOrientationTarget == RedbeamOrientationTarget::Scope;
        if (m_redbeamOrientationTarget != RedbeamOrientationTarget::Page && !m_redbeamOrientationTargetsScope && m_pageView) {
            const QString candidateName = m_pageView->property("redbeamSelectedAreaUniqueName").toString();
            const int candidatePage = m_pageView->property("redbeamSelectedAreaPage").toInt();
            const QString scopeSlug = redbeamScopeSlug(m_redbeamScopeId);
            const QString scopeNeedle = QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-');
            const Okular::Page *candidateDocumentPage = m_document && candidatePage >= 0 ? m_document->page(candidatePage) : nullptr;
            const Okular::Annotation *candidateArea = candidateDocumentPage ? candidateDocumentPage->annotation(candidateName) : nullptr;
            if (!scopeSlug.isEmpty() && candidateArea && candidateName.startsWith(QStringLiteral("redbeam-area-")) && candidateName.contains(scopeNeedle)) {
                m_redbeamOrientationTargetAreaName = candidateName;
                m_redbeamOrientationTargetPage = candidatePage;
            }
        }
        m_redbeamOrientationTarget = RedbeamOrientationTarget::Automatic;
    }

    int toolId = 1;
    switch (tool) {
    case RedbeamScopeTool::CutoutShape:
        toolId = 2;
        break;
    case RedbeamScopeTool::PatternOrigin:
        toolId = 3;
        break;
    case RedbeamScopeTool::PatternDirection:
        toolId = 4;
        break;
    case RedbeamScopeTool::MarkupPolygon:
        toolId = 5;
        break;
    case RedbeamScopeTool::TextHighlight:
        toolId = 6;
        break;
    case RedbeamScopeTool::TextCallout:
        toolId = 7;
        break;
    case RedbeamScopeTool::Linear:
        toolId = 8;
        break;
    case RedbeamScopeTool::Count:
        toolId = 9;
        break;
    case RedbeamScopeTool::AreaShape:
    default:
        toolId = 1;
        break;
    }

    const QColor scopeColor = m_redbeamScopeColor.isValid() ? m_redbeamScopeColor : QColor(QStringLiteral("#2d9cdb"));
    if (m_redbeamScopeToolsDefinition) {
        QDomElement toolElement = m_redbeamScopeToolsDefinition->tool(toolId);
        QDomElement engineElement = toolElement.firstChildElement(QStringLiteral("engine"));
        QDomElement annotationElement = engineElement.firstChildElement(QStringLiteral("annotation"));
        if (!engineElement.isNull()) {
            engineElement.setAttribute(QStringLiteral("color"), scopeColor.name(QColor::HexRgb));
        }
        if (!annotationElement.isNull()) {
            const QString annotationType = annotationElement.attribute(QStringLiteral("type"));
            annotationElement.setAttribute(QStringLiteral("color"), scopeColor.name(QColor::HexRgb));
            if (annotationElement.hasAttribute(QStringLiteral("innerColor"))) {
                annotationElement.setAttribute(QStringLiteral("innerColor"), scopeColor.name(QColor::HexRgb));
            }
            if (annotationType == QLatin1String("Highlight")) {
                annotationElement.setAttribute(QStringLiteral("opacity"), QStringLiteral("0.35"));
            } else if (annotationType == QLatin1String("Callout")) {
                annotationElement.setAttribute(QStringLiteral("opacity"), QStringLiteral("0.18"));
                annotationElement.setAttribute(QStringLiteral("textColor"), scopeColor.lightnessF() < 0.35 ? QStringLiteral("#ffffff") : QStringLiteral("#000000"));
            }
        }
    }

    redbeamSnapLog(QStringLiteral("scope-tool-select toolId=%1 beforeActive=%2 engine=%3")
                       .arg(toolId)
                       .arg(active() ? QStringLiteral("true") : QStringLiteral("false"))
                       .arg(m_engine ? QStringLiteral("set") : QStringLiteral("null")));
    selectTool(m_redbeamScopeToolsDefinition, toolId, showTip);
    redbeamSnapLog(QStringLiteral("scope-tool-select-result toolId=%1 afterActive=%2 engine=%3 lastToolId=%4")
                       .arg(toolId)
                       .arg(active() ? QStringLiteral("true") : QStringLiteral("false"))
                       .arg(m_engine ? QStringLiteral("set") : QStringLiteral("null"))
                       .arg(m_lastToolId));
}

void PageViewAnnotator::selectQuickTool(int toolId)
{
    selectTool(m_quickToolsDefinition, toolId, ShowTip::Yes);
}

void PageViewAnnotator::selectTool(AnnotationTools *toolsDefinition, int toolId, ShowTip showTip)
{
    redbeamSnapLog(QStringLiteral("select-tool-enter toolId=%1 tools=%2 activeBefore=%3 authorEmpty=%4")
                       .arg(toolId)
                       .arg(toolsDefinition == m_redbeamScopeToolsDefinition ? QStringLiteral("scope") : toolsDefinition == m_quickToolsDefinition ? QStringLiteral("quick") : toolsDefinition == m_builtinToolsDefinition ? QStringLiteral("builtin") : QStringLiteral("other"))
                       .arg(active() ? QStringLiteral("true") : QStringLiteral("false"))
                       .arg(Okular::Settings::identityAuthor().isEmpty() ? QStringLiteral("true") : QStringLiteral("false")));
    // ask for Author's name if not already set
    if (toolId > 0 && Okular::Settings::identityAuthor().isEmpty()) {
        // get default username from the kdelibs/kdecore/KUser
        KUser currentUser;
        QString userName = currentUser.property(KUser::FullName).toString().trimmed();
        if (userName.isEmpty()) {
            userName = currentUser.loginName();
        }
        if (userName.isEmpty()) {
            userName = qEnvironmentVariable("USERNAME").trimmed();
        }
        if (userName.isEmpty()) {
            userName = qEnvironmentVariable("USER").trimmed();
        }
        // ask the user for confirmation/change only as a last resort
        if (userName.isEmpty()) {
            bool ok = false;
            userName = QInputDialog::getText(m_pageView, i18n("Author name"), i18n("Author name for the annotation:"), QLineEdit::Normal, QString(), &ok).trimmed();

            if (!ok || userName.isEmpty()) {
                detachAnnotation();
                return;
            }
        }
        // save the name
        Okular::Settings::setIdentityAuthor(userName);
        Okular::Settings::self()->save();
    }

    // terminate any previous operation
    if (m_engine) {
        delete m_engine;
        m_engine = nullptr;
    }
    m_lockedItem = nullptr;
    if (m_lastDrawnRect.isValid()) {
        m_pageView->viewport()->update(m_lastDrawnRect.translated(-m_pageView->contentAreaPosition()));
        m_lastDrawnRect = QRect();
    }

    // store current tool for later usage
    m_lastToolId = toolId;
    m_lastToolsDefinition = toolsDefinition;

    // handle tool deselection
    if (toolId == -1) {
        redbeamSnapLog(QStringLiteral("select-tool-detach"));
        m_pageView->displayMessage(QString());
        m_pageView->updateCursor();
        Q_EMIT toolActive(false);
        return;
    }

    // for the selected tool create the Engine
    QDomElement toolElement = toolsDefinition->tool(toolId);
    if (!toolElement.isNull()) {
        // parse tool properties
        QDomElement engineElement = toolElement.firstChildElement(QStringLiteral("engine"));
        if (!engineElement.isNull()) {
            // create the AnnotatorEngine
            QString type = engineElement.attribute(QStringLiteral("type"));
            if (type == QLatin1String("SmoothLine")) {
                m_engine = new SmoothPathEngine(engineElement);
            } else if (type == QLatin1String("PickPoint")) {
                m_engine = new PickPointEngine(m_pageView, engineElement);
            } else if (type == QLatin1String("PolyLine")) {
                m_engine = new PolyLineEngine(engineElement, m_pageView);
            } else if (type == QLatin1String("TextSelector")) {
                m_engine = new TextSelectorEngine(engineElement, m_pageView);
            } else {
                qCWarning(OkularUiDebug).nospace() << "tools.xml: engine type:'" << type << "' is not defined!";
            }

            if (showTip == ShowTip::Yes) {
                // display the tooltip
                const QString annotType = toolElement.attribute(QStringLiteral("type"));
                const QDomElement annotationElement = engineElement.firstChildElement(QStringLiteral("annotation"));
                QString tip;

                if (annotType == QLatin1String("ellipse")) {
                    tip = i18nc("Annotation tool", "Draw an ellipse (drag to select a zone)");
                } else if (annotType == QLatin1String("highlight")) {
                    tip = i18nc("Annotation tool", "Highlight text");
                } else if (annotType == QLatin1String("ink")) {
                    tip = i18nc("Annotation tool", "Draw a freehand line");
                } else if (annotType == QLatin1String("note-inline")) {
                    tip = i18nc("Annotation tool", "Inline Text Annotation (drag to select a zone)");
                } else if (annotType == QLatin1String("note-linked")) {
                    if (annotationElement.attribute(QStringLiteral("uniqueName")).startsWith(QStringLiteral("redbeam-pattern-origin"))) {
                        tip = i18nc("Annotation tool", "Click to place the pattern origin marker for this scope.");
                    } else {
                        tip = i18nc("Annotation tool", "Put a pop-up note");
                    }
                } else if (annotType == QLatin1String("polygon")) {
                    tip = i18nc("Annotation tool", "Draw a polygon (click on the first point to close it, or double-click to finish). Hold Shift for orthogonal segments.");
                } else if (annotType == QLatin1String("polyline")) {
                    tip = i18nc("Annotation tool", "Draw a polyline (left-click points, right-click the last point to finish). Hold Shift for orthogonal segments.");
                } else if (annotType == QLatin1String("dimension")) {
                    tip = i18nc("Annotation tool", "Draw a dimension line. Hold Shift for orthogonal alignment.");
                } else if (annotType == QLatin1String("rectangle")) {
                    tip = i18nc("Annotation tool", "Draw a rectangle");
                } else if (annotType == QLatin1String("squiggly")) {
                    tip = i18nc("Annotation tool", "Squiggle text");
                } else if (annotType == QLatin1String("stamp")) {
                    tip = i18nc("Annotation tool", "Put a stamp symbol");
                } else if (annotType == QLatin1String("straight-line")) {
                    if (annotationElement.attribute(QStringLiteral("uniqueName")).startsWith(QStringLiteral("redbeam-pattern-direction"))) {
                        tip = i18nc("Annotation tool", "Draw the orientation line. Select an Area first to target it, or use the Orientation menu for Page and Scope Default choices. Hold Shift to snap horizontally or vertically.");
                    } else {
                        tip = i18nc("Annotation tool", "Draw a straight line");
                    }
                } else if (annotType == QLatin1String("strikeout")) {
                    tip = i18nc("Annotation tool", "Strike out text");
                } else if (annotType == QLatin1String("underline")) {
                    tip = i18nc("Annotation tool", "Underline text");
                } else if (annotType == QLatin1String("typewriter")) {
                    tip = i18nc("Annotation tool", "Typewriter Annotation (drag to select a zone)");
                }

                if (!tip.isEmpty()) {
                    m_pageView->displayMessage(tip, QString(), PageViewMessage::Annotation);
                }
            }
        }

        // consistency warning
        if (!m_engine) {
            qCWarning(OkularUiDebug) << "tools.xml: couldn't find good engine description. check xml.";
        }

        m_pageView->updateCursor();
    }

    redbeamSnapLog(QStringLiteral("select-tool-exit toolId=%1 engine=%2 activeAfter=%3")
                       .arg(toolId)
                       .arg(m_engine ? QStringLiteral("set") : QStringLiteral("null"))
                       .arg(active() ? QStringLiteral("true") : QStringLiteral("false")));
    Q_EMIT toolActive(true);
}

void PageViewAnnotator::selectLastTool()
{
    selectTool(m_lastToolsDefinition, m_lastToolId, ShowTip::No);
}

void PageViewAnnotator::selectStampTool(const QString &stampSymbol)
{
    QDomElement toolElement = builtinTool(STAMP_TOOL_ID);
    QDomElement engineElement = toolElement.firstChildElement(QStringLiteral("engine"));
    QDomElement annotationElement = engineElement.firstChildElement(QStringLiteral("annotation"));
    engineElement.setAttribute(QStringLiteral("hoverIcon"), stampSymbol);
    annotationElement.setAttribute(QStringLiteral("icon"), stampSymbol);
    saveBuiltinAnnotationTools();
    selectBuiltinTool(STAMP_TOOL_ID, ShowTip::Yes);
}

void PageViewAnnotator::detachAnnotation()
{
    redbeamSnapLog(QStringLiteral("detach-annotation-enter lastToolId=%1 active=%2 engine=%3 signature=%4")
                       .arg(m_lastToolId)
                       .arg(active() ? QStringLiteral("true") : QStringLiteral("false"))
                       .arg(m_engine ? QStringLiteral("set") : QStringLiteral("null"))
                       .arg(signatureMode() ? QStringLiteral("true") : QStringLiteral("false")));
    if (m_lastToolId == -1) {
        return;
    }
    selectBuiltinTool(-1, ShowTip::No);
    if (!signatureMode()) {
        if (m_actionHandler) {
            m_actionHandler->deselectAllAnnotationActions();
        }
    } else {
        m_pageView->displayMessage(QString());
        setSignatureMode(false);
    }
    redbeamSnapLog(QStringLiteral("detach-annotation-exit lastToolId=%1 active=%2 engine=%3")
                       .arg(m_lastToolId)
                       .arg(active() ? QStringLiteral("true") : QStringLiteral("false"))
                       .arg(m_engine ? QStringLiteral("set") : QStringLiteral("null")));
}

QString PageViewAnnotator::defaultToolName(const QDomElement &toolElement)
{
    const QString annotType = toolElement.attribute(QStringLiteral("type"));

    if (annotType == QLatin1String("ellipse")) {
        return i18n("Ellipse");
    } else if (annotType == QLatin1String("highlight")) {
        return i18n("Highlighter");
    } else if (annotType == QLatin1String("ink")) {
        return i18n("Freehand Line");
    } else if (annotType == QLatin1String("note-inline")) {
        return i18n("Inline Note");
    } else if (annotType == QLatin1String("note-linked")) {
        return i18n("Pop-up Note");
    } else if (annotType == QLatin1String("polygon")) {
        return i18n("Polygon");
    } else if (annotType == QLatin1String("polyline")) {
        return i18n("Polyline");
    } else if (annotType == QLatin1String("dimension")) {
        return i18n("Dimension");
    } else if (annotType == QLatin1String("rectangle")) {
        return i18n("Rectangle");
    } else if (annotType == QLatin1String("squiggly")) {
        return i18n("Squiggle");
    } else if (annotType == QLatin1String("stamp")) {
        return i18n("Stamp");
    } else if (annotType == QLatin1String("straight-line")) {
        return i18n("Straight Line");
    } else if (annotType == QLatin1String("strikeout")) {
        return i18n("Strike out");
    } else if (annotType == QLatin1String("underline")) {
        return i18n("Underline");
    } else if (annotType == QLatin1String("typewriter")) {
        return i18n("Typewriter");
    } else {
        return QString();
    }
}

QPixmap PageViewAnnotator::makeToolPixmap(const QDomElement &toolElement)
{
    QPixmap pixmap(32 * qApp->devicePixelRatio(), 32 * qApp->devicePixelRatio());
    pixmap.setDevicePixelRatio(qApp->devicePixelRatio());
    const QString annotType = toolElement.attribute(QStringLiteral("type"));

    // Load HiDPI variant on HiDPI screen
    QString imageVariant;
    if (qApp->devicePixelRatio() > 1.05) {
        imageVariant = QStringLiteral("@2x");
    }

    // Load base pixmap. We'll draw on top of it
    pixmap.load(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics/tool-base-okular") + imageVariant + QStringLiteral(".png")));

    /* Parse color, innerColor and icon (if present) */
    QColor engineColor, innerColor, textColor, annotColor;
    QString icon;
    QDomNodeList engineNodeList = toolElement.elementsByTagName(QStringLiteral("engine"));
    if (engineNodeList.size() > 0) {
        QDomElement engineEl = engineNodeList.item(0).toElement();
        if (!engineEl.isNull() && engineEl.hasAttribute(QStringLiteral("color"))) {
            engineColor = QColor(engineEl.attribute(QStringLiteral("color")));
        }
    }
    QDomNodeList annotationNodeList = toolElement.elementsByTagName(QStringLiteral("annotation"));
    if (annotationNodeList.size() > 0) {
        QDomElement annotationEl = annotationNodeList.item(0).toElement();
        if (!annotationEl.isNull()) {
            if (annotationEl.hasAttribute(QStringLiteral("color"))) {
                annotColor = annotationEl.attribute(QStringLiteral("color"));
            }
            if (annotationEl.hasAttribute(QStringLiteral("innerColor"))) {
                innerColor = QColor(annotationEl.attribute(QStringLiteral("innerColor")));
            }
            if (annotationEl.hasAttribute(QStringLiteral("textColor"))) {
                textColor = QColor(annotationEl.attribute(QStringLiteral("textColor")));
            }
            if (annotationEl.hasAttribute(QStringLiteral("icon"))) {
                icon = annotationEl.attribute(QStringLiteral("icon"));
            }
        }
    }

    QPainter p(&pixmap);

    if (annotType == QLatin1String("ellipse")) {
        p.setRenderHint(QPainter::Antialiasing);
        if (innerColor.isValid()) {
            p.setBrush(innerColor);
        }
        p.setPen(QPen(engineColor, 2));
        p.drawEllipse(2, 7, 21, 14);
    } else if (annotType == QLatin1String("highlight")) {
        QImage overlay(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics/tool-highlighter-okular-colorizable") + imageVariant + QStringLiteral(".png")));
        QImage colorizedOverlay = overlay;
        GuiUtils::colorizeImage(colorizedOverlay, engineColor);

        p.drawImage(QPoint(0, 0), colorizedOverlay);   // Trail
        p.drawImage(QPoint(0, -32), overlay);          // Text + Shadow (uncolorized)
        p.drawImage(QPoint(0, -64), colorizedOverlay); // Pen
    } else if (annotType == QLatin1String("ink")) {
        QImage overlay(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics/tool-ink-okular-colorizable") + imageVariant + QStringLiteral(".png")));
        QImage colorizedOverlay = overlay;
        GuiUtils::colorizeImage(colorizedOverlay, engineColor);

        p.drawImage(QPoint(0, 0), colorizedOverlay);   // Trail
        p.drawImage(QPoint(0, -32), overlay);          // Shadow (uncolorized)
        p.drawImage(QPoint(0, -64), colorizedOverlay); // Pen
    } else if (annotType == QLatin1String("note-inline")) {
        QImage overlay(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics/tool-note-inline-okular-colorizable") + imageVariant + QStringLiteral(".png")));
        GuiUtils::colorizeImage(overlay, engineColor);
        p.drawImage(QPoint(0, 0), overlay);
    } else if (annotType == QLatin1String("note-linked")) {
        QImage overlay(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics/tool-note-okular-colorizable") + imageVariant + QStringLiteral(".png")));
        GuiUtils::colorizeImage(overlay, engineColor);
        p.drawImage(QPoint(0, 0), overlay);
    } else if (annotType == QLatin1String("polygon")) {
        QPainterPath path;
        path.moveTo(0, 7);
        path.lineTo(19, 7);
        path.lineTo(19, 14);
        path.lineTo(23, 14);
        path.lineTo(23, 20);
        path.lineTo(0, 20);
        if (innerColor.isValid()) {
            p.setBrush(innerColor);
        }
        p.setPen(QPen(engineColor, 1));
        p.drawPath(path);
    } else if (annotType == QLatin1String("polyline")) {
        QPainterPath path;
        path.moveTo(1, 24);
        path.lineTo(8, 9);
        path.lineTo(16, 18);
        path.lineTo(24, 6);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(engineColor, 2));
        p.drawPath(path);
    } else if (annotType == QLatin1String("dimension")) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(engineColor, 2));
        p.drawLine(3, 20, 25, 8);
        p.drawLine(4, 16, 2, 24);
        p.drawLine(26, 4, 24, 12);
        p.setPen(QPen(engineColor, 1));
        p.drawText(QRect(6, 8, 18, 12), Qt::AlignCenter, QStringLiteral("↔"));
    } else if (annotType == QLatin1String("rectangle")) {
        p.setRenderHint(QPainter::Antialiasing);
        if (innerColor.isValid()) {
            p.setBrush(innerColor);
        }
        p.setPen(QPen(engineColor, 2));
        p.drawRect(2, 7, 21, 14);
    } else if (annotType == QLatin1String("squiggly")) {
        QPen pen(engineColor, 1);
        pen.setDashPattern(QList<qreal>() << 1 << 1);
        p.setPen(pen);
        p.drawLine(1, 13, 16, 13);
        p.drawLine(2, 14, 15, 14);
        p.drawLine(0, 20, 19, 20);
        p.drawLine(1, 21, 18, 21);
    } else if (annotType == QLatin1String("stamp")) {
        QPixmap stamp = Okular::AnnotationUtils::loadStamp(icon, QSize(16, 16), Qt::IgnoreAspectRatio);
        p.setRenderHint(QPainter::Antialiasing);
        p.drawPixmap(16, 14, stamp);
    } else if (annotType == QLatin1String("straight-line")) {
        QPainterPath path;
        path.moveTo(1, 8);
        path.lineTo(20, 8);
        path.lineTo(1, 27);
        path.lineTo(20, 27);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(engineColor, 1));
        p.drawPath(path); // TODO To be discussed: This is not a straight line!
    } else if (annotType == QLatin1String("strikeout")) {
        p.setPen(QPen(engineColor, 1));
        p.drawLine(1, 10, 16, 10);
        p.drawLine(0, 17, 19, 17);
    } else if (annotType == QLatin1String("underline")) {
        p.setPen(QPen(engineColor, 1));
        p.drawLine(1, 13, 16, 13);
        p.drawLine(0, 20, 19, 20);
    } else if (annotType == QLatin1String("typewriter")) {
        QImage overlay(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics/tool-typewriter-okular-colorizable") + imageVariant + QStringLiteral(".png")));
        GuiUtils::colorizeImage(overlay, textColor);
        p.drawImage(QPoint(-2, 2), overlay);
    } else {
        /* Unrecognized annotation type -- It shouldn't happen */
        p.setPen(QPen(engineColor));
        p.drawText(QPoint(20, 31), QStringLiteral("?"));
    }

    return pixmap;
}

void PageViewAnnotator::setupActions(KActionCollection *ac)
{
    if (!m_actionHandler) {
        m_actionHandler = new AnnotationActionHandler(this, ac);
    }
}

void PageViewAnnotator::setupActionsPostGUIActivated()
{
    m_actionHandler->setupAnnotationToolBarVisibilityAction();
}

bool PageViewAnnotator::continuousMode()
{
    return m_continuousMode;
}

void PageViewAnnotator::setRedbeamScopeContext(const QString &scopeId, const QString &scopeLabel, const QString &scopeType, const QColor &scopeColor)
{
    m_redbeamScopeId = scopeId;
    m_redbeamScopeLabel = scopeLabel;
    m_redbeamScopeType = scopeType;
    m_redbeamScopeColor = scopeColor.isValid() ? scopeColor : QColor(QStringLiteral("#2d9cdb"));
    if (m_pageView) {
        m_pageView->setProperty("redbeamScopeId", scopeId);
        m_pageView->setProperty("redbeamScopeLabel", scopeLabel);
        m_pageView->setProperty("redbeamScopeType", scopeType);
        m_pageView->setProperty("redbeamScopeColor", m_redbeamScopeColor);
    }
}

QString PageViewAnnotator::redbeamScopeId() const
{
    return m_redbeamScopeId;
}

QString PageViewAnnotator::redbeamScopeLabel() const
{
    return m_redbeamScopeLabel;
}

QString PageViewAnnotator::redbeamScopeType() const
{
    return m_redbeamScopeType;
}

void PageViewAnnotator::setContinuousMode(bool enabled)
{
    m_continuousMode = enabled;
    Okular::Settings::setAnnotationContinuousMode(enabled);
    Okular::Settings::self()->save();
}

bool PageViewAnnotator::constrainRatioAndAngleActive()
{
    return m_constrainRatioAndAngle;
}

void PageViewAnnotator::setConstrainRatioAndAngle(bool enabled)
{
    m_constrainRatioAndAngle = enabled;
}

void PageViewAnnotator::setToolsEnabled(bool enabled)
{
    if (m_actionHandler) {
        m_actionHandler->setToolsEnabled(enabled);
    }
}

void PageViewAnnotator::setTextToolsEnabled(bool enabled)
{
    if (m_actionHandler) {
        m_actionHandler->setTextToolsEnabled(enabled);
    }
}

void PageViewAnnotator::saveBuiltinAnnotationTools()
{
    Okular::Settings::setBuiltinAnnotationTools(m_builtinToolsDefinition->toStringList());
    Okular::Settings::self()->save();
}

QDomElement PageViewAnnotator::builtinTool(int toolId)
{
    return m_builtinToolsDefinition->tool(toolId);
}

QDomElement PageViewAnnotator::quickTool(int toolId)
{
    return m_quickToolsDefinition->tool(toolId);
}

QDomElement PageViewAnnotator::currentEngineElement()
{
    return m_builtinToolsDefinition->tool(m_lastToolId).firstChildElement(QStringLiteral("engine"));
}

QDomElement PageViewAnnotator::currentAnnotationElement()
{
    return currentEngineElement().firstChildElement(QStringLiteral("annotation"));
}

void PageViewAnnotator::setAnnotationWidth(double width)
{
    currentAnnotationElement().setAttribute(QStringLiteral("width"), QString::number(width));
    saveBuiltinAnnotationTools();
    selectLastTool();
}

void PageViewAnnotator::setAnnotationColor(const QColor &color)
{
    currentEngineElement().setAttribute(QStringLiteral("color"), color.name(QColor::HexRgb));
    QDomElement annotationElement = currentAnnotationElement();
    QString annotType = annotationElement.attribute(QStringLiteral("type"));
    if (annotType == QLatin1String("Typewriter")) {
        annotationElement.setAttribute(QStringLiteral("textColor"), color.name(QColor::HexRgb));
    } else {
        annotationElement.setAttribute(QStringLiteral("color"), color.name(QColor::HexRgb));
    }
    saveBuiltinAnnotationTools();
    selectLastTool();
}

void PageViewAnnotator::setAnnotationInnerColor(const QColor &color)
{
    QDomElement annotationElement = currentAnnotationElement();
    if (color == Qt::transparent) {
        annotationElement.removeAttribute(QStringLiteral("innerColor"));
    } else {
        annotationElement.setAttribute(QStringLiteral("innerColor"), color.name(QColor::HexRgb));
    }
    saveBuiltinAnnotationTools();
    selectLastTool();
}

void PageViewAnnotator::setAnnotationOpacity(double opacity)
{
    currentAnnotationElement().setAttribute(QStringLiteral("opacity"), QString::number(opacity));
    saveBuiltinAnnotationTools();
    selectLastTool();
}

void PageViewAnnotator::setAnnotationFont(const QFont &font)
{
    currentAnnotationElement().setAttribute(QStringLiteral("font"), font.toString());
    saveBuiltinAnnotationTools();
    selectLastTool();
}

void PageViewAnnotator::addToQuickAnnotations()
{
    QDomElement sourceToolElement = m_builtinToolsDefinition->tool(m_lastToolId);
    if (sourceToolElement.isNull()) {
        return;
    }

    // set custom name for quick annotation
    bool ok = false;
    QString itemText = QInputDialog::getText(m_pageView, i18n("Add favorite annotation"), i18n("Custom annotation name:"), QLineEdit::Normal, defaultToolName(sourceToolElement), &ok);
    if (!ok) {
        return;
    }

    QDomElement toolElement = sourceToolElement.cloneNode().toElement();
    // store name attribute only if the user specified a customized name
    if (!itemText.isEmpty()) {
        toolElement.setAttribute(QStringLiteral("name"), itemText);
    }
    m_quickToolsDefinition->appendTool(toolElement);
    Okular::Settings::setQuickAnnotationTools(m_quickToolsDefinition->toStringList());
    Okular::Settings::self()->save();
}

void PageViewAnnotator::slotAdvancedSettings()
{
    QDomElement toolElement = m_builtinToolsDefinition->tool(m_lastToolId);

    EditAnnotToolDialog t(nullptr, toolElement, true);
    if (t.exec() != QDialog::Accepted) {
        return;
    }

    QDomElement toolElementUpdated = t.toolXml().documentElement();
    int toolId = toolElement.attribute(QStringLiteral("id")).toInt();
    m_builtinToolsDefinition->updateTool(toolElementUpdated, toolId);
    saveBuiltinAnnotationTools();
    selectLastTool();
}

/* kate: replace-tabs on; indent-width 4; */
