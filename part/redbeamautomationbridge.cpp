/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamautomationbridge.h"

#include "part.h"
#include "pageview.h"
#include "redbeamscalecontext.h"
#include "redbeamscopepanel.h"
#include "settings.h"

#include "core/annotations.h"
#include "core/area.h"
#include "core/document.h"
#include "core/global.h"
#include "core/page.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPair>
#include <QPixmap>
#include <QRegularExpression>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace
{

static constexpr double defaultOpacity = 0.20;

static void redbeamBridgeLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-scope.log"));
    if (!logFile.isOpen()) {
        (void)logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" bridge ") + message + QLatin1Char('\n')).toUtf8());
        logFile.flush();
    }
}

static Redbeam::ScaleContext scaleContextForPage(const Okular::Document *document, int pageNumber)
{
    return Redbeam::scaleContextForPage(document, pageNumber);
}

static double feetPerPdfPoint(const Okular::Document *document, const QString &documentPath, int pageNumber)
{
    const Redbeam::ScaleContext context = scaleContextForPage(document, pageNumber);
    return Redbeam::calibrationFeetPerPdfPoint(documentPath, pageNumber, context);
}

static void setFeetPerPdfPoint(const Okular::Document *document, const QString &documentPath, int pageNumber, double value, const QString &reason)
{
    const Redbeam::ScaleContext context = scaleContextForPage(document, pageNumber);
    Redbeam::setCalibrationFeetPerPdfPoint(documentPath, pageNumber, value, reason, context);
}

static double parseNumberOrFraction(const QString &input, bool *ok)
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
        } else {
            bool partOk = false;
            const double value = part.toDouble(&partOk);
            if (partOk) {
                total += value;
                any = true;
            }
        }
    }
    if (ok) {
        *ok = any;
    }
    return total;
}

static bool parseLengthFeet(const QString &input, double *feet)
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
        const double footPart = parseNumberOrFraction(text.left(footIndex), &feetOk);
        QString inchText = text.mid(footIndex + 1);
        inchText.remove(QLatin1Char('"'));
        bool inchOk = false;
        const double inchPart = parseNumberOrFraction(inchText, &inchOk);
        if (feetOk || inchOk) {
            *feet = footPart + inchPart / 12.0;
            return *feet > 0.0;
        }
    }

    if (text.contains(QLatin1Char('"'))) {
        text.remove(QLatin1Char('"'));
        bool inchOk = false;
        const double inchPart = parseNumberOrFraction(text, &inchOk);
        if (inchOk && inchPart > 0.0) {
            *feet = inchPart / 12.0;
            return true;
        }
    }

    text.remove(QStringLiteral("lf"));
    bool feetOk = false;
    const double feetPart = parseNumberOrFraction(text, &feetOk);
    if (feetOk && feetPart > 0.0) {
        *feet = feetPart;
        return true;
    }
    return false;
}

static QString formatFeetInches(double feet)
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

static double distancePdfPoints(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b, double pageWidth, double pageHeight)
{
    const double dx = (a.x - b.x) * pageWidth;
    const double dy = (a.y - b.y) * pageHeight;
    return std::sqrt(dx * dx + dy * dy);
}

static double polylineLengthPdfPoints(const QList<Okular::NormalizedPoint> &points, bool closed, double pageWidth, double pageHeight)
{
    if (points.count() < 2) {
        return 0.0;
    }
    double length = 0.0;
    for (int i = 1; i < points.count(); ++i) {
        length += distancePdfPoints(points[i - 1], points[i], pageWidth, pageHeight);
    }
    if (closed && points.count() > 2) {
        length += distancePdfPoints(points.last(), points.first(), pageWidth, pageHeight);
    }
    return length;
}

static double polygonAreaPdfPointsSquared(const QList<Okular::NormalizedPoint> &points, double pageWidth, double pageHeight)
{
    if (points.count() < 3) {
        return 0.0;
    }
    double twiceArea = 0.0;
    for (int i = 0; i < points.count(); ++i) {
        const Okular::NormalizedPoint &a = points[i];
        const Okular::NormalizedPoint &b = points[(i + 1) % points.count()];
        twiceArea += (a.x * pageWidth) * (b.y * pageHeight) - (b.x * pageWidth) * (a.y * pageHeight);
    }
    return qAbs(twiceArea) / 2.0;
}

static QString areaContents(double areaPdfPointsSquared, bool cutout, double scale)
{
    if (scale <= 0.0) {
        return cutout ? QStringLiteral("Redbeam Cutout: set scale first") : QStringLiteral("Redbeam Area: set scale first");
    }
    const double squareFeet = areaPdfPointsSquared * scale * scale;
    return QStringLiteral("Redbeam %1: %2 SF").arg(cutout ? QStringLiteral("Cutout") : QStringLiteral("Area"), QString::number(squareFeet, 'f', squareFeet >= 100.0 ? 0 : 1));
}

static QString lengthContents(double lengthPdfPoints, const QString &kind, double scale)
{
    if (scale <= 0.0) {
        return QStringLiteral("Redbeam %1: set scale first").arg(kind);
    }
    const double feet = lengthPdfPoints * scale;
    if (kind == QLatin1String("Dimension")) {
        return QStringLiteral("Redbeam Dimension: %1").arg(formatFeetInches(feet));
    }
    return QStringLiteral("Redbeam %1: %2 LF").arg(kind, QString::number(feet, 'f', feet >= 100.0 ? 0 : 1));
}

static QList<Okular::NormalizedPoint> pointsFromJson(const QJsonObject &params)
{
    QList<Okular::NormalizedPoint> points;
    const QJsonArray array = params.value(QStringLiteral("points")).toArray();
    for (const QJsonValue &value : array) {
        const QJsonObject point = value.toObject();
        points.append(Okular::NormalizedPoint(qBound(0.0, point.value(QStringLiteral("x")).toDouble(), 1.0), qBound(0.0, point.value(QStringLiteral("y")).toDouble(), 1.0)));
    }

    if (points.isEmpty() && params.contains(QStringLiteral("rect"))) {
        const QJsonObject rect = params.value(QStringLiteral("rect")).toObject();
        const double left = qBound(0.0, rect.value(QStringLiteral("left")).toDouble(rect.value(QStringLiteral("x1")).toDouble()), 1.0);
        const double top = qBound(0.0, rect.value(QStringLiteral("top")).toDouble(rect.value(QStringLiteral("y1")).toDouble()), 1.0);
        const double right = qBound(0.0, rect.value(QStringLiteral("right")).toDouble(rect.value(QStringLiteral("x2")).toDouble()), 1.0);
        const double bottom = qBound(0.0, rect.value(QStringLiteral("bottom")).toDouble(rect.value(QStringLiteral("y2")).toDouble()), 1.0);
        const double l = qMin(left, right);
        const double r = qMax(left, right);
        const double t = qMin(top, bottom);
        const double b = qMax(top, bottom);
        points << Okular::NormalizedPoint(l, t) << Okular::NormalizedPoint(r, t) << Okular::NormalizedPoint(r, b) << Okular::NormalizedPoint(l, b);
    }
    return points;
}

static Okular::NormalizedRect boundingRectForPoints(const QList<Okular::NormalizedPoint> &points)
{
    if (points.isEmpty()) {
        return Okular::NormalizedRect();
    }
    double left = points.first().x;
    double right = points.first().x;
    double top = points.first().y;
    double bottom = points.first().y;
    for (const Okular::NormalizedPoint &point : points) {
        left = qMin(left, point.x);
        right = qMax(right, point.x);
        top = qMin(top, point.y);
        bottom = qMax(bottom, point.y);
    }
    constexpr double pad = 0.002;
    return Okular::NormalizedRect(qMax(0.0, left - pad), qMax(0.0, top - pad), qMin(1.0, right + pad), qMin(1.0, bottom + pad));
}

static QJsonObject normalizedRectToJson(const Okular::NormalizedRect &rect)
{
    QJsonObject object;
    object[QStringLiteral("left")] = rect.left;
    object[QStringLiteral("top")] = rect.top;
    object[QStringLiteral("right")] = rect.right;
    object[QStringLiteral("bottom")] = rect.bottom;
    return object;
}

static QJsonArray pointsToJson(const QList<Okular::NormalizedPoint> &points)
{
    QJsonArray array;
    for (const Okular::NormalizedPoint &point : points) {
        QJsonObject object;
        object[QStringLiteral("x")] = point.x;
        object[QStringLiteral("y")] = point.y;
        array.append(object);
    }
    return array;
}

static bool isRedbeamAnnotation(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    const QString contents = annotation->contents();
    return uniqueName.startsWith(QStringLiteral("redbeam-")) || contents.contains(QStringLiteral("Redbeam"), Qt::CaseInsensitive);
}

static QString redbeamEmbeddedPayloadText(const Okular::Document *document)
{
    QList<QPair<QString, QString>> chunks;
    if (!document) {
        return QString();
    }
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (annotation && annotation->uniqueName().startsWith(QStringLiteral("redbeam-payload-"))) {
                chunks.append(qMakePair(annotation->uniqueName(), annotation->contents()));
            }
        }
    }
    std::sort(chunks.begin(), chunks.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QString text;
    for (const auto &chunk : chunks) {
        text += chunk.second;
    }
    return text;
}

static QJsonObject redbeamDecodePayload(const QString &payloadText)
{
    const QByteArray raw = QByteArray::fromBase64(payloadText.toUtf8());
    const QByteArray uncompressed = qUncompress(raw);
    const QByteArray json = uncompressed.isEmpty() ? raw : uncompressed;
    return QJsonDocument::fromJson(json).object();
}

static double redbeamEmbeddedPayloadCalibrationForPage(const Okular::Document *document, int pageIndex)
{
    const QString payloadText = redbeamEmbeddedPayloadText(document);
    if (payloadText.isEmpty()) {
        return 0.0;
    }
    const QJsonObject payload = redbeamDecodePayload(payloadText);
    if (payload.value(Redbeam::payloadCalibrationUnitKey()).toString() != Redbeam::canonicalCalibrationUnit()) {
        // Legacy payloads stored feet per mutable Okular page unit and are repaired during
        // RedbeamScopePanel hydration. Do not compare those raw values against the canonical
        // runtime model here or the bridge will keep forcing rehydration.
        return 0.0;
    }
    const QJsonObject pageCalibrations = payload.value(Redbeam::payloadCalibrationValueKey()).toObject();
    const double pageCalibration = pageCalibrations.value(QString::number(pageIndex)).toDouble(0.0);
    if (pageCalibration > 0.0) {
        return pageCalibration;
    }
    return pageIndex == 0 ? payload.value(Redbeam::legacyPayloadCalibrationValueKey()).toDouble(0.0) : 0.0;
}

static bool redbeamCalibrationMatches(double expected, double actual)
{
    return expected > 0.0 && actual > 0.0 && qAbs(expected - actual) / expected <= 0.001;
}

static QString uniqueName(const QString &prefix)
{
    return prefix + QLatin1Char('-') + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

static QString redbeamScopeSlug(const QString &value)
{
    QString slug = value.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug.replace(QRegularExpression(QStringLiteral("^-+|-+$")), QString());
    return slug;
}

static QString redbeamBridgeCanonicalProductType(const QString &type)
{
    const QString normalized = type.trimmed().toLower();
    if (normalized == QStringLiteral("panel") || normalized == QStringLiteral("panels")) {
        return QStringLiteral("Panels");
    }
    if (normalized == QStringLiteral("plank") || normalized == QStringLiteral("planks")) {
        return QStringLiteral("Planks");
    }
    if (normalized == QStringLiteral("baffle cassette") || normalized == QStringLiteral("baffle-cassette") || normalized == QStringLiteral("cassette")) {
        return QStringLiteral("Baffle Cassette");
    }
    return QStringLiteral("Baffle");
}

static QString redbeamScopeAnnotationKind(const QString &uniqueName)
{
    if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
        return QStringLiteral("Area");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
        return QStringLiteral("Cutout");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"))) {
        return QStringLiteral("Pattern Direction");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin"))) {
        return QStringLiteral("Pattern Origin");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-measure-"))) {
        return QStringLiteral("Measure");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-"))) {
        return QStringLiteral("Markup");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-"))) {
        return QStringLiteral("Layout");
    }
    return QStringLiteral("Other");
}

struct ScopedAnnotationMatch {
    int page = -1;
    Okular::Annotation *annotation = nullptr;
};

static QList<ScopedAnnotationMatch> redbeamScopedAnnotations(Okular::Document *document, const QString &scopeId)
{
    QList<ScopedAnnotationMatch> matches;
    if (!document) {
        return matches;
    }
    const QString slug = redbeamScopeSlug(scopeId);
    if (slug.isEmpty()) {
        return matches;
    }
    const QString marker = QStringLiteral("-scope-") + slug + QLatin1Char('-');
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (annotation && annotation->uniqueName().contains(marker)) {
                matches.append({static_cast<int>(pageIndex), annotation});
            }
        }
    }
    return matches;
}

static QJsonObject redbeamScopeCountsToJson(const QList<ScopedAnnotationMatch> &matches, QJsonArray *pagesOut = nullptr)
{
    QHash<QString, int> kindCounts;
    QSet<int> pages;
    for (const ScopedAnnotationMatch &match : matches) {
        if (!match.annotation) {
            continue;
        }
        pages.insert(match.page);
        kindCounts[redbeamScopeAnnotationKind(match.annotation->uniqueName())] += 1;
    }
    QJsonObject countsObject;
    for (auto it = kindCounts.constBegin(); it != kindCounts.constEnd(); ++it) {
        countsObject[it.key()] = it.value();
    }
    if (pagesOut) {
        QList<int> sortedPages = pages.values();
        std::sort(sortedPages.begin(), sortedPages.end());
        for (int pageIndex : sortedPages) {
            pagesOut->append(pageIndex);
        }
    }
    return countsObject;
}

static QJsonObject redbeamScopeToJson(const RedbeamScopeDefinition &scope, Okular::Document *document)
{
    QJsonObject scopeObject;
    if (scope.id.isEmpty()) {
        return scopeObject;
    }
    scopeObject[QStringLiteral("id")] = scope.id;
    scopeObject[QStringLiteral("label")] = scope.label;
    scopeObject[QStringLiteral("type")] = scope.type;
    scopeObject[QStringLiteral("parameters")] = scope.parameters;
    QJsonArray pagesArray;
    const QList<ScopedAnnotationMatch> matches = redbeamScopedAnnotations(document, scope.id);
    scopeObject[QStringLiteral("annotationCounts")] = redbeamScopeCountsToJson(matches, &pagesArray);
    scopeObject[QStringLiteral("pages")] = pagesArray;
    return scopeObject;
}

static QString redbeamTerminalUuid(const QString &uniqueName)
{
    const QRegularExpression uuidRe(QStringLiteral("([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
    const QRegularExpressionMatch match = uuidRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static QJsonObject redbeamBridgeFailure(const QString &code, const QString &message)
{
    QJsonObject object;
    object[QStringLiteral("ok")] = false;
    object[QStringLiteral("status")] = QStringLiteral("rejected");
    object[QStringLiteral("code")] = code;
    object[QStringLiteral("error")] = message;
    return object;
}

static bool redbeamRequestedPageIndex(const Okular::Document *document, const QJsonObject &params, int *pageIndex, QJsonObject *failure)
{
    if (!document || document->pages() == 0) {
        if (failure) {
            *failure = redbeamBridgeFailure(QStringLiteral("document_not_ready"), QStringLiteral("No document pages are available."));
        }
        return false;
    }

    const int requestedPage = params.contains(QStringLiteral("page")) ? params.value(QStringLiteral("page")).toInt(-1) : static_cast<int>(document->currentPage());
    if (requestedPage < 0 || requestedPage >= static_cast<int>(document->pages())) {
        if (failure) {
            *failure = redbeamBridgeFailure(QStringLiteral("page_out_of_range"),
                                            QStringLiteral("Page %1 is outside the document page range 0-%2.").arg(requestedPage).arg(document->pages() - 1));
            (*failure)[QStringLiteral("page")] = requestedPage;
            (*failure)[QStringLiteral("pageCount")] = static_cast<int>(document->pages());
        }
        return false;
    }

    if (pageIndex) {
        *pageIndex = requestedPage;
    }
    return true;
}

static QString redbeamNormalizedShapeId(const QString &value)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QString terminalUuid = redbeamTerminalUuid(trimmed);
    if (!terminalUuid.isEmpty()) {
        return terminalUuid;
    }
    const QUuid uuid(trimmed);
    return uuid.isNull() ? QString() : uuid.toString(QUuid::WithoutBraces).toLower();
}

static ScopedAnnotationMatch redbeamFindScopedArea(Okular::Document *document,
                                                   const QString &scopeSlug,
                                                   const QString &shapeId,
                                                   const QString &shapeUniqueName)
{
    if (!document || scopeSlug.isEmpty()) {
        return {};
    }
    const QString scopeMarker = QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-');
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-")) || !annotation->uniqueName().contains(scopeMarker)) {
                continue;
            }
            const bool uniqueNameMatches = shapeUniqueName.isEmpty() || annotation->uniqueName() == shapeUniqueName;
            const bool shapeIdMatches = shapeId.isEmpty() || redbeamTerminalUuid(annotation->uniqueName()) == shapeId;
            if (uniqueNameMatches && shapeIdMatches) {
                return {static_cast<int>(pageIndex), annotation};
            }
        }
    }
    return {};
}

static QJsonObject annotationToJson(const Okular::Annotation *annotation, int page)
{
    QJsonObject object;
    if (!annotation) {
        return object;
    }
    object[QStringLiteral("page")] = page;
    object[QStringLiteral("id")] = annotation->uniqueName();
    object[QStringLiteral("uniqueName")] = annotation->uniqueName();
    object[QStringLiteral("contents")] = annotation->contents();
    object[QStringLiteral("subType")] = static_cast<int>(annotation->subType());
    object[QStringLiteral("boundingRect")] = normalizedRectToJson(annotation->boundingRectangle());
    object[QStringLiteral("color")] = annotation->style().color().name(QColor::HexArgb);
    object[QStringLiteral("opacity")] = annotation->style().opacity();
    if (annotation->subType() == Okular::Annotation::ALine) {
        const auto *line = static_cast<const Okular::LineAnnotation *>(annotation);
        object[QStringLiteral("points")] = pointsToJson(line->linePoints());
        object[QStringLiteral("closed")] = line->lineClosed();
        object[QStringLiteral("intent")] = static_cast<int>(line->lineIntent());
    }
    return object;
}

static void initializeAnnotation(Okular::Annotation *annotation, const QString &id, const QString &contents, const QColor &color, double opacity)
{
    annotation->setUniqueName(id);
    annotation->setContents(contents);
    annotation->style().setColor(color);
    annotation->style().setOpacity(opacity);
    annotation->style().setWidth(2.0);
    annotation->setCreationDate(QDateTime::currentDateTime());
    annotation->setModificationDate(QDateTime::currentDateTime());
    annotation->setAuthor(Okular::Settings::identityAuthor());
}

} // namespace

RedbeamAutomationBridge::RedbeamAutomationBridge(Okular::Part *part)
    : QObject(part)
    , m_part(part)
    , m_server(new QLocalServer(this))
    , m_serverName(QStringLiteral("redbeam-okular-%1-%2").arg(QCoreApplication::applicationPid()).arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))
    , m_token(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_discoveryPath(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-okular-bridge.json"))
{
    QLocalServer::removeServer(m_serverName);
    connect(m_server, &QLocalServer::newConnection, this, &RedbeamAutomationBridge::handleNewConnection);
    if (m_server->listen(m_serverName)) {
        writeDiscoveryFile();
    }
}

RedbeamAutomationBridge::~RedbeamAutomationBridge()
{
    removeDiscoveryFile();
    if (m_server) {
        m_server->close();
        QLocalServer::removeServer(m_serverName);
    }
}

void RedbeamAutomationBridge::handleNewConnection()
{
    while (m_server->hasPendingConnections()) {
        QLocalSocket *socket = m_server->nextPendingConnection();
        m_buffers.insert(socket, QByteArray());
        connect(socket, &QLocalSocket::readyRead, this, &RedbeamAutomationBridge::handleReadyRead);
        connect(socket, &QLocalSocket::disconnected, this, &RedbeamAutomationBridge::handleDisconnected);
    }
}

void RedbeamAutomationBridge::handleReadyRead()
{
    auto *socket = qobject_cast<QLocalSocket *>(sender());
    if (!socket) {
        return;
    }

    QByteArray &buffer = m_buffers[socket];
    buffer.append(socket->readAll());
    while (true) {
        const int newline = buffer.indexOf('\n');
        if (newline < 0) {
            break;
        }
        const QByteArray line = buffer.left(newline).trimmed();
        buffer.remove(0, newline + 1);
        if (line.isEmpty()) {
            continue;
        }

        const QJsonDocument requestDocument = QJsonDocument::fromJson(line);
        const QJsonObject request = requestDocument.object();
        const QJsonValue id = request.value(QStringLiteral("id"));
        sendResponse(socket, id, handleRequest(request));
    }
}

void RedbeamAutomationBridge::handleDisconnected()
{
    auto *socket = qobject_cast<QLocalSocket *>(sender());
    if (!socket) {
        return;
    }
    m_buffers.remove(socket);
    socket->deleteLater();
}

QJsonObject RedbeamAutomationBridge::handleRequest(const QJsonObject &request)
{
    QJsonObject response;
    try {
        const QString method = request.value(QStringLiteral("method")).toString();
        const QString token = request.value(QStringLiteral("token")).toString();
        if (method != QLatin1String("hello") && token != m_token) {
            response[QStringLiteral("ok")] = false;
            response[QStringLiteral("error")] = QStringLiteral("unauthorized");
            return response;
        }
        response[QStringLiteral("ok")] = true;
        response[QStringLiteral("result")] = dispatch(method, request.value(QStringLiteral("params")).toObject());
    } catch (const std::exception &e) {
        response[QStringLiteral("ok")] = false;
        response[QStringLiteral("error")] = QString::fromUtf8(e.what());
    } catch (...) {
        response[QStringLiteral("ok")] = false;
        response[QStringLiteral("error")] = QStringLiteral("unknown bridge error");
    }
    return response;
}

QJsonObject RedbeamAutomationBridge::dispatch(const QString &method, const QJsonObject &params)
{
    if (method == QLatin1String("hello")) {
        QJsonObject result;
        result[QStringLiteral("protocolVersion")] = 1;
        result[QStringLiteral("serverName")] = m_serverName;
        result[QStringLiteral("pid")] = static_cast<double>(QCoreApplication::applicationPid());
        return result;
    }
    if (method == QLatin1String("get_state")) {
        return state();
    }

    const bool requiresHydratedRedbeamState = method == QLatin1String("get_scale") || method == QLatin1String("set_scale") || method == QLatin1String("list_scopes")
        || method == QLatin1String("get_scope_calculation") || method == QLatin1String("create_scope")
        || method == QLatin1String("update_scope") || method == QLatin1String("delete_scope") || method == QLatin1String("create_area") || method == QLatin1String("create_cutout")
        || method == QLatin1String("create_pattern_direction") || method == QLatin1String("create_polyline_measurement") || method == QLatin1String("create_dimension")
        || method == QLatin1String("list_annotations") || method == QLatin1String("delete_annotation");
    if (requiresHydratedRedbeamState) {
        const QJsonObject blocker = hydrationBlocker(method);
        if (!blocker.isEmpty()) {
            return blocker;
        }
    }

    if (method == QLatin1String("screenshot_viewport")) {
        return screenshotViewport();
    }
    if (method == QLatin1String("search_text")) {
        return searchText(params);
    }
    if (method == QLatin1String("go_to_page")) {
        return goToPage(params);
    }
    if (method == QLatin1String("center_on_rect")) {
        return centerOnRect(params);
    }
    if (method == QLatin1String("get_scale")) {
        return getScale();
    }
    if (method == QLatin1String("set_scale")) {
        return setScale(params);
    }
    if (method == QLatin1String("list_scopes")) {
        return listScopes();
    }
    if (method == QLatin1String("get_scope_calculation")) {
        return getScopeCalculation(params);
    }
    if (method == QLatin1String("create_scope")) {
        return createScope(params);
    }
    if (method == QLatin1String("update_scope")) {
        return updateScope(params);
    }
    if (method == QLatin1String("delete_scope")) {
        return deleteScope(params);
    }
    if (method == QLatin1String("create_area")) {
        return createArea(params, false);
    }
    if (method == QLatin1String("create_cutout")) {
        return createArea(params, true);
    }
    if (method == QLatin1String("create_pattern_direction")) {
        return createPatternDirection(params);
    }
    if (method == QLatin1String("create_polyline_measurement")) {
        return createPolylineMeasurement(params, false);
    }
    if (method == QLatin1String("create_dimension")) {
        return createPolylineMeasurement(params, true);
    }
    if (method == QLatin1String("list_annotations")) {
        return listAnnotations(params);
    }
    if (method == QLatin1String("delete_annotation")) {
        return deleteAnnotation(params);
    }

    QJsonObject result;
    result[QStringLiteral("error")] = QStringLiteral("unknown method: %1").arg(method);
    return result;
}

void RedbeamAutomationBridge::sendResponse(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &response)
{
    QJsonObject envelope;
    envelope[QStringLiteral("id")] = id;
    envelope[QStringLiteral("response")] = response;
    socket->write(QJsonDocument(envelope).toJson(QJsonDocument::Compact));
    socket->write("\n");
    socket->flush();
}

void RedbeamAutomationBridge::writeDiscoveryFile()
{
    QJsonObject discovery;
    discovery[QStringLiteral("serverName")] = m_serverName;
    discovery[QStringLiteral("token")] = m_token;
    discovery[QStringLiteral("pid")] = static_cast<double>(QCoreApplication::applicationPid());
    discovery[QStringLiteral("protocolVersion")] = 1;
    discovery[QStringLiteral("updatedAt")] = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    if (m_part) {
        discovery[QStringLiteral("document")] = m_part->realUrl().toDisplayString(QUrl::PreferLocalFile);
    }

    QDir().mkpath(QFileInfo(m_discoveryPath).absolutePath());
    QFile file(m_discoveryPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        file.write(QJsonDocument(discovery).toJson(QJsonDocument::Indented));
    }
}

void RedbeamAutomationBridge::removeDiscoveryFile()
{
    QFile::remove(m_discoveryPath);
}

QJsonObject RedbeamAutomationBridge::hydrationBlocker(const QString &method) const
{
    QJsonObject object;
    if (!m_part || !m_part->m_document || !m_part->m_pageView || !m_part->m_redbeamScopePanel) {
        return object;
    }

    const QString documentPath = m_part->realUrl().toDisplayString(QUrl::PreferLocalFile);
    QString reason;
    double expectedPayloadCalibration = 0.0;
    double actualPageCalibration = 0.0;
    int calibrationPage = -1;
    if (m_part->m_document->pages() == 0) {
        reason = QStringLiteral("document-pages-not-loaded");
    } else {
        reason = m_part->redbeamDocumentContextGateReason(documentPath);
        if (reason.isEmpty() && !m_part->m_redbeamScopePanel->isDocumentContextHydrated(documentPath, &reason)) {
            if (reason.startsWith(QLatin1String("document-context-mismatch"))) {
                reason = QStringLiteral("redbeam-document-context-not-started");
            } else if (reason.isEmpty()) {
                reason = QStringLiteral("redbeam-restore-pending");
            }
        }
        if (reason.isEmpty()) {
            calibrationPage = qBound(0, static_cast<int>(m_part->m_document->currentPage()), static_cast<int>(m_part->m_document->pages()) - 1);
            expectedPayloadCalibration = redbeamEmbeddedPayloadCalibrationForPage(m_part->m_document, calibrationPage);
            actualPageCalibration = feetPerPdfPoint(m_part->m_document, documentPath, calibrationPage);
            if (expectedPayloadCalibration > 0.0 && !redbeamCalibrationMatches(expectedPayloadCalibration, actualPageCalibration)) {
                reason = QStringLiteral("redbeam-payload-calibration-not-applied");
                if (!m_part->m_redbeamDocumentContextPending) {
                    redbeamBridgeLog(QStringLiteral("bridge-trigger-rehydrate reason=%1 page=%2 expected=%3 actual=%4 doc=%5")
                                         .arg(reason)
                                         .arg(calibrationPage)
                                         .arg(expectedPayloadCalibration, 0, 'g', 16)
                                         .arg(actualPageCalibration, 0, 'g', 16)
                                         .arg(documentPath));
                    m_part->redbeamBeginDocumentContextHydration(documentPath, QStringLiteral("payload-calibration-mismatch"));
                    m_part->updateRedbeamScopeDocumentContext();
                }
            }
        }
    }

    if (reason.isEmpty()) {
        if (!m_lastHydrationGateDiagnostic.isEmpty()) {
            redbeamBridgeLog(QStringLiteral("bridge-hydrated method=%1 loadGen=%2 panelGen=%3 doc=%4")
                                 .arg(method)
                                 .arg(m_part->m_redbeamDocumentContextLoadGeneration)
                                 .arg(m_part->m_redbeamScopePanel->documentContextHydrationGeneration())
                                 .arg(documentPath));
            m_lastHydrationGateDiagnostic.clear();
        }
        return object;
    }

    const int generation = m_part->m_redbeamScopePanel->documentContextHydrationGeneration();
    object[QStringLiteral("ok")] = false;
    object[QStringLiteral("status")] = QStringLiteral("blocked");
    object[QStringLiteral("code")] = QStringLiteral("document_context_not_hydrated");
    object[QStringLiteral("ready")] = false;
    object[QStringLiteral("error")] = QStringLiteral("redbeam document context not hydrated");
    object[QStringLiteral("reason")] = reason;
    object[QStringLiteral("method")] = method;
    object[QStringLiteral("document")] = documentPath;
    object[QStringLiteral("restoreGeneration")] = generation;
    object[QStringLiteral("documentLoadGeneration")] = m_part->m_redbeamDocumentContextLoadGeneration;
    if (expectedPayloadCalibration > 0.0) {
        object[QStringLiteral("page")] = calibrationPage;
        object[QStringLiteral("expectedPayloadCalibration")] = expectedPayloadCalibration;
        object[QStringLiteral("actualPageCalibration")] = actualPageCalibration;
    }

    const QString diagnostic = QStringLiteral("bridge-gated method=%1 loadGen=%2 panelGen=%3 reason=%4 doc=%5")
                                   .arg(method)
                                   .arg(m_part->m_redbeamDocumentContextLoadGeneration)
                                   .arg(generation)
                                   .arg(reason, documentPath);
    if (diagnostic != m_lastHydrationGateDiagnostic) {
        redbeamBridgeLog(diagnostic);
        m_lastHydrationGateDiagnostic = diagnostic;
    }
    return object;
}

QJsonObject RedbeamAutomationBridge::scaleForPage(int pageIndex) const
{
    QJsonObject object;
    const QString documentPath = m_part ? m_part->realUrl().toDisplayString(QUrl::PreferLocalFile) : QString();
    int boundedPage = -1;
    if (m_part && m_part->m_document && m_part->m_document->pages() > 0) {
        boundedPage = qBound(0, pageIndex, static_cast<int>(m_part->m_document->pages()) - 1);
    }
    const Redbeam::ScaleContext context = scaleContextForPage(m_part ? m_part->m_document : nullptr, boundedPage);
    const double scale = boundedPage >= 0 ? Redbeam::calibrationFeetPerPdfPoint(documentPath, boundedPage, context) : 0.0;
    object[QStringLiteral("isSet")] = scale > 0.0;
    object[QStringLiteral("feetPerPdfPoint")] = scale;
    object[QStringLiteral("unit")] = Redbeam::canonicalCalibrationUnit();
    object[QStringLiteral("pageUnitBasis")] = context.basis;
    object[QStringLiteral("pageWidthPdfPoints")] = context.pageWidthPdfPoints;
    object[QStringLiteral("pageHeightPdfPoints")] = context.pageHeightPdfPoints;
    object[QStringLiteral("legacyFeetPerOkularPageUnit")] = Redbeam::canonicalPdfPointToLegacyOkularScale(scale, context);
    object[QStringLiteral("page")] = boundedPage;
    object[QStringLiteral("documentPath")] = documentPath;
    if (m_part && m_part->m_redbeamScopePanel) {
        object[QStringLiteral("restoreGeneration")] = m_part->m_redbeamScopePanel->documentContextHydrationGeneration();
        object[QStringLiteral("documentLoadGeneration")] = m_part->m_redbeamDocumentContextLoadGeneration;
    }
    return object;
}

QJsonObject RedbeamAutomationBridge::state() const
{
    QJsonObject object;
    if (!m_part || !m_part->m_document || !m_part->m_pageView) {
        object[QStringLiteral("ready")] = false;
        object[QStringLiteral("reason")] = QStringLiteral("part-not-ready");
        return object;
    }

    const QJsonObject blocker = hydrationBlocker(QStringLiteral("get_state"));
    if (!blocker.isEmpty()) {
        object = blocker;
        object[QStringLiteral("pid")] = static_cast<double>(QCoreApplication::applicationPid());
        object[QStringLiteral("currentPage")] = m_part->m_document->pages() > 0 ? static_cast<int>(m_part->m_document->currentPage()) : -1;
        object[QStringLiteral("pages")] = static_cast<int>(m_part->m_document->pages());
        return object;
    }

    object[QStringLiteral("ready")] = true;
    object[QStringLiteral("pid")] = static_cast<double>(QCoreApplication::applicationPid());
    object[QStringLiteral("document")] = m_part->realUrl().toDisplayString(QUrl::PreferLocalFile);
    object[QStringLiteral("currentPage")] = static_cast<int>(m_part->m_document->currentPage());
    object[QStringLiteral("pages")] = static_cast<int>(m_part->m_document->pages());
    object[QStringLiteral("restoreGeneration")] = m_part->m_redbeamScopePanel ? m_part->m_redbeamScopePanel->documentContextHydrationGeneration() : 0;
    object[QStringLiteral("documentLoadGeneration")] = m_part->m_redbeamDocumentContextLoadGeneration;
    object[QStringLiteral("viewport")] = m_part->m_pageView->redbeamAutomationViewportState();
    object[QStringLiteral("calibration")] = getScale();
    return object;
}

QJsonObject RedbeamAutomationBridge::screenshotViewport() const
{
    QJsonObject object;
    if (!m_part || !m_part->m_pageView) {
        object[QStringLiteral("error")] = QStringLiteral("page view not ready");
        return object;
    }

    const QPixmap pixmap = m_part->m_pageView->viewport()->grab();
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    pixmap.save(&buffer, "PNG");

    object[QStringLiteral("mimeType")] = QStringLiteral("image/png");
    object[QStringLiteral("imageBase64")] = QString::fromLatin1(png.toBase64());
    object[QStringLiteral("width")] = pixmap.width();
    object[QStringLiteral("height")] = pixmap.height();
    object[QStringLiteral("state")] = state();
    return object;
}

QJsonObject RedbeamAutomationBridge::searchText(const QJsonObject &params) const
{
    QJsonObject object;
    QJsonArray results;
    if (!m_part || !m_part->m_document) {
        object[QStringLiteral("results")] = results;
        return object;
    }

    const QString query = params.value(QStringLiteral("query")).toString();
    const int maxResults = qMax(1, params.value(QStringLiteral("maxResults")).toInt(25));
    const int startPage = qMax(0, params.value(QStringLiteral("startPage")).toInt(0));
    const int endPage = qMin(static_cast<int>(m_part->m_document->pages()) - 1, params.value(QStringLiteral("endPage")).toInt(static_cast<int>(m_part->m_document->pages()) - 1));
    const Qt::CaseSensitivity sensitivity = params.value(QStringLiteral("caseSensitive")).toBool(false) ? Qt::CaseSensitive : Qt::CaseInsensitive;
    int searchId = 900001;

    if (!query.isEmpty()) {
        for (int pageIndex = startPage; pageIndex <= endPage && results.count() < maxResults; ++pageIndex) {
            const Okular::Page *page = m_part->m_document->page(pageIndex);
            if (!page) {
                continue;
            }

            std::unique_ptr<Okular::RegularAreaRect> lastMatch;
            while (results.count() < maxResults) {
                Okular::RegularAreaRect *match = page->findText(searchId, query, lastMatch ? Okular::NextResult : Okular::FromTop, sensitivity, lastMatch.get());
                if (!match) {
                    break;
                }
                std::unique_ptr<Okular::RegularAreaRect> current(match);
                QJsonObject result;
                result[QStringLiteral("page")] = pageIndex;
                result[QStringLiteral("text")] = page->text(current.get()).simplified().left(400);
                QJsonArray rects;
                for (const Okular::NormalizedRect &rect : *current) {
                    rects.append(normalizedRectToJson(rect));
                }
                result[QStringLiteral("rects")] = rects;
                if (!current->isEmpty()) {
                    result[QStringLiteral("rect")] = normalizedRectToJson(current->first());
                }
                results.append(result);
                lastMatch = std::move(current);
            }
        }
    }

    object[QStringLiteral("query")] = query;
    object[QStringLiteral("results")] = results;
    return object;
}

QJsonObject RedbeamAutomationBridge::goToPage(const QJsonObject &params)
{
    QJsonObject object;
    if (!m_part || !m_part->m_document) {
        object[QStringLiteral("ok")] = false;
        return object;
    }
    int page = params.value(QStringLiteral("page")).toInt(static_cast<int>(m_part->m_document->currentPage()));
    if (params.value(QStringLiteral("oneBased")).toBool(false)) {
        page -= 1;
    }
    page = qBound(0, page, static_cast<int>(m_part->m_document->pages()) - 1);
    const bool fitPage = params.value(QStringLiteral("fitPage")).toBool(false);
    const bool ok = (m_part->m_pageView && fitPage) ? m_part->m_pageView->redbeamAutomationGoToPage(page, true) : (m_part->m_document->setViewportPage(page, nullptr, false), true);
    object[QStringLiteral("ok")] = ok;
    object[QStringLiteral("page")] = page;
    object[QStringLiteral("state")] = state();
    return object;
}

QJsonObject RedbeamAutomationBridge::centerOnRect(const QJsonObject &params)
{
    QJsonObject object;
    if (!m_part || !m_part->m_pageView) {
        object[QStringLiteral("ok")] = false;
        return object;
    }
    const QJsonObject rectObject = params.value(QStringLiteral("rect")).toObject();
    QRectF rect(rectObject.value(QStringLiteral("left")).toDouble(),
                rectObject.value(QStringLiteral("top")).toDouble(),
                rectObject.value(QStringLiteral("right")).toDouble() - rectObject.value(QStringLiteral("left")).toDouble(),
                rectObject.value(QStringLiteral("bottom")).toDouble() - rectObject.value(QStringLiteral("top")).toDouble());
    if (rect.isNull() || rect.isEmpty()) {
        rect = QRectF(0.45, 0.45, 0.1, 0.1);
    }
    const bool ok = m_part->m_pageView->redbeamAutomationCenterOn(params.value(QStringLiteral("page")).toInt(static_cast<int>(m_part->m_document->currentPage())), rect, params.value(QStringLiteral("zoomFactor")).toDouble(0.0));
    object[QStringLiteral("ok")] = ok;
    object[QStringLiteral("state")] = state();
    return object;
}

QJsonObject RedbeamAutomationBridge::getScale() const
{
    if (!m_part || !m_part->m_document || m_part->m_document->pages() == 0) {
        return scaleForPage(-1);
    }
    return scaleForPage(static_cast<int>(m_part->m_document->currentPage()));
}

QJsonObject RedbeamAutomationBridge::setScale(const QJsonObject &params)
{
    QJsonObject object;
    if (!m_part || !m_part->m_document) {
        object[QStringLiteral("ok")] = false;
        return object;
    }
    const int pageIndex = qBound(0, params.value(QStringLiteral("page")).toInt(static_cast<int>(m_part->m_document->currentPage())), static_cast<int>(m_part->m_document->pages()) - 1);
    const Okular::Page *page = m_part->m_document->page(pageIndex);
    if (!page) {
        object[QStringLiteral("ok")] = false;
        return object;
    }

    const QList<Okular::NormalizedPoint> points = pointsFromJson(params);
    if (points.count() < 2) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("set_scale requires two points");
        return object;
    }

    double realFeet = params.value(QStringLiteral("realFeet")).toDouble(0.0);
    if (realFeet <= 0.0) {
        parseLengthFeet(params.value(QStringLiteral("realLength")).toString(), &realFeet);
    }
    const Redbeam::ScaleContext scaleContext = scaleContextForPage(m_part->m_document, pageIndex);
    const double pageWidthPdfPoints = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
    const double pageHeightPdfPoints = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
    const double pdfLength = distancePdfPoints(points[0], points[1], pageWidthPdfPoints, pageHeightPdfPoints);
    if (realFeet <= 0.0 || pdfLength <= 0.0) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("invalid real length or calibration geometry");
        return object;
    }

    const double newScale = realFeet / pdfLength;
    if (m_part->m_redbeamScopePanel) {
        m_part->m_redbeamScopePanel->setPageCalibrationFeetPerPdfPoint(pageIndex, newScale, QStringLiteral("bridge-set-scale"));
    } else {
        setFeetPerPdfPoint(m_part->m_document, m_part->realUrl().toDisplayString(QUrl::PreferLocalFile), pageIndex, newScale, QStringLiteral("bridge-set-scale"));
    }

    Okular::LineAnnotation *annotation = new Okular::LineAnnotation();
    initializeAnnotation(annotation, uniqueName(QStringLiteral("redbeam-calibration")), QStringLiteral("Redbeam Scale: %1").arg(formatFeetInches(realFeet)), QColor(QStringLiteral("#8a2be2")), 1.0);
    annotation->setLinePoints(points.mid(0, 2));
    annotation->setLineStartStyle(Okular::LineAnnotation::Slash);
    annotation->setLineEndStyle(Okular::LineAnnotation::Slash);
    annotation->setShowCaption(true);
    annotation->setLineIntent(Okular::LineAnnotation::Dimension);
    annotation->setBoundingRectangle(boundingRectForPoints(points.mid(0, 2)));
    m_part->m_document->addPageAnnotation(pageIndex, annotation);
    m_part->updateRedbeamScalePresetCombo();
    if (m_part->m_redbeamScopePanel) {
        m_part->m_redbeamScopePanel->refreshScopeViews();
    }

    object[QStringLiteral("ok")] = true;
    object[QStringLiteral("calibration")] = scaleForPage(pageIndex);
    object[QStringLiteral("annotation")] = annotationToJson(annotation, pageIndex);
    return object;
}

QJsonObject RedbeamAutomationBridge::listScopes() const
{
    QJsonObject object;
    QJsonArray scopesArray;
    if (!m_part || !m_part->m_redbeamScopeStore) {
        object[QStringLiteral("scopes")] = scopesArray;
        return object;
    }

    const QList<RedbeamScopeDefinition> scopes = m_part->m_redbeamScopeStore->scopes();
    for (const RedbeamScopeDefinition &scope : scopes) {
        const QString slug = redbeamScopeSlug(scope.id);
        QJsonObject scopeObject;
        scopeObject[QStringLiteral("id")] = scope.id;
        scopeObject[QStringLiteral("label")] = scope.label;
        scopeObject[QStringLiteral("type")] = scope.type;
        scopeObject[QStringLiteral("parameters")] = scope.parameters;

        QHash<QString, int> kindCounts;
        QSet<int> pages;
        if (m_part->m_document && !slug.isEmpty()) {
            const QString marker = QStringLiteral("-scope-") + slug + QLatin1Char('-');
            for (uint pageIndex = 0; pageIndex < m_part->m_document->pages(); ++pageIndex) {
                const Okular::Page *page = m_part->m_document->page(pageIndex);
                if (!page) {
                    continue;
                }
                for (const Okular::Annotation *annotation : page->annotations()) {
                    if (!annotation || !annotation->uniqueName().contains(marker)) {
                        continue;
                    }
                    pages.insert(static_cast<int>(pageIndex));
                    const QString uniqueName = annotation->uniqueName();
                    QString kind = QStringLiteral("Other");
                    if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
                        kind = QStringLiteral("Area");
                    } else if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
                        kind = QStringLiteral("Cutout");
                    } else if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"))) {
                        kind = QStringLiteral("Pattern Direction");
                    } else if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin"))) {
                        kind = QStringLiteral("Pattern Origin");
                    } else if (uniqueName.startsWith(QStringLiteral("redbeam-measure-"))) {
                        kind = QStringLiteral("Measure");
                    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-"))) {
                        kind = QStringLiteral("Markup");
                    }
                    kindCounts[kind] += 1;
                }
            }
        }

        QJsonObject countsObject;
        for (auto it = kindCounts.constBegin(); it != kindCounts.constEnd(); ++it) {
            countsObject[it.key()] = it.value();
        }
        QJsonArray pagesArray;
        QList<int> sortedPages = pages.values();
        std::sort(sortedPages.begin(), sortedPages.end());
        for (int pageIndex : sortedPages) {
            pagesArray.append(pageIndex);
        }
        scopeObject[QStringLiteral("annotationCounts")] = countsObject;
        scopeObject[QStringLiteral("pages")] = pagesArray;
        scopesArray.append(scopeObject);
    }

    object[QStringLiteral("scopes")] = scopesArray;
    object[QStringLiteral("documentPath")] = m_part->m_redbeamScopeStore->documentPath();
    return object;
}

QJsonObject RedbeamAutomationBridge::createScope(const QJsonObject &params)
{
    QJsonObject object;
    if (!m_part || !m_part->m_redbeamScopeStore) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("scope store not ready");
        return object;
    }

    QString label = params.value(QStringLiteral("label")).toString().trimmed();
    if (label.isEmpty()) {
        label = QStringLiteral("Scope %1").arg(m_part->m_redbeamScopeStore->scopes().count() + 1);
    }
    const QString type = redbeamBridgeCanonicalProductType(params.value(QStringLiteral("type")).toString(QStringLiteral("Baffle")));
    RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->addScope(label, type);

    if (params.contains(QStringLiteral("parameters"))) {
        const QJsonObject parameters = params.value(QStringLiteral("parameters")).toObject();
        for (auto it = parameters.begin(); it != parameters.end(); ++it) {
            scope.parameters[it.key()] = it.value();
        }
    }
    const QString explicitColor = params.value(QStringLiteral("scopeColor")).toString(params.value(QStringLiteral("color")).toString()).trimmed();
    if (!explicitColor.isEmpty()) {
        scope.parameters[QStringLiteral("scopeColor")] = explicitColor;
    }
    if (params.contains(QStringLiteral("parameters")) || !explicitColor.isEmpty()) {
        m_part->m_redbeamScopeStore->updateScope(scope);
    }

    object[QStringLiteral("ok")] = true;
    object[QStringLiteral("scope")] = redbeamScopeToJson(scope, m_part->m_document);
    object[QStringLiteral("scopes")] = listScopes().value(QStringLiteral("scopes"));
    return object;
}

QJsonObject RedbeamAutomationBridge::getScopeCalculation(const QJsonObject &params) const
{
    if (!m_part || !m_part->m_redbeamScopeStore || !m_part->m_redbeamScopePanel) {
        return redbeamBridgeFailure(QStringLiteral("scope_panel_not_ready"), QStringLiteral("The Redbeam scope panel is not ready."));
    }

    const QString scopeId = params.value(QStringLiteral("scopeId")).toString(params.value(QStringLiteral("id")).toString()).trimmed();
    const RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        QJsonObject failure = redbeamBridgeFailure(QStringLiteral("scope_not_found"), QStringLiteral("The requested scope does not exist."));
        failure[QStringLiteral("scopeId")] = scopeId;
        return failure;
    }

    return m_part->m_redbeamScopePanel->scopeCalculationStatus(scope.id);
}

QJsonObject RedbeamAutomationBridge::updateScope(const QJsonObject &params)
{
    QJsonObject object;
    if (!m_part || !m_part->m_redbeamScopeStore) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("scope store not ready");
        return object;
    }

    const QString scopeId = params.value(QStringLiteral("scopeId")).toString(params.value(QStringLiteral("id")).toString()).trimmed();
    RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("scope not found");
        object[QStringLiteral("scopeId")] = scopeId;
        return object;
    }

    if (params.contains(QStringLiteral("label"))) {
        const QString label = params.value(QStringLiteral("label")).toString().trimmed();
        if (label.isEmpty()) {
            object[QStringLiteral("ok")] = false;
            object[QStringLiteral("error")] = QStringLiteral("scope label cannot be empty");
            return object;
        }
        scope.label = label;
    }

    if (params.contains(QStringLiteral("type"))) {
        const QString newType = redbeamBridgeCanonicalProductType(params.value(QStringLiteral("type")).toString(scope.type));
        if (newType != scope.type) {
            const QJsonObject previousParameters = scope.parameters;
            scope.type = newType;
            scope.parameters = RedbeamScopeStore::defaultParametersForType(scope.type);
            const QString previousColor = previousParameters.value(QStringLiteral("scopeColor")).toString();
            if (!previousColor.isEmpty()) {
                scope.parameters[QStringLiteral("scopeColor")] = previousColor;
            }
        }
    }

    if (params.contains(QStringLiteral("parameters"))) {
        const QJsonObject parameters = params.value(QStringLiteral("parameters")).toObject();
        if (params.value(QStringLiteral("replaceParameters")).toBool(false)) {
            scope.parameters = RedbeamScopeStore::defaultParametersForType(scope.type);
        }
        for (auto it = parameters.begin(); it != parameters.end(); ++it) {
            scope.parameters[it.key()] = it.value();
        }
    }

    const QString explicitColor = params.value(QStringLiteral("scopeColor")).toString(params.value(QStringLiteral("color")).toString()).trimmed();
    if (!explicitColor.isEmpty()) {
        scope.parameters[QStringLiteral("scopeColor")] = explicitColor;
    }

    const bool ok = m_part->m_redbeamScopeStore->updateScope(scope);
    object[QStringLiteral("ok")] = ok;
    object[QStringLiteral("scope")] = redbeamScopeToJson(scope, m_part->m_document);
    object[QStringLiteral("scopes")] = listScopes().value(QStringLiteral("scopes"));
    return object;
}

QJsonObject RedbeamAutomationBridge::deleteScope(const QJsonObject &params)
{
    if (!m_part || !m_part->m_redbeamScopeStore) {
        return redbeamBridgeFailure(QStringLiteral("scope_store_not_ready"), QStringLiteral("The scope store is not ready."));
    }

    const QString scopeId = params.value(QStringLiteral("scopeId")).toString(params.value(QStringLiteral("id")).toString()).trimmed();
    RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        QJsonObject object = redbeamBridgeFailure(QStringLiteral("scope_not_found"), QStringLiteral("The requested scope does not exist."));
        object[QStringLiteral("scopeId")] = scopeId;
        return object;
    }

    QJsonObject object;
    const QList<ScopedAnnotationMatch> matches = redbeamScopedAnnotations(m_part->m_document, scope.id);
    QJsonArray pagesArray;
    const QJsonObject countsObject = redbeamScopeCountsToJson(matches, &pagesArray);
    object[QStringLiteral("scope")] = redbeamScopeToJson(scope, m_part->m_document);
    object[QStringLiteral("annotationCounts")] = countsObject;
    object[QStringLiteral("pages")] = pagesArray;
    object[QStringLiteral("matchedAnnotationCount")] = matches.count();

    if (!params.value(QStringLiteral("confirm")).toBool(false)) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("status")] = QStringLiteral("confirmation_required");
        object[QStringLiteral("code")] = QStringLiteral("confirmation_required");
        object[QStringLiteral("requiresConfirmation")] = true;
        object[QStringLiteral("message")] = QStringLiteral("Pass confirm:true to delete the scope. If managed annotations exist, explicitly choose deleteManagedAnnotations:true or preserveManagedAnnotations:true.");
        return object;
    }

    const bool deleteManagedAnnotations = params.value(QStringLiteral("deleteManagedAnnotations")).toBool(false);
    const bool preserveManagedAnnotations = params.value(QStringLiteral("preserveManagedAnnotations")).toBool(false);
    if (deleteManagedAnnotations && preserveManagedAnnotations) {
        QJsonObject failure = redbeamBridgeFailure(QStringLiteral("annotation_policy_conflict"),
                                                   QStringLiteral("Choose either deleteManagedAnnotations:true or preserveManagedAnnotations:true, not both."));
        failure[QStringLiteral("scope")] = object.value(QStringLiteral("scope"));
        failure[QStringLiteral("matchedAnnotationCount")] = matches.count();
        return failure;
    }
    if (!matches.isEmpty() && !deleteManagedAnnotations && !preserveManagedAnnotations) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("status")] = QStringLiteral("annotation_decision_required");
        object[QStringLiteral("code")] = QStringLiteral("annotation_decision_required");
        object[QStringLiteral("requiresAnnotationDecision")] = true;
        object[QStringLiteral("message")] =
            QStringLiteral("This scope still owns %1 managed annotation(s). Pass deleteManagedAnnotations:true to remove them, or preserveManagedAnnotations:true to intentionally leave them in the document.")
                .arg(matches.count());
        return object;
    }

    int deletedAnnotations = 0;
    if (deleteManagedAnnotations && m_part->m_document) {
        QList<QPair<int, QString>> managedTargets;
        QList<QPair<int, QString>> otherTargets;
        for (const ScopedAnnotationMatch &match : matches) {
            if (match.annotation && match.page >= 0) {
                const QPair<int, QString> target = qMakePair(match.page, match.annotation->uniqueName());
                if (RedbeamScopePanel::isManagedAnnotationForPersistence(match.annotation)) {
                    managedTargets.append(target);
                } else {
                    otherTargets.append(target);
                }
            }
        }

        for (const auto &target : std::as_const(otherTargets)) {
            const Okular::Page *page = m_part->m_document->page(target.first);
            Okular::Annotation *annotation = nullptr;
            if (page) {
                for (Okular::Annotation *candidate : page->annotations()) {
                    if (candidate && candidate->uniqueName() == target.second) {
                        annotation = candidate;
                        break;
                    }
                }
            }
            if (!annotation || !m_part->m_document->canRemovePageAnnotation(annotation)) {
                return redbeamBridgeFailure(QStringLiteral("annotation_delete_failed"),
                                            QStringLiteral("Could not remove scope annotation %1 from page %2.").arg(target.second).arg(target.first));
            }
            m_part->m_document->removePageAnnotation(target.first, annotation);
            ++deletedAnnotations;
        }

        if (!managedTargets.isEmpty()) {
            int removedManagedAnnotations = 0;
            if (!m_part->m_redbeamScopePanel
                || !m_part->m_redbeamScopePanel->removeManagedAnnotations(managedTargets, &removedManagedAnnotations)) {
                QJsonObject failure = redbeamBridgeFailure(QStringLiteral("annotation_delete_failed"),
                                                           QStringLiteral("One or more managed annotations could not be removed, so the scope was preserved."));
                failure[QStringLiteral("scope")] = object.value(QStringLiteral("scope"));
                failure[QStringLiteral("matchedAnnotationCount")] = matches.count();
                return failure;
            }
            deletedAnnotations += removedManagedAnnotations;
        }
    }

    const bool removedScope = m_part->m_redbeamScopeStore->removeScope(scope.id);
    object[QStringLiteral("ok")] = removedScope;
    object[QStringLiteral("status")] = removedScope ? QStringLiteral("deleted") : QStringLiteral("delete_failed");
    object[QStringLiteral("deletedManagedAnnotations")] = deletedAnnotations;
    object[QStringLiteral("annotationsPreserved")] = preserveManagedAnnotations && !matches.isEmpty();
    object[QStringLiteral("orphanedAnnotationCount")] = preserveManagedAnnotations ? matches.count() : 0;
    object[QStringLiteral("warning")] = deleteManagedAnnotations
        ? QStringLiteral("Scope and matching managed annotations were deleted.")
        : (preserveManagedAnnotations && !matches.isEmpty()
               ? QStringLiteral("Scope was deleted; matching annotations were explicitly preserved and no longer have a live scope definition.")
               : QStringLiteral("Scope was deleted."));
    object[QStringLiteral("scopes")] = listScopes().value(QStringLiteral("scopes"));
    return object;
}

QJsonObject RedbeamAutomationBridge::createArea(const QJsonObject &params, bool cutout)
{
    if (!m_part || !m_part->m_document || !m_part->m_redbeamScopeStore) {
        return redbeamBridgeFailure(QStringLiteral("document_not_ready"), QStringLiteral("The document and scope store must be ready before creating an area."));
    }

    QJsonObject pageFailure;
    int pageIndex = -1;
    if (!redbeamRequestedPageIndex(m_part->m_document, params, &pageIndex, &pageFailure)) {
        return pageFailure;
    }

    const Okular::Page *page = m_part->m_document->page(pageIndex);
    QList<Okular::NormalizedPoint> points = pointsFromJson(params);
    if (!page || points.count() < 3) {
        return redbeamBridgeFailure(QStringLiteral("invalid_geometry"), QStringLiteral("An area or cutout requires at least three points or a rectangle."));
    }

    const QString requestedScopeId = params.value(QStringLiteral("scopeId")).toString().trimmed();
    RedbeamScopeDefinition scope;
    if (!requestedScopeId.isEmpty()) {
        scope = m_part->m_redbeamScopeStore->scopeById(requestedScopeId);
        if (scope.id.isEmpty()) {
            QJsonObject failure = redbeamBridgeFailure(QStringLiteral("scope_not_found"), QStringLiteral("The requested scope does not exist; no annotation was created."));
            failure[QStringLiteral("scopeId")] = requestedScopeId;
            return failure;
        }
    }

    const Redbeam::ScaleContext scaleContext = scaleContextForPage(m_part->m_document, pageIndex);
    const double pageWidthPdfPoints = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
    const double pageHeightPdfPoints = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
    const double areaPdf = polygonAreaPdfPointsSquared(points, pageWidthPdfPoints, pageHeightPdfPoints);
    if (!std::isfinite(areaPdf) || areaPdf <= 0.0) {
        return redbeamBridgeFailure(QStringLiteral("degenerate_geometry"), QStringLiteral("The supplied points do not form a non-zero area."));
    }

    const double scale = feetPerPdfPoint(m_part->m_document, m_part->realUrl().toDisplayString(QUrl::PreferLocalFile), pageIndex);
    const QString scopeSlug = redbeamScopeSlug(scope.id);
    const QString prefix = scopeSlug.isEmpty()
        ? (cutout ? QStringLiteral("redbeam-cutout-mcp") : QStringLiteral("redbeam-area-mcp"))
        : QStringLiteral("%1-scope-%2").arg(cutout ? QStringLiteral("redbeam-cutout-mcp") : QStringLiteral("redbeam-area-mcp"), scopeSlug);
    Okular::LineAnnotation *annotation = new Okular::LineAnnotation();
    initializeAnnotation(annotation,
                         uniqueName(prefix),
                         areaContents(areaPdf, cutout, scale),
                         QColor(cutout ? QStringLiteral("#ff6a00") : QStringLiteral("#007eee")),
                         defaultOpacity);
    annotation->setLinePoints(points);
    annotation->setLineClosed(true);
    annotation->setLineInnerColor(QColor(cutout ? QStringLiteral("#ff6a00") : QStringLiteral("#007eee")));
    annotation->setBoundingRectangle(boundingRectForPoints(points));
    m_part->m_document->addPageAnnotation(pageIndex, annotation);

    QJsonObject object;
    object[QStringLiteral("ok")] = true;
    object[QStringLiteral("status")] = QStringLiteral("created");
    object[QStringLiteral("annotation")] = annotationToJson(annotation, pageIndex);
    object[QStringLiteral("areaPdfPointsSquared")] = areaPdf;
    object[QStringLiteral("scopeId")] = scope.id;
    if (scale > 0.0) {
        object[QStringLiteral("squareFeet")] = areaPdf * scale * scale;
    }
    return object;
}

QJsonObject RedbeamAutomationBridge::createPatternDirection(const QJsonObject &params)
{
    if (!m_part || !m_part->m_document || !m_part->m_redbeamScopeStore) {
        return redbeamBridgeFailure(QStringLiteral("document_not_ready"), QStringLiteral("The document and scope store must be ready before creating an orientation."));
    }

    QJsonObject pageFailure;
    int pageIndex = -1;
    if (!redbeamRequestedPageIndex(m_part->m_document, params, &pageIndex, &pageFailure)) {
        return pageFailure;
    }

    const Okular::Page *page = m_part->m_document->page(pageIndex);
    QList<Okular::NormalizedPoint> points = pointsFromJson(params);
    if (!page || points.count() < 2) {
        return redbeamBridgeFailure(QStringLiteral("invalid_geometry"), QStringLiteral("An orientation requires exactly two points."));
    }
    points = points.mid(0, 2);
    const double dx = points.at(1).x - points.at(0).x;
    const double dy = points.at(1).y - points.at(0).y;
    if (std::hypot(dx, dy) <= 1e-9) {
        return redbeamBridgeFailure(QStringLiteral("degenerate_geometry"), QStringLiteral("The orientation points must not be identical."));
    }

    const QString requestedScopeId = params.value(QStringLiteral("scopeId")).toString().trimmed();
    const RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->scopeById(requestedScopeId);
    if (scope.id.isEmpty()) {
        QJsonObject failure = redbeamBridgeFailure(QStringLiteral("scope_not_found"), QStringLiteral("The requested scope does not exist; no orientation was created."));
        failure[QStringLiteral("scopeId")] = requestedScopeId;
        return failure;
    }
    const QString scopeSlug = redbeamScopeSlug(scope.id);

    const bool pageDirection = params.value(QStringLiteral("pageDirection")).toBool(false);
    const bool scopeDirection = params.value(QStringLiteral("scopeDirection")).toBool(false);
    const QString requestedShapeId = params.value(QStringLiteral("shapeId")).toString().trimmed();
    const QString shapeUniqueName = params.value(QStringLiteral("shapeUniqueName")).toString().trimmed();
    if (scopeDirection && (pageDirection || !requestedShapeId.isEmpty() || !shapeUniqueName.isEmpty())) {
        return redbeamBridgeFailure(QStringLiteral("direction_target_conflict"),
                                    QStringLiteral("A scope default orientation cannot also specify pageDirection, shapeId, or shapeUniqueName."));
    }
    if (pageDirection && (!requestedShapeId.isEmpty() || !shapeUniqueName.isEmpty())) {
        return redbeamBridgeFailure(QStringLiteral("direction_target_conflict"),
                                    QStringLiteral("A page orientation cannot also specify shapeId or shapeUniqueName."));
    }

    QString shapeKey = redbeamNormalizedShapeId(requestedShapeId);
    const QString uniqueNameShapeKey = redbeamNormalizedShapeId(shapeUniqueName);
    if (!requestedShapeId.isEmpty() && shapeKey.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("invalid_shape_id"), QStringLiteral("shapeId must be the UUID of a Redbeam area."));
    }
    if (!requestedShapeId.isEmpty() && !shapeUniqueName.isEmpty() && (uniqueNameShapeKey.isEmpty() || uniqueNameShapeKey != shapeKey)) {
        return redbeamBridgeFailure(QStringLiteral("shape_reference_conflict"), QStringLiteral("shapeId and shapeUniqueName refer to different areas."));
    }
    if (shapeKey.isEmpty()) {
        shapeKey = uniqueNameShapeKey;
    }
    if (!pageDirection && !scopeDirection && shapeKey.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("direction_target_required"),
                                    QStringLiteral("Provide a valid shapeId/shapeUniqueName for an area orientation, set pageDirection:true, or set scopeDirection:true."));
    }

    if (!pageDirection && !scopeDirection) {
        const ScopedAnnotationMatch areaMatch = redbeamFindScopedArea(m_part->m_document, scopeSlug, shapeKey, shapeUniqueName);
        if (!areaMatch.annotation) {
            QJsonObject failure = redbeamBridgeFailure(QStringLiteral("shape_not_found"),
                                                       QStringLiteral("The requested area does not exist in this scope; no orientation was created."));
            failure[QStringLiteral("scopeId")] = scope.id;
            failure[QStringLiteral("shapeId")] = shapeKey;
            return failure;
        }
        if (areaMatch.page != pageIndex) {
            QJsonObject failure = redbeamBridgeFailure(QStringLiteral("shape_page_mismatch"),
                                                       QStringLiteral("The requested area is on page %1, not page %2.").arg(areaMatch.page).arg(pageIndex));
            failure[QStringLiteral("scopeId")] = scope.id;
            failure[QStringLiteral("shapeId")] = shapeKey;
            failure[QStringLiteral("shapePage")] = areaMatch.page;
            failure[QStringLiteral("requestedPage")] = pageIndex;
            return failure;
        }
    }

    const QString duplicatePolicy = params.value(QStringLiteral("duplicatePolicy")).toString(QStringLiteral("replace")).trimmed().toLower();
    if (duplicatePolicy != QLatin1String("replace") && duplicatePolicy != QLatin1String("reject")) {
        return redbeamBridgeFailure(QStringLiteral("invalid_duplicate_policy"), QStringLiteral("duplicatePolicy must be \"replace\" or \"reject\"."));
    }

    const QString prefix = scopeDirection ? QStringLiteral("redbeam-pattern-direction-default-scope-%1").arg(scopeSlug)
                                         : pageDirection ? QStringLiteral("redbeam-pattern-direction-page-scope-%1").arg(scopeSlug)
                                                         : QStringLiteral("redbeam-pattern-direction-shape-%1-scope-%2").arg(shapeKey, scopeSlug);
    const QString contents = scopeDirection ? QStringLiteral("Redbeam Orientation (Scope Default)")
                                            : pageDirection ? QStringLiteral("Redbeam Orientation (Page)") : QStringLiteral("Redbeam Orientation (Area)");
    QList<ScopedAnnotationMatch> existingDirections;
    QJsonArray existingDirectionIds;
    QJsonArray existingDirectionPages;
    const QString duplicatePrefix = prefix + QLatin1Char('-');
    const int firstDuplicatePage = scopeDirection ? 0 : pageIndex;
    const int lastDuplicatePage = scopeDirection ? static_cast<int>(m_part->m_document->pages()) - 1 : pageIndex;
    for (int duplicatePage = firstDuplicatePage; duplicatePage <= lastDuplicatePage; ++duplicatePage) {
        const Okular::Page *candidatePage = m_part->m_document->page(duplicatePage);
        if (!candidatePage) {
            continue;
        }
        for (Okular::Annotation *candidate : candidatePage->annotations()) {
            if (candidate && candidate->uniqueName().startsWith(duplicatePrefix)) {
                existingDirections.append({duplicatePage, candidate});
                existingDirectionIds.append(candidate->uniqueName());
                existingDirectionPages.append(duplicatePage);
            }
        }
    }
    if (!existingDirections.isEmpty() && duplicatePolicy == QLatin1String("reject")) {
        QJsonObject failure = redbeamBridgeFailure(QStringLiteral("direction_conflict"),
                                                   QStringLiteral("This target already has %1 orientation(s). Use duplicatePolicy:\"replace\" to replace them.")
                                                       .arg(existingDirections.count()));
        failure[QStringLiteral("status")] = QStringLiteral("conflict");
        failure[QStringLiteral("scopeId")] = scope.id;
        failure[QStringLiteral("page")] = pageIndex;
        failure[QStringLiteral("shapeId")] = shapeKey;
        failure[QStringLiteral("pageDirection")] = pageDirection;
        failure[QStringLiteral("scopeDirection")] = scopeDirection;
        failure[QStringLiteral("existingDirectionIds")] = existingDirectionIds;
        failure[QStringLiteral("existingDirectionPages")] = existingDirectionPages;
        return failure;
    }

    Okular::LineAnnotation *annotation = new Okular::LineAnnotation();
    initializeAnnotation(annotation, uniqueName(prefix), contents, QColor(QStringLiteral("#2580b4")), 0.92);
    annotation->setLinePoints(points);
    annotation->setBoundingRectangle(boundingRectForPoints(points));
    for (const ScopedAnnotationMatch &existingDirection : std::as_const(existingDirections)) {
        m_part->m_document->removePageAnnotation(existingDirection.page, existingDirection.annotation);
    }
    m_part->m_document->addPageAnnotation(pageIndex, annotation);

    QJsonObject object;
    object[QStringLiteral("ok")] = true;
    object[QStringLiteral("status")] = existingDirections.isEmpty() ? QStringLiteral("created") : QStringLiteral("replaced");
    object[QStringLiteral("annotation")] = annotationToJson(annotation, pageIndex);
    object[QStringLiteral("scopeId")] = scope.id;
    object[QStringLiteral("shapeId")] = shapeKey;
    object[QStringLiteral("pageDirection")] = pageDirection;
    object[QStringLiteral("scopeDirection")] = scopeDirection;
    object[QStringLiteral("sourcePage")] = pageIndex;
    QJsonObject target;
    target[QStringLiteral("kind")] = scopeDirection ? QStringLiteral("scope") : pageDirection ? QStringLiteral("page") : QStringLiteral("area");
    target[QStringLiteral("scopeId")] = scope.id;
    target[QStringLiteral("page")] = pageIndex;
    if (!shapeKey.isEmpty()) {
        target[QStringLiteral("shapeId")] = shapeKey;
    }
    object[QStringLiteral("target")] = target;
    object[QStringLiteral("replacedCount")] = existingDirections.count();
    object[QStringLiteral("replacedDirectionIds")] = existingDirectionIds;
    object[QStringLiteral("replacedDirectionPages")] = existingDirectionPages;
    return object;
}

QJsonObject RedbeamAutomationBridge::createPolylineMeasurement(const QJsonObject &params, bool dimension)
{
    QJsonObject object;
    if (!m_part || !m_part->m_document) {
        object[QStringLiteral("ok")] = false;
        return object;
    }
    const int pageIndex = qBound(0, params.value(QStringLiteral("page")).toInt(static_cast<int>(m_part->m_document->currentPage())), static_cast<int>(m_part->m_document->pages()) - 1);
    const Okular::Page *page = m_part->m_document->page(pageIndex);
    QList<Okular::NormalizedPoint> points = pointsFromJson(params);
    if (!page || points.count() < 2) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("measurement requires at least two points");
        return object;
    }
    if (dimension && points.count() > 2) {
        points = points.mid(0, 2);
    }

    const Redbeam::ScaleContext scaleContext = scaleContextForPage(m_part->m_document, pageIndex);
    const double pageWidthPdfPoints = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
    const double pageHeightPdfPoints = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
    const double lengthPdf = polylineLengthPdfPoints(points, false, pageWidthPdfPoints, pageHeightPdfPoints);
    const double scale = feetPerPdfPoint(m_part->m_document, m_part->realUrl().toDisplayString(QUrl::PreferLocalFile), pageIndex);
    Okular::LineAnnotation *annotation = new Okular::LineAnnotation();
    initializeAnnotation(annotation,
                         uniqueName(dimension ? QStringLiteral("redbeam-measure-dimension") : QStringLiteral("redbeam-measure-length")),
                         lengthContents(lengthPdf, dimension ? QStringLiteral("Dimension") : QStringLiteral("Length"), scale),
                         QColor(dimension ? QStringLiteral("#ff5500") : QStringLiteral("#0057ff")),
                         1.0);
    annotation->setLinePoints(points);
    annotation->setShowCaption(true);
    if (dimension) {
        annotation->setLineStartStyle(Okular::LineAnnotation::Slash);
        annotation->setLineEndStyle(Okular::LineAnnotation::Slash);
        annotation->setLineIntent(Okular::LineAnnotation::Dimension);
    }
    annotation->setBoundingRectangle(boundingRectForPoints(points));
    m_part->m_document->addPageAnnotation(pageIndex, annotation);

    object[QStringLiteral("ok")] = true;
    object[QStringLiteral("annotation")] = annotationToJson(annotation, pageIndex);
    object[QStringLiteral("lengthPdfPoints")] = lengthPdf;
    if (scale > 0.0) {
        object[QStringLiteral("feet")] = lengthPdf * scale;
    }
    return object;
}

QJsonObject RedbeamAutomationBridge::listAnnotations(const QJsonObject &params) const
{
    QJsonObject object;
    QJsonArray annotations;
    if (!m_part || !m_part->m_document) {
        object[QStringLiteral("annotations")] = annotations;
        return object;
    }

    const int firstPage = params.contains(QStringLiteral("page")) ? qBound(0, params.value(QStringLiteral("page")).toInt(), static_cast<int>(m_part->m_document->pages()) - 1) : 0;
    const int lastPage = params.contains(QStringLiteral("page")) ? firstPage : static_cast<int>(m_part->m_document->pages()) - 1;
    const bool redbeamOnly = params.value(QStringLiteral("redbeamOnly")).toBool(true);
    for (int pageIndex = firstPage; pageIndex <= lastPage; ++pageIndex) {
        const Okular::Page *page = m_part->m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (redbeamOnly && !isRedbeamAnnotation(annotation)) {
                continue;
            }
            annotations.append(annotationToJson(annotation, pageIndex));
        }
    }
    object[QStringLiteral("annotations")] = annotations;
    return object;
}

QJsonObject RedbeamAutomationBridge::deleteAnnotation(const QJsonObject &params)
{
    QJsonObject object;
    if (!m_part || !m_part->m_document) {
        object[QStringLiteral("ok")] = false;
        return object;
    }
    const QString id = params.value(QStringLiteral("id")).toString(params.value(QStringLiteral("uniqueName")).toString());
    if (id.isEmpty()) {
        object[QStringLiteral("ok")] = false;
        object[QStringLiteral("error")] = QStringLiteral("delete_annotation requires id");
        return object;
    }

    for (int pageIndex = 0; pageIndex < static_cast<int>(m_part->m_document->pages()); ++pageIndex) {
        const Okular::Page *page = m_part->m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (annotation->uniqueName() == id) {
                bool removed = false;
                if (RedbeamScopePanel::isManagedAnnotationForPersistence(annotation)) {
                    removed = m_part->m_redbeamScopePanel && m_part->m_redbeamScopePanel->removeManagedAnnotation(pageIndex, id);
                } else if (m_part->m_document->canRemovePageAnnotation(annotation)) {
                    m_part->m_document->removePageAnnotation(pageIndex, annotation);
                    removed = true;
                    const Okular::Page *updatedPage = m_part->m_document->page(pageIndex);
                    if (updatedPage) {
                        for (const Okular::Annotation *candidate : updatedPage->annotations()) {
                            if (candidate && candidate->uniqueName() == id) {
                                removed = false;
                                break;
                            }
                        }
                    }
                }
                object[QStringLiteral("ok")] = removed;
                object[QStringLiteral("status")] = removed ? QStringLiteral("deleted") : QStringLiteral("delete_failed");
                object[QStringLiteral("page")] = pageIndex;
                object[QStringLiteral("id")] = id;
                if (!removed) {
                    object[QStringLiteral("code")] = QStringLiteral("annotation_delete_failed");
                    object[QStringLiteral("error")] = QStringLiteral("The annotation could not be removed or remained present after deletion.");
                }
                return object;
            }
        }
    }
    object[QStringLiteral("ok")] = false;
    object[QStringLiteral("error")] = QStringLiteral("annotation not found");
    return object;
}
