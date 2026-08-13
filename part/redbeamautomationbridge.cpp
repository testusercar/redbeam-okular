/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamautomationbridge.h"

#include "part.h"
#include "pageview.h"
#include "redbeamscalecontext.h"
#include "redbeamscopepanel.h"
#include "redbeamtakeoffrenderprofile.h"
#include "settings.h"
#include "../redbeam/redbeamprojectsession.h"
#include "../redbeam/redbeamtakeoffinference.h"

#include "core/annotations.h"
#include "core/area.h"
#include "core/document.h"
#include "core/global.h"
#include "core/page.h"

#include <QBuffer>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QProcess>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainterPath>
#include <QPolygonF>
#include <QJsonObject>
#include <QJsonValue>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QPainter>
#include <QPair>
#include <QPixmap>
#include <QPointF>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStyle>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>
#include <QUuid>
#include <QWidget>

#include <KActionCollection>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace
{

static constexpr double defaultOpacity = 0.20;

static QString sha256File(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) hash.addData(file.read(4 * 1024 * 1024));
    return QString::fromLatin1(hash.result().toHex()).toUpper();
}

static QJsonObject takeoffArtifactJson(const RedbeamTakeoffRenderArtifact &artifact)
{
    return {{QStringLiteral("pageNumber"), artifact.pageNumber},
            {QStringLiteral("cacheKey"), artifact.cacheKey},
            {QStringLiteral("semanticImagePath"), artifact.semanticImagePath},
            {QStringLiteral("metadataPath"), artifact.metadataPath},
            {QStringLiteral("boundaryTilePaths"), QJsonArray::fromStringList(artifact.boundaryTilePaths)},
            {QStringLiteral("semanticWidth"), artifact.semanticWidth},
            {QStringLiteral("semanticHeight"), artifact.semanticHeight},
            {QStringLiteral("boundaryWidth"), artifact.boundaryWidth},
            {QStringLiteral("boundaryHeight"), artifact.boundaryHeight},
            {QStringLiteral("coordinateTransform"), artifact.coordinateTransform}};
}

static QString takeoffJobCheckpointPath(const QString &cacheRoot, const QString &jobId)
{
    static const QRegularExpression safeId(QStringLiteral("^[A-Za-z0-9-]{1,80}$"));
    if (!safeId.match(jobId).hasMatch()) return {};
    return QDir(cacheRoot).filePath(QStringLiteral("jobs/%1.json").arg(jobId));
}

static bool persistTakeoffJobContext(const QString &jobId, const QJsonObject &context, QString *error = nullptr)
{
    const QString cacheRoot = context.value(QStringLiteral("cacheRoot")).toString();
    if (cacheRoot.isEmpty() || RedbeamTakeoffRenderService::isProtectedSharePointPath(cacheRoot)) {
        if (error) *error = QStringLiteral("Takeoff checkpoints require a local non-SharePoint cache root.");
        return false;
    }
    const QString path = takeoffJobCheckpointPath(cacheRoot, jobId);
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error) *error = QStringLiteral("Could not create the local takeoff job checkpoint directory.");
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)
        || file.write(QJsonDocument(context).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        if (error) *error = QStringLiteral("Could not publish the local takeoff job checkpoint.");
        return false;
    }
    return true;
}

static QJsonObject loadTakeoffJobContext(const QString &cacheRoot, const QString &jobId, QString *error = nullptr)
{
    if (cacheRoot.isEmpty() || RedbeamTakeoffRenderService::isProtectedSharePointPath(cacheRoot)) {
        if (error) *error = QStringLiteral("Takeoff checkpoints require a local non-SharePoint cache root.");
        return {};
    }
    QFile file(takeoffJobCheckpointPath(cacheRoot, jobId));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("The local takeoff job checkpoint was not found.");
        return {};
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        if (error) *error = QStringLiteral("The local takeoff job checkpoint is corrupt.");
        return {};
    }
    return document.object();
}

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

// True when the outline crosses itself. A bow-tie encloses real area, but its shoelace sum
// cancels to zero, so it is rejected by the same test as a genuinely collinear polygon --
// callers need to be told which of the two they actually sent.
static bool polygonSelfIntersects(const QList<Okular::NormalizedPoint> &points, double pageWidth, double pageHeight)
{
    // Collapse repeated vertices first. Duplicates are legitimate input, but the zero-length
    // edges they create leave two real edges sharing a vertex without being adjacent by index,
    // which a naive crossing test reports as an intersection.
    QList<QPointF> vertices;
    vertices.reserve(points.count());
    for (const Okular::NormalizedPoint &point : points) {
        const QPointF scaled(point.x * pageWidth, point.y * pageHeight);
        if (vertices.isEmpty() || !qFuzzyCompare(vertices.last().x() + 1.0, scaled.x() + 1.0) || !qFuzzyCompare(vertices.last().y() + 1.0, scaled.y() + 1.0)) {
            vertices.append(scaled);
        }
    }
    while (vertices.count() > 1 && qFuzzyCompare(vertices.first().x() + 1.0, vertices.last().x() + 1.0) && qFuzzyCompare(vertices.first().y() + 1.0, vertices.last().y() + 1.0)) {
        vertices.removeLast();
    }

    const int count = vertices.count();
    if (count < 4) {
        return false;
    }
    const auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            // Skip edges that share a vertex; they touch by construction, not by crossing.
            if (j == i + 1 || (i == 0 && j == count - 1)) {
                continue;
            }
            const QPointF p1 = vertices.at(i), p2 = vertices.at((i + 1) % count);
            const QPointF q1 = vertices.at(j), q2 = vertices.at((j + 1) % count);
            const double d1 = cross(p1, p2, q1);
            const double d2 = cross(p1, p2, q2);
            const double d3 = cross(q1, q2, p1);
            const double d4 = cross(q1, q2, p2);
            // Strictly opposite signs on both segments means a proper crossing through the
            // interior. A zero keeps it a touch, which a simple polygon is allowed to have.
            if (d1 * d2 < 0.0 && d3 * d4 < 0.0) {
                return true;
            }
        }
    }
    return false;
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

static QString redbeamBridgeCanonicalProductType(const QString &type, bool *recognized = nullptr)
{
    const QString normalized = type.trimmed().toLower();
    if (recognized) {
        *recognized = true;
    }
    if (normalized == QStringLiteral("panel") || normalized == QStringLiteral("panels")) {
        return QStringLiteral("Panels");
    }
    if (normalized == QStringLiteral("plank") || normalized == QStringLiteral("planks")) {
        return QStringLiteral("Planks");
    }
    if (normalized == QStringLiteral("baffle cassette") || normalized == QStringLiteral("baffle-cassette") || normalized == QStringLiteral("baffle_cassette") || normalized == QStringLiteral("cassette")
        || normalized == QStringLiteral("cassettes") || normalized == QStringLiteral("baffle cassettes")) {
        return QStringLiteral("Baffle Cassette");
    }
    if (normalized == QStringLiteral("custom assembly") || normalized == QStringLiteral("custom-assembly") || normalized == QStringLiteral("custom_assembly") || normalized == QStringLiteral("custom")) {
        return QStringLiteral("Custom Assembly");
    }
    if (normalized == QStringLiteral("baffle") || normalized == QStringLiteral("baffles")) {
        return QStringLiteral("Baffle");
    }
    // Unrecognized strings historically fell through to Baffle, which silently
    // calculated the wrong product. Callers that pass recognized reject instead.
    if (recognized) {
        *recognized = false;
    }
    return QStringLiteral("Baffle");
}

static QJsonObject redbeamBridgeFailure(const QString &code, const QString &message);

// Round 3 defect #08: out-of-range normalized inputs were silently clamped by
// pointsFromJson, storing different geometry than the caller sent (a -0.5..1.7
// polygon became a full-page band worth ~30,000 SF). Validate before parsing.
static QJsonObject redbeamValidateNormalizedGeometry(const QJsonObject &params)
{
    QJsonArray offenders;
    const auto checkValue = [&offenders](const QString &label, double value) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
            offenders.append(QJsonObject{{QStringLiteral("field"), label}, {QStringLiteral("value"), value}});
        }
    };
    const QJsonArray array = params.value(QStringLiteral("points")).toArray();
    for (int i = 0; i < array.size(); ++i) {
        const QJsonObject point = array.at(i).toObject();
        checkValue(QStringLiteral("points[%1].x").arg(i), point.value(QStringLiteral("x")).toDouble());
        checkValue(QStringLiteral("points[%1].y").arg(i), point.value(QStringLiteral("y")).toDouble());
    }
    if (params.contains(QStringLiteral("directionPoints"))) {
        const QJsonArray direction = params.value(QStringLiteral("directionPoints")).toArray();
        for (int i = 0; i < direction.size(); ++i) {
            const QJsonObject point = direction.at(i).toObject();
            checkValue(QStringLiteral("directionPoints[%1].x").arg(i), point.value(QStringLiteral("x")).toDouble());
            checkValue(QStringLiteral("directionPoints[%1].y").arg(i), point.value(QStringLiteral("y")).toDouble());
        }
    }
    if (params.contains(QStringLiteral("rect"))) {
        const QJsonObject rect = params.value(QStringLiteral("rect")).toObject();
        const auto rectValue = [&rect](const char *key, const char *alias) {
            return rect.value(QLatin1String(key)).toDouble(rect.value(QLatin1String(alias)).toDouble());
        };
        checkValue(QStringLiteral("rect.left"), rectValue("left", "x1"));
        checkValue(QStringLiteral("rect.top"), rectValue("top", "y1"));
        checkValue(QStringLiteral("rect.right"), rectValue("right", "x2"));
        checkValue(QStringLiteral("rect.bottom"), rectValue("bottom", "y2"));
    }
    if (offenders.isEmpty()) {
        return {};
    }
    QJsonObject failure = redbeamBridgeFailure(QStringLiteral("coordinates_out_of_range"),
                                               QStringLiteral("All normalized coordinates must be finite values between 0 and 1. Nothing was created."));
    failure[QStringLiteral("offendingValues")] = offenders;
    return failure;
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

QJsonObject redbeamProjectCalculationSummary(RedbeamProjectSession *session, const RedbeamScopeDefinition &scope);

RedbeamAutomationBridge::RedbeamAutomationBridge(Okular::Part *part)
    : QObject(part)
    , m_part(part)
    , m_server(new QLocalServer(this))
    , m_serverName(QStringLiteral("redbeam-okular-%1-%2").arg(QCoreApplication::applicationPid()).arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))
    , m_token(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_discoveryPath(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-okular-bridge.json"))
{
    m_takeoffInferenceClient = new RedbeamTakeoffInferenceClient(this);
    connect(m_takeoffInferenceClient, &RedbeamTakeoffInferenceClient::proposalsReady, this, [this](const QString &requestId, QList<RedbeamTakeoffProposal> proposals) {
        const QString jobId = m_takeoffRequestJobs.take(requestId);
        QJsonObject jobContext = m_takeoffJobContexts.take(jobId);
        if (jobId.isEmpty() || !m_part || !m_part->m_redbeamProjectSession) return;
        for (RedbeamTakeoffProposal &proposal : proposals) {
            if (proposal.pageId.isEmpty() && proposal.pageNumber > 0) {
                proposal.pageId = m_part->m_redbeamProjectSession->pageId(proposal.documentId, proposal.pageNumber - 1);
            }
        }
        if (jobContext.value(QStringLiteral("shadowMode")).toBool(false)) {
            QJsonArray shadowProposals;
            for (const RedbeamTakeoffProposal &proposal : std::as_const(proposals)) shadowProposals.append(proposal.toJson());
            jobContext.insert(QStringLiteral("stage"), QStringLiteral("completed"));
            jobContext.insert(QStringLiteral("proposals"), shadowProposals);
            persistTakeoffJobContext(jobId, jobContext);
            m_part->m_redbeamProjectSession->jobs()->update(
                jobId,
                QStringLiteral("completed"),
                1.0,
                {{QStringLiteral("shadowMode"), true},
                 {QStringLiteral("proposals"), shadowProposals},
                 {QStringLiteral("proposalCount"), proposals.size()},
                 {QStringLiteral("visibleMarkupsCreated"), 0},
                 {QStringLiteral("automaticAcceptanceAllowed"), false}});
            return;
        }
        const RedbeamCommand command = RedbeamTakeoffProposalCommands::proposedChangeSet(
            proposals, QStringLiteral("AI ceiling takeoff proposal"), jobId);
        if (command.payload.value(QStringLiteral("commands")).toArray().isEmpty()) {
            jobContext.insert(QStringLiteral("stage"), QStringLiteral("failed"));
            jobContext.insert(QStringLiteral("errorCode"), QStringLiteral("RB_TAKEOFF_INVALID_GEOMETRY"));
            persistTakeoffJobContext(jobId, jobContext);
            m_part->m_redbeamProjectSession->jobs()->update(
                jobId,
                QStringLiteral("failed"),
                1.0,
                {{QStringLiteral("errorCode"), QStringLiteral("RB_TAKEOFF_INVALID_GEOMETRY")},
                 {QStringLiteral("errorMessage"), QStringLiteral("The worker returned no valid page-bound polygon geometry.")}});
            return;
        }
        const RedbeamCommandResult result = m_part->m_redbeamProjectSession->commands()->execute(command);
        jobContext.insert(QStringLiteral("stage"), result.ok ? QStringLiteral("completed") : QStringLiteral("failed"));
        jobContext.insert(QStringLiteral("changeSetId"), result.changeSetId);
        persistTakeoffJobContext(jobId, jobContext);
        m_part->m_redbeamProjectSession->jobs()->update(
            jobId,
            result.ok ? QStringLiteral("completed") : QStringLiteral("failed"),
            1.0,
            {{QStringLiteral("changeSetId"), result.changeSetId},
             {QStringLiteral("activityId"), result.activityId},
             {QStringLiteral("proposalCount"), proposals.size()},
             {QStringLiteral("requiresReview"), true},
             {QStringLiteral("automaticAcceptanceAllowed"), false},
             {QStringLiteral("errorCode"), result.errorCode},
             {QStringLiteral("errorMessage"), result.errorMessage}});
    });
    connect(m_takeoffInferenceClient, &RedbeamTakeoffInferenceClient::inferenceFailed, this, [this](const QString &requestId, const QString &code, const QString &message) {
        const QString jobId = m_takeoffRequestJobs.take(requestId);
        QJsonObject jobContext = m_takeoffJobContexts.take(jobId);
        if (!jobContext.isEmpty()) {
            jobContext.insert(QStringLiteral("stage"), QStringLiteral("failed"));
            jobContext.insert(QStringLiteral("errorCode"), code);
            jobContext.insert(QStringLiteral("errorMessage"), message);
            persistTakeoffJobContext(jobId, jobContext);
        }
        if (!jobId.isEmpty() && m_part && m_part->m_redbeamProjectSession) {
            m_part->m_redbeamProjectSession->jobs()->update(
                jobId, QStringLiteral("failed"), 1.0, {{QStringLiteral("errorCode"), code}, {QStringLiteral("errorMessage"), message}});
        }
    });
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
        result[QStringLiteral("supportedProtocolVersions")] = QJsonArray{1, 2};
        result[QStringLiteral("serverName")] = m_serverName;
        result[QStringLiteral("pid")] = static_cast<double>(QCoreApplication::applicationPid());
        result[QStringLiteral("capabilities")] = capabilities();
        return result;
    }
    if (method == QLatin1String("get_capabilities")) {
        return capabilities();
    }
    const QJsonObject targetBlocker = projectTargetBlocker(params);
    if (!targetBlocker.isEmpty()) {
        return targetBlocker;
    }
    if (method == QLatin1String("execute_command")) {
        return executeProjectCommand(params);
    }
    if (method == QLatin1String("execute_query")) {
        return executeProjectQuery(params);
    }
    if (method == QLatin1String("start_takeoff_inference")) {
        return startTakeoffInference(params);
    }
    if (method == QLatin1String("resume_takeoff_inference")) {
        return resumeTakeoffInference(params);
    }
    if (method == QLatin1String("cancel_takeoff_inference")) {
        return cancelTakeoffInference(params);
    }
    if (method == QLatin1String("generate_takeoff_export")) {
        return generateTakeoffExport(params);
    }
    if (method == QLatin1String("get_state")) {
        return state();
    }
    if (method == QLatin1String("get_ui_state")) {
        return uiState();
    }
    if (method == QLatin1String("list_ui_actions")) {
        return listUiActions();
    }
    if (method == QLatin1String("invoke_ui_action")) {
        return invokeUiAction(params);
    }
    if (method == QLatin1String("send_ui_shortcut")) {
        return sendUiShortcut(params);
    }
    if (method == QLatin1String("prepare_visual_test")) {
        return prepareVisualTest(params);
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

    const bool acceptsNormalizedGeometry = method == QLatin1String("set_scale") || method == QLatin1String("create_area") || method == QLatin1String("create_cutout")
        || method == QLatin1String("create_pattern_direction") || method == QLatin1String("create_polyline_measurement") || method == QLatin1String("create_dimension");
    if (acceptsNormalizedGeometry) {
        const QJsonObject invalid = redbeamValidateNormalizedGeometry(params);
        if (!invalid.isEmpty()) {
            return invalid;
        }
    }

    if (method == QLatin1String("screenshot_viewport")) {
        return screenshotViewport();
    }
    if (method == QLatin1String("screenshot_window")) {
        return screenshotWindow(params);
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

void RedbeamAutomationBridge::refreshDiscovery()
{
    if (m_server && m_server->isListening()) {
        writeDiscoveryFile();
    }
}

void RedbeamAutomationBridge::writeDiscoveryFile()
{
    QJsonObject discovery;
    discovery[QStringLiteral("serverName")] = m_serverName;
    discovery[QStringLiteral("token")] = m_token;
    discovery[QStringLiteral("pid")] = static_cast<double>(QCoreApplication::applicationPid());
    discovery[QStringLiteral("protocolVersion")] = 1;
    discovery[QStringLiteral("supportedProtocolVersions")] = QJsonArray{1, 2};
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
    // Multiple parts share one discovery path. Only remove the file if it
    // still advertises this bridge — a dying part must not disconnect the
    // bridge of a document that remains open.
    QFile file(m_discoveryPath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QJsonObject discovery = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        if (discovery.value(QStringLiteral("serverName")).toString() != m_serverName) {
            return;
        }
    }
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

QJsonObject RedbeamAutomationBridge::projectTargetBlocker(const QJsonObject &params) const
{
    if (!m_part) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_NOT_READY"), QStringLiteral("The REDBEAM viewer is not ready."));
    }

    const QString requestedWindowId = params.value(QStringLiteral("windowId")).toString();
    if (!requestedWindowId.isEmpty() && requestedWindowId != m_part->redbeamWindowId()) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_TARGET_MISMATCH"),
                                    QStringLiteral("The request targets a different REDBEAM window. Refresh capabilities before retrying."));
    }

    const QString requestedDocumentId = params.value(QStringLiteral("documentId")).toString();
    if (!requestedDocumentId.isEmpty() && requestedDocumentId != m_part->redbeamDocumentId()) {
        return redbeamBridgeFailure(QStringLiteral("RB_DOCUMENT_TARGET_MISMATCH"),
                                    QStringLiteral("The request targets a different focused document. Refresh capabilities before retrying."));
    }

    const QString requestedProjectId = params.value(QStringLiteral("projectId")).toString();
    if (!requestedProjectId.isEmpty()) {
        if (!m_part->m_redbeamProjectSession) {
            return redbeamBridgeFailure(QStringLiteral("RB_PROJECT_NOT_OPEN"), QStringLiteral("No REDBEAM project session is attached to this viewer."));
        }
        if (requestedProjectId != m_part->m_redbeamProjectSession->projectId()) {
            return redbeamBridgeFailure(QStringLiteral("RB_PROJECT_TARGET_MISMATCH"),
                                        QStringLiteral("The request targets a different REDBEAM project. Refresh capabilities before retrying."));
        }
    }
    return {};
}

QJsonObject RedbeamAutomationBridge::capabilities() const
{
    QJsonObject object;
    object[QStringLiteral("protocolVersion")] = 2;
    object[QStringLiteral("legacyV1Supported")] = true;
    object[QStringLiteral("legacyV1Status")] = QStringLiteral("compatibility_release");
    object[QStringLiteral("mutationMode")] = QStringLiteral("propose_then_review");
    object[QStringLiteral("targeting")] = QJsonObject{
        {QStringLiteral("projectData"), QJsonArray{QStringLiteral("projectId")}},
        {QStringLiteral("focusedDocument"), QJsonArray{QStringLiteral("projectId"), QStringLiteral("documentId")}},
        {QStringLiteral("viewport"), QJsonArray{QStringLiteral("projectId"), QStringLiteral("documentId"), QStringLiteral("windowId")}},
        {QStringLiteral("mismatchBehavior"), QStringLiteral("reject")}};
    object[QStringLiteral("commands")] = QJsonArray{
        QStringLiteral("create_estimate"), QStringLiteral("copy_estimate"), QStringLiteral("create_scope"),
        QStringLiteral("update_scope_specifications"), QStringLiteral("archive_scope"),
        QStringLiteral("set_page_calibration"), QStringLiteral("create_markup"), QStringLiteral("update_markup"),
        QStringLiteral("assign_markup"), QStringLiteral("delete_markup"), QStringLiteral("restore_markup"),
        QStringLiteral("run_scope_calculation"), QStringLiteral("freeze_layout"), QStringLiteral("create_task"),
        QStringLiteral("submit_task_message"), QStringLiteral("propose_change_set"), QStringLiteral("generate_artifact")};
    object[QStringLiteral("manualOnlyCommands")] = QJsonArray{
        QStringLiteral("accept_change_set"), QStringLiteral("reject_change_set"), QStringLiteral("revise_change_set"), QStringLiteral("export_artifact")};
    object[QStringLiteral("queries")] = QJsonArray{
        QStringLiteral("project_summary"), QStringLiteral("estimates"), QStringLiteral("estimate"),
        QStringLiteral("documents"), QStringLiteral("document_navigation"),
        QStringLiteral("search_project"), QStringLiteral("scopes"), QStringLiteral("scope_workspace"),
        QStringLiteral("page_markup_projection"), QStringLiteral("calculation_result"), QStringLiteral("tasks"),
        QStringLiteral("task"), QStringLiteral("reviews"), QStringLiteral("artifacts"), QStringLiteral("legacy_imports"), QStringLiteral("activity"),
        QStringLiteral("job_status")};
    object[QStringLiteral("takeoffInference")] = QJsonObject{
        {QStringLiteral("methods"), QJsonArray{QStringLiteral("start_takeoff_inference"), QStringLiteral("resume_takeoff_inference"), QStringLiteral("cancel_takeoff_inference")}},
        {QStringLiteral("renderProfile"), RedbeamTakeoffRenderProfile().toJson()},
        {QStringLiteral("localOnly"), true},
        {QStringLiteral("alwaysPropose"), true},
        {QStringLiteral("automaticAcceptanceAllowed"), false}};
    object[QStringLiteral("uiAutomation")] = QJsonObject{
        {QStringLiteral("methods"), QJsonArray{QStringLiteral("get_ui_state"),
                                                QStringLiteral("list_ui_actions"),
                                                QStringLiteral("invoke_ui_action"),
                                                QStringLiteral("send_ui_shortcut"),
                                                QStringLiteral("prepare_visual_test"),
                                                QStringLiteral("screenshot_window")}},
        {QStringLiteral("windowCapture"), QStringLiteral("widget_render_no_focus")},
        {QStringLiteral("shortcutDispatch"), QStringLiteral("in_process_no_os_injection")},
        {QStringLiteral("maxCaptureScale"), 2}};
    object[QStringLiteral("windowId")] = m_part ? m_part->redbeamWindowId() : QString();
    object[QStringLiteral("windowRole")] = m_part && m_part->redbeamWindowRole() == RedbeamWindowRole::Context ? QStringLiteral("context") : QStringLiteral("project");
    object[QStringLiteral("documentId")] = m_part ? m_part->redbeamDocumentId() : QString();
    if (m_part && m_part->m_redbeamProjectSession) {
        object[QStringLiteral("projectId")] = m_part->m_redbeamProjectSession->projectId();
    }
    return object;
}

QJsonObject RedbeamAutomationBridge::executeProjectCommand(const QJsonObject &params)
{
    if (!m_part || !m_part->m_redbeamProjectSession) {
        return redbeamBridgeFailure(QStringLiteral("RB_PROJECT_NOT_OPEN"), QStringLiteral("No REDBEAM project session is attached to this viewer."));
    }
    const QString name = params.value(QStringLiteral("command")).toString().trimmed().toLower();
    const QSet<QString> manualOnly{QStringLiteral("accept_change_set"),
                                   QStringLiteral("reject_change_set"),
                                   QStringLiteral("revise_change_set"),
                                   QStringLiteral("export_artifact")};
    if (manualOnly.contains(name)) {
        return redbeamBridgeFailure(QStringLiteral("RB_REVIEW_USER_ACTION_REQUIRED"),
                                    QStringLiteral("Accept, reject, revise, and Save As decisions must be performed by the user in REDBEAM."));
    }
    if (name == QLatin1String("propose_change_set")) {
        const QJsonArray proposedCommands = params.value(QStringLiteral("payload")).toObject().value(QStringLiteral("commands")).toArray();
        for (const QJsonValue &value : proposedCommands) {
            const QString itemName = value.toObject().value(QStringLiteral("type")).toString().trimmed().toLower();
            if (manualOnly.contains(itemName)) {
                return redbeamBridgeFailure(QStringLiteral("RB_REVIEW_USER_ACTION_REQUIRED"),
                                            QStringLiteral("A proposed change set cannot contain review decisions or artifact export records."));
            }
        }
    }
    static const QHash<QString, RedbeamCommandType> commands{
        {QStringLiteral("create_estimate"), RedbeamCommandType::CreateEstimate},
        {QStringLiteral("copy_estimate"), RedbeamCommandType::CopyEstimate},
        {QStringLiteral("create_scope"), RedbeamCommandType::CreateScope},
        {QStringLiteral("update_scope_specifications"), RedbeamCommandType::UpdateScopeSpecifications},
        {QStringLiteral("archive_scope"), RedbeamCommandType::ArchiveScope},
        {QStringLiteral("set_page_calibration"), RedbeamCommandType::SetPageCalibration},
        {QStringLiteral("create_markup"), RedbeamCommandType::CreateMarkup},
        {QStringLiteral("update_markup"), RedbeamCommandType::UpdateMarkup},
        {QStringLiteral("assign_markup"), RedbeamCommandType::AssignMarkup},
        {QStringLiteral("delete_markup"), RedbeamCommandType::DeleteMarkup},
        {QStringLiteral("restore_markup"), RedbeamCommandType::RestoreMarkup},
        {QStringLiteral("run_scope_calculation"), RedbeamCommandType::RunScopeCalculation},
        {QStringLiteral("freeze_layout"), RedbeamCommandType::FreezeLayout},
        {QStringLiteral("create_task"), RedbeamCommandType::CreateTask},
        {QStringLiteral("submit_task_message"), RedbeamCommandType::SubmitTaskMessage},
        {QStringLiteral("propose_change_set"), RedbeamCommandType::ProposeChangeSet},
        {QStringLiteral("accept_change_set"), RedbeamCommandType::AcceptChangeSet},
        {QStringLiteral("reject_change_set"), RedbeamCommandType::RejectChangeSet},
        {QStringLiteral("revise_change_set"), RedbeamCommandType::ReviseChangeSet},
        {QStringLiteral("generate_artifact"), RedbeamCommandType::GenerateArtifact},
        {QStringLiteral("export_artifact"), RedbeamCommandType::ExportArtifact},
    };
    if (!commands.contains(name)) {
        return redbeamBridgeFailure(QStringLiteral("RB_COMMAND_UNSUPPORTED"), QStringLiteral("The requested REDBEAM command is not supported."));
    }
    RedbeamCommand command;
    command.type = commands.value(name);
    command.payload = params.value(QStringLiteral("payload")).toObject();
    command.origin = RedbeamCommandOrigin::Mcp;
    command.actorId = params.value(QStringLiteral("actorId")).toString(QStringLiteral("mcp"));
    command.idempotencyKey = params.value(QStringLiteral("idempotencyKey")).toString();
    const RedbeamCommandResult result = m_part->m_redbeamProjectSession->commands()->execute(command);
    return {{QStringLiteral("ok"), result.ok},
            {QStringLiteral("errorCode"), result.errorCode},
            {QStringLiteral("errorMessage"), result.errorMessage},
            {QStringLiteral("activityId"), result.activityId},
            {QStringLiteral("changeSetId"), result.changeSetId},
            {QStringLiteral("data"), result.data}};
}

QJsonObject RedbeamAutomationBridge::executeProjectQuery(const QJsonObject &params) const
{
    if (!m_part || !m_part->m_redbeamProjectSession) {
        return redbeamBridgeFailure(QStringLiteral("RB_PROJECT_NOT_OPEN"), QStringLiteral("No REDBEAM project session is attached to this viewer."));
    }
    const QString name = params.value(QStringLiteral("query")).toString().trimmed().toLower();
    static const QHash<QString, RedbeamQueryType> queries{
        {QStringLiteral("project_summary"), RedbeamQueryType::ProjectSummary},
        {QStringLiteral("estimates"), RedbeamQueryType::Estimates},
        {QStringLiteral("estimate"), RedbeamQueryType::Estimate},
        {QStringLiteral("documents"), RedbeamQueryType::Documents},
        {QStringLiteral("document_navigation"), RedbeamQueryType::DocumentNavigation},
        {QStringLiteral("search_project"), RedbeamQueryType::SearchProject},
        {QStringLiteral("scopes"), RedbeamQueryType::Scopes},
        {QStringLiteral("scope_workspace"), RedbeamQueryType::ScopeWorkspace},
        {QStringLiteral("page_markup_projection"), RedbeamQueryType::PageMarkupProjection},
        {QStringLiteral("calculation_result"), RedbeamQueryType::CalculationResult},
        {QStringLiteral("tasks"), RedbeamQueryType::Tasks},
        {QStringLiteral("task"), RedbeamQueryType::Task},
        {QStringLiteral("reviews"), RedbeamQueryType::Reviews},
        {QStringLiteral("artifacts"), RedbeamQueryType::Artifacts},
        {QStringLiteral("legacy_imports"), RedbeamQueryType::LegacyImports},
        {QStringLiteral("activity"), RedbeamQueryType::Activity},
        {QStringLiteral("job_status"), RedbeamQueryType::JobStatus},
    };
    if (!queries.contains(name)) {
        return redbeamBridgeFailure(QStringLiteral("RB_QUERY_UNSUPPORTED"), QStringLiteral("The requested REDBEAM query is not supported."));
    }
    const RedbeamQueryResult result = m_part->m_redbeamProjectSession->queries()->execute(
        {queries.value(name), params.value(QStringLiteral("parameters")).toObject()});
    return {{QStringLiteral("ok"), result.ok},
            {QStringLiteral("errorCode"), result.errorCode},
            {QStringLiteral("errorMessage"), result.errorMessage},
            {QStringLiteral("data"), result.data}};
}

QJsonObject RedbeamAutomationBridge::startTakeoffInference(const QJsonObject &params)
{
    if (!m_part || !m_part->m_document || !m_part->m_redbeamProjectSession || !m_part->m_redbeamScopeStore
        || m_part->m_redbeamProjectDocumentId.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_NOT_READY"), QStringLiteral("A hydrated local REDBEAM project document is required."));
    }
    const QString scopeId = params.value(QStringLiteral("scopeId")).toString().trimmed();
    const RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->scopeById(scopeId);
    if (scope.id.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_SCOPE_NOT_FOUND"), QStringLiteral("The requested overhead scope does not exist."));
    }
    const QString documentPath = m_part->realUrl().toLocalFile();
    const QString documentSha256 = params.value(QStringLiteral("documentSha256")).toString().trimmed().toUpper().isEmpty()
        ? sha256File(documentPath)
        : params.value(QStringLiteral("documentSha256")).toString().trimmed().toUpper();
    if (documentPath.isEmpty() || documentSha256.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_DOCUMENT_HASH_FAILED"), QStringLiteral("The focused local drawing could not be hashed."));
    }

    QJsonArray candidatePages;
    QSet<int> seenPages;
    for (const QJsonValue &value : params.value(QStringLiteral("candidatePages")).toArray()) {
        const int pageNumber = value.toInt();
        if (pageNumber > 0 && pageNumber <= static_cast<int>(m_part->m_document->pages()) && !seenPages.contains(pageNumber)) {
            seenPages.insert(pageNumber);
            candidatePages.append(pageNumber);
        }
    }
    if (candidatePages.isEmpty()) {
        for (int pageNumber = 1; pageNumber <= static_cast<int>(m_part->m_document->pages()); ++pageNumber) candidatePages.append(pageNumber);
    }

    QJsonObject pageIds;
    for (const QJsonValue &value : candidatePages) {
        const int pageNumber = value.toInt();
        const QString pageId = m_part->m_redbeamProjectSession->pageId(m_part->m_redbeamProjectDocumentId, pageNumber - 1);
        if (pageId.isEmpty()) {
            return redbeamBridgeFailure(QStringLiteral("RB_PROJECT_PAGE_NOT_FOUND"), QStringLiteral("The project page registry is incomplete."));
        }
        pageIds.insert(QString::number(pageNumber), pageId);
    }

    QJsonObject drawingEvidence = params.value(QStringLiteral("drawingEvidence")).toObject();
    drawingEvidence.insert(QStringLiteral("pageIds"), pageIds);
    RedbeamTakeoffInferenceRequest request;
    request.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    request.projectId = m_part->m_redbeamProjectSession->projectId();
    request.estimateId = params.value(QStringLiteral("estimateId")).toString(m_part->m_redbeamProjectSession->activeEstimateId());
    request.scopeId = scope.id;
    request.documentId = m_part->m_redbeamProjectDocumentId;
    request.documentSha256 = documentSha256;
    request.documentPath = documentPath;
    request.drawingEvidence = drawingEvidence;
    for (const QJsonValue &value : candidatePages) request.candidatePages.append(value.toInt());
    request.modelVersion = params.value(QStringLiteral("modelVersion")).toString(QStringLiteral("unconfigured"));
    request.alwaysPropose = true;

    QString error;
    const QString jobId = m_part->m_redbeamProjectSession->jobs()->create(QStringLiteral("takeoff_inference"), request.toJson(), &error);
    if (jobId.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_JOB_FAILED"), error);
    }
    QString cacheRoot = params.value(QStringLiteral("cacheRoot")).toString();
    if (cacheRoot.isEmpty()) cacheRoot = QDir(m_part->m_redbeamProjectSession->rootPath()).filePath(QStringLiteral(".redbeam/cache/takeoff"));
    if (RedbeamTakeoffRenderService::isProtectedSharePointPath(cacheRoot)) {
        m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("failed"), 1.0, {{QStringLiteral("errorCode"), QStringLiteral("RB_SHAREPOINT_WRITE_BLOCKED")}});
        return redbeamBridgeFailure(QStringLiteral("RB_SHAREPOINT_WRITE_BLOCKED"), QStringLiteral("Model caches may never be written inside the protected SharePoint source."));
    }
    QJsonObject context{{QStringLiteral("schemaVersion"), 2},
                        {QStringLiteral("jobId"), jobId},
                        {QStringLiteral("request"), request.toJson()},
                        {QStringLiteral("cacheRoot"), cacheRoot},
                        {QStringLiteral("candidatePages"), candidatePages},
                        {QStringLiteral("nextPage"), 0},
                        {QStringLiteral("artifacts"), QJsonArray()},
                        {QStringLiteral("shadowMode"), params.value(QStringLiteral("shadowMode")).toBool(false)},
                        {QStringLiteral("stage"), QStringLiteral("rendering")}};
    if (!persistTakeoffJobContext(jobId, context, &error)) {
        m_part->m_redbeamProjectSession->jobs()->update(
            jobId,
            QStringLiteral("failed"),
            1.0,
            {{QStringLiteral("errorCode"), QStringLiteral("RB_TAKEOFF_CHECKPOINT_FAILED")}, {QStringLiteral("errorMessage"), error}});
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_CHECKPOINT_FAILED"), error);
    }
    m_takeoffRequestJobs.insert(request.requestId, jobId);
    m_takeoffJobContexts.insert(jobId, context);
    m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("running"), 0.01, {{QStringLiteral("stage"), QStringLiteral("rendering")}});
    QTimer::singleShot(0, this, [this, jobId] { continueTakeoffRender(jobId); });
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("jobId"), jobId},
            {QStringLiteral("requestId"), request.requestId},
            {QStringLiteral("candidatePages"), candidatePages},
            {QStringLiteral("shadowMode"), params.value(QStringLiteral("shadowMode")).toBool(false)},
            {QStringLiteral("status"), QStringLiteral("queued_for_local_render")}};
}

QJsonObject RedbeamAutomationBridge::resumeTakeoffInference(const QJsonObject &params)
{
    if (!m_part || !m_part->m_document || !m_part->m_redbeamProjectSession || m_part->m_redbeamProjectDocumentId.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_NOT_READY"), QStringLiteral("A hydrated local REDBEAM project document is required."));
    }
    const QString jobId = params.value(QStringLiteral("jobId")).toString().trimmed();
    if (jobId.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_JOB_NOT_FOUND"), QStringLiteral("A takeoff job id is required."));
    }
    if (m_takeoffJobContexts.contains(jobId)) {
        return {{QStringLiteral("ok"), true}, {QStringLiteral("jobId"), jobId}, {QStringLiteral("status"), QStringLiteral("already_running")}};
    }
    QString cacheRoot = params.value(QStringLiteral("cacheRoot")).toString();
    if (cacheRoot.isEmpty()) cacheRoot = QDir(m_part->m_redbeamProjectSession->rootPath()).filePath(QStringLiteral(".redbeam/cache/takeoff"));
    QString error;
    QJsonObject context = loadTakeoffJobContext(cacheRoot, jobId, &error);
    if (context.isEmpty()) return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_CHECKPOINT_NOT_FOUND"), error);
    const QString priorStage = context.value(QStringLiteral("stage")).toString();
    if (priorStage == QLatin1String("completed")) {
        return {{QStringLiteral("ok"), true}, {QStringLiteral("jobId"), jobId}, {QStringLiteral("status"), QStringLiteral("already_completed")}};
    }
    if (priorStage == QLatin1String("cancelled") && !params.value(QStringLiteral("restartCancelled")).toBool(false)) {
        return redbeamBridgeFailure(
            QStringLiteral("RB_TAKEOFF_JOB_CANCELLED"),
            QStringLiteral("The job was cancelled intentionally; set restartCancelled to resume it."));
    }
    const RedbeamTakeoffInferenceRequest request = RedbeamTakeoffInferenceRequest::fromJson(context.value(QStringLiteral("request")).toObject());
    if (request.projectId != m_part->m_redbeamProjectSession->projectId()
        || request.documentId != m_part->m_redbeamProjectDocumentId
        || request.documentSha256 != sha256File(m_part->realUrl().toLocalFile())) {
        return redbeamBridgeFailure(
            QStringLiteral("RB_TAKEOFF_CHECKPOINT_TARGET_MISMATCH"),
            QStringLiteral("The checkpoint belongs to a different project or drawing revision."));
    }
    context.insert(QStringLiteral("stage"), QStringLiteral("rendering"));
    context.insert(QStringLiteral("cacheRoot"), cacheRoot);
    if (!persistTakeoffJobContext(jobId, context, &error)) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_CHECKPOINT_FAILED"), error);
    }
    m_takeoffRequestJobs.insert(request.requestId, jobId);
    m_takeoffJobContexts.insert(jobId, context);
    m_part->m_redbeamProjectSession->jobs()->update(
        jobId,
        QStringLiteral("running"),
        0.05,
        {{QStringLiteral("stage"), QStringLiteral("resuming")}, {QStringLiteral("requestId"), request.requestId}});
    QTimer::singleShot(0, this, [this, jobId] { continueTakeoffRender(jobId); });
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("jobId"), jobId},
            {QStringLiteral("requestId"), request.requestId},
            {QStringLiteral("nextPage"), context.value(QStringLiteral("nextPage"))},
            {QStringLiteral("status"), QStringLiteral("resumed_from_local_checkpoint")}};
}

void RedbeamAutomationBridge::continueTakeoffRender(const QString &jobId)
{
    if (!m_takeoffJobContexts.contains(jobId) || !m_part || !m_part->m_document || !m_part->m_redbeamProjectSession) return;
    // Honor the durable cancellation flag between slices (Round 3 defect #05:
    // cancel was a no-op because the render loop never checked it).
    if (m_part->m_redbeamProjectSession->jobs()->cancellationRequested(jobId)) {
        QJsonObject cancelled = m_takeoffJobContexts.take(jobId);
        const QString requestId = cancelled.value(QStringLiteral("request")).toObject().value(QStringLiteral("requestId")).toString();
        m_takeoffRequestJobs.remove(requestId);
        cancelled.insert(QStringLiteral("stage"), QStringLiteral("cancelled"));
        persistTakeoffJobContext(jobId, cancelled);
        m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("cancelled"), 1.0, {{QStringLiteral("requestId"), requestId}});
        return;
    }
    QJsonObject context = m_takeoffJobContexts.value(jobId);
    const QJsonArray pages = context.value(QStringLiteral("candidatePages")).toArray();
    const int nextPage = context.value(QStringLiteral("nextPage")).toInt();
    if (nextPage >= pages.size()) {
        RedbeamTakeoffInferenceRequest request = RedbeamTakeoffInferenceRequest::fromJson(context.value(QStringLiteral("request")).toObject());
        request.drawingEvidence.insert(QStringLiteral("renderArtifacts"), context.value(QStringLiteral("artifacts")));
        context.insert(QStringLiteral("stage"), QStringLiteral("inference"));
        context.insert(QStringLiteral("request"), request.toJson());
        m_takeoffJobContexts[jobId] = context;
        QString checkpointError;
        if (!persistTakeoffJobContext(jobId, context, &checkpointError)) {
            m_takeoffJobContexts.remove(jobId);
            m_takeoffRequestJobs.remove(request.requestId);
            m_part->m_redbeamProjectSession->jobs()->update(
                jobId,
                QStringLiteral("failed"),
                1.0,
                {{QStringLiteral("errorCode"), QStringLiteral("RB_TAKEOFF_CHECKPOINT_FAILED")},
                 {QStringLiteral("errorMessage"), checkpointError}});
            return;
        }
        m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("running"), 0.70, {{QStringLiteral("stage"), QStringLiteral("inference")}});
        m_takeoffInferenceClient->infer(request);
        return;
    }

    const int pageNumber = pages.at(nextPage).toInt();
    const RedbeamTakeoffInferenceRequest request = RedbeamTakeoffInferenceRequest::fromJson(context.value(QStringLiteral("request")).toObject());

    // One render worker at a time. If it is already rendering this job the
    // process signals drive progression; if it is busy with another job,
    // check back shortly.
    if (m_takeoffRenderProcess && m_takeoffRenderProcess->state() != QProcess::NotRunning) {
        if (m_takeoffRenderJobId != jobId) {
            QTimer::singleShot(500, this, [this, jobId] { continueTakeoffRender(jobId); });
        }
        return;
    }

    const QString rendererScript = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("redbeam-takeoff-page-renderer.py"));
    if (!QFileInfo::exists(rendererScript)) {
        failTakeoffJob(jobId, request.requestId, QStringLiteral("RB_TAKEOFF_RENDER_FAILED"),
                       QStringLiteral("The page renderer script is missing: %1").arg(rendererScript));
        return;
    }
    if (!m_takeoffRenderProcess) {
        m_takeoffRenderProcess = new QProcess(this);
        m_takeoffRenderProcess->setProcessChannelMode(QProcess::SeparateChannels);
        connect(m_takeoffRenderProcess, &QProcess::readyReadStandardOutput, this, &RedbeamAutomationBridge::takeoffRenderStdout);
        connect(m_takeoffRenderProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, &RedbeamAutomationBridge::takeoffRenderFinished);
    }
    m_takeoffRenderJobId = jobId;
    m_takeoffRenderStdout.clear();
    const QJsonObject payload{{QStringLiteral("pdfPath"), request.documentPath},
                              {QStringLiteral("pageIndex"), pageNumber - 1},
                              {QStringLiteral("cacheRoot"), context.value(QStringLiteral("cacheRoot")).toString()},
                              {QStringLiteral("cacheKey"), RedbeamTakeoffRenderService::cacheKey(request.documentSha256, pageNumber - 1, request.renderProfile)},
                              {QStringLiteral("profile"), request.renderProfile.toJson()}};
    m_takeoffRenderProcess->start(redbeamRendererPython(), {rendererScript});
    if (!m_takeoffRenderProcess->waitForStarted(5000)) {
        m_takeoffRenderJobId.clear();
        failTakeoffJob(jobId, request.requestId, QStringLiteral("RB_TAKEOFF_RENDER_FAILED"), QStringLiteral("The page renderer process could not start."));
        return;
    }
    m_takeoffRenderProcess->write(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    m_takeoffRenderProcess->closeWriteChannel();
}

QString RedbeamAutomationBridge::redbeamRendererPython()
{
    static QString resolved;
    if (!resolved.isEmpty()) {
        return resolved;
    }
    QStringList candidates{QStandardPaths::findExecutable(QStringLiteral("python")),
                           QStringLiteral("C:/Python313/python.exe"),
                           QStringLiteral("C:/Python312/python.exe")};
    for (const QString &candidate : std::as_const(candidates)) {
        if (!candidate.isEmpty() && QFileInfo::exists(candidate)) {
            resolved = candidate;
            return resolved;
        }
    }
    resolved = QStringLiteral("python");
    return resolved;
}

void RedbeamAutomationBridge::failTakeoffJob(const QString &jobId, const QString &requestId, const QString &code, const QString &message)
{
    m_takeoffJobContexts.remove(jobId);
    m_takeoffRequestJobs.remove(requestId);
    if (m_part && m_part->m_redbeamProjectSession) {
        m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("failed"), 1.0,
                                                        {{QStringLiteral("errorCode"), code}, {QStringLiteral("errorMessage"), message}});
    }
}

void RedbeamAutomationBridge::takeoffRenderStdout()
{
    if (!m_takeoffRenderProcess) {
        return;
    }
    m_takeoffRenderStdout += m_takeoffRenderProcess->readAllStandardOutput();
    const QString jobId = m_takeoffRenderJobId;
    if (jobId.isEmpty() || !m_part || !m_part->m_redbeamProjectSession || !m_takeoffJobContexts.contains(jobId)) {
        return;
    }
    // Kill promptly on a durable cancel; finalization happens in finished().
    if (m_part->m_redbeamProjectSession->jobs()->cancellationRequested(jobId)) {
        m_takeoffRenderProcess->kill();
        return;
    }
    const QJsonObject context = m_takeoffJobContexts.value(jobId);
    const QJsonArray pages = context.value(QStringLiteral("candidatePages")).toArray();
    const int nextPage = context.value(QStringLiteral("nextPage")).toInt();
    int newlineIndex = -1;
    QJsonObject lastProgress;
    QByteArray remaining = m_takeoffRenderStdout;
    while ((newlineIndex = remaining.indexOf('\n')) >= 0) {
        const QJsonObject line = QJsonDocument::fromJson(remaining.left(newlineIndex).trimmed()).object();
        remaining = remaining.mid(newlineIndex + 1);
        if (line.contains(QStringLiteral("totalTiles"))) {
            lastProgress = line;
        }
    }
    if (!lastProgress.isEmpty()) {
        const double tilesDone = lastProgress.value(QStringLiteral("tilesDone")).toDouble();
        const double totalTiles = std::max(1.0, lastProgress.value(QStringLiteral("totalTiles")).toDouble());
        const double pageFraction = (double(nextPage) + tilesDone / totalTiles) / double(std::max<qsizetype>(1, pages.size()));
        m_part->m_redbeamProjectSession->jobs()->update(m_takeoffRenderJobId, QStringLiteral("running"), 0.05 + 0.60 * pageFraction,
                                                        {{QStringLiteral("stage"), QStringLiteral("rendering")},
                                                         {QStringLiteral("tilesDone"), lastProgress.value(QStringLiteral("tilesDone"))},
                                                         {QStringLiteral("totalTiles"), lastProgress.value(QStringLiteral("totalTiles"))}});
    }
}

void RedbeamAutomationBridge::takeoffRenderFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    const QString jobId = m_takeoffRenderJobId;
    m_takeoffRenderJobId.clear();
    if (jobId.isEmpty() || !m_part || !m_part->m_redbeamProjectSession) {
        return;
    }
    m_takeoffRenderStdout += m_takeoffRenderProcess ? m_takeoffRenderProcess->readAllStandardOutput() : QByteArray();
    // Cancelled (either the context is gone or the durable flag is set).
    if (!m_takeoffJobContexts.contains(jobId) || m_part->m_redbeamProjectSession->jobs()->cancellationRequested(jobId)) {
        QJsonObject cancelled = m_takeoffJobContexts.take(jobId);
        if (!cancelled.isEmpty()) {
            const QString requestId = cancelled.value(QStringLiteral("request")).toObject().value(QStringLiteral("requestId")).toString();
            m_takeoffRequestJobs.remove(requestId);
            cancelled.insert(QStringLiteral("stage"), QStringLiteral("cancelled"));
            persistTakeoffJobContext(jobId, cancelled);
            m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("cancelled"), 1.0, {});
        }
        return;
    }
    QJsonObject context = m_takeoffJobContexts.value(jobId);
    const QString requestId = context.value(QStringLiteral("request")).toObject().value(QStringLiteral("requestId")).toString();
    QJsonObject finalLine;
    const QList<QByteArray> lines = m_takeoffRenderStdout.split('\n');
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QJsonObject parsed = QJsonDocument::fromJson(it->trimmed()).object();
        if (parsed.contains(QStringLiteral("ok"))) {
            finalLine = parsed;
            break;
        }
    }
    if (exitStatus != QProcess::NormalExit || exitCode != 0 || finalLine.value(QStringLiteral("ok")).toBool() != true) {
        const QString stderrTail = m_takeoffRenderProcess ? QString::fromUtf8(m_takeoffRenderProcess->readAllStandardError().right(400)) : QString();
        failTakeoffJob(jobId, requestId, QStringLiteral("RB_TAKEOFF_RENDER_FAILED"),
                       finalLine.value(QStringLiteral("error")).toString(stderrTail.isEmpty() ? QStringLiteral("The page renderer exited abnormally.") : stderrTail));
        return;
    }
    const QJsonArray pages = context.value(QStringLiteral("candidatePages")).toArray();
    const int nextPage = context.value(QStringLiteral("nextPage")).toInt();
    QJsonArray artifacts = context.value(QStringLiteral("artifacts")).toArray();
    artifacts.append(finalLine.value(QStringLiteral("artifact")).toObject());
    context.insert(QStringLiteral("artifacts"), artifacts);
    context.insert(QStringLiteral("nextPage"), nextPage + 1);
    context.insert(QStringLiteral("stage"), QStringLiteral("rendering"));
    m_takeoffJobContexts[jobId] = context;
    QString checkpointError;
    if (!persistTakeoffJobContext(jobId, context, &checkpointError)) {
        failTakeoffJob(jobId, requestId, QStringLiteral("RB_TAKEOFF_CHECKPOINT_FAILED"), checkpointError);
        return;
    }
    const double progress = 0.05 + 0.60 * double(nextPage + 1) / double(std::max<qsizetype>(1, pages.size()));
    m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("running"), progress,
                                                    {{QStringLiteral("stage"), QStringLiteral("rendering")}, {QStringLiteral("pageNumber"), pages.at(nextPage).toInt()}});
    QTimer::singleShot(0, this, [this, jobId] { continueTakeoffRender(jobId); });
}

// Remediation plan WS7.2 (Round 3 defect #10): export used to be reachable
// only through a native Save dialog. Automation can now GENERATE the takeoff
// package into the project-managed drafts area and propose the artifact
// record for review; delivering the file anywhere outside the project
// (Save As) remains a manual REDBEAM action.
QJsonObject RedbeamAutomationBridge::generateTakeoffExport(const QJsonObject &params)
{
    if (!m_part || !m_part->m_document || !m_part->m_redbeamScopePanel || !m_part->m_redbeamScopeStore || !m_part->m_redbeamProjectSession) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_NOT_READY"), QStringLiteral("A hydrated local REDBEAM project document is required."));
    }

    // WS2 residue: the interactive gate checks the focused document; a scope
    // incomplete in an UNFOCUSED document must block the export too.
    QJsonArray aggregateBlockers;
    for (const RedbeamScopeDefinition &scope : m_part->m_redbeamScopeStore->scopes()) {
        const QJsonObject summary = redbeamProjectCalculationSummary(m_part->m_redbeamProjectSession, scope);
        if (summary.value(QStringLiteral("markedPages")).toInt() > 0 && !summary.value(QStringLiteral("complete")).toBool()) {
            for (const QJsonValue &documentValue : summary.value(QStringLiteral("documents")).toArray()) {
                const QJsonObject documentSlice = documentValue.toObject();
                for (const QJsonValue &blockerValue : documentSlice.value(QStringLiteral("blockers")).toArray()) {
                    QJsonObject blocker = blockerValue.toObject();
                    blocker.insert(QStringLiteral("scopeLabel"), scope.label);
                    blocker.insert(QStringLiteral("relativePath"), documentSlice.value(QStringLiteral("relativePath")));
                    aggregateBlockers.append(blocker);
                }
            }
        }
    }
    if (!aggregateBlockers.isEmpty()) {
        QJsonObject failure = redbeamBridgeFailure(QStringLiteral("RB_EXPORT_INCOMPLETE"),
                                                   QStringLiteral("Export is blocked: scopes have marked pages that are not ready in at least one project document."));
        failure[QStringLiteral("blockers")] = aggregateBlockers;
        return failure;
    }

    const QString draftId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString draftDirectory = QDir(m_part->m_redbeamProjectSession->rootPath()).filePath(QStringLiteral(".redbeam/artifacts/drafts/%1").arg(draftId));
    if (!QDir().mkpath(draftDirectory)) {
        return redbeamBridgeFailure(QStringLiteral("RB_EXPORT_WRITE_FAILED"), QStringLiteral("The managed drafts directory could not be created."));
    }
    const QString baseName = QFileInfo(m_part->realUrl().toLocalFile()).completeBaseName();
    const QString pdfPath = QDir(draftDirectory).filePath((baseName.isEmpty() ? QStringLiteral("redbeam-takeoff-export") : baseName + QStringLiteral("-redbeam-takeoff-export")) + QStringLiteral(".pdf"));

    QString tsvPath;
    QString error;
    if (!m_part->m_redbeamScopePanel->generateTakeoffExport(pdfPath, &tsvPath, &error)) {
        return redbeamBridgeFailure(QStringLiteral("RB_EXPORT_INCOMPLETE"), error);
    }

    QString fingerprint;
    QFile output(pdfPath);
    if (output.open(QIODevice::ReadOnly)) {
        fingerprint = QString::fromLatin1(QCryptographicHash::hash(output.readAll(), QCryptographicHash::Sha256).toHex());
    }

    // Propose the artifact record through the normal review path (Mcp origin).
    RedbeamCommand artifactCommand;
    artifactCommand.type = RedbeamCommandType::GenerateArtifact;
    artifactCommand.payload = QJsonObject{{QStringLiteral("artifactType"), QStringLiteral("quantity_report")},
                                          {QStringLiteral("title"), QFileInfo(pdfPath).fileName()},
                                          {QStringLiteral("initialState"), QStringLiteral("accepted_pending_save")},
                                          {QStringLiteral("managedPath"), pdfPath},
                                          {QStringLiteral("metadata"),
                                           QJsonObject{{QStringLiteral("tsvPath"), tsvPath},
                                                       {QStringLiteral("contentFingerprint"), fingerprint},
                                                       {QStringLiteral("sourceDocumentPath"), m_part->realUrl().toLocalFile()},
                                                       {QStringLiteral("formats"), QJsonArray{QStringLiteral("pdf"), QStringLiteral("tsv")}}}}};
    artifactCommand.origin = RedbeamCommandOrigin::Mcp;
    artifactCommand.actorId = params.value(QStringLiteral("actorId")).toString(QStringLiteral("mcp"));
    artifactCommand.idempotencyKey = params.value(QStringLiteral("idempotencyKey")).toString();
    const RedbeamCommandResult proposal = m_part->m_redbeamProjectSession->commands()->execute(artifactCommand);
    if (!proposal.ok) {
        return redbeamBridgeFailure(proposal.errorCode, proposal.errorMessage);
    }

    return {{QStringLiteral("ok"), true},
            {QStringLiteral("pdfPath"), pdfPath},
            {QStringLiteral("tsvPath"), tsvPath},
            {QStringLiteral("contentFingerprint"), fingerprint},
            {QStringLiteral("changeSetId"), proposal.changeSetId},
            {QStringLiteral("artifactState"), QStringLiteral("proposed")},
            {QStringLiteral("note"), QStringLiteral("Files are project-managed drafts. Accepting the proposal records the artifact; Save As delivery remains a manual REDBEAM action.")}};
}

QJsonObject RedbeamAutomationBridge::cancelTakeoffInference(const QJsonObject &params)
{
    const QString jobId = params.value(QStringLiteral("jobId")).toString();
    QJsonObject context = m_takeoffJobContexts.take(jobId);
    if (jobId.isEmpty() || context.isEmpty() || !m_part || !m_part->m_redbeamProjectSession) {
        return redbeamBridgeFailure(QStringLiteral("RB_TAKEOFF_JOB_NOT_FOUND"), QStringLiteral("The takeoff job is not active."));
    }
    const QString requestId = context.value(QStringLiteral("request")).toObject().value(QStringLiteral("requestId")).toString();
    m_takeoffRequestJobs.remove(requestId);
    m_takeoffInferenceClient->cancel(requestId);
    context.insert(QStringLiteral("stage"), QStringLiteral("cancelled"));
    persistTakeoffJobContext(jobId, context);
    m_part->m_redbeamProjectSession->jobs()->requestCancellation(jobId);
    m_part->m_redbeamProjectSession->jobs()->update(jobId, QStringLiteral("cancelled"), 1.0, {{QStringLiteral("requestId"), requestId}});
    if (m_takeoffRenderJobId == jobId && m_takeoffRenderProcess && m_takeoffRenderProcess->state() != QProcess::NotRunning) {
        m_takeoffRenderProcess->kill();
    }
    return {{QStringLiteral("ok"), true}, {QStringLiteral("jobId"), jobId}, {QStringLiteral("status"), QStringLiteral("cancelled")}};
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
    object[QStringLiteral("projectId")] = m_part->m_redbeamProjectSession ? m_part->m_redbeamProjectSession->projectId() : QString();
    object[QStringLiteral("documentId")] = m_part->redbeamDocumentId();
    object[QStringLiteral("windowId")] = m_part->redbeamWindowId();
    object[QStringLiteral("windowRole")] = m_part->redbeamWindowRole() == RedbeamWindowRole::Context ? QStringLiteral("context") : QStringLiteral("project");
    object[QStringLiteral("capabilities")] = capabilities();
    return object;
}

QJsonObject RedbeamAutomationBridge::uiState() const
{
    QJsonObject object;
    QWidget *window = m_part && m_part->widget() ? m_part->widget()->window() : nullptr;
    if (!window) {
        object[QStringLiteral("ready")] = false;
        object[QStringLiteral("reason")] = QStringLiteral("window-not-ready");
        return object;
    }

    object[QStringLiteral("ready")] = true;
    object[QStringLiteral("window")] = QJsonObject{
        {QStringLiteral("objectName"), window->objectName()},
        {QStringLiteral("title"), window->windowTitle()},
        {QStringLiteral("width"), window->width()},
        {QStringLiteral("height"), window->height()},
        {QStringLiteral("visible"), window->isVisible()},
        {QStringLiteral("active"), window->isActiveWindow()},
        {QStringLiteral("maximized"), window->isMaximized()},
        {QStringLiteral("devicePixelRatio"), window->devicePixelRatioF()}};

    QWidget *focus = QApplication::focusWidget();
    if (focus && focus->window() == window) {
        object[QStringLiteral("focus")] = QJsonObject{
            {QStringLiteral("objectName"), focus->objectName()},
            {QStringLiteral("className"), QString::fromLatin1(focus->metaObject()->className())}};
    }

    QJsonArray controls;
    const QList<QWidget *> widgets = window->findChildren<QWidget *>();
    for (QWidget *widget : widgets) {
        if (!widget || widget->objectName().isEmpty()) {
            continue;
        }
        const QString objectName = widget->objectName();
        const bool isAutomationSurface = objectName.startsWith(QLatin1String("redbeam"))
            || objectName == QLatin1String("okularCommandPalette")
            || objectName == QLatin1String("okular::pageView")
            || objectName == QLatin1String("iSearchBar")
            || objectName == QLatin1String("SearchLineEdit");
        if (!isAutomationSurface) continue;
        const QRect geometry = widget->geometry();
        const QPoint windowOrigin = widget->parentWidget() ? widget->parentWidget()->mapTo(window, geometry.topLeft()) : geometry.topLeft();
        QJsonObject item{
            {QStringLiteral("objectName"), widget->objectName()},
            {QStringLiteral("className"), QString::fromLatin1(widget->metaObject()->className())},
            {QStringLiteral("visible"), widget->isVisibleTo(window)},
            {QStringLiteral("enabled"), widget->isEnabled()},
            {QStringLiteral("focused"), widget->hasFocus()},
            {QStringLiteral("hovered"), widget->underMouse() || widget->property("redbeamAutomationHovered").toBool()},
            {QStringLiteral("pressed"), widget->property("redbeamAutomationPressed").toBool()},
            {QStringLiteral("x"), windowOrigin.x()},
            {QStringLiteral("y"), windowOrigin.y()},
            {QStringLiteral("width"), geometry.width()},
            {QStringLiteral("height"), geometry.height()}};

        if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
            item[QStringLiteral("text")] = button->text().left(240);
            item[QStringLiteral("checkable")] = button->isCheckable();
            item[QStringLiteral("checked")] = button->isChecked();
            item[QStringLiteral("pressed")] = button->isDown() || widget->property("redbeamAutomationPressed").toBool();
        } else if (auto *label = qobject_cast<QLabel *>(widget)) {
            item[QStringLiteral("text")] = label->text().left(240);
        } else if (auto *tabs = qobject_cast<QTabBar *>(widget)) {
            item[QStringLiteral("currentIndex")] = tabs->currentIndex();
            QJsonArray tabItems;
            for (int index = 0; index < tabs->count(); ++index) {
                tabItems.append(QJsonObject{{QStringLiteral("index"), index},
                                            {QStringLiteral("text"), tabs->tabText(index)},
                                            {QStringLiteral("enabled"), tabs->isTabEnabled(index)},
                                            {QStringLiteral("visible"), tabs->isTabVisible(index)}});
            }
            item[QStringLiteral("tabs")] = tabItems;
        } else if (auto *stack = qobject_cast<QStackedWidget *>(widget)) {
            item[QStringLiteral("currentIndex")] = stack->currentIndex();
            item[QStringLiteral("count")] = stack->count();
        } else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
            item[QStringLiteral("currentIndex")] = combo->currentIndex();
            item[QStringLiteral("currentText")] = combo->currentText().left(240);
            item[QStringLiteral("currentData")] = QJsonValue::fromVariant(combo->currentData());
        } else if (auto *spin = qobject_cast<QDoubleSpinBox *>(widget)) {
            item[QStringLiteral("value")] = spin->value();
            item[QStringLiteral("minimum")] = spin->minimum();
            item[QStringLiteral("maximum")] = spin->maximum();
        } else if (auto *edit = qobject_cast<QLineEdit *>(widget)) {
            item[QStringLiteral("placeholderText")] = edit->placeholderText().left(240);
            item[QStringLiteral("hasText")] = !edit->text().isEmpty();
            item[QStringLiteral("passwordProtected")] = edit->echoMode() != QLineEdit::Normal;
        }
        if (auto *view = qobject_cast<QAbstractItemView *>(widget)) {
            QJsonObject selection{{QStringLiteral("count"), view->selectionModel() ? view->selectionModel()->selectedIndexes().size() : 0},
                                  {QStringLiteral("currentRow"), view->currentIndex().row()},
                                  {QStringLiteral("currentColumn"), view->currentIndex().column()}};
            if (view->currentIndex().isValid()) {
                selection[QStringLiteral("currentText")] = view->currentIndex().data(Qt::DisplayRole).toString().left(240);
                selection[QStringLiteral("currentData")] = QJsonValue::fromVariant(view->currentIndex().data(Qt::UserRole));
            }
            item[QStringLiteral("selection")] = selection;
        }
        controls.append(item);
    }
    object[QStringLiteral("controls")] = controls;
    object[QStringLiteral("controlCount")] = controls.size();
    return object;
}

QJsonObject RedbeamAutomationBridge::listUiActions() const
{
    QJsonObject object;
    QWidget *window = m_part && m_part->widget() ? m_part->widget()->window() : nullptr;
    if (!m_part || !window) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_NOT_READY"), QStringLiteral("The REDBEAM window is not ready."));
    }

    QJsonArray actions;
    QSet<QAction *> seen;
    QList<QAction *> candidates = m_part->actionCollection()->actions();
    candidates.append(window->findChildren<QAction *>());
    for (QAction *action : std::as_const(candidates)) {
        if (!action || seen.contains(action) || action->objectName().isEmpty()) {
            continue;
        }
        seen.insert(action);
        QJsonArray shortcuts;
        for (const QKeySequence &sequence : action->shortcuts()) {
            if (!sequence.isEmpty()) shortcuts.append(sequence.toString(QKeySequence::PortableText));
        }
        actions.append(QJsonObject{{QStringLiteral("id"), action->objectName()},
                                   {QStringLiteral("text"), action->text().remove(QLatin1Char('&'))},
                                   {QStringLiteral("enabled"), action->isEnabled()},
                                   {QStringLiteral("checkable"), action->isCheckable()},
                                   {QStringLiteral("checked"), action->isChecked()},
                                   {QStringLiteral("shortcuts"), shortcuts}});
    }

    QJsonArray controls;
    for (QWidget *widget : window->findChildren<QWidget *>()) {
        if (!widget || widget->objectName().isEmpty()) continue;
        QStringList operations{QStringLiteral("focus")};
        operations.append(QStringLiteral("context_menu"));
        operations.append(QStringLiteral("hover"));
        operations.append(QStringLiteral("clear_hover"));
        if (qobject_cast<QAbstractButton *>(widget)) {
            operations.append(QStringLiteral("click"));
            operations.append(QStringLiteral("button_down"));
            operations.append(QStringLiteral("button_up"));
        }
        if (qobject_cast<QTabBar *>(widget) || qobject_cast<QTabWidget *>(widget)
            || qobject_cast<QStackedWidget *>(widget) || qobject_cast<QComboBox *>(widget)
            || qobject_cast<QSpinBox *>(widget)) {
            operations.append(QStringLiteral("set_index"));
        }
        if (qobject_cast<QDoubleSpinBox *>(widget)) operations.append(QStringLiteral("set_value"));
        if (qobject_cast<QListWidget *>(widget)) operations.append(QStringLiteral("activate_index"));
        if (qobject_cast<QTreeView *>(widget)) {
            operations.append(QStringLiteral("activate_text"));
            operations.append(QStringLiteral("activate_path"));
            operations.append(QStringLiteral("expand_all"));
            operations.append(QStringLiteral("collapse_all"));
        }
        if (auto *edit = qobject_cast<QLineEdit *>(widget); edit && edit->echoMode() == QLineEdit::Normal) {
            operations.append(QStringLiteral("set_text"));
        }
        controls.append(QJsonObject{{QStringLiteral("id"), widget->objectName()},
                                    {QStringLiteral("className"), QString::fromLatin1(widget->metaObject()->className())},
                                    {QStringLiteral("visible"), widget->isVisibleTo(window)},
                                    {QStringLiteral("enabled"), widget->isEnabled()},
                                    {QStringLiteral("operations"), QJsonArray::fromStringList(operations)}});
    }
    object[QStringLiteral("ok")] = true;
    object[QStringLiteral("actions")] = actions;
    object[QStringLiteral("controls")] = controls;
    return object;
}

QJsonObject RedbeamAutomationBridge::invokeUiAction(const QJsonObject &params)
{
    QWidget *window = m_part && m_part->widget() ? m_part->widget()->window() : nullptr;
    if (!m_part || !window) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_NOT_READY"), QStringLiteral("The REDBEAM window is not ready."));
    }
    const QString target = params.value(QStringLiteral("target")).toString().trimmed();
    const QString operation = params.value(QStringLiteral("operation")).toString(QStringLiteral("click")).trimmed().toLower();
    static const QRegularExpression safeTarget(QStringLiteral("^[A-Za-z0-9_.:#-]{1,160}$"));
    if (operation == QLatin1String("clear_hover")) {
        int cleared = 0;
        for (QWidget *candidate : window->findChildren<QWidget *>()) {
            if (!candidate || !candidate->property("redbeamAutomationHovered").toBool()) continue;
            if (!target.isEmpty() && candidate->objectName() != target) continue;
            candidate->setProperty("redbeamAutomationHovered", false);
            candidate->setAttribute(Qt::WA_UnderMouse, false);
            QEvent leave(QEvent::Leave);
            QCoreApplication::sendEvent(candidate, &leave);
            candidate->style()->unpolish(candidate);
            candidate->style()->polish(candidate);
            candidate->update();
            ++cleared;
        }
        return {{QStringLiteral("ok"), true},
                {QStringLiteral("target"), target},
                {QStringLiteral("operation"), operation},
                {QStringLiteral("cleared"), cleared},
                {QStringLiteral("ui"), uiState()}};
    }
    if (!safeTarget.match(target).hasMatch()) {
        return redbeamBridgeFailure(QStringLiteral("RB_UI_TARGET_INVALID"), QStringLiteral("A stable UI target object name is required."));
    }

    QAction *action = m_part->actionCollection()->action(target);
    if (!action) {
        const QList<QAction *> candidates = window->findChildren<QAction *>();
        for (QAction *candidate : candidates) {
            if (candidate && candidate->objectName() == target) {
                action = candidate;
                break;
            }
        }
    }
    if (action) {
        if (!action->isEnabled()) return redbeamBridgeFailure(QStringLiteral("RB_UI_ACTION_DISABLED"), QStringLiteral("The requested UI action is disabled."));
        if (operation != QLatin1String("click") && operation != QLatin1String("trigger")) {
            return redbeamBridgeFailure(QStringLiteral("RB_UI_OPERATION_UNSUPPORTED"), QStringLiteral("Actions support click or trigger."));
        }
        // Queue activations so modal UI opened by an action cannot block the
        // named-pipe response that initiated it. The next MCP call can then
        // inspect and drive the dialog through the same in-process channel.
        QTimer::singleShot(0, action, &QAction::trigger);
        return {{QStringLiteral("ok"), true}, {QStringLiteral("target"), target}, {QStringLiteral("operation"), QStringLiteral("trigger")}, {QStringLiteral("ui"), uiState()}};
    }

    QWidget *widget = window->findChild<QWidget *>(target);
    if (!widget) {
        return redbeamBridgeFailure(QStringLiteral("RB_UI_TARGET_NOT_FOUND"), QStringLiteral("The requested UI target was not found in the focused window."));
    }
    if (!widget->isEnabled()) {
        return redbeamBridgeFailure(QStringLiteral("RB_UI_ACTION_DISABLED"), QStringLiteral("The requested UI control is disabled."));
    }

    bool invoked = false;
    if (operation == QLatin1String("focus")) {
        widget->setFocus(Qt::OtherFocusReason);
        invoked = true;
    } else if (operation == QLatin1String("hover")) {
        for (QWidget *candidate : window->findChildren<QWidget *>()) {
            if (!candidate || candidate == widget || !candidate->property("redbeamAutomationHovered").toBool()) continue;
            candidate->setProperty("redbeamAutomationHovered", false);
            candidate->setAttribute(Qt::WA_UnderMouse, false);
            QEvent leave(QEvent::Leave);
            QCoreApplication::sendEvent(candidate, &leave);
            candidate->update();
        }
        widget->setProperty("redbeamAutomationHovered", true);
        widget->setAttribute(Qt::WA_UnderMouse, true);
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(widget, &enter);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
        widget->update();
        invoked = true;
    } else if (operation == QLatin1String("button_down") || operation == QLatin1String("button_up")) {
        if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
            const bool down = operation == QLatin1String("button_down");
            button->setDown(down);
            button->setProperty("redbeamAutomationPressed", down);
            button->update();
            invoked = true;
        }
    } else if (operation == QLatin1String("context_menu")) {
        QWidget *eventTarget = widget;
        if (auto *scrollArea = qobject_cast<QAbstractScrollArea *>(widget); scrollArea && scrollArea->viewport()) {
            eventTarget = scrollArea->viewport();
        }
        QPoint local = eventTarget->rect().center();
        if (auto *view = qobject_cast<QAbstractItemView *>(widget); view && view->currentIndex().isValid()) {
            const QRect currentRect = view->visualRect(view->currentIndex());
            if (currentRect.isValid() && eventTarget->rect().intersects(currentRect)) local = currentRect.center();
        }
        const QPoint global = eventTarget->mapToGlobal(local);
        QContextMenuEvent event(QContextMenuEvent::Mouse, local, global);
        QCoreApplication::sendEvent(eventTarget, &event);
        invoked = true;
    } else if (operation == QLatin1String("click")) {
        if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
            QTimer::singleShot(0, button, &QAbstractButton::click);
            invoked = true;
        } else {
            // Custom row widgets (scope picker, menu rows) handle raw mouse
            // events; synthesize a click for them.
            const QPoint local = widget->rect().center();
            const QPoint global = widget->mapToGlobal(local);
            QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(widget, &press);
            QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(widget, &release);
            invoked = true;
        }
    } else if (operation == QLatin1String("set_index")) {
        const int index = params.value(QStringLiteral("index")).toInt(-1);
        if (auto *tabs = qobject_cast<QTabBar *>(widget); tabs && index >= 0 && index < tabs->count()) {
            tabs->setCurrentIndex(index);
            invoked = true;
        } else if (auto *tabs = qobject_cast<QTabWidget *>(widget); tabs && index >= 0 && index < tabs->count()) {
            tabs->setCurrentIndex(index);
            invoked = true;
        } else if (auto *stack = qobject_cast<QStackedWidget *>(widget); stack && index >= 0 && index < stack->count()) {
            stack->setCurrentIndex(index);
            invoked = true;
        } else if (auto *combo = qobject_cast<QComboBox *>(widget); combo && index >= 0 && index < combo->count()) {
            combo->setCurrentIndex(index);
            invoked = true;
        } else if (auto *spin = qobject_cast<QSpinBox *>(widget); spin && index >= spin->minimum() && index <= spin->maximum()) {
            spin->setValue(index);
            QMetaObject::invokeMethod(spin, "editingFinished", Qt::DirectConnection);
            invoked = true;
        }
    } else if (operation == QLatin1String("set_text")) {
        const QString text = params.value(QStringLiteral("text")).toString().left(2000);
        if (auto *edit = qobject_cast<QLineEdit *>(widget); edit && edit->echoMode() == QLineEdit::Normal) {
            edit->setText(text);
            invoked = true;
        }
    } else if (operation == QLatin1String("set_value")) {
        const double value = params.value(QStringLiteral("value")).toDouble(std::numeric_limits<double>::quiet_NaN());
        if (auto *spin = qobject_cast<QDoubleSpinBox *>(widget); spin && std::isfinite(value)
            && value >= spin->minimum() && value <= spin->maximum()) {
            spin->setValue(value);
            QMetaObject::invokeMethod(spin, "editingFinished", Qt::DirectConnection);
            invoked = true;
        }
    } else if (operation == QLatin1String("activate_index")) {
        const int index = params.value(QStringLiteral("index")).toInt(-1);
        if (auto *list = qobject_cast<QListWidget *>(widget); list && index >= 0 && index < list->count()) {
            QListWidgetItem *item = list->item(index);
            list->setCurrentItem(item);
            Q_EMIT list->itemClicked(item);
            invoked = true;
        }
    } else if (operation == QLatin1String("expand_all")) {
        if (auto *tree = qobject_cast<QTreeView *>(widget)) {
            tree->expandAll();
            invoked = true;
        }
    } else if (operation == QLatin1String("collapse_all")) {
        if (auto *tree = qobject_cast<QTreeView *>(widget)) {
            tree->collapseAll();
            invoked = true;
        }
    } else if (operation == QLatin1String("activate_text")) {
        const QString requestedText = params.value(QStringLiteral("text")).toString().trimmed().left(512);
        if (auto *tree = qobject_cast<QTreeView *>(widget); tree && !requestedText.isEmpty() && tree->model()) {
            QAbstractItemModel *model = tree->model();
            QModelIndex match;
            const auto findMatch = [&](const auto &self, const QModelIndex &parent, int depth) -> bool {
                if (depth > 48) return false;
                const int rows = model->rowCount(parent);
                for (int row = 0; row < rows; ++row) {
                    const QModelIndex index = model->index(row, 0, parent);
                    if (!index.isValid()) continue;
                    if (model->data(index, Qt::DisplayRole).toString().compare(requestedText, Qt::CaseInsensitive) == 0) {
                        match = index;
                        return true;
                    }
                    if (self(self, index, depth + 1)) return true;
                }
                return false;
            };
            if (findMatch(findMatch, tree->rootIndex(), 0)) {
                QModelIndex ancestor = match.parent();
                while (ancestor.isValid()) {
                    tree->setExpanded(ancestor, true);
                    ancestor = ancestor.parent();
                }
                tree->setCurrentIndex(match);
                tree->scrollTo(match, QAbstractItemView::PositionAtCenter);
                QMetaObject::invokeMethod(tree, "activated", Qt::DirectConnection, Q_ARG(QModelIndex, match));
                invoked = true;
            } else {
                return redbeamBridgeFailure(QStringLiteral("RB_UI_TEXT_NOT_FOUND"),
                                            QStringLiteral("No visible tree row exactly matched the requested text."));
            }
        }
    } else if (operation == QLatin1String("activate_path") || operation == QLatin1String("double_click_path")) {
        const QString requestedPath = QDir::cleanPath(QDir::fromNativeSeparators(params.value(QStringLiteral("text")).toString().trimmed()));
        if (auto *tree = qobject_cast<QTreeView *>(widget); tree && !requestedPath.isEmpty() && tree->model()) {
            auto *proxy = qobject_cast<QSortFilterProxyModel *>(tree->model());
            auto *files = proxy ? qobject_cast<QFileSystemModel *>(proxy->sourceModel()) : qobject_cast<QFileSystemModel *>(tree->model());
            if (files) {
                const QModelIndex root = proxy ? proxy->mapToSource(tree->rootIndex()) : tree->rootIndex();
                const QString rootPath = QDir::cleanPath(QDir::fromNativeSeparators(files->filePath(root)));
#ifdef Q_OS_WIN
                const bool inRoot = requestedPath.compare(rootPath, Qt::CaseInsensitive) == 0
                    || requestedPath.startsWith(rootPath + QLatin1Char('/'), Qt::CaseInsensitive);
#else
                const bool inRoot = requestedPath == rootPath || requestedPath.startsWith(rootPath + QLatin1Char('/'));
#endif
                if (!inRoot || !QFileInfo::exists(requestedPath)) {
                    return redbeamBridgeFailure(QStringLiteral("RB_UI_PATH_OUTSIDE_PROJECT"),
                                                QStringLiteral("The requested path must exist inside the visible project tree root."));
                }
                const QModelIndex sourceIndex = files->index(requestedPath);
                const QModelIndex match = proxy ? proxy->mapFromSource(sourceIndex) : sourceIndex;
                if (match.isValid()) {
                    QModelIndex ancestor = match.parent();
                    while (ancestor.isValid() && ancestor != tree->rootIndex()) {
                        tree->setExpanded(ancestor, true);
                        ancestor = ancestor.parent();
                    }
                    tree->setCurrentIndex(match);
                    tree->scrollTo(match, QAbstractItemView::PositionAtCenter);
                    QMetaObject::invokeMethod(tree,
                                              operation == QLatin1String("double_click_path") ? "doubleClicked" : "activated",
                                              Qt::DirectConnection,
                                              Q_ARG(QModelIndex, match));
                    invoked = true;
                }
            }
        }
    }

    if (!invoked) {
        return redbeamBridgeFailure(QStringLiteral("RB_UI_OPERATION_UNSUPPORTED"), QStringLiteral("The requested operation is not supported for this UI control."));
    }
    return {{QStringLiteral("ok"), true}, {QStringLiteral("target"), target}, {QStringLiteral("operation"), operation}, {QStringLiteral("ui"), uiState()}};
}

QJsonObject RedbeamAutomationBridge::sendUiShortcut(const QJsonObject &params)
{
    QWidget *window = m_part && m_part->widget() ? m_part->widget()->window() : nullptr;
    if (!m_part || !window) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_NOT_READY"), QStringLiteral("The REDBEAM window is not ready."));
    }
    const QString input = params.value(QStringLiteral("shortcut")).toString().trimmed();
    const QKeySequence sequence = QKeySequence::fromString(input, QKeySequence::PortableText);
    if (sequence.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_UI_SHORTCUT_INVALID"), QStringLiteral("A valid portable shortcut such as Ctrl+K is required."));
    }
    const QString normalized = sequence.toString(QKeySequence::PortableText);
    if (normalized == QLatin1String("Ctrl+K") || normalized == QLatin1String("Ctrl+P")) {
        if (m_part->m_commandPalette && m_part->m_commandPalette->isEnabled()) {
            m_part->m_commandPalette->trigger();
            return {{QStringLiteral("ok"), true}, {QStringLiteral("shortcut"), normalized}, {QStringLiteral("action"), QStringLiteral("command_palette")}, {QStringLiteral("ui"), uiState()}};
        }
    }
    if (normalized == QLatin1String("Esc")) {
        if (QWidget *palette = window->findChild<QWidget *>(QStringLiteral("okularCommandPalette")); palette && palette->isVisible()) {
            palette->hide();
            return {{QStringLiteral("ok"), true}, {QStringLiteral("shortcut"), normalized}, {QStringLiteral("action"), QStringLiteral("dismiss_palette")}, {QStringLiteral("ui"), uiState()}};
        }
        for (QWidget *topLevel : QApplication::topLevelWidgets()) {
            if (auto *menu = qobject_cast<QMenu *>(topLevel); menu && menu->isVisible()) {
                menu->close();
                return {{QStringLiteral("ok"), true}, {QStringLiteral("shortcut"), normalized}, {QStringLiteral("action"), QStringLiteral("dismiss_menu")}, {QStringLiteral("ui"), uiState()}};
            }
        }
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()); dialog && dialog->isVisible()) {
            QTimer::singleShot(0, dialog, &QDialog::reject);
            return {{QStringLiteral("ok"), true}, {QStringLiteral("shortcut"), normalized}, {QStringLiteral("action"), QStringLiteral("dismiss_dialog")}, {QStringLiteral("ui"), uiState()}};
        }
        if (QWidget *settings = window->findChild<QWidget *>(QStringLiteral("redbeamSettingsPage")); settings && settings->isVisible()) {
            if (auto *back = window->findChild<QAbstractButton *>(QStringLiteral("redbeamSettingsBack")); back && back->isEnabled()) {
                QTimer::singleShot(0, back, &QAbstractButton::click);
                return {{QStringLiteral("ok"), true}, {QStringLiteral("shortcut"), normalized}, {QStringLiteral("action"), QStringLiteral("settings_back")}, {QStringLiteral("ui"), uiState()}};
            }
        }
    }

    QList<QAction *> actions = m_part->actionCollection()->actions();
    actions.append(window->findChildren<QAction *>());
    for (QAction *action : std::as_const(actions)) {
        if (!action || !action->isEnabled()) continue;
        for (const QKeySequence &candidate : action->shortcuts()) {
            if (!candidate.isEmpty() && candidate.matches(sequence) == QKeySequence::ExactMatch) {
                action->trigger();
                return {{QStringLiteral("ok"), true},
                        {QStringLiteral("shortcut"), normalized},
                        {QStringLiteral("action"), action->objectName()},
                        {QStringLiteral("ui"), uiState()}};
            }
        }
    }
    return redbeamBridgeFailure(QStringLiteral("RB_UI_SHORTCUT_NOT_BOUND"), QStringLiteral("The shortcut is not bound to an enabled REDBEAM action."));
}

QJsonObject RedbeamAutomationBridge::prepareVisualTest(const QJsonObject &params)
{
    QWidget *window = m_part && m_part->widget() ? m_part->widget()->window() : nullptr;
    if (!window) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_NOT_READY"), QStringLiteral("The REDBEAM window is not ready."));
    }
    const QString platform = QGuiApplication::platformName().toLower();
    if (platform != QLatin1String("offscreen") && platform != QLatin1String("minimal")) {
        return redbeamBridgeFailure(QStringLiteral("RB_VISUAL_TEST_REQUIRES_HEADLESS_PLATFORM"),
                                    QStringLiteral("Visual-test resizing is restricted to Qt offscreen or minimal instances so it cannot disturb the user's live window."));
    }
    const int width = qBound(800, params.value(QStringLiteral("width")).toInt(1600), 3840);
    const int height = qBound(600, params.value(QStringLiteral("height")).toInt(1000), 2160);
    const QString scenario = params.value(QStringLiteral("scenario")).toString().trimmed();
    window->resize(width, height);
    if (auto *leftDock = window->findChild<QDockWidget *>(QStringLiteral("redbeamLeftDock"))) {
        int sidebarWidth = 324;
        if (scenario == QLatin1String("pages-two-columns")) sidebarWidth = 484;
        else if (scenario == QLatin1String("pages-three-columns")) sidebarWidth = 664;
        leftDock->setFixedWidth(sidebarWidth);
    }
    if (window->layout()) window->layout()->activate();
    const QList<QWidget *> descendants = window->findChildren<QWidget *>();
    for (QWidget *widget : descendants) {
        if (widget && widget->layout()) widget->layout()->activate();
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("platform"), platform},
            {QStringLiteral("width"), window->width()},
            {QStringLiteral("height"), window->height()},
            {QStringLiteral("scenario"), scenario},
            {QStringLiteral("ui"), uiState()}};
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

QJsonObject RedbeamAutomationBridge::screenshotWindow(const QJsonObject &params) const
{
    QJsonObject object;
    QWidget *window = m_part && m_part->widget() ? m_part->widget()->window() : nullptr;
    if (!window) {
        return redbeamBridgeFailure(QStringLiteral("RB_WINDOW_NOT_READY"), QStringLiteral("The REDBEAM window is not ready."));
    }

    const qreal scale = qBound<qreal>(1.0, params.value(QStringLiteral("scale")).toDouble(1.0), 2.0);
    QImage image(qMax(1, qRound(window->width() * scale)),
                 qMax(1, qRound(window->height() * scale)),
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    window->render(&painter, QPoint(), QRegion(), QWidget::DrawWindowBackground | QWidget::DrawChildren);
    const QPoint windowOrigin = window->mapToGlobal(QPoint(0, 0));
    for (QWidget *topLevel : QApplication::topLevelWidgets()) {
        if (!topLevel || topLevel == window || !topLevel->isVisible()) continue;
        QObject *owner = topLevel->parent();
        bool belongsToWindow = false;
        while (owner) {
            if (owner == window) {
                belongsToWindow = true;
                break;
            }
            owner = owner->parent();
        }
        if (!belongsToWindow && !qobject_cast<QMenu *>(topLevel)) continue;
        const QPoint offset = topLevel->mapToGlobal(QPoint(0, 0)) - windowOrigin;
        topLevel->render(&painter, offset, QRegion(), QWidget::DrawWindowBackground | QWidget::DrawChildren);
    }
    painter.end();

    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    object[QStringLiteral("mimeType")] = QStringLiteral("image/png");
    object[QStringLiteral("imageBase64")] = QString::fromLatin1(png.toBase64());
    object[QStringLiteral("width")] = image.width();
    object[QStringLiteral("height")] = image.height();
    object[QStringLiteral("logicalWidth")] = window->width();
    object[QStringLiteral("logicalHeight")] = window->height();
    object[QStringLiteral("scale")] = scale;
    object[QStringLiteral("captureMode")] = QStringLiteral("widget_render_composited_no_focus");
    object[QStringLiteral("ui")] = uiState();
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
    // Round 3 defect #04: this used to qBound the page onto the document range,
    // so set_scale {page: 9999} silently calibrated the last page instead.
    const int pageCount = static_cast<int>(m_part->m_document->pages());
    const int pageIndex = params.contains(QStringLiteral("page")) ? params.value(QStringLiteral("page")).toInt(-1) : static_cast<int>(m_part->m_document->currentPage());
    if (pageIndex < 0 || pageIndex >= pageCount) {
        return redbeamBridgeFailure(QStringLiteral("page_out_of_range"),
                                    QStringLiteral("Page %1 is outside the document page range 0-%2.").arg(params.value(QStringLiteral("page")).toInt()).arg(pageCount - 1));
    }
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
    m_part->redbeamPersistProjectCalibration(pageIndex, newScale, QStringLiteral("bridge-set-scale"));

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
    // Round 3 defect #14: unrecognized product types silently became Baffle
    // scopes and calculated the wrong product. Reject them instead.
    bool recognizedType = true;
    const QString type = redbeamBridgeCanonicalProductType(params.value(QStringLiteral("type")).toString(QStringLiteral("Baffle")), &recognizedType);
    if (!recognizedType) {
        QJsonObject failure = redbeamBridgeFailure(QStringLiteral("unknown_product_type"),
                                                   QStringLiteral("Unknown product type \"%1\". Accepted: Panels, Planks, Baffle, Baffle Cassette, Custom Assembly.")
                                                       .arg(params.value(QStringLiteral("type")).toString()));
        failure[QStringLiteral("acceptedTypes")] = QJsonArray{QStringLiteral("Panels"), QStringLiteral("Planks"), QStringLiteral("Baffle"), QStringLiteral("Baffle Cassette"), QStringLiteral("Custom Assembly")};
        return failure;
    }

    // Round 3 defect #03: with a project session and no active estimate,
    // addScope failed internally and this method still answered ok:true with an
    // empty scope. Bootstrap the first estimate for a fresh project; otherwise
    // require the user to pick one.
    if (m_part->m_redbeamProjectSession && m_part->m_redbeamProjectSession->activeEstimateId().isEmpty()) {
        const RedbeamQueryResult existing = m_part->m_redbeamProjectSession->queries()->execute({RedbeamQueryType::Estimates, {}});
        const bool hasEstimates = existing.ok && !existing.data.value(QStringLiteral("estimates")).toArray().isEmpty();
        if (hasEstimates) {
            return redbeamBridgeFailure(QStringLiteral("RB_NO_ACTIVE_ESTIMATE"),
                                        QStringLiteral("The project has estimates but none is active. Select an estimate in REDBEAM before creating scopes."));
        }
        const RedbeamCommandResult bootstrap = m_part->m_redbeamProjectSession->commands()->execute(
            {RedbeamCommandType::CreateEstimate,
             {{QStringLiteral("name"), QStringLiteral("Estimate 1")}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("bridge-bootstrap"),
             {}});
        if (!bootstrap.ok) {
            return redbeamBridgeFailure(QStringLiteral("RB_NO_ACTIVE_ESTIMATE"),
                                        QStringLiteral("No estimate exists and one could not be created: %1").arg(bootstrap.errorMessage));
        }
        m_part->m_redbeamProjectSession->setActiveEstimateId(bootstrap.data.value(QStringLiteral("entityId")).toString());
    }

    RedbeamScopeDefinition scope = m_part->m_redbeamScopeStore->addScope(label, type);
    if (scope.id.isEmpty()) {
        return redbeamBridgeFailure(QStringLiteral("RB_SCOPE_CREATE_FAILED"),
                                    QStringLiteral("The scope could not be created in the project database."));
    }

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

    // Dimensional specifications ship blank on purpose: a guessed panel or profile size would
    // produce confident, wrong quantities. Report what still has to be supplied so a remote
    // caller does not discover the scope is unusable only when it later fails to calculate.
    if (m_part->m_redbeamScopePanel) {
        const QStringList missing = m_part->m_redbeamScopePanel->missingRequiredSpecifications(scope.id);
        object[QStringLiteral("readyToCalculate")] = missing.isEmpty();
        if (!missing.isEmpty()) {
            object[QStringLiteral("requiredSpecifications")] = QJsonArray::fromStringList(missing);
            object[QStringLiteral("message")] = QStringLiteral("Scope created. Set %1 with update_scope before it can calculate.").arg(missing.join(QStringLiteral(", ")));
        }
    }
    return object;
}

// Remediation plan WS2.3 (Round 3 defect #02): the desktop calculation is
// focused-document-only, so a scope spanning several PDFs reported a different
// "complete" total per focused document and the true project total existed
// nowhere. This walks the ACCEPTED project markups of every document and
// aggregates net area with per-document readiness. Slice math mirrors the
// layout engine (union of areas, cutouts clipped by intersection, material
// area by nesting depth), so a document's slice equals its focused-document
// total. Layout-derived piece counts (panels, stock, connectors) remain
// focused-document values on the top-level quantities block.
static bool redbeamScopeDefaultDirectionIsUsable(const RedbeamScopeDefinition &scope)
{
    const QJsonObject vector = scope.parameters.value(QStringLiteral("scopeDefaultDirection")).toObject();
    if (vector.isEmpty()) {
        return false;
    }
    const double dx = vector.value(QStringLiteral("x2")).toDouble() - vector.value(QStringLiteral("x1")).toDouble();
    const double dy = vector.value(QStringLiteral("y2")).toDouble() - vector.value(QStringLiteral("y1")).toDouble();
    return dx != 0.0 || dy != 0.0;
}

QJsonObject redbeamProjectCalculationSummary(RedbeamProjectSession *session, const RedbeamScopeDefinition &scope)
{
    QJsonObject summary;
    const bool specDirection = redbeamScopeDefaultDirectionIsUsable(scope);
    const RedbeamQueryResult documentsResult = session->queries()->execute({RedbeamQueryType::Documents, {}});
    if (!documentsResult.ok) {
        return summary;
    }
    QJsonArray documentArray;
    double totalSquareFeet = 0.0;
    int markedPages = 0;
    int readyPages = 0;
    for (const QJsonValue &documentValue : documentsResult.data.value(QStringLiteral("documents")).toArray()) {
        const QJsonObject documentRecord = documentValue.toObject();
        const QString documentId = documentRecord.value(QStringLiteral("id")).toString();
        const RedbeamQueryResult navResult = session->queries()->execute({RedbeamQueryType::DocumentNavigation, {{QStringLiteral("documentId"), documentId}}});
        if (!navResult.ok) {
            continue;
        }
        double documentSquareFeet = 0.0;
        int documentMarked = 0;
        int documentReady = 0;
        QJsonArray blockers;
        for (const QJsonValue &pageValue : navResult.data.value(QStringLiteral("pages")).toArray()) {
            const QJsonObject pageRecord = pageValue.toObject();
            const RedbeamQueryResult markupResult = session->queries()->execute(
                {RedbeamQueryType::PageMarkupProjection, {{QStringLiteral("pageId"), pageRecord.value(QStringLiteral("id")).toString()}}});
            if (!markupResult.ok) {
                continue;
            }
            const double pageWidth = pageRecord.value(QStringLiteral("widthPdfPoints")).toDouble();
            const double pageHeight = pageRecord.value(QStringLiteral("heightPdfPoints")).toDouble();
            const auto polygonPath = [pageWidth, pageHeight](const QJsonObject &geometry) {
                QPolygonF polygon;
                for (const QJsonValue &pointValue : geometry.value(QStringLiteral("points")).toArray()) {
                    const QJsonObject point = pointValue.toObject();
                    polygon.append(QPointF(point.value(QStringLiteral("x")).toDouble() * pageWidth, point.value(QStringLiteral("y")).toDouble() * pageHeight));
                }
                QPainterPath path;
                if (polygon.size() >= 3) {
                    path.addPolygon(polygon);
                    path.closeSubpath();
                }
                return path;
            };
            QPainterPath areasPath;
            QList<QPainterPath> cutoutPaths;
            bool pageHasOrientation = false;
            for (const QJsonValue &markupValue : markupResult.data.value(QStringLiteral("markups")).toArray()) {
                const QJsonObject markup = markupValue.toObject();
                if (markup.value(QStringLiteral("scopeId")).toString() != scope.id) {
                    continue;
                }
                const QString kind = markup.value(QStringLiteral("kind")).toString();
                if (kind == QLatin1String("area")) {
                    const QPainterPath areaPath = polygonPath(markup.value(QStringLiteral("geometry")).toObject());
                    areasPath = areasPath.isEmpty() ? areaPath : areasPath.united(areaPath);
                } else if (kind == QLatin1String("cutout")) {
                    cutoutPaths.append(polygonPath(markup.value(QStringLiteral("geometry")).toObject()));
                } else if (kind == QLatin1String("pattern_direction")) {
                    pageHasOrientation = true;
                }
            }
            if (areasPath.isEmpty()) {
                continue;
            }
            ++documentMarked;
            ++markedPages;
            const double feetPerPdfPoint = pageRecord.value(QStringLiteral("feetPerPdfPoint")).toDouble();
            QString blocker;
            if (feetPerPdfPoint <= 0.0) {
                blocker = QStringLiteral("set scale/calibration");
            } else if (!specDirection && !pageHasOrientation) {
                blocker = QStringLiteral("add an Area, Page, or Scope Default Orientation");
            }
            if (!blocker.isEmpty()) {
                blockers.append(QJsonObject{{QStringLiteral("pageNumber"), pageRecord.value(QStringLiteral("pageNumber")).toInt()},
                                            {QStringLiteral("pageLabel"), pageRecord.value(QStringLiteral("label")).toString()},
                                            {QStringLiteral("blocker"), blocker}});
                continue;
            }
            ++documentReady;
            ++readyPages;
            QPainterPath netPath = areasPath;
            for (const QPainterPath &cutoutPath : std::as_const(cutoutPaths)) {
                if (netPath.intersects(cutoutPath) || cutoutPath.contains(netPath.boundingRect().center())) {
                    netPath = netPath.subtracted(cutoutPath);
                }
            }
            documentSquareFeet += redbeamScopePathAreaPdfPointsSquared(netPath) * feetPerPdfPoint * feetPerPdfPoint;
        }
        if (documentMarked > 0) {
            documentArray.append(QJsonObject{{QStringLiteral("documentId"), documentId},
                                             {QStringLiteral("relativePath"), documentRecord.value(QStringLiteral("relativePath")).toString()},
                                             {QStringLiteral("markedPages"), documentMarked},
                                             {QStringLiteral("readyPages"), documentReady},
                                             {QStringLiteral("netSquareFeet"), documentSquareFeet},
                                             {QStringLiteral("complete"), documentMarked == documentReady},
                                             {QStringLiteral("blockers"), blockers}});
            totalSquareFeet += documentSquareFeet;
        }
    }
    summary.insert(QStringLiteral("documents"), documentArray);
    summary.insert(QStringLiteral("markedPages"), markedPages);
    summary.insert(QStringLiteral("readyPages"), readyPages);
    summary.insert(QStringLiteral("complete"), markedPages > 0 && markedPages == readyPages);
    summary.insert(QStringLiteral("totalSquareFeet"), totalSquareFeet);
    summary.insert(QStringLiteral("basis"), QStringLiteral("accepted project markups; union of areas minus intersecting cutouts per page"));
    return summary;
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

    QJsonObject status = m_part->m_redbeamScopePanel->scopeCalculationStatus(scope.id);
    if (m_part->m_redbeamProjectSession) {
        status[QStringLiteral("project")] = redbeamProjectCalculationSummary(m_part->m_redbeamProjectSession, scope);
    }
    return status;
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
        bool recognizedType = true;
        const QString newType = redbeamBridgeCanonicalProductType(params.value(QStringLiteral("type")).toString(scope.type), &recognizedType);
        if (!recognizedType) {
            QJsonObject failure = redbeamBridgeFailure(QStringLiteral("unknown_product_type"),
                                                       QStringLiteral("Unknown product type \"%1\". Accepted: Panels, Planks, Baffle, Baffle Cassette, Custom Assembly.")
                                                           .arg(params.value(QStringLiteral("type")).toString()));
            failure[QStringLiteral("acceptedTypes")] =
                QJsonArray{QStringLiteral("Panels"), QStringLiteral("Planks"), QStringLiteral("Baffle"), QStringLiteral("Baffle Cassette"), QStringLiteral("Custom Assembly")};
            return failure;
        }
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

    QStringList unrecognisedParameters;
    if (params.contains(QStringLiteral("parameters"))) {
        const QJsonObject parameters = params.value(QStringLiteral("parameters")).toObject();
        if (params.value(QStringLiteral("replaceParameters")).toBool(false)) {
            scope.parameters = RedbeamScopeStore::defaultParametersForType(scope.type);
        }
        // A key that neither this product type defines nor this scope already carries has no
        // effect on any quantity -- sending panelWidth to a Planks scope, say. Storing it and
        // returning ok reads as success, so name it back to the caller instead. It is still
        // stored, because a newer client may legitimately carry keys this build predates.
        const QJsonObject recognised = RedbeamScopeStore::defaultParametersForType(scope.type);
        const QJsonObject existing = scope.parameters;
        for (auto it = parameters.begin(); it != parameters.end(); ++it) {
            if (!recognised.contains(it.key()) && !existing.contains(it.key())) {
                unrecognisedParameters.append(it.key());
            }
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
    if (!unrecognisedParameters.isEmpty()) {
        unrecognisedParameters.sort();
        object[QStringLiteral("unrecognizedParameters")] = QJsonArray::fromStringList(unrecognisedParameters);
    }
    if (ok && m_part->m_redbeamScopePanel) {
        const QStringList missing = m_part->m_redbeamScopePanel->missingRequiredSpecifications(scope.id);
        object[QStringLiteral("readyToCalculate")] = missing.isEmpty();
        if (!missing.isEmpty()) {
            object[QStringLiteral("requiredSpecifications")] = QJsonArray::fromStringList(missing);
        }
    }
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
    // Check crossing before area: when the lobes of a self-intersecting outline are unequal the
    // shoelace sum is non-zero, so it would otherwise pass silently with a wrong quantity.
    if (polygonSelfIntersects(points, pageWidthPdfPoints, pageHeightPdfPoints)) {
        return redbeamBridgeFailure(QStringLiteral("self_intersecting_geometry"),
                                    QStringLiteral("The outline crosses itself, so its enclosed area is ambiguous. Reorder the points into a simple, non-crossing boundary, or draw the lobes as separate markups."));
    }
    if (!std::isfinite(areaPdf) || areaPdf <= 0.0) {
        return redbeamBridgeFailure(QStringLiteral("degenerate_geometry"), QStringLiteral("The supplied points are collinear or coincident, so they enclose no area."));
    }

    const double scale = feetPerPdfPoint(m_part->m_document, m_part->realUrl().toDisplayString(QUrl::PreferLocalFile), pageIndex);
    const QString scopeSlug = redbeamScopeSlug(scope.id);
    const QString prefix = scopeSlug.isEmpty()
        ? (cutout ? QStringLiteral("redbeam-cutout-mcp") : QStringLiteral("redbeam-area-mcp"))
        : QStringLiteral("%1-scope-%2").arg(cutout ? QStringLiteral("redbeam-cutout-mcp") : QStringLiteral("redbeam-area-mcp"), scopeSlug);
    Okular::LineAnnotation *annotation = new Okular::LineAnnotation();
    QColor scopeColor(scope.parameters.value(QStringLiteral("scopeColor")).toString());
    if (!scopeColor.isValid()) {
        scopeColor = QColor(QStringLiteral("#007eee"));
    }
    const QColor annotationColor = cutout ? scopeColor.darker(125) : scopeColor;
    initializeAnnotation(annotation,
                         uniqueName(prefix),
                         areaContents(areaPdf, cutout, scale),
                         annotationColor,
                         defaultOpacity);
    annotation->setLinePoints(points);
    annotation->setLineClosed(true);
    annotation->setLineInnerColor(annotationColor);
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

    if (scopeDirection) {
        // Remediation plan WS2.2: scopes are project-owned, but the scope
        // default orientation lived only as an annotation in one document, so
        // every other document's pages stayed blocked (Round 3 defect #02).
        // Persist the direction vector on the scope itself; the layout engine
        // falls back to it when no orientation annotation exists in-document.
        RedbeamScopeDefinition updated = m_part->m_redbeamScopeStore->scopeById(scope.id);
        if (!updated.id.isEmpty()) {
            updated.parameters[QStringLiteral("scopeDefaultDirection")] =
                QJsonObject{{QStringLiteral("x1"), points.at(0).x},
                            {QStringLiteral("y1"), points.at(0).y},
                            {QStringLiteral("x2"), points.at(1).x},
                            {QStringLiteral("y2"), points.at(1).y},
                            {QStringLiteral("sourcePage"), pageIndex}};
            m_part->m_redbeamScopeStore->updateScope(updated);
        }
    }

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
