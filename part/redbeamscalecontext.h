/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAM_SCALE_CONTEXT_H
#define REDBEAM_SCALE_CONTEXT_H

#include "core/area.h"

#include <QList>
#include <QPointF>
#include <QString>

namespace Okular
{
class Document;
class Page;
}

namespace Redbeam
{

static constexpr double PdfPointsPerDrawingInch = 72.0;

QString canonicalCalibrationUnit();
QString payloadCalibrationUnitKey();
QString payloadCalibrationValueKey();
QString legacyPayloadCalibrationValueKey();

struct ScaleContext {
    int pageNumber = -1;
    double pageWidthPdfPoints = 0.0;
    double pageHeightPdfPoints = 0.0;
    double okularUnitsPerPdfPointX = 1.0;
    double okularUnitsPerPdfPointY = 1.0;
    QString basis;

    bool isValid() const;
    double legacyOkularUnitsPerPdfPoint() const;
};

struct CalibrationReadResult {
    double feetPerPdfPoint = 0.0;
    double rawValue = 0.0;
    QString source;
    QString unit;
    bool migratedLegacyOkularUnit = false;
};

ScaleContext scaleContextForPage(const Okular::Document *document, int pageNumber);
ScaleContext scaleContextForPage(const Okular::Document *document, const Okular::Page *page, int pageNumber);
QString scaleContextDiagnostic(const ScaleContext &context);

QPointF toPdfPoint(const Okular::NormalizedPoint &point, const ScaleContext &context);
double distancePdfPoints(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b, const ScaleContext &context);
double polylineLengthPdfPoints(const QList<Okular::NormalizedPoint> &points, bool closed, const ScaleContext &context);
double polygonAreaPdfPointsSquared(const QList<Okular::NormalizedPoint> &points, const ScaleContext &context);
double rectAreaPdfPointsSquared(const Okular::NormalizedRect &rect, const ScaleContext &context);

double presetFeetPerPdfPoint(double feetPerDrawingInch);
double feetPerDrawingInchForCalibration(double feetPerPdfPoint);
double legacyOkularScaleToCanonicalPdfPoint(double legacyFeetPerOkularUnit, const ScaleContext &context);
double canonicalPdfPointToLegacyOkularScale(double feetPerPdfPoint, const ScaleContext &context);

QString calibrationSettingsPrefix(const QString &documentPath);
QString calibrationPageSettingsKey(const QString &documentPath, int pageNumber);
QString calibrationPageUnitSettingsKey(const QString &documentPath, int pageNumber);
void clearCalibrationSettings(const QString &documentPath);

CalibrationReadResult readCalibration(const QString &documentPath, int pageNumber, const ScaleContext &context = ScaleContext());
double calibrationFeetPerPdfPoint(const QString &documentPath, int pageNumber, const ScaleContext &context = ScaleContext());
void setCalibrationFeetPerPdfPoint(const QString &documentPath, int pageNumber, double value, const QString &reason = QString(), const ScaleContext &context = ScaleContext());

} // namespace Redbeam

#endif
