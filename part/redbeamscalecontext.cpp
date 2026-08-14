/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamscalecontext.h"

#include "core/document.h"
#include "core/page.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSettings>
#include <QSizeF>
#include <QStandardPaths>

#include <cmath>

namespace Redbeam
{
namespace
{

static void redbeamScaleLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-scope.log"));
    if (!logFile.isOpen()) {
        (void)logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" scale ") + message + QLatin1Char('\n')).toUtf8());
        logFile.flush();
    }
}

static bool redbeamIsPositiveFinite(double value)
{
    return value > 0.0 && std::isfinite(value);
}

static QString legacyGlobalCalibrationUnitSettingsKey()
{
    return QStringLiteral("Redbeam/feetPerPdfPointUnit");
}

} // namespace

QString canonicalCalibrationUnit()
{
    return QStringLiteral("feetPerPdfPoint72");
}

QString payloadCalibrationUnitKey()
{
    return QStringLiteral("pageCalibrationUnit");
}

QString payloadCalibrationValueKey()
{
    return QStringLiteral("pageCalibrationsFeetPerPdfPoint");
}

QString legacyPayloadCalibrationValueKey()
{
    return QStringLiteral("calibrationFeetPerPdfPoint");
}

bool ScaleContext::isValid() const
{
    return pageNumber >= 0 && redbeamIsPositiveFinite(pageWidthPdfPoints) && redbeamIsPositiveFinite(pageHeightPdfPoints);
}

double ScaleContext::legacyOkularUnitsPerPdfPoint() const
{
    if (!redbeamIsPositiveFinite(okularUnitsPerPdfPointX) || !redbeamIsPositiveFinite(okularUnitsPerPdfPointY)) {
        return 1.0;
    }
    return std::sqrt(okularUnitsPerPdfPointX * okularUnitsPerPdfPointY);
}

ScaleContext scaleContextForPage(const Okular::Document *document, int pageNumber)
{
    const Okular::Page *page = nullptr;
    if (document && pageNumber >= 0 && pageNumber < static_cast<int>(document->pages())) {
        page = document->page(pageNumber);
    }
    return scaleContextForPage(document, page, pageNumber);
}

ScaleContext scaleContextForPage(const Okular::Document *document, const Okular::Page *page, int pageNumber)
{
    ScaleContext context;
    context.pageNumber = pageNumber;
    if (!page || pageNumber < 0) {
        context.basis = QStringLiteral("missing-page");
        return context;
    }

    QSizeF pageInches;
    if (document && pageNumber >= 0 && pageNumber < static_cast<int>(document->pages())) {
        pageInches = document->pageSizeInches(pageNumber);
    }

    if (pageInches.isValid() && redbeamIsPositiveFinite(pageInches.width()) && redbeamIsPositiveFinite(pageInches.height())) {
        context.pageWidthPdfPoints = pageInches.width() * PdfPointsPerDrawingInch;
        context.pageHeightPdfPoints = pageInches.height() * PdfPointsPerDrawingInch;
        context.okularUnitsPerPdfPointX = redbeamIsPositiveFinite(context.pageWidthPdfPoints) ? page->width() / context.pageWidthPdfPoints : 1.0;
        context.okularUnitsPerPdfPointY = redbeamIsPositiveFinite(context.pageHeightPdfPoints) ? page->height() / context.pageHeightPdfPoints : 1.0;
        context.basis = QStringLiteral("pdf-points-72-from-page-size-inches");
    } else {
        // Last-resort non-PDF/image fallback: keep the historic Okular page-geometry basis.
        context.pageWidthPdfPoints = page->width();
        context.pageHeightPdfPoints = page->height();
        context.okularUnitsPerPdfPointX = 1.0;
        context.okularUnitsPerPdfPointY = 1.0;
        context.basis = QStringLiteral("okular-page-units-fallback");
    }

    if (!context.isValid()) {
        context.pageWidthPdfPoints = 0.0;
        context.pageHeightPdfPoints = 0.0;
        context.basis = QStringLiteral("invalid-page-size");
    }
    return context;
}

QString scaleContextDiagnostic(const ScaleContext &context)
{
    return QStringLiteral("page=%1 basis=%2 pdfSize=%3x%4 legacyUnitsPerPdfPoint=%5")
        .arg(context.pageNumber)
        .arg(context.basis)
        .arg(context.pageWidthPdfPoints, 0, 'g', 12)
        .arg(context.pageHeightPdfPoints, 0, 'g', 12)
        .arg(context.legacyOkularUnitsPerPdfPoint(), 0, 'g', 12);
}

QPointF toPdfPoint(const Okular::NormalizedPoint &point, const ScaleContext &context)
{
    return QPointF(point.x * context.pageWidthPdfPoints, point.y * context.pageHeightPdfPoints);
}

double distancePdfPoints(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b, const ScaleContext &context)
{
    if (!context.isValid()) {
        return 0.0;
    }
    const QPointF pa = toPdfPoint(a, context);
    const QPointF pb = toPdfPoint(b, context);
    const double dx = pa.x() - pb.x();
    const double dy = pa.y() - pb.y();
    return std::sqrt(dx * dx + dy * dy);
}

double polylineLengthPdfPoints(const QList<Okular::NormalizedPoint> &points, bool closed, const ScaleContext &context)
{
    if (points.count() < 2 || !context.isValid()) {
        return 0.0;
    }
    double length = 0.0;
    for (int index = 1; index < points.count(); ++index) {
        length += distancePdfPoints(points.at(index - 1), points.at(index), context);
    }
    if (closed && points.count() > 2) {
        length += distancePdfPoints(points.constLast(), points.constFirst(), context);
    }
    return length;
}

double polygonAreaPdfPointsSquared(const QList<Okular::NormalizedPoint> &points, const ScaleContext &context)
{
    if (points.count() < 3 || !context.isValid()) {
        return 0.0;
    }
    double twiceArea = 0.0;
    for (int index = 0; index < points.count(); ++index) {
        const QPointF a = toPdfPoint(points.at(index), context);
        const QPointF b = toPdfPoint(points.at((index + 1) % points.count()), context);
        twiceArea += a.x() * b.y() - b.x() * a.y();
    }
    return qAbs(twiceArea) / 2.0;
}

double rectAreaPdfPointsSquared(const Okular::NormalizedRect &rect, const ScaleContext &context)
{
    if (!context.isValid()) {
        return 0.0;
    }
    return qAbs(rect.width() * context.pageWidthPdfPoints * rect.height() * context.pageHeightPdfPoints);
}

double presetFeetPerPdfPoint(double feetPerDrawingInch)
{
    return redbeamIsPositiveFinite(feetPerDrawingInch) ? feetPerDrawingInch / PdfPointsPerDrawingInch : 0.0;
}

double feetPerDrawingInchForCalibration(double feetPerPdfPoint)
{
    return redbeamIsPositiveFinite(feetPerPdfPoint) ? feetPerPdfPoint * PdfPointsPerDrawingInch : 0.0;
}

double legacyOkularScaleToCanonicalPdfPoint(double legacyFeetPerOkularUnit, const ScaleContext &context)
{
    if (!redbeamIsPositiveFinite(legacyFeetPerOkularUnit)) {
        return 0.0;
    }
    const double factor = context.isValid() ? context.legacyOkularUnitsPerPdfPoint() : 1.0;
    return legacyFeetPerOkularUnit * factor;
}

double canonicalPdfPointToLegacyOkularScale(double feetPerPdfPoint, const ScaleContext &context)
{
    if (!redbeamIsPositiveFinite(feetPerPdfPoint)) {
        return 0.0;
    }
    const double factor = context.isValid() ? context.legacyOkularUnitsPerPdfPoint() : 1.0;
    return redbeamIsPositiveFinite(factor) ? feetPerPdfPoint / factor : feetPerPdfPoint;
}

QString calibrationSettingsPrefix(const QString &documentPath)
{
    const QString normalizedPath = QDir::fromNativeSeparators(documentPath).trimmed().toLower();
    if (normalizedPath.isEmpty()) {
        return QStringLiteral("Redbeam/PageCalibration/global");
    }
    // Called on every calibration read, which happens per page crossing while
    // scrolling; memoize the hash per document path (UI thread only).
    static QHash<QString, QString> prefixCache;
    const auto cached = prefixCache.constFind(normalizedPath);
    if (cached != prefixCache.constEnd()) {
        return *cached;
    }
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(normalizedPath.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString prefix = QStringLiteral("Redbeam/PageCalibration/%1").arg(hash);
    if (prefixCache.size() > 256) {
        prefixCache.clear();
    }
    prefixCache.insert(normalizedPath, prefix);
    return prefix;
}

QString calibrationPageSettingsKey(const QString &documentPath, int pageNumber)
{
    return QStringLiteral("%1/page-%2/feetPerPdfPoint").arg(calibrationSettingsPrefix(documentPath)).arg(pageNumber);
}

QString calibrationPageUnitSettingsKey(const QString &documentPath, int pageNumber)
{
    return QStringLiteral("%1/page-%2/feetPerPdfPointUnit").arg(calibrationSettingsPrefix(documentPath)).arg(pageNumber);
}

void clearCalibrationSettings(const QString &documentPath)
{
    QSettings settings;
    settings.remove(calibrationSettingsPrefix(documentPath));
}

CalibrationReadResult readCalibration(const QString &documentPath, int pageNumber, const ScaleContext &context)
{
    CalibrationReadResult result;
    QSettings settings;
    bool ok = false;

    if (pageNumber >= 0) {
        const QString key = calibrationPageSettingsKey(documentPath, pageNumber);
        const double pageValue = settings.value(key, 0.0).toDouble(&ok);
        if (ok && redbeamIsPositiveFinite(pageValue)) {
            result.rawValue = pageValue;
            result.unit = settings.value(calibrationPageUnitSettingsKey(documentPath, pageNumber)).toString();
            if (result.unit == canonicalCalibrationUnit()) {
                result.feetPerPdfPoint = pageValue;
                result.source = QStringLiteral("page-canonical");
            } else {
                result.feetPerPdfPoint = legacyOkularScaleToCanonicalPdfPoint(pageValue, context);
                result.source = result.unit.isEmpty() ? QStringLiteral("page-legacy-unmarked-okular-unit") : QStringLiteral("page-legacy-%1").arg(result.unit);
                result.migratedLegacyOkularUnit = context.isValid();
            }
            return result;
        }
        if (!documentPath.trimmed().isEmpty()) {
            result.source = QStringLiteral("page-missing");
            return result;
        }
    }

    const double legacyValue = settings.value(QStringLiteral("Redbeam/feetPerPdfPoint"), 0.0).toDouble(&ok);
    if (ok && redbeamIsPositiveFinite(legacyValue)) {
        result.rawValue = legacyValue;
        result.unit = settings.value(legacyGlobalCalibrationUnitSettingsKey()).toString();
        if (result.unit == canonicalCalibrationUnit()) {
            result.feetPerPdfPoint = legacyValue;
            result.source = QStringLiteral("global-canonical-cache");
        } else {
            result.feetPerPdfPoint = legacyOkularScaleToCanonicalPdfPoint(legacyValue, context);
            result.source = result.unit.isEmpty() ? QStringLiteral("global-legacy-unmarked-okular-unit") : QStringLiteral("global-legacy-%1").arg(result.unit);
            result.migratedLegacyOkularUnit = context.isValid();
        }
    } else {
        result.source = QStringLiteral("missing");
    }
    return result;
}

double calibrationFeetPerPdfPoint(const QString &documentPath, int pageNumber, const ScaleContext &context)
{
    return readCalibration(documentPath, pageNumber, context).feetPerPdfPoint;
}

void setCalibrationFeetPerPdfPoint(const QString &documentPath, int pageNumber, double value, const QString &reason, const ScaleContext &context)
{
    if (pageNumber < 0 || !redbeamIsPositiveFinite(value)) {
        return;
    }
    QSettings settings;
    settings.setValue(calibrationPageSettingsKey(documentPath, pageNumber), value);
    settings.setValue(calibrationPageUnitSettingsKey(documentPath, pageNumber), canonicalCalibrationUnit());
    settings.setValue(QStringLiteral("Redbeam/feetPerPdfPoint"), value);
    settings.setValue(legacyGlobalCalibrationUnitSettingsKey(), canonicalCalibrationUnit());
    redbeamScaleLog(QStringLiteral("calibration-set reason=%1 page=%2 value=%3 unit=%4 %5 doc=%6")
                        .arg(reason.isEmpty() ? QStringLiteral("unspecified") : reason)
                        .arg(pageNumber)
                        .arg(value, 0, 'g', 16)
                        .arg(canonicalCalibrationUnit(), scaleContextDiagnostic(context), documentPath));
}

} // namespace Redbeam
