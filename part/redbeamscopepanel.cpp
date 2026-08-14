/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamscopepanel.h"
#include "../redbeam/redbeamsettingsservice.h"
#include "redbeamicons.h"
#include "../redbeam/redbeamprojectsession.h"

#include "pageview.h"
#include "pageviewannotator.h"
#include "redbeamdocumentidentity.h"
#include "redbeamoverlaymanager.h"
#include "redbeamscalecontext.h"
#include "redbeamtakeoffexporter.h"

#include "core/annotations.h"
#include "core/document.h"
#include "core/generator.h"
#include "core/page.h"
#include "gui/pagepainter.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QDialogButtonBox>
#include <QDomDocument>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLineF>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVariant>
#include <QVBoxLayout>
#include <QVector>
#include <QUuid>
#include <QFile>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <limits>

#include <KLocalizedString>

namespace
{
QJsonArray redbeamScopeSnapshot(const QList<RedbeamScopeDefinition> &scopes)
{
    QJsonArray snapshot;
    for (const RedbeamScopeDefinition &scope : scopes) {
        snapshot.append(QJsonObject{{QStringLiteral("id"), scope.id},
                                    {QStringLiteral("label"), scope.label},
                                    {QStringLiteral("type"), scope.type},
                                    {QStringLiteral("parameters"), scope.parameters}});
    }
    return snapshot;
}

QString redbeamScopeSnapshotFingerprint(const QList<RedbeamScopeDefinition> &scopes)
{
    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(redbeamScopeSnapshot(scopes)).toJson(QJsonDocument::Compact),
                                                        QCryptographicHash::Sha256)
                                   .toHex());
}

static void redbeamScopeLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-scope.log"));
    static qint64 lastFlushMs = 0;
    if (!logFile.isOpen()) {
        (void)logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" ") + message + QLatin1Char('\n')).toUtf8());
        // Flushing every line stalls paints during refresh storms; cap the
        // flush rate and let the OS buffer absorb the rest.
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - lastFlushMs >= 250) {
            lastFlushMs = nowMs;
            logFile.flush();
        }
    }
}

struct RedbeamViewportSnapshot {
    Okular::DocumentViewport viewport;
    int horizontalScroll = 0;
    int verticalScroll = 0;
    bool valid = false;
};

static RedbeamViewportSnapshot redbeamCaptureViewport(Okular::Document *document, PageView *pageView)
{
    RedbeamViewportSnapshot snapshot;
    if (!document || !pageView) {
        return snapshot;
    }

    snapshot.viewport = document->viewport();
    snapshot.horizontalScroll = pageView->horizontalScrollBar() ? pageView->horizontalScrollBar()->value() : 0;
    snapshot.verticalScroll = pageView->verticalScrollBar() ? pageView->verticalScrollBar()->value() : 0;
    snapshot.valid = snapshot.viewport.isValid();
    return snapshot;
}

static void redbeamRestoreViewportScrollbars(PageView *pageView, const RedbeamViewportSnapshot &snapshot, const QString &reason)
{
    if (!snapshot.valid || !pageView) {
        return;
    }

    const int beforeHorizontal = pageView->horizontalScrollBar() ? pageView->horizontalScrollBar()->value() : -1;
    const int beforeVertical = pageView->verticalScrollBar() ? pageView->verticalScrollBar()->value() : -1;
    if (pageView->horizontalScrollBar()) {
        pageView->horizontalScrollBar()->setValue(qBound(pageView->horizontalScrollBar()->minimum(), snapshot.horizontalScroll, pageView->horizontalScrollBar()->maximum()));
    }
    if (pageView->verticalScrollBar()) {
        pageView->verticalScrollBar()->setValue(qBound(pageView->verticalScrollBar()->minimum(), snapshot.verticalScroll, pageView->verticalScrollBar()->maximum()));
    }
    if (pageView->viewport()) {
        pageView->viewport()->update();
    }

    const int afterHorizontal = pageView->horizontalScrollBar() ? pageView->horizontalScrollBar()->value() : -1;
    const int afterVertical = pageView->verticalScrollBar() ? pageView->verticalScrollBar()->value() : -1;
    if (beforeHorizontal != afterHorizontal || beforeVertical != afterVertical) {
        redbeamScopeLog(QStringLiteral("viewport-restore reason=%1 page=%2 h=%3->%4 targetH=%5 v=%6->%7 targetV=%8")
                            .arg(reason)
                            .arg(snapshot.viewport.pageNumber)
                            .arg(beforeHorizontal)
                            .arg(afterHorizontal)
                            .arg(snapshot.horizontalScroll)
                            .arg(beforeVertical)
                            .arg(afterVertical)
                            .arg(snapshot.verticalScroll));
    }
}

static void redbeamRestoreViewport(Okular::Document *document, PageView *pageView, const RedbeamViewportSnapshot &snapshot, const QString &reason)
{
    if (snapshot.valid && document) {
        document->setViewport(snapshot.viewport, nullptr, false, false);
    }
    redbeamRestoreViewportScrollbars(pageView, snapshot, reason);
    if (!snapshot.valid || !pageView) {
        return;
    }
    QPointer<PageView> guardedPageView(pageView);
    QTimer::singleShot(0, pageView, [guardedPageView, snapshot, reason]() {
        if (!guardedPageView) {
            return;
        }
        redbeamRestoreViewportScrollbars(guardedPageView.data(), snapshot, reason + QStringLiteral("-deferred"));
    });
}

constexpr int RedbeamAreaScopeTool = 1;
constexpr int RedbeamCutoutScopeTool = 2;
constexpr int RedbeamPatternOriginScopeTool = 3;
constexpr int RedbeamPatternDirectionScopeTool = 4;
constexpr int RedbeamMarkupPolygonScopeTool = 5;
constexpr int RedbeamTextHighlightScopeTool = 6;
constexpr int RedbeamTextCalloutScopeTool = 7;
constexpr int RedbeamLinearScopeTool = 8;
constexpr int RedbeamCountScopeTool = 9;

QString scopeSlug(const QString &value)
{
    QString slug = value.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return slug.left(64);
}

QString documentScopeFingerprint(const QString &documentPath)
{
    if (documentPath.isEmpty()) {
        return QStringLiteral("no-document");
    }
    return QString::fromLatin1(QCryptographicHash::hash(documentPath.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString payloadBackupSettingsKey(const QString &documentPath)
{
    return QStringLiteral("Redbeam/ScopeSidebar/%1/payloadBackup").arg(documentScopeFingerprint(documentPath));
}

QString contentRecoverySettingsKey(const QString &documentPath, const QString &leaf)
{
    const QString fingerprint = Redbeam::documentContentFingerprint(documentPath);
    if (fingerprint.isEmpty()) {
        return QString();
    }
    return QStringLiteral("Redbeam/ScopeSidebar/content-%1/%2").arg(fingerprint, leaf);
}

constexpr const char RedbeamEmbeddedPayloadPrefix[] = "redbeam-payload-";
constexpr int RedbeamEmbeddedPayloadChunkSize = 6000;

bool isRedbeamPayloadAnnotation(const Okular::Annotation *annotation)
{
    return annotation && annotation->uniqueName().startsWith(QLatin1String(RedbeamEmbeddedPayloadPrefix));
}

QByteArray redbeamEncodePayload(const QJsonObject &payload)
{
    return qCompress(QJsonDocument(payload).toJson(QJsonDocument::Compact), 9).toBase64();
}

QJsonObject redbeamDecodePayload(const QString &payloadText)
{
    const QByteArray raw = QByteArray::fromBase64(payloadText.toUtf8());
    const QByteArray uncompressed = qUncompress(raw);
    const QByteArray json = uncompressed.isEmpty() ? raw : uncompressed;
    return QJsonDocument::fromJson(json).object();
}

bool annotationBelongsToScope(const Okular::Annotation *annotation, const QString &scopeId)
{
    return annotation && !scopeSlug(scopeId).isEmpty() && annotation->uniqueName().contains(QStringLiteral("-scope-") + scopeSlug(scopeId) + QLatin1Char('-'));
}

bool isRedbeamPreviewAnnotation(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-"));
}

bool isManagedRedbeamAnnotation(const Okular::Annotation *annotation)
{
    if (!annotation || isRedbeamPreviewAnnotation(annotation) || isRedbeamPayloadAnnotation(annotation)) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-")) || uniqueName.startsWith(QStringLiteral("redbeam-pattern-"))
        || uniqueName.startsWith(QStringLiteral("redbeam-markup-")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-panel"))
        || uniqueName.startsWith(QStringLiteral("redbeam-layout-joint")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-connector"))
        || uniqueName.startsWith(QStringLiteral("redbeam-measure-")) || uniqueName.startsWith(QStringLiteral("redbeam-calibration"));
}

bool isAnyRedbeamLayoutAnnotation(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-panel")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-joint"))
        || uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-connector")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-"));
}

struct ScopedAnnotationRef {
    int page = -1;
    Okular::Annotation *annotation = nullptr;
};

static double redbeamCalibrationFeetPerPdfPoint(Okular::Document *document, const QString &documentPath, int pageNumber)
{
    const Redbeam::ScaleContext context = Redbeam::scaleContextForPage(document, pageNumber);
    return Redbeam::calibrationFeetPerPdfPoint(documentPath, pageNumber, context);
}

static void redbeamSetCalibrationFeetPerPdfPoint(Okular::Document *document, const QString &documentPath, int pageNumber, double value, const QString &reason)
{
    const Redbeam::ScaleContext context = Redbeam::scaleContextForPage(document, pageNumber);
    Redbeam::setCalibrationFeetPerPdfPoint(documentPath, pageNumber, value, reason, context);
}

static void redbeamClearPageCalibrationPayload(const QString &documentPath)
{
    Redbeam::clearCalibrationSettings(documentPath);
}

static QString redbeamCompactJsonObject(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

static QJsonObject redbeamSanitizePageCalibrationPayload(const QJsonObject &object)
{
    QJsonObject sanitized;
    for (auto it = object.begin(); it != object.end(); ++it) {
        bool ok = false;
        const int pageNumber = it.key().toInt(&ok);
        const double value = it.value().toDouble(0.0);
        if (ok && pageNumber >= 0 && value > 0.0 && std::isfinite(value)) {
            sanitized[QString::number(pageNumber)] = value;
        }
    }
    return sanitized;
}

static QJsonObject redbeamCalibrationPayloadFromProjectPayload(const QJsonObject &payload, QString *source)
{
    if (source) {
        source->clear();
    }
    if (payload.contains(Redbeam::payloadCalibrationValueKey()) && payload.value(Redbeam::payloadCalibrationValueKey()).isObject()) {
        if (source) {
            *source = Redbeam::payloadCalibrationValueKey();
        }
        return redbeamSanitizePageCalibrationPayload(payload.value(Redbeam::payloadCalibrationValueKey()).toObject());
    }

    const double legacyCalibration = payload.value(Redbeam::legacyPayloadCalibrationValueKey()).toDouble(0.0);
    if (legacyCalibration > 0.0 && std::isfinite(legacyCalibration)) {
        if (source) {
            *source = Redbeam::legacyPayloadCalibrationValueKey();
        }
        QJsonObject object;
        object[QStringLiteral("0")] = legacyCalibration;
        return object;
    }
    return QJsonObject();
}

static QString redbeamCalibrationPayloadSummary(const QJsonObject &object)
{
    if (object.isEmpty()) {
        return QStringLiteral("{}");
    }
    QStringList values;
    for (auto it = object.begin(); it != object.end(); ++it) {
        values.append(QStringLiteral("%1=%2").arg(it.key()).arg(it.value().toDouble(0.0), 0, 'g', 16));
    }
    return QStringLiteral("{%1}").arg(values.join(QLatin1Char(',')));
}

static void redbeamRestorePageCalibrationPayload(Okular::Document *document, const QString &documentPath, const QJsonObject &object, const QString &reason)
{
    const QJsonObject sanitized = redbeamSanitizePageCalibrationPayload(object);
    for (auto it = sanitized.begin(); it != sanitized.end(); ++it) {
        bool ok = false;
        const int pageNumber = it.key().toInt(&ok);
        const double value = it.value().toDouble(0.0);
        if (ok && pageNumber >= 0 && value > 0.0 && std::isfinite(value)) {
            redbeamSetCalibrationFeetPerPdfPoint(document, documentPath, pageNumber, value, reason);
        }
    }
}

static bool redbeamParseScopeNumber(const QString &text, double *value)
{
    bool ok = false;
    const double parsed = text.trimmed().toDouble(&ok);
    if (!ok) {
        return false;
    }
    if (value) {
        *value = parsed;
    }
    return true;
}

static bool redbeamScopeUnitToFeet(double value, const QString &unit, double *feet)
{
    const QString normalized = unit.trimmed().toLower();
    double resultFeet = value;
    if (normalized == QStringLiteral("in")) {
        resultFeet = value / 12.0;
    } else if (normalized == QStringLiteral("ft")) {
        resultFeet = value;
    } else if (normalized == QStringLiteral("mm")) {
        resultFeet = value / 304.8;
    } else if (normalized == QStringLiteral("cm")) {
        resultFeet = value / 30.48;
    } else if (normalized == QStringLiteral("m")) {
        resultFeet = value * 3.280839895;
    } else {
        return false;
    }
    if (feet) {
        *feet = resultFeet;
    }
    return true;
}

static QString redbeamCanonicalProductType(const QString &type)
{
    const QString normalized = type.trimmed().toLower();
    if (normalized == QStringLiteral("panel") || normalized == QStringLiteral("panels")) {
        return QStringLiteral("Panels");
    }
    if (normalized == QStringLiteral("plank") || normalized == QStringLiteral("planks")) {
        return QStringLiteral("Planks");
    }
    if (normalized == QStringLiteral("baffle cassette") || normalized == QStringLiteral("baffle cassettes") || normalized == QStringLiteral("cassette") || normalized == QStringLiteral("cassettes")) {
        return QStringLiteral("Baffle Cassette");
    }
    // Typed fallback for real hybrid systems (44 Wall Street validation §1):
    // without this case a Custom Assembly scope silently calculated as Baffle.
    if (normalized == QStringLiteral("custom assembly") || normalized == QStringLiteral("custom-assembly") || normalized == QStringLiteral("custom_assembly") || normalized == QStringLiteral("custom")) {
        return QStringLiteral("Custom Assembly");
    }
    return QStringLiteral("Baffle");
}

static bool redbeamIsCustomAssemblyScope(const QString &type)
{
    return redbeamCanonicalProductType(type) == QStringLiteral("Custom Assembly");
}

static bool redbeamIsPanelScope(const RedbeamScopeDefinition &scope)
{
    return redbeamCanonicalProductType(scope.type) == QStringLiteral("Panels");
}

static bool redbeamIsPlankScope(const RedbeamScopeDefinition &scope)
{
    return redbeamCanonicalProductType(scope.type) == QStringLiteral("Planks");
}

static bool redbeamIsBaffleCassetteScope(const RedbeamScopeDefinition &scope)
{
    return redbeamCanonicalProductType(scope.type) == QStringLiteral("Baffle Cassette");
}

static bool redbeamMeasureParameterToFeet(const RedbeamScopeDefinition &scope, const QString &valueParameter, const QString &unitParameter, double *feet)
{
    double value = 0.0;
    if (!redbeamParseScopeNumber(scope.parameters.value(valueParameter).toString(), &value) || value <= 0.0) {
        return false;
    }
    return redbeamScopeUnitToFeet(value, scope.parameters.value(unitParameter).toString(), feet) && (!feet || *feet > 0.0);
}

static QString redbeamUnitDisplayText(const QString &unit)
{
    const QString normalized = unit.trimmed().toLower();
    if (normalized == QStringLiteral("ft")) {
        return QStringLiteral("ft");
    }
    if (normalized == QStringLiteral("in")) {
        return QStringLiteral("in");
    }
    if (normalized == QStringLiteral("mm") || normalized == QStringLiteral("cm") || normalized == QStringLiteral("m")) {
        return normalized;
    }
    return QStringLiteral("in");
}

static QString redbeamUnitBadgeText(const QString &unit)
{
    return QStringLiteral(" %1").arg(redbeamUnitDisplayText(unit));
}

static QString redbeamCanonicalUnitToken(QString unit)
{
    unit = unit.trimmed().toLower();
    if (unit == QStringLiteral("'") || unit == QStringLiteral("ft") || unit == QStringLiteral("foot") || unit == QStringLiteral("feet")) {
        return QStringLiteral("ft");
    }
    if (unit == QStringLiteral("\"") || unit == QStringLiteral("in") || unit == QStringLiteral("inch") || unit == QStringLiteral("inches")) {
        return QStringLiteral("in");
    }
    if (unit == QStringLiteral("mm") || unit == QStringLiteral("cm") || unit == QStringLiteral("m")) {
        return unit;
    }
    return QString();
}

static bool redbeamParseNumberOrFraction(const QString &text, double *value)
{
    QString input = text.trimmed();
    if (input.isEmpty()) {
        return false;
    }
    input.replace(QChar(0x2212), QLatin1Char('-'));
    input.replace(QLatin1Char(','), QString());
    const QStringList parts = input.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    double total = 0.0;
    bool sawFraction = false;
    for (const QString &part : parts) {
        if (part.contains(QLatin1Char('/'))) {
            const QStringList fraction = part.split(QLatin1Char('/'));
            if (fraction.size() != 2) {
                return false;
            }
            bool numeratorOk = false;
            bool denominatorOk = false;
            const double numerator = fraction.at(0).toDouble(&numeratorOk);
            const double denominator = fraction.at(1).toDouble(&denominatorOk);
            if (!numeratorOk || !denominatorOk || denominator == 0.0) {
                return false;
            }
            total += numerator / denominator;
            sawFraction = true;
        } else {
            bool ok = false;
            const double parsed = part.toDouble(&ok);
            if (!ok) {
                return false;
            }
            total += parsed;
        }
    }
    if (!sawFraction && parts.size() == 1) {
        bool ok = false;
        total = input.toDouble(&ok);
        if (!ok) {
            return false;
        }
    }
    if (value) {
        *value = total;
    }
    return std::isfinite(total);
}

static QString redbeamFormatMeasureValue(double value)
{
    QString text = QString::number(value, 'f', 6);
    while (text.contains(QLatin1Char('.')) && text.endsWith(QLatin1Char('0'))) {
        text.chop(1);
    }
    if (text.endsWith(QLatin1Char('.'))) {
        text.chop(1);
    }
    return text;
}

static bool redbeamParseMeasureInput(const QString &inputText, const QString &fallbackUnit, QString *valueText, QString *unitText)
{
    QString input = inputText.trimmed();
    if (input.isEmpty()) {
        if (valueText) {
            valueText->clear();
        }
        if (unitText) {
            *unitText = redbeamCanonicalUnitToken(fallbackUnit).isEmpty() ? QStringLiteral("in") : redbeamCanonicalUnitToken(fallbackUnit);
        }
        return true;
    }

    input.replace(QChar(0x2019), QLatin1Char('\''));
    input.replace(QChar(0x2032), QLatin1Char('\''));
    input.replace(QChar(0x201D), QLatin1Char('"'));
    input.replace(QChar(0x2033), QLatin1Char('"'));

    if (input.contains(QLatin1Char('\''))) {
        const int feetMark = input.indexOf(QLatin1Char('\''));
        double feet = 0.0;
        if (!redbeamParseNumberOrFraction(input.left(feetMark), &feet)) {
            return false;
        }
        QString inchesText = input.mid(feetMark + 1).trimmed();
        inchesText.remove(QStringLiteral("inches"), Qt::CaseInsensitive);
        inchesText.remove(QStringLiteral("inch"), Qt::CaseInsensitive);
        inchesText.remove(QStringLiteral("in"), Qt::CaseInsensitive);
        inchesText.remove(QLatin1Char('"'));
        inchesText.remove(QLatin1Char('-'));
        double inches = 0.0;
        if (!inchesText.trimmed().isEmpty() && !redbeamParseNumberOrFraction(inchesText, &inches)) {
            return false;
        }
        if (valueText) {
            *valueText = redbeamFormatMeasureValue(feet + inches / 12.0);
        }
        if (unitText) {
            *unitText = QStringLiteral("ft");
        }
        return true;
    }

    const QRegularExpression suffixRe(QStringLiteral(R"(^\s*(.+?)\s*(mm|cm|m|ft|feet|foot|in|inch|inches|['\"])\s*$)"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = suffixRe.match(input);
    QString numberText = input;
    QString unit = redbeamCanonicalUnitToken(fallbackUnit);
    if (unit.isEmpty()) {
        unit = QStringLiteral("in");
    }
    if (match.hasMatch()) {
        numberText = match.captured(1);
        unit = redbeamCanonicalUnitToken(match.captured(2));
        if (unit.isEmpty()) {
            return false;
        }
    }

    double value = 0.0;
    if (!redbeamParseNumberOrFraction(numberText, &value)) {
        return false;
    }
    if (valueText) {
        *valueText = redbeamFormatMeasureValue(value);
    }
    if (unitText) {
        *unitText = unit;
    }
    return true;
}

static QList<Okular::NormalizedPoint> redbeamAnnotationPoints(const Okular::Annotation *annotation)
{
    if (const auto *line = dynamic_cast<const Okular::LineAnnotation *>(annotation)) {
        QList<Okular::NormalizedPoint> points = line->transformedLinePoints();
        if (points.isEmpty()) {
            points = line->linePoints();
        }
        return points;
    }

    const Okular::NormalizedRect rect = annotation ? annotation->boundingRectangle() : Okular::NormalizedRect();
    if (rect.isNull()) {
        return {};
    }
    return {
        Okular::NormalizedPoint(rect.left, rect.top),
        Okular::NormalizedPoint(rect.right, rect.top),
        Okular::NormalizedPoint(rect.right, rect.bottom),
        Okular::NormalizedPoint(rect.left, rect.bottom),
    };
}

static QPolygonF redbeamPdfPolygon(const QList<Okular::NormalizedPoint> &points, double pageWidth, double pageHeight)
{
    QPolygonF polygon;
    polygon.reserve(points.size());
    for (const Okular::NormalizedPoint &point : points) {
        polygon << QPointF(point.x * pageWidth, point.y * pageHeight);
    }
    return polygon;
}

static QPainterPath redbeamAnnotationPath(const Okular::Annotation *annotation, double pageWidth, double pageHeight)
{
    QPainterPath path;
    const QList<Okular::NormalizedPoint> points = redbeamAnnotationPoints(annotation);
    if (points.isEmpty()) {
        return path;
    }

    const QString uniqueName = annotation->uniqueName();
    if (points.size() >= 3 && (uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-")))) {
        const QPolygonF polygon = redbeamPdfPolygon(points, pageWidth, pageHeight);
        if (!polygon.isEmpty()) {
            path.addPolygon(polygon);
            path.closeSubpath();
        }
        return path;
    }

    const QPolygonF polygon = redbeamPdfPolygon(points, pageWidth, pageHeight);
    if (!polygon.isEmpty()) {
        path.addPolygon(polygon);
        path.closeSubpath();
    }
    return path;
}

static bool redbeamNormalizedPointsClose(const Okular::NormalizedPoint &a, const Okular::NormalizedPoint &b)
{
    constexpr double epsilon = 0.000001;
    return qAbs(a.x - b.x) <= epsilon && qAbs(a.y - b.y) <= epsilon;
}

static Okular::NormalizedRect redbeamBoundingRectForPoints(const QList<Okular::NormalizedPoint> &points)
{
    if (points.isEmpty()) {
        return Okular::NormalizedRect();
    }

    double minX = points.constFirst().x;
    double maxX = points.constFirst().x;
    double minY = points.constFirst().y;
    double maxY = points.constFirst().y;
    for (const Okular::NormalizedPoint &point : points) {
        minX = qMin(minX, point.x);
        maxX = qMax(maxX, point.x);
        minY = qMin(minY, point.y);
        maxY = qMax(maxY, point.y);
    }
    return Okular::NormalizedRect(qBound(0.0, minX, 1.0), qBound(0.0, minY, 1.0), qBound(0.0, maxX, 1.0), qBound(0.0, maxY, 1.0));
}

static bool redbeamNonRedbeamAreaGeometry(const Okular::Annotation *annotation, QList<Okular::NormalizedPoint> *points = nullptr, Okular::NormalizedRect *boundingRect = nullptr, bool *rectangleGeometry = nullptr)
{
    if (rectangleGeometry) {
        *rectangleGeometry = false;
    }
    if (!annotation || annotation->uniqueName().startsWith(QStringLiteral("redbeam-"))) {
        return false;
    }

    QList<Okular::NormalizedPoint> geometryPoints;
    Okular::NormalizedRect geometryBounds;
    bool isRectangle = false;

    if (const auto *line = dynamic_cast<const Okular::LineAnnotation *>(annotation)) {
        geometryPoints = line->linePoints();
        if (geometryPoints.isEmpty()) {
            geometryPoints = line->transformedLinePoints();
        }
        if (geometryPoints.size() < 3) {
            return false;
        }
        const bool duplicatedClosingPoint = redbeamNormalizedPointsClose(geometryPoints.constFirst(), geometryPoints.constLast());
        if (!line->lineClosed() && !duplicatedClosingPoint) {
            return false;
        }
        if (duplicatedClosingPoint && geometryPoints.size() > 3) {
            geometryPoints.removeLast();
        }
        if (geometryPoints.size() < 3) {
            return false;
        }
        geometryBounds = annotation->boundingRectangle();
        if (geometryBounds.isNull()) {
            geometryBounds = redbeamBoundingRectForPoints(geometryPoints);
        }
    } else if (const auto *geom = dynamic_cast<const Okular::GeomAnnotation *>(annotation)) {
        if (geom->geometricalType() != Okular::GeomAnnotation::InscribedSquare) {
            return false;
        }
        geometryBounds = geom->boundingRectangle();
        if (geometryBounds.isNull()) {
            return false;
        }
        geometryPoints = {
            Okular::NormalizedPoint(geometryBounds.left, geometryBounds.top),
            Okular::NormalizedPoint(geometryBounds.right, geometryBounds.top),
            Okular::NormalizedPoint(geometryBounds.right, geometryBounds.bottom),
            Okular::NormalizedPoint(geometryBounds.left, geometryBounds.bottom),
        };
        isRectangle = true;
    } else {
        return false;
    }

    const QPolygonF normalizedPolygon = redbeamPdfPolygon(geometryPoints, 1.0, 1.0);
    double twiceNormalizedArea = 0.0;
    for (int index = 0; index < normalizedPolygon.size(); ++index) {
        const QPointF &a = normalizedPolygon.at(index);
        const QPointF &b = normalizedPolygon.at((index + 1) % normalizedPolygon.size());
        twiceNormalizedArea += a.x() * b.y() - b.x() * a.y();
    }
    if (qAbs(twiceNormalizedArea * 0.5) <= 0.00000001) {
        return false;
    }

    if (points) {
        *points = geometryPoints;
    }
    if (boundingRect) {
        *boundingRect = geometryBounds.isNull() ? redbeamBoundingRectForPoints(geometryPoints) : geometryBounds;
    }
    if (rectangleGeometry) {
        *rectangleGeometry = isRectangle;
    }
    return true;
}

static double redbeamSignedPolygonAreaPdfPointsSquared(const QPolygonF &polygon)
{
    if (polygon.size() < 3) {
        return 0.0;
    }
    double twiceArea = 0.0;
    for (int index = 0; index < polygon.size(); ++index) {
        const QPointF &a = polygon.at(index);
        const QPointF &b = polygon.at((index + 1) % polygon.size());
        twiceArea += a.x() * b.y() - b.x() * a.y();
    }
    return twiceArea * 0.5;
}

static QList<QPolygonF> redbeamPathBoundaryPolygons(const QPainterPath &path)
{
    // Use real subpath boundaries for takeoff geometry. QPainterPath::toFillPolygons()
    // may insert artificial bridge/rewind edges to represent holes/cutouts as filled
    // polygons; those bridge edges are render artifacts, not construction boundaries.
    // If layout clipping treats them as boundaries, connectors/end caps line up along
    // diagonal seams through otherwise rectilinear scopes.
    QList<QPolygonF> polygons = path.toSubpathPolygons();
    if (polygons.isEmpty()) {
        polygons = path.toFillPolygons();
    }
    return polygons;
}

static double redbeamPathAreaPdfPointsSquared(const QPainterPath &path)
{
    // Material area with openings removed. QPainterPath::toFillPolygons() does not preserve
    // the reverse winding that QPainterPath::subtracted() gives a cutout, so summing signed
    // areas over its output ADDS every opening instead of removing it. Classify the real
    // subpaths by nesting depth instead: even depth is material, odd depth is an opening.
    // This also stays correct when one cutout splits a region into disjoint pieces.
    const QList<QPolygonF> polygons = redbeamPathBoundaryPolygons(path);
    if (polygons.isEmpty()) {
        return 0.0;
    }
    if (polygons.size() == 1) {
        return qAbs(redbeamSignedPolygonAreaPdfPointsSquared(polygons.first()));
    }

    QList<QPainterPath> subpaths;
    subpaths.reserve(polygons.size());
    for (const QPolygonF &polygon : polygons) {
        QPainterPath subpath;
        subpath.addPolygon(polygon);
        subpath.closeSubpath();
        subpaths.append(subpath);
    }

    double area = 0.0;
    for (int index = 0; index < polygons.size(); ++index) {
        const QPolygonF &polygon = polygons.at(index);
        if (polygon.size() < 3) {
            continue;
        }
        // Probe with a vertex, not an interior point. Rings produced by a boolean op never
        // cross, so a ring sits wholly inside or wholly outside every other ring and any one
        // of its vertices settles it. An interior point would not: the natural interior point
        // of an outer ring can land inside that ring's own hole, which would count the outer
        // ring as nested and drive the whole region negative.
        const QPointF probe = polygon.first();
        int depth = 0;
        for (int other = 0; other < subpaths.size(); ++other) {
            if (other != index && subpaths.at(other).contains(probe)) {
                ++depth;
            }
        }
        const double magnitude = qAbs(redbeamSignedPolygonAreaPdfPointsSquared(polygon));
        area += (depth % 2 == 0) ? magnitude : -magnitude;
    }
    return qMax(0.0, area);
}

static double redbeamPathPerimeterPdfPoints(const QPainterPath &path)
{
    double perimeter = 0.0;
    for (const QPolygonF &polygon : redbeamPathBoundaryPolygons(path)) {
        if (polygon.size() < 2) {
            continue;
        }
        for (int index = 1; index < polygon.size(); ++index) {
            perimeter += QLineF(polygon.at(index - 1), polygon.at(index)).length();
        }
        if (polygon.constFirst() != polygon.constLast()) {
            perimeter += QLineF(polygon.constLast(), polygon.constFirst()).length();
        }
    }
    return perimeter;
}

static double redbeamPolylineLengthPdfPoints(const QList<Okular::NormalizedPoint> &points, double pageWidth, double pageHeight)
{
    if (points.size() < 2) {
        return 0.0;
    }
    double length = 0.0;
    for (int index = 1; index < points.size(); ++index) {
        const QPointF a(points.at(index - 1).x * pageWidth, points.at(index - 1).y * pageHeight);
        const QPointF b(points.at(index).x * pageWidth, points.at(index).y * pageHeight);
        length += QLineF(a, b).length();
    }
    return length;
}

static QPointF redbeamPatternOriginPoint(const Okular::Annotation *annotation, double pageWidth, double pageHeight)
{
    const Okular::NormalizedRect rect = annotation ? annotation->boundingRectangle() : Okular::NormalizedRect();
    return QPointF((rect.left + rect.right) * 0.5 * pageWidth, (rect.top + rect.bottom) * 0.5 * pageHeight);
}

static QLineF redbeamPatternDirectionLine(const Okular::Annotation *annotation, double pageWidth, double pageHeight)
{
    const QList<Okular::NormalizedPoint> points = redbeamAnnotationPoints(annotation);
    if (points.size() >= 2) {
        return QLineF(QPointF(points.at(0).x * pageWidth, points.at(0).y * pageHeight), QPointF(points.at(1).x * pageWidth, points.at(1).y * pageHeight));
    }
    return {};
}

static QString redbeamTerminalUuid(const QString &uniqueName)
{
    const QRegularExpression uuidRe(QStringLiteral("([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
    const QRegularExpressionMatch match = uuidRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static QString redbeamAreaShapeKey(const Okular::Annotation *annotation)
{
    if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-"))) {
        return QString();
    }
    return redbeamTerminalUuid(annotation->uniqueName());
}

static QString redbeamDirectionShapeKey(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return QString();
    }
    const QRegularExpression shapeRe(QStringLiteral("^redbeam-pattern-direction-shape-([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})-scope-"));
    const QRegularExpressionMatch match = shapeRe.match(annotation->uniqueName());
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static bool redbeamDirectionIsExplicitPage(const Okular::Annotation *annotation)
{
    return annotation && annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction-page-scope-"));
}

static bool redbeamDirectionIsScopeDefault(const Okular::Annotation *annotation)
{
    return annotation && annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction-default-scope-"));
}

// Remediation plan WS2.2: scopes are project-owned, but the Scope Default
// Orientation historically lived only as an annotation inside one document, so
// a scope spanning several PDFs stayed blocked everywhere else (Round 3 defect
// #02). The direction vector is now also persisted on the scope itself
// (specifications key "scopeDefaultDirection"); these helpers let the layout
// engine and the preflight blocker fall back to it when no orientation
// annotation exists in the focused document.
static QLineF redbeamScopeDefaultDirectionFromSpecifications(const RedbeamScopeDefinition &scope)
{
    const QJsonObject vector = scope.parameters.value(QStringLiteral("scopeDefaultDirection")).toObject();
    if (vector.isEmpty()) {
        return QLineF();
    }
    return QLineF(vector.value(QStringLiteral("x1")).toDouble(),
                  vector.value(QStringLiteral("y1")).toDouble(),
                  vector.value(QStringLiteral("x2")).toDouble(),
                  vector.value(QStringLiteral("y2")).toDouble());
}

static QLineF redbeamDirectionLineForTargetPage(Okular::Document *document,
                                                const ScopedAnnotationRef &directionRef,
                                                double targetPageWidth,
                                                double targetPageHeight)
{
    if (!redbeamDirectionIsScopeDefault(directionRef.annotation)) {
        return redbeamPatternDirectionLine(directionRef.annotation, targetPageWidth, targetPageHeight);
    }
    const Okular::Page *sourcePage = document && directionRef.page >= 0 ? document->page(directionRef.page) : nullptr;
    if (!sourcePage) {
        return {};
    }
    const Redbeam::ScaleContext sourceContext = Redbeam::scaleContextForPage(document, directionRef.page);
    const double sourcePageWidth = sourceContext.isValid() ? sourceContext.pageWidthPdfPoints : sourcePage->width();
    const double sourcePageHeight = sourceContext.isValid() ? sourceContext.pageHeightPdfPoints : sourcePage->height();
    const QLineF sourceLine = redbeamPatternDirectionLine(directionRef.annotation, sourcePageWidth, sourcePageHeight);
    if (sourceLine.length() <= 0.0) {
        return {};
    }
    const QPointF direction = sourceLine.p2() - sourceLine.p1();
    return QLineF(QPointF(0.0, 0.0), direction);
}

static bool redbeamDirectionTargetsArea(const Okular::Annotation *directionAnnotation, const Okular::Annotation *areaAnnotation, const QPainterPath &areaPath, double pageWidth, double pageHeight)
{
    if (!directionAnnotation) {
        return false;
    }
    if (redbeamDirectionIsExplicitPage(directionAnnotation) || redbeamDirectionIsScopeDefault(directionAnnotation)) {
        return false;
    }
    const QString directionShapeKey = redbeamDirectionShapeKey(directionAnnotation);
    if (!directionShapeKey.isEmpty()) {
        return !redbeamAreaShapeKey(areaAnnotation).isEmpty() && redbeamAreaShapeKey(areaAnnotation) == directionShapeKey;
    }

    const QLineF line = redbeamPatternDirectionLine(directionAnnotation, pageWidth, pageHeight);
    if (line.length() <= 0.0) {
        return false;
    }
    return areaPath.contains(line.pointAt(0.5)) || areaPath.contains(line.p1()) || areaPath.contains(line.p2());
}

static QList<ScopedAnnotationRef> redbeamScopedAnnotations(Okular::Document *document, const QString &scopeId, const QString &prefix)
{
    QList<ScopedAnnotationRef> results;
    if (!document) {
        return results;
    }
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (annotationBelongsToScope(annotation, scopeId) && annotation->uniqueName().startsWith(prefix)) {
                results.append({static_cast<int>(pageIndex), annotation});
            }
        }
    }
    return results;
}

static QList<int> redbeamScopedAreaPages(Okular::Document *document, const QString &scopeId)
{
    QList<int> pages;
    QSet<int> seenPages;
    for (const ScopedAnnotationRef &ref : redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-area-"))) {
        if (ref.page < 0 || seenPages.contains(ref.page)) {
            continue;
        }
        seenPages.insert(ref.page);
        pages.append(ref.page);
    }
    std::sort(pages.begin(), pages.end());
    return pages;
}

static bool redbeamIsAreaAnnotation(const Okular::Annotation *annotation)
{
    return annotation && annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-"));
}

static bool redbeamIsPatternChildAnnotation(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin")) || uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"));
}

static QString redbeamScopeIdForAnnotation(const Okular::Annotation *annotation, const QList<RedbeamScopeDefinition> &scopes)
{
    for (const RedbeamScopeDefinition &scope : scopes) {
        if (annotationBelongsToScope(annotation, scope.id)) {
            return scope.id;
        }
    }
    return QString();
}

static ScopedAnnotationRef redbeamFindAnnotationByUniqueName(Okular::Document *document, const QString &uniqueName)
{
    if (!document || uniqueName.isEmpty()) {
        return {};
    }
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (annotation && annotation->uniqueName() == uniqueName) {
                return {static_cast<int>(pageIndex), annotation};
            }
        }
    }
    return {};
}

static QRectF redbeamPathBounds(const QPainterPath &path)
{
    QRectF bounds = path.boundingRect();
    if (bounds.isNull() || !bounds.isValid()) {
        bounds = QRectF();
    }
    return bounds;
}

static QColor redbeamScopePrimaryColor(const RedbeamScopeDefinition &scope)
{
    const QString colorValue = scope.parameters.value(QStringLiteral("scopeColor")).toString().trimmed();
    const QColor color(colorValue.isEmpty() ? QStringLiteral("#2d9cdb") : colorValue);
    return color.isValid() ? color : QColor(QStringLiteral("#2d9cdb"));
}

static qreal redbeamColorDistance(const QColor &a, const QColor &b)
{
    const qreal dr = a.redF() - b.redF();
    const qreal dg = a.greenF() - b.greenF();
    const qreal db = a.blueF() - b.blueF();
    return std::sqrt(dr * dr + dg * dg + db * db);
}

static QString redbeamCompactCounts(const QHash<QString, int> &counts)
{
    QStringList keys = counts.keys();
    std::sort(keys.begin(), keys.end());
    QStringList parts;
    for (const QString &key : std::as_const(keys)) {
        parts.append(QStringLiteral("%1:%2").arg(key.isEmpty() ? QStringLiteral("none") : key).arg(counts.value(key)));
    }
    return parts.isEmpty() ? QStringLiteral("none") : parts.join(QLatin1Char(','));
}

struct RedbeamScopeListSummary {
    int pageCount = 0;
    int annotationCount = 0;
    int areaCount = 0;
    int cutoutCount = 0;
    int markupCount = 0;
    int layoutCount = 0;
};

static RedbeamScopeListSummary redbeamScopeListSummaryForDocument(Okular::Document *document, const QString &scopeId)
{
    RedbeamScopeListSummary summary;
    if (!document || scopeId.isEmpty()) {
        return summary;
    }

    QSet<int> pages;
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!annotation || !annotationBelongsToScope(annotation, scopeId) || isRedbeamPreviewAnnotation(annotation)) {
                continue;
            }
            ++summary.annotationCount;
            pages.insert(static_cast<int>(pageIndex) + 1);
            const QString uniqueName = annotation->uniqueName();
            if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
                ++summary.areaCount;
            } else if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
                ++summary.cutoutCount;
            } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-"))) {
                ++summary.layoutCount;
            } else {
                ++summary.markupCount;
            }
        }
    }
    summary.pageCount = pages.size();
    return summary;
}

static QString redbeamScopeListSecondaryText(const RedbeamScopeDefinition &scope, const RedbeamScopeListSummary &summary)
{
    QStringList parts;
    parts.append(redbeamCanonicalProductType(scope.type));
    if (summary.pageCount > 0) {
        parts.append(i18np("%1 page", "%1 pages", summary.pageCount));
    }
    if (summary.annotationCount > 0) {
        parts.append(i18np("%1 item", "%1 items", summary.annotationCount));
    }
    return parts.join(QStringLiteral(" • "));
}

static QString redbeamScopeListTooltipText(const RedbeamScopeDefinition &scope, const RedbeamScopeListSummary &summary)
{
    QStringList lines;
    lines << i18n("%1 (%2)", scope.label, redbeamCanonicalProductType(scope.type));
    lines << i18n("Color: %1", redbeamScopePrimaryColor(scope).name(QColor::HexRgb).toUpper());
    if (summary.pageCount > 0 || summary.annotationCount > 0) {
        lines << i18n("Pages: %1 • Items: %2", summary.pageCount, summary.annotationCount);
        lines << i18n("Areas: %1 • Cutouts: %2 • Markups: %3 • Layout Items: %4", summary.areaCount, summary.cutoutCount, summary.markupCount, summary.layoutCount);
    } else {
        lines << i18n("No scope markups on the document yet.");
    }
    return lines.join(QLatin1Char('\n'));
}

static QColor redbeamDistinctScopeColor(const QList<RedbeamScopeDefinition> &scopes)
{
    const QList<QColor> palette = {
        QColor(QStringLiteral("#2D9CDB")), QColor(QStringLiteral("#E76F51")), QColor(QStringLiteral("#2A9D8F")), QColor(QStringLiteral("#A855F7")),
        QColor(QStringLiteral("#F4A261")), QColor(QStringLiteral("#E9C46A")), QColor(QStringLiteral("#EF476F")), QColor(QStringLiteral("#118AB2")),
        QColor(QStringLiteral("#06D6A0")), QColor(QStringLiteral("#8D99AE")), QColor(QStringLiteral("#F72585")), QColor(QStringLiteral("#4361EE"))};
    QList<QColor> used;
    for (const RedbeamScopeDefinition &scope : scopes) {
        used.append(redbeamScopePrimaryColor(scope));
    }
    if (used.isEmpty()) {
        return palette.constFirst();
    }

    QColor best = palette.constFirst();
    qreal bestDistance = -1.0;
    for (const QColor &candidate : palette) {
        qreal minDistance = std::numeric_limits<qreal>::max();
        for (const QColor &existing : used) {
            minDistance = qMin(minDistance, redbeamColorDistance(candidate, existing));
        }
        if (minDistance > bestDistance) {
            bestDistance = minDistance;
            best = candidate;
        }
    }
    return best;
}

static QColor redbeamShadeColor(const QColor &color, qreal factor)
{
    QColor result = color;
    if (factor >= 1.0) {
        return result.lighter(qRound(factor * 100.0));
    }
    return result.darker(qRound((1.0 / qMax<qreal>(0.05, factor)) * 100.0));
}

static double redbeamDot(const QPointF &a, const QPointF &b)
{
    return a.x() * b.x() + a.y() * b.y();
}

static double redbeamCross(const QPointF &a, const QPointF &b)
{
    return a.x() * b.y() - a.y() * b.x();
}

static QPointF redbeamPointOnLayoutLine(const QPointF &lineOrigin, const QPointF &direction, double along)
{
    return lineOrigin + direction * along;
}

static void redbeamAppendUniqueBreak(QVector<double> *breaks, double value, double minAlong, double maxAlong)
{
    if (!breaks || !std::isfinite(value) || value < minAlong - 0.05 || value > maxAlong + 0.05) {
        return;
    }
    breaks->append(qBound(minAlong, value, maxAlong));
}

static QList<QLineF> redbeamGenerateLayoutSegments(const QPainterPath &regionPath, const QPointF &origin, const QLineF &directionLine, double spacingPdfPoints)
{
    QList<QLineF> segments;
    if (regionPath.isEmpty() || spacingPdfPoints <= 0.0) {
        return segments;
    }

    QLineF axis = directionLine;
    if (axis.length() <= 0.0) {
        return segments;
    }
    axis.setLength(1.0);
    const QPointF direction = axis.p2() - axis.p1();
    const QPointF normal(-direction.y(), direction.x());
    const QRectF bounds = redbeamPathBounds(regionPath);
    if (!bounds.isValid() || bounds.isEmpty()) {
        return segments;
    }

    const QPointF corners[] = {bounds.topLeft(), bounds.topRight(), bounds.bottomLeft(), bounds.bottomRight()};
    double minOffset = std::numeric_limits<double>::max();
    double maxOffset = std::numeric_limits<double>::lowest();
    double minAlong = std::numeric_limits<double>::max();
    double maxAlong = std::numeric_limits<double>::lowest();
    for (const QPointF &corner : corners) {
        const QPointF relative = corner - origin;
        minOffset = qMin(minOffset, redbeamDot(relative, normal));
        maxOffset = qMax(maxOffset, redbeamDot(relative, normal));
        minAlong = qMin(minAlong, redbeamDot(relative, direction));
        maxAlong = qMax(maxAlong, redbeamDot(relative, direction));
    }

    const double margin = qMax(bounds.width(), bounds.height()) + spacingPdfPoints * 2.0;
    minAlong -= margin;
    maxAlong += margin;

    const QList<QPolygonF> boundaryPolygons = redbeamPathBoundaryPolygons(regionPath);
    const qint64 startIndex = static_cast<qint64>(std::floor(minOffset / spacingPdfPoints)) - 1;
    const qint64 endIndex = static_cast<qint64>(std::ceil(maxOffset / spacingPdfPoints)) + 1;
    constexpr double intersectionEpsilon = 1e-7;
    constexpr double breakMergeTolerance = 0.01;
    for (qint64 index = startIndex; index <= endIndex; ++index) {
        const double offset = static_cast<double>(index) * spacingPdfPoints;
        const QPointF lineOrigin = origin + normal * offset;
        QVector<double> breaks;
        breaks.reserve(32);
        breaks.append(minAlong);
        breaks.append(maxAlong);

        for (const QPolygonF &polygon : boundaryPolygons) {
            if (polygon.size() < 2) {
                continue;
            }
            for (int pointIndex = 0; pointIndex < polygon.size(); ++pointIndex) {
                const QPointF a = polygon.at(pointIndex);
                const QPointF b = polygon.at((pointIndex + 1) % polygon.size());
                const QPointF edge = b - a;
                if (QLineF(a, b).length() <= intersectionEpsilon) {
                    continue;
                }
                const QPointF relative = a - lineOrigin;
                const double denominator = redbeamCross(direction, edge);
                if (qAbs(denominator) <= intersectionEpsilon) {
                    if (qAbs(redbeamCross(relative, direction)) <= intersectionEpsilon) {
                        redbeamAppendUniqueBreak(&breaks, redbeamDot(a - lineOrigin, direction), minAlong, maxAlong);
                        redbeamAppendUniqueBreak(&breaks, redbeamDot(b - lineOrigin, direction), minAlong, maxAlong);
                    }
                    continue;
                }
                const double along = redbeamCross(relative, edge) / denominator;
                const double edgeFraction = redbeamCross(relative, direction) / denominator;
                if (edgeFraction >= -1e-6 && edgeFraction <= 1.0 + 1e-6) {
                    redbeamAppendUniqueBreak(&breaks, along, minAlong, maxAlong);
                }
            }
        }

        std::sort(breaks.begin(), breaks.end());
        QVector<double> uniqueBreaks;
        uniqueBreaks.reserve(breaks.size());
        for (double value : std::as_const(breaks)) {
            if (uniqueBreaks.isEmpty() || qAbs(value - uniqueBreaks.constLast()) > breakMergeTolerance) {
                uniqueBreaks.append(value);
            }
        }

        for (int breakIndex = 1; breakIndex < uniqueBreaks.size(); ++breakIndex) {
            const double startAlong = uniqueBreaks.at(breakIndex - 1);
            const double endAlong = uniqueBreaks.at(breakIndex);
            if (endAlong <= startAlong + 0.5) {
                continue;
            }
            const double midAlong = (startAlong + endAlong) * 0.5;
            if (!regionPath.contains(redbeamPointOnLayoutLine(lineOrigin, direction, midAlong))) {
                continue;
            }
            segments.append(QLineF(redbeamPointOnLayoutLine(lineOrigin, direction, startAlong), redbeamPointOnLayoutLine(lineOrigin, direction, endAlong)));
        }
    }

    return segments;
}

enum class RedbeamBafflePieceFamily { Full, Half, Quarter, Third };

struct RedbeamBafflePiece {
    QLineF insideSegment;
    QLineF fullSegment;
    RedbeamBafflePieceFamily family = RedbeamBafflePieceFamily::Full;
    double stockFraction = 1.0;
    bool startCap = false;
    bool endCap = false;
    QList<QPointF> jointPoints;
    QList<QPointF> connectorPoints;
};

static QList<double> redbeamAllowedPieceFractions(const QString &yieldGranularity)
{
    const QString normalized = yieldGranularity.trimmed().toLower();
    if (normalized == QStringLiteral("half")) {
        return {0.5, 1.0};
    }
    if (normalized == QStringLiteral("quarter")) {
        return {0.25, 0.5, 0.75, 1.0};
    }
    if (normalized == QStringLiteral("third")) {
        return {1.0 / 3.0, 2.0 / 3.0, 1.0};
    }
    return {1.0};
}

static int redbeamYieldGranularityIndex(const QString &yieldGranularity)
{
    const QString normalized = yieldGranularity.trimmed().toLower();
    if (normalized == QStringLiteral("half")) {
        return 1;
    }
    if (normalized == QStringLiteral("third")) {
        return 2;
    }
    if (normalized == QStringLiteral("quarter")) {
        return 3;
    }
    return 0;
}

static QString redbeamYieldGranularityForIndex(int index)
{
    switch (index) {
    case 1:
        return QStringLiteral("half");
    case 2:
        return QStringLiteral("third");
    case 3:
        return QStringLiteral("quarter");
    default:
        return QStringLiteral("full");
    }
}

static QString redbeamYieldGranularityLabelForIndex(int index)
{
    switch (index) {
    case 1:
        return i18n("1/2");
    case 2:
        return i18n("1/3");
    case 3:
        return i18n("1/4");
    default:
        return i18n("Full");
    }
}

static int redbeamPanelGranularityIndex(const QString &panelGranularity)
{
    const QString normalized = panelGranularity.trimmed().toLower();
    if (normalized == QStringLiteral("half") || normalized == QStringLiteral("halflength") || normalized == QStringLiteral("halfwidth")) {
        return 1;
    }
    return 0;
}

static QString redbeamPanelGranularityForIndex(int index)
{
    return index == 1 ? QStringLiteral("half") : QStringLiteral("full");
}

static QString redbeamPanelGranularityLabelForIndex(int index)
{
    return index == 1 ? i18n("Allow half panels") : i18n("Full panels only");
}

static double redbeamRoundStockFractionToAllowed(double fraction, const QList<double> &allowedFractions)
{
    if (fraction <= 0.0 || !std::isfinite(fraction)) {
        return 0.0;
    }
    for (double allowedFraction : allowedFractions) {
        if (allowedFraction + 0.0001 >= fraction) {
            return allowedFraction;
        }
    }
    return 1.0;
}

static RedbeamBafflePieceFamily redbeamPieceFamilyForFraction(double fraction)
{
    if (fraction >= 0.999) {
        return RedbeamBafflePieceFamily::Full;
    }
    if (qAbs(fraction - 0.5) < 0.08) {
        return RedbeamBafflePieceFamily::Half;
    }
    if (qAbs(fraction - (1.0 / 3.0)) < 0.08 || qAbs(fraction - (2.0 / 3.0)) < 0.08) {
        return RedbeamBafflePieceFamily::Third;
    }
    return RedbeamBafflePieceFamily::Quarter;
}

static QColor redbeamScopedPieceColor(const RedbeamScopeDefinition &scope, RedbeamBafflePieceFamily family)
{
    const QColor base = redbeamScopePrimaryColor(scope);
    switch (family) {
    case RedbeamBafflePieceFamily::Half:
        return redbeamShadeColor(base, 1.18);
    case RedbeamBafflePieceFamily::Third:
        return redbeamShadeColor(base, 0.88);
    case RedbeamBafflePieceFamily::Quarter:
        return redbeamShadeColor(base, 0.72);
    case RedbeamBafflePieceFamily::Full:
    default:
        return base;
    }
}

static QColor redbeamJoinerColor(const RedbeamScopeDefinition &scope)
{
    return redbeamShadeColor(redbeamScopePrimaryColor(scope), 0.68);
}

static QColor redbeamEndCapColor(const RedbeamScopeDefinition &scope)
{
    return redbeamShadeColor(redbeamScopePrimaryColor(scope), 1.28);
}

static QColor redbeamConnectorColor(const RedbeamScopeDefinition &scope)
{
    return redbeamShadeColor(redbeamScopePrimaryColor(scope), 0.88);
}

static QList<QPointF> redbeamConnectorPointsForSegment(const QLineF &segment, double maxConnectorSpacingPdfPoints)
{
    QList<QPointF> points;
    const double length = segment.length();
    if (length <= 0.0 || maxConnectorSpacingPdfPoints <= 0.0) {
        return points;
    }

    // Connectors/supports are interior support locations, not clipped area/cutout endpoints.
    // Endpoint-inclusive spacing creates visually misleading dotted diagonals anywhere a row
    // is clipped by a sloped/near-rectilinear polygon edge. Use evenly spaced interior
    // points instead; edge distance is half the support spacing for that run and the
    // maximum center-to-center spacing remains <= maxConnectorSpacingPdfPoints.
    const int connectorCount = qMax(1, int(std::ceil(length / maxConnectorSpacingPdfPoints)));
    for (int index = 0; index < connectorCount; ++index) {
        const double t = (double(index) + 0.5) / double(connectorCount);
        points.append(segment.pointAt(t));
    }
    return points;
}

static QList<RedbeamBafflePiece> redbeamBuildBafflePieces(const QList<QLineF> &segments,
                                                          double stockLengthPdfPoints,
                                                          const QString &yieldGranularity,
                                                          bool alignSeams,
                                                          const QPointF &origin,
                                                          double maxConnectorSpacingPdfPoints)
{
    QList<RedbeamBafflePiece> pieces;
    if (stockLengthPdfPoints <= 0.0) {
        return pieces;
    }

    constexpr double minUsefulPiecePdfPoints = 0.5;
    const QList<double> allowedFractions = redbeamAllowedPieceFractions(yieldGranularity);
    for (const QLineF &segment : segments) {
        const double segmentLength = segment.length();
        if (segmentLength <= minUsefulPiecePdfPoints) {
            continue;
        }

        QLineF axis = segment;
        axis.setLength(1.0);
        const QPointF direction = axis.p2() - axis.p1();
        const double startProjection = QPointF::dotProduct(segment.p1() - origin, direction);
        double firstAlignedLength = stockLengthPdfPoints;
        if (alignSeams) {
            double phase = std::fmod(startProjection, stockLengthPdfPoints);
            if (phase < 0.0) {
                phase += stockLengthPdfPoints;
            }
            if (phase > 0.01) {
                firstAlignedLength = stockLengthPdfPoints - phase;
            }
        }

        QPointF cursor = segment.p1();
        double remaining = segmentLength;
        bool firstPiece = true;
        while (remaining > minUsefulPiecePdfPoints) {
            double pieceLength = qMin(firstPiece ? firstAlignedLength : stockLengthPdfPoints, remaining);
            double chosenLength = firstPiece ? firstAlignedLength : stockLengthPdfPoints;
            if (pieceLength <= minUsefulPiecePdfPoints) {
                cursor = cursor + direction * pieceLength;
                remaining -= pieceLength;
                firstPiece = false;
                firstAlignedLength = stockLengthPdfPoints;
                continue;
            }
            if (pieceLength < chosenLength - 0.01) {
                const double neededFraction = pieceLength / stockLengthPdfPoints;
                chosenLength = stockLengthPdfPoints;
                for (double fraction : allowedFractions) {
                    if (fraction + 0.0001 >= neededFraction) {
                        chosenLength = stockLengthPdfPoints * fraction;
                        break;
                    }
                }
            }

            const double insideLength = qMin(pieceLength, remaining);
            const double rawPhysicalLength = qMax(chosenLength, pieceLength);
            const double stockFraction = redbeamRoundStockFractionToAllowed(rawPhysicalLength / stockLengthPdfPoints, allowedFractions);
            const double physicalLength = qMax(insideLength, stockFraction * stockLengthPdfPoints);
            const bool singlePieceRun = firstPiece && insideLength >= remaining - 0.01;
            const bool firstSeamAlignedPartial = alignSeams && firstPiece && firstAlignedLength < stockLengthPdfPoints - 0.01 && !singlePieceRun;
            const double overageLength = qMax(0.0, physicalLength - insideLength);
            const double leadingOverage = singlePieceRun ? overageLength * 0.5 : (firstSeamAlignedPartial ? overageLength : 0.0);
            const double trailingOverage = overageLength - leadingOverage;
            const QPointF insideEnd = cursor + direction * insideLength;
            const QPointF fullStart = cursor - direction * leadingOverage;
            const QPointF fullEnd = insideEnd + direction * trailingOverage;
            RedbeamBafflePiece piece;
            piece.insideSegment = QLineF(cursor, insideEnd);
            piece.fullSegment = QLineF(fullStart, fullEnd);
            piece.stockFraction = stockFraction;
            piece.family = redbeamPieceFamilyForFraction(piece.stockFraction);
            piece.startCap = qAbs(cursor.x() - segment.p1().x()) < 0.25 && qAbs(cursor.y() - segment.p1().y()) < 0.25;
            piece.endCap = qAbs(insideEnd.x() - segment.p2().x()) < 0.25 && qAbs(insideEnd.y() - segment.p2().y()) < 0.25;
            if (!piece.startCap) {
                piece.jointPoints.append(cursor);
            }
            piece.connectorPoints = redbeamConnectorPointsForSegment(piece.insideSegment, maxConnectorSpacingPdfPoints);
            pieces.append(piece);

            cursor = insideEnd;
            remaining -= piece.insideSegment.length();
            firstPiece = false;
            firstAlignedLength = stockLengthPdfPoints;
        }
    }
    return pieces;
}

struct RedbeamPanelCell {
    QPainterPath fullPath;
    QPainterPath clippedPath;
    QPainterPath stockPath;
    qint64 gridRow = 0;
    qint64 gridColumn = 0;
    double coverageFraction = 0.0;
    double stockFraction = 1.0;
    double requiredLengthFraction = 0.0;
    double requiredWidthFraction = 0.0;
    double halfLengthUncoveredFraction = 1.0;
    double halfWidthUncoveredFraction = 1.0;
    double halfLengthOverageFraction = 1.0;
    double halfWidthOverageFraction = 1.0;
    double halfLengthScore = std::numeric_limits<double>::max();
    double halfWidthScore = std::numeric_limits<double>::max();
    bool halfLengthFit = false;
    bool halfWidthFit = false;
    QString stockKind = QStringLiteral("full");
    QString selectionReason;
    QString halfLengthReason;
    QString halfWidthReason;
};

struct RedbeamComputedLayout {
    int page = -1;
    QString productType;
    double pageWidth = 0.0;
    double pageHeight = 0.0;
    double spacingFeet = 0.0;
    double stockLengthFeet = 0.0;
    double maxConnectorSpacingFeet = 0.0;
    double feetPerPdfPoint = 0.0;
    double netAreaPdfPointsSquared = 0.0;
    double perimeterPdfPoints = 0.0;
    double componentWidthPdfPoints = 0.0;
    double perimeterTrimLengthFeet = 0.0;
    double railLengthFeet = 0.0;
    double railSpacingFeet = 0.0;
    bool showOverflowPreview = false;
    bool dimPageContent = false;
    bool showJoiners = true;
    bool showEndCaps = true;
    bool showConnectors = true;
    QString panelGranularity = QStringLiteral("full");
    QPainterPath rawScopeAreaPath;
    // Union of the per-group install regions (areas minus cutouts). Unlike
    // rawScopeAreaPath it excludes cutout voids, so overflow that lands in a
    // cutout still counts as visible exterior overage.
    QPainterPath installRegionPath;
    QList<RedbeamPanelCell> panelCells;
    QList<RedbeamBafflePiece> pieces;
    QList<RedbeamBafflePiece> railPieces;
};

struct RedbeamScopeLayoutResult {
    QList<int> areaPages;
    QList<RedbeamComputedLayout> layouts;
    QHash<int, QString> pageBlockers;

    bool hasAreaPages() const
    {
        return !areaPages.isEmpty();
    }

    bool isComplete() const
    {
        return !areaPages.isEmpty() && layouts.size() == areaPages.size() && pageBlockers.isEmpty();
    }

    int readyPageCount() const
    {
        return layouts.size();
    }
};

static bool redbeamShouldShowOverflowSegment(const RedbeamComputedLayout &layout, const QLineF &segment)
{
    if (segment.length() <= 0.5) {
        return false;
    }
    // Suppress overage only when it falls back inside the installable region
    // (areas minus cutouts): tails into adjacent same-scope areas stay hidden,
    // but stock that runs over a cutout void is real exterior overage the
    // estimator needs to see.
    const QPainterPath &insidePath = layout.installRegionPath.isEmpty() ? layout.rawScopeAreaPath : layout.installRegionPath;
    if (!insidePath.isEmpty() && insidePath.contains(segment.pointAt(0.5))) {
        return false;
    }
    return true;
}

static QPainterPath redbeamPanelOverflowPath(const RedbeamComputedLayout &layout, const RedbeamPanelCell &cell)
{
    const QPainterPath consumedStockPath = cell.stockPath.isEmpty() ? cell.fullPath : cell.stockPath;
    if (consumedStockPath.isEmpty()) {
        return QPainterPath();
    }

    QPainterPath overflowPath = consumedStockPath;
    // Subtract the installable region (areas minus cutouts) rather than the
    // raw area union: a panel overhanging into a cutout void is overflow the
    // preview must show, not installed coverage.
    if (!layout.installRegionPath.isEmpty()) {
        overflowPath = overflowPath.subtracted(layout.installRegionPath);
    } else if (!layout.rawScopeAreaPath.isEmpty()) {
        overflowPath = overflowPath.subtracted(layout.rawScopeAreaPath);
    } else if (!cell.clippedPath.isEmpty()) {
        overflowPath = overflowPath.subtracted(cell.clippedPath);
    }
    return overflowPath.simplified();
}

static QString redbeamPanelStockLabel(const RedbeamPanelCell &cell)
{
    if (cell.stockKind == QStringLiteral("half-length") || cell.stockKind == QStringLiteral("half-width") || qAbs(cell.stockFraction - 0.5) < 0.035) {
        return i18n("Half Panel");
    }
    return cell.coverageFraction >= 0.985 ? i18n("Full Panel") : i18n("Cut/Full Panel");
}

static QString redbeamRoundedFingerprintNumber(double value)
{
    if (!std::isfinite(value)) {
        return QStringLiteral("inf");
    }
    return QString::number(qRound64(qBound(-1.0e12, value, 1.0e12) * 1000.0));
}

static QString redbeamRectFingerprintToken(const QRectF &rect)
{
    if (!rect.isValid() || rect.isNull()) {
        return QStringLiteral("empty");
    }
    return QStringLiteral("%1,%2,%3,%4")
        .arg(redbeamRoundedFingerprintNumber(rect.x()),
             redbeamRoundedFingerprintNumber(rect.y()),
             redbeamRoundedFingerprintNumber(rect.width()),
             redbeamRoundedFingerprintNumber(rect.height()));
}

static QString redbeamDiagnosticMetric(double value, int precision = 4)
{
    if (!std::isfinite(value) || qAbs(value) > 1.0e6) {
        return QStringLiteral("n/a");
    }
    return QString::number(value, 'f', precision);
}

static QString redbeamPanelLayoutFingerprint(const RedbeamComputedLayout &layout, const QString &scopeId)
{
    if (layout.productType != QStringLiteral("Panels")) {
        return QString();
    }

    QString source = QStringLiteral("panel-layout-v5|scope=%1|page=%2|pageSize=%3x%4|panel=%5x%6|scale=%7|granularity=%8|cells=%9")
                         .arg(scopeId,
                              QString::number(layout.page),
                              redbeamRoundedFingerprintNumber(layout.pageWidth),
                              redbeamRoundedFingerprintNumber(layout.pageHeight),
                              redbeamRoundedFingerprintNumber(layout.spacingFeet),
                              redbeamRoundedFingerprintNumber(layout.stockLengthFeet),
                              redbeamRoundedFingerprintNumber(layout.feetPerPdfPoint),
                              layout.panelGranularity,
                              QString::number(layout.panelCells.size()));
    int index = 0;
    for (const RedbeamPanelCell &cell : layout.panelCells) {
        const QPainterPath consumedStockPath = cell.stockPath.isEmpty() ? cell.fullPath : cell.stockPath;
        source += QStringLiteral("|cell%1:row=%2,column=%3,kind=%4,fraction=%5,coverage=%6,reqL=%7,reqW=%8,halfLengthFit=%9,halfWidthFit=%10,halfLengthUncovered=%11,halfWidthUncovered=%12,halfLengthOverage=%13,halfWidthOverage=%14,halfLengthScore=%15,halfWidthScore=%16,reason=%17,halfLengthReason=%18,halfWidthReason=%19,full=%20,stock=%21,clipped=%22,stockArea=%23")
                      .arg(QString::number(index++))
                      .arg(QString::number(cell.gridRow))
                      .arg(QString::number(cell.gridColumn))
                      .arg(cell.stockKind)
                      .arg(redbeamRoundedFingerprintNumber(cell.stockFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.coverageFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.requiredLengthFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.requiredWidthFraction))
                      .arg(cell.halfLengthFit ? QStringLiteral("true") : QStringLiteral("false"))
                      .arg(cell.halfWidthFit ? QStringLiteral("true") : QStringLiteral("false"))
                      .arg(redbeamRoundedFingerprintNumber(cell.halfLengthUncoveredFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.halfWidthUncoveredFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.halfLengthOverageFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.halfWidthOverageFraction))
                      .arg(redbeamRoundedFingerprintNumber(cell.halfLengthScore))
                      .arg(redbeamRoundedFingerprintNumber(cell.halfWidthScore))
                      .arg(cell.selectionReason)
                      .arg(cell.halfLengthReason)
                      .arg(cell.halfWidthReason)
                      .arg(redbeamRectFingerprintToken(redbeamPathBounds(cell.fullPath)))
                      .arg(redbeamRectFingerprintToken(redbeamPathBounds(consumedStockPath)))
                      .arg(redbeamRectFingerprintToken(redbeamPathBounds(cell.clippedPath)))
                      .arg(redbeamRoundedFingerprintNumber(redbeamPathAreaPdfPointsSquared(consumedStockPath)));
    }

    return QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

static QString redbeamPanelCellDiagnosticText(const RedbeamPanelCell &cell, const QString &panelFingerprint = QString(), int page = -1, int cellIndex = -1)
{
    QStringList fields;
    if (!panelFingerprint.isEmpty()) {
        fields << QStringLiteral("panelFingerprint=%1").arg(panelFingerprint);
    }
    if (page >= 0) {
        fields << QStringLiteral("page=%1").arg(page);
    }
    if (cellIndex >= 0) {
        fields << QStringLiteral("cell=%1").arg(cellIndex);
    }
    fields << QStringLiteral("gridRow=%1").arg(cell.gridRow);
    fields << QStringLiteral("gridColumn=%1").arg(cell.gridColumn);
    fields << QStringLiteral("stockKind=%1").arg(cell.stockKind);
    fields << QStringLiteral("stockFraction=%1").arg(redbeamDiagnosticMetric(cell.stockFraction, 2));
    fields << QStringLiteral("areaFraction=%1").arg(redbeamDiagnosticMetric(cell.coverageFraction, 3));
    fields << QStringLiteral("reqL=%1").arg(redbeamDiagnosticMetric(cell.requiredLengthFraction, 3));
    fields << QStringLiteral("reqW=%1").arg(redbeamDiagnosticMetric(cell.requiredWidthFraction, 3));
    fields << QStringLiteral("halfLengthFit=%1").arg(cell.halfLengthFit ? QStringLiteral("true") : QStringLiteral("false"));
    fields << QStringLiteral("halfWidthFit=%1").arg(cell.halfWidthFit ? QStringLiteral("true") : QStringLiteral("false"));
    fields << QStringLiteral("halfLengthUncovered=%1").arg(redbeamDiagnosticMetric(cell.halfLengthUncoveredFraction, 4));
    fields << QStringLiteral("halfWidthUncovered=%1").arg(redbeamDiagnosticMetric(cell.halfWidthUncoveredFraction, 4));
    fields << QStringLiteral("halfLengthOverage=%1").arg(redbeamDiagnosticMetric(cell.halfLengthOverageFraction, 4));
    fields << QStringLiteral("halfWidthOverage=%1").arg(redbeamDiagnosticMetric(cell.halfWidthOverageFraction, 4));
    fields << QStringLiteral("halfLengthScore=%1").arg(redbeamDiagnosticMetric(cell.halfLengthScore, 4));
    fields << QStringLiteral("halfWidthScore=%1").arg(redbeamDiagnosticMetric(cell.halfWidthScore, 4));
    fields << QStringLiteral("selectionReason=\"%1\"").arg(cell.selectionReason);
    fields << QStringLiteral("halfLengthReason=\"%1\"").arg(cell.halfLengthReason);
    fields << QStringLiteral("halfWidthReason=\"%1\"").arg(cell.halfWidthReason);
    return fields.join(QLatin1Char(' '));
}

struct RedbeamQuantitySummary {
    bool available = false;
    double fullLengthEquivalentRaw = 0.0;
    int fullLengthEquivalentBaffles = 0;
    int placedPieceCount = 0;
    int fullPieceCount = 0;
    int threeQuarterPieceCount = 0;
    int twoThirdPieceCount = 0;
    int halfPieceCount = 0;
    int thirdPieceCount = 0;
    int quarterPieceCount = 0;
    int connectorCount = 0;
    int uniqueConnectorCount = 0;
    int endCapCount = 0;
    int joinerCount = 0;
    double netLinearFeet = 0.0;
    double totalSquareFeet = 0.0;
    double perimeterLinearFeet = 0.0;
    int perimeterTrimPieces = 0;
    int panelCount = 0;
    int fullPanelCount = 0;
    int partialPanelCount = 0;
    int plankCount = 0;
    int suspensionRailCount = 0;
    double suspensionRailLinearFeet = 0.0;
};

static int redbeamRoundUpQuantity(double value)
{
    return qMax(0, int(std::ceil(value - 0.0001)));
}

static bool redbeamFractionApproximately(double fraction, double target)
{
    return qAbs(fraction - target) < 0.035;
}

static int redbeamOrderStockPieceCount(const QList<double> &stockFractions)
{
    // Production rule: fractional cuts may be produced from the same stock baffle.
    // This is NOT an installed-linear-length assumption; each fraction still remains a
    // separate placed segment in the field. Example: four 1/4 placed segments can be
    // cut from one produced stock baffle, but they do not become one installed run.
    int full = 0;
    int threeQuarter = 0;
    int twoThird = 0;
    int half = 0;
    int third = 0;
    int quarter = 0;
    double fallbackFle = 0.0;
    bool fallback = false;

    for (double fraction : stockFractions) {
        if (redbeamFractionApproximately(fraction, 1.0)) {
            ++full;
        } else if (redbeamFractionApproximately(fraction, 0.75)) {
            ++threeQuarter;
        } else if (redbeamFractionApproximately(fraction, 2.0 / 3.0)) {
            ++twoThird;
        } else if (redbeamFractionApproximately(fraction, 0.5)) {
            ++half;
        } else if (redbeamFractionApproximately(fraction, 1.0 / 3.0)) {
            ++third;
        } else if (redbeamFractionApproximately(fraction, 0.25)) {
            ++quarter;
        } else {
            fallback = true;
            fallbackFle += qMax(0.0, fraction);
        }
    }

    if (fallback) {
        const double total = fallbackFle + full + threeQuarter * 0.75 + twoThird * (2.0 / 3.0) + half * 0.5 + third * (1.0 / 3.0) + quarter * 0.25;
        return redbeamRoundUpQuantity(total);
    }

    int produced = full;
    if (twoThird > 0 || third > 0) {
        const int pairedThirds = qMin(twoThird, third);
        third -= pairedThirds;
        produced += twoThird;
        produced += redbeamRoundUpQuantity(third / 3.0);
    }

    if (threeQuarter > 0 || half > 0 || quarter > 0) {
        const int pairedQuarters = qMin(threeQuarter, quarter);
        quarter -= pairedQuarters;
        produced += threeQuarter;
        produced += half / 2;
        half %= 2;
        if (half > 0) {
            ++produced;
            quarter = qMax(0, quarter - 2);
        }
        produced += redbeamRoundUpQuantity(quarter / 4.0);
    }

    return produced;
}

static QString redbeamPieceFractionLabel(double fraction)
{
    if (redbeamFractionApproximately(fraction, 1.0)) {
        return QStringLiteral("Full");
    }
    if (redbeamFractionApproximately(fraction, 0.75)) {
        return QStringLiteral("3/4");
    }
    if (redbeamFractionApproximately(fraction, 2.0 / 3.0)) {
        return QStringLiteral("2/3");
    }
    if (redbeamFractionApproximately(fraction, 0.5)) {
        return QStringLiteral("Half");
    }
    if (redbeamFractionApproximately(fraction, 1.0 / 3.0)) {
        return QStringLiteral("1/3");
    }
    if (redbeamFractionApproximately(fraction, 0.25)) {
        return QStringLiteral("1/4");
    }
    return QString::number(fraction, 'f', 2);
}

static QString redbeamConnectorPointKey(const QPointF &point)
{
    return QStringLiteral("%1,%2").arg(qRound64(point.x() * 10.0)).arg(qRound64(point.y() * 10.0));
}

static RedbeamQuantitySummary redbeamQuantitySummaryForLayout(const RedbeamComputedLayout &layout)
{
    RedbeamQuantitySummary summary;
    summary.available = true;
    summary.totalSquareFeet = layout.netAreaPdfPointsSquared * layout.feetPerPdfPoint * layout.feetPerPdfPoint;
    summary.perimeterLinearFeet = layout.perimeterPdfPoints * layout.feetPerPdfPoint;
    if (layout.perimeterTrimLengthFeet > 0.0) {
        summary.perimeterTrimPieces = redbeamRoundUpQuantity(summary.perimeterLinearFeet / layout.perimeterTrimLengthFeet);
    }

    if (layout.productType == QStringLiteral("Panels")) {
        const double fullPanelAreaFeet = layout.spacingFeet * layout.stockLengthFeet;
        summary.fullLengthEquivalentRaw = fullPanelAreaFeet > 0.0 ? summary.totalSquareFeet / fullPanelAreaFeet : 0.0;
        QList<double> stockFractions;
        for (const RedbeamPanelCell &cell : layout.panelCells) {
            const double stockFraction = cell.stockFraction > 0.0 ? cell.stockFraction : 1.0;
            stockFractions.append(stockFraction);
            const bool halfPanel = cell.stockKind == QStringLiteral("half-length") || cell.stockKind == QStringLiteral("half-width") || redbeamFractionApproximately(stockFraction, 0.5);
            if (halfPanel) {
                ++summary.halfPieceCount;
                ++summary.partialPanelCount;
            } else {
                ++summary.fullPieceCount;
                if (cell.coverageFraction >= 0.985) {
                    ++summary.fullPanelCount;
                } else {
                    ++summary.partialPanelCount;
                }
            }
        }
        summary.panelCount = redbeamOrderStockPieceCount(stockFractions);
        return summary;
    }

    QSet<QString> uniqueConnectorPoints;
    QList<double> stockFractions;
    for (const RedbeamBafflePiece &piece : layout.pieces) {
        ++summary.placedPieceCount;
        summary.fullLengthEquivalentRaw += piece.stockFraction;
        stockFractions.append(piece.stockFraction);
        summary.netLinearFeet += piece.insideSegment.length() * layout.feetPerPdfPoint;
        if (redbeamFractionApproximately(piece.stockFraction, 1.0)) {
            ++summary.fullPieceCount;
        } else if (redbeamFractionApproximately(piece.stockFraction, 0.75)) {
            ++summary.threeQuarterPieceCount;
        } else if (redbeamFractionApproximately(piece.stockFraction, 2.0 / 3.0)) {
            ++summary.twoThirdPieceCount;
        } else if (redbeamFractionApproximately(piece.stockFraction, 0.5)) {
            ++summary.halfPieceCount;
        } else if (redbeamFractionApproximately(piece.stockFraction, 1.0 / 3.0)) {
            ++summary.thirdPieceCount;
        } else if (redbeamFractionApproximately(piece.stockFraction, 0.25)) {
            ++summary.quarterPieceCount;
        } else {
            ++summary.fullPieceCount;
        }
        summary.connectorCount += piece.connectorPoints.size();
        for (const QPointF &connectorPoint : piece.connectorPoints) {
            uniqueConnectorPoints.insert(redbeamConnectorPointKey(connectorPoint));
        }
        summary.joinerCount += piece.jointPoints.size();
        if (piece.startCap) {
            ++summary.endCapCount;
        }
        if (piece.endCap) {
            ++summary.endCapCount;
        }
    }
    summary.uniqueConnectorCount = uniqueConnectorPoints.size();
    const int primaryStockCount = redbeamOrderStockPieceCount(stockFractions);
    if (layout.productType == QStringLiteral("Planks")) {
        summary.plankCount = primaryStockCount;
    } else {
        summary.fullLengthEquivalentBaffles = primaryStockCount;
    }
    if (!layout.railPieces.isEmpty()) {
        summary.suspensionRailCount = redbeamRoundUpQuantity(layout.railPieces.size());
        for (const RedbeamBafflePiece &railPiece : layout.railPieces) {
            summary.suspensionRailLinearFeet += railPiece.fullSegment.length() * layout.feetPerPdfPoint;
        }
    } else if (layout.railSpacingFeet > 0.0 && layout.railLengthFeet > 0.0) {
        summary.suspensionRailLinearFeet = summary.totalSquareFeet / layout.railSpacingFeet;
        summary.suspensionRailCount = redbeamRoundUpQuantity(summary.suspensionRailLinearFeet / layout.railLengthFeet);
    }
    return summary;
}

static RedbeamQuantitySummary redbeamQuantitySummaryForLayouts(const QList<RedbeamComputedLayout> &layouts)
{
    RedbeamQuantitySummary summary;
    if (layouts.isEmpty()) {
        return summary;
    }

    summary.available = true;
    const QString productType = layouts.constFirst().productType;
    QList<double> stockFractions;
    QSet<QString> uniqueConnectorPoints;
    double panelFullAreaFeet = 0.0;
    double railLengthFeet = 0.0;
    double railSpacingFeet = 0.0;
    bool hasExplicitRailPieces = false;

    for (const RedbeamComputedLayout &layout : layouts) {
        summary.totalSquareFeet += layout.netAreaPdfPointsSquared * layout.feetPerPdfPoint * layout.feetPerPdfPoint;
        summary.perimeterLinearFeet += layout.perimeterPdfPoints * layout.feetPerPdfPoint;
        if (summary.perimeterTrimPieces <= 0 && layout.perimeterTrimLengthFeet > 0.0) {
            // Recomputed after totals are known; this only records that trim is configured.
            summary.perimeterTrimPieces = -1;
        }

        if (productType == QStringLiteral("Panels")) {
            const double layoutPanelFullAreaFeet = layout.spacingFeet * layout.stockLengthFeet;
            if (layoutPanelFullAreaFeet > 0.0) {
                panelFullAreaFeet = layoutPanelFullAreaFeet;
                summary.fullLengthEquivalentRaw += (layout.netAreaPdfPointsSquared * layout.feetPerPdfPoint * layout.feetPerPdfPoint) / layoutPanelFullAreaFeet;
            }
            for (const RedbeamPanelCell &cell : layout.panelCells) {
                const double stockFraction = cell.stockFraction > 0.0 ? cell.stockFraction : 1.0;
                stockFractions.append(stockFraction);
                const bool halfPanel = cell.stockKind == QStringLiteral("half-length") || cell.stockKind == QStringLiteral("half-width") || redbeamFractionApproximately(stockFraction, 0.5);
                if (halfPanel) {
                    ++summary.halfPieceCount;
                    ++summary.partialPanelCount;
                } else {
                    ++summary.fullPieceCount;
                    if (cell.coverageFraction >= 0.985) {
                        ++summary.fullPanelCount;
                    } else {
                        ++summary.partialPanelCount;
                    }
                }
            }
            continue;
        }

        for (const RedbeamBafflePiece &piece : layout.pieces) {
            ++summary.placedPieceCount;
            summary.fullLengthEquivalentRaw += piece.stockFraction;
            stockFractions.append(piece.stockFraction);
            summary.netLinearFeet += piece.insideSegment.length() * layout.feetPerPdfPoint;
            if (redbeamFractionApproximately(piece.stockFraction, 1.0)) {
                ++summary.fullPieceCount;
            } else if (redbeamFractionApproximately(piece.stockFraction, 0.75)) {
                ++summary.threeQuarterPieceCount;
            } else if (redbeamFractionApproximately(piece.stockFraction, 2.0 / 3.0)) {
                ++summary.twoThirdPieceCount;
            } else if (redbeamFractionApproximately(piece.stockFraction, 0.5)) {
                ++summary.halfPieceCount;
            } else if (redbeamFractionApproximately(piece.stockFraction, 1.0 / 3.0)) {
                ++summary.thirdPieceCount;
            } else if (redbeamFractionApproximately(piece.stockFraction, 0.25)) {
                ++summary.quarterPieceCount;
            } else {
                ++summary.fullPieceCount;
            }
            summary.connectorCount += piece.connectorPoints.size();
            for (const QPointF &connectorPoint : piece.connectorPoints) {
                uniqueConnectorPoints.insert(QStringLiteral("%1:%2").arg(layout.page).arg(redbeamConnectorPointKey(connectorPoint)));
            }
            summary.joinerCount += piece.jointPoints.size();
            if (piece.startCap) {
                ++summary.endCapCount;
            }
            if (piece.endCap) {
                ++summary.endCapCount;
            }
        }

        if (!layout.railPieces.isEmpty()) {
            hasExplicitRailPieces = true;
            for (const RedbeamBafflePiece &railPiece : layout.railPieces) {
                summary.suspensionRailLinearFeet += railPiece.fullSegment.length() * layout.feetPerPdfPoint;
                summary.suspensionRailCount += qMax(1, redbeamRoundUpQuantity(railPiece.stockFraction));
            }
        } else if (layout.railSpacingFeet > 0.0 && layout.railLengthFeet > 0.0) {
            railSpacingFeet = layout.railSpacingFeet;
            railLengthFeet = layout.railLengthFeet;
        }
    }

    if (summary.perimeterTrimPieces < 0) {
        double trimLengthFeet = 0.0;
        for (const RedbeamComputedLayout &layout : layouts) {
            if (layout.perimeterTrimLengthFeet > 0.0) {
                trimLengthFeet = layout.perimeterTrimLengthFeet;
                break;
            }
        }
        summary.perimeterTrimPieces = trimLengthFeet > 0.0 ? redbeamRoundUpQuantity(summary.perimeterLinearFeet / trimLengthFeet) : 0;
    }

    if (productType == QStringLiteral("Panels")) {
        if (summary.fullLengthEquivalentRaw <= 0.0 && panelFullAreaFeet > 0.0) {
            summary.fullLengthEquivalentRaw = summary.totalSquareFeet / panelFullAreaFeet;
        }
        summary.panelCount = redbeamOrderStockPieceCount(stockFractions);
        return summary;
    }

    summary.uniqueConnectorCount = uniqueConnectorPoints.size();
    const int primaryStockCount = redbeamOrderStockPieceCount(stockFractions);
    if (productType == QStringLiteral("Planks")) {
        summary.plankCount = primaryStockCount;
    } else {
        summary.fullLengthEquivalentBaffles = primaryStockCount;
    }
    if (!hasExplicitRailPieces && railSpacingFeet > 0.0 && railLengthFeet > 0.0) {
        summary.suspensionRailLinearFeet = summary.totalSquareFeet / railSpacingFeet;
        summary.suspensionRailCount = redbeamRoundUpQuantity(summary.suspensionRailLinearFeet / railLengthFeet);
    }
    return summary;
}

static QJsonObject redbeamPointSnapshot(const QPointF &point)
{
    return {{QStringLiteral("x"), point.x()}, {QStringLiteral("y"), point.y()}};
}

static QJsonObject redbeamLineSnapshot(const QLineF &line)
{
    return {{QStringLiteral("start"), redbeamPointSnapshot(line.p1())},
            {QStringLiteral("end"), redbeamPointSnapshot(line.p2())}};
}

static QJsonObject redbeamPathSnapshot(const QPainterPath &path)
{
    QJsonArray elements;
    for (int index = 0; index < path.elementCount(); ++index) {
        const QPainterPath::Element element = path.elementAt(index);
        elements.append(QJsonObject{{QStringLiteral("type"), static_cast<int>(element.type)},
                                    {QStringLiteral("x"), element.x},
                                    {QStringLiteral("y"), element.y}});
    }
    const QRectF bounds = path.boundingRect();
    return {{QStringLiteral("elements"), elements},
            {QStringLiteral("bounds"),
             QJsonObject{{QStringLiteral("x"), bounds.x()},
                         {QStringLiteral("y"), bounds.y()},
                         {QStringLiteral("width"), bounds.width()},
                         {QStringLiteral("height"), bounds.height()}}}};
}

static void redbeamAppendQuantity(QJsonArray &items, const QString &key, const QString &label, double quantity, const QString &unit)
{
    items.append(QJsonObject{{QStringLiteral("key"), key},
                             {QStringLiteral("label"), label},
                             {QStringLiteral("quantity"), quantity},
                             {QStringLiteral("unit"), unit}});
}

static QJsonObject redbeamCalculationCommandPayload(const RedbeamScopeDefinition &scope,
                                                    const RedbeamScopeLayoutResult &calculation,
                                                    const QString &documentPath,
                                                    const QStringList &warnings,
                                                    bool accepted)
{
    QJsonObject specifications = scope.parameters;
    specifications.insert(QStringLiteral("label"), scope.label);
    specifications.insert(QStringLiteral("scopeType"), scope.type);

    QJsonArray calibrationPages;
    QJsonArray sourcePages;
    QJsonArray geometryPages;
    QJsonArray layoutComponents;
    int componentCount = 0;
    for (const RedbeamComputedLayout &layout : calculation.layouts) {
        calibrationPages.append(QJsonObject{{QStringLiteral("pageNumber"), layout.page},
                                            {QStringLiteral("feetPerPdfPoint"), layout.feetPerPdfPoint}});
        sourcePages.append(layout.page);
        geometryPages.append(QJsonObject{{QStringLiteral("pageNumber"), layout.page},
                                         {QStringLiteral("scopeArea"), redbeamPathSnapshot(layout.rawScopeAreaPath)},
                                         {QStringLiteral("pageWidthPdfPoints"), layout.pageWidth},
                                         {QStringLiteral("pageHeightPdfPoints"), layout.pageHeight}});

        int ordinal = 0;
        for (const RedbeamPanelCell &cell : layout.panelCells) {
            layoutComponents.append(QJsonObject{{QStringLiteral("pageNumber"), layout.page},
                                                {QStringLiteral("ordinal"), ordinal++},
                                                {QStringLiteral("componentKind"), QStringLiteral("panel")},
                                                {QStringLiteral("geometry"), redbeamPathSnapshot(cell.clippedPath)},
                                                {QStringLiteral("stockKind"), cell.stockKind},
                                                {QStringLiteral("stockFraction"), cell.stockFraction},
                                                {QStringLiteral("coverageFraction"), cell.coverageFraction}});
            ++componentCount;
        }
        for (const RedbeamBafflePiece &piece : layout.pieces) {
            layoutComponents.append(QJsonObject{{QStringLiteral("pageNumber"), layout.page},
                                                {QStringLiteral("ordinal"), ordinal++},
                                                {QStringLiteral("componentKind"), QStringLiteral("primary")},
                                                {QStringLiteral("geometry"), redbeamLineSnapshot(piece.insideSegment)},
                                                {QStringLiteral("stockGeometry"), redbeamLineSnapshot(piece.fullSegment)},
                                                {QStringLiteral("stockFraction"), piece.stockFraction},
                                                {QStringLiteral("family"), static_cast<int>(piece.family)}});
            ++componentCount;
        }
        for (const RedbeamBafflePiece &rail : layout.railPieces) {
            layoutComponents.append(QJsonObject{{QStringLiteral("pageNumber"), layout.page},
                                                {QStringLiteral("ordinal"), ordinal++},
                                                {QStringLiteral("componentKind"), QStringLiteral("suspension_rail")},
                                                {QStringLiteral("geometry"), redbeamLineSnapshot(rail.insideSegment)},
                                                {QStringLiteral("stockGeometry"), redbeamLineSnapshot(rail.fullSegment)},
                                                {QStringLiteral("stockFraction"), rail.stockFraction}});
            ++componentCount;
        }
    }

    const RedbeamQuantitySummary summary = redbeamQuantitySummaryForLayouts(calculation.layouts);
    const QString productType = calculation.layouts.isEmpty() ? scope.type : calculation.layouts.constFirst().productType;
    QJsonArray quantities;
    redbeamAppendQuantity(quantities, QStringLiteral("net_area"), QStringLiteral("Net area"), summary.totalSquareFeet, QStringLiteral("sf"));
    if (summary.netLinearFeet > 0.0) {
        redbeamAppendQuantity(quantities, QStringLiteral("net_linear"), QStringLiteral("Net linear length"), summary.netLinearFeet, QStringLiteral("lf"));
    }
    if (productType == QStringLiteral("Panels")) {
        redbeamAppendQuantity(quantities, QStringLiteral("primary_stock"), QStringLiteral("Panels"), summary.panelCount, QStringLiteral("ea"));
    } else if (productType == QStringLiteral("Planks")) {
        redbeamAppendQuantity(quantities, QStringLiteral("primary_stock"), QStringLiteral("Planks"), summary.plankCount, QStringLiteral("ea"));
    } else {
        redbeamAppendQuantity(quantities, QStringLiteral("primary_stock"), QStringLiteral("Baffle stock"), summary.fullLengthEquivalentBaffles, QStringLiteral("ea"));
    }
    if (summary.perimeterTrimPieces > 0) {
        redbeamAppendQuantity(quantities, QStringLiteral("perimeter_trim"), QStringLiteral("Perimeter trim"), summary.perimeterTrimPieces, QStringLiteral("ea"));
    }
    if (summary.uniqueConnectorCount > 0) {
        redbeamAppendQuantity(quantities, QStringLiteral("connectors"), QStringLiteral("Connectors"), summary.uniqueConnectorCount, QStringLiteral("ea"));
    }
    if (summary.endCapCount > 0) {
        redbeamAppendQuantity(quantities, QStringLiteral("end_caps"), QStringLiteral("End caps"), summary.endCapCount, QStringLiteral("ea"));
    }
    if (summary.joinerCount > 0) {
        redbeamAppendQuantity(quantities, QStringLiteral("joiners"), QStringLiteral("Joiners"), summary.joinerCount, QStringLiteral("ea"));
    }
    if (summary.suspensionRailCount > 0) {
        redbeamAppendQuantity(quantities, QStringLiteral("suspension_rails"), QStringLiteral("Suspension rails"), summary.suspensionRailCount, QStringLiteral("ea"));
    }

    QJsonArray warningValues;
    for (const QString &warning : warnings) {
        warningValues.append(warning);
    }
    QJsonObject formulas{{QStringLiteral("area"), QStringLiteral("pdf_area * feet_per_pdf_point^2")},
                         {QStringLiteral("linear"), QStringLiteral("pdf_length * feet_per_pdf_point")},
                         {QStringLiteral("stock"), QStringLiteral("deterministic product-specific cut optimization")}};
    QJsonObject resultSummary{{QStringLiteral("productType"), productType},
                              {QStringLiteral("pageCount"), calculation.layouts.size()},
                              {QStringLiteral("componentCount"), componentCount},
                              {QStringLiteral("netSquareFeet"), summary.totalSquareFeet},
                              {QStringLiteral("netLinearFeet"), summary.netLinearFeet}};

    return {{QStringLiteral("scopeId"), scope.id},
            {QStringLiteral("engineVersion"), QStringLiteral("okular-redbeam-layout-1")},
            {QStringLiteral("accepted"), accepted},
            {QStringLiteral("specificationsSnapshot"), specifications},
            {QStringLiteral("calibrationSnapshot"), QJsonObject{{QStringLiteral("pages"), calibrationPages}}},
            {QStringLiteral("sourceSnapshot"), QJsonObject{{QStringLiteral("documentPath"), documentPath}, {QStringLiteral("pages"), sourcePages}}},
            {QStringLiteral("geometrySnapshot"), QJsonObject{{QStringLiteral("pages"), geometryPages}}},
            {QStringLiteral("warnings"), warningValues},
            {QStringLiteral("formulas"), formulas},
            {QStringLiteral("resultSummary"), resultSummary},
            {QStringLiteral("quantities"), quantities},
            {QStringLiteral("layoutComponents"), layoutComponents}};
}

static RedbeamCommandResult redbeamRecordCalculation(RedbeamScopeStore *store, QJsonObject payload)
{
    RedbeamProjectSession *session = store ? store->projectSession() : nullptr;
    if (!session) {
        RedbeamCommandResult skipped;
        skipped.ok = true;
        skipped.data.insert(QStringLiteral("skipped"), true);
        return skipped;
    }

    QString error;
    const QString documentId = session->documentIdForPath(store->documentPath(), &error);
    if (documentId.isEmpty()) {
        RedbeamCommandResult failed;
        failed.errorCode = QStringLiteral("RB_DOCUMENT_NOT_FOUND");
        failed.errorMessage = error;
        return failed;
    }

    QJsonObject sourceSnapshot = payload.value(QStringLiteral("sourceSnapshot")).toObject();
    sourceSnapshot.insert(QStringLiteral("documentId"), documentId);
    payload.insert(QStringLiteral("sourceSnapshot"), sourceSnapshot);

    QJsonArray enrichedComponents;
    for (const QJsonValue &value : payload.value(QStringLiteral("layoutComponents")).toArray()) {
        QJsonObject component = value.toObject();
        const int pageNumber = component.value(QStringLiteral("pageNumber")).toInt(-1);
        const QString pageId = session->pageId(documentId, pageNumber, &error);
        if (pageId.isEmpty()) {
            RedbeamCommandResult failed;
            failed.errorCode = QStringLiteral("RB_PAGE_NOT_FOUND");
            failed.errorMessage = error;
            return failed;
        }
        component.insert(QStringLiteral("documentId"), documentId);
        component.insert(QStringLiteral("pageId"), pageId);
        enrichedComponents.append(component);
    }
    payload.insert(QStringLiteral("layoutComponents"), enrichedComponents);

    RedbeamCommand command;
    command.type = RedbeamCommandType::RunScopeCalculation;
    command.payload = payload;
    command.origin = RedbeamCommandOrigin::Manual;
    command.actorId = QStringLiteral("viewer");
    RedbeamCommandResult result = session->commands()->execute(command);
    if (!result.ok || !payload.value(QStringLiteral("accepted")).toBool(false)) {
        return result;
    }

    const RedbeamCommandResult frozen = session->commands()->execute(
        {RedbeamCommandType::FreezeLayout,
         {{QStringLiteral("calculationId"), result.data.value(QStringLiteral("entityId")).toString()}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("viewer"),
         {}});
    return frozen.ok ? result : frozen;
}

static QString redbeamPanelQuantityDetail(const RedbeamQuantitySummary &summary)
{
    QStringList parts;
    if (summary.fullPanelCount > 0) {
        parts.append(i18np("%1 full", "%1 full", summary.fullPanelCount));
    }
    const int roundedFullCuts = qMax(0, summary.fullPieceCount - summary.fullPanelCount);
    if (roundedFullCuts > 0) {
        parts.append(i18np("%1 cut/full", "%1 cut/full", roundedFullCuts));
    }
    if (summary.halfPieceCount > 0) {
        parts.append(i18np("%1 half", "%1 half", summary.halfPieceCount));
    }
    if (parts.isEmpty() && summary.partialPanelCount > 0) {
        parts.append(i18np("%1 cut", "%1 cut", summary.partialPanelCount));
    }
    if (parts.isEmpty()) {
        parts.append(i18n("No panels"));
    }
    return parts.join(QStringLiteral(", "));
}

static QString redbeamBaffleQuantityDetail(const RedbeamQuantitySummary &summary)
{
    QStringList parts;
    if (summary.fullPieceCount > 0) {
        parts.append(i18np("%1 full", "%1 full", summary.fullPieceCount));
    }
    if (summary.threeQuarterPieceCount > 0) {
        parts.append(i18np("%1 3/4", "%1 3/4", summary.threeQuarterPieceCount));
    }
    if (summary.twoThirdPieceCount > 0) {
        parts.append(i18np("%1 2/3", "%1 2/3", summary.twoThirdPieceCount));
    }
    if (summary.halfPieceCount > 0) {
        parts.append(i18np("%1 half", "%1 half", summary.halfPieceCount));
    }
    if (summary.thirdPieceCount > 0) {
        parts.append(i18np("%1 1/3", "%1 1/3", summary.thirdPieceCount));
    }
    if (summary.quarterPieceCount > 0) {
        parts.append(i18np("%1 1/4", "%1 1/4", summary.quarterPieceCount));
    }
    if (parts.isEmpty()) {
        parts.append(i18n("No pieces"));
    }
    return parts.join(QStringLiteral(", "));
}

static QString redbeamQuantityBomText(const RedbeamQuantitySummary &summary)
{
    return i18n("Item\tQty\tNotes\n"
                "Produced Stock Pieces\t%1\tFractional cuts may share stock; placed separately. %2 (theoretical FLE %3)\n"
                "Placed Segments\t%4\tInstalled field positions; not a continuous cobbled length\n"
                "Connector Points\t%5\tUnique support/backing locations\n"
                "End Caps\t%6\tRounded to full integer quantity\n"
                "Joiners\t%7\tRounded to full integer quantity",
                summary.fullLengthEquivalentBaffles,
                redbeamBaffleQuantityDetail(summary),
                QString::number(summary.fullLengthEquivalentRaw, 'f', 2),
                summary.placedPieceCount,
                redbeamRoundUpQuantity(summary.uniqueConnectorCount),
                redbeamRoundUpQuantity(summary.endCapCount),
                redbeamRoundUpQuantity(summary.joinerCount));
}

static bool redbeamSelectAutomaticOrigin(const QPainterPath &regionPath,
                                        const QLineF &directionLine,
                                        double spacingPdfPoints,
                                        double stockLengthPdfPoints,
                                        const QString &yieldGranularity,
                                        bool alignSeams,
                                        double maxConnectorSpacingPdfPoints,
                                        QPointF *bestOrigin,
                                        QList<QLineF> *bestSegments,
                                        QList<RedbeamBafflePiece> *bestPieces)
{
    if (!bestOrigin || !bestSegments || !bestPieces) {
        return false;
    }

    const QRectF bounds = redbeamPathBounds(regionPath);
    if (!bounds.isValid() || bounds.isEmpty() || directionLine.length() <= 0.0 || spacingPdfPoints <= 0.0) {
        return false;
    }

    QLineF axis = directionLine;
    axis.setLength(1.0);
    const QPointF direction = axis.p2() - axis.p1();
    const QPointF normal(-direction.y(), direction.x());
    const QPointF baseOrigin = bounds.center();
    const int spacingSamples = 8;
    const int seamSamples = alignSeams && stockLengthPdfPoints > 0.0 ? 8 : 1;

    double bestCoverage = -1.0;
    int bestOrderPieces = std::numeric_limits<int>::max();
    double bestStock = std::numeric_limits<double>::max();
    bool found = false;
    const double coverageTolerance = qMax(0.5, spacingPdfPoints * 2.0);

    for (int spacingIndex = 0; spacingIndex < spacingSamples; ++spacingIndex) {
        const double normalPhase = (double(spacingIndex) / double(spacingSamples)) * spacingPdfPoints;
        for (int seamIndex = 0; seamIndex < seamSamples; ++seamIndex) {
            const double alongPhase = seamSamples == 1 ? 0.0 : (double(seamIndex) / double(seamSamples)) * stockLengthPdfPoints;
            const QPointF origin = baseOrigin + normal * normalPhase + direction * alongPhase;
            const QList<QLineF> segments = redbeamGenerateLayoutSegments(regionPath, origin, directionLine, spacingPdfPoints);
            const QList<RedbeamBafflePiece> pieces = redbeamBuildBafflePieces(segments, stockLengthPdfPoints, yieldGranularity, alignSeams, origin, maxConnectorSpacingPdfPoints);
            if (pieces.isEmpty()) {
                continue;
            }

            double coverage = 0.0;
            double stock = 0.0;
            for (const RedbeamBafflePiece &piece : pieces) {
                coverage += piece.insideSegment.length();
                stock += piece.stockFraction;
            }
            const int orderPieces = pieces.size();

            const bool materiallyBetterCoverage = coverage > bestCoverage + coverageTolerance;
            const bool commerciallySameCoverage = qAbs(coverage - bestCoverage) <= coverageTolerance;
            const bool fewerOrderPieces = orderPieces < bestOrderPieces;
            const bool sameOrderPieces = orderPieces == bestOrderPieces;
            const bool betterStockAtSamePieces = sameOrderPieces && stock < bestStock - 0.01;
            const bool samePiecesAndStock = sameOrderPieces && qAbs(stock - bestStock) <= 0.01;
            const bool betterCoverageAtSamePiecesAndStock = samePiecesAndStock && coverage > bestCoverage + 0.5;
            if (!found || materiallyBetterCoverage || (commerciallySameCoverage && (fewerOrderPieces || betterStockAtSamePieces || betterCoverageAtSamePiecesAndStock))) {
                found = true;
                bestCoverage = coverage;
                bestOrderPieces = orderPieces;
                bestStock = stock;
                *bestOrigin = origin;
                *bestSegments = segments;
                *bestPieces = pieces;
            }
        }
    }

    return found;
}

static QPainterPath redbeamPanelCellPath(const QPointF &origin,
                                          const QPointF &direction,
                                          const QPointF &normal,
                                          double startAlong,
                                          double endAlong,
                                          double startOffset,
                                          double endOffset)
{
    QPainterPath path;
    QPolygonF polygon;
    polygon << (origin + direction * startAlong + normal * startOffset) << (origin + direction * endAlong + normal * startOffset)
            << (origin + direction * endAlong + normal * endOffset) << (origin + direction * startAlong + normal * endOffset);
    path.addPolygon(polygon);
    path.closeSubpath();
    return path;
}

static QPointF redbeamAutomaticPanelGridOrigin(const QPainterPath &regionPath,
                                               const QLineF &directionLine,
                                               double panelWidthPdfPoints,
                                               double panelLengthPdfPoints)
{
    const QRectF bounds = redbeamPathBounds(regionPath);
    if (!bounds.isValid() || bounds.isEmpty() || directionLine.length() <= 0.0 || panelWidthPdfPoints <= 0.0 || panelLengthPdfPoints <= 0.0) {
        return directionLine.p1();
    }

    QLineF axis = directionLine;
    axis.setLength(1.0);
    const QPointF direction = axis.p2() - axis.p1();
    const QPointF normal(-direction.y(), direction.x());
    const QPointF seed = directionLine.p1();
    const QPointF corners[] = {bounds.topLeft(), bounds.topRight(), bounds.bottomLeft(), bounds.bottomRight()};

    double minAlong = std::numeric_limits<double>::max();
    double minOffset = std::numeric_limits<double>::max();
    for (const QPointF &corner : corners) {
        const QPointF relative = corner - seed;
        minAlong = qMin(minAlong, redbeamDot(relative, direction));
        minOffset = qMin(minOffset, redbeamDot(relative, normal));
    }

    return seed + direction * (std::floor(minAlong / panelLengthPdfPoints) * panelLengthPdfPoints)
        + normal * (std::floor(minOffset / panelWidthPdfPoints) * panelWidthPdfPoints);
}

struct RedbeamPanelStockSelection {
    QPainterPath path;
    double fraction = 1.0;
    double requiredLengthFraction = 0.0;
    double requiredWidthFraction = 0.0;
    double halfLengthUncoveredFraction = 1.0;
    double halfWidthUncoveredFraction = 1.0;
    double halfLengthOverageFraction = 1.0;
    double halfWidthOverageFraction = 1.0;
    double halfLengthScore = std::numeric_limits<double>::max();
    double halfWidthScore = std::numeric_limits<double>::max();
    bool halfLengthFit = false;
    bool halfWidthFit = false;
    QString kind = QStringLiteral("full");
    QString selectionReason;
    QString halfLengthReason;
    QString halfWidthReason;
};

struct RedbeamPanelLocalBounds {
    double minAlong = std::numeric_limits<double>::max();
    double maxAlong = std::numeric_limits<double>::lowest();
    double minOffset = std::numeric_limits<double>::max();
    double maxOffset = std::numeric_limits<double>::lowest();
    bool valid = false;
};

static RedbeamPanelLocalBounds redbeamPanelLocalBoundsForPath(const QPainterPath &path, const QPointF &origin, const QPointF &direction, const QPointF &normal)
{
    RedbeamPanelLocalBounds bounds;
    for (const QPolygonF &polygon : path.toFillPolygons()) {
        for (const QPointF &point : polygon) {
            const QPointF relative = point - origin;
            const double along = redbeamDot(relative, direction);
            const double offset = redbeamDot(relative, normal);
            bounds.minAlong = qMin(bounds.minAlong, along);
            bounds.maxAlong = qMax(bounds.maxAlong, along);
            bounds.minOffset = qMin(bounds.minOffset, offset);
            bounds.maxOffset = qMax(bounds.maxOffset, offset);
            bounds.valid = true;
        }
    }
    return bounds;
}

static double redbeamPanelClampedStockStart(double requiredMin, double requiredMax, double cellStart, double cellEnd, double stockSize)
{
    const double latestStartInsideCell = cellEnd - stockSize;
    if (stockSize <= 0.0 || latestStartInsideCell < cellStart) {
        return cellStart;
    }

    const double containingStartMin = requiredMax - stockSize;
    const double containingStartMax = requiredMin;
    const double allowedStartMin = qMax(cellStart, containingStartMin);
    const double allowedStartMax = qMin(latestStartInsideCell, containingStartMax);
    const double centeredStart = ((requiredMin + requiredMax) - stockSize) * 0.5;
    if (allowedStartMin <= allowedStartMax) {
        return qBound(allowedStartMin, centeredStart, allowedStartMax);
    }
    return qBound(cellStart, centeredStart, latestStartInsideCell);
}

static RedbeamPanelStockSelection redbeamPanelStockSelectionForCell(const QPainterPath &fullPath,
                                                                    const QPainterPath &clipped,
                                                                    const QPointF &origin,
                                                                    const QPointF &direction,
                                                                    const QPointF &normal,
                                                                    double startAlong,
                                                                    double endAlong,
                                                                    double startOffset,
                                                                    double endOffset,
                                                                    double clippedArea,
                                                                    double fullPanelArea,
                                                                    const QString &panelGranularity)
{
    RedbeamPanelStockSelection selection;
    selection.path = fullPath;
    selection.selectionReason = QStringLiteral("full-default");
    if (clippedArea <= 0.0 || fullPanelArea <= 0.0) {
        selection.selectionReason = QStringLiteral("full-invalid-area");
        selection.halfLengthReason = QStringLiteral("reject-invalid-area");
        selection.halfWidthReason = QStringLiteral("reject-invalid-area");
        return selection;
    }

    const double panelLength = endAlong - startAlong;
    const double panelWidth = endOffset - startOffset;
    if (panelLength <= 0.0 || panelWidth <= 0.0) {
        selection.selectionReason = QStringLiteral("full-invalid-panel-size");
        selection.halfLengthReason = QStringLiteral("reject-invalid-panel-size");
        selection.halfWidthReason = QStringLiteral("reject-invalid-panel-size");
        return selection;
    }

    const RedbeamPanelLocalBounds clippedBounds = redbeamPanelLocalBoundsForPath(clipped, origin, direction, normal);
    if (clippedBounds.valid) {
        selection.requiredLengthFraction = qBound(0.0, (clippedBounds.maxAlong - clippedBounds.minAlong) / panelLength, 2.0);
        selection.requiredWidthFraction = qBound(0.0, (clippedBounds.maxOffset - clippedBounds.minOffset) / panelWidth, 2.0);
    }

    const int mode = redbeamPanelGranularityIndex(panelGranularity);
    if (mode == 0) {
        selection.selectionReason = QStringLiteral("full-panel-granularity-full");
        selection.halfLengthReason = QStringLiteral("reject-panel-granularity-full");
        selection.halfWidthReason = QStringLiteral("reject-panel-granularity-full");
        return selection;
    }

    if (!clippedBounds.valid) {
        selection.selectionReason = QStringLiteral("full-invalid-bounds");
        selection.halfLengthReason = QStringLiteral("reject-invalid-bounds");
        selection.halfWidthReason = QStringLiteral("reject-invalid-bounds");
        return selection;
    }

    // Strict binary panel stock rule:
    //   FULL        = [0,L]     x [0,W]
    //   HALF_LENGTH = [s,s+L/2] x [0,W]
    //   HALF_WIDTH  = [0,L]     x [t,t+W/2]
    // The clipped installed geometry is HALF only when its local bounding span
    // mathematically fits one half-stock rectangle with microscopic PDF/floating
    // tolerance. Otherwise it is FULL.
    const double halfLength = panelLength * 0.5;
    const double halfWidth = panelWidth * 0.5;
    const double requiredAlongSpan = clippedBounds.maxAlong - clippedBounds.minAlong;
    const double requiredOffsetSpan = clippedBounds.maxOffset - clippedBounds.minOffset;
    const double eps = qMax(1.0e-6, qMin(panelLength, panelWidth) * 1.0e-6);
    const double epsLengthFraction = eps / panelLength;
    const double epsWidthFraction = eps / panelWidth;
    const bool halfLengthValid = requiredAlongSpan <= halfLength + eps && requiredOffsetSpan <= panelWidth + eps;
    const bool halfWidthValid = requiredAlongSpan <= panelLength + eps && requiredOffsetSpan <= halfWidth + eps;

    struct CandidateHalf {
        QPainterPath path;
        QString kind;
        QString reason = QStringLiteral("not-evaluated");
        double start = 0.0;
        double startFraction = 0.0;
        double stockAxisFraction = 0.0;
        double crossAxisFraction = 0.0;
        double halfAxisUtilization = 0.0;
        double overageArea = std::numeric_limits<double>::max();
        double uncoveredArea = std::numeric_limits<double>::max();
        double uncoveredFraction = 1.0;
        double overageFraction = 1.0;
        double score = std::numeric_limits<double>::max();
        bool fit = false;
    };

    const auto formatCandidateReason = [&](const CandidateHalf &candidate) {
        const bool halfLengthCandidate = candidate.kind == QStringLiteral("half-length");
        const double stockAxisLimit = halfLengthCandidate ? 0.5 + epsLengthFraction : 0.5 + epsWidthFraction;
        const double crossAxisLimit = 1.0 + (halfLengthCandidate ? epsWidthFraction : epsLengthFraction);
        const QString prefix = candidate.fit
            ? (halfLengthCandidate ? QStringLiteral("half-length-valid-span-fit") : QStringLiteral("half-width-valid-span-fit"))
            : (halfLengthCandidate ? QStringLiteral("half-length-invalid-span-fit") : QStringLiteral("half-width-invalid-span-fit"));
        return QStringLiteral("%1 reqL=%2 reqW=%3 stockAxis=%4 stockAxisLimit=%5 crossAxis=%6 crossAxisLimit=%7 eps=%8 start=%9 overage=%10 uncovered=%11")
            .arg(prefix)
            .arg(QString::number(selection.requiredLengthFraction, 'f', 6))
            .arg(QString::number(selection.requiredWidthFraction, 'f', 6))
            .arg(QString::number(candidate.stockAxisFraction, 'f', 6))
            .arg(QString::number(stockAxisLimit, 'f', 6))
            .arg(QString::number(candidate.crossAxisFraction, 'f', 6))
            .arg(QString::number(crossAxisLimit, 'f', 6))
            .arg(QString::number(eps, 'g', 12))
            .arg(QString::number(candidate.startFraction, 'f', 6))
            .arg(QString::number(candidate.overageFraction, 'f', 6))
            .arg(QString::number(candidate.uncoveredFraction, 'f', 6));
    };

    const auto buildCandidate = [&](const QString &kind, bool valid) {
        CandidateHalf candidate;
        candidate.kind = kind;
        candidate.fit = valid;
        if (kind == QStringLiteral("half-length")) {
            const double start = redbeamPanelClampedStockStart(clippedBounds.minAlong, clippedBounds.maxAlong, startAlong, endAlong, halfLength);
            candidate.start = start;
            candidate.startFraction = (start - startAlong) / panelLength;
            candidate.stockAxisFraction = selection.requiredLengthFraction;
            candidate.crossAxisFraction = selection.requiredWidthFraction;
            candidate.halfAxisUtilization = qBound(0.0, requiredAlongSpan / halfLength, 2.0);
            candidate.path = redbeamPanelCellPath(origin, direction, normal, start, start + halfLength, startOffset, endOffset);
        } else {
            const double start = redbeamPanelClampedStockStart(clippedBounds.minOffset, clippedBounds.maxOffset, startOffset, endOffset, halfWidth);
            candidate.start = start;
            candidate.startFraction = (start - startOffset) / panelWidth;
            candidate.stockAxisFraction = selection.requiredWidthFraction;
            candidate.crossAxisFraction = selection.requiredLengthFraction;
            candidate.halfAxisUtilization = qBound(0.0, requiredOffsetSpan / halfWidth, 2.0);
            candidate.path = redbeamPanelCellPath(origin, direction, normal, startAlong, endAlong, start, start + halfWidth);
        }
        candidate.overageArea = redbeamPathAreaPdfPointsSquared(candidate.path.subtracted(clipped));
        candidate.uncoveredArea = redbeamPathAreaPdfPointsSquared(clipped.subtracted(candidate.path));
        candidate.uncoveredFraction = candidate.uncoveredArea / fullPanelArea;
        candidate.overageFraction = candidate.overageArea / fullPanelArea;
        candidate.score = candidate.overageFraction * 10.0 + candidate.uncoveredFraction * 1000.0 - candidate.halfAxisUtilization;
        candidate.reason = formatCandidateReason(candidate);
        return candidate;
    };

    const CandidateHalf halfLengthCandidate = buildCandidate(QStringLiteral("half-length"), halfLengthValid);
    const CandidateHalf halfWidthCandidate = buildCandidate(QStringLiteral("half-width"), halfWidthValid);
    selection.halfLengthFit = halfLengthCandidate.fit;
    selection.halfWidthFit = halfWidthCandidate.fit;
    selection.halfLengthUncoveredFraction = halfLengthCandidate.uncoveredFraction;
    selection.halfWidthUncoveredFraction = halfWidthCandidate.uncoveredFraction;
    selection.halfLengthOverageFraction = halfLengthCandidate.overageFraction;
    selection.halfWidthOverageFraction = halfWidthCandidate.overageFraction;
    selection.halfLengthScore = halfLengthCandidate.score;
    selection.halfWidthScore = halfWidthCandidate.score;
    selection.halfLengthReason = halfLengthCandidate.reason;
    selection.halfWidthReason = halfWidthCandidate.reason;

    const CandidateHalf *bestHalf = nullptr;
    if (halfLengthCandidate.fit && halfWidthCandidate.fit) {
        const double overageTie = qMax(1.0e-9, fullPanelArea * 1.0e-9);
        if (halfLengthCandidate.overageArea < halfWidthCandidate.overageArea - overageTie) {
            bestHalf = &halfLengthCandidate;
            selection.selectionReason = QStringLiteral("half-length-lower-overage-strict-span-fit");
        } else if (halfWidthCandidate.overageArea < halfLengthCandidate.overageArea - overageTie) {
            bestHalf = &halfWidthCandidate;
            selection.selectionReason = QStringLiteral("half-width-lower-overage-strict-span-fit");
        } else if (halfLengthCandidate.halfAxisUtilization > halfWidthCandidate.halfAxisUtilization + eps) {
            bestHalf = &halfLengthCandidate;
            selection.selectionReason = QStringLiteral("half-length-higher-half-axis-utilization");
        } else if (halfWidthCandidate.halfAxisUtilization > halfLengthCandidate.halfAxisUtilization + eps) {
            bestHalf = &halfWidthCandidate;
            selection.selectionReason = QStringLiteral("half-width-higher-half-axis-utilization");
        } else {
            bestHalf = &halfLengthCandidate;
            selection.selectionReason = QStringLiteral("half-length-stable-strict-tie");
        }
    } else if (halfLengthCandidate.fit) {
        bestHalf = &halfLengthCandidate;
        selection.selectionReason = QStringLiteral("half-length-only-strict-span-fit");
    } else if (halfWidthCandidate.fit) {
        bestHalf = &halfWidthCandidate;
        selection.selectionReason = QStringLiteral("half-width-only-strict-span-fit");
    }

    if (bestHalf) {
        selection.path = bestHalf->path;
        selection.fraction = 0.5;
        selection.kind = bestHalf->kind;
        return selection;
    }

    selection.selectionReason = QStringLiteral("full-required-span-exceeds-half reqL=%1 reqW=%2 epsL=%3 epsW=%4")
                                    .arg(QString::number(selection.requiredLengthFraction, 'f', 6))
                                    .arg(QString::number(selection.requiredWidthFraction, 'f', 6))
                                    .arg(QString::number(epsLengthFraction, 'g', 12))
                                    .arg(QString::number(epsWidthFraction, 'g', 12));
    return selection;
}

static QList<RedbeamPanelCell> redbeamBuildPanelCells(const QPainterPath &regionPath, const QPointF &origin, const QLineF &directionLine, double panelWidthPdfPoints, double panelLengthPdfPoints, const QString &panelGranularity)
{
    QList<RedbeamPanelCell> cells;
    const QRectF bounds = redbeamPathBounds(regionPath);
    if (!bounds.isValid() || bounds.isEmpty() || directionLine.length() <= 0.0 || panelWidthPdfPoints <= 0.0 || panelLengthPdfPoints <= 0.0) {
        return cells;
    }

    QLineF axis = directionLine;
    axis.setLength(1.0);
    const QPointF direction = axis.p2() - axis.p1();
    const QPointF normal(-direction.y(), direction.x());
    const QPointF corners[] = {bounds.topLeft(), bounds.topRight(), bounds.bottomLeft(), bounds.bottomRight()};
    double minAlong = std::numeric_limits<double>::max();
    double maxAlong = std::numeric_limits<double>::lowest();
    double minOffset = std::numeric_limits<double>::max();
    double maxOffset = std::numeric_limits<double>::lowest();
    for (const QPointF &corner : corners) {
        const QPointF relative = corner - origin;
        minAlong = qMin(minAlong, redbeamDot(relative, direction));
        maxAlong = qMax(maxAlong, redbeamDot(relative, direction));
        minOffset = qMin(minOffset, redbeamDot(relative, normal));
        maxOffset = qMax(maxOffset, redbeamDot(relative, normal));
    }

    const qint64 columnStart = static_cast<qint64>(std::floor(minAlong / panelLengthPdfPoints)) - 1;
    const qint64 columnEnd = static_cast<qint64>(std::ceil(maxAlong / panelLengthPdfPoints)) + 1;
    const qint64 rowStart = static_cast<qint64>(std::floor(minOffset / panelWidthPdfPoints)) - 1;
    const qint64 rowEnd = static_cast<qint64>(std::ceil(maxOffset / panelWidthPdfPoints)) + 1;
    const double fullPanelArea = panelWidthPdfPoints * panelLengthPdfPoints;
    const double minUsefulArea = qMax(1.0, fullPanelArea * 0.0025);

    for (qint64 row = rowStart; row < rowEnd; ++row) {
        const double startOffset = static_cast<double>(row) * panelWidthPdfPoints;
        const double endOffset = static_cast<double>(row + 1) * panelWidthPdfPoints;
        for (qint64 column = columnStart; column < columnEnd; ++column) {
            const double startAlong = static_cast<double>(column) * panelLengthPdfPoints;
            const double endAlong = static_cast<double>(column + 1) * panelLengthPdfPoints;
            const QPainterPath cellBoundsPath = redbeamPanelCellPath(origin, direction, normal, startAlong, endAlong, startOffset, endOffset);
            if (!cellBoundsPath.intersects(regionPath) && !regionPath.contains(cellBoundsPath.boundingRect().center())) {
                continue;
            }
            const QPainterPath clipped = regionPath.intersected(cellBoundsPath);
            const double clippedArea = redbeamPathAreaPdfPointsSquared(clipped);
            if (clippedArea <= minUsefulArea) {
                continue;
            }
            const RedbeamPanelStockSelection stockSelection = redbeamPanelStockSelectionForCell(cellBoundsPath, clipped, origin, direction, normal, startAlong, endAlong, startOffset, endOffset, clippedArea, fullPanelArea, panelGranularity);
            RedbeamPanelCell cell;
            cell.fullPath = cellBoundsPath;
            cell.clippedPath = clipped;
            cell.stockPath = stockSelection.path;
            cell.gridRow = row;
            cell.gridColumn = column;
            cell.coverageFraction = qBound(0.0, clippedArea / fullPanelArea, 1.0);
            cell.stockFraction = stockSelection.fraction;
            cell.requiredLengthFraction = stockSelection.requiredLengthFraction;
            cell.requiredWidthFraction = stockSelection.requiredWidthFraction;
            cell.halfLengthUncoveredFraction = stockSelection.halfLengthUncoveredFraction;
            cell.halfWidthUncoveredFraction = stockSelection.halfWidthUncoveredFraction;
            cell.halfLengthOverageFraction = stockSelection.halfLengthOverageFraction;
            cell.halfWidthOverageFraction = stockSelection.halfWidthOverageFraction;
            cell.halfLengthScore = stockSelection.halfLengthScore;
            cell.halfWidthScore = stockSelection.halfWidthScore;
            cell.halfLengthFit = stockSelection.halfLengthFit;
            cell.halfWidthFit = stockSelection.halfWidthFit;
            cell.stockKind = stockSelection.kind;
            cell.selectionReason = stockSelection.selectionReason;
            cell.halfLengthReason = stockSelection.halfLengthReason;
            cell.halfWidthReason = stockSelection.halfWidthReason;
            cells.append(cell);
        }
    }

    return cells;
}

static QStringList redbeamMissingRequiredLayoutFields(const RedbeamScopeDefinition &scope);

static bool redbeamComputeLayoutForScope(Okular::Document *document, const QString &scopeId, const RedbeamScopeDefinition &scope, const QString &documentPath, RedbeamComputedLayout *layout, int requestedPage = -1)
{
    if (!document || !layout) {
        return false;
    }
    *layout = RedbeamComputedLayout();

    const QString productType = redbeamCanonicalProductType(scope.type);
    double spacingFeet = 0.0;
    double stockLengthFeet = 0.0;
    double maxConnectorSpacingFeet = 0.0;
    double componentWidthFeet = 0.0;
    double perimeterTrimLengthFeet = 0.0;
    double railLengthFeet = 0.0;
    double railSpacingFeet = 0.0;

    const auto optionalMeasure = [&scope](const QString &valueParameter, const QString &unitParameter, double *feet) {
        double value = 0.0;
        if (!redbeamParseScopeNumber(scope.parameters.value(valueParameter).toString(), &value) || value <= 0.0) {
            return false;
        }
        return redbeamScopeUnitToFeet(value, scope.parameters.value(unitParameter).toString(), feet) && (!feet || *feet > 0.0);
    };

    if (productType == QStringLiteral("Panels")) {
        double panelWidthFeet = 0.0;
        double panelLengthFeet = 0.0;
        if (!optionalMeasure(QStringLiteral("panelWidth"), QStringLiteral("panelWidthUnit"), &panelWidthFeet) || !optionalMeasure(QStringLiteral("panelLength"), QStringLiteral("panelLengthUnit"), &panelLengthFeet)) {
            return false;
        }
        spacingFeet = panelWidthFeet;
        stockLengthFeet = panelLengthFeet;
        maxConnectorSpacingFeet = panelLengthFeet;
        componentWidthFeet = panelWidthFeet;
        optionalMeasure(QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"), &perimeterTrimLengthFeet);
    } else if (productType == QStringLiteral("Planks")) {
        if (!optionalMeasure(QStringLiteral("plankWidth"), QStringLiteral("plankWidthUnit"), &componentWidthFeet) || !optionalMeasure(QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"), &stockLengthFeet)) {
            return false;
        }
        double explicitSpacingFeet = 0.0;
        if (optionalMeasure(QStringLiteral("spacing"), QStringLiteral("spacingUnit"), &explicitSpacingFeet)) {
            spacingFeet = explicitSpacingFeet;
        } else {
            double revealValue = 0.0;
            double revealFeet = 0.0;
            if (redbeamParseScopeNumber(scope.parameters.value(QStringLiteral("revealSpacing")).toString(), &revealValue) && revealValue > 0.0) {
                redbeamScopeUnitToFeet(revealValue, scope.parameters.value(QStringLiteral("revealSpacingUnit")).toString(), &revealFeet);
            }
            spacingFeet = componentWidthFeet + qMax(0.0, revealFeet);
        }
        maxConnectorSpacingFeet = stockLengthFeet;
        optionalMeasure(QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"), &perimeterTrimLengthFeet);
        optionalMeasure(QStringLiteral("railLength"), QStringLiteral("railLengthUnit"), &railLengthFeet);
        optionalMeasure(QStringLiteral("maxRailSpacing"), QStringLiteral("maxRailSpacingUnit"), &railSpacingFeet);
        if (railSpacingFeet <= 0.0) {
            optionalMeasure(QStringLiteral("minRailSpacing"), QStringLiteral("minRailSpacingUnit"), &railSpacingFeet);
        }
    } else {
        if (!redbeamMeasureParameterToFeet(scope, QStringLiteral("spacing"), QStringLiteral("spacingUnit"), &spacingFeet)
            || !redbeamMeasureParameterToFeet(scope, QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"), &stockLengthFeet)
            || !redbeamMeasureParameterToFeet(scope, QStringLiteral("maxConnectorSpacing"), QStringLiteral("maxConnectorSpacingUnit"), &maxConnectorSpacingFeet)) {
            return false;
        }
        double profileWidthInches = 0.0;
        if (redbeamParseScopeNumber(scope.parameters.value(QStringLiteral("profileWidthInches")).toString(), &profileWidthInches) && profileWidthInches > 0.0) {
            componentWidthFeet = profileWidthInches / 12.0;
        }
        if (productType == QStringLiteral("Baffle Cassette")) {
            optionalMeasure(QStringLiteral("cassetteWidth"), QStringLiteral("cassetteWidthUnit"), &perimeterTrimLengthFeet);
        }
    }

    if (spacingFeet <= 0.0 || stockLengthFeet <= 0.0) {
        return false;
    }
    if (maxConnectorSpacingFeet <= 0.0) {
        maxConnectorSpacingFeet = stockLengthFeet;
    }

    const QList<ScopedAnnotationRef> originRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-pattern-origin"));
    const QList<ScopedAnnotationRef> directionRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-pattern-direction"));
    const QList<ScopedAnnotationRef> areaRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-area-"));
    const QList<ScopedAnnotationRef> cutoutRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-cutout-"));
    if (directionRefs.isEmpty() || areaRefs.isEmpty()) {
        return false;
    }

    int targetPage = requestedPage >= 0 ? requestedPage : areaRefs.constFirst().page;
    const Okular::Page *page = document->page(targetPage);
    if (!page) {
        return false;
    }

    const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(document, targetPage);
    if (!scaleContext.isValid()) {
        return false;
    }
    const double feetPerPdfPoint = Redbeam::calibrationFeetPerPdfPoint(documentPath, targetPage, scaleContext);
    if (feetPerPdfPoint <= 0.0) {
        return false;
    }
    const double spacingPdfPoints = spacingFeet / feetPerPdfPoint;
    const double stockLengthPdfPoints = stockLengthFeet / feetPerPdfPoint;
    const double maxConnectorSpacingPdfPoints = maxConnectorSpacingFeet / feetPerPdfPoint;
    const double railSpacingPdfPoints = railSpacingFeet > 0.0 ? railSpacingFeet / feetPerPdfPoint : 0.0;
    const double railLengthPdfPoints = railLengthFeet > 0.0 ? railLengthFeet / feetPerPdfPoint : 0.0;

    const double pageWidth = scaleContext.pageWidthPdfPoints;
    const double pageHeight = scaleContext.pageHeightPdfPoints;
    redbeamScopeLog(QStringLiteral("compute-layout-scale scopeId=%1 page=%2 scale=%3 basis=%4 pagePdf=%5x%6 spacingPdf=%7 stockPdf=%8")
                        .arg(scopeId)
                        .arg(targetPage)
                        .arg(feetPerPdfPoint, 0, 'g', 16)
                        .arg(scaleContext.basis)
                        .arg(pageWidth, 0, 'g', 12)
                        .arg(pageHeight, 0, 'g', 12)
                        .arg(spacingPdfPoints, 0, 'g', 12)
                        .arg(stockLengthPdfPoints, 0, 'g', 12));
    const bool alignSeams = scope.parameters.value(QStringLiteral("alignSeams")).toString() == QStringLiteral("true");
    const QString yieldGranularity = scope.parameters.value(QStringLiteral("yieldGranularity")).toString();
    const QString panelGranularity = scope.parameters.value(QStringLiteral("panelGranularity")).toString(QStringLiteral("full"));

    QList<RedbeamPanelCell> panelCells;
    QList<QLineF> segments;
    QList<RedbeamBafflePiece> pieces;
    QList<RedbeamBafflePiece> railPieces;
    double netAreaPdfPointsSquared = 0.0;
    const auto directionInsideArea = [pageWidth, pageHeight](const ScopedAnnotationRef &directionRef, const Okular::Annotation *areaAnnotation, const QPainterPath &areaPath) {
        return redbeamDirectionTargetsArea(directionRef.annotation, areaAnnotation, areaPath, pageWidth, pageHeight);
    };
    const auto originInsideArea = [pageWidth, pageHeight](const ScopedAnnotationRef &originRef, const QPainterPath &areaPath) {
        return areaPath.contains(redbeamPatternOriginPoint(originRef.annotation, pageWidth, pageHeight));
    };

    const QList<ScopedAnnotationRef> pageAreaRefs = [&areaRefs, targetPage]() {
        QList<ScopedAnnotationRef> refs;
        for (const ScopedAnnotationRef &ref : areaRefs) {
            if (ref.page == targetPage) {
                refs.append(ref);
            }
        }
        return refs;
    }();

    QVector<QPair<const Okular::Annotation *, QPainterPath>> pageAreaPaths;
    QPainterPath rawScopeAreaPath;
    pageAreaPaths.reserve(pageAreaRefs.size());
    for (const ScopedAnnotationRef &areaRef : pageAreaRefs) {
        const QPainterPath areaPath = redbeamAnnotationPath(areaRef.annotation, pageWidth, pageHeight);
        pageAreaPaths.append(qMakePair(areaRef.annotation, areaPath));
        rawScopeAreaPath = rawScopeAreaPath.isEmpty() ? areaPath : rawScopeAreaPath.united(areaPath);
    }
    const auto directionInsideAnyPageArea = [&directionInsideArea, &pageAreaPaths](const ScopedAnnotationRef &directionRef) {
        for (const auto &areaPath : pageAreaPaths) {
            if (directionInsideArea(directionRef, areaPath.first, areaPath.second)) {
                return true;
            }
        }
        return false;
    };
    const ScopedAnnotationRef *scopeDefaultDirectionRef = nullptr;
    for (const ScopedAnnotationRef &ref : directionRefs) {
        if (redbeamDirectionIsScopeDefault(ref.annotation) && redbeamDirectionLineForTargetPage(document, ref, pageWidth, pageHeight).length() > 0.0) {
            scopeDefaultDirectionRef = &ref;
        }
    }
    QScopedPointer<Okular::LineAnnotation> syntheticScopeDefault;
    ScopedAnnotationRef syntheticScopeDefaultHolder;
    if (!scopeDefaultDirectionRef) {
        const QLineF specDirection = redbeamScopeDefaultDirectionFromSpecifications(scope);
        if (specDirection.length() > 0.0) {
            syntheticScopeDefault.reset(new Okular::LineAnnotation());
            syntheticScopeDefault->setUniqueName(QStringLiteral("redbeam-pattern-direction-default-scope-%1-specification").arg(scopeId));
            syntheticScopeDefault->setLinePoints({Okular::NormalizedPoint(specDirection.x1(), specDirection.y1()),
                                                  Okular::NormalizedPoint(specDirection.x2(), specDirection.y2())});
            syntheticScopeDefaultHolder.page = targetPage;
            syntheticScopeDefaultHolder.annotation = syntheticScopeDefault.data();
            scopeDefaultDirectionRef = &syntheticScopeDefaultHolder;
        }
    }
    const ScopedAnnotationRef *pageDefaultDirectionRef = nullptr;
    for (const ScopedAnnotationRef &ref : directionRefs) {
        if (ref.page != targetPage || redbeamDirectionIsScopeDefault(ref.annotation) || !redbeamDirectionShapeKey(ref.annotation).isEmpty()) {
            continue;
        }
        const QLineF line = redbeamPatternDirectionLine(ref.annotation, pageWidth, pageHeight);
        if (line.length() > 0.0 && !directionInsideAnyPageArea(ref)) {
            pageDefaultDirectionRef = &ref;
        }
    }

    const auto lineAngleModulo180 = [](const QLineF &line) {
        double degrees = qRadiansToDegrees(std::atan2(line.dy(), line.dx()));
        while (degrees < 0.0) {
            degrees += 180.0;
        }
        while (degrees >= 180.0) {
            degrees -= 180.0;
        }
        return degrees;
    };
    const auto directionZoneKeyForArea = [](const ScopedAnnotationRef *directionRef, const Okular::Annotation *areaAnnotation, bool usesPageDefault) {
        if (!directionRef || !directionRef->annotation) {
            return QString();
        }
        const QString directionName = directionRef->annotation->uniqueName();
        const QString shapeKey = redbeamDirectionShapeKey(directionRef->annotation);
        if (!shapeKey.isEmpty()) {
            return QStringLiteral("shape:%1:%2").arg(shapeKey, directionName);
        }
        const QString areaName = areaAnnotation ? areaAnnotation->uniqueName() : QStringLiteral("unknown-area");
        if (redbeamDirectionIsScopeDefault(directionRef->annotation)) {
            return QStringLiteral("scope:%1:area:%2").arg(directionName, areaName);
        }
        if (usesPageDefault || redbeamDirectionIsExplicitPage(directionRef->annotation)) {
            return QStringLiteral("page:%1:area:%2").arg(directionName, areaName);
        }
        return QStringLiteral("area:%1:%2").arg(areaName, directionName);
    };

    // Direction semantics:
    // - explicit shape directions apply only to their owning area shape;
    // - explicit page directions apply to all page areas unless a shape has its own direction;
    // - the scope default applies only when neither an area nor page direction exists;
    // - page- and scope-default areas remain separate zones even when they share an orientation;
    //   cross-area alignment must be an explicit future pattern-field choice.
    // - distinct shape/area direction annotations are separate zones even when their angles are close.
    // This keeps a shape-specific layout from continuing through an adjacent shape
    // whose effective direction line is different.
    struct AreaLayoutRecord {
        const ScopedAnnotationRef *directionRef = nullptr;
        QPainterPath areaPath;
        QString directionZoneKey;
        double directionAngle = 0.0;
    };
    QVector<AreaLayoutRecord> areaRecords;
    areaRecords.reserve(pageAreaRefs.size());

    const auto directionForArea = [&directionRefs, &directionInsideArea, pageDefaultDirectionRef, scopeDefaultDirectionRef, targetPage](const ScopedAnnotationRef &areaRef,
                                                                                                                                      const QPainterPath &areaPath) -> const ScopedAnnotationRef * {
        const ScopedAnnotationRef *legacyInsideDirection = nullptr;
        for (const ScopedAnnotationRef &ref : directionRefs) {
            if (ref.page != targetPage || !ref.annotation || redbeamDirectionIsScopeDefault(ref.annotation)) {
                continue;
            }
            if (!redbeamDirectionShapeKey(ref.annotation).isEmpty() && directionInsideArea(ref, areaRef.annotation, areaPath)) {
                return &ref;
            }
            if (redbeamDirectionShapeKey(ref.annotation).isEmpty() && !redbeamDirectionIsExplicitPage(ref.annotation) && directionInsideArea(ref, areaRef.annotation, areaPath)) {
                legacyInsideDirection = &ref;
            }
        }
        if (legacyInsideDirection) {
            return legacyInsideDirection;
        }
        return pageDefaultDirectionRef ? pageDefaultDirectionRef : scopeDefaultDirectionRef;
    };

    for (const ScopedAnnotationRef &areaRef : pageAreaRefs) {
        const QPainterPath areaPath = redbeamAnnotationPath(areaRef.annotation, pageWidth, pageHeight);
        const ScopedAnnotationRef *directionRef = directionForArea(areaRef, areaPath);
        if (!directionRef) {
            return false;
        }
        const QLineF directionLine = redbeamDirectionLineForTargetPage(document, *directionRef, pageWidth, pageHeight);
        if (directionLine.length() <= 0.0) {
            return false;
        }
        AreaLayoutRecord record;
        record.directionRef = directionRef;
        record.areaPath = areaPath;
        record.directionZoneKey = directionZoneKeyForArea(directionRef, areaRef.annotation, directionRef == pageDefaultDirectionRef);
        record.directionAngle = lineAngleModulo180(directionLine);
        areaRecords.append(record);
    }

    struct LayoutGroup {
        const ScopedAnnotationRef *directionRef = nullptr;
        QPainterPath rawAreaPath;
        QString directionZoneKey;
        double directionAngle = 0.0;
        int areaCount = 0;
    };
    QVector<LayoutGroup> layoutGroups;
    for (const AreaLayoutRecord &record : std::as_const(areaRecords)) {
        int groupIndex = -1;
        for (int i = 0; i < layoutGroups.size(); ++i) {
            if (layoutGroups[i].directionZoneKey == record.directionZoneKey) {
                groupIndex = i;
                break;
            }
        }
        if (groupIndex < 0) {
            LayoutGroup group;
            group.directionRef = record.directionRef;
            group.directionAngle = record.directionAngle;
            group.directionZoneKey = record.directionZoneKey;
            group.rawAreaPath = record.areaPath;
            group.areaCount = 1;
            layoutGroups.append(group);
        } else {
            layoutGroups[groupIndex].rawAreaPath = layoutGroups[groupIndex].rawAreaPath.united(record.areaPath);
            ++layoutGroups[groupIndex].areaCount;
        }
    }

    QStringList directionGroupDiagnostics;
    directionGroupDiagnostics.reserve(layoutGroups.size());
    for (const LayoutGroup &group : std::as_const(layoutGroups)) {
        directionGroupDiagnostics.append(QStringLiteral("%1(angle=%2,areas=%3)")
                                             .arg(group.directionZoneKey,
                                                  QString::number(group.directionAngle, 'f', 2),
                                                  QString::number(group.areaCount)));
    }
    redbeamScopeLog(QStringLiteral("compute-layout-direction-groups scopeId=%1 page=%2 areas=%3 groups=%4 keys=%5")
                        .arg(scopeId)
                        .arg(targetPage)
                        .arg(areaRecords.size())
                        .arg(layoutGroups.size())
                        .arg(directionGroupDiagnostics.join(QStringLiteral(" | "))));

    QPainterPath scopeInstallRegionPath;
    for (const LayoutGroup &group : std::as_const(layoutGroups)) {
        QPainterPath regionPath = group.rawAreaPath;
        for (const ScopedAnnotationRef &ref : cutoutRefs) {
            if (ref.page != targetPage) {
                continue;
            }
            const QPainterPath cutoutPath = redbeamAnnotationPath(ref.annotation, pageWidth, pageHeight);
            if (regionPath.intersects(cutoutPath) || cutoutPath.contains(regionPath.boundingRect().center())) {
                regionPath = regionPath.subtracted(cutoutPath);
            }
        }
        if (regionPath.isEmpty()) {
            continue;
        }
        scopeInstallRegionPath = scopeInstallRegionPath.isEmpty() ? regionPath : scopeInstallRegionPath.united(regionPath);

        const QLineF directionLine = redbeamDirectionLineForTargetPage(document, *group.directionRef, pageWidth, pageHeight);
        if (directionLine.length() <= 0.0) {
            continue;
        }

        netAreaPdfPointsSquared += redbeamPathAreaPdfPointsSquared(regionPath);
        layout->perimeterPdfPoints += redbeamPathPerimeterPdfPoints(regionPath);

        const ScopedAnnotationRef *originRef = nullptr;
        for (const ScopedAnnotationRef &ref : originRefs) {
            if (ref.page == targetPage && originInsideArea(ref, regionPath)) {
                originRef = &ref;
                break;
            }
        }

        QPointF origin;
        QList<QLineF> areaSegments;
        QList<RedbeamBafflePiece> areaPieces;
        if (productType == QStringLiteral("Panels")) {
            origin = originRef ? redbeamPatternOriginPoint(originRef->annotation, pageWidth, pageHeight)
                               : redbeamAutomaticPanelGridOrigin(regionPath, directionLine, spacingPdfPoints, stockLengthPdfPoints);
            panelCells.append(redbeamBuildPanelCells(regionPath, origin, directionLine, spacingPdfPoints, stockLengthPdfPoints, panelGranularity));
        } else if (originRef) {
            origin = redbeamPatternOriginPoint(originRef->annotation, pageWidth, pageHeight);
            areaSegments = redbeamGenerateLayoutSegments(regionPath, origin, directionLine, spacingPdfPoints);
            areaPieces = redbeamBuildBafflePieces(areaSegments,
                                                  stockLengthPdfPoints,
                                                  yieldGranularity,
                                                  alignSeams,
                                                  origin,
                                                  maxConnectorSpacingPdfPoints);
        } else {
            if (!redbeamSelectAutomaticOrigin(regionPath,
                                              directionLine,
                                              spacingPdfPoints,
                                              stockLengthPdfPoints,
                                              yieldGranularity,
                                              alignSeams,
                                              maxConnectorSpacingPdfPoints,
                                              &origin,
                                              &areaSegments,
                                              &areaPieces)) {
                continue;
            }
        }

        if (productType == QStringLiteral("Planks") && railSpacingPdfPoints > 0.0 && railLengthPdfPoints > 0.0) {
            QLineF railDirectionLine = directionLine;
            railDirectionLine.setLength(1.0);
            const QPointF direction = railDirectionLine.p2() - railDirectionLine.p1();
            const QPointF normal(-direction.y(), direction.x());
            railDirectionLine = QLineF(origin, origin + normal);
            const QList<QLineF> areaRailSegments = redbeamGenerateLayoutSegments(regionPath, origin, railDirectionLine, railSpacingPdfPoints);
            railPieces.append(redbeamBuildBafflePieces(areaRailSegments, railLengthPdfPoints, QStringLiteral("full"), false, origin, 0.0));
        }

        if (productType != QStringLiteral("Panels")) {
            segments.append(areaSegments);
            pieces.append(areaPieces);
        }
    }

    layout->page = targetPage;
    layout->productType = productType;
    layout->pageWidth = pageWidth;
    layout->pageHeight = pageHeight;
    layout->spacingFeet = spacingFeet;
    layout->stockLengthFeet = stockLengthFeet;
    layout->maxConnectorSpacingFeet = maxConnectorSpacingFeet;
    layout->feetPerPdfPoint = feetPerPdfPoint;
    layout->netAreaPdfPointsSquared = netAreaPdfPointsSquared;
    layout->componentWidthPdfPoints = componentWidthFeet > 0.0 ? componentWidthFeet / feetPerPdfPoint : 0.0;
    layout->perimeterTrimLengthFeet = perimeterTrimLengthFeet;
    layout->railLengthFeet = railLengthFeet;
    layout->railSpacingFeet = railSpacingFeet;
    layout->showOverflowPreview = scope.parameters.value(QStringLiteral("showOverflowPreview")).toString() != QStringLiteral("false");
    layout->dimPageContent = RedbeamSettingsService::instance()->value(QStringLiteral("appearance.dimPageContent")).toBool();
    // The stored parameters decide; per-type behavior lives in the creation
    // defaults. Hard product gates here made the end-cap/joiner toggles
    // unreachable no-ops for Panels and Planks.
    layout->showJoiners = scope.parameters.value(QStringLiteral("showJoiners")).toString() != QStringLiteral("false");
    layout->showEndCaps = scope.parameters.value(QStringLiteral("showEndCaps")).toString() != QStringLiteral("false");
    layout->showConnectors = scope.parameters.value(QStringLiteral("showConnectors")).toString() != QStringLiteral("false");
    layout->panelGranularity = redbeamPanelGranularityForIndex(redbeamPanelGranularityIndex(panelGranularity));
    layout->rawScopeAreaPath = rawScopeAreaPath;
    layout->installRegionPath = scopeInstallRegionPath;
    layout->panelCells = panelCells;
    layout->pieces = pieces;
    layout->railPieces = railPieces;
    return productType == QStringLiteral("Panels") ? !layout->panelCells.isEmpty() : !layout->pieces.isEmpty();
}

static QString redbeamPageDisplayLabel(Okular::Document *document, int pageIndex)
{
    const Okular::Page *page = document ? document->page(pageIndex) : nullptr;
    QString label = page ? page->label() : QString();
    // Some PDF producers pad page labels with NUL/control characters, which
    // would otherwise leak into every UI string this label is embedded in.
    label.removeIf([](QChar character) { return character.category() == QChar::Other_Control; });
    label = label.trimmed();
    return label.isEmpty() ? QString::number(pageIndex + 1) : label;
}

static QString redbeamLayoutPreflightBlockerForPage(Okular::Document *document, const QString &scopeId, const RedbeamScopeDefinition &scope, const QString &documentPath, int pageIndex)
{
    const QStringList missingFields = redbeamMissingRequiredLayoutFields(scope);
    if (!missingFields.isEmpty()) {
        return i18n("enter valid %1", missingFields.join(i18nc("list separator", ", ")));
    }

    const Okular::Page *page = document ? document->page(pageIndex) : nullptr;
    if (!page) {
        return i18n("page could not be found; reopen the PDF");
    }

    const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(document, pageIndex);
    if (!scaleContext.isValid()) {
        return i18n("page geometry is invalid; reopen the PDF");
    }
    if (redbeamCalibrationFeetPerPdfPoint(document, documentPath, pageIndex) <= 0.0) {
        return i18n("set scale/calibration");
    }

    QList<ScopedAnnotationRef> pageAreaRefs;
    for (const ScopedAnnotationRef &areaRef : redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-area-"))) {
        if (areaRef.page == pageIndex && areaRef.annotation) {
            pageAreaRefs.append(areaRef);
        }
    }
    if (pageAreaRefs.isEmpty()) {
        return i18n("draw an Area");
    }

    const QList<ScopedAnnotationRef> allDirectionRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-pattern-direction"));
    QList<ScopedAnnotationRef> pageDirectionRefs;
    int scopeDefaultDirectionCount = 0;
    for (const ScopedAnnotationRef &directionRef : allDirectionRefs) {
        if (redbeamDirectionIsScopeDefault(directionRef.annotation)) {
            if (redbeamDirectionLineForTargetPage(document, directionRef, scaleContext.pageWidthPdfPoints, scaleContext.pageHeightPdfPoints).length() > 0.0) {
                ++scopeDefaultDirectionCount;
            }
        } else if (directionRef.page == pageIndex && directionRef.annotation) {
            pageDirectionRefs.append(directionRef);
        }
    }
    if (scopeDefaultDirectionCount > 1) {
        return i18n("multiple Scope Default Orientations are present; keep one Scope Default Orientation");
    }
    if (scopeDefaultDirectionCount <= 0 && redbeamScopeDefaultDirectionFromSpecifications(scope).length() > 0.0) {
        scopeDefaultDirectionCount = 1;
    }
    if (pageDirectionRefs.isEmpty() && scopeDefaultDirectionCount <= 0) {
        return i18n("add an Area, Page, or Scope Default Orientation");
    }

    const double pageWidth = scaleContext.pageWidthPdfPoints;
    const double pageHeight = scaleContext.pageHeightPdfPoints;
    QVector<QPair<const Okular::Annotation *, QPainterPath>> pageAreaPaths;
    pageAreaPaths.reserve(pageAreaRefs.size());
    for (const ScopedAnnotationRef &areaRef : std::as_const(pageAreaRefs)) {
        pageAreaPaths.append(qMakePair(areaRef.annotation, redbeamAnnotationPath(areaRef.annotation, pageWidth, pageHeight)));
    }

    const auto directionTargetsArea = [pageWidth, pageHeight](const ScopedAnnotationRef &directionRef, const Okular::Annotation *areaAnnotation, const QPainterPath &areaPath) {
        const QLineF line = redbeamPatternDirectionLine(directionRef.annotation, pageWidth, pageHeight);
        return line.length() > 0.0 && redbeamDirectionTargetsArea(directionRef.annotation, areaAnnotation, areaPath, pageWidth, pageHeight);
    };
    const auto directionTargetsAnyArea = [&directionTargetsArea, &pageAreaPaths](const ScopedAnnotationRef &directionRef) {
        for (const auto &areaPath : pageAreaPaths) {
            if (directionTargetsArea(directionRef, areaPath.first, areaPath.second)) {
                return true;
            }
        }
        return false;
    };

    int pageDefaultDirectionCount = 0;
    for (const ScopedAnnotationRef &directionRef : std::as_const(pageDirectionRefs)) {
        if (!redbeamDirectionShapeKey(directionRef.annotation).isEmpty()) {
            continue;
        }
        const QLineF line = redbeamPatternDirectionLine(directionRef.annotation, pageWidth, pageHeight);
        if (line.length() > 0.0 && !directionTargetsAnyArea(directionRef)) {
            ++pageDefaultDirectionCount;
        }
    }
    if (pageDefaultDirectionCount > 1) {
        return i18n("multiple Page Orientations are present; keep one Page Orientation and use Area overrides where needed");
    }

    for (const auto &areaPath : std::as_const(pageAreaPaths)) {
        int areaDirectionCount = 0;
        for (const ScopedAnnotationRef &directionRef : std::as_const(pageDirectionRefs)) {
            if (directionTargetsArea(directionRef, areaPath.first, areaPath.second)) {
                ++areaDirectionCount;
            }
        }
        if (areaDirectionCount > 1) {
            return i18n("multiple Area Orientations target the same Area; keep one Area Orientation");
        }
        if (areaDirectionCount <= 0 && pageDefaultDirectionCount <= 0 && scopeDefaultDirectionCount <= 0) {
            return i18n("add an Orientation for every Area, add one Page Orientation, or add a Scope Default Orientation");
        }
    }

    return QString();
}

static RedbeamScopeLayoutResult redbeamComputeLayoutsForScope(Okular::Document *document, const QString &scopeId, const RedbeamScopeDefinition &scope, const QString &documentPath)
{
    RedbeamScopeLayoutResult result;
    if (redbeamIsCustomAssemblyScope(scope.type)) {
        // Custom assemblies never machine-calculate. Returning no area pages
        // keeps them out of layout painting and completeness gates instead of
        // silently running the Baffle calculator on them.
        return result;
    }
    result.areaPages = redbeamScopedAreaPages(document, scopeId);
    result.layouts.reserve(result.areaPages.size());
    for (int pageIndex : std::as_const(result.areaPages)) {
        const QString preflightBlocker = redbeamLayoutPreflightBlockerForPage(document, scopeId, scope, documentPath, pageIndex);
        if (!preflightBlocker.isEmpty()) {
            result.pageBlockers.insert(pageIndex, preflightBlocker);
            redbeamScopeLog(QStringLiteral("compute-layout-page-blocked scopeId=%1 page=%2 reason=%3").arg(scopeId).arg(pageIndex).arg(preflightBlocker));
            continue;
        }

        RedbeamComputedLayout layout;
        if (redbeamComputeLayoutForScope(document, scopeId, scope, documentPath, &layout, pageIndex)) {
            result.layouts.append(layout);
            continue;
        }

        const QString blocker = i18n("no layout pieces were generated; check spacing, stock values, cutouts, and usable geometry");
        result.pageBlockers.insert(pageIndex, blocker);
        redbeamScopeLog(QStringLiteral("compute-layout-page-blocked scopeId=%1 page=%2 reason=%3").arg(scopeId).arg(pageIndex).arg(blocker));
    }
    return result;
}

static QString redbeamLayoutCoverageText(Okular::Document *document, const RedbeamScopeLayoutResult &result, bool includeBlockers)
{
    if (!result.hasAreaPages()) {
        return i18n("No marked pages.");
    }

    const QString coverage = i18nc("layout page coverage", "%1 of %2 marked pages ready", result.readyPageCount(), result.areaPages.size());
    if (!includeBlockers || result.isComplete()) {
        return coverage;
    }

    QStringList blockers;
    for (int pageIndex : result.areaPages) {
        const QString blocker = result.pageBlockers.value(pageIndex);
        if (!blocker.isEmpty()) {
            blockers.append(i18n("Page %1: %2", redbeamPageDisplayLabel(document, pageIndex), blocker));
        }
    }
    return blockers.isEmpty() ? coverage : i18n("%1. %2", coverage, blockers.join(i18nc("list separator", "; ")));
}

static QString redbeamLayoutPagesText(const QList<RedbeamComputedLayout> &layouts)
{
    QStringList pages;
    pages.reserve(layouts.size());
    for (const RedbeamComputedLayout &layout : layouts) {
        pages.append(QString::number(layout.page));
    }
    return pages.join(QLatin1Char(','));
}

static int redbeamLayoutPieceCount(const RedbeamComputedLayout &layout)
{
    return layout.productType == QStringLiteral("Panels") ? layout.panelCells.size() : layout.pieces.size();
}

static int redbeamLayoutPieceCount(const QList<RedbeamComputedLayout> &layouts)
{
    int count = 0;
    for (const RedbeamComputedLayout &layout : layouts) {
        count += redbeamLayoutPieceCount(layout);
    }
    return count;
}

static double redbeamLineAngleDegreesModulo180(const QLineF &line)
{
    if (line.length() <= 0.0) {
        return 0.0;
    }
    double degrees = qRadiansToDegrees(std::atan2(line.dy(), line.dx()));
    while (degrees < 0.0) {
        degrees += 180.0;
    }
    while (degrees >= 180.0) {
        degrees -= 180.0;
    }
    return degrees;
}

static double redbeamParallelAngleDifferenceDegrees(double a, double b)
{
    double diff = qAbs(a - b);
    while (diff >= 180.0) {
        diff -= 180.0;
    }
    if (diff > 90.0) {
        diff = 180.0 - diff;
    }
    return qAbs(diff);
}

static double redbeamAxisDeviationDegrees(double angle)
{
    return qMin(qMin(qAbs(angle), qAbs(180.0 - angle)), qAbs(90.0 - angle));
}

static bool redbeamPointsNear(const QPointF &a, const QPointF &b, double tolerance)
{
    return QLineF(a, b).length() <= tolerance;
}

static QStringList redbeamLayoutDiagnosticWarnings(Okular::Document *document, const QString &scopeId, const QString &documentPath)
{
    Q_UNUSED(documentPath);
    QStringList warnings;
    if (!document || scopeId.isEmpty()) {
        return warnings;
    }

    const QList<ScopedAnnotationRef> areaRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-area-"));
    if (areaRefs.size() < 2) {
        return warnings;
    }

    const int targetPage = areaRefs.constFirst().page;
    const Okular::Page *page = document->page(targetPage);
    if (!page) {
        return warnings;
    }
    const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(document, targetPage);
    if (!scaleContext.isValid()) {
        return warnings;
    }
    const double pageWidth = scaleContext.pageWidthPdfPoints;
    const double pageHeight = scaleContext.pageHeightPdfPoints;
    const double pointTolerance = qMax(4.0, qMin(pageWidth, pageHeight) * 0.001);

    struct DiagnosticArea {
        const Okular::Annotation *annotation = nullptr;
        QPolygonF polygon;
        QPainterPath path;
    };
    QVector<DiagnosticArea> areas;
    QPainterPath unionPath;
    for (const ScopedAnnotationRef &areaRef : areaRefs) {
        if (areaRef.page != targetPage || !areaRef.annotation) {
            continue;
        }
        const QList<Okular::NormalizedPoint> points = redbeamAnnotationPoints(areaRef.annotation);
        if (points.size() < 3) {
            continue;
        }
        DiagnosticArea area;
        area.annotation = areaRef.annotation;
        area.polygon = redbeamPdfPolygon(points, pageWidth, pageHeight);
        area.path = redbeamAnnotationPath(areaRef.annotation, pageWidth, pageHeight);
        unionPath = unionPath.isEmpty() ? area.path : unionPath.united(area.path);
        areas.append(area);
    }

    if (areas.size() < 2) {
        return warnings;
    }

    const QList<ScopedAnnotationRef> directionRefs = redbeamScopedAnnotations(document, scopeId, QStringLiteral("redbeam-pattern-direction"));
    QVector<double> directionAngles;
    for (const ScopedAnnotationRef &directionRef : directionRefs) {
        if (directionRef.page != targetPage || !directionRef.annotation) {
            continue;
        }
        if (!redbeamDirectionShapeKey(directionRef.annotation).isEmpty() || redbeamDirectionIsScopeDefault(directionRef.annotation)) {
            continue;
        }
        const QLineF line = redbeamPatternDirectionLine(directionRef.annotation, pageWidth, pageHeight);
        if (line.length() <= 0.0) {
            continue;
        }
        if (!unionPath.isEmpty() && !(unionPath.contains(line.pointAt(0.5)) || unionPath.contains(line.p1()) || unionPath.contains(line.p2()))) {
            continue;
        }
        directionAngles.append(redbeamLineAngleDegreesModulo180(line));
    }
    double maxDirectionDelta = 0.0;
    for (int i = 0; i < directionAngles.size(); ++i) {
        for (int j = i + 1; j < directionAngles.size(); ++j) {
            maxDirectionDelta = qMax(maxDirectionDelta, redbeamParallelAngleDifferenceDegrees(directionAngles.at(i), directionAngles.at(j)));
        }
    }
    if (maxDirectionDelta > 10.0) {
        warnings.append(i18n("conflicting Orientations differ by %1°; use one Page Orientation or split scopes", QString::number(maxDirectionDelta, 'f', 0)));
    }

    bool reportedInternalDiagonal = false;
    for (int areaIndex = 0; areaIndex < areas.size() && !reportedInternalDiagonal; ++areaIndex) {
        const QPolygonF &first = areas.at(areaIndex).polygon;
        for (int otherIndex = areaIndex + 1; otherIndex < areas.size() && !reportedInternalDiagonal; ++otherIndex) {
            const QPolygonF &second = areas.at(otherIndex).polygon;
            for (int firstEdge = 0; firstEdge < first.size() && !reportedInternalDiagonal; ++firstEdge) {
                const QPointF a1 = first.at(firstEdge);
                const QPointF b1 = first.at((firstEdge + 1) % first.size());
                const QLineF firstLine(a1, b1);
                if (firstLine.length() <= pointTolerance * 2.0) {
                    continue;
                }
                for (int secondEdge = 0; secondEdge < second.size(); ++secondEdge) {
                    const QPointF a2 = second.at(secondEdge);
                    const QPointF b2 = second.at((secondEdge + 1) % second.size());
                    const bool sameDirection = redbeamPointsNear(a1, a2, pointTolerance) && redbeamPointsNear(b1, b2, pointTolerance);
                    const bool oppositeDirection = redbeamPointsNear(a1, b2, pointTolerance) && redbeamPointsNear(b1, a2, pointTolerance);
                    if (!sameDirection && !oppositeDirection) {
                        continue;
                    }
                    const double angle = redbeamLineAngleDegreesModulo180(firstLine);
                    const double axisDeviation = redbeamAxisDeviationDegrees(angle);
                    if (axisDeviation > 7.5) {
                        warnings.append(i18n("internal diagonal area seam detected (%1° off-axis); this is a drawn/auto-closed area boundary, not an Orientation", QString::number(axisDeviation, 'f', 0)));
                        reportedInternalDiagonal = true;
                        break;
                    }
                }
            }
        }
    }

    return warnings;
}

static QStringList redbeamMissingRequiredLayoutFields(const RedbeamScopeDefinition &scope)
{
    const QString productType = redbeamCanonicalProductType(scope.type);
    QStringList missing;
    const auto requireMeasure = [&scope, &missing](const QString &label, const QString &valueParameter, const QString &unitParameter) {
        double feet = 0.0;
        if (!redbeamMeasureParameterToFeet(scope, valueParameter, unitParameter, &feet) || feet <= 0.0) {
            missing.append(label);
        }
    };

    if (productType == QStringLiteral("Custom Assembly")) {
        // Custom assemblies are quantified manually; no layout dimensions are
        // required and none would produce a machine calculation.
        return missing;
    }
    if (productType == QStringLiteral("Panels")) {
        requireMeasure(i18n("Panel W"), QStringLiteral("panelWidth"), QStringLiteral("panelWidthUnit"));
        requireMeasure(i18n("Panel L"), QStringLiteral("panelLength"), QStringLiteral("panelLengthUnit"));
    } else if (productType == QStringLiteral("Planks")) {
        requireMeasure(i18n("Plank W"), QStringLiteral("plankWidth"), QStringLiteral("plankWidthUnit"));
        requireMeasure(i18n("Stock"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"));
    } else {
        requireMeasure(i18n("Spacing OC"), QStringLiteral("spacing"), QStringLiteral("spacingUnit"));
        requireMeasure(i18n("Stock"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"));
        requireMeasure(productType == QStringLiteral("Baffle Cassette") ? i18n("Backing Max") : i18n("Conn. Max"), QStringLiteral("maxConnectorSpacing"), QStringLiteral("maxConnectorSpacingUnit"));
    }
    return missing;
}

struct RedbeamLayoutMarkupSummary {
    int areaCount = 0;
    int directionCount = 0;
    int originCount = 0;
    int firstAreaPage = -1;
};

static RedbeamLayoutMarkupSummary redbeamLayoutMarkupSummaryForScope(Okular::Document *document, const QString &scopeId)
{
    RedbeamLayoutMarkupSummary summary;
    if (!document || scopeId.isEmpty()) {
        return summary;
    }

    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!annotationBelongsToScope(annotation, scopeId)) {
                continue;
            }
            const QString uniqueName = annotation->uniqueName();
            if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
                ++summary.areaCount;
                if (summary.firstAreaPage < 0) {
                    summary.firstAreaPage = static_cast<int>(pageIndex);
                }
            } else if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"))) {
                ++summary.directionCount;
            } else if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin"))) {
                ++summary.originCount;
            }
        }
    }

    return summary;
}

static QString redbeamLayoutDiagnosticScopeName(const RedbeamScopeDefinition &scope)
{
    const QString label = scope.label.trimmed();
    if (!label.isEmpty()) {
        return label;
    }
    return i18n("this %1 scope", redbeamCanonicalProductType(scope.type));
}

static QString redbeamLayoutScaleText(Okular::Document *document, const QString &documentPath, int firstAreaPage)
{
    if (firstAreaPage < 0) {
        return i18n("scale pending");
    }
    const bool scaleSet = redbeamCalibrationFeetPerPdfPoint(document, documentPath, firstAreaPage) > 0.0;
    return scaleSet ? i18n("scale set p%1", firstAreaPage + 1) : i18n("scale/calibration missing p%1", firstAreaPage + 1);
}

static QString redbeamLayoutSummaryText(const RedbeamLayoutMarkupSummary &summary, const QString &scaleText)
{
    return i18n("Area %1, Orientation %2, Pattern Origin %3 (optional), %4.", summary.areaCount, summary.directionCount, summary.originCount, scaleText);
}

static QString redbeamLayoutStatusLabelStyle(bool blocked, bool warning)
{
    if (blocked) {
        return QStringLiteral("QLabel { color:#7a0017; background:#fde7ec; border:1px solid #e3a2ad; border-radius:4px; padding:6px; font-weight:600; }");
    }
    if (warning) {
        return QStringLiteral("QLabel { color:#7a4b00; background:#fff4d6; border:1px solid #e2c36f; border-radius:4px; padding:6px; font-weight:600; }");
    }
    return QStringLiteral("QLabel { color:palette(mid); background:transparent; border:0; padding:0; }");
}

static QString redbeamLayoutFailureMessage(Okular::Document *document,
                                           const QString &scopeId,
                                           const RedbeamScopeDefinition &scope,
                                           const QString &documentPath,
                                           const RedbeamScopeLayoutResult *existingResult = nullptr)
{
    if (!document) {
        return i18n("open a document before Redbeam can preview layout.");
    }

    const QString scopeName = redbeamLayoutDiagnosticScopeName(scope);
    RedbeamScopeLayoutResult computedResult;
    const RedbeamScopeLayoutResult *result = existingResult;
    if (!result) {
        computedResult = redbeamComputeLayoutsForScope(document, scopeId, scope, documentPath);
        result = &computedResult;
    }

    if (!result->hasAreaPages()) {
        const RedbeamLayoutMarkupSummary summary = redbeamLayoutMarkupSummaryForScope(document, scopeId);
        const QString scaleText = redbeamLayoutScaleText(document, documentPath, summary.firstAreaPage);
        return i18n("draw an Area for %1. %2", scopeName, redbeamLayoutSummaryText(summary, scaleText));
    }
    if (!result->isComplete()) {
        return i18n("%1 is incomplete: %2", scopeName, redbeamLayoutCoverageText(document, *result, true));
    }
    return QString();
}

static QString redbeamEmbeddedPayloadText(Okular::Document *document)
{
    if (!document) {
        return QString();
    }

    QList<QPair<int, QString>> chunks;
    const QRegularExpression suffixRe(QStringLiteral("^redbeam-payload-(\\d+)$"));
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!isRedbeamPayloadAnnotation(annotation)) {
                continue;
            }
            const QRegularExpressionMatch match = suffixRe.match(annotation->uniqueName());
            const int index = match.hasMatch() ? match.captured(1).toInt() : chunks.size();
            chunks.append(qMakePair(index, annotation->contents()));
        }
    }

    std::sort(chunks.begin(), chunks.end(), [](const auto &a, const auto &b) {
        return a.first < b.first;
    });

    QString payloadText;
    for (const auto &chunk : std::as_const(chunks)) {
        payloadText += chunk.second;
    }
    return payloadText;
}

static QJsonObject redbeamDefaultScopeParametersForType(const QString &type)
{
    const QString productType = redbeamCanonicalProductType(type);
    QJsonObject params;
    params[QStringLiteral("scopeColor")] = QStringLiteral("#2d9cdb");
    params[QStringLiteral("layoutPreviewActive")] = QStringLiteral("false");
    // Overflow overage is core takeoff information; it defaults visible and
    // the per-scope toggle can hide it.
    params[QStringLiteral("showOverflowPreview")] = QStringLiteral("true");
    params[QStringLiteral("yieldGranularity")] = QStringLiteral("full");
    params[QStringLiteral("alignSeams")] = QStringLiteral("false");

    // Common baffle-like keys are kept for migration and for scopes that switch product type later.
    params[QStringLiteral("profileWidthInches")] = QString();
    params[QStringLiteral("profileHeightInches")] = QString();
    params[QStringLiteral("spacing")] = QString();
    params[QStringLiteral("spacingUnit")] = QStringLiteral("in");
    params[QStringLiteral("stockLength")] = QString();
    params[QStringLiteral("stockLengthUnit")] = QStringLiteral("ft");
    params[QStringLiteral("maxConnectorSpacing")] = QStringLiteral("3");
    params[QStringLiteral("maxConnectorSpacingUnit")] = QStringLiteral("ft");
    params[QStringLiteral("showJoiners")] = QStringLiteral("true");
    params[QStringLiteral("showEndCaps")] = QStringLiteral("true");
    params[QStringLiteral("showConnectors")] = QStringLiteral("true");

    if (productType == QStringLiteral("Baffle Cassette")) {
        params[QStringLiteral("cassetteWidth")] = QString();
        params[QStringLiteral("cassetteWidthUnit")] = QStringLiteral("in");
        params[QStringLiteral("showConnectors")] = QStringLiteral("true");
        params[QStringLiteral("showEndCaps")] = QStringLiteral("false");
    } else if (productType == QStringLiteral("Panels")) {
        params[QStringLiteral("panelWidth")] = QString();
        params[QStringLiteral("panelWidthUnit")] = QStringLiteral("ft");
        params[QStringLiteral("panelLength")] = QString();
        params[QStringLiteral("panelLengthUnit")] = QStringLiteral("ft");
        params[QStringLiteral("perimeterTrimLength")] = QString();
        params[QStringLiteral("perimeterTrimLengthUnit")] = QStringLiteral("ft");
        params[QStringLiteral("panelGranularity")] = QStringLiteral("full");
        params[QStringLiteral("alignSeams")] = QStringLiteral("true");
        params[QStringLiteral("showJoiners")] = QStringLiteral("false");
        params[QStringLiteral("showEndCaps")] = QStringLiteral("false");
        params[QStringLiteral("showConnectors")] = QStringLiteral("false");
    } else if (productType == QStringLiteral("Planks")) {
        params[QStringLiteral("plankWidth")] = QString();
        params[QStringLiteral("plankWidthUnit")] = QStringLiteral("in");
        params[QStringLiteral("revealSpacing")] = QStringLiteral("0");
        params[QStringLiteral("revealSpacingUnit")] = QStringLiteral("in");
        params[QStringLiteral("railLength")] = QString();
        params[QStringLiteral("railLengthUnit")] = QStringLiteral("ft");
        params[QStringLiteral("minRailSpacing")] = QString();
        params[QStringLiteral("minRailSpacingUnit")] = QStringLiteral("ft");
        params[QStringLiteral("maxRailSpacing")] = QString();
        params[QStringLiteral("maxRailSpacingUnit")] = QStringLiteral("ft");
        params[QStringLiteral("perimeterTrimLength")] = QString();
        params[QStringLiteral("perimeterTrimLengthUnit")] = QStringLiteral("ft");
        params[QStringLiteral("showJoiners")] = QStringLiteral("false");
        params[QStringLiteral("showEndCaps")] = QStringLiteral("false");
        params[QStringLiteral("showConnectors")] = QStringLiteral("false");
    }
    return params;
}

QString annotationKind(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return QString();
    }
    const QString uniqueName = annotation->uniqueName();
    if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
        return QStringLiteral("Area");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
        return QStringLiteral("Cutout");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin"))) {
        return QStringLiteral("Pattern Origin");
    }
    if (redbeamDirectionIsScopeDefault(annotation)) {
        return QStringLiteral("Scope Default Orientation");
    }
    if (redbeamDirectionIsExplicitPage(annotation)) {
        return QStringLiteral("Page Orientation");
    }
    if (!redbeamDirectionShapeKey(annotation).isEmpty()) {
        return QStringLiteral("Area Orientation");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"))) {
        return QStringLiteral("Orientation");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-polygon"))) {
        return QStringLiteral("Markup Polygon");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-highlight"))) {
        return QStringLiteral("Text Highlight");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-callout"))) {
        return QStringLiteral("Text Callout");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-linear"))) {
        return QStringLiteral("Linear");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-count"))) {
        return QStringLiteral("Count");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-baffle"))) {
        return QStringLiteral("Baffle Preview");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-joint"))) {
        return QStringLiteral("Joiner Preview");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-endcap"))) {
        return QStringLiteral("End Cap Preview");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-panel-overflow"))) {
        return QStringLiteral("Panel Overflow");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-panel"))) {
        return QStringLiteral("Panel Layout");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle"))) {
        return QStringLiteral("Baffle Layout");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-joint"))) {
        return QStringLiteral("Joiner");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap"))) {
        return QStringLiteral("End Cap");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-layout-connector"))) {
        return QStringLiteral("Connector");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-measure-length"))) {
        return QStringLiteral("Length");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-measure-dimension"))) {
        return QStringLiteral("Dimension");
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-calibration"))) {
        return QStringLiteral("Calibration");
    }
    return QStringLiteral("Markup");
}

void redbeamApplyScopeStyleToAnnotation(Okular::Annotation *annotation, const RedbeamScopeDefinition &scope)
{
    if (!annotation) {
        return;
    }

    const QString uniqueName = annotation->uniqueName();
    const QColor base = redbeamScopePrimaryColor(scope);
    QColor stroke = base;
    QColor fill = redbeamShadeColor(base, 1.08);
    qreal opacity = 0.95;

    if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
        stroke = redbeamShadeColor(base, 0.78);
        fill = stroke;
        opacity = 0.22;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin")) || uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"))) {
        stroke = redbeamShadeColor(base, 0.82);
        fill = stroke;
        opacity = 0.92;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-polygon"))) {
        stroke = base;
        fill = base;
        opacity = 0.22;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-highlight"))) {
        stroke = base;
        fill = base;
        opacity = 0.35;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-callout"))) {
        stroke = base;
        fill = base;
        opacity = 0.18;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-linear"))) {
        stroke = base;
        fill = base;
        opacity = 0.95;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-count"))) {
        stroke = base;
        fill = base;
        opacity = 0.95;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-joint"))) {
        stroke = redbeamJoinerColor(scope);
        fill = stroke;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap"))) {
        stroke = redbeamEndCapColor(scope);
        fill = stroke;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-connector"))) {
        stroke = redbeamConnectorColor(scope);
        fill = stroke;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle-overflow"))) {
        stroke = redbeamShadeColor(base, 1.12);
        fill = stroke;
        opacity = 0.28;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-panel-overflow"))) {
        stroke = redbeamShadeColor(base, 0.82);
        fill = base;
        opacity = 0.34;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-panel"))) {
        stroke = redbeamShadeColor(base, 0.55);
        fill = base;
        opacity = 0.92;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle"))) {
        stroke = base;
        fill = base;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
        stroke = base;
        fill = base;
        opacity = 0.20;
    }

    annotation->style().setColor(stroke);
    annotation->style().setOpacity(opacity);
    if (auto *geom = dynamic_cast<Okular::GeomAnnotation *>(annotation)) {
        geom->setGeometricalInnerColor(fill);
    }
    if (auto *line = dynamic_cast<Okular::LineAnnotation *>(annotation)) {
        line->setLineInnerColor(fill);
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-callout"))) {
        if (auto *text = dynamic_cast<Okular::TextAnnotation *>(annotation)) {
            text->setTextColor(base.lightnessF() < 0.35 ? QColor(Qt::white) : QColor(Qt::black));
        }
    }
}

void redbeamApplyScopeStyles(Okular::Document *document, const QList<RedbeamScopeDefinition> &scopes)
{
    if (!document) {
        return;
    }
    for (const RedbeamScopeDefinition &scope : scopes) {
        for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
            const Okular::Page *page = document->page(pageIndex);
            if (!page) {
                continue;
            }
            for (Okular::Annotation *annotation : page->annotations()) {
                if (annotationBelongsToScope(annotation, scope.id)) {
                    redbeamApplyScopeStyleToAnnotation(annotation, scope);
                }
            }
        }
    }
}

static QString redbeamAreaContentsForScale(double areaPdfPointsSquared, bool cutout, double feetPerPdfPoint)
{
    if (feetPerPdfPoint <= 0.0) {
        return cutout ? QStringLiteral("Redbeam Cutout: set scale first") : QStringLiteral("Redbeam Area: set scale first");
    }
    const double squareFeet = areaPdfPointsSquared * feetPerPdfPoint * feetPerPdfPoint;
    return QStringLiteral("Redbeam %1: %2 SF").arg(cutout ? QStringLiteral("Cutout") : QStringLiteral("Area"), QString::number(squareFeet, 'f', squareFeet >= 100.0 ? 0 : 1));
}

static QString redbeamLengthContentsForScale(double lengthPdfPoints, const QString &kind, double feetPerPdfPoint)
{
    if (feetPerPdfPoint <= 0.0) {
        return QStringLiteral("Redbeam %1: set scale first").arg(kind);
    }
    const double feet = lengthPdfPoints * feetPerPdfPoint;
    return QStringLiteral("Redbeam %1: %2 LF").arg(kind, QString::number(feet, 'f', feet >= 100.0 ? 0 : 1));
}

static bool redbeamPayloadCalibrationIsCanonical(const QJsonObject &payload)
{
    return payload.value(Redbeam::payloadCalibrationUnitKey()).toString() == Redbeam::canonicalCalibrationUnit();
}

static bool redbeamParseLabeledSquareFeet(const QString &contents, double *squareFeet)
{
    const QRegularExpression areaRe(QStringLiteral(R"(Redbeam\s+(?:Area|Cutout):\s*([0-9][0-9,]*(?:\.[0-9]+)?)\s*SF)"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = areaRe.match(contents);
    if (!match.hasMatch()) {
        return false;
    }
    bool ok = false;
    const double value = QString(match.captured(1)).remove(QLatin1Char(',')).toDouble(&ok);
    if (ok && value > 0.0 && std::isfinite(value)) {
        if (squareFeet) {
            *squareFeet = value;
        }
        return true;
    }
    return false;
}

static bool redbeamParseLabeledFeet(const QString &contents, double *feet)
{
    const QRegularExpression lfRe(QStringLiteral(R"(Redbeam\s+(?:Length|Dimension):\s*([0-9][0-9,]*(?:\.[0-9]+)?)\s*LF)"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch lfMatch = lfRe.match(contents);
    if (lfMatch.hasMatch()) {
        bool ok = false;
        const double value = QString(lfMatch.captured(1)).remove(QLatin1Char(',')).toDouble(&ok);
        if (ok && value > 0.0 && std::isfinite(value)) {
            if (feet) {
                *feet = value;
            }
            return true;
        }
    }

    const QRegularExpression dimensionRe(QStringLiteral(R"(Redbeam\s+Dimension:\s*(.+)$)"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch dimensionMatch = dimensionRe.match(contents);
    if (!dimensionMatch.hasMatch()) {
        return false;
    }
    QString valueText;
    QString unitText;
    if (!redbeamParseMeasureInput(dimensionMatch.captured(1), QStringLiteral("ft"), &valueText, &unitText)) {
        return false;
    }
    double value = 0.0;
    double resultFeet = 0.0;
    if (redbeamParseScopeNumber(valueText, &value) && redbeamScopeUnitToFeet(value, unitText, &resultFeet) && resultFeet > 0.0) {
        if (feet) {
            *feet = resultFeet;
        }
        return true;
    }
    return false;
}

struct RedbeamScaleLabelConstraint {
    QString uniqueName;
    QString expectedContents;
    QString kind;
    double geometryPdf = 0.0;
    double targetQuantity = 0.0;
    double candidateScale = 0.0;
    bool area = false;
    bool cutout = false;
};

static QVector<RedbeamScaleLabelConstraint> redbeamScaleLabelConstraintsForAnnotation(const Okular::Annotation *annotation, const Redbeam::ScaleContext &context)
{
    QVector<RedbeamScaleLabelConstraint> constraints;
    if (!annotation || !context.isValid()) {
        return constraints;
    }

    const QString uniqueName = annotation->uniqueName();
    const QString contents = annotation->contents();
    if (uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
        double squareFeet = 0.0;
        const QPainterPath path = redbeamAnnotationPath(annotation, context.pageWidthPdfPoints, context.pageHeightPdfPoints);
        const double areaPdfPoints = redbeamPathAreaPdfPointsSquared(path);
        if (redbeamParseLabeledSquareFeet(contents, &squareFeet) && areaPdfPoints > 0.0) {
            RedbeamScaleLabelConstraint constraint;
            constraint.uniqueName = uniqueName;
            constraint.expectedContents = contents.simplified();
            constraint.kind = uniqueName.startsWith(QStringLiteral("redbeam-cutout-")) ? QStringLiteral("Cutout") : QStringLiteral("Area");
            constraint.geometryPdf = areaPdfPoints;
            constraint.targetQuantity = squareFeet;
            constraint.candidateScale = std::sqrt(squareFeet / areaPdfPoints);
            constraint.area = true;
            constraint.cutout = uniqueName.startsWith(QStringLiteral("redbeam-cutout-"));
            constraints.append(constraint);
        }
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-measure-length")) || uniqueName.startsWith(QStringLiteral("redbeam-measure-dimension"))) {
        double feet = 0.0;
        const double lengthPdfPoints = redbeamPolylineLengthPdfPoints(redbeamAnnotationPoints(annotation), context.pageWidthPdfPoints, context.pageHeightPdfPoints);
        if (redbeamParseLabeledFeet(contents, &feet) && lengthPdfPoints > 0.0) {
            RedbeamScaleLabelConstraint constraint;
            constraint.uniqueName = uniqueName;
            constraint.expectedContents = contents.simplified();
            constraint.kind = uniqueName.startsWith(QStringLiteral("redbeam-measure-dimension")) ? QStringLiteral("Dimension") : QStringLiteral("Length");
            constraint.geometryPdf = lengthPdfPoints;
            constraint.targetQuantity = feet;
            constraint.candidateScale = feet / lengthPdfPoints;
            constraints.append(constraint);
        }
    }
    return constraints;
}

static QHash<int, QVector<RedbeamScaleLabelConstraint>> redbeamScaleLabelConstraintsByPageFromPayload(Okular::Document *document, const QJsonArray &annotationsArray)
{
    QHash<int, QVector<RedbeamScaleLabelConstraint>> constraintsByPage;
    if (!document) {
        return constraintsByPage;
    }
    for (const QJsonValue &value : annotationsArray) {
        const QJsonObject object = value.toObject();
        const int pageIndex = object.value(QStringLiteral("page")).toInt(-1);
        const QString xml = object.value(QStringLiteral("xml")).toString();
        if (pageIndex < 0 || pageIndex >= static_cast<int>(document->pages()) || xml.isEmpty()) {
            continue;
        }
        QDomDocument annotationDocument;
        if (!annotationDocument.setContent(xml)) {
            continue;
        }
        std::unique_ptr<Okular::Annotation> annotation(Okular::AnnotationUtils::createAnnotation(annotationDocument.documentElement()));
        if (!annotation) {
            continue;
        }
        if (annotation->uniqueName().isEmpty()) {
            annotation->setUniqueName(object.value(QStringLiteral("uniqueName")).toString());
        }
        const Redbeam::ScaleContext context = Redbeam::scaleContextForPage(document, pageIndex);
        const QVector<RedbeamScaleLabelConstraint> constraints = redbeamScaleLabelConstraintsForAnnotation(annotation.get(), context);
        for (const RedbeamScaleLabelConstraint &constraint : constraints) {
            if (constraint.candidateScale > 0.0 && std::isfinite(constraint.candidateScale)) {
                constraintsByPage[pageIndex].append(constraint);
            }
        }
    }
    return constraintsByPage;
}

static QString redbeamRoundTripContentsForScaleConstraint(const RedbeamScaleLabelConstraint &constraint, double scale)
{
    if (constraint.area) {
        return redbeamAreaContentsForScale(constraint.geometryPdf, constraint.cutout, scale).simplified();
    }
    return redbeamLengthContentsForScale(constraint.geometryPdf, constraint.kind, scale).simplified();
}

static double redbeamScaleConstraintNumericError(const RedbeamScaleLabelConstraint &constraint, double scale)
{
    if (!(scale > 0.0) || !std::isfinite(scale) || !(constraint.geometryPdf > 0.0)) {
        return std::numeric_limits<double>::max();
    }
    const double value = constraint.area ? constraint.geometryPdf * scale * scale : constraint.geometryPdf * scale;
    const double displayStep = constraint.targetQuantity >= 100.0 ? 1.0 : 0.1;
    return qAbs(value - constraint.targetQuantity) / displayStep;
}

static QString redbeamScaleConstraintCandidateDiagnostic(const QVector<RedbeamScaleLabelConstraint> &constraints)
{
    QStringList parts;
    for (const RedbeamScaleLabelConstraint &constraint : constraints) {
        parts.append(QStringLiteral("%1:%2=%3 target=%4")
                         .arg(constraint.uniqueName.isEmpty() ? constraint.kind : constraint.uniqueName,
                              constraint.kind)
                         .arg(constraint.candidateScale, 0, 'g', 16)
                         .arg(constraint.targetQuantity, 0, 'g', 12));
    }
    return parts.isEmpty() ? QStringLiteral("none") : parts.join(QStringLiteral(";"));
}

static bool redbeamBestScaleFromLabelConstraints(const QVector<RedbeamScaleLabelConstraint> &constraints, double legacyConverted, double *scale, QString *diagnostic)
{
    if (constraints.size() < 2) {
        if (diagnostic) {
            *diagnostic = QStringLiteral("insufficient-label-constraints count=%1 candidates=%2")
                              .arg(constraints.size())
                              .arg(redbeamScaleConstraintCandidateDiagnostic(constraints));
        }
        return false;
    }

    struct CandidateScore {
        double scale = 0.0;
        QString source;
        int mismatches = 0;
        int areaMismatches = 0;
        int lengthMismatches = 0;
        double numericError = 0.0;
        QStringList roundTrips;
    };

    QVector<QPair<double, QString>> candidateScales;
    const auto appendCandidate = [&candidateScales](double value, const QString &source) {
        if (!(value > 0.0) || !std::isfinite(value)) {
            return;
        }
        for (const auto &existing : std::as_const(candidateScales)) {
            if (qAbs(existing.first - value) / value <= 1e-9) {
                return;
            }
        }
        candidateScales.append(qMakePair(value, source));
    };

    for (const RedbeamScaleLabelConstraint &constraint : constraints) {
        appendCandidate(constraint.candidateScale, QStringLiteral("label:%1:%2").arg(constraint.kind, constraint.uniqueName));
    }
    appendCandidate(legacyConverted, QStringLiteral("legacy-converted"));

    if (candidateScales.isEmpty()) {
        if (diagnostic) {
            *diagnostic = QStringLiteral("no-positive-label-candidates");
        }
        return false;
    }

    CandidateScore best;
    bool hasBest = false;
    for (const auto &candidate : std::as_const(candidateScales)) {
        CandidateScore score;
        score.scale = candidate.first;
        score.source = candidate.second;
        for (const RedbeamScaleLabelConstraint &constraint : constraints) {
            const QString actual = redbeamRoundTripContentsForScaleConstraint(constraint, score.scale);
            const bool exact = actual == constraint.expectedContents;
            if (!exact) {
                ++score.mismatches;
                if (constraint.area) {
                    ++score.areaMismatches;
                } else {
                    ++score.lengthMismatches;
                }
            }
            const double numericError = redbeamScaleConstraintNumericError(constraint, score.scale);
            if (std::isfinite(numericError)) {
                // Areas are not second-class constraints. They are often less numerous than
                // length labels, so give their rounded-error term equal commercial weight.
                score.numericError += constraint.area ? numericError * 2.0 : numericError;
            } else {
                score.numericError += 1.0e9;
            }
            score.roundTrips.append(QStringLiteral("%1 expected=\"%2\" actual=\"%3\" err=%4")
                                        .arg(constraint.uniqueName.isEmpty() ? constraint.kind : constraint.uniqueName,
                                             constraint.expectedContents,
                                             actual)
                                        .arg(numericError, 0, 'f', 4));
        }

        const bool better = !hasBest || score.mismatches < best.mismatches || (score.mismatches == best.mismatches && score.areaMismatches < best.areaMismatches)
            || (score.mismatches == best.mismatches && score.areaMismatches == best.areaMismatches && score.numericError < best.numericError - 1e-9)
            || (score.mismatches == best.mismatches && score.areaMismatches == best.areaMismatches && qAbs(score.numericError - best.numericError) <= 1e-9 && score.scale < best.scale);
        if (better) {
            best = score;
            hasBest = true;
        }
    }

    if (!hasBest) {
        return false;
    }
    if (scale) {
        *scale = best.scale;
    }
    if (diagnostic) {
        QStringList candidateSummaries;
        for (const auto &candidate : std::as_const(candidateScales)) {
            candidateSummaries.append(QStringLiteral("%1=%2").arg(candidate.second).arg(candidate.first, 0, 'g', 16));
        }
        *diagnostic = QStringLiteral("label-roundtrip constraints=%1 chosen=%2 source=%3 mismatches=%4 areaMismatches=%5 lengthMismatches=%6 numericError=%7 candidates={%8} roundTrips={%9}")
                          .arg(constraints.size())
                          .arg(best.scale, 0, 'g', 16)
                          .arg(best.source)
                          .arg(best.mismatches)
                          .arg(best.areaMismatches)
                          .arg(best.lengthMismatches)
                          .arg(best.numericError, 0, 'f', 4)
                          .arg(candidateSummaries.join(QStringLiteral(";")), best.roundTrips.join(QStringLiteral(";")));
    }
    return true;
}

static QJsonObject redbeamCanonicalizePayloadCalibrations(Okular::Document *document, const QJsonObject &payload, const QJsonObject &rawCalibrations, const QJsonArray &annotationsArray, QString *migrationSummary)
{
    const QJsonObject sanitized = redbeamSanitizePageCalibrationPayload(rawCalibrations);
    if (redbeamPayloadCalibrationIsCanonical(payload)) {
        if (migrationSummary) {
            *migrationSummary = QStringLiteral("canonical-payload");
        }
        return sanitized;
    }

    const QHash<int, QVector<RedbeamScaleLabelConstraint>> labelConstraintsByPage = redbeamScaleLabelConstraintsByPageFromPayload(document, annotationsArray);
    QJsonObject migrated;
    QStringList summaryParts;
    for (auto it = sanitized.begin(); it != sanitized.end(); ++it) {
        bool ok = false;
        const int pageNumber = it.key().toInt(&ok);
        const double rawValue = it.value().toDouble(0.0);
        if (!ok || pageNumber < 0 || rawValue <= 0.0 || !std::isfinite(rawValue)) {
            continue;
        }
        const Redbeam::ScaleContext context = Redbeam::scaleContextForPage(document, pageNumber);
        const double legacyConverted = Redbeam::legacyOkularScaleToCanonicalPdfPoint(rawValue, context);
        double inferredFromLabels = 0.0;
        QString labelDiagnostic;
        const bool hasLabelInference = redbeamBestScaleFromLabelConstraints(labelConstraintsByPage.value(pageNumber), legacyConverted, &inferredFromLabels, &labelDiagnostic);
        const double canonicalValue = hasLabelInference ? inferredFromLabels : legacyConverted;
        if (canonicalValue > 0.0 && std::isfinite(canonicalValue)) {
            migrated[QString::number(pageNumber)] = canonicalValue;
        }
        summaryParts.append(QStringLiteral("page=%1 raw=%2 legacyConverted=%3 chosen=%4 source=%5 %6 %7")
                                .arg(pageNumber)
                                .arg(rawValue, 0, 'g', 16)
                                .arg(legacyConverted, 0, 'g', 16)
                                .arg(canonicalValue, 0, 'g', 16)
                                .arg(hasLabelInference ? QStringLiteral("labels") : QStringLiteral("legacy-conversion"), labelDiagnostic, Redbeam::scaleContextDiagnostic(context)));
    }
    if (migrationSummary) {
        *migrationSummary = summaryParts.isEmpty() ? QStringLiteral("legacy-empty") : summaryParts.join(QStringLiteral(" | "));
    }
    return migrated;
}

// Scope slug encoded in a managed annotation's unique name ("...-scope-<slug>-<uuid>").
static QString redbeamScopeSlugFromAnnotationName(const QString &uniqueName)
{
    static const QRegularExpression scopedUuidRe(QStringLiteral("-scope-(.+)-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QRegularExpressionMatch match = scopedUuidRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

// True when a Panels/Planks area markup has an effective pattern orientation:
// a scope-default direction anywhere in the document, an explicit or legacy
// page direction on its page, or a shape/inside direction targeting the area.
static bool redbeamAreaHasPatternOrientation(Okular::Document *document,
                                             int pageIndex,
                                             const Okular::Annotation *areaAnnotation,
                                             const QString &areaScopeSlug,
                                             double pageWidth,
                                             double pageHeight,
                                             bool scopeDefaultExists)
{
    if (scopeDefaultExists) {
        return true;
    }
    const Okular::Page *page = document ? document->page(pageIndex) : nullptr;
    if (!page) {
        return false;
    }
    const QString scopeNeedle = QStringLiteral("-scope-") + areaScopeSlug + QLatin1Char('-');
    const QPainterPath areaPath = redbeamAnnotationPath(areaAnnotation, pageWidth, pageHeight);
    QList<const Okular::Annotation *> legacyDirections;
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction")) || !annotation->uniqueName().contains(scopeNeedle)) {
            continue;
        }
        if (redbeamDirectionIsScopeDefault(annotation)) {
            continue;
        }
        if (redbeamDirectionIsExplicitPage(annotation)) {
            if (redbeamPatternDirectionLine(annotation, pageWidth, pageHeight).length() > 0.0) {
                return true;
            }
            continue;
        }
        const QString shapeKey = redbeamDirectionShapeKey(annotation);
        if (!shapeKey.isEmpty()) {
            if (shapeKey == redbeamAreaShapeKey(areaAnnotation)) {
                return true;
            }
            continue;
        }
        legacyDirections.append(annotation);
    }
    for (const Okular::Annotation *direction : std::as_const(legacyDirections)) {
        if (redbeamPatternDirectionLine(direction, pageWidth, pageHeight).length() <= 0.0) {
            continue;
        }
        // A legacy direction inside this area orients it directly; one outside
        // every area acts as the page default and orients this area too. Only
        // a direction sitting inside a *different* area leaves this one bare.
        if (redbeamDirectionTargetsArea(direction, areaAnnotation, areaPath, pageWidth, pageHeight)) {
            return true;
        }
        bool insideOtherArea = false;
        for (const Okular::Annotation *candidate : page->annotations()) {
            if (!candidate || candidate == areaAnnotation || !candidate->uniqueName().startsWith(QStringLiteral("redbeam-area-")) || !candidate->uniqueName().contains(scopeNeedle)) {
                continue;
            }
            const QPainterPath candidatePath = redbeamAnnotationPath(candidate, pageWidth, pageHeight);
            if (redbeamDirectionTargetsArea(direction, candidate, candidatePath, pageWidth, pageHeight)) {
                insideOtherArea = true;
                break;
            }
        }
        if (!insideOtherArea) {
            return true;
        }
    }
    return false;
}

static bool redbeamRefreshScaleSensitiveAnnotationContents(Okular::Document *document, const QString &documentPath, const QList<RedbeamScopeDefinition> &scopes)
{
    if (!document) {
        return false;
    }

    // Slugs of Panels/Planks scopes: their area markups carry an amber
    // "needs pattern direction" marker until an orientation exists.
    QSet<QString> patternedScopeSlugs;
    for (const RedbeamScopeDefinition &scope : scopes) {
        const QString productType = redbeamCanonicalProductType(scope.type);
        if (productType == QLatin1String("Panels") || productType == QLatin1String("Planks")) {
            patternedScopeSlugs.insert(scopeSlug(scope.id));
        }
    }
    QSet<QString> scopeDefaultSlugs;
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (annotation && redbeamDirectionIsScopeDefault(annotation)) {
                const QString slug = redbeamScopeSlugFromAnnotationName(annotation->uniqueName());
                if (!slug.isEmpty()) {
                    scopeDefaultSlugs.insert(slug);
                }
            }
        }
    }

    bool changed = false;
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(document, static_cast<int>(pageIndex));
        if (!scaleContext.isValid()) {
            continue;
        }
        const double pageWidth = scaleContext.pageWidthPdfPoints;
        const double pageHeight = scaleContext.pageHeightPdfPoints;
        const double feetPerPdfPoint = Redbeam::calibrationFeetPerPdfPoint(documentPath, static_cast<int>(pageIndex), scaleContext);
        for (Okular::Annotation *annotation : page->annotations()) {
            if (!annotation) {
                continue;
            }
            // Never rewrite an annotation mid-drag: the mouse interaction may
            // hold an open prepare/modify pair, and the pending geometry will
            // be refreshed by the next pass once the drag commits.
            if (annotation->flags() & (Okular::Annotation::BeingMoved | Okular::Annotation::BeingResized)) {
                continue;
            }
            const QString uniqueName = annotation->uniqueName();
            QString updatedContents;
            if (uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
                const QPainterPath path = redbeamAnnotationPath(annotation, pageWidth, pageHeight);
                updatedContents = redbeamAreaContentsForScale(redbeamPathAreaPdfPointsSquared(path), uniqueName.startsWith(QStringLiteral("redbeam-cutout-")), feetPerPdfPoint);
                if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
                    const QString slug = redbeamScopeSlugFromAnnotationName(uniqueName);
                    if (patternedScopeSlugs.contains(slug)
                        && !redbeamAreaHasPatternOrientation(document, static_cast<int>(pageIndex), annotation, slug, pageWidth, pageHeight, scopeDefaultSlugs.contains(slug))) {
                        updatedContents += QStringLiteral(" ⚠");
                    }
                }
            } else if (uniqueName.startsWith(QStringLiteral("redbeam-measure-length"))) {
                updatedContents = redbeamLengthContentsForScale(redbeamPolylineLengthPdfPoints(redbeamAnnotationPoints(annotation), pageWidth, pageHeight), QStringLiteral("Length"), feetPerPdfPoint);
            } else if (uniqueName.startsWith(QStringLiteral("redbeam-measure-dimension"))) {
                updatedContents = redbeamLengthContentsForScale(redbeamPolylineLengthPdfPoints(redbeamAnnotationPoints(annotation), pageWidth, pageHeight), QStringLiteral("Dimension"), feetPerPdfPoint);
            } else {
                continue;
            }

            if (!updatedContents.isEmpty() && annotation->contents() != updatedContents) {
                const QString oldContents = annotation->contents();
                document->prepareToModifyAnnotationProperties(annotation);
                annotation->setContents(updatedContents);
                annotation->setModificationDate(QDateTime::currentDateTime());
                document->modifyPageAnnotationProperties(static_cast<int>(pageIndex), annotation);
                redbeamScopeLog(QStringLiteral("refresh-scale-label page=%1 scale=%2 basis=%3 unique=%4 old=%5 new=%6")
                                    .arg(pageIndex)
                                    .arg(feetPerPdfPoint, 0, 'g', 16)
                                    .arg(scaleContext.basis, uniqueName, oldContents, updatedContents));
                changed = true;
            }
        }
    }
    return changed;
}
} // namespace

RedbeamScopeStore::RedbeamScopeStore(QObject *parent)
    : QObject(parent)
{
}

QList<RedbeamScopeDefinition> RedbeamScopeStore::scopes() const
{
    return m_scopes;
}

QString RedbeamScopeStore::documentPath() const
{
    return m_documentPath;
}

RedbeamProjectSession *RedbeamScopeStore::projectSession() const
{
    return m_projectSession;
}

void RedbeamScopeStore::attachProjectSession(RedbeamProjectSession *session)
{
    if (m_projectSession == session) {
        return;
    }
    if (m_projectSession) {
        disconnect(m_projectSession, nullptr, this, nullptr);
    }
    m_projectSession = session;
    if (m_projectSession) {
        connect(m_projectSession, &RedbeamProjectSession::projectChanged, this, [this](const QString &entityType, const QString &) {
            if ((entityType == QLatin1String("scope") || entityType == QLatin1String("change_set")) && !m_loadingProject) {
                loadProjectScopes();
                Q_EMIT scopesChanged();
            }
        });
        connect(m_projectSession, &RedbeamProjectSession::activeEstimateChanged, this, [this] {
            if (!m_loadingProject) {
                loadProjectScopes();
                Q_EMIT scopesChanged();
            }
        });
    }
    load();
    Q_EMIT scopesChanged();
}

void RedbeamScopeStore::setDocumentPath(const QString &documentPath)
{
    if (m_documentPath == documentPath) {
        return;
    }
    m_documentPath = documentPath;
    load();
    Q_EMIT scopesChanged();
}

RedbeamScopeDefinition RedbeamScopeStore::addScope(const QString &label, const QString &type)
{
    RedbeamScopeDefinition scope;
    scope.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    scope.label = label.trimmed();
    scope.type = redbeamCanonicalProductType(type);
    scope.parameters = defaultParametersForType(scope.type);
    scope.parameters[QStringLiteral("scopeColor")] = redbeamDistinctScopeColor(m_scopes).name(QColor::HexRgb);
    if (m_projectSession) {
        const RedbeamCommandResult created = m_projectSession->commands()->execute(
            {RedbeamCommandType::CreateScope,
             {{QStringLiteral("id"), scope.id},
               {QStringLiteral("estimateId"), m_projectSession->activeEstimateId()},
               {QStringLiteral("label"), scope.label},
              {QStringLiteral("scopeType"), projectScopeType(scope.type)},
              {QStringLiteral("color"), scope.parameters.value(QStringLiteral("scopeColor")).toString()},
              {QStringLiteral("specifications"), scope.parameters}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("scope-panel"),
             {}});
        if (!created.ok) {
            return {};
        }
        loadProjectScopes();
    } else {
        m_scopes.append(scope);
        save();
    }
    Q_EMIT scopesChanged();
    return scope;
}

bool RedbeamScopeStore::updateScope(const RedbeamScopeDefinition &scope)
{
    if (m_projectSession) {
        const RedbeamCommandResult updated = m_projectSession->commands()->execute(
            {RedbeamCommandType::UpdateScopeSpecifications,
             {{QStringLiteral("scopeId"), scope.id},
              {QStringLiteral("label"), scope.label},
              {QStringLiteral("scopeType"), projectScopeType(scope.type)},
              {QStringLiteral("color"), scope.parameters.value(QStringLiteral("scopeColor")).toString()},
              {QStringLiteral("specifications"), scope.parameters}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("scope-panel"),
             {}});
        if (updated.ok) {
            loadProjectScopes();
            Q_EMIT scopesChanged();
        }
        return updated.ok;
    }
    for (RedbeamScopeDefinition &current : m_scopes) {
        if (current.id == scope.id) {
            current = scope;
            save();
            Q_EMIT scopesChanged();
            return true;
        }
    }
    return false;
}

bool RedbeamScopeStore::removeScope(const QString &scopeId)
{
    if (m_projectSession) {
        const RedbeamCommandResult archived = m_projectSession->commands()->execute(
            {RedbeamCommandType::ArchiveScope,
             {{QStringLiteral("scopeId"), scopeId}, {QStringLiteral("archived"), true}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("scope-panel"),
             {}});
        if (archived.ok) {
            loadProjectScopes();
            Q_EMIT scopesChanged();
        }
        return archived.ok;
    }
    for (qsizetype i = 0; i < m_scopes.size(); ++i) {
        if (m_scopes.at(i).id == scopeId) {
            m_scopes.removeAt(i);
            save();
            Q_EMIT scopesChanged();
            return true;
        }
    }
    return false;
}

RedbeamScopeDefinition RedbeamScopeStore::scopeById(const QString &scopeId) const
{
    for (const RedbeamScopeDefinition &scope : m_scopes) {
        if (scope.id == scopeId) {
            return scope;
        }
    }
    return {};
}

void RedbeamScopeStore::setScopes(const QList<RedbeamScopeDefinition> &scopes)
{
    if (m_projectSession) {
        if (!m_scopes.isEmpty() && !scopes.isEmpty()) {
            const bool equivalent = redbeamScopeSnapshot(m_scopes) == redbeamScopeSnapshot(scopes);
            m_projectSession->recordLegacyImportReport(
                m_projectSession->documentIdForPath(m_documentPath),
                QStringLiteral("embedded-v3-scopes"),
                redbeamScopeSnapshotFingerprint(scopes),
                equivalent ? QStringLiteral("ignored") : QStringLiteral("conflict"),
                {{QStringLiteral("summary"),
                  equivalent ? QStringLiteral("Embedded v3 scopes match project.db and were ignored by precedence.")
                             : QStringLiteral("Embedded v3 scopes differ from project.db. Project scopes were kept and the embedded source was staged for review.")},
                 {QStringLiteral("projectScopeCount"), m_scopes.size()},
                 {QStringLiteral("legacyScopeCount"), scopes.size()}});
            Q_EMIT scopesChanged();
            return;
        }
        for (const RedbeamScopeDefinition &scope : scopes) {
            bool exists = false;
            for (const RedbeamScopeDefinition &current : std::as_const(m_scopes)) {
                if (current.id == scope.id || (current.label.compare(scope.label, Qt::CaseInsensitive) == 0
                                               && projectScopeType(current.type) == projectScopeType(scope.type)
                                               && current.parameters == scope.parameters)) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                m_projectSession->commands()->execute(
                    {RedbeamCommandType::CreateScope,
                     {{QStringLiteral("id"), scope.id},
                      {QStringLiteral("label"), scope.label},
                      {QStringLiteral("scopeType"), projectScopeType(scope.type)},
                      {QStringLiteral("color"), scope.parameters.value(QStringLiteral("scopeColor")).toString()},
                      {QStringLiteral("specifications"), scope.parameters}},
                     RedbeamCommandOrigin::Import,
                     QStringLiteral("legacy-payload"),
                     {}});
            }
        }
        loadProjectScopes();
        if (!scopes.isEmpty()) {
            m_projectSession->recordLegacyImportReport(
                m_projectSession->documentIdForPath(m_documentPath),
                QStringLiteral("embedded-v3-scopes"),
                redbeamScopeSnapshotFingerprint(scopes),
                QStringLiteral("imported"),
                {{QStringLiteral("summary"), QStringLiteral("Imported embedded v3 scopes because project.db had no project scope state.")},
                 {QStringLiteral("legacyScopeCount"), scopes.size()}});
        }
        Q_EMIT scopesChanged();
        return;
    }
    m_scopes = scopes;
    save();
    Q_EMIT scopesChanged();
}

void RedbeamScopeStore::load()
{
    if (m_projectSession) {
        loadProjectScopes();
        return;
    }
    m_scopes = loadLegacyScopes();
}

void RedbeamScopeStore::importLegacySettingsScopesAfterEmbedded()
{
    if (!m_projectSession) return;
    loadProjectScopes();
    const QList<RedbeamScopeDefinition> legacyScopes = loadLegacyScopes();
    if (legacyScopes.isEmpty()) return;
    if (!m_scopes.isEmpty()) {
        const bool equivalent = redbeamScopeSnapshot(m_scopes) == redbeamScopeSnapshot(legacyScopes);
        m_projectSession->recordLegacyImportReport(
            m_projectSession->documentIdForPath(m_documentPath),
            QStringLiteral("qsettings-scopes"),
            redbeamScopeSnapshotFingerprint(legacyScopes),
            equivalent ? QStringLiteral("ignored") : QStringLiteral("conflict"),
            {{QStringLiteral("summary"),
              equivalent ? QStringLiteral("QSettings scopes match project.db and were ignored by precedence.")
                         : QStringLiteral("QSettings scopes differ from higher-precedence project or embedded data. Higher-precedence scopes were kept.")},
             {QStringLiteral("projectScopeCount"), m_scopes.size()},
             {QStringLiteral("legacyScopeCount"), legacyScopes.size()}});
        return;
    }
    bool imported = false;
    for (const RedbeamScopeDefinition &legacy : legacyScopes) {
        const RedbeamCommandResult result = m_projectSession->commands()->execute(
            {RedbeamCommandType::CreateScope,
             {{QStringLiteral("id"), legacy.id},
              {QStringLiteral("label"), legacy.label},
              {QStringLiteral("scopeType"), projectScopeType(legacy.type)},
              {QStringLiteral("color"), legacy.parameters.value(QStringLiteral("scopeColor")).toString()},
              {QStringLiteral("specifications"), legacy.parameters}},
             RedbeamCommandOrigin::Import,
             QStringLiteral("legacy-settings"),
             {}});
        imported = imported || result.ok;
    }
    if (imported) {
        loadProjectScopes();
        m_projectSession->recordLegacyImportReport(
            m_projectSession->documentIdForPath(m_documentPath),
            QStringLiteral("qsettings-scopes"),
            redbeamScopeSnapshotFingerprint(legacyScopes),
            QStringLiteral("imported"),
            {{QStringLiteral("summary"), QStringLiteral("Imported QSettings scopes because project.db and the embedded v3 payload had no scope state.")},
             {QStringLiteral("legacyScopeCount"), legacyScopes.size()}});
    }
}

QList<RedbeamScopeDefinition> RedbeamScopeStore::loadLegacyScopes() const
{
    QList<RedbeamScopeDefinition> scopes;
    QSettings settings;
    QByteArray raw = settings.value(settingsKey()).toByteArray();
    if (raw.isEmpty()) {
        const QString recoveryKey = contentRecoverySettingsKey(m_documentPath, QStringLiteral("scopes"));
        if (!recoveryKey.isEmpty()) {
            raw = settings.value(recoveryKey).toByteArray();
            if (!raw.isEmpty()) {
                // Migrate a move/rename recovery back to the current path key.
                settings.setValue(settingsKey(), raw);
            }
        }
    }
    const QJsonArray array = QJsonDocument::fromJson(raw).array();
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        RedbeamScopeDefinition scope;
        scope.id = object.value(QStringLiteral("id")).toString();
        scope.label = object.value(QStringLiteral("label")).toString();
        scope.type = redbeamCanonicalProductType(object.value(QStringLiteral("type")).toString());
        scope.parameters = defaultParametersForType(scope.type);
        const QJsonObject savedParameters = object.value(QStringLiteral("parameters")).toObject();
        for (auto it = savedParameters.begin(); it != savedParameters.end(); ++it) {
            scope.parameters[it.key()] = it.value();
        }
        if (savedParameters.contains(QStringLiteral("profileSize"))) {
            const QString legacyProfileSize = savedParameters.value(QStringLiteral("profileSize")).toString().trimmed();
            const QStringList legacyParts = legacyProfileSize.split(QRegularExpression(QStringLiteral("\\s*[xX×]\\s*")), Qt::SkipEmptyParts);
            const QString legacyWidth = legacyParts.value(0, legacyProfileSize);
            const QString legacyHeight = legacyParts.value(1, legacyProfileSize);
            if (scope.parameters.value(QStringLiteral("profileWidthInches")).toString().isEmpty()) {
                scope.parameters[QStringLiteral("profileWidthInches")] = legacyWidth;
            }
            if (scope.parameters.value(QStringLiteral("profileHeightInches")).toString().isEmpty()) {
                scope.parameters[QStringLiteral("profileHeightInches")] = legacyHeight;
            }
        }
        if (!scope.id.isEmpty() && !scope.label.isEmpty() && !scope.type.isEmpty()) {
            if (scope.parameters.value(QStringLiteral("scopeColor")).toString().trimmed().isEmpty()) {
                scope.parameters[QStringLiteral("scopeColor")] = redbeamDistinctScopeColor(scopes).name(QColor::HexRgb);
            }
            scopes.append(scope);
        }
    }
    return scopes;
}

void RedbeamScopeStore::loadProjectScopes()
{
    if (!m_projectSession || m_loadingProject) {
        return;
    }
    m_loadingProject = true;
    const RedbeamQueryResult result = m_projectSession->queries()->execute({RedbeamQueryType::Scopes, {}});
    if (result.ok) {
        QList<RedbeamScopeDefinition> scopes;
        const QJsonArray array = result.data.value(QStringLiteral("scopes")).toArray();
        for (const QJsonValue &value : array) {
            const QJsonObject object = value.toObject();
            RedbeamScopeDefinition scope;
            scope.id = object.value(QStringLiteral("id")).toString();
            scope.label = object.value(QStringLiteral("label")).toString();
            const QString type = object.value(QStringLiteral("scopeType")).toString();
            if (type == QLatin1String("baffle_cassette")) scope.type = QStringLiteral("Baffle Cassette");
            else if (type == QLatin1String("panels")) scope.type = QStringLiteral("Panels");
            else if (type == QLatin1String("planks")) scope.type = QStringLiteral("Planks");
            else if (type == QLatin1String("custom_assembly")) scope.type = QStringLiteral("Custom Assembly");
            else scope.type = QStringLiteral("Baffle");
            scope.parameters = defaultParametersForType(scope.type);
            const QJsonObject specifications = object.value(QStringLiteral("specifications")).toObject();
            for (auto iterator = specifications.begin(); iterator != specifications.end(); ++iterator) {
                scope.parameters.insert(iterator.key(), iterator.value());
            }
            // The project row's colour column is authoritative -- it is what CreateScope and
            // UpdateScopeSpecifications write, and what the project UI renders swatches from.
            // Seeding parameters from the type defaults above always populates a scopeColor, so
            // testing that for emptiness never falls through, and a scope whose specifications
            // predate the scopeColor key would silently render in the default blue while the
            // project listed its real colour.
            const QString projectColor = object.value(QStringLiteral("color")).toString().trimmed();
            const QString specificationColor = specifications.value(QStringLiteral("scopeColor")).toString().trimmed();
            const QString resolvedColor = !projectColor.isEmpty() ? projectColor
                : !specificationColor.isEmpty()                   ? specificationColor
                                                                  : QStringLiteral("#4C8DFF");
            scope.parameters.insert(QStringLiteral("scopeColor"), resolvedColor);
            scopes.append(scope);
        }
        m_scopes = scopes;
    }
    m_loadingProject = false;
}

QString RedbeamScopeStore::projectScopeType(const QString &type)
{
    const QString normalized = type.trimmed().toLower();
    if (normalized == QLatin1String("baffle cassette") || normalized == QLatin1String("baffle_cassette")) return QStringLiteral("baffle_cassette");
    if (normalized == QLatin1String("panel") || normalized == QLatin1String("panels")) return QStringLiteral("panels");
    if (normalized == QLatin1String("plank") || normalized == QLatin1String("planks")) return QStringLiteral("planks");
    if (normalized == QLatin1String("custom") || normalized == QLatin1String("custom assembly") || normalized == QLatin1String("custom_assembly")) {
        return QStringLiteral("custom_assembly");
    }
    return QStringLiteral("baffle");
}

void RedbeamScopeStore::save() const
{
    if (m_projectSession) {
        return;
    }
    QJsonArray array;
    for (const RedbeamScopeDefinition &scope : m_scopes) {
        QJsonObject object;
        object[QStringLiteral("id")] = scope.id;
        object[QStringLiteral("label")] = scope.label;
        object[QStringLiteral("type")] = scope.type;
        object[QStringLiteral("parameters")] = scope.parameters;
        array.append(object);
    }
    QSettings settings;
    const QByteArray data = QJsonDocument(array).toJson(QJsonDocument::Compact);
    settings.setValue(settingsKey(), data);
    const QString recoveryKey = contentRecoverySettingsKey(m_documentPath, QStringLiteral("scopes"));
    if (!recoveryKey.isEmpty()) {
        settings.setValue(recoveryKey, data);
    }
}

QString RedbeamScopeStore::settingsKey() const
{
    return QStringLiteral("Redbeam/ScopeSidebar/%1/scopes").arg(documentScopeFingerprint(m_documentPath));
}

QJsonObject RedbeamScopeStore::defaultParametersForType(const QString &type)
{
    return redbeamDefaultScopeParametersForType(type);
}

RedbeamScopePanel::RedbeamScopePanel(RedbeamScopeStore *store, Okular::Document *document, PageView *pageView, PageViewAnnotator *annotator, QWidget *parent, bool detachedView)
    : QWidget(parent)
    , m_store(store)
    , m_document(document)
    , m_pageView(pageView)
    , m_annotator(annotator)
    , m_detachedView(detachedView)
{
    if (m_pageView && !m_detachedView) {
        m_pageView->setProperty("redbeamScopePanel", QVariant::fromValue(static_cast<QObject *>(this)));
    }

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_headerWidget = new QWidget(this);
    auto *headerLayout = new QVBoxLayout(m_headerWidget);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(4);

    auto *titleRow = new QHBoxLayout();
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(4);
    auto *title = new QLabel(i18n("Scope Details"), this);
    title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    titleRow->addWidget(title);
    titleRow->addStretch();
    if (!m_detachedView) {
        m_popOutButton = new QToolButton(this);
        m_popOutButton->setText(i18n("Pop Out"));
        m_popOutButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_popOutButton->setIcon(RedbeamIcons::icon(QStringLiteral("window-new")));
        m_popOutButton->setAutoRaise(true);
        m_popOutButton->setProperty("redbeamButton", true);
        m_popOutButton->setToolTip(i18n("Open the active scope configuration and quantities in a detached window."));
        connect(m_popOutButton, &QToolButton::clicked, this, &RedbeamScopePanel::popOut);
        titleRow->addWidget(m_popOutButton);
    }
    headerLayout->addLayout(titleRow);

    auto *activeHeader = new QWidget(m_headerWidget);
    activeHeader->setObjectName(QStringLiteral("redbeamActiveScopeHeader"));
    activeHeader->setStyleSheet(QStringLiteral("QWidget#redbeamActiveScopeHeader { border: 1px solid palette(mid); border-radius: 6px; padding: 4px; }"));
    auto *activeHeaderLayout = new QHBoxLayout(activeHeader);
    activeHeaderLayout->setContentsMargins(6, 5, 6, 5);
    activeHeaderLayout->setSpacing(6);
    m_activeScopeSwatch = new QLabel(activeHeader);
    m_activeScopeSwatch->setFixedSize(14, 14);
    m_activeScopeSwatch->setStyleSheet(QStringLiteral("border: 1px solid palette(mid); border-radius: 7px; background: transparent;"));
    activeHeaderLayout->addWidget(m_activeScopeSwatch, 0, Qt::AlignTop);
    auto *activeTextLayout = new QVBoxLayout();
    activeTextLayout->setContentsMargins(0, 0, 0, 0);
    activeTextLayout->setSpacing(1);
    m_activeScopeTitleLabel = new QLabel(activeHeader);
    m_activeScopeTitleLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
    m_activeScopeTitleLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    activeTextLayout->addWidget(m_activeScopeTitleLabel);
    m_activeScopeMetaLabel = new QLabel(activeHeader);
    m_activeScopeMetaLabel->setWordWrap(true);
    m_activeScopeMetaLabel->setStyleSheet(QStringLiteral("font-size: 10px; color: palette(mid);"));
    m_activeScopeMetaLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    activeTextLayout->addWidget(m_activeScopeMetaLabel);
    activeHeaderLayout->addLayout(activeTextLayout, 1);
    headerLayout->addWidget(activeHeader);
    layout->addWidget(m_headerWidget);

    m_scopeStack = new QStackedWidget(this);
    m_scopeStack->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    layout->addWidget(m_scopeStack, 1);

    connect(m_store, &RedbeamScopeStore::scopesChanged, this, &RedbeamScopePanel::refreshScopeViews);
    updateNoActiveScopeHeader();
    rebuildToolBox();
}

void RedbeamScopePanel::beginDocumentContextHydration(const QString &documentPath, const QString &reason)
{
    const int generation = ++m_documentContextHydrationGeneration;
    m_documentContextHydrated = false;
    m_documentContextHydrationPath = documentPath;
    m_documentContextRestoreStartedGeneration = 0;
    m_documentContextRestoreCompletedGeneration = 0;
    m_documentContextRestoreCompletedPath.clear();
    m_documentCalibrationModelHydrated = false;
    m_documentCalibrationModelGeneration = 0;
    m_documentCalibrationModelPath = documentPath;
    m_documentCalibrationPayload = QJsonObject();
    m_hasCapturedEmbeddedPayload = false;
    m_capturedEmbeddedPayloadGeneration = 0;
    m_capturedEmbeddedPayload = QJsonObject();
    m_capturedEmbeddedPageCalibrations = QJsonObject();
    m_initializingDocumentContext = true;
    redbeamScopeLog(QStringLiteral("restore-context-invalidated gen=%1 completedGen=%2 restoreComplete=false reason=%3 doc=%4")
                        .arg(generation)
                        .arg(m_documentContextRestoreCompletedGeneration)
                        .arg(reason, documentPath));
}

void RedbeamScopePanel::setWorkspacePresentation(bool enabled)
{
    if (m_workspacePresentation == enabled) {
        return;
    }
    m_workspacePresentation = enabled;
    if (auto *rootLayout = qobject_cast<QVBoxLayout *>(layout())) {
        rootLayout->setContentsMargins(enabled ? 0 : 6, enabled ? 0 : 6, enabled ? 0 : 6, enabled ? 0 : 6);
        rootLayout->setSpacing(enabled ? 0 : 6);
    }
    if (m_headerWidget) {
        m_headerWidget->setVisible(!enabled);
    }
    if (m_popOutButton) {
        m_popOutButton->setVisible(!enabled);
    }
    rebuildToolBox();
}

void RedbeamScopePanel::setDocumentPath(const QString &documentPath)
{
    const int generation = ++m_documentContextHydrationGeneration;
    const int pageNumber = (m_document && m_document->pages() > 0) ? static_cast<int>(m_document->currentPage()) : 0;
    const double scaleBeforeRestore = redbeamCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber);

    m_documentContextHydrated = false;
    m_documentContextHydrationPath = documentPath;
    m_documentContextRestoreStartedGeneration = generation;
    m_documentContextRestoreCompletedGeneration = 0;
    m_documentContextRestoreCompletedPath.clear();
    m_documentCalibrationModelHydrated = false;
    m_documentCalibrationModelGeneration = 0;
    m_documentCalibrationModelPath = documentPath;
    m_documentCalibrationPayload = QJsonObject();
    m_hasCapturedEmbeddedPayload = false;
    m_capturedEmbeddedPayloadGeneration = 0;
    m_capturedEmbeddedPayload = QJsonObject();
    m_capturedEmbeddedPageCalibrations = QJsonObject();
    m_initializingDocumentContext = true;
    m_suspendingManagedAnnotationRefresh = false;
    m_areaChildAnnotationNames.clear();
    m_layoutFailureMessages.clear();
    m_lastPersistDiagnostic.clear();
    m_lastKnownManagedAnnotationCount = 0;

    redbeamScopeLog(QStringLiteral("restore-context-begin gen=%1 restoreStartedGen=%2 restoreComplete=false page=%3 scaleBefore=%4 doc=%5")
                        .arg(generation)
                        .arg(m_documentContextRestoreStartedGeneration)
                        .arg(pageNumber)
                        .arg(scaleBeforeRestore, 0, 'g', 16)
                        .arg(documentPath));

    captureEmbeddedPayloadForDocumentContext(documentPath, generation);

    if (m_store) {
        m_store->setDocumentPath(documentPath);
        redbeamScopeLog(QStringLiteral("restore-context-store-loaded gen=%1 scopes=%2 doc=%3").arg(generation).arg(m_store->scopes().count()).arg(documentPath));
    }

    QTimer::singleShot(0, this, [this, documentPath, generation, pageNumber]() {
        if (generation != m_documentContextHydrationGeneration || documentPath != m_documentContextHydrationPath) {
            return;
        }
        restoreManagedAnnotations();
        m_initializingDocumentContext = false;
        m_documentContextRestoreCompletedGeneration = generation;
        m_documentContextRestoreCompletedPath = documentPath;
        m_documentContextHydrated = true;
        const double scaleAfterRestore = redbeamCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber);
        redbeamScopeLog(QStringLiteral("restore-context-complete gen=%1 restoreStartedGen=%2 restoreCompletedGen=%3 restoreComplete=true page=%4 scaleAfter=%5 scopes=%6 doc=%7")
                            .arg(generation)
                            .arg(m_documentContextRestoreStartedGeneration)
                            .arg(m_documentContextRestoreCompletedGeneration)
                            .arg(pageNumber)
                            .arg(scaleAfterRestore, 0, 'g', 16)
                            .arg(m_store ? m_store->scopes().count() : 0)
                            .arg(documentPath));
        Q_EMIT documentContextHydrated(documentPath, generation);
        refreshScopeViews();
    });
}

bool RedbeamScopePanel::isDocumentContextHydrated(const QString &documentPath, QString *reason) const
{
    if (m_documentContextHydrationPath != documentPath) {
        if (reason) {
            *reason = QStringLiteral("document-context-mismatch expected=%1 actual=%2")
                          .arg(m_documentContextHydrationPath, documentPath);
        }
        return false;
    }
    if (!m_documentContextHydrated || m_initializingDocumentContext || !hasCompletedDocumentContextRestore(documentPath, m_documentContextHydrationGeneration)) {
        if (reason) {
            *reason = QStringLiteral("redbeam-restore-pending");
        }
        return false;
    }
    if (m_restoringManagedAnnotations) {
        if (reason) {
            *reason = QStringLiteral("redbeam-restore");
        }
        return false;
    }
    if (m_syncingEmbeddedPayload) {
        if (reason) {
            *reason = QStringLiteral("redbeam-payload-sync");
        }
        return false;
    }
    if (!isDocumentCalibrationModelHydrated()) {
        if (reason) {
            *reason = QStringLiteral("document-calibration-model-not-hydrated");
        }
        return false;
    }
    if (reason) {
        reason->clear();
    }
    return true;
}

bool RedbeamScopePanel::hasCompletedDocumentContextRestore(const QString &documentPath, int generation) const
{
    return generation > 0 && m_documentContextRestoreCompletedGeneration == generation && m_documentContextRestoreCompletedPath == documentPath;
}

QString RedbeamScopePanel::documentContextHydrationPath() const
{
    return m_documentContextHydrationPath;
}

int RedbeamScopePanel::documentContextHydrationGeneration() const
{
    return m_documentContextHydrationGeneration;
}

int RedbeamScopePanel::documentContextRestoreCompletedGeneration() const
{
    return m_documentContextRestoreCompletedGeneration;
}

void RedbeamScopePanel::captureEmbeddedPayloadForDocumentContext(const QString &documentPath, int generation)
{
    m_hasCapturedEmbeddedPayload = false;
    m_capturedEmbeddedPayloadGeneration = generation;
    m_capturedEmbeddedPayload = QJsonObject();
    m_capturedEmbeddedPageCalibrations = QJsonObject();

    const QString payloadText = redbeamEmbeddedPayloadText(m_document);
    if (payloadText.isEmpty()) {
        redbeamScopeLog(QStringLiteral("restore-context-captured-payload gen=%1 embedded=false pageValues={} doc=%2").arg(generation).arg(documentPath));
        return;
    }

    m_capturedEmbeddedPayload = redbeamDecodePayload(payloadText);
    m_hasCapturedEmbeddedPayload = !m_capturedEmbeddedPayload.isEmpty();
    QString calibrationField;
    m_capturedEmbeddedPageCalibrations = redbeamCalibrationPayloadFromProjectPayload(m_capturedEmbeddedPayload, &calibrationField);
    redbeamScopeLog(QStringLiteral("restore-context-captured-payload gen=%1 embedded=true decoded=%2 calibrationField=%3 pageValues=%4 doc=%5")
                        .arg(generation)
                        .arg(m_hasCapturedEmbeddedPayload ? QStringLiteral("true") : QStringLiteral("false"),
                             calibrationField.isEmpty() ? QStringLiteral("none") : calibrationField,
                             redbeamCalibrationPayloadSummary(m_capturedEmbeddedPageCalibrations),
                             documentPath));
}

bool RedbeamScopePanel::payloadPersistenceBlocked(QString *reason) const
{
    const QString documentPath = m_store ? m_store->documentPath() : QString();
    const auto block = [reason](const QString &value) {
        if (reason) {
            *reason = value;
        }
        return true;
    };

    if (!m_store || !m_document) {
        return block(QStringLiteral("missing-dependency"));
    }
    if (m_document->pages() == 0) {
        return block(QStringLiteral("document-pages-not-loaded"));
    }
    if (m_initializingDocumentContext) {
        return block(QStringLiteral("redbeam-restore-pending"));
    }
    if (m_restoringManagedAnnotations) {
        return block(QStringLiteral("redbeam-restore"));
    }
    if (m_syncingEmbeddedPayload) {
        return block(QStringLiteral("redbeam-payload-sync"));
    }
    if (m_suspendingManagedAnnotationRefresh) {
        return block(QStringLiteral("redbeam-native-save"));
    }
    if (m_documentContextHydrationPath != documentPath || !m_documentContextHydrated || !hasCompletedDocumentContextRestore(documentPath, m_documentContextHydrationGeneration)) {
        return block(QStringLiteral("redbeam-restore-pending %1").arg(documentCalibrationModelDiagnostic()));
    }
    if (!isDocumentCalibrationModelHydrated()) {
        return block(QStringLiteral("document-calibration-model-not-hydrated %1").arg(documentCalibrationModelDiagnostic()));
    }

    if (reason) {
        reason->clear();
    }
    return false;
}

void RedbeamScopePanel::setDocumentCalibrationModel(const QJsonObject &pageCalibrations, const QString &source)
{
    m_documentCalibrationPayload = pageCalibrations;
    m_documentCalibrationModelPath = m_store ? m_store->documentPath() : m_documentContextHydrationPath;
    m_documentCalibrationModelGeneration = m_documentContextHydrationGeneration;
    m_documentCalibrationModelHydrated = true;
    redbeamScopeLog(QStringLiteral("document-calibration-model-set gen=%1 source=%2 pageValues=%3 doc=%4")
                        .arg(m_documentCalibrationModelGeneration)
                        .arg(source, redbeamCompactJsonObject(m_documentCalibrationPayload), m_documentCalibrationModelPath));
}

bool RedbeamScopePanel::isDocumentCalibrationModelHydrated() const
{
    return m_store && m_documentCalibrationModelHydrated && m_documentCalibrationModelPath == m_store->documentPath() && m_documentCalibrationModelGeneration == m_documentContextHydrationGeneration;
}

QString RedbeamScopePanel::documentCalibrationModelDiagnostic() const
{
    return QStringLiteral("hydrated=%1 modelGen=%2 contextGen=%3 modelDoc=%4 activeDoc=%5")
        .arg(m_documentCalibrationModelHydrated ? QStringLiteral("true") : QStringLiteral("false"))
        .arg(m_documentCalibrationModelGeneration)
        .arg(m_documentContextHydrationGeneration)
        .arg(m_documentCalibrationModelPath, m_store ? m_store->documentPath() : QString());
}

void RedbeamScopePanel::setPageCalibrationFeetPerPdfPoint(int pageNumber, double value, const QString &reason)
{
    if (!m_store || pageNumber < 0 || value <= 0.0 || !std::isfinite(value)) {
        return;
    }
    redbeamSetCalibrationFeetPerPdfPoint(m_document, m_store->documentPath(), pageNumber, value, reason);
    if (!isDocumentCalibrationModelHydrated()) {
        redbeamScopeLog(QStringLiteral("document-calibration-model-update-skip reason=%1 page=%2 value=%3 %4")
                            .arg(reason)
                            .arg(pageNumber)
                            .arg(value, 0, 'g', 16)
                            .arg(documentCalibrationModelDiagnostic()));
        return;
    }
    m_documentCalibrationPayload[QString::number(pageNumber)] = value;
    redbeamScopeLog(QStringLiteral("document-calibration-model-update reason=%1 page=%2 value=%3 pageValues=%4 doc=%5")
                        .arg(reason)
                        .arg(pageNumber)
                        .arg(value, 0, 'g', 16)
                        .arg(redbeamCompactJsonObject(m_documentCalibrationPayload), m_store->documentPath()));
}

void RedbeamScopePanel::syncPageCalibrationFromRuntime(int pageNumber, const QString &reason)
{
    if (!m_store || !isDocumentCalibrationModelHydrated() || pageNumber < 0) {
        return;
    }
    const double value = redbeamCalibrationFeetPerPdfPoint(m_document, m_store->documentPath(), pageNumber);
    if (value > 0.0) {
        setPageCalibrationFeetPerPdfPoint(pageNumber, value, reason);
    }
}

QString RedbeamScopePanel::activeScopeId() const
{
    return m_activeScopeId;
}

QStringList RedbeamScopePanel::missingRequiredSpecifications(const QString &scopeId) const
{
    if (!m_store) {
        return {};
    }
    const RedbeamScopeDefinition scope = m_store->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        return {};
    }
    return redbeamMissingRequiredLayoutFields(scope);
}

QJsonObject RedbeamScopePanel::scopeCalculationStatus(const QString &scopeId) const
{
    QJsonObject status;
    status[QStringLiteral("scopeId")] = scopeId;
    status[QStringLiteral("available")] = false;
    status[QStringLiteral("complete")] = false;
    status[QStringLiteral("hasMarkedPages")] = false;
    status[QStringLiteral("readyPages")] = 0;
    status[QStringLiteral("totalPages")] = 0;
    status[QStringLiteral("pages")] = QJsonArray();

    if (!m_store || !m_document) {
        status[QStringLiteral("message")] = i18n("Open a document before calculating this scope.");
        return status;
    }

    const RedbeamScopeDefinition scope = m_store->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        status[QStringLiteral("message")] = i18n("Scope was not found.");
        return status;
    }

    if (redbeamIsCustomAssemblyScope(scope.type)) {
        status[QStringLiteral("available")] = true;
        status[QStringLiteral("manualCalculation")] = true;
        status[QStringLiteral("message")] = i18n("Custom Assembly scopes are quantified manually; REDBEAM does not machine-calculate them.");
        return status;
    }

    const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, m_store->documentPath());
    status[QStringLiteral("available")] = true;
    status[QStringLiteral("complete")] = calculation.isComplete();
    status[QStringLiteral("hasMarkedPages")] = calculation.hasAreaPages();
    status[QStringLiteral("readyPages")] = calculation.readyPageCount();
    status[QStringLiteral("totalPages")] = calculation.areaPages.size();
    status[QStringLiteral("message")] = redbeamLayoutCoverageText(m_document, calculation, !calculation.isComplete());

    QSet<int> readyPages;
    for (const RedbeamComputedLayout &layout : calculation.layouts) {
        readyPages.insert(layout.page);
    }
    QJsonArray pageStatuses;
    for (int pageIndex : calculation.areaPages) {
        QJsonObject pageStatus;
        const bool ready = readyPages.contains(pageIndex);
        pageStatus[QStringLiteral("pageIndex")] = pageIndex;
        pageStatus[QStringLiteral("pageNumber")] = pageIndex + 1;
        pageStatus[QStringLiteral("pageLabel")] = redbeamPageDisplayLabel(m_document, pageIndex);
        pageStatus[QStringLiteral("status")] = ready ? QStringLiteral("ready") : QStringLiteral("blocked");
        pageStatus[QStringLiteral("blocker")] = ready ? QString() : calculation.pageBlockers.value(pageIndex);
        pageStatuses.append(pageStatus);
    }
    status[QStringLiteral("pages")] = pageStatuses;

    if (calculation.isComplete()) {
        const RedbeamQuantitySummary summary = redbeamQuantitySummaryForLayouts(calculation.layouts);
        const QString productType = calculation.layouts.constFirst().productType;
        const bool isPanels = productType == QStringLiteral("Panels");
        const bool isPlanks = productType == QStringLiteral("Planks");
        const bool isBaffleCassette = productType == QStringLiteral("Baffle Cassette");
        const bool isBaffle = productType == QStringLiteral("Baffle");
        QJsonObject quantities;
        quantities[QStringLiteral("productType")] = productType;
        quantities[QStringLiteral("totalSquareFeet")] = summary.totalSquareFeet;
        quantities[QStringLiteral("primaryStockCount")] = isPanels
            ? summary.panelCount
            : (isPlanks ? summary.plankCount : summary.fullLengthEquivalentBaffles);
        quantities[QStringLiteral("panelCount")] = isPanels ? summary.panelCount : 0;
        quantities[QStringLiteral("baffleStockCount")] = (isBaffle || isBaffleCassette) ? summary.fullLengthEquivalentBaffles : 0;
        quantities[QStringLiteral("plankCount")] = isPlanks ? summary.plankCount : 0;
        quantities[QStringLiteral("trimPieces")] = (isPanels || isPlanks) ? summary.perimeterTrimPieces : 0;
        quantities[QStringLiteral("connectors")] = (isBaffle || isBaffleCassette) ? redbeamRoundUpQuantity(summary.uniqueConnectorCount) : 0;
        quantities[QStringLiteral("endCaps")] = isBaffle ? redbeamRoundUpQuantity(summary.endCapCount) : 0;
        quantities[QStringLiteral("joiners")] = (isBaffle || isBaffleCassette) ? redbeamRoundUpQuantity(summary.joinerCount) : 0;
        status[QStringLiteral("quantities")] = quantities;
    }
    return status;
}

bool RedbeamScopePanel::isAreaTakeoffConversionCandidate(const Okular::Annotation *annotation)
{
    return redbeamNonRedbeamAreaGeometry(annotation);
}

bool RedbeamScopePanel::isManagedAnnotationForPersistence(const Okular::Annotation *annotation)
{
    return isManagedRedbeamAnnotation(annotation);
}

bool RedbeamScopePanel::removeManagedAnnotation(int pageNumber, const QString &uniqueName)
{
    return removeManagedAnnotations({qMakePair(pageNumber, uniqueName)});
}

bool RedbeamScopePanel::removeManagedAnnotations(const QList<QPair<int, QString>> &targets, int *removedCount)
{
    if (removedCount) {
        *removedCount = 0;
    }
    if (!m_document || targets.isEmpty()) {
        return false;
    }

    QList<ScopedAnnotationRef> matches;
    QSet<QString> seenTargets;
    for (const auto &target : targets) {
        const int pageNumber = target.first;
        const QString uniqueName = target.second;
        const QString targetKey = QStringLiteral("%1:%2").arg(pageNumber).arg(uniqueName);
        if (pageNumber < 0 || static_cast<uint>(pageNumber) >= m_document->pages() || uniqueName.isEmpty() || seenTargets.contains(targetKey)) {
            return false;
        }
        seenTargets.insert(targetKey);

        const Okular::Page *page = m_document->page(pageNumber);
        Okular::Annotation *match = nullptr;
        int matchCount = 0;
        if (page) {
            for (Okular::Annotation *annotation : page->annotations()) {
                if (annotation && annotation->uniqueName() == uniqueName) {
                    ++matchCount;
                    match = annotation;
                }
            }
        }
        if (matchCount != 1 || !match || !isManagedRedbeamAnnotation(match) || !m_document->canRemovePageAnnotation(match)) {
            return false;
        }
        matches.append({pageNumber, match});
    }

    const bool wasSuspendingManagedAnnotationRefresh = m_suspendingManagedAnnotationRefresh;
    m_suspendingManagedAnnotationRefresh = true;
    for (const ScopedAnnotationRef &match : std::as_const(matches)) {
        m_document->removePageAnnotation(match.page, match.annotation);
    }

    for (const auto &target : targets) {
        const Okular::Page *page = m_document->page(target.first);
        if (!page) {
            m_suspendingManagedAnnotationRefresh = wasSuspendingManagedAnnotationRefresh;
            return false;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (annotation && annotation->uniqueName() == target.second) {
                m_suspendingManagedAnnotationRefresh = wasSuspendingManagedAnnotationRefresh;
                return false;
            }
        }
    }

    updateAreaChildBindingsAndCascadeDeletes(true);

    int remainingManagedAnnotations = 0;
    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (isManagedRedbeamAnnotation(annotation)) {
                ++remainingManagedAnnotations;
            }
        }
    }
    m_lastKnownManagedAnnotationCount = remainingManagedAnnotations;
    m_suspendingManagedAnnotationRefresh = wasSuspendingManagedAnnotationRefresh;
    if (removedCount) {
        *removedCount = matches.count();
    }
    if (!wasSuspendingManagedAnnotationRefresh) {
        refreshScopeViews();
    }
    return true;
}

QString RedbeamScopePanel::areaTakeoffConversionUnavailableReason(const Okular::Annotation *annotation) const
{
    if (!annotation) {
        return i18n("No annotation selected.");
    }
    if (annotation->uniqueName().startsWith(QStringLiteral("redbeam-"))) {
        return i18n("This annotation is already managed by Redbeam.");
    }
    if (!redbeamNonRedbeamAreaGeometry(annotation)) {
        return i18n("This annotation does not have closed area geometry.");
    }
    if (!m_document || !m_store) {
        return i18n("Redbeam scope data is not available.");
    }
    if (!m_document->isAllowed(Okular::AllowNotes)) {
        return i18n("Annotations are disabled for this document.");
    }
    if (m_activeScopeId.isEmpty()) {
        return i18n("No active Redbeam scope.");
    }
    if (m_store->scopeById(m_activeScopeId).id.isEmpty()) {
        return i18n("The active Redbeam scope no longer exists.");
    }
    return QString();
}

bool RedbeamScopePanel::addAnnotationToActiveScopeAsAreaTakeoff(const Okular::Annotation *annotation, int pageNumber, QString *failureReason)
{
    const auto fail = [failureReason](const QString &reason) {
        if (failureReason) {
            *failureReason = reason;
        }
        return false;
    };

    const QString unavailableReason = areaTakeoffConversionUnavailableReason(annotation);
    if (!unavailableReason.isEmpty()) {
        return fail(unavailableReason);
    }
    if (pageNumber < 0 || !m_document || static_cast<uint>(pageNumber) >= m_document->pages()) {
        return fail(i18n("The annotation page is not available."));
    }

    const Okular::Page *page = m_document->page(pageNumber);
    if (!page) {
        return fail(i18n("The annotation page is not available."));
    }

    QList<Okular::NormalizedPoint> points;
    Okular::NormalizedRect bounds;
    bool rectangleGeometry = false;
    if (!redbeamNonRedbeamAreaGeometry(annotation, &points, &bounds, &rectangleGeometry)) {
        return fail(i18n("This annotation does not have closed area geometry."));
    }

    const RedbeamScopeDefinition scope = m_store->scopeById(m_activeScopeId);
    if (scope.id.isEmpty()) {
        return fail(i18n("The active Redbeam scope no longer exists."));
    }

    auto *takeoff = new Okular::LineAnnotation();
    takeoff->style() = annotation->style();
    takeoff->setLinePoints(points);
    takeoff->setLineClosed(true);
    takeoff->setLineStartStyle(Okular::LineAnnotation::None);
    takeoff->setLineEndStyle(Okular::LineAnnotation::None);
    takeoff->setBoundingRectangle(bounds.isNull() ? redbeamBoundingRectForPoints(points) : bounds);

    if (const auto *line = dynamic_cast<const Okular::LineAnnotation *>(annotation)) {
        takeoff->setLineInnerColor(line->lineInnerColor());
        takeoff->setLineIntent(line->lineIntent());
    } else if (const auto *geom = dynamic_cast<const Okular::GeomAnnotation *>(annotation)) {
        takeoff->setLineInnerColor(geom->geometricalInnerColor());
    }

    const QString baseName = rectangleGeometry ? QStringLiteral("redbeam-area-rectangle") : QStringLiteral("redbeam-area-polygon");
    takeoff->setUniqueName(QStringLiteral("%1-scope-%2-%3").arg(baseName, scopeSlug(scope.id), QUuid::createUuid().toString(QUuid::WithoutBraces)));

    const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(m_document, pageNumber);
    const double pageWidth = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
    const double pageHeight = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
    QPainterPath areaPath;
    const QPolygonF areaPolygon = redbeamPdfPolygon(points, pageWidth, pageHeight);
    areaPath.addPolygon(areaPolygon);
    areaPath.closeSubpath();
    const double feetPerPdfPoint = redbeamCalibrationFeetPerPdfPoint(m_document, m_store->documentPath(), pageNumber);
    takeoff->setContents(redbeamAreaContentsForScale(redbeamPathAreaPdfPointsSquared(areaPath), false, feetPerPdfPoint));
    redbeamApplyScopeStyleToAnnotation(takeoff, scope);

    const QDateTime now = QDateTime::currentDateTime();
    takeoff->setCreationDate(now);
    takeoff->setModificationDate(now);

    m_document->addPageAnnotation(pageNumber, takeoff);
    redbeamScopeLog(QStringLiteral("convert-area-takeoff page=%1 scopeId=%2 sourceUnique=%3 newUnique=%4 points=%5")
                        .arg(pageNumber)
                        .arg(scope.id, annotation->uniqueName(), takeoff->uniqueName())
                        .arg(points.count()));
    refreshScopeViews();
    if (m_pageView) {
        m_pageView->displayMessage(i18n("Area takeoff added."), i18n("Added the markup to the current Redbeam scope as an area takeoff."), PageViewMessage::Info, 3500);
    }
    if (failureReason) {
        failureReason->clear();
    }
    return true;
}

QString RedbeamScopePanel::autosaveSuppressionReason() const
{
    if (m_initializingDocumentContext) {
        return QStringLiteral("redbeam-restore");
    }
    if (m_restoringManagedAnnotations) {
        return QStringLiteral("redbeam-restore");
    }
    if (m_syncingEmbeddedPayload) {
        return QStringLiteral("redbeam-payload-sync");
    }
    if (m_suspendingManagedAnnotationRefresh) {
        return QStringLiteral("redbeam-native-save");
    }
    if (m_refreshingScaleSensitiveAnnotations) {
        return QStringLiteral("redbeam-refresh");
    }
    if (m_runningLayoutPreviewRefresh) {
        return QStringLiteral("redbeam-layout-refresh");
    }
    if (m_cascadingAreaChildren) {
        return QStringLiteral("redbeam-cascade");
    }
    return QString();
}

void RedbeamScopePanel::setActiveScopeId(const QString &scopeId)
{
    QString normalizedScopeId = scopeId.trimmed();
    if (m_store && !normalizedScopeId.isEmpty() && m_store->scopeById(normalizedScopeId).id.isEmpty()) {
        normalizedScopeId.clear();
    }

    if (m_activeScopeId == normalizedScopeId) {
        return;
    }

    m_preferredScopeId = normalizedScopeId;
    rebuildToolBox();
}

bool RedbeamScopePanel::prepareManagedAnnotationsForNativeSave()
{
    QString blockedReason;
    if (payloadPersistenceBlocked(&blockedReason)) {
        redbeamScopeLog(QStringLiteral("native-save-prepare-skip reason=%1 doc=%2").arg(blockedReason, m_store ? m_store->documentPath() : QString()));
        return false;
    }

    // Persist the authoritative Redbeam project payload first, then remove the
    // visible Redbeam-native annotations from the live Poppler document before
    // native PDF save. Closed Poppler polygon annotations have proven fragile
    // during pdfConverter()->convert(); Redbeam restores the visible markups
    // from the embedded payload after save/reload instead.
    persistManagedAnnotations();

    QList<ScopedAnnotationRef> managedAnnotations;
    QHash<QString, int> strippedKindCounts;
    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (isManagedRedbeamAnnotation(annotation)) {
                managedAnnotations.append({static_cast<int>(pageIndex), annotation});
                strippedKindCounts[annotationKind(annotation)] += 1;
            }
        }
    }

    if (managedAnnotations.isEmpty()) {
        redbeamScopeLog(QStringLiteral("native-save-prepare stripped=0 payloadOnly=true"));
        return false;
    }

    m_suspendingManagedAnnotationRefresh = true;
    m_areaChildAnnotationNames.clear();
    m_syncingEmbeddedPayload = true;
    for (const ScopedAnnotationRef &ref : std::as_const(managedAnnotations)) {
        m_document->removePageAnnotation(ref.page, ref.annotation);
    }
    m_syncingEmbeddedPayload = false;

    redbeamScopeLog(QStringLiteral("native-save-prepare stripped=%1 kinds={%2} payloadOnly=true refreshSuspended=true").arg(managedAnnotations.count()).arg(redbeamCompactCounts(strippedKindCounts)));
    return true;
}

void RedbeamScopePanel::restoreManagedAnnotationsFromPayload()
{
    const bool nativeSaveRestore = m_suspendingManagedAnnotationRefresh;
    restoreManagedAnnotations();
    if (nativeSaveRestore) {
        redbeamScopeLog(QStringLiteral("native-save-restore-complete refreshSuspended=false refreshSkipped=true"));
        m_suspendingManagedAnnotationRefresh = false;
        m_areaChildAnnotationNames.clear();
        if (m_pageView && m_pageView->viewport()) {
            m_pageView->viewport()->update();
        }
        return;
    }
    m_suspendingManagedAnnotationRefresh = false;
    m_areaChildAnnotationNames.clear();
    refreshScopeViews();
}

void RedbeamScopePanel::refreshScopeViews()
{
    if (m_initializingDocumentContext || m_restoringManagedAnnotations || m_syncingEmbeddedPayload || m_refreshingScaleSensitiveAnnotations || m_suspendingManagedAnnotationRefresh) {
        return;
    }
    if (m_store && m_document) {
        m_refreshingScaleSensitiveAnnotations = true;
        redbeamRefreshScaleSensitiveAnnotationContents(m_document, m_store->documentPath(), m_store->scopes());
        m_refreshingScaleSensitiveAnnotations = false;
        redbeamApplyScopeStyles(m_document, m_store->scopes());
    }
    if (m_document && m_lastKnownManagedAnnotationCount > 0) {
        int liveManagedCount = 0;
        for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
            const Okular::Page *page = m_document->page(pageIndex);
            if (!page) {
                continue;
            }
            for (const Okular::Annotation *annotation : page->annotations()) {
                if (isManagedRedbeamAnnotation(annotation)) {
                    ++liveManagedCount;
                }
            }
        }
        if (liveManagedCount == 0) {
            redbeamScopeLog(QStringLiteral("refresh-managed missing-live previous=%1 action=restore").arg(m_lastKnownManagedAnnotationCount));
            restoreManagedAnnotations();
            return;
        }
    }
    updateAreaChildBindingsAndCascadeDeletes();
    persistManagedAnnotations();
    rerunActiveLayoutPreviews();
    if (m_pageView && m_pageView->viewport()) {
        m_pageView->viewport()->update();
    }
    if (m_skipNextToolBoxRebuild) {
        m_skipNextToolBoxRebuild = false;
        refreshScopeWidgetSummaries();
        return;
    }
    if (m_refreshScheduled) {
        return;
    }
    m_refreshScheduled = true;
    QTimer::singleShot(0, this, [this]() {
        m_refreshScheduled = false;
        if (m_initializingDocumentContext || m_restoringManagedAnnotations || m_syncingEmbeddedPayload || m_suspendingManagedAnnotationRefresh) {
            return;
        }
        rebuildToolBox();
    });
}

void RedbeamScopePanel::updateAreaChildBindingsAndCascadeDeletes(bool allowWhileSuspended)
{
    if (!m_store || !m_document || m_initializingDocumentContext || m_restoringManagedAnnotations || m_syncingEmbeddedPayload || m_refreshingScaleSensitiveAnnotations
        || (m_suspendingManagedAnnotationRefresh && !allowWhileSuspended) || m_cascadingAreaChildren) {
        return;
    }

    struct AreaRecord {
        QString uniqueName;
        QString scopeId;
        int page = -1;
        QPainterPath path;
        QRectF bounds;
    };
    struct ChildRecord {
        QString uniqueName;
        QString scopeId;
        int page = -1;
        Okular::Annotation *annotation = nullptr;
    };

    const QList<RedbeamScopeDefinition> scopes = m_store->scopes();
    QList<AreaRecord> areas;
    QList<ChildRecord> children;
    QSet<QString> currentAreaNames;

    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(m_document, static_cast<int>(pageIndex));
        if (!scaleContext.isValid()) {
            continue;
        }
        const double pageWidth = scaleContext.pageWidthPdfPoints;
        const double pageHeight = scaleContext.pageHeightPdfPoints;
        for (Okular::Annotation *annotation : page->annotations()) {
            if (!annotation) {
                continue;
            }
            if (redbeamIsAreaAnnotation(annotation)) {
                const QString uniqueName = annotation->uniqueName();
                currentAreaNames.insert(uniqueName);
                const QPainterPath path = redbeamAnnotationPath(annotation, pageWidth, pageHeight);
                AreaRecord area;
                area.uniqueName = uniqueName;
                area.scopeId = redbeamScopeIdForAnnotation(annotation, scopes);
                area.page = static_cast<int>(pageIndex);
                area.path = path;
                area.bounds = path.boundingRect();
                areas.append(area);
            } else if (redbeamIsPatternChildAnnotation(annotation)) {
                ChildRecord child;
                child.uniqueName = annotation->uniqueName();
                child.scopeId = redbeamScopeIdForAnnotation(annotation, scopes);
                child.page = static_cast<int>(pageIndex);
                child.annotation = annotation;
                children.append(child);
            }
        }
    }

    QHash<QString, QStringList> newBindings;
    for (const AreaRecord &area : std::as_const(areas)) {
        newBindings[area.uniqueName];
    }

    const auto childBelongsInArea = [this](const ChildRecord &child, const AreaRecord &area, const Okular::Page *page) {
        if (!child.annotation || !page || area.path.isEmpty()) {
            return false;
        }
        if (child.annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction"))) {
            if (redbeamDirectionIsExplicitPage(child.annotation) || redbeamDirectionIsScopeDefault(child.annotation)) {
                return false;
            }
            const QString directionShapeKey = redbeamDirectionShapeKey(child.annotation);
            if (!directionShapeKey.isEmpty()) {
                return redbeamTerminalUuid(area.uniqueName) == directionShapeKey;
            }
            const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(m_document, child.page);
            const double pageWidth = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
            const double pageHeight = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
            const QLineF line = redbeamPatternDirectionLine(child.annotation, pageWidth, pageHeight);
            return line.length() > 0.0 && (area.path.contains(line.pointAt(0.5)) || area.path.contains(line.p1()) || area.path.contains(line.p2()));
        }
        if (child.annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-origin"))) {
            const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(m_document, child.page);
            const double pageWidth = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
            const double pageHeight = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
            return area.path.contains(redbeamPatternOriginPoint(child.annotation, pageWidth, pageHeight));
        }
        return false;
    };

    for (const ChildRecord &child : std::as_const(children)) {
        if (child.scopeId.isEmpty()) {
            continue;
        }
        const Okular::Page *page = child.page >= 0 ? m_document->page(child.page) : nullptr;
        QString bestAreaName;
        double bestAreaSize = std::numeric_limits<double>::max();
        for (const AreaRecord &area : std::as_const(areas)) {
            if (area.page != child.page || area.scopeId != child.scopeId || area.scopeId.isEmpty()) {
                continue;
            }
            if (!childBelongsInArea(child, area, page)) {
                continue;
            }
            const double areaSize = qMax(0.0, area.bounds.width() * area.bounds.height());
            if (bestAreaName.isEmpty() || areaSize < bestAreaSize) {
                bestAreaName = area.uniqueName;
                bestAreaSize = areaSize;
            }
        }
        if (!bestAreaName.isEmpty()) {
            QStringList &boundChildren = newBindings[bestAreaName];
            if (!boundChildren.contains(child.uniqueName)) {
                boundChildren.append(child.uniqueName);
            }
        }
    }

    if (!m_areaChildAnnotationNames.isEmpty()) {
        QSet<QString> currentlyBoundChildren;
        for (auto it = newBindings.constBegin(); it != newBindings.constEnd(); ++it) {
            for (const QString &childName : it.value()) {
                currentlyBoundChildren.insert(childName);
            }
        }

        QStringList childrenToDelete;
        for (auto it = m_areaChildAnnotationNames.constBegin(); it != m_areaChildAnnotationNames.constEnd(); ++it) {
            if (currentAreaNames.contains(it.key())) {
                continue;
            }
            for (const QString &childName : it.value()) {
                if (!currentlyBoundChildren.contains(childName) && !childrenToDelete.contains(childName)) {
                    childrenToDelete.append(childName);
                }
            }
        }

        if (!childrenToDelete.isEmpty()) {
            m_cascadingAreaChildren = true;
            for (const QString &childName : std::as_const(childrenToDelete)) {
                const ScopedAnnotationRef ref = redbeamFindAnnotationByUniqueName(m_document, childName);
                if (ref.annotation && redbeamIsPatternChildAnnotation(ref.annotation)) {
                    m_document->removePageAnnotation(ref.page, ref.annotation);
                    redbeamScopeLog(QStringLiteral("cascade-delete-area-child areaMissing child=%1").arg(childName));
                }
            }
            m_cascadingAreaChildren = false;
        }
    }

    m_areaChildAnnotationNames = newBindings;
}

void RedbeamScopePanel::addScope()
{
    if (!m_store) {
        return;
    }

    bool ok = false;
    const QString label = QInputDialog::getText(this, i18n("Add Scope"), i18n("Scope label (for example CLG9):"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || label.isEmpty()) {
        return;
    }

    const RedbeamScopeDefinition scope = m_store->addScope(label, QStringLiteral("Baffle"));
    m_preferredScopeId = scope.id;
    rebuildToolBox();
}

void RedbeamScopePanel::duplicateScope()
{
    if (!m_store) {
        return;
    }

    QString sourceScopeId = sender() ? sender()->property("scopeId").toString() : QString();
    if (sourceScopeId.isEmpty()) {
        sourceScopeId = currentToolBoxScopeId();
    }
    RedbeamScopeDefinition source = m_store->scopeById(sourceScopeId);
    if (source.id.isEmpty()) {
        return;
    }

    QString duplicateLabel = source.label.trimmed();
    if (duplicateLabel.isEmpty()) {
        duplicateLabel = i18n("Scope");
    }
    duplicateLabel = i18n("%1 Copy", duplicateLabel);

    RedbeamScopeDefinition duplicate = m_store->addScope(duplicateLabel, source.type);
    duplicate.type = source.type;
    duplicate.parameters = source.parameters;
    duplicate.parameters[QStringLiteral("layoutPreviewActive")] = QStringLiteral("false");
    duplicate.parameters[QStringLiteral("scopeColor")] = redbeamDistinctScopeColor(m_store->scopes()).name(QColor::HexRgb);
    m_preferredScopeId = duplicate.id;
    m_store->updateScope(duplicate);
    rebuildToolBox();
}

void RedbeamScopePanel::deleteScope()
{
    if (!m_store) {
        return;
    }

    QString scopeId = sender() ? sender()->property("scopeId").toString() : QString();
    if (scopeId.isEmpty()) {
        scopeId = currentToolBoxScopeId();
    }
    const RedbeamScopeDefinition scope = m_store->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        return;
    }

    const RedbeamScopeListSummary summary = redbeamScopeListSummaryForDocument(m_document, scope.id);
    QString detail = i18n("Delete scope \"%1\"?", scope.label);
    if (summary.annotationCount > 0) {
        detail += QStringLiteral("\n\n")
            + i18n("This scope has %1 saved items across %2 page(s). Choose whether to keep those markups for reassignment or delete them with the scope.", summary.annotationCount, summary.pageCount);
    }

    QMessageBox confirm(QMessageBox::Warning, i18n("Delete Scope"), detail, QMessageBox::Cancel, this);
    QPushButton *keepMarkupsButton = confirm.addButton(summary.annotationCount > 0 ? i18n("Delete Scope, Keep Markups") : i18n("Delete Scope"), QMessageBox::DestructiveRole);
    QPushButton *deleteEverythingButton = nullptr;
    if (summary.annotationCount > 0) {
        deleteEverythingButton = confirm.addButton(i18n("Delete Scope and Markups"), QMessageBox::DestructiveRole);
    }
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.exec();
    if (confirm.clickedButton() != keepMarkupsButton && confirm.clickedButton() != deleteEverythingButton) {
        return;
    }
    const bool deleteManagedAnnotations = deleteEverythingButton && confirm.clickedButton() == deleteEverythingButton;

    const QList<RedbeamScopeDefinition> scopes = m_store->scopes();
    QString nextScopeId;
    for (int i = 0; i < scopes.size(); ++i) {
        if (scopes.at(i).id != scope.id) {
            continue;
        }
        if (i + 1 < scopes.size()) {
            nextScopeId = scopes.at(i + 1).id;
        } else if (i > 0) {
            nextScopeId = scopes.at(i - 1).id;
        }
        break;
    }
    m_preferredScopeId = nextScopeId;
    if (deleteManagedAnnotations && m_document) {
        const QList<ScopedAnnotationRef> annotations = redbeamScopedAnnotations(m_document, scope.id, QString());
        for (const ScopedAnnotationRef &ref : annotations) {
            if (ref.annotation && ref.page >= 0) {
                m_document->removePageAnnotation(ref.page, ref.annotation);
            }
        }
        int remainingManagedAnnotations = 0;
        for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
            const Okular::Page *page = m_document->page(pageIndex);
            if (!page) {
                continue;
            }
            for (const Okular::Annotation *annotation : page->annotations()) {
                if (isManagedRedbeamAnnotation(annotation)) {
                    ++remainingManagedAnnotations;
                }
            }
        }
        m_lastKnownManagedAnnotationCount = remainingManagedAnnotations;
    }
    m_store->removeScope(scope.id);
    rebuildToolBox();
}

void RedbeamScopePanel::activateWorkspaceTool(const QString &scopeId, const QString &toolId)
{
    const QString normalized = toolId.trimmed().toLower();
    int tool = 0;
    if (normalized == QLatin1String("area")) {
        tool = RedbeamAreaScopeTool;
    } else if (normalized == QLatin1String("cutout")) {
        tool = RedbeamCutoutScopeTool;
    } else if (normalized == QLatin1String("origin")) {
        tool = RedbeamPatternOriginScopeTool;
    } else if (normalized == QLatin1String("direction")) {
        tool = RedbeamPatternDirectionScopeTool;
    } else if (normalized == QLatin1String("markup")) {
        tool = RedbeamMarkupPolygonScopeTool;
    } else if (normalized == QLatin1String("highlight")) {
        tool = RedbeamTextHighlightScopeTool;
    } else if (normalized == QLatin1String("callout")) {
        tool = RedbeamTextCalloutScopeTool;
    } else if (normalized == QLatin1String("linear")) {
        tool = RedbeamLinearScopeTool;
    } else if (normalized == QLatin1String("count")) {
        tool = RedbeamCountScopeTool;
    }
    if (tool > 0) {
        setActiveScopeId(scopeId);
        activateScopeTool(scopeId, tool);
    }
}

void RedbeamScopePanel::popOut()
{
    if (m_detachedWindow) {
        m_detachedWindow->show();
        m_detachedWindow->raise();
        m_detachedWindow->activateWindow();
        return;
    }

    auto *dialog = new QDialog(this, Qt::Window);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    dialog->setWindowTitle(i18n("Redbeam Scope Details"));
    auto *layout = new QVBoxLayout(dialog);
    auto *panel = new RedbeamScopePanel(m_store, m_document, m_pageView, m_annotator, dialog, true);
    panel->setDocumentPath(m_store ? m_store->documentPath() : QString());
    layout->addWidget(panel);
    dialog->resize(420, 720);
    connect(dialog, &QDialog::destroyed, this, [this]() { m_detachedWindow = nullptr; });
    m_detachedWindow = dialog;
    dialog->show();
}

void RedbeamScopePanel::scopeLabelEdited()
{
    auto *edit = qobject_cast<QLineEdit *>(sender());
    if (!edit || !m_store) {
        return;
    }
    RedbeamScopeDefinition scope = m_store->scopeById(edit->property("scopeId").toString());
    if (scope.id.isEmpty()) {
        return;
    }
    scope.label = edit->text().trimmed();
    if (!scope.label.isEmpty()) {
        persistManagedAnnotations();
        m_layoutFailureMessages.remove(scope.id);
        m_skipNextToolBoxRebuild = true;
        m_store->updateScope(scope);
    }
}

void RedbeamScopePanel::scopeParameterEdited()
{
    if (!m_store) {
        return;
    }

    QObject *source = sender();
    const QString scopeId = source->property("scopeId").toString();
    const QString parameter = source->property("parameterName").toString();
    RedbeamScopeDefinition scope = m_store->scopeById(scopeId);
    if (scope.id.isEmpty() || parameter.isEmpty()) {
        return;
    }

    if (parameter == QStringLiteral("__scopeType")) {
        auto *combo = qobject_cast<QComboBox *>(source);
        if (!combo) {
            return;
        }
        const QString productType = redbeamCanonicalProductType(combo->currentData().toString().isEmpty() ? combo->currentText() : combo->currentData().toString());
        QJsonObject merged = redbeamDefaultScopeParametersForType(productType);
        for (auto it = scope.parameters.begin(); it != scope.parameters.end(); ++it) {
            merged[it.key()] = it.value();
        }
        persistManagedAnnotations();
        m_layoutFailureMessages.remove(scope.id);
        scope.type = productType;
        scope.parameters = merged;
        if (productType == QStringLiteral("Panels")) {
            scope.parameters[QStringLiteral("panelGranularity")] = redbeamPanelGranularityForIndex(redbeamPanelGranularityIndex(scope.parameters.value(QStringLiteral("panelGranularity")).toString(QStringLiteral("full"))));
            scope.parameters[QStringLiteral("yieldGranularity")] = QStringLiteral("full");
        } else {
            scope.parameters.remove(QStringLiteral("panelGranularity"));
        }
        scope.parameters[QStringLiteral("layoutPreviewActive")] = QStringLiteral("false");
        m_store->updateScope(scope);
        return;
    }

    QString value;
    if (auto *edit = qobject_cast<QLineEdit *>(source)) {
        const QString unitParameter = edit->property("unitParameterName").toString();
        if (!unitParameter.isEmpty()) {
            QString defaultUnit = scope.parameters.value(unitParameter).toString();
            if (defaultUnit.trimmed().isEmpty()) {
                defaultUnit = redbeamDefaultScopeParametersForType(scope.type).value(unitParameter).toString();
            }
            QString parsedValue;
            QString parsedUnit;
            if (!redbeamParseMeasureInput(edit->text(), defaultUnit, &parsedValue, &parsedUnit)) {
                edit->setStyleSheet(QStringLiteral("border: 1px solid #d33;"));
                return;
            }
            edit->setStyleSheet(QString());
            edit->setText(parsedValue);
            scope.parameters[parameter] = parsedValue;
            scope.parameters[unitParameter] = parsedUnit;
            if (QWidget *fieldWidget = edit->parentWidget()) {
                if (auto *unitLabel = fieldWidget->findChild<QLabel *>(QStringLiteral("interpretedUnitLabel"))) {
                    unitLabel->setText(redbeamUnitBadgeText(parsedUnit));
                    unitLabel->setToolTip(i18n("Interpreted unit: %1", redbeamUnitDisplayText(parsedUnit)));
                }
            }
            if (redbeamIsPanelScope(scope)) {
                scope.parameters[QStringLiteral("panelGranularity")] = redbeamPanelGranularityForIndex(redbeamPanelGranularityIndex(scope.parameters.value(QStringLiteral("panelGranularity")).toString(QStringLiteral("full"))));
                scope.parameters[QStringLiteral("yieldGranularity")] = QStringLiteral("full");
            } else {
                scope.parameters.remove(QStringLiteral("panelGranularity"));
            }
            m_layoutFailureMessages.remove(scope.id);
            m_skipNextToolBoxRebuild = true;
            m_store->updateScope(scope);
            return;
        }
        value = edit->text();
    } else if (auto *combo = qobject_cast<QComboBox *>(source)) {
        value = combo->currentData().toString();
        if (value.isEmpty()) {
            value = combo->currentText();
        }
    } else if (auto *slider = qobject_cast<QSlider *>(source)) {
        value = parameter == QStringLiteral("panelGranularity") ? redbeamPanelGranularityForIndex(slider->value()) : redbeamYieldGranularityForIndex(slider->value());
    } else if (auto *check = qobject_cast<QCheckBox *>(source)) {
        value = check->isChecked() ? QStringLiteral("true") : QStringLiteral("false");
    }
    scope.parameters[parameter] = value;
    if (redbeamIsPanelScope(scope)) {
        // Keep rectangular panel/module takeoff separate from linear yield metadata.
        scope.parameters[QStringLiteral("panelGranularity")] = redbeamPanelGranularityForIndex(redbeamPanelGranularityIndex(scope.parameters.value(QStringLiteral("panelGranularity")).toString(QStringLiteral("full"))));
        scope.parameters[QStringLiteral("yieldGranularity")] = QStringLiteral("full");
    } else {
        scope.parameters.remove(QStringLiteral("panelGranularity"));
    }
    m_layoutFailureMessages.remove(scope.id);
    m_skipNextToolBoxRebuild = true;
    m_store->updateScope(scope);
}

void RedbeamScopePanel::chooseScopeColor()
{
    if (!m_store) {
        return;
    }

    QObject *source = sender();
    const QString scopeId = source->property("scopeId").toString();
    RedbeamScopeDefinition scope = m_store->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        return;
    }

    const QColor initial = redbeamScopePrimaryColor(scope);
    const QColor chosen = QColorDialog::getColor(initial, this, i18n("Choose Scope Color"), QColorDialog::ShowAlphaChannel);
    if (!chosen.isValid()) {
        return;
    }

    scope.parameters[QStringLiteral("scopeColor")] = chosen.name(QColor::HexRgb);
    m_skipNextToolBoxRebuild = true;
    m_store->updateScope(scope);
}

void RedbeamScopePanel::toggleMarkupSection(bool checked)
{
    auto *toggle = qobject_cast<QToolButton *>(sender());
    if (!toggle) {
        return;
    }
    toggle->setArrowType(checked ? Qt::DownArrow : Qt::RightArrow);
    const QString scopeId = toggle->property("scopeId").toString();
    for (ScopeWidgets &widgets : m_scopeWidgets) {
        if (widgets.id == scopeId && widgets.markupSection) {
            widgets.markupSection->setVisible(checked);
            break;
        }
    }
}

void RedbeamScopePanel::activateAreaTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    redbeamScopeLog(QStringLiteral("activate-area-tool scopeId=%1 sender=%2").arg(scopeId, sender() ? QString::fromLatin1(sender()->metaObject()->className()) : QStringLiteral("null")));
    activateScopeTool(scopeId, RedbeamAreaScopeTool);
}

void RedbeamScopePanel::activateCutoutTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    activateScopeTool(scopeId, RedbeamCutoutScopeTool);
}

void RedbeamScopePanel::activatePatternOriginTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    activateScopeTool(scopeId, RedbeamPatternOriginScopeTool);
}

void RedbeamScopePanel::activatePatternDirectionTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    activateScopeTool(scopeId, RedbeamPatternDirectionScopeTool);
}

void RedbeamScopePanel::activateMarkupPolygonTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    activateScopeTool(scopeId, RedbeamMarkupPolygonScopeTool);
}

void RedbeamScopePanel::activateTextHighlightTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    activateScopeTool(scopeId, RedbeamTextHighlightScopeTool);
}

void RedbeamScopePanel::activateTextCalloutTool()
{
    const QString scopeId = sender()->property("scopeId").toString();
    activateScopeTool(scopeId, RedbeamTextCalloutScopeTool);
}

void RedbeamScopePanel::runLayout()
{
    const QString scopeId = sender()->property("scopeId").toString();
    runLayoutForScope(scopeId, true);
    refreshScopeViews();
}

void RedbeamScopePanel::bakeLayout()
{
    if (!m_store || !m_document) {
        return;
    }

    const QString scopeId = sender()->property("scopeId").toString();
    RedbeamScopeDefinition scope = m_store->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        return;
    }

    const QString documentPath = m_store ? m_store->documentPath() : QString();
    const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scopeId, scope, documentPath);
    if (!calculation.isComplete()) {
        const QString reason = redbeamLayoutFailureMessage(m_document, scopeId, scope, documentPath, &calculation);
        m_layoutFailureMessages[scopeId] = reason;
        refreshScopeWidgetSummaries();
        if (m_pageView) {
            m_pageView->displayMessage(i18n("Layout cannot be baked."), reason, PageViewMessage::Warning, 6500);
        }
        return;
    }
    const QList<RedbeamComputedLayout> &layouts = calculation.layouts;

    const QStringList calculationWarnings = redbeamLayoutDiagnosticWarnings(m_document, scopeId, documentPath);
    const RedbeamCommandResult recordedCalculation = redbeamRecordCalculation(
        m_store,
        redbeamCalculationCommandPayload(scope, calculation, documentPath, calculationWarnings, true));
    if (!recordedCalculation.ok) {
        const QString reason = i18n("The accepted calculation could not be saved to the project: %1", recordedCalculation.errorMessage);
        redbeamScopeLog(QStringLiteral("bake-layout-abort scopeId=%1 code=%2 reason=%3")
                            .arg(scopeId, recordedCalculation.errorCode, recordedCalculation.errorMessage));
        if (m_pageView) {
            m_pageView->displayMessage(i18n("Layout was not baked."), reason, PageViewMessage::Error, 7500);
        }
        return;
    }

    const QString scopeSlugValue = scopeSlug(scopeId);
    int bakedCount = 0;
    for (const RedbeamComputedLayout &computed : std::as_const(layouts)) {
    const auto addLineAnnotation = [&](const QLineF &segment, const QColor &color, double opacity, const QString &kindLabel, const QString &prefix) {
        // Guard only against degenerate segments. The old 4 pt cutoff silently
        // discarded every baked overflow piece at architectural scales, where
        // a 1-2 ft overage is under 1.5 pt on the sheet.
        if (segment.length() <= 0.75) {
            return;
        }
        auto *annotation = new Okular::LineAnnotation();
        annotation->style().setColor(color);
        annotation->style().setWidth(qMax(1.8, computed.componentWidthPdfPoints));
        annotation->style().setOpacity(opacity);
        annotation->setContents(i18n("Redbeam Layout %1: %2", kindLabel, scope.label));
        annotation->setLineStartStyle(Okular::LineAnnotation::None);
        annotation->setLineEndStyle(Okular::LineAnnotation::None);
        annotation->setLineClosed(false);
        annotation->setLinePoints({Okular::NormalizedPoint(segment.p1().x() / computed.pageWidth, segment.p1().y() / computed.pageHeight),
                                   Okular::NormalizedPoint(segment.p2().x() / computed.pageWidth, segment.p2().y() / computed.pageHeight)});
        const double halfStroke = qMax(2.0, computed.componentWidthPdfPoints * 0.5);
        annotation->setBoundingRectangle(Okular::NormalizedRect(qMax(0.0, qMin(segment.x1(), segment.x2()) - halfStroke) / computed.pageWidth,
                                                                qMax(0.0, qMin(segment.y1(), segment.y2()) - halfStroke) / computed.pageHeight,
                                                                qMin(computed.pageWidth, qMax(segment.x1(), segment.x2()) + halfStroke) / computed.pageWidth,
                                                                qMin(computed.pageHeight, qMax(segment.y1(), segment.y2()) + halfStroke) / computed.pageHeight));
        annotation->setUniqueName(QStringLiteral("%1-scope-%2-%3").arg(prefix, scopeSlugValue, QUuid::createUuid().toString(QUuid::WithoutBraces)));
        m_document->addPageAnnotation(computed.page, annotation);
        ++bakedCount;
    };

    const auto addDotAnnotation = [&](const QPointF &point, const QColor &color, Okular::GeomAnnotation::GeomType geomType, const QString &kindLabel, const QString &prefix) {
        const double radius = 2.2;
        auto *annotation = new Okular::GeomAnnotation();
        annotation->setGeometricalType(geomType);
        annotation->style().setColor(color);
        annotation->style().setOpacity(0.95);
        annotation->setGeometricalInnerColor(color);
        annotation->setContents(i18n("Redbeam Layout %1: %2", kindLabel, scope.label));
        annotation->setBoundingRectangle(Okular::NormalizedRect((point.x() - radius) / computed.pageWidth,
                                                                (point.y() - radius) / computed.pageHeight,
                                                                (point.x() + radius) / computed.pageWidth,
                                                                (point.y() + radius) / computed.pageHeight));
        annotation->setUniqueName(QStringLiteral("%1-scope-%2-%3").arg(prefix, scopeSlugValue, QUuid::createUuid().toString(QUuid::WithoutBraces)));
        m_document->addPageAnnotation(computed.page, annotation);
        ++bakedCount;
    };

    const auto addDiamondAnnotation = [&](const QPointF &point, const QColor &color, const QString &kindLabel, const QString &prefix) {
        const double radius = 2.4;
        auto *annotation = new Okular::LineAnnotation();
        annotation->style().setColor(color);
        annotation->style().setWidth(1.2);
        annotation->style().setOpacity(0.95);
        annotation->setContents(i18n("Redbeam Layout %1: %2", kindLabel, scope.label));
        annotation->setLineClosed(true);
        annotation->setLinePoints({Okular::NormalizedPoint(point.x() / computed.pageWidth, (point.y() - radius) / computed.pageHeight),
                                   Okular::NormalizedPoint((point.x() + radius) / computed.pageWidth, point.y() / computed.pageHeight),
                                   Okular::NormalizedPoint(point.x() / computed.pageWidth, (point.y() + radius) / computed.pageHeight),
                                   Okular::NormalizedPoint((point.x() - radius) / computed.pageWidth, point.y() / computed.pageHeight)});
        annotation->setBoundingRectangle(Okular::NormalizedRect((point.x() - radius) / computed.pageWidth,
                                                                (point.y() - radius) / computed.pageHeight,
                                                                (point.x() + radius) / computed.pageWidth,
                                                                (point.y() + radius) / computed.pageHeight));
        annotation->setUniqueName(QStringLiteral("%1-scope-%2-%3").arg(prefix, scopeSlugValue, QUuid::createUuid().toString(QUuid::WithoutBraces)));
        m_document->addPageAnnotation(computed.page, annotation);
        ++bakedCount;
    };

    const auto addPolygonAnnotation = [&](const QPolygonF &polygon, const QColor &fillColor, const QColor &strokeColor, const QString &kindLabel, const QString &prefix, qreal opacity = 0.92, qreal strokeWidth = 1.15, const QString &diagnosticSuffix = QString()) {
        if (polygon.size() < 3) {
            return;
        }
        auto *annotation = new Okular::LineAnnotation();
        annotation->style().setColor(strokeColor);
        annotation->style().setWidth(strokeWidth);
        annotation->style().setOpacity(opacity);
        annotation->setLineInnerColor(fillColor);
        QString contents = i18n("Redbeam Layout %1: %2", kindLabel, scope.label);
        if (!diagnosticSuffix.isEmpty()) {
            contents += QStringLiteral(" [%1]").arg(diagnosticSuffix);
        }
        annotation->setContents(contents);
        annotation->setLineClosed(true);
        QList<Okular::NormalizedPoint> normalizedPoints;
        double minX = std::numeric_limits<double>::max();
        double minY = std::numeric_limits<double>::max();
        double maxX = std::numeric_limits<double>::lowest();
        double maxY = std::numeric_limits<double>::lowest();
        for (const QPointF &point : polygon) {
            normalizedPoints.append(Okular::NormalizedPoint(point.x() / computed.pageWidth, point.y() / computed.pageHeight));
            minX = qMin(minX, point.x());
            minY = qMin(minY, point.y());
            maxX = qMax(maxX, point.x());
            maxY = qMax(maxY, point.y());
        }
        annotation->setLinePoints(normalizedPoints);
        annotation->setBoundingRectangle(Okular::NormalizedRect(minX / computed.pageWidth, minY / computed.pageHeight, maxX / computed.pageWidth, maxY / computed.pageHeight));
        annotation->setUniqueName(QStringLiteral("%1-scope-%2-%3").arg(prefix, scopeSlugValue, QUuid::createUuid().toString(QUuid::WithoutBraces)));
        m_document->addPageAnnotation(computed.page, annotation);
        ++bakedCount;
    };

    if (computed.productType == QStringLiteral("Panels")) {
        const QString panelFingerprint = redbeamPanelLayoutFingerprint(computed, scopeId);
        const QColor fillColor = redbeamScopePrimaryColor(scope);
        const QColor stockStrokeColor = redbeamShadeColor(fillColor, 0.42);
        const QColor installedStrokeColor = redbeamShadeColor(fillColor, 0.55);
        const QColor overflowStrokeColor = redbeamShadeColor(fillColor, 0.82);
        int panelCellIndex = 0;
        for (const RedbeamPanelCell &cell : std::as_const(computed.panelCells)) {
            const QPainterPath consumedStockPath = cell.stockPath.isEmpty() ? cell.fullPath : cell.stockPath;
            const QString panelDiagnostic = redbeamPanelCellDiagnosticText(cell, panelFingerprint, computed.page, panelCellIndex);
            const QList<QPolygonF> stockPolygons = consumedStockPath.toSubpathPolygons();
            for (const QPolygonF &polygon : stockPolygons) {
                addPolygonAnnotation(polygon, fillColor, stockStrokeColor, redbeamPanelStockLabel(cell), QStringLiteral("redbeam-layout-panel"), 0.30, 1.35, panelDiagnostic);
            }
            const QList<QPolygonF> installedPolygons = cell.clippedPath.toSubpathPolygons();
            for (const QPolygonF &polygon : installedPolygons) {
                addPolygonAnnotation(polygon, fillColor, installedStrokeColor, QStringLiteral("Installed Panel Area"), QStringLiteral("redbeam-layout-panel-installed"), 0.54, 1.05, panelDiagnostic);
            }
            if (computed.showOverflowPreview) {
                const QList<QPolygonF> overflowPolygons = redbeamPanelOverflowPath(computed, cell).toSubpathPolygons();
                for (const QPolygonF &polygon : overflowPolygons) {
                    addPolygonAnnotation(polygon, fillColor, overflowStrokeColor, cell.stockKind == QStringLiteral("full") ? QStringLiteral("Panel Overflow") : QStringLiteral("Half Panel Overflow"), QStringLiteral("redbeam-layout-panel-overflow"), 0.34, 1.25, panelDiagnostic);
                }
            }
            ++panelCellIndex;
        }
    }

    QSet<QString> bakedConnectorKeys;
    for (const RedbeamBafflePiece &piece : std::as_const(computed.pieces)) {
        const QColor baseColor = redbeamScopedPieceColor(scope, piece.family);
        const QString familyName = redbeamPieceFractionLabel(piece.stockFraction);
        addLineAnnotation(piece.insideSegment, baseColor, 1.0, familyName, QStringLiteral("redbeam-layout-baffle"));
        if (computed.showOverflowPreview && piece.fullSegment.length() > piece.insideSegment.length() + 0.5) {
            const QLineF leadingOverflow(piece.fullSegment.p1(), piece.insideSegment.p1());
            const QLineF trailingOverflow(piece.insideSegment.p2(), piece.fullSegment.p2());
            if (redbeamShouldShowOverflowSegment(computed, leadingOverflow)) {
                addLineAnnotation(leadingOverflow, baseColor, 0.28, familyName + QStringLiteral(" Overflow"), QStringLiteral("redbeam-layout-baffle-overflow"));
            }
            if (redbeamShouldShowOverflowSegment(computed, trailingOverflow)) {
                addLineAnnotation(trailingOverflow, baseColor, 0.28, familyName + QStringLiteral(" Overflow"), QStringLiteral("redbeam-layout-baffle-overflow"));
            }
        }
        if (computed.showJoiners) {
            for (const QPointF &jointPoint : piece.jointPoints) {
                addDiamondAnnotation(jointPoint, redbeamJoinerColor(scope), QStringLiteral("Joiner"), QStringLiteral("redbeam-layout-joint"));
            }
        }
        if (computed.showEndCaps && piece.startCap) {
            addDotAnnotation(piece.insideSegment.p1(), redbeamEndCapColor(scope), Okular::GeomAnnotation::InscribedCircle, QStringLiteral("End Cap"), QStringLiteral("redbeam-layout-endcap"));
        }
        if (computed.showEndCaps && piece.endCap) {
            addDotAnnotation(piece.insideSegment.p2(), redbeamEndCapColor(scope), Okular::GeomAnnotation::InscribedCircle, QStringLiteral("End Cap"), QStringLiteral("redbeam-layout-endcap"));
        }
        if (computed.showConnectors) {
            for (const QPointF &connectorPoint : piece.connectorPoints) {
                const QString connectorKey = redbeamConnectorPointKey(connectorPoint);
                if (bakedConnectorKeys.contains(connectorKey)) {
                    continue;
                }
                bakedConnectorKeys.insert(connectorKey);
                addDotAnnotation(connectorPoint, redbeamConnectorColor(scope), Okular::GeomAnnotation::InscribedSquare, QStringLiteral("Connector"), QStringLiteral("redbeam-layout-connector"));
            }
        }
    }
    }

    scope.parameters[QStringLiteral("layoutPreviewActive")] = QStringLiteral("false");
    m_store->updateScope(scope);
    persistManagedAnnotations();
    redbeamScopeLog(QStringLiteral("bake-layout scopeId=%1 pages=%2 baked=%3").arg(scopeId).arg(layouts.size()).arg(bakedCount));
    if (m_pageView) {
        m_pageView->displayMessage(i18n("Layout baked."), i18n("Baked %1 layout presentation items across %2 page(s) for this scope.", bakedCount, layouts.size()), PageViewMessage::Info, 4500);
    }
    refreshScopeViews();
}

bool RedbeamScopePanel::runLayoutForScope(const QString &scopeId, bool activatePreview)
{
    redbeamScopeLog(QStringLiteral("run-layout-enter scopeId=%1 activatePreview=%2").arg(scopeId, activatePreview ? QStringLiteral("true") : QStringLiteral("false")));

    if (!m_store || !m_document) {
        return false;
    }

    RedbeamScopeDefinition scope = scopeFromWidgets(scopeId);
    const QString documentPath = m_store ? m_store->documentPath() : QString();
    const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scopeId, scope, documentPath);
    if (!calculation.isComplete()) {
        const QString reason = redbeamLayoutFailureMessage(m_document, scopeId, scope, documentPath, &calculation);
        m_layoutFailureMessages[scopeId] = reason;
        refreshScopeWidgetSummaries();
        redbeamScopeLog(QStringLiteral("run-layout-abort scopeId=%1 reason=%2").arg(scopeId, reason));
        if (m_pageView && activatePreview) {
            m_pageView->displayMessage(i18n("Layout cannot run."), reason, PageViewMessage::Warning, 6500);
        }
        return false;
    }
    const QList<RedbeamComputedLayout> &layouts = calculation.layouts;

    m_layoutFailureMessages.remove(scopeId);
    refreshScopeWidgetSummaries();

    if (activatePreview) {
        scope.parameters[QStringLiteral("layoutPreviewActive")] = QStringLiteral("true");
        m_runningLayoutPreviewRefresh = true;
        m_store->updateScope(scope);
        m_runningLayoutPreviewRefresh = false;
    }

    const RedbeamComputedLayout &firstLayout = layouts.constFirst();
    const RedbeamQuantitySummary summary = redbeamQuantitySummaryForLayouts(layouts);
    QStringList panelFingerprints;
    int panelHalfLengthFitCount = 0;
    int panelHalfWidthFitCount = 0;
    int panelFullStockCount = 0;
    int panelHalfLengthStockCount = 0;
    int panelHalfWidthStockCount = 0;
    int panelFullCutCount = 0;
    int panelFullCutNearHalfCount = 0;
    if (firstLayout.productType == QStringLiteral("Panels")) {
        for (const RedbeamComputedLayout &layout : std::as_const(layouts)) {
            const QString panelFingerprint = redbeamPanelLayoutFingerprint(layout, scopeId);
            panelFingerprints.append(QStringLiteral("%1:%2").arg(layout.page).arg(panelFingerprint.isEmpty() ? QStringLiteral("n/a") : panelFingerprint));
            int panelCellIndex = 0;
            for (const RedbeamPanelCell &cell : std::as_const(layout.panelCells)) {
                if (cell.halfLengthFit) {
                    ++panelHalfLengthFitCount;
                }
                if (cell.halfWidthFit) {
                    ++panelHalfWidthFitCount;
                }
                if (cell.stockKind == QStringLiteral("half-length")) {
                    ++panelHalfLengthStockCount;
                } else if (cell.stockKind == QStringLiteral("half-width")) {
                    ++panelHalfWidthStockCount;
                } else {
                    ++panelFullStockCount;
                }
                const bool fullCutPanel = cell.stockKind == QStringLiteral("full") && cell.coverageFraction < 0.985;
                if (fullCutPanel) {
                    ++panelFullCutCount;
                }

                const QString cellDiagnostic = redbeamPanelCellDiagnosticText(cell, panelFingerprint, layout.page, panelCellIndex);
                redbeamScopeLog(QStringLiteral("panel-cell-diagnostic scopeId=%1 %2").arg(scopeId, cellDiagnostic));
                if (cell.stockKind == QStringLiteral("half-width")) {
                    redbeamScopeLog(QStringLiteral("panel-cell-half-width-choice scopeId=%1 %2").arg(scopeId, cellDiagnostic));
                }

                const bool nearHalf = cell.coverageFraction <= 0.65 || qMin(cell.halfLengthUncoveredFraction, cell.halfWidthUncoveredFraction) <= 0.08;
                if (fullCutPanel && nearHalf) {
                    ++panelFullCutNearHalfCount;
                    redbeamScopeLog(QStringLiteral("panel-cell-full-reason scopeId=%1 %2").arg(scopeId, cellDiagnostic));
                }
                ++panelCellIndex;
            }
        }
    }
    QString runLayoutMessage = QStringLiteral("run-layout-result scopeId=%1 pages=%2 pageList=%3 spacingFeet=%4 stockLengthFeet=%5 pieces=%6 netLF=%7 netSF=%8 theoreticalFLE=%9 orderStock=%10 connectorsUnique=%11 connectorsPiece=%12 endCaps=%13 joiners=%14 mix=%15 overflow=%16 preview=%17 panelFingerprint=%18")
                                   .arg(scopeId)
                                   .arg(layouts.size())
                                   .arg(redbeamLayoutPagesText(layouts))
                                   .arg(firstLayout.spacingFeet, 0, 'f', 4)
                                   .arg(firstLayout.stockLengthFeet, 0, 'f', 4)
                                   .arg(redbeamLayoutPieceCount(layouts))
                                   .arg(summary.netLinearFeet, 0, 'f', 2)
                                   .arg(summary.totalSquareFeet, 0, 'f', 2)
                                   .arg(summary.fullLengthEquivalentRaw, 0, 'f', 2)
                                   .arg(firstLayout.productType == QStringLiteral("Panels") ? summary.panelCount : summary.fullLengthEquivalentBaffles)
                                   .arg(redbeamRoundUpQuantity(summary.uniqueConnectorCount))
                                   .arg(redbeamRoundUpQuantity(summary.connectorCount))
                                   .arg(redbeamRoundUpQuantity(summary.endCapCount))
                                   .arg(redbeamRoundUpQuantity(summary.joinerCount))
                                   .arg(firstLayout.productType == QStringLiteral("Panels") ? redbeamPanelQuantityDetail(summary) : redbeamBaffleQuantityDetail(summary))
                                   .arg(firstLayout.showOverflowPreview ? QStringLiteral("true") : QStringLiteral("false"))
                                   .arg(scope.parameters.value(QStringLiteral("layoutPreviewActive")).toString())
                                   .arg(panelFingerprints.isEmpty() ? QStringLiteral("n/a") : panelFingerprints.join(QStringLiteral(",")));
    if (firstLayout.productType == QStringLiteral("Panels")) {
        runLayoutMessage += QStringLiteral(" panelStockFull=%1 panelStockHalfLength=%2 panelStockHalfWidth=%3 panelCutFull=%4 panelFullCutNearHalf=%5 panelHalfLengthFit=%6 panelHalfWidthFit=%7")
                                .arg(panelFullStockCount)
                                .arg(panelHalfLengthStockCount)
                                .arg(panelHalfWidthStockCount)
                                .arg(panelFullCutCount)
                                .arg(panelFullCutNearHalfCount)
                                .arg(panelHalfLengthFitCount)
                                .arg(panelHalfWidthFitCount);
    }
    redbeamScopeLog(runLayoutMessage);
    const QStringList warnings = redbeamLayoutDiagnosticWarnings(m_document, scopeId, m_store ? m_store->documentPath() : QString());
    if (!warnings.isEmpty()) {
        redbeamScopeLog(QStringLiteral("run-layout-warning scopeId=%1 warnings=%2").arg(scopeId, warnings.join(QStringLiteral(" | "))));
    }

    const RedbeamCommandResult recordedCalculation = redbeamRecordCalculation(
        m_store,
        redbeamCalculationCommandPayload(scope, calculation, documentPath, warnings, false));
    if (!recordedCalculation.ok) {
        redbeamScopeLog(QStringLiteral("run-layout-persistence-warning scopeId=%1 code=%2 reason=%3")
                            .arg(scopeId, recordedCalculation.errorCode, recordedCalculation.errorMessage));
        if (m_pageView && activatePreview) {
            m_pageView->displayMessage(i18n("Layout preview is not yet recorded."), recordedCalculation.errorMessage, PageViewMessage::Warning, 6500);
        }
    }

    if (m_pageView && activatePreview) {
        m_pageView->displayMessage(i18n("Live layout shown."), i18n("Rendered %1 page(s) with %2 layout items as a live Redbeam layer. It will regenerate from the embedded project payload when reopened.", layouts.size(), redbeamLayoutPieceCount(layouts)), PageViewMessage::Info, 5000);
    }
    return true;
}

void RedbeamScopePanel::rerunActiveLayoutPreviews()
{
    RedbeamOverlayManager::clearAll();
    if (!m_store || !m_document) {
        return;
    }

    QList<RedbeamOverlayManager::LineOverlay> lines;
    QList<RedbeamOverlayManager::DotOverlay> dots;
    QList<RedbeamOverlayManager::PolygonOverlay> polygons;
    QList<const Okular::Page *> dimmedPages;
    for (const RedbeamScopeDefinition &scope : m_store->scopes()) {
        const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, m_store ? m_store->documentPath() : QString());
        const QList<RedbeamComputedLayout> &layouts = calculation.layouts;
        for (const RedbeamComputedLayout &computed : std::as_const(layouts)) {
        const Okular::Page *page = m_document->page(computed.page);
        if (!page || computed.pageWidth <= 0.0 || computed.pageHeight <= 0.0) {
            continue;
        }
        if (computed.dimPageContent && !dimmedPages.contains(page)) {
            dimmedPages.append(page);
        }

        const auto appendLine = [&](const QLineF &segment, const QColor &color, qreal opacity, qreal width, bool dashed, qreal widthPdfPoints) {
            if (segment.length() <= 0.5) {
                return;
            }
            lines.append({page,
                          QLineF(segment.x1() / computed.pageWidth, segment.y1() / computed.pageHeight, segment.x2() / computed.pageWidth, segment.y2() / computed.pageHeight),
                          color,
                          opacity,
                          width,
                          dashed,
                          widthPdfPoints});
        };
        const auto panelPolygonForSegment = [&](const QLineF &segment) {
            QPolygonF polygon;
            const double length = segment.length();
            if (length <= 0.5 || computed.componentWidthPdfPoints <= 0.0 || computed.pageWidth <= 0.0 || computed.pageHeight <= 0.0) {
                return polygon;
            }
            const QPointF direction((segment.x2() - segment.x1()) / length, (segment.y2() - segment.y1()) / length);
            const QPointF normal(-direction.y(), direction.x());
            const QPointF half = normal * (computed.componentWidthPdfPoints * 0.5);
            const QPointF p1 = segment.p1() - half;
            const QPointF p2 = segment.p2() - half;
            const QPointF p3 = segment.p2() + half;
            const QPointF p4 = segment.p1() + half;
            polygon << QPointF(p1.x() / computed.pageWidth, p1.y() / computed.pageHeight)
                    << QPointF(p2.x() / computed.pageWidth, p2.y() / computed.pageHeight)
                    << QPointF(p3.x() / computed.pageWidth, p3.y() / computed.pageHeight)
                    << QPointF(p4.x() / computed.pageWidth, p4.y() / computed.pageHeight);
            return polygon;
        };
        const auto appendPanelPolygon = [&](const QLineF &segment, const QColor &fillColor, const QColor &strokeColor, qreal fillOpacity, qreal strokeOpacity, bool dashed) {
            const QPolygonF polygon = panelPolygonForSegment(segment);
            if (polygon.size() < 3) {
                return;
            }
            polygons.append({page, polygon, fillColor, strokeColor, fillOpacity, strokeOpacity, dashed ? 1.4 : 1.15, dashed});
        };
        const bool panelScope = computed.productType == QStringLiteral("Panels");
        const bool plankScope = computed.productType == QStringLiteral("Planks");
        const double panelCrossLength = qMax(2.0, computed.spacingFeet > 0.0 && computed.feetPerPdfPoint > 0.0 ? computed.spacingFeet / computed.feetPerPdfPoint : 0.0);
        const auto offsetSegment = [](const QLineF &segment, double offset) {
            const double length = segment.length();
            if (length <= 0.0 || qFuzzyIsNull(offset)) {
                return segment;
            }
            const QPointF direction((segment.x2() - segment.x1()) / length, (segment.y2() - segment.y1()) / length);
            const QPointF normal(-direction.y(), direction.x());
            return QLineF(segment.p1() + normal * offset, segment.p2() + normal * offset);
        };
        const auto appendComponentEdges = [&](const QLineF &segment, const QColor &color, qreal opacity, qreal width) {
            if (computed.componentWidthPdfPoints <= 0.0 || segment.length() <= 0.5) {
                return;
            }
            const double halfWidth = computed.componentWidthPdfPoints * 0.5;
            appendLine(offsetSegment(segment, -halfWidth), color, opacity, width, false, 0.0);
            appendLine(offsetSegment(segment, halfWidth), color, opacity, width, false, 0.0);
        };
        const auto appendPanelSeam = [&](const QPointF &point, const QLineF &axis, const QColor &color, qreal opacity) {
            if (!panelScope || axis.length() <= 0.0 || panelCrossLength <= 0.0) {
                return;
            }
            QLineF unit = axis;
            unit.setLength(1.0);
            const QPointF direction = unit.p2() - unit.p1();
            const QPointF normal(-direction.y(), direction.x());
            appendLine(QLineF(point - normal * (panelCrossLength * 0.5), point + normal * (panelCrossLength * 0.5)), color, opacity, 1.45, false, 0.0);
        };
        const auto appendPanelFootprint = [&](const QLineF &segment, const QColor &fillColor, const QColor &edgeColor, qreal fillOpacity, qreal edgeOpacity, bool dashed) {
            if (!panelScope || segment.length() <= 0.5 || computed.componentWidthPdfPoints <= 0.0) {
                return;
            }
            appendPanelPolygon(segment, fillColor, edgeColor, fillOpacity, edgeOpacity, dashed);
            appendComponentEdges(segment, edgeColor, edgeOpacity, dashed ? 1.35 : 1.15);
        };
        const auto appendPathPolygons = [&](const QPainterPath &path, const QColor &fillColor, const QColor &strokeColor, qreal fillOpacity, qreal strokeOpacity, qreal strokeWidth, bool dashed) {
            const QList<QPolygonF> pathPolygons = path.toSubpathPolygons();
            for (const QPolygonF &pdfPolygon : pathPolygons) {
                if (pdfPolygon.size() < 3) {
                    continue;
                }
                QPolygonF normalizedPolygon;
                for (const QPointF &point : pdfPolygon) {
                    normalizedPolygon << QPointF(point.x() / computed.pageWidth, point.y() / computed.pageHeight);
                }
                polygons.append({page, normalizedPolygon, fillColor, strokeColor, fillOpacity, strokeOpacity, strokeWidth, dashed});
            }
        };

        if (panelScope) {
            const QColor fillColor = redbeamScopePrimaryColor(scope);
            const QColor stockEdgeColor = redbeamShadeColor(fillColor, 0.42);
            const QColor installedEdgeColor = redbeamShadeColor(fillColor, 0.55);
            const QColor overflowEdgeColor = redbeamShadeColor(fillColor, 0.82);
            for (const RedbeamPanelCell &cell : std::as_const(computed.panelCells)) {
                const QPainterPath consumedStockPath = cell.stockPath.isEmpty() ? cell.fullPath : cell.stockPath;
                appendPathPolygons(consumedStockPath, fillColor, stockEdgeColor, 0.10, 0.72, 1.35, cell.stockKind != QStringLiteral("full"));
                appendPathPolygons(cell.clippedPath, fillColor, installedEdgeColor, 0.22, 0.94, 1.15, false);
                if (computed.showOverflowPreview) {
                    appendPathPolygons(redbeamPanelOverflowPath(computed, cell), fillColor, overflowEdgeColor, 0.14, 0.82, 1.35, true);
                }
            }
        }

        QSet<QString> previewConnectorKeys;
        for (const RedbeamBafflePiece &piece : std::as_const(computed.pieces)) {
            const QColor baseColor = redbeamScopedPieceColor(scope, piece.family);
            const QColor edgeColor = redbeamShadeColor(baseColor, panelScope ? 0.55 : 0.48);
            const qreal lineOpacity = panelScope ? 0.92 : (plankScope ? 0.68 : 1.0);
            const qreal lineWidth = panelScope ? 1.65 : (plankScope ? 2.0 : 1.8);
            const qreal physicalWidth = panelScope ? 0.0 : computed.componentWidthPdfPoints;
            if (panelScope) {
                appendPanelFootprint(piece.insideSegment, baseColor, edgeColor, 0.20, 0.90, false);
            }
            appendLine(piece.insideSegment, baseColor, lineOpacity, lineWidth, false, physicalWidth);
            if (panelScope) {
                appendPanelSeam(piece.insideSegment.p1(), piece.insideSegment, edgeColor, 0.92);
                appendPanelSeam(piece.insideSegment.p2(), piece.insideSegment, edgeColor, 0.92);
                for (const QPointF &jointPoint : piece.jointPoints) {
                    appendPanelSeam(jointPoint, piece.insideSegment, edgeColor, 0.92);
                }
            } else if (plankScope) {
                appendLine(piece.insideSegment, edgeColor, 0.90, 1.15, false, 0.0);
                appendComponentEdges(piece.insideSegment, edgeColor, 0.82, 1.15);
            }
            if (computed.showOverflowPreview && piece.fullSegment.length() > piece.insideSegment.length() + 0.5) {
                const qreal overflowOpacity = panelScope ? 0.30 : (plankScope ? 0.46 : 0.28);
                const QLineF leadingOverflow(piece.fullSegment.p1(), piece.insideSegment.p1());
                const QLineF trailingOverflow(piece.insideSegment.p2(), piece.fullSegment.p2());
                if (redbeamShouldShowOverflowSegment(computed, leadingOverflow)) {
                    if (panelScope) {
                        appendPanelFootprint(leadingOverflow, baseColor, edgeColor, overflowOpacity, 0.72, true);
                        appendPanelSeam(piece.fullSegment.p1(), piece.fullSegment, edgeColor, 0.68);
                    } else {
                        appendLine(leadingOverflow, baseColor, overflowOpacity, lineWidth, false, physicalWidth);
                        if (plankScope) {
                            // A bare hairline read as "missing"; give plank
                            // overflow the same body edges as installed runs.
                            appendComponentEdges(leadingOverflow, edgeColor, 0.60, 1.15);
                        }
                    }
                }
                if (redbeamShouldShowOverflowSegment(computed, trailingOverflow)) {
                    if (panelScope) {
                        appendPanelFootprint(trailingOverflow, baseColor, edgeColor, overflowOpacity, 0.72, true);
                        appendPanelSeam(piece.fullSegment.p2(), piece.fullSegment, edgeColor, 0.68);
                    } else {
                        appendLine(trailingOverflow, baseColor, overflowOpacity, lineWidth, false, physicalWidth);
                        if (plankScope) {
                            appendComponentEdges(trailingOverflow, edgeColor, 0.60, 1.15);
                        }
                    }
                }
            }
            if (computed.showJoiners) {
                for (const QPointF &jointPoint : piece.jointPoints) {
                    dots.append({page, QPointF(jointPoint.x() / computed.pageWidth, jointPoint.y() / computed.pageHeight), redbeamJoinerColor(scope), 0.95, 2.4, RedbeamOverlayManager::DotShape::Diamond});
                }
            }
            if (computed.showEndCaps && piece.startCap) {
                dots.append({page, QPointF(piece.insideSegment.x1() / computed.pageWidth, piece.insideSegment.y1() / computed.pageHeight), redbeamEndCapColor(scope), 0.95, 2.2, RedbeamOverlayManager::DotShape::Circle});
            }
            if (computed.showEndCaps && piece.endCap) {
                dots.append({page, QPointF(piece.insideSegment.x2() / computed.pageWidth, piece.insideSegment.y2() / computed.pageHeight), redbeamEndCapColor(scope), 0.95, 2.2, RedbeamOverlayManager::DotShape::Circle});
            }
            if (computed.showConnectors) {
                for (const QPointF &connectorPoint : piece.connectorPoints) {
                    const QString connectorKey = redbeamConnectorPointKey(connectorPoint);
                    if (previewConnectorKeys.contains(connectorKey)) {
                        continue;
                    }
                    previewConnectorKeys.insert(connectorKey);
                    dots.append({page, QPointF(connectorPoint.x() / computed.pageWidth, connectorPoint.y() / computed.pageHeight), redbeamConnectorColor(scope), 0.92, 2.0, RedbeamOverlayManager::DotShape::Square});
                }
            }
        }

        if (plankScope) {
            const QColor railColor = redbeamShadeColor(redbeamScopePrimaryColor(scope), 0.45);
            for (const RedbeamBafflePiece &railPiece : std::as_const(computed.railPieces)) {
                appendLine(railPiece.fullSegment, railColor, 0.86, 2.25, false, 0.0);
            }
        }
        }
    }

    RedbeamOverlayManager::setDocumentOverlay(m_document, lines, dots, polygons, dimmedPages);
}

QWidget *RedbeamScopePanel::buildScopePage(const RedbeamScopeDefinition &scope)
{
    auto *page = new QWidget(m_scopeStack);
    page->setObjectName(QStringLiteral("redbeamScopePage"));
    auto *pageLayout = new QHBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(m_workspacePresentation ? 8 : 0);

    auto *specificationPage = new QWidget(page);
    specificationPage->setObjectName(QStringLiteral("redbeamScopeSpecificationPanel"));
    auto *layout = new QVBoxLayout(specificationPage);
    layout->setContentsMargins(m_workspacePresentation ? 10 : 4, m_workspacePresentation ? 8 : 4, m_workspacePresentation ? 8 : 4, 4);
    layout->setSpacing(3);

    QVBoxLayout *bomLayout = nullptr;
    if (m_workspacePresentation) {
        auto *specificationScroll = new QScrollArea(page);
        specificationScroll->setObjectName(QStringLiteral("redbeamScopeSpecificationScroll"));
        specificationScroll->setWidgetResizable(true);
        specificationScroll->setFrameShape(QFrame::NoFrame);
        specificationScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        specificationScroll->setWidget(specificationPage);
        pageLayout->addWidget(specificationScroll, 3);

        auto *bomPage = new QWidget(page);
        bomPage->setObjectName(QStringLiteral("redbeamScopeBom"));
        bomLayout = new QVBoxLayout(bomPage);
        bomLayout->setContentsMargins(10, 4, 6, 4);
        bomLayout->setSpacing(4);
        pageLayout->addWidget(bomPage, 2);
    } else {
        pageLayout->addWidget(specificationPage);
    }

    auto *form = new QFormLayout();
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(3);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto *labelEdit = new QLineEdit(scope.label, page);
    labelEdit->setProperty("scopeId", scope.id);
    connect(labelEdit, &QLineEdit::editingFinished, this, &RedbeamScopePanel::scopeLabelEdited);
    form->addRow(i18n("Label"), labelEdit);

    auto *typeCombo = new QComboBox(page);
    typeCombo->addItem(i18n("Baffle"), QStringLiteral("Baffle"));
    typeCombo->addItem(i18n("Baffle Cassette"), QStringLiteral("Baffle Cassette"));
    typeCombo->addItem(i18n("Panels"), QStringLiteral("Panels"));
    typeCombo->addItem(i18n("Planks"), QStringLiteral("Planks"));
    typeCombo->addItem(i18n("Custom Assembly"), QStringLiteral("Custom Assembly"));
    const QString normalizedRawType = scope.type.trimmed().toLower();
    const bool isCustomAssembly = normalizedRawType == QLatin1String("custom assembly") || normalizedRawType == QLatin1String("custom_assembly");
    const QString currentProductType = isCustomAssembly ? QStringLiteral("Custom Assembly") : redbeamCanonicalProductType(scope.type);
    int currentTypeIndex = typeCombo->findData(currentProductType);
    if (currentTypeIndex < 0) {
        // Preserve unknown/legacy types instead of silently showing the first entry.
        typeCombo->addItem(currentProductType, currentProductType);
        currentTypeIndex = typeCombo->count() - 1;
    }
    typeCombo->setCurrentIndex(currentTypeIndex);
    typeCombo->setFocusPolicy(Qt::StrongFocus);
    typeCombo->setProperty("scopeId", scope.id);
    typeCombo->setProperty("parameterName", QStringLiteral("__scopeType"));
    connect(typeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &RedbeamScopePanel::scopeParameterEdited);
    form->addRow(i18n("Type"), typeCombo);

    auto *scopeColorButton = new QPushButton(page);
    const QColor scopeColor = redbeamScopePrimaryColor(scope);
    scopeColorButton->setText(scopeColor.name(QColor::HexRgb).toUpper());
    scopeColorButton->setFocusPolicy(Qt::NoFocus);
    scopeColorButton->setStyleSheet(QStringLiteral("text-align:left; padding:0 8px; min-height:30px; border-radius:6px; font-weight:600; background:%1; color:%2; border:1px solid palette(mid);").arg(scopeColor.name(), scopeColor.lightnessF() < 0.45 ? QStringLiteral("white") : QStringLiteral("black")));
    scopeColorButton->setProperty("scopeId", scope.id);
    connect(scopeColorButton, &QPushButton::clicked, this, &RedbeamScopePanel::chooseScopeColor);
    form->addRow(i18n("Color"), scopeColorButton);

    auto addTextField = [this, page, form, &scope](const QString &title, const QString &parameterName) {
        auto *edit = new QLineEdit(scope.parameters.value(parameterName).toString(), page);
        edit->setProperty("scopeId", scope.id);
        edit->setProperty("parameterName", parameterName);
        connect(edit, &QLineEdit::editingFinished, this, &RedbeamScopePanel::scopeParameterEdited);
        form->addRow(title, edit);
    };

    auto addMeasureField = [this, page, form, &scope](const QString &title, const QString &valueParameterName, const QString &unitParameterName) {
        auto *fieldWidget = new QWidget(page);
        auto *fieldLayout = new QHBoxLayout(fieldWidget);
        fieldLayout->setContentsMargins(0, 0, 0, 0);
        fieldLayout->setSpacing(3);

        auto *edit = new QLineEdit(scope.parameters.value(valueParameterName).toString(), fieldWidget);
        edit->setProperty("scopeId", scope.id);
        edit->setProperty("parameterName", valueParameterName);
        edit->setProperty("unitParameterName", unitParameterName);
        edit->setPlaceholderText(i18n("e.g. 9'-0\", 2500mm"));
        edit->setFocusPolicy(Qt::StrongFocus);
        connect(edit, &QLineEdit::editingFinished, this, &RedbeamScopePanel::scopeParameterEdited);
        fieldLayout->addWidget(edit, 1);

        QString unitValue = scope.parameters.value(unitParameterName).toString();
        if (unitValue.trimmed().isEmpty()) {
            unitValue = redbeamDefaultScopeParametersForType(scope.type).value(unitParameterName).toString();
        }
        auto *unitLabel = new QLabel(redbeamUnitBadgeText(unitValue), fieldWidget);
        unitLabel->setObjectName(QStringLiteral("interpretedUnitLabel"));
        unitLabel->setMinimumWidth(34);
        unitLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        unitLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        unitLabel->setToolTip(i18n("Interpreted unit: %1", redbeamUnitDisplayText(unitValue)));
        fieldLayout->addWidget(unitLabel, 0, Qt::AlignVCenter);

        form->addRow(title, fieldWidget);
    };

    const bool isPanelScope = redbeamIsPanelScope(scope);
    const bool isPlankScope = redbeamIsPlankScope(scope);
    const bool isCassetteScope = redbeamIsBaffleCassetteScope(scope);

    if (!isPanelScope && !isPlankScope) {
        auto *profileSizeWidget = new QWidget(page);
        auto *profileSizeLayout = new QHBoxLayout(profileSizeWidget);
        profileSizeLayout->setContentsMargins(0, 0, 0, 0);
        auto *profileWidthEdit = new QLineEdit(scope.parameters.value(QStringLiteral("profileWidthInches")).toString(), profileSizeWidget);
        profileWidthEdit->setPlaceholderText(i18n("Width"));
        profileWidthEdit->setProperty("scopeId", scope.id);
        profileWidthEdit->setProperty("parameterName", QStringLiteral("profileWidthInches"));
        connect(profileWidthEdit, &QLineEdit::editingFinished, this, &RedbeamScopePanel::scopeParameterEdited);
        profileSizeLayout->addWidget(profileWidthEdit);
        profileSizeLayout->addWidget(new QLabel(QStringLiteral("x"), profileSizeWidget));
        auto *profileHeightEdit = new QLineEdit(scope.parameters.value(QStringLiteral("profileHeightInches")).toString(), profileSizeWidget);
        profileHeightEdit->setPlaceholderText(i18n("Height"));
        profileHeightEdit->setProperty("scopeId", scope.id);
        profileHeightEdit->setProperty("parameterName", QStringLiteral("profileHeightInches"));
        connect(profileHeightEdit, &QLineEdit::editingFinished, this, &RedbeamScopePanel::scopeParameterEdited);
        profileSizeLayout->addWidget(profileHeightEdit);
        profileSizeLayout->addWidget(new QLabel(i18n("in."), profileSizeWidget));
        form->addRow(i18n("Profile"), profileSizeWidget);

        addMeasureField(i18n("Spacing OC"), QStringLiteral("spacing"), QStringLiteral("spacingUnit"));
        addMeasureField(i18n("Stock"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"));
        addMeasureField(isCassetteScope ? i18n("Backing Max") : i18n("Conn. Max"), QStringLiteral("maxConnectorSpacing"), QStringLiteral("maxConnectorSpacingUnit"));
        if (isCassetteScope) {
            addMeasureField(i18n("Cassette W"), QStringLiteral("cassetteWidth"), QStringLiteral("cassetteWidthUnit"));
        }
    } else if (isPanelScope) {
        addMeasureField(i18n("Panel W"), QStringLiteral("panelWidth"), QStringLiteral("panelWidthUnit"));
        addMeasureField(i18n("Panel L"), QStringLiteral("panelLength"), QStringLiteral("panelLengthUnit"));
        addMeasureField(i18n("Trim Stock"), QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"));
    } else if (isPlankScope) {
        addMeasureField(i18n("Plank W"), QStringLiteral("plankWidth"), QStringLiteral("plankWidthUnit"));
        addMeasureField(i18n("Reveal"), QStringLiteral("revealSpacing"), QStringLiteral("revealSpacingUnit"));
        addMeasureField(i18n("Spacing OC"), QStringLiteral("spacing"), QStringLiteral("spacingUnit"));
        addMeasureField(i18n("Stock"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"));
        addMeasureField(i18n("Rail Stock"), QStringLiteral("railLength"), QStringLiteral("railLengthUnit"));
        addMeasureField(i18n("Rail Min"), QStringLiteral("minRailSpacing"), QStringLiteral("minRailSpacingUnit"));
        addMeasureField(i18n("Rail Max"), QStringLiteral("maxRailSpacing"), QStringLiteral("maxRailSpacingUnit"));
        addMeasureField(i18n("Trim Stock"), QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"));
    }

    auto *displayRow = new QWidget(page);
    auto *displayLayout = new QGridLayout(displayRow);
    displayLayout->setContentsMargins(0, 0, 0, 0);
    displayLayout->setHorizontalSpacing(8);
    displayLayout->setVerticalSpacing(0);

    auto addVisibilityToggle = [this, page, &scope, displayLayout](const QString &label, const QString &parameterName, bool checked, const QString &toolTip, int row, int column) {
        auto *toggle = new QCheckBox(label, page);
        toggle->setChecked(checked);
        toggle->setProperty("scopeId", scope.id);
        toggle->setProperty("parameterName", parameterName);
        toggle->setToolTip(toolTip);
        connect(toggle, &QCheckBox::toggled, this, &RedbeamScopePanel::scopeParameterEdited);
        displayLayout->addWidget(toggle, row, column);
        return toggle;
    };
    addVisibilityToggle(i18n("Overflow"),
                        QStringLiteral("showOverflowPreview"),
                        scope.parameters.value(QStringLiteral("showOverflowPreview")).toString() != QStringLiteral("false"),
                        isPanelScope ? i18n("Show clipped portions of the fixed rectangular panel grid outside the boundary using translucent dashed previews.")
                                     : i18n("Show outside-boundary overage for partial pieces using a translucent version of the same color."),
                        0,
                        0);
    // Every product type gets the marker toggles; the layout engine honors the
    // stored parameters for all of them, only the creation defaults differ.
    addVisibilityToggle(i18n("Joiners"), QStringLiteral("showJoiners"), scope.parameters.value(QStringLiteral("showJoiners")).toString() != QStringLiteral("false"), i18n("Show or hide joiner markers in the live layout preview."), 1, 0);
    addVisibilityToggle(i18n("Caps"), QStringLiteral("showEndCaps"), scope.parameters.value(QStringLiteral("showEndCaps")).toString() != QStringLiteral("false"), i18n("Show or hide end-cap markers in the live layout preview."), 1, 1);
    addVisibilityToggle(isCassetteScope ? i18n("Backing") : i18n("Connectors"), QStringLiteral("showConnectors"), scope.parameters.value(QStringLiteral("showConnectors")).toString() != QStringLiteral("false"), i18n("Show or hide connector/backing-rail markers in the live layout preview."), 2, 0);
    form->addRow(QString(), displayRow);

    if (!isPanelScope) {
        auto *alignSeamsToggle = new QCheckBox(i18n("Align Seams Across Baffles"), page);
        alignSeamsToggle->setChecked(scope.parameters.value(QStringLiteral("alignSeams")).toString() == QStringLiteral("true"));
        alignSeamsToggle->setProperty("scopeId", scope.id);
        alignSeamsToggle->setProperty("parameterName", QStringLiteral("alignSeams"));
        alignSeamsToggle->setToolTip(i18n("Align joiner seams on lines perpendicular to the baffle direction so seams carry across adjacent baffles."));
        connect(alignSeamsToggle, &QCheckBox::toggled, this, &RedbeamScopePanel::scopeParameterEdited);
        form->addRow(QString(), alignSeamsToggle);
    }

    auto *yieldWidget = new QWidget(page);
    auto *yieldLayout = new QHBoxLayout(yieldWidget);
    yieldLayout->setContentsMargins(0, 0, 0, 0);
    yieldLayout->setSpacing(4);
    auto *yieldSlider = new QSlider(Qt::Horizontal, yieldWidget);
    yieldSlider->setRange(0, isPanelScope ? 1 : 3);
    yieldSlider->setTickInterval(1);
    yieldSlider->setTickPosition(QSlider::TicksBelow);
    const int currentYieldIndex = isPanelScope ? redbeamPanelGranularityIndex(scope.parameters.value(QStringLiteral("panelGranularity")).toString(QStringLiteral("full")))
                                               : redbeamYieldGranularityIndex(scope.parameters.value(QStringLiteral("yieldGranularity")).toString(QStringLiteral("full")));
    yieldSlider->setValue(currentYieldIndex);
    yieldSlider->setProperty("scopeId", scope.id);
    yieldSlider->setProperty("parameterName", isPanelScope ? QStringLiteral("panelGranularity") : QStringLiteral("yieldGranularity"));
    yieldSlider->setToolTip(isPanelScope ? i18n("Choose whether rectangular panel/module takeoff uses full panels only or may use half panels when either length-split or width-split halves fit.")
                                         : i18n("Choose the allowed linear stock yield fractions for baffle, baffle cassette, and plank products."));
    auto *yieldValueLabel = new QLabel(isPanelScope ? redbeamPanelGranularityLabelForIndex(currentYieldIndex) : redbeamYieldGranularityLabelForIndex(currentYieldIndex), yieldWidget);
    yieldValueLabel->setMinimumWidth(isPanelScope ? 125 : 28);
    yieldValueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(yieldSlider, &QSlider::valueChanged, this, [yieldValueLabel, isPanelScope](int value) {
        yieldValueLabel->setText(isPanelScope ? redbeamPanelGranularityLabelForIndex(value) : redbeamYieldGranularityLabelForIndex(value));
    });
    connect(yieldSlider, &QSlider::valueChanged, this, &RedbeamScopePanel::scopeParameterEdited);
    yieldLayout->addWidget(yieldSlider, 1);
    yieldLayout->addWidget(yieldValueLabel);
    form->addRow(isPanelScope ? i18n("Panel granularity") : i18n("Linear yield"), yieldWidget);

    layout->addLayout(form);

    auto *crudRow = new QHBoxLayout();
    auto *duplicateButton = new QToolButton(page);
    duplicateButton->setText(i18n("Duplicate"));
    duplicateButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    duplicateButton->setIcon(RedbeamIcons::icon(QStringLiteral("edit-copy")));
    duplicateButton->setToolTip(i18n("Duplicate this scope configuration."));
    duplicateButton->setAutoRaise(true);
    duplicateButton->setProperty("redbeamButton", true);
    duplicateButton->setProperty("scopeId", scope.id);
    connect(duplicateButton, &QToolButton::clicked, this, &RedbeamScopePanel::duplicateScope);
    crudRow->addWidget(duplicateButton);
    auto *deleteButton = new QToolButton(page);
    deleteButton->setText(i18n("Delete"));
    deleteButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    deleteButton->setIcon(RedbeamIcons::icon(QStringLiteral("edit-delete")));
    deleteButton->setToolTip(i18n("Remove this scope from the scope store. Existing annotations are left in place."));
    deleteButton->setAutoRaise(true);
    deleteButton->setProperty("redbeamButton", true);
    deleteButton->setProperty("redbeamDanger", true);
    deleteButton->setProperty("scopeId", scope.id);
    connect(deleteButton, &QToolButton::clicked, this, &RedbeamScopePanel::deleteScope);
    crudRow->addWidget(deleteButton);
    crudRow->addStretch();
    layout->addLayout(crudRow);

    bool layoutReady = false;
    if (m_document) {
        const QString documentPath = m_store ? m_store->documentPath() : QString();
        const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, documentPath);
        layoutReady = calculation.isComplete();
        if (layoutReady) {
            m_layoutFailureMessages.remove(scope.id);
        } else {
            m_layoutFailureMessages[scope.id] = redbeamLayoutFailureMessage(m_document, scope.id, scope, documentPath, &calculation);
        }
    }

    const QString initialStatusText = patternStatusText(scope.id);
    const bool initialLayoutFailure = m_layoutFailureMessages.contains(scope.id);
    const bool initialLayoutWarning = !initialLayoutFailure && initialStatusText.startsWith(i18n("Layout warning:"));
    auto *patternStatusLabel = new QLabel(initialStatusText, page);
    patternStatusLabel->setWordWrap(true);
    patternStatusLabel->setToolTip(initialStatusText);
    patternStatusLabel->setStyleSheet(redbeamLayoutStatusLabelStyle(initialLayoutFailure, initialLayoutWarning));
    layout->addWidget(patternStatusLabel);

    auto *actionRow = new QHBoxLayout();
    auto *bakeButton = new QToolButton(page);
    bakeButton->setText(i18n("Bake Layout"));
    bakeButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bakeButton->setIcon(RedbeamIcons::icon(QStringLiteral("dialog-ok-apply")));
    bakeButton->setProperty("scopeId", scope.id);
    bakeButton->setProperty("redbeamButton", true);
    bakeButton->setFocusPolicy(Qt::NoFocus);
    bakeButton->setEnabled(layoutReady);
    bakeButton->setToolTip(layoutReady ? i18n("Freeze the current automatic layout so cutout edits stop auto-regenerating it.") : initialStatusText);
    connect(bakeButton, &QToolButton::clicked, this, &RedbeamScopePanel::bakeLayout);
    actionRow->addWidget(bakeButton);
    auto *exportButton = new QToolButton(page);
    exportButton->setText(i18n("Export"));
    exportButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    exportButton->setIcon(RedbeamIcons::icon(QStringLiteral("document-export")));
    exportButton->setProperty("redbeamButton", true);
    exportButton->setFocusPolicy(Qt::NoFocus);
    exportButton->setToolTip(i18n("Create a Redbeam takeoff export report PDF and TSV sidecar for all scopes."));
    connect(exportButton, &QToolButton::clicked, this, &RedbeamScopePanel::exportTakeoffPackage);
    actionRow->addWidget(exportButton);
    actionRow->addStretch();
    layout->addLayout(actionRow);

    QVBoxLayout *quantityColumn = bomLayout ? bomLayout : layout;
    auto *bomHeaderRow = new QHBoxLayout();
    auto *bomLabel = new QLabel(i18n("BOM"), page);
    QFont bomFont = bomLabel->font();
    bomFont.setBold(true);
    bomLabel->setFont(bomFont);
    bomHeaderRow->addWidget(bomLabel);
    bomHeaderRow->addStretch();
    auto *copyBomButton = new QToolButton(page);
    copyBomButton->setText(i18n("Copy"));
    copyBomButton->setIcon(RedbeamIcons::icon(QStringLiteral("edit-copy")));
    copyBomButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    copyBomButton->setProperty("redbeamButton", true);
    copyBomButton->setFocusPolicy(Qt::NoFocus);
    connect(copyBomButton, &QPushButton::clicked, this, [this, scope]() {
        if (QClipboard *cb = QApplication::clipboard()) {
            cb->setText(quantityClipboardText(scope));
        }
    });
    bomHeaderRow->addWidget(copyBomButton);
    quantityColumn->addLayout(bomHeaderRow);

    auto *quantityTable = new QTableWidget(page);
    quantityTable->setObjectName(QStringLiteral("redbeamScopeQuantityTable"));
    quantityTable->setColumnCount(2);
    quantityTable->setHorizontalHeaderLabels({i18n("Item"), i18n("Qty")});
    quantityTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    quantityTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    quantityTable->verticalHeader()->setVisible(false);
    quantityTable->verticalHeader()->setDefaultSectionSize(m_workspacePresentation ? 18 : 20);
    quantityTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    quantityTable->setSelectionMode(QAbstractItemView::NoSelection);
    quantityTable->setFocusPolicy(Qt::NoFocus);
    quantityTable->setVerticalScrollBarPolicy(m_workspacePresentation ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    quantityTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    quantityTable->setMinimumHeight(120);
    quantityTable->setMaximumHeight(m_workspacePresentation ? QWIDGETSIZE_MAX : 230);
    refreshQuantityTable(scope, quantityTable);
    if (m_workspacePresentation) {
        const int headerHeight = qMax(22, quantityTable->horizontalHeader()->sizeHint().height());
        const int bodyHeight = quantityTable->rowCount() * quantityTable->verticalHeader()->defaultSectionSize();
        const int fullTableHeight = headerHeight + bodyHeight + quantityTable->frameWidth() * 2 + 2;
        quantityTable->setFixedHeight(fullTableHeight);
    }
    quantityColumn->addWidget(quantityTable);
    if (bomLayout) {
        bomLayout->addStretch();
    }

    QToolButton *markupToggle = nullptr;
    QWidget *markupSection = nullptr;
    QTableWidget *table = nullptr;
    if (!m_workspacePresentation) {
        markupToggle = new QToolButton(page);
        markupToggle->setText(i18n("Show Scope Markups"));
        markupToggle->setCheckable(true);
        markupToggle->setChecked(false);
        markupToggle->setArrowType(Qt::RightArrow);
        markupToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        markupToggle->setProperty("scopeId", scope.id);
        markupToggle->setFocusPolicy(Qt::NoFocus);
        connect(markupToggle, &QToolButton::toggled, this, &RedbeamScopePanel::toggleMarkupSection);
        layout->addWidget(markupToggle);

        markupSection = new QWidget(page);
        auto *markupSectionLayout = new QVBoxLayout(markupSection);
        markupSectionLayout->setContentsMargins(0, 0, 0, 0);
        markupSectionLayout->setSpacing(2);
        table = new QTableWidget(markupSection);
        table->setColumnCount(4);
        table->setHorizontalHeaderLabels({i18n("Page"), i18n("Kind"), i18n("Contents"), i18n("Annotation ID")});
        table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        table->verticalHeader()->setVisible(false);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        refreshMarkupTable(scope, table);
        markupSectionLayout->addWidget(table);
        markupSection->setVisible(false);
        layout->addWidget(markupSection);
    }

    QWidget *presentedPage = page;
    if (!m_workspacePresentation) {
        auto *scrollArea = new QScrollArea(m_scopeStack);
        scrollArea->setWidgetResizable(true);
        scrollArea->setWidget(page);
        presentedPage = scrollArea;
    }

    ScopeWidgets widgets;
    widgets.id = scope.id;
    widgets.page = presentedPage;
    widgets.labelEdit = labelEdit;
    widgets.yieldSlider = yieldSlider;
    widgets.patternStatusLabel = patternStatusLabel;
    widgets.layoutButton = nullptr;
    widgets.bakeButton = bakeButton;
    widgets.quantityTable = quantityTable;
    widgets.markupToggle = markupToggle;
    widgets.markupSection = markupSection;
    widgets.markupTable = table;
    m_scopeWidgets.append(widgets);
    return presentedPage;
}

QWidget *RedbeamScopePanel::buildEmptyScopePage() const
{
    auto *page = new QWidget(m_scopeStack);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    auto *title = new QLabel(i18n("No active scope"), page);
    title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    layout->addWidget(title);

    auto *body = new QLabel(i18n("Use the scope picker in the bottom toolbar to select a scope, or add one with the + button next to it."), page);
    body->setWordWrap(true);
    body->setStyleSheet(QStringLiteral("color: palette(mid);"));
    layout->addWidget(body);
    layout->addStretch();

    return page;
}

QString RedbeamScopePanel::currentToolBoxScopeId() const
{
    return m_activeScopeId;
}

void RedbeamScopePanel::rebuildToolBox()
{
    if (!m_scopeStack || !m_store) {
        return;
    }

    while (m_scopeStack->count() > 0) {
        QWidget *widget = m_scopeStack->widget(0);
        m_scopeStack->removeWidget(widget);
        widget->deleteLater();
    }
    m_scopeWidgets.clear();

    const QList<RedbeamScopeDefinition> scopes = m_store->scopes();
    QString targetScopeId = m_preferredScopeId.isEmpty() ? m_activeScopeId : m_preferredScopeId;
    RedbeamScopeDefinition activeScope = m_store->scopeById(targetScopeId);
    if (activeScope.id.isEmpty() && !scopes.isEmpty()) {
        activeScope = scopes.constFirst();
    }

    const QString previousActiveScopeId = m_activeScopeId;
    m_activeScopeId = activeScope.id;
    if (activeScope.id.isEmpty()) {
        updateNoActiveScopeHeader();
        m_scopeStack->addWidget(buildEmptyScopePage());
    } else {
        updateActiveScopeHeader(activeScope);
        m_scopeStack->addWidget(buildScopePage(activeScope));
    }
    m_scopeStack->setCurrentIndex(0);

    m_preferredScopeId.clear();
    if (previousActiveScopeId != m_activeScopeId) {
        Q_EMIT activeScopeChanged(m_activeScopeId);
    }
}

void RedbeamScopePanel::refreshScopeWidgetSummaries()
{
    if (!m_store || !m_scopeStack) {
        return;
    }
    if (m_activeScopeId.isEmpty()) {
        updateNoActiveScopeHeader();
        return;
    }
    for (ScopeWidgets &widgets : m_scopeWidgets) {
        RedbeamScopeDefinition scope = m_store->scopeById(widgets.id);
        if (scope.id.isEmpty()) {
            updateNoActiveScopeHeader();
            continue;
        }
        bool layoutReady = false;
        if (m_document) {
            const QString documentPath = m_store ? m_store->documentPath() : QString();
            const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, documentPath);
            layoutReady = calculation.isComplete();
            if (layoutReady) {
                m_layoutFailureMessages.remove(scope.id);
            } else {
                m_layoutFailureMessages[scope.id] = redbeamLayoutFailureMessage(m_document, scope.id, scope, documentPath, &calculation);
            }
        }
        const QString statusText = patternStatusText(scope.id);
        const bool hasLayoutFailure = m_layoutFailureMessages.contains(scope.id);
        const bool hasLayoutWarning = !hasLayoutFailure && statusText.startsWith(i18n("Layout warning:"));
        if (widgets.patternStatusLabel) {
            widgets.patternStatusLabel->setText(statusText);
            widgets.patternStatusLabel->setToolTip(statusText);
            widgets.patternStatusLabel->setStyleSheet(redbeamLayoutStatusLabelStyle(hasLayoutFailure, hasLayoutWarning));
        }
        if (widgets.layoutButton) {
            widgets.layoutButton->setEnabled(false);
            widgets.layoutButton->setToolTip(i18n("Layouts preview automatically when scope requirements are complete."));
        }
        if (widgets.bakeButton) {
            widgets.bakeButton->setEnabled(layoutReady);
            widgets.bakeButton->setToolTip(layoutReady ? i18n("Freeze the current automatic layout so cutout edits stop auto-regenerating it.") : statusText);
        }
        if (widgets.quantityTable) {
            refreshQuantityTable(scope, widgets.quantityTable);
        }
        if (widgets.markupTable) {
            refreshMarkupTable(scope, widgets.markupTable);
        }
        updateActiveScopeHeader(scope);
    }
}

void RedbeamScopePanel::updateActiveScopeHeader(const RedbeamScopeDefinition &scope)
{
    if (scope.id.isEmpty()) {
        updateNoActiveScopeHeader();
        return;
    }

    const RedbeamScopeListSummary summary = redbeamScopeListSummaryForDocument(m_document, scope.id);
    const QString title = scope.label.trimmed().isEmpty() ? i18n("Untitled Scope") : scope.label.trimmed();
    const QString meta = redbeamScopeListSecondaryText(scope, summary);
    const QColor scopeColor = redbeamScopePrimaryColor(scope);

    if (m_activeScopeTitleLabel) {
        m_activeScopeTitleLabel->setText(title);
        m_activeScopeTitleLabel->setToolTip(redbeamScopeListTooltipText(scope, summary));
    }
    if (m_activeScopeMetaLabel) {
        m_activeScopeMetaLabel->setText(meta.isEmpty() ? redbeamCanonicalProductType(scope.type) : meta);
        m_activeScopeMetaLabel->setToolTip(redbeamScopeListTooltipText(scope, summary));
    }
    if (m_activeScopeSwatch) {
        m_activeScopeSwatch->setStyleSheet(QStringLiteral("border: 1px solid palette(mid); border-radius: 7px; background: %1;").arg(scopeColor.name(QColor::HexRgb)));
        m_activeScopeSwatch->setToolTip(i18n("Scope color: %1", scopeColor.name(QColor::HexRgb).toUpper()));
    }
}

void RedbeamScopePanel::updateNoActiveScopeHeader()
{
    if (m_activeScopeTitleLabel) {
        m_activeScopeTitleLabel->setText(i18n("No active scope"));
        m_activeScopeTitleLabel->setToolTip(QString());
    }
    if (m_activeScopeMetaLabel) {
        m_activeScopeMetaLabel->setText(i18n("Select a scope from the bottom scope controls to edit configuration and quantities."));
        m_activeScopeMetaLabel->setToolTip(QString());
    }
    if (m_activeScopeSwatch) {
        m_activeScopeSwatch->setStyleSheet(QStringLiteral("border: 1px solid palette(mid); border-radius: 7px; background: transparent;"));
        m_activeScopeSwatch->setToolTip(QString());
    }
}

void RedbeamScopePanel::refreshQuantityTable(const RedbeamScopeDefinition &scope, QTableWidget *table)
{
    if (!table) {
        return;
    }

    table->setRowCount(0);
    int row = 0;
    const auto addRow = [table, &row](const QString &item, const QString &qty) {
        table->insertRow(row);
        table->setItem(row, 0, new QTableWidgetItem(item));
        table->setItem(row, 1, new QTableWidgetItem(qty));
        ++row;
    };
    const auto addUnavailableRows = [&addRow, &scope]() {
        const QString productType = redbeamCanonicalProductType(scope.type);
        if (productType == QStringLiteral("Panels")) {
            addRow(i18n("Total SF"), QStringLiteral("—"));
            addRow(i18n("Panels"), QStringLiteral("—"));
            addRow(i18n("Panel Mix"), QStringLiteral("—"));
            addRow(i18n("Trim LF"), QStringLiteral("—"));
            addRow(i18n("Trim Pieces"), QStringLiteral("—"));
        } else if (productType == QStringLiteral("Planks")) {
            addRow(i18n("Net LF"), QStringLiteral("—"));
            addRow(i18n("Total SF"), QStringLiteral("—"));
            addRow(i18n("Planks"), QStringLiteral("—"));
            addRow(i18n("Susp. Rails"), QStringLiteral("—"));
            addRow(i18n("Trim LF"), QStringLiteral("—"));
            addRow(i18n("Trim Pieces"), QStringLiteral("—"));
        } else if (productType == QStringLiteral("Baffle Cassette")) {
            addRow(i18n("Net LF"), QStringLiteral("—"));
            addRow(i18n("Total SF"), QStringLiteral("—"));
            addRow(i18n("Produced Stock Pieces"), QStringLiteral("—"));
            addRow(i18n("Placed Segments"), QStringLiteral("—"));
            addRow(i18n("Theoretical FLE"), QStringLiteral("—"));
            addRow(i18n("Piece Mix"), QStringLiteral("—"));
            addRow(i18n("Backing Points"), QStringLiteral("—"));
            addRow(i18n("Joiners"), QStringLiteral("—"));
        } else {
            addRow(i18n("Net LF"), QStringLiteral("—"));
            addRow(i18n("Total SF"), QStringLiteral("—"));
            addRow(i18n("Produced Stock Pieces"), QStringLiteral("—"));
            addRow(i18n("Placed Segments"), QStringLiteral("—"));
            addRow(i18n("Theoretical FLE"), QStringLiteral("—"));
            addRow(i18n("Piece Mix"), QStringLiteral("—"));
            addRow(i18n("Connector Points"), QStringLiteral("—"));
            addRow(i18n("End Caps"), QStringLiteral("—"));
            addRow(i18n("Joiners"), QStringLiteral("—"));
        }
    };

    const auto finalizeTable = [this, table]() {
        if (!m_workspacePresentation) {
            return;
        }
        constexpr int rowHeight = 17;
        table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        table->verticalHeader()->setDefaultSectionSize(rowHeight);
        for (int index = 0; index < table->rowCount(); ++index) {
            table->setRowHeight(index, rowHeight);
        }
        const int headerHeight = qMax(22, table->horizontalHeader()->sizeHint().height());
        table->setFixedHeight(headerHeight + table->rowCount() * rowHeight + 4);
    };

    if (!m_document) {
        addRow(i18n("Pages Ready"), QStringLiteral("—"));
        addUnavailableRows();
        finalizeTable();
        return;
    }

    const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, m_store ? m_store->documentPath() : QString());
    addRow(i18n("Pages Ready"), redbeamLayoutCoverageText(m_document, calculation, false));
    if (!calculation.isComplete()) {
        int blockedPages = 0;
        QString firstBlocker;
        for (int pageIndex : calculation.areaPages) {
            const QString blocker = calculation.pageBlockers.value(pageIndex);
            if (!blocker.isEmpty()) {
                ++blockedPages;
                if (firstBlocker.isEmpty()) {
                    firstBlocker = i18n("Page %1: %2", redbeamPageDisplayLabel(m_document, pageIndex), blocker);
                }
            }
        }
        if (blockedPages > 0) {
            addRow(i18n("Blocked pages"), QString::number(blockedPages));
            addRow(i18n("First issue"), firstBlocker);
        }
        addUnavailableRows();
        finalizeTable();
        return;
    }

    const QList<RedbeamComputedLayout> &layouts = calculation.layouts;
    const QString productType = layouts.constFirst().productType;
    const RedbeamQuantitySummary summary = redbeamQuantitySummaryForLayouts(layouts);
    const auto feetText = [](double feet) { return QString::number(feet, 'f', feet >= 100.0 ? 0 : 1); };
    if (productType == QStringLiteral("Panels")) {
        addRow(i18n("Total SF"), feetText(summary.totalSquareFeet));
        addRow(i18n("Panels"), QString::number(summary.panelCount));
        addRow(i18n("Panel Mix"), redbeamPanelQuantityDetail(summary));
        addRow(i18n("Trim LF"), feetText(summary.perimeterLinearFeet));
        addRow(i18n("Trim Pieces"), summary.perimeterTrimPieces > 0 ? QString::number(summary.perimeterTrimPieces) : QStringLiteral("—"));
    } else if (productType == QStringLiteral("Planks")) {
        addRow(i18n("Net LF"), feetText(summary.netLinearFeet));
        addRow(i18n("Total SF"), feetText(summary.totalSquareFeet));
        addRow(i18n("Planks"), QString::number(summary.plankCount));
        addRow(i18n("Susp. Rails"), summary.suspensionRailCount > 0 ? QString::number(summary.suspensionRailCount) : QStringLiteral("—"));
        addRow(i18n("Trim LF"), feetText(summary.perimeterLinearFeet));
        addRow(i18n("Trim Pieces"), summary.perimeterTrimPieces > 0 ? QString::number(summary.perimeterTrimPieces) : QStringLiteral("—"));
    } else if (productType == QStringLiteral("Baffle Cassette")) {
        addRow(i18n("Net LF"), feetText(summary.netLinearFeet));
        addRow(i18n("Total SF"), feetText(summary.totalSquareFeet));
        addRow(i18n("Produced Stock Pieces"), QString::number(summary.fullLengthEquivalentBaffles));
        addRow(i18n("Placed Segments"), QString::number(summary.placedPieceCount));
        addRow(i18n("Production Basis"), i18n("Fractions may share stock; placed separately"));
        addRow(i18n("Theoretical FLE"), QString::number(summary.fullLengthEquivalentRaw, 'f', 2));
        addRow(i18n("Piece Mix"), redbeamBaffleQuantityDetail(summary));
        addRow(i18n("Backing Points"), QString::number(redbeamRoundUpQuantity(summary.uniqueConnectorCount)));
        addRow(i18n("Joiners"), QString::number(redbeamRoundUpQuantity(summary.joinerCount)));
    } else {
        addRow(i18n("Net LF"), feetText(summary.netLinearFeet));
        addRow(i18n("Total SF"), feetText(summary.totalSquareFeet));
        addRow(i18n("Produced Stock Pieces"), QString::number(summary.fullLengthEquivalentBaffles));
        addRow(i18n("Placed Segments"), QString::number(summary.placedPieceCount));
        addRow(i18n("Production Basis"), i18n("Fractions may share stock; placed separately"));
        addRow(i18n("Theoretical FLE"), QString::number(summary.fullLengthEquivalentRaw, 'f', 2));
        addRow(i18n("Piece Mix"), redbeamBaffleQuantityDetail(summary));
        addRow(i18n("Connector Points"), QString::number(redbeamRoundUpQuantity(summary.uniqueConnectorCount)));
        addRow(i18n("End Caps"), QString::number(redbeamRoundUpQuantity(summary.endCapCount)));
        addRow(i18n("Joiners"), QString::number(redbeamRoundUpQuantity(summary.joinerCount)));
    }
    finalizeTable();
}

QString RedbeamScopePanel::quantityClipboardText(const RedbeamScopeDefinition &scope) const
{
    QStringList rows;
    rows << QStringLiteral("Item\tQty");
    const auto appendUnavailableRows = [&rows, &scope]() {
        const QString productType = redbeamCanonicalProductType(scope.type);
        if (productType == QStringLiteral("Panels")) {
            rows << i18n("Total SF\t—") << i18n("Panels\t—") << i18n("Panel Mix\t—") << i18n("Trim LF\t—") << i18n("Trim Pieces\t—");
        } else if (productType == QStringLiteral("Planks")) {
            rows << i18n("Net LF\t—") << i18n("Total SF\t—") << i18n("Planks\t—") << i18n("Susp. Rails\t—") << i18n("Trim LF\t—") << i18n("Trim Pieces\t—");
        } else if (productType == QStringLiteral("Baffle Cassette")) {
            rows << i18n("Net LF\t—") << i18n("Total SF\t—") << i18n("Produced Stock Pieces\t—") << i18n("Placed Segments\t—") << i18n("Theoretical FLE\t—") << i18n("Piece Mix\t—") << i18n("Backing Points\t—") << i18n("Joiners\t—");
        } else {
            rows << i18n("Net LF\t—") << i18n("Total SF\t—") << i18n("Produced Stock Pieces\t—") << i18n("Placed Segments\t—") << i18n("Theoretical FLE\t—") << i18n("Piece Mix\t—") << i18n("Connector Points\t—") << i18n("End Caps\t—") << i18n("Joiners\t—");
        }
    };

    if (!m_document) {
        rows << i18n("Pages Ready\t—");
        appendUnavailableRows();
        return rows.join(QLatin1Char('\n'));
    }

    const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, m_store ? m_store->documentPath() : QString());
    rows << i18n("Pages Ready\t%1", redbeamLayoutCoverageText(m_document, calculation, false));
    if (!calculation.isComplete()) {
        for (int pageIndex : calculation.areaPages) {
            const QString blocker = calculation.pageBlockers.value(pageIndex);
            if (!blocker.isEmpty()) {
                rows << i18n("Page %1\t%2", redbeamPageDisplayLabel(m_document, pageIndex), blocker);
            }
        }
        appendUnavailableRows();
        return rows.join(QLatin1Char('\n'));
    }

    const QList<RedbeamComputedLayout> &layouts = calculation.layouts;
    const QString productType = layouts.constFirst().productType;
    const RedbeamQuantitySummary summary = redbeamQuantitySummaryForLayouts(layouts);
    const auto feetText = [](double feet) { return QString::number(feet, 'f', feet >= 100.0 ? 0 : 1); };
    if (productType == QStringLiteral("Panels")) {
        rows << i18n("Total SF\t%1", feetText(summary.totalSquareFeet)) << i18n("Panels\t%1", summary.panelCount) << i18n("Panel Mix\t%1", redbeamPanelQuantityDetail(summary))
             << i18n("Trim LF\t%1", feetText(summary.perimeterLinearFeet))
             << i18n("Trim Pieces\t%1", summary.perimeterTrimPieces > 0 ? QString::number(summary.perimeterTrimPieces) : QStringLiteral("—"));
    } else if (productType == QStringLiteral("Planks")) {
        rows << i18n("Net LF\t%1", feetText(summary.netLinearFeet)) << i18n("Total SF\t%1", feetText(summary.totalSquareFeet)) << i18n("Planks\t%1", summary.plankCount)
             << i18n("Susp. Rails\t%1", summary.suspensionRailCount > 0 ? QString::number(summary.suspensionRailCount) : QStringLiteral("—")) << i18n("Trim LF\t%1", feetText(summary.perimeterLinearFeet))
             << i18n("Trim Pieces\t%1", summary.perimeterTrimPieces > 0 ? QString::number(summary.perimeterTrimPieces) : QStringLiteral("—"));
    } else if (productType == QStringLiteral("Baffle Cassette")) {
        rows << i18n("Net LF\t%1", feetText(summary.netLinearFeet)) << i18n("Total SF\t%1", feetText(summary.totalSquareFeet)) << i18n("Produced Stock Pieces\t%1", summary.fullLengthEquivalentBaffles)
             << i18n("Placed Segments\t%1", summary.placedPieceCount) << i18n("Production Basis\tFractions may share stock; placed separately")
             << i18n("Theoretical FLE\t%1", QString::number(summary.fullLengthEquivalentRaw, 'f', 2)) << i18n("Piece Mix\t%1", redbeamBaffleQuantityDetail(summary))
             << i18n("Backing Points\t%1", redbeamRoundUpQuantity(summary.uniqueConnectorCount)) << i18n("Joiners\t%1", redbeamRoundUpQuantity(summary.joinerCount));
    } else {
        rows << i18n("Net LF\t%1", feetText(summary.netLinearFeet)) << i18n("Total SF\t%1", feetText(summary.totalSquareFeet)) << i18n("Produced Stock Pieces\t%1", summary.fullLengthEquivalentBaffles)
             << i18n("Placed Segments\t%1", summary.placedPieceCount) << i18n("Production Basis\tFractions may share stock; placed separately")
             << i18n("Theoretical FLE\t%1", QString::number(summary.fullLengthEquivalentRaw, 'f', 2)) << i18n("Piece Mix\t%1", redbeamBaffleQuantityDetail(summary))
             << i18n("Connector Points\t%1", redbeamRoundUpQuantity(summary.uniqueConnectorCount)) << i18n("End Caps\t%1", redbeamRoundUpQuantity(summary.endCapCount)) << i18n("Joiners\t%1", redbeamRoundUpQuantity(summary.joinerCount));
    }
    return rows.join(QLatin1Char('\n'));
}

namespace
{
struct RedbeamExportColumnPlan {
    QVector<RedbeamTakeoffExport::TableColumn> columns;
    QStringList quantityKeys;
};

struct RedbeamExportBakedCounts {
    int primaryCount = 0;
    int connectorCount = 0;
    int endCapCount = 0;
    int joinerCount = 0;
    bool hasLayoutQuantity = false;
};

static QString redbeamExportNumber(double value, int decimals)
{
    if (!std::isfinite(value)) {
        return QStringLiteral("—");
    }
    if (decimals <= 0) {
        return QString::number(value, 'f', 0);
    }
    return QString::number(value, 'f', decimals);
}

static QString redbeamExportSquareFeetText(double squareFeet)
{
    return redbeamExportNumber(squareFeet, squareFeet >= 100.0 ? 0 : 1);
}

static QString redbeamExportFeetLabel(double feet)
{
    if (feet <= 0.0 || !std::isfinite(feet)) {
        return QString();
    }
    const double inches = feet * 12.0;
    if (feet < 1.0 || qAbs(inches - std::round(inches)) < 0.01) {
        if (qAbs(inches - std::round(inches)) < 0.01) {
            return i18n("%1 in", QString::number(std::round(inches), 'f', 0));
        }
    }
    if (qAbs(feet - std::round(feet)) < 0.01) {
        return i18n("%1 ft", QString::number(std::round(feet), 'f', 0));
    }
    return i18n("%1 ft", QString::number(feet, 'f', 2));
}

static QString redbeamExportMeasureLabel(const RedbeamScopeDefinition &scope, const QString &valueParameter, const QString &unitParameter)
{
    double feet = 0.0;
    if (!redbeamMeasureParameterToFeet(scope, valueParameter, unitParameter, &feet)) {
        return QString();
    }
    return redbeamExportFeetLabel(feet);
}

static QString redbeamExportSizeLabel(const RedbeamScopeDefinition &scope, const QString &firstValue, const QString &firstUnit, const QString &secondValue, const QString &secondUnit)
{
    const QString first = redbeamExportMeasureLabel(scope, firstValue, firstUnit);
    const QString second = redbeamExportMeasureLabel(scope, secondValue, secondUnit);
    if (first.isEmpty() && second.isEmpty()) {
        return QString();
    }
    if (first.isEmpty()) {
        return second;
    }
    if (second.isEmpty()) {
        return first;
    }
    return i18nc("component size", "%1 × %2", first, second);
}

static QString redbeamExportColumnLabel(const QString &base, const QString &size)
{
    return size.isEmpty() ? base : i18nc("takeoff export column with size", "%1 (%2)", base, size);
}

static RedbeamExportColumnPlan redbeamExportColumnPlanForScope(const RedbeamScopeDefinition &scope)
{
    RedbeamExportColumnPlan plan;
    const auto addColumn = [&plan](const QString &key, const QString &label) {
        plan.columns.append({key, label});
        if (key != QStringLiteral("page")) {
            plan.quantityKeys.append(key);
        }
    };

    const QString productType = redbeamCanonicalProductType(scope.type);
    addColumn(QStringLiteral("page"), i18n("Page"));
    addColumn(QStringLiteral("sf"), i18n("SF"));

    if (productType == QStringLiteral("Panels")) {
        addColumn(QStringLiteral("primary"), redbeamExportColumnLabel(i18n("Panels"), redbeamExportSizeLabel(scope, QStringLiteral("panelWidth"), QStringLiteral("panelWidthUnit"), QStringLiteral("panelLength"), QStringLiteral("panelLengthUnit"))));
        if (!redbeamExportMeasureLabel(scope, QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit")).isEmpty()) {
            addColumn(QStringLiteral("trim"), redbeamExportColumnLabel(i18n("Trim Pieces"), redbeamExportMeasureLabel(scope, QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"))));
        }
    } else if (productType == QStringLiteral("Planks")) {
        addColumn(QStringLiteral("primary"), redbeamExportColumnLabel(i18n("Planks"), redbeamExportSizeLabel(scope, QStringLiteral("plankWidth"), QStringLiteral("plankWidthUnit"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"))));
        if (!redbeamExportMeasureLabel(scope, QStringLiteral("railLength"), QStringLiteral("railLengthUnit")).isEmpty()) {
            addColumn(QStringLiteral("suspensionRails"), redbeamExportColumnLabel(i18n("Suspension Rails"), redbeamExportMeasureLabel(scope, QStringLiteral("railLength"), QStringLiteral("railLengthUnit"))));
        }
        if (!redbeamExportMeasureLabel(scope, QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit")).isEmpty()) {
            addColumn(QStringLiteral("trim"), redbeamExportColumnLabel(i18n("Trim Pieces"), redbeamExportMeasureLabel(scope, QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"))));
        }
    } else if (productType == QStringLiteral("Baffle Cassette")) {
        addColumn(QStringLiteral("primary"), redbeamExportColumnLabel(i18n("Stock Pieces"), redbeamExportMeasureLabel(scope, QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"))));
        addColumn(QStringLiteral("connector"), i18n("Backing Points"));
        addColumn(QStringLiteral("joiner"), i18n("Joiners"));
    } else {
        addColumn(QStringLiteral("primary"), redbeamExportColumnLabel(i18n("Stock Pieces"), redbeamExportMeasureLabel(scope, QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"))));
        addColumn(QStringLiteral("connector"), i18n("Connector Points"));
        addColumn(QStringLiteral("endCap"), i18n("End Caps"));
        addColumn(QStringLiteral("joiner"), i18n("Joiners"));
    }
    return plan;
}

static QString redbeamExportPageLabel(Okular::Document *document, int pageIndex)
{
    return redbeamPageDisplayLabel(document, pageIndex);
}

static bool redbeamExportIsBakedLayoutQuantityAnnotation(const Okular::Annotation *annotation)
{
    if (!annotation || isRedbeamPreviewAnnotation(annotation) || isRedbeamPayloadAnnotation(annotation)) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-panel")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-joint"))
        || uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-connector"));
}

static QList<int> redbeamExportRelevantPagesForScope(Okular::Document *document, const QString &scopeId)
{
    QSet<int> pages;
    if (!document) {
        return {};
    }
    for (uint pageIndex = 0; pageIndex < document->pages(); ++pageIndex) {
        const Okular::Page *page = document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!annotationBelongsToScope(annotation, scopeId) || isRedbeamPreviewAnnotation(annotation) || isRedbeamPayloadAnnotation(annotation)) {
                continue;
            }
            const QString uniqueName = annotation->uniqueName();
            if (uniqueName.startsWith(QStringLiteral("redbeam-area-")) || redbeamExportIsBakedLayoutQuantityAnnotation(annotation)) {
                pages.insert(static_cast<int>(pageIndex));
                break;
            }
        }
    }

    QList<int> sortedPages = pages.values();
    std::sort(sortedPages.begin(), sortedPages.end());
    return sortedPages;
}

static RedbeamExportBakedCounts redbeamExportBakedCountsForPage(Okular::Document *document, const QString &scopeId, int pageIndex, const QString &productType)
{
    RedbeamExportBakedCounts counts;
    const Okular::Page *page = document ? document->page(pageIndex) : nullptr;
    if (!page) {
        return counts;
    }
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (!annotationBelongsToScope(annotation, scopeId) || !redbeamExportIsBakedLayoutQuantityAnnotation(annotation)) {
            continue;
        }
        const QString uniqueName = annotation->uniqueName();
        if (productType == QStringLiteral("Panels")) {
            if (uniqueName.startsWith(QStringLiteral("redbeam-layout-panel-scope-"))) {
                ++counts.primaryCount;
                counts.hasLayoutQuantity = true;
            }
        } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle-scope-"))) {
            ++counts.primaryCount;
            counts.hasLayoutQuantity = true;
        } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-connector-scope-"))) {
            ++counts.connectorCount;
            counts.hasLayoutQuantity = true;
        } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap-scope-"))) {
            ++counts.endCapCount;
            counts.hasLayoutQuantity = true;
        } else if (uniqueName.startsWith(QStringLiteral("redbeam-layout-joint-scope-"))) {
            ++counts.joinerCount;
            counts.hasLayoutQuantity = true;
        }
    }
    return counts;
}

static int redbeamExportSummaryValueForKey(const RedbeamQuantitySummary &summary, const QString &key, const QString &productType)
{
    if (key == QStringLiteral("primary")) {
        if (productType == QStringLiteral("Panels")) {
            return summary.panelCount;
        }
        if (productType == QStringLiteral("Planks")) {
            return summary.plankCount;
        }
        return summary.fullLengthEquivalentBaffles;
    }
    if (key == QStringLiteral("trim")) {
        return summary.perimeterTrimPieces;
    }
    if (key == QStringLiteral("suspensionRails")) {
        return summary.suspensionRailCount;
    }
    if (key == QStringLiteral("connector")) {
        return redbeamRoundUpQuantity(summary.uniqueConnectorCount);
    }
    if (key == QStringLiteral("endCap")) {
        return redbeamRoundUpQuantity(summary.endCapCount);
    }
    if (key == QStringLiteral("joiner")) {
        return redbeamRoundUpQuantity(summary.joinerCount);
    }
    return 0;
}

static int redbeamExportBakedValueForKey(const RedbeamExportBakedCounts &counts, const QString &key)
{
    if (key == QStringLiteral("primary")) {
        return counts.primaryCount;
    }
    if (key == QStringLiteral("connector")) {
        return counts.connectorCount;
    }
    if (key == QStringLiteral("endCap")) {
        return counts.endCapCount;
    }
    if (key == QStringLiteral("joiner")) {
        return counts.joinerCount;
    }
    return 0;
}

static QImage redbeamExportRenderPageImage(Okular::Document *document, Okular::DocumentObserver *observer, int pageIndex, QString *errorMessage)
{
    if (errorMessage) {
        errorMessage->clear();
    }
    const Okular::Page *page = document ? document->page(pageIndex) : nullptr;
    if (!document || !observer || !page) {
        if (errorMessage) {
            *errorMessage = i18n("missing document, observer, or page");
        }
        return QImage();
    }

    const double pageWidth = qMax(1.0, page->width());
    const double pageHeight = qMax(1.0, page->height());
    constexpr int MaxRenderedPageWidth = 1600;
    constexpr int MaxRenderedPageHeight = 2100;
    const double scale = qMin(MaxRenderedPageWidth / pageWidth, MaxRenderedPageHeight / pageHeight);
    const int imageWidth = qMax(1, qRound(pageWidth * scale));
    const int imageHeight = qMax(1, qRound(pageHeight * scale));

    document->requestPixmaps({new Okular::PixmapRequest(observer, pageIndex, imageWidth, imageHeight, 1.0, 0, Okular::PixmapRequest::NoFeature)}, Okular::Document::NoOption);
    if (!page->hasPixmap(observer, imageWidth, imageHeight)) {
        if (errorMessage) {
            *errorMessage = i18n("page pixmap was not generated for %1 × %2", imageWidth, imageHeight);
        }
        return QImage();
    }

    QImage image(imageWidth, imageHeight, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    const int flags = PagePainter::Accessibility | PagePainter::Highlights | PagePainter::Annotations;
    PagePainter::paintPageOnPainter(&painter, page, observer, flags, imageWidth, imageHeight, QRect(0, 0, imageWidth, imageHeight));
    painter.end();
    return image;
}

static RedbeamTakeoffExport::Package redbeamBuildTakeoffExportPackage(Okular::Document *document, RedbeamScopeStore *store, Okular::DocumentObserver *renderObserver)
{
    RedbeamTakeoffExport::Package package;
    package.sourceDocumentPath = store ? store->documentPath() : QString();
    package.generatedAtText = QDateTime::currentDateTime().toString(Qt::ISODate);
    package.warnings << i18n("v1 renders relevant drawing pages as raster pages in the report PDF. Byte-preserving extraction/merge of original PDF pages is not implemented yet.");

    if (!document || !store) {
        package.warnings << i18n("No open document was available for export.");
        return package;
    }

    QSet<int> relevantDrawingPages;
    QHash<int, QStringList> pageScopeTitles;

    for (const RedbeamScopeDefinition &scope : store->scopes()) {
        if (scope.id.isEmpty()) {
            continue;
        }
        const QString productType = redbeamCanonicalProductType(scope.type);
        const RedbeamExportColumnPlan plan = redbeamExportColumnPlanForScope(scope);
        RedbeamTakeoffExport::ScopeTable table;
        table.scopeId = scope.id;
        table.scopeLabel = scope.label.trimmed().isEmpty() ? i18n("Untitled Scope") : scope.label.trimmed();
        table.productType = productType;
        table.title = i18nc("takeoff export scope title", "%1 — %2", table.scopeLabel, productType);
        table.columns = plan.columns;

        const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(document, scope.id, scope, store->documentPath());
        QVector<double> bakedTotals;
        bakedTotals.resize(plan.quantityKeys.size());
        bool usedBakedFallback = false;
        bool hasBlockedPage = false;
        const QList<int> relevantPages = calculation.hasAreaPages() ? calculation.areaPages : redbeamExportRelevantPagesForScope(document, scope.id);
        for (int pageIndex : relevantPages) {
            relevantDrawingPages.insert(pageIndex);
            pageScopeTitles[pageIndex].append(table.title);
            QStringList cells;
            cells << redbeamExportPageLabel(document, pageIndex);
            const RedbeamComputedLayout *computed = nullptr;
            for (const RedbeamComputedLayout &candidate : calculation.layouts) {
                if (candidate.page == pageIndex) {
                    computed = &candidate;
                    break;
                }
            }
            if (calculation.hasAreaPages() && !calculation.isComplete()) {
                hasBlockedPage = true;
                const QString blocker = calculation.pageBlockers.value(pageIndex);
                cells << (blocker.isEmpty() ? i18n("Withheld: scope incomplete") : i18n("Blocked: %1", blocker));
                for (int keyIndex = 1; keyIndex < plan.quantityKeys.size(); ++keyIndex) {
                    cells << QStringLiteral("—");
                }
            } else if (computed) {
                const RedbeamQuantitySummary summary = redbeamQuantitySummaryForLayout(*computed);
                cells << redbeamExportSquareFeetText(summary.totalSquareFeet);
                for (int keyIndex = 1; keyIndex < plan.quantityKeys.size(); ++keyIndex) {
                    const QString key = plan.quantityKeys.at(keyIndex);
                    const int value = redbeamExportSummaryValueForKey(summary, key, productType);
                    cells << QString::number(value);
                }
            } else {
                const RedbeamExportBakedCounts baked = redbeamExportBakedCountsForPage(document, scope.id, pageIndex, productType);
                if (!baked.hasLayoutQuantity) {
                    continue;
                }
                usedBakedFallback = true;
                cells << QStringLiteral("—");
                for (int keyIndex = 1; keyIndex < plan.quantityKeys.size(); ++keyIndex) {
                    const int value = redbeamExportBakedValueForKey(baked, plan.quantityKeys.at(keyIndex));
                    cells << QString::number(value);
                    bakedTotals[keyIndex] += value;
                }
            }
            table.rows.append({cells, false});
        }

        if (calculation.isComplete()) {
            const RedbeamQuantitySummary totalSummary = redbeamQuantitySummaryForLayouts(calculation.layouts);
            QStringList totalCells;
            totalCells << i18n("Total");
            totalCells << redbeamExportSquareFeetText(totalSummary.totalSquareFeet);
            for (int keyIndex = 1; keyIndex < plan.quantityKeys.size(); ++keyIndex) {
                totalCells << QString::number(redbeamExportSummaryValueForKey(totalSummary, plan.quantityKeys.at(keyIndex), productType));
            }
            table.rows.append({totalCells, true});
            table.notes << i18n("Scope total uses one shared rollup across all %1 marked pages, including scope-wide fractional-stock pooling and rounding.", calculation.areaPages.size());
        } else if (!calculation.hasAreaPages() && !table.rows.isEmpty()) {
            QStringList totalCells;
            totalCells << i18n("Baked Total");
            for (int keyIndex = 0; keyIndex < plan.quantityKeys.size(); ++keyIndex) {
                totalCells << (keyIndex == 0 ? QStringLiteral("—") : QString::number(redbeamRoundUpQuantity(bakedTotals.at(keyIndex))));
            }
            table.rows.append({totalCells, true});
        } else if (hasBlockedPage) {
            table.notes << i18n("No total is shown because this scope is incomplete: %1", redbeamLayoutCoverageText(document, calculation, true));
        } else {
            table.notes << i18n("No area/layout quantity pages were found for this scope. Pattern-only pages are intentionally excluded.");
        }
        if (usedBakedFallback) {
            table.notes << i18n("This scope has no source Areas. Rows and the baked total came only from baked layout annotations; SF cannot be recomputed.");
        }
        package.scopes.append(table);
    }

    QList<int> drawingPages = relevantDrawingPages.values();
    std::sort(drawingPages.begin(), drawingPages.end());
    if (!drawingPages.isEmpty() && !renderObserver) {
        package.warnings << i18n("Relevant drawing pages were detected but could not be rendered because no document observer was available.");
    }
    for (int pageIndex : drawingPages) {
        QString renderError;
        RedbeamTakeoffExport::RenderedPage renderedPage;
        renderedPage.pageIndex = pageIndex;
        renderedPage.label = redbeamExportPageLabel(document, pageIndex);
        renderedPage.scopeTitles = pageScopeTitles.value(pageIndex);
        renderedPage.scopeTitles.removeDuplicates();
        renderedPage.image = redbeamExportRenderPageImage(document, renderObserver, pageIndex, &renderError);
        if (renderedPage.image.isNull()) {
            package.warnings << i18n("Could not render relevant drawing page %1: %2", renderedPage.label, renderError.isEmpty() ? i18n("unknown rendering error") : renderError);
            continue;
        }
        package.renderedPages.append(renderedPage);
    }
    return package;
}
} // namespace

void RedbeamScopePanel::exportTakeoffPackage()
{
    if (!m_store || !m_document) {
        QMessageBox::warning(this, i18n("Redbeam Takeoff Export"), i18n("Open a document before exporting Redbeam takeoff quantities."));
        return;
    }

    QStringList incompleteScopes;
    for (const RedbeamScopeDefinition &scope : m_store->scopes()) {
        if (scope.id.isEmpty()) {
            continue;
        }
        const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, m_store->documentPath());
        if (calculation.hasAreaPages() && !calculation.isComplete()) {
            const QString scopeLabel = scope.label.trimmed().isEmpty() ? i18n("Untitled Scope") : scope.label.trimmed();
            incompleteScopes.append(i18n("%1 — %2", scopeLabel, redbeamLayoutCoverageText(m_document, calculation, true)));
        }
    }
    if (!incompleteScopes.isEmpty()) {
        QMessageBox::warning(this,
                             i18n("Redbeam Takeoff Export"),
                             i18n("Export is blocked because one or more scopes have marked pages that are not calculated. Fix every listed page before exporting:\n\n%1", incompleteScopes.join(QLatin1Char('\n'))));
        return;
    }

    const QString baseName = QFileInfo(m_store->documentPath()).completeBaseName();
    const QString defaultName = (baseName.isEmpty() ? QStringLiteral("redbeam-takeoff-export") : baseName + QStringLiteral("-redbeam-takeoff-export")) + QStringLiteral(".pdf");
    QString artifactId;
    if (RedbeamProjectSession *session = m_store->projectSession()) {
        const RedbeamCommandResult artifact = session->commands()->execute(
            {RedbeamCommandType::GenerateArtifact,
             {{QStringLiteral("title"), defaultName},
              {QStringLiteral("artifactType"), QStringLiteral("quantity_report")},
              {QStringLiteral("initialState"), QStringLiteral("accepted_pending_save")},
              {QStringLiteral("metadata"),
               QJsonObject{{QStringLiteral("sourceDocumentPath"), m_store->documentPath()},
                           {QStringLiteral("formats"), QJsonArray{QStringLiteral("pdf"), QStringLiteral("tsv")}}}}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("viewer"),
             {}});
        if (!artifact.ok) {
            QMessageBox::warning(this, i18n("Redbeam Takeoff Export"), i18n("The output could not be registered in the project: %1", artifact.errorMessage));
            return;
        }
        artifactId = artifact.data.value(QStringLiteral("entityId")).toString();
    }
    const QString selectedPath = QFileDialog::getSaveFileName(this, i18nc("@title:window", "Export Redbeam Takeoff"), QDir::home().filePath(defaultName), i18n("PDF files (*.pdf)"));
    if (selectedPath.isEmpty()) {
        // The accepted artifact intentionally remains pending so cancellation is
        // never confused with a successful export.
        return;
    }

    QString pdfPath = selectedPath;
    if (!pdfPath.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
        pdfPath += QStringLiteral(".pdf");
    }

    const RedbeamTakeoffExport::Package package = redbeamBuildTakeoffExportPackage(m_document, m_store, m_pageView.data());
    const RedbeamTakeoffExport::WriteResult result = RedbeamTakeoffExport::writePackage(package, pdfPath);
    if (!result.ok) {
        QMessageBox::warning(this, i18n("Redbeam Takeoff Export"), i18n("Could not export Redbeam takeoff package: %1", result.errorMessage));
        return;
    }

    if (!artifactId.isEmpty()) {
        QFile output(result.pdfPath);
        QString fingerprint;
        if (output.open(QIODevice::ReadOnly)) {
            fingerprint = QString::fromLatin1(QCryptographicHash::hash(output.readAll(), QCryptographicHash::Sha256).toHex());
        }
        if (RedbeamProjectSession *session = m_store->projectSession()) {
            const RedbeamCommandResult exported = session->commands()->execute(
                {RedbeamCommandType::ExportArtifact,
                 {{QStringLiteral("artifactId"), artifactId},
                  {QStringLiteral("destinationPath"), result.pdfPath},
                  {QStringLiteral("contentFingerprint"), fingerprint},
                  {QStringLiteral("confirmedWritten"), true}},
                 RedbeamCommandOrigin::Manual,
                 QStringLiteral("viewer"),
                 {}});
            if (!exported.ok) {
                QMessageBox::warning(this,
                                     i18n("Redbeam Takeoff Export"),
                                     i18n("The files were written, but the project export record needs attention: %1", exported.errorMessage));
            }
        }
    }

    if (m_pageView) {
        m_pageView->displayMessage(i18n("Redbeam takeoff export created."), i18n("PDF: %1\nTSV: %2", result.pdfPath, result.tsvPath), PageViewMessage::Info, 6500);
    } else {
        QMessageBox::information(this, i18n("Redbeam Takeoff Export"), i18n("Created:\n%1\n%2", result.pdfPath, result.tsvPath));
    }
}

bool RedbeamScopePanel::generateTakeoffExport(const QString &pdfPath, QString *tsvPath, QString *errorMessage)
{
    if (!m_store || !m_document) {
        if (errorMessage) *errorMessage = i18n("Open a document before exporting Redbeam takeoff quantities.");
        return false;
    }
    QStringList incompleteScopes;
    for (const RedbeamScopeDefinition &scope : m_store->scopes()) {
        if (scope.id.isEmpty()) {
            continue;
        }
        const RedbeamScopeLayoutResult calculation = redbeamComputeLayoutsForScope(m_document, scope.id, scope, m_store->documentPath());
        if (calculation.hasAreaPages() && !calculation.isComplete()) {
            const QString scopeLabel = scope.label.trimmed().isEmpty() ? i18n("Untitled Scope") : scope.label.trimmed();
            incompleteScopes.append(i18n("%1 — %2", scopeLabel, redbeamLayoutCoverageText(m_document, calculation, true)));
        }
    }
    if (!incompleteScopes.isEmpty()) {
        if (errorMessage) {
            *errorMessage = i18n("Export is blocked because one or more scopes have marked pages that are not calculated: %1", incompleteScopes.join(QStringLiteral("; ")));
        }
        return false;
    }
    const RedbeamTakeoffExport::Package package = redbeamBuildTakeoffExportPackage(m_document, m_store, m_pageView.data());
    const RedbeamTakeoffExport::WriteResult result = RedbeamTakeoffExport::writePackage(package, pdfPath);
    if (!result.ok) {
        if (errorMessage) *errorMessage = result.errorMessage;
        return false;
    }
    if (tsvPath) *tsvPath = result.tsvPath;
    return true;
}

void RedbeamScopePanel::refreshMarkupTable(const RedbeamScopeDefinition &scope, QTableWidget *table)
{
    if (!table) {
        return;
    }

    table->setRowCount(0);
    if (!m_document) {
        return;
    }

    int row = 0;
    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!annotationBelongsToScope(annotation, scope.id) || isRedbeamPreviewAnnotation(annotation)) {
                continue;
            }
            table->insertRow(row);
            table->setItem(row, 0, new QTableWidgetItem(QString::number(pageIndex + 1)));
            table->setItem(row, 1, new QTableWidgetItem(annotationKind(annotation)));
            table->setItem(row, 2, new QTableWidgetItem(annotation->contents()));
            table->setItem(row, 3, new QTableWidgetItem(annotation->uniqueName()));
            ++row;
        }
    }
}

RedbeamScopeDefinition RedbeamScopePanel::scopeFromWidgets(const QString &scopeId) const
{
    return m_store ? m_store->scopeById(scopeId) : RedbeamScopeDefinition();
}

bool RedbeamScopePanel::scopeHasPatternOrigin(const QString &scopeId) const
{
    if (!m_document) {
        return false;
    }

    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (annotationBelongsToScope(annotation, scopeId) && annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-origin"))) {
                return true;
            }
        }
    }

    return false;
}

bool RedbeamScopePanel::scopeHasPatternDirection(const QString &scopeId) const
{
    if (!m_document) {
        return false;
    }

    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (annotationBelongsToScope(annotation, scopeId) && annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction"))) {
                return true;
            }
        }
    }

    return false;
}

QString RedbeamScopePanel::patternStatusText(const QString &scopeId) const
{
    const auto failureIt = m_layoutFailureMessages.constFind(scopeId);
    if (failureIt != m_layoutFailureMessages.constEnd() && !failureIt.value().isEmpty()) {
        return i18n("Layout blocked: %1", failureIt.value());
    }

    if (!m_document) {
        return i18n("Layout blocked: open a document before Redbeam can preview layout.");
    }

    const RedbeamScopeDefinition scope = m_store ? m_store->scopeById(scopeId) : RedbeamScopeDefinition();
    const QString scopeName = redbeamLayoutDiagnosticScopeName(scope);
    const RedbeamLayoutMarkupSummary summary = redbeamLayoutMarkupSummaryForScope(m_document, scopeId);
    const QString scaleText = redbeamLayoutScaleText(m_document, m_store ? m_store->documentPath() : QString(), summary.firstAreaPage);
    const QString summaryText = redbeamLayoutSummaryText(summary, scaleText);
    const int markedPageCount = redbeamScopedAreaPages(m_document, scopeId).size();
    const QString pageCoverageText = i18np("%1 marked page ready", "%1 marked pages ready", markedPageCount);
    QStringList blockers;
    const QStringList missingFields = scope.id.isEmpty() ? QStringList() : redbeamMissingRequiredLayoutFields(scope);
    if (!missingFields.isEmpty()) {
        blockers.append(i18n("enter valid %1 for %2", missingFields.join(i18nc("list separator", ", ")), scopeName));
    }
    if (summary.areaCount <= 0) {
        blockers.append(i18n("draw an Area for %1", scopeName));
    }
    if (summary.directionCount <= 0) {
        blockers.append(i18n("add an Area, Page, or Scope Default Orientation for %1", scopeName));
    }
    const bool scaleSet = summary.firstAreaPage >= 0 && redbeamCalibrationFeetPerPdfPoint(m_document, m_store ? m_store->documentPath() : QString(), summary.firstAreaPage) > 0.0;
    if (summary.areaCount > 0 && !scaleSet) {
        blockers.append(i18n("set scale/calibration on page %1 for %2", summary.firstAreaPage + 1, scopeName));
    }
    if (!blockers.isEmpty()) {
        return i18n("Layout blocked: %1. %2", blockers.join(i18nc("list separator", "; ")), summaryText);
    }
    const QStringList warnings = redbeamLayoutDiagnosticWarnings(m_document, scopeId, m_store ? m_store->documentPath() : QString());
    if (!warnings.isEmpty()) {
        return i18n("Layout warning: %1. %2", warnings.join(i18nc("list separator", "; ")), pageCoverageText);
    }
    return i18n("Layout ready for %1: %2. %3", scopeName, pageCoverageText, summaryText);
}

QString RedbeamScopePanel::managedAnnotationsSettingsKey() const
{
    return m_store ? QStringLiteral("Redbeam/ScopeSidebar/%1/managedAnnotations").arg(documentScopeFingerprint(m_store->documentPath())) : QString();
}

void RedbeamScopePanel::persistManagedAnnotations()
{
    QString blockedReason;
    if (payloadPersistenceBlocked(&blockedReason)) {
        const QString diagnostic = QStringLiteral("persist-managed-skip reason=%1 doc=%2").arg(blockedReason, m_store ? m_store->documentPath() : QString());
        if (diagnostic != m_lastPersistDiagnostic) {
            redbeamScopeLog(diagnostic);
            m_lastPersistDiagnostic = diagnostic;
        }
        return;
    }

    QJsonArray annotationsArray;
    QHash<QString, int> annotationKindCounts;
    QHash<QString, int> annotationScopeCounts;
    const QList<RedbeamScopeDefinition> scopes = m_store->scopes();
    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!isManagedRedbeamAnnotation(annotation)) {
                continue;
            }
            QDomDocument document(QStringLiteral("redbeamAnnotation"));
            QDomElement element = document.createElement(QStringLiteral("annotation"));
            Okular::AnnotationUtils::storeAnnotation(annotation, element, document);
            document.appendChild(element);

            QJsonObject object;
            object[QStringLiteral("page")] = static_cast<int>(pageIndex);
            object[QStringLiteral("uniqueName")] = annotation->uniqueName();
            object[QStringLiteral("xml")] = document.toString(-1);
            annotationKindCounts[annotationKind(annotation)] += 1;
            const QString annotationScopeId = redbeamScopeIdForAnnotation(annotation, scopes);
            if (!annotationScopeId.isEmpty()) {
                object[QStringLiteral("scopeId")] = annotationScopeId;
            }
            annotationsArray.append(object);
            annotationScopeCounts[annotationScopeId.isEmpty() ? QStringLiteral("unscoped") : annotationScopeId] += 1;
        }
    }

    if (annotationsArray.isEmpty() && m_lastKnownManagedAnnotationCount > 0) {
        const QString diagnostic = QStringLiteral("persist-managed skipped-zero previous=%1 doc=%2").arg(m_lastKnownManagedAnnotationCount).arg(m_store->documentPath());
        if (diagnostic != m_lastPersistDiagnostic) {
            redbeamScopeLog(diagnostic);
            m_lastPersistDiagnostic = diagnostic;
        }
        return;
    }
    if (!annotationsArray.isEmpty()) {
        m_lastKnownManagedAnnotationCount = annotationsArray.size();
    }

    QJsonArray scopesArray;
    for (const RedbeamScopeDefinition &scope : scopes) {
        QJsonObject object;
        object[QStringLiteral("id")] = scope.id;
        object[QStringLiteral("label")] = scope.label;
        object[QStringLiteral("type")] = scope.type;
        object[QStringLiteral("parameters")] = scope.parameters;
        scopesArray.append(object);
    }

    QJsonObject payload;
    payload[QStringLiteral("version")] = 3;
    payload[QStringLiteral("documentPathHint")] = m_store->documentPath();
    payload[QStringLiteral("scopes")] = scopesArray;
    payload[QStringLiteral("managedAnnotations")] = annotationsArray;
    payload[Redbeam::payloadCalibrationUnitKey()] = Redbeam::canonicalCalibrationUnit();
    payload[Redbeam::payloadCalibrationValueKey()] = m_documentCalibrationPayload;
    redbeamScopeLog(QStringLiteral("persist-managed-calibration pageValues=%1 unit=%2 source=document-model doc=%3")
                        .arg(redbeamCompactJsonObject(m_documentCalibrationPayload), Redbeam::canonicalCalibrationUnit(), m_store->documentPath()));

    QSettings settings;
    const QByteArray annotationsData = QJsonDocument(annotationsArray).toJson(QJsonDocument::Compact);
    const QByteArray payloadData = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    settings.setValue(managedAnnotationsSettingsKey(), annotationsData);
    settings.setValue(payloadBackupSettingsKey(m_store->documentPath()), payloadData);
    const QString annotationsRecoveryKey = contentRecoverySettingsKey(m_store->documentPath(), QStringLiteral("managedAnnotations"));
    const QString payloadRecoveryKey = contentRecoverySettingsKey(m_store->documentPath(), QStringLiteral("payloadBackup"));
    if (!annotationsRecoveryKey.isEmpty()) {
        settings.setValue(annotationsRecoveryKey, annotationsData);
    }
    if (!payloadRecoveryKey.isEmpty()) {
        settings.setValue(payloadRecoveryKey, payloadData);
    }

    const QString payloadText = QString::fromUtf8(redbeamEncodePayload(payload));
    QList<ScopedAnnotationRef> payloadAnnotations;
    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (isRedbeamPayloadAnnotation(annotation)) {
                payloadAnnotations.append({static_cast<int>(pageIndex), annotation});
            }
        }
    }

    auto *self = this;
    const RedbeamViewportSnapshot savedViewport = redbeamCaptureViewport(m_document, m_pageView);
    self->m_syncingEmbeddedPayload = true;
    for (const ScopedAnnotationRef &ref : std::as_const(payloadAnnotations)) {
        self->m_document->removePageAnnotation(ref.page, ref.annotation);
    }

    int chunkIndex = 0;
    for (int offset = 0; offset < payloadText.size(); offset += RedbeamEmbeddedPayloadChunkSize) {
        auto *annotation = new Okular::TextAnnotation();
        annotation->setTextType(Okular::TextAnnotation::Linked);
        annotation->setTextIcon(QStringLiteral("Comment"));
        annotation->style().setColor(QColor(0, 0, 0, 0));
        annotation->setFlags(Okular::Annotation::Hidden | Okular::Annotation::DenyPrint);
        annotation->setBoundingRectangle(Okular::NormalizedRect(0.0, 0.0, 0.001, 0.001));
        annotation->setContents(payloadText.mid(offset, RedbeamEmbeddedPayloadChunkSize));
        annotation->setUniqueName(QStringLiteral("redbeam-payload-%1").arg(chunkIndex, 4, 10, QLatin1Char('0')));
        self->m_document->addPageAnnotation(0, annotation);
        ++chunkIndex;
    }
    self->m_syncingEmbeddedPayload = false;
    const QString diagnostic = QStringLiteral("persist-managed annotations=%1 kinds={%2} scopes={%3} chunks=%4 doc=%5")
                                   .arg(annotationsArray.size())
                                   .arg(redbeamCompactCounts(annotationKindCounts), redbeamCompactCounts(annotationScopeCounts))
                                   .arg(chunkIndex)
                                   .arg(m_store->documentPath());
    if (diagnostic != m_lastPersistDiagnostic) {
        redbeamScopeLog(diagnostic);
        m_lastPersistDiagnostic = diagnostic;
    }
    redbeamRestoreViewport(self->m_document, self->m_pageView, savedViewport, QStringLiteral("payload-sync"));
}

void RedbeamScopePanel::restoreManagedAnnotations()
{
    if (!m_store || !m_document || m_restoringManagedAnnotations) {
        return;
    }

    QString payloadText = redbeamEmbeddedPayloadText(m_document);
    QJsonObject embeddedPayload = payloadText.isEmpty() ? QJsonObject() : redbeamDecodePayload(payloadText);
    if (m_initializingDocumentContext && m_capturedEmbeddedPayloadGeneration == m_documentContextHydrationGeneration) {
        embeddedPayload = m_capturedEmbeddedPayload;
        payloadText = m_hasCapturedEmbeddedPayload ? QStringLiteral("captured-embedded") : QString();
    }

    // The local backup is cache-only. It is safe as a same-session native-save
    // restore aid after persistManagedAnnotations() has just serialized the
    // hydrated document model, but it must never override embedded payload state
    // during document-load hydration.
    QSettings settings;
    QByteArray payloadBackupRaw = settings.value(payloadBackupSettingsKey(m_store->documentPath())).toByteArray();
    if (payloadBackupRaw.isEmpty()) {
        const QString recoveryKey = contentRecoverySettingsKey(m_store->documentPath(), QStringLiteral("payloadBackup"));
        if (!recoveryKey.isEmpty()) {
            payloadBackupRaw = settings.value(recoveryKey).toByteArray();
        }
    }
    const QJsonObject backupPayload = payloadBackupRaw.isEmpty() ? QJsonObject() : QJsonDocument::fromJson(payloadBackupRaw).object();
    QJsonObject payload;
    QString payloadSource = QStringLiteral("none");
    if (m_initializingDocumentContext) {
        if (m_hasCapturedEmbeddedPayload) {
            payload = m_capturedEmbeddedPayload;
            payloadSource = QStringLiteral("embedded-captured");
        }
    } else if (m_suspendingManagedAnnotationRefresh && !backupPayload.isEmpty()) {
        payload = backupPayload;
        payloadText = QStringLiteral("settings-backup-native-save");
        payloadSource = QStringLiteral("settings-backup-native-save");
    } else if (!embeddedPayload.isEmpty()) {
        payload = embeddedPayload;
        payloadSource = QStringLiteral("embedded");
    }

    const RedbeamViewportSnapshot savedViewport = redbeamCaptureViewport(m_document, m_pageView);
    const int restorePageNumber = (m_document && m_document->pages() > 0) ? static_cast<int>(m_document->currentPage()) : 0;
    const double restoreScaleBefore = redbeamCalibrationFeetPerPdfPoint(m_document, m_store->documentPath(), restorePageNumber);
    redbeamScopeLog(QStringLiteral("restore-managed-source gen=%1 source=%2 embedded=%3 backup=%4 page=%5 scaleBefore=%6 doc=%7")
                        .arg(m_documentContextHydrationGeneration)
                        .arg(payloadSource,
                             embeddedPayload.isEmpty() ? QStringLiteral("false") : QStringLiteral("true"),
                             backupPayload.isEmpty() ? QStringLiteral("false") : QStringLiteral("true"))
                        .arg(restorePageNumber)
                        .arg(restoreScaleBefore, 0, 'g', 16)
                        .arg(m_store->documentPath()));

    const bool payloadHasManagedAnnotations = payload.contains(QStringLiteral("managedAnnotations")) && payload.value(QStringLiteral("managedAnnotations")).isArray();
    const bool payloadHasScopes = payload.contains(QStringLiteral("scopes")) && payload.value(QStringLiteral("scopes")).isArray();
    QJsonArray annotationsArray = payload.value(QStringLiteral("managedAnnotations")).toArray();
    QJsonArray scopesArray = payload.value(QStringLiteral("scopes")).toArray();

    if (!m_initializingDocumentContext && annotationsArray.isEmpty() && !payloadHasManagedAnnotations) {
        QSettings settings;
        QByteArray raw = settings.value(managedAnnotationsSettingsKey()).toByteArray();
        if (raw.isEmpty()) {
            const QString recoveryKey = contentRecoverySettingsKey(m_store->documentPath(), QStringLiteral("managedAnnotations"));
            if (!recoveryKey.isEmpty()) {
                raw = settings.value(recoveryKey).toByteArray();
            }
        }
        if (!raw.isEmpty()) {
            annotationsArray = QJsonDocument::fromJson(raw).array();
        }
    }

    m_restoringManagedAnnotations = true;

    if (payloadHasScopes) {
        QList<RedbeamScopeDefinition> scopes;
        for (const QJsonValue &value : scopesArray) {
            const QJsonObject object = value.toObject();
            RedbeamScopeDefinition scope;
            scope.id = object.value(QStringLiteral("id")).toString();
            scope.label = object.value(QStringLiteral("label")).toString();
            scope.type = object.value(QStringLiteral("type")).toString();
            scope.parameters = redbeamDefaultScopeParametersForType(scope.type);
            const QJsonObject savedParameters = object.value(QStringLiteral("parameters")).toObject();
            for (auto it = savedParameters.begin(); it != savedParameters.end(); ++it) {
                scope.parameters[it.key()] = it.value();
            }
            if (!scope.id.isEmpty() && !scope.label.isEmpty() && !scope.type.isEmpty()) {
                scopes.append(scope);
            }
        }
        m_store->setScopes(scopes);
    } else {
        m_store->importLegacySettingsScopesAfterEmbedded();
    }

    QString calibrationField;
    QJsonObject restoredPageCalibrations = redbeamCalibrationPayloadFromProjectPayload(payload, &calibrationField);
    QString calibrationSource = calibrationField.isEmpty()
        ? (payloadSource == QLatin1String("none") ? QStringLiteral("none-no-calibration") : payloadSource + QStringLiteral("-no-calibration"))
        : payloadSource + QLatin1Char('-') + calibrationField;
    if (!m_initializingDocumentContext && payloadSource == QLatin1String("none") && isDocumentCalibrationModelHydrated()) {
        restoredPageCalibrations = m_documentCalibrationPayload;
        calibrationSource = QStringLiteral("document-model-existing");
    } else if (!calibrationField.isEmpty()) {
        QString migrationSummary;
        restoredPageCalibrations = redbeamCanonicalizePayloadCalibrations(m_document, payload, restoredPageCalibrations, annotationsArray, &migrationSummary);
        calibrationSource += redbeamPayloadCalibrationIsCanonical(payload) ? QStringLiteral("-canonical") : QStringLiteral("-legacy-migrated");
        redbeamScopeLog(QStringLiteral("restore-managed-calibration-migration source=%1 unit=%2 summary=%3 doc=%4")
                            .arg(calibrationSource,
                                 payload.value(Redbeam::payloadCalibrationUnitKey()).toString(QStringLiteral("legacy-unmarked")),
                                 migrationSummary,
                                 m_store->documentPath()));
    }
    setDocumentCalibrationModel(restoredPageCalibrations, calibrationSource);
    redbeamClearPageCalibrationPayload(m_store->documentPath());
    redbeamRestorePageCalibrationPayload(m_document, m_store->documentPath(), restoredPageCalibrations, calibrationSource);
    const double restoreScaleAfter = redbeamCalibrationFeetPerPdfPoint(m_document, m_store->documentPath(), restorePageNumber);
    redbeamScopeLog(QStringLiteral("restore-managed-calibration gen=%1 source=%2 page=%3 before=%4 after=%5 pageValues=%6 doc=%7")
                        .arg(m_documentContextHydrationGeneration)
                        .arg(calibrationSource)
                        .arg(restorePageNumber)
                        .arg(restoreScaleBefore, 0, 'g', 16)
                        .arg(restoreScaleAfter, 0, 'g', 16)
                        .arg(redbeamCompactJsonObject(restoredPageCalibrations), m_store->documentPath()));

    QSet<QString> allowedLayoutUniqueNames;
    for (const QJsonValue &value : annotationsArray) {
        const QJsonObject object = value.toObject();
        const QString uniqueName = object.value(QStringLiteral("uniqueName")).toString();
        if (uniqueName.startsWith(QStringLiteral("redbeam-layout-"))) {
            allowedLayoutUniqueNames.insert(uniqueName);
        }
    }

    QList<ScopedAnnotationRef> staleLayoutAnnotations;
    QList<ScopedAnnotationRef> payloadReplacedAnnotations;
    QSet<QString> existingUniqueNames;
    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (Okular::Annotation *annotation : page->annotations()) {
            if (isManagedRedbeamAnnotation(annotation)) {
                if (!annotationsArray.isEmpty()) {
                    payloadReplacedAnnotations.append({static_cast<int>(pageIndex), annotation});
                } else {
                    existingUniqueNames.insert(annotation->uniqueName());
                }
            }
            if (annotation->uniqueName().startsWith(QStringLiteral("redbeam-layout-")) && !allowedLayoutUniqueNames.contains(annotation->uniqueName())) {
                staleLayoutAnnotations.append({static_cast<int>(pageIndex), annotation});
            }
        }
    }
    for (const ScopedAnnotationRef &ref : std::as_const(payloadReplacedAnnotations)) {
        m_document->removePageAnnotation(ref.page, ref.annotation);
    }
    if (payloadReplacedAnnotations.isEmpty()) {
        for (const ScopedAnnotationRef &ref : std::as_const(staleLayoutAnnotations)) {
            m_document->removePageAnnotation(ref.page, ref.annotation);
        }
    }

    int restoredCount = 0;
    QHash<QString, int> restoredKindCounts;
    for (const QJsonValue &value : annotationsArray) {
        const QJsonObject object = value.toObject();
        const int pageIndex = object.value(QStringLiteral("page")).toInt(-1);
        const QString uniqueName = object.value(QStringLiteral("uniqueName")).toString();
        const QString xml = object.value(QStringLiteral("xml")).toString();
        if (pageIndex < 0 || pageIndex >= static_cast<int>(m_document->pages()) || uniqueName.isEmpty() || xml.isEmpty() || existingUniqueNames.contains(uniqueName)) {
            continue;
        }

        QDomDocument document;
        if (!document.setContent(xml)) {
            continue;
        }
        if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin"))) {
            QDomElement base = document.documentElement().firstChildElement(QStringLiteral("base"));
            QDomElement boundary = base.firstChildElement(QStringLiteral("boundary"));
            if (!boundary.isNull()) {
                const double left = boundary.attribute(QStringLiteral("l")).toDouble();
                const double right = boundary.attribute(QStringLiteral("r")).toDouble();
                const double top = boundary.attribute(QStringLiteral("t")).toDouble();
                const double bottom = boundary.attribute(QStringLiteral("b")).toDouble();
                if (qAbs(right - left) < 1e-9 || qAbs(bottom - top) < 1e-9) {
                    const double radius = 0.0025;
                    const double cx = (left + right) * 0.5;
                    const double cy = (top + bottom) * 0.5;
                    boundary.setAttribute(QStringLiteral("l"), qMax(0.0, cx - radius));
                    boundary.setAttribute(QStringLiteral("r"), qMin(1.0, cx + radius));
                    boundary.setAttribute(QStringLiteral("t"), qMax(0.0, cy - radius));
                    boundary.setAttribute(QStringLiteral("b"), qMin(1.0, cy + radius));
                }
            }
        }
        Okular::Annotation *annotation = Okular::AnnotationUtils::createAnnotation(document.documentElement());
        if (!annotation) {
            continue;
        }
        m_document->addPageAnnotation(pageIndex, annotation);
        existingUniqueNames.insert(uniqueName);
        restoredKindCounts[annotationKind(annotation)] += 1;
        ++restoredCount;
    }
    m_restoringManagedAnnotations = false;

    if (restoredCount > 0 || !annotationsArray.isEmpty()) {
        m_lastKnownManagedAnnotationCount = qMax(restoredCount, annotationsArray.size());
    }
    if (restoredCount > 0 || !payloadText.isEmpty()) {
        redbeamScopeLog(QStringLiteral("restore-managed-annotations restored=%1 payloadItems=%2 replaced=%3 staleLayoutRemoved=%4 kinds={%5} source=%6 doc=%7")
                            .arg(restoredCount)
                            .arg(annotationsArray.size())
                            .arg(payloadReplacedAnnotations.size())
                            .arg(staleLayoutAnnotations.size())
                            .arg(redbeamCompactCounts(restoredKindCounts), payloadSource, m_store->documentPath()));
    }
    if (restoredCount > 0 || !payloadReplacedAnnotations.isEmpty() || !staleLayoutAnnotations.isEmpty()) {
        // Bulk payload restore intentionally rebuilds managed annotations outside the
        // user's explicit editing flow. The add/remove commands created while doing
        // that can otherwise leave stale Redbeam annotation pointers in the undo
        // stack, so treat restore as a clean history boundary.
        m_document->clearHistory();
        redbeamScopeLog(QStringLiteral("restore-managed-clear-history restored=%1 replaced=%2 staleLayoutRemoved=%3")
                            .arg(restoredCount)
                            .arg(payloadReplacedAnnotations.size())
                            .arg(staleLayoutAnnotations.size()));
    }
    redbeamRestoreViewport(m_document, m_pageView, savedViewport, QStringLiteral("restore-managed"));
}

void RedbeamScopePanel::activateScopeTool(const QString &scopeId, int tool)
{
    PageViewAnnotator *annotator = m_annotator;
    if (!annotator && m_pageView) {
        annotator = m_pageView->annotator();
        if (annotator) {
            m_annotator = annotator;
        }
    }

    redbeamScopeLog(QStringLiteral("activate-scope-tool-enter scopeId=%1 tool=%2 hasAnnotator=%3 hasStore=%4 hasPageView=%5")
                        .arg(scopeId)
                        .arg(tool)
                        .arg(annotator ? QStringLiteral("true") : QStringLiteral("false"))
                        .arg(m_store ? QStringLiteral("true") : QStringLiteral("false"))
                        .arg(m_pageView ? QStringLiteral("true") : QStringLiteral("false")));
    if (!annotator || !m_store) {
        redbeamScopeLog(QStringLiteral("activate-scope-tool-abort reason=missing-dependency"));
        return;
    }
    const RedbeamScopeDefinition scope = scopeFromWidgets(scopeId);
    if (scope.id.isEmpty()) {
        redbeamScopeLog(QStringLiteral("activate-scope-tool-abort reason=empty-scope"));
        return;
    }
    redbeamScopeLog(QStringLiteral("activate-scope-tool-scope id=%1 label=%2 type=%3").arg(scope.id, scope.label, scope.type));
    annotator->setRedbeamScopeContext(scope.id, scope.label, scope.type, redbeamScopePrimaryColor(scope));

    PageViewAnnotator::RedbeamScopeTool annotatorTool = PageViewAnnotator::RedbeamScopeTool::AreaShape;
    switch (tool) {
    case RedbeamCutoutScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::CutoutShape;
        break;
    case RedbeamPatternOriginScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::PatternOrigin;
        break;
    case RedbeamPatternDirectionScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::PatternDirection;
        break;
    case RedbeamMarkupPolygonScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::MarkupPolygon;
        break;
    case RedbeamTextHighlightScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::TextHighlight;
        break;
    case RedbeamTextCalloutScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::TextCallout;
        break;
    case RedbeamLinearScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::Linear;
        break;
    case RedbeamCountScopeTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::Count;
        break;
    case RedbeamAreaScopeTool:
    default:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::AreaShape;
        break;
    }

    annotator->selectRedbeamScopeTool(annotatorTool);
    const bool activated = annotator->active();
    redbeamScopeLog(QStringLiteral("activate-scope-tool-result activated=%1").arg(activated ? QStringLiteral("true") : QStringLiteral("false")));

    if (m_pageView) {
        m_pageView->setFocus();
        m_pageView->updateCursor();
        if (!activated) {
            m_pageView->displayMessage(i18n("Redbeam tool activation failed."), i18n("The scope button requested a drawing tool, but the annotator did not become active."), PageViewMessage::Warning, 6000);
        } else {
            QString detail = i18n("Move onto the page and start drawing.");
            if (tool == RedbeamPatternOriginScopeTool) {
                detail = i18n("Click to place the pattern origin marker for this scope.");
            } else if (tool == RedbeamPatternDirectionScopeTool) {
                detail = i18n("Draw an Orientation. Select an Area first to target it, or use the Orientation menu for Page and Scope defaults.");
            } else if (tool == RedbeamMarkupPolygonScopeTool) {
                detail = i18n("Draw a polygon markup for this scope. It will not affect quantities.");
            } else if (tool == RedbeamTextHighlightScopeTool) {
                detail = i18n("Drag across text to highlight it with this scope's color.");
            } else if (tool == RedbeamTextCalloutScopeTool) {
                detail = i18n("Drag a text callout box for this scope. It will not affect quantities.");
            } else if (tool == RedbeamLinearScopeTool) {
                detail = i18n("Draw a calibrated linear takeoff for this scope.");
            } else if (tool == RedbeamCountScopeTool) {
                detail = i18n("Click once for each counted item in this scope.");
            }
            m_pageView->displayMessage(i18n("Redbeam tool active."), detail, PageViewMessage::Info, 2500);
        }
    }
}

double redbeamScopePathAreaPdfPointsSquared(const QPainterPath &path)
{
    return redbeamPathAreaPdfPointsSquared(path);
}
