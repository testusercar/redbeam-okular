/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamannotationadapter.h"

#include "redbeamscopepanel.h"
#include "../core/annotations.h"

#include <QColor>
#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUuid>

namespace
{
QString slug(QString value)
{
    value = value.trimmed().toLower();
    value.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    value.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return value.left(64);
}

QJsonObject point(double x, double y)
{
    return {{QStringLiteral("x"), x}, {QStringLiteral("y"), y}};
}

QJsonArray annotationPoints(const Okular::Annotation *annotation)
{
    QJsonArray points;
    if (const auto *line = dynamic_cast<const Okular::LineAnnotation *>(annotation)) {
        QList<Okular::NormalizedPoint> values = line->transformedLinePoints();
        if (values.isEmpty()) values = line->linePoints();
        for (const Okular::NormalizedPoint &value : values) points.append(point(value.x, value.y));
    }
    if (points.isEmpty() && annotation) {
        const Okular::NormalizedRect rectangle = annotation->boundingRectangle();
        points.append(point(rectangle.left, rectangle.top));
        points.append(point(rectangle.right, rectangle.top));
        points.append(point(rectangle.right, rectangle.bottom));
        points.append(point(rectangle.left, rectangle.bottom));
    }
    return points;
}

Okular::NormalizedRect boundsFromJson(const QJsonObject &geometry)
{
    const QJsonObject bounds = geometry.value(QStringLiteral("bounds")).toObject();
    return Okular::NormalizedRect(bounds.value(QStringLiteral("left")).toDouble(),
                                  bounds.value(QStringLiteral("top")).toDouble(),
                                  bounds.value(QStringLiteral("right")).toDouble(),
                                  bounds.value(QStringLiteral("bottom")).toDouble());
}
}

bool RedbeamAnnotationAdapter::isManaged(const Okular::Annotation *annotation)
{
    if (!annotation) return false;
    const QString name = annotation->uniqueName();
    if (name.startsWith(QStringLiteral("redbeam-payload-")) || name.startsWith(QStringLiteral("redbeam-layout-preview-"))) return false;
    return name.startsWith(QStringLiteral("redbeam-area-")) || name.startsWith(QStringLiteral("redbeam-cutout-"))
        || name.startsWith(QStringLiteral("redbeam-pattern-")) || name.startsWith(QStringLiteral("redbeam-markup-"))
        || name.startsWith(QStringLiteral("redbeam-layout-baffle")) || name.startsWith(QStringLiteral("redbeam-layout-panel"))
        || name.startsWith(QStringLiteral("redbeam-layout-joint")) || name.startsWith(QStringLiteral("redbeam-layout-endcap"))
        || name.startsWith(QStringLiteral("redbeam-layout-connector")) || name.startsWith(QStringLiteral("redbeam-measure-"))
        || name.startsWith(QStringLiteral("redbeam-calibration"));
}

QString RedbeamAnnotationAdapter::markupId(const Okular::Annotation *annotation, const QString &projectId)
{
    if (!annotation) return {};
    static const QRegularExpression terminalUuid(
        QStringLiteral("([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[1-5][0-9a-fA-F]{3}-[89abAB][0-9a-fA-F]{3}-[0-9a-fA-F]{12})$"));
    const QRegularExpressionMatch match = terminalUuid.match(annotation->uniqueName());
    if (match.hasMatch()) return match.captured(1).toLower();

    QUuid namespaceId(projectId);
    if (namespaceId.isNull()) namespaceId = QUuid(QStringLiteral("0db4cf78-71f7-5aa9-b93f-f80a54670513"));
    return QUuid::createUuidV5(namespaceId, annotation->uniqueName().toUtf8()).toString(QUuid::WithoutBraces);
}

QString RedbeamAnnotationAdapter::kind(const Okular::Annotation *annotation)
{
    if (!annotation) return {};
    const QString name = annotation->uniqueName();
    if (name.startsWith(QStringLiteral("redbeam-area-"))) return QStringLiteral("area");
    if (name.startsWith(QStringLiteral("redbeam-cutout-"))) return QStringLiteral("cutout");
    if (name.startsWith(QStringLiteral("redbeam-pattern-direction"))) return QStringLiteral("pattern_direction");
    if (name.startsWith(QStringLiteral("redbeam-pattern-origin"))) return QStringLiteral("pattern_origin");
    if (name.startsWith(QStringLiteral("redbeam-measure-dimension"))) return QStringLiteral("dimension");
    if (name.startsWith(QStringLiteral("redbeam-measure-"))) return QStringLiteral("measurement");
    if (name.startsWith(QStringLiteral("redbeam-layout-"))) return QStringLiteral("layout_component");
    if (name.startsWith(QStringLiteral("redbeam-calibration"))) return QStringLiteral("calibration_reference");
    return QStringLiteral("markup");
}

QString RedbeamAnnotationAdapter::scopeId(const Okular::Annotation *annotation, const QList<RedbeamScopeDefinition> &scopes)
{
    if (!annotation) return {};
    const QString name = annotation->uniqueName();
    for (const RedbeamScopeDefinition &scope : scopes) {
        const QString marker = QStringLiteral("-scope-%1-").arg(slug(scope.id));
        if (name.contains(marker)) return scope.id;
    }
    return {};
}

QJsonObject RedbeamAnnotationAdapter::geometry(const Okular::Annotation *annotation)
{
    if (!annotation) return {};
    const Okular::NormalizedRect rectangle = annotation->boundingRectangle();
    return {{QStringLiteral("space"), QStringLiteral("normalized")},
            {QStringLiteral("bounds"),
             QJsonObject{{QStringLiteral("left"), rectangle.left},
                         {QStringLiteral("top"), rectangle.top},
                         {QStringLiteral("right"), rectangle.right},
                         {QStringLiteral("bottom"), rectangle.bottom}}},
            {QStringLiteral("points"), annotationPoints(annotation)}};
}

QJsonObject RedbeamAnnotationAdapter::style(const Okular::Annotation *annotation)
{
    if (!annotation) return {};
    return {{QStringLiteral("color"), annotation->style().color().name(QColor::HexArgb)},
            {QStringLiteral("opacity"), annotation->style().opacity()},
            {QStringLiteral("width"), annotation->style().width()}};
}

QJsonObject RedbeamAnnotationAdapter::content(const Okular::Annotation *annotation)
{
    if (!annotation) return {};
    QJsonObject value{{QStringLiteral("uniqueName"), annotation->uniqueName()},
                      {QStringLiteral("contents"), annotation->contents()},
                      {QStringLiteral("subType"), static_cast<int>(annotation->subType())}};
    if (const auto *line = dynamic_cast<const Okular::LineAnnotation *>(annotation)) {
        value.insert(QStringLiteral("closed"), line->lineClosed());
        value.insert(QStringLiteral("intent"), static_cast<int>(line->lineIntent()));
    }
    return value;
}

Okular::Annotation *RedbeamAnnotationAdapter::fromProjectRecord(const QJsonObject &record)
{
    const QJsonObject geometry = record.value(QStringLiteral("geometry")).toObject();
    const QJsonObject style = record.value(QStringLiteral("style")).toObject();
    const QJsonObject content = record.value(QStringLiteral("content")).toObject();
    const int subtype = content.value(QStringLiteral("subType")).toInt(static_cast<int>(Okular::Annotation::ALine));

    Okular::Annotation *annotation = nullptr;
    if (subtype == static_cast<int>(Okular::Annotation::ALine)) {
        auto *line = new Okular::LineAnnotation();
        QList<Okular::NormalizedPoint> points;
        for (const QJsonValue &value : geometry.value(QStringLiteral("points")).toArray()) {
            const QJsonObject p = value.toObject();
            points.append(Okular::NormalizedPoint(p.value(QStringLiteral("x")).toDouble(), p.value(QStringLiteral("y")).toDouble()));
        }
        line->setLinePoints(points);
        line->setLineClosed(content.value(QStringLiteral("closed")).toBool());
        line->setLineIntent(static_cast<Okular::LineAnnotation::LineIntent>(content.value(QStringLiteral("intent")).toInt()));
        annotation = line;
    } else {
        annotation = new Okular::TextAnnotation();
    }

    annotation->setUniqueName(content.value(QStringLiteral("uniqueName")).toString(QStringLiteral("redbeam-markup-%1").arg(record.value(QStringLiteral("id")).toString())));
    annotation->setContents(content.value(QStringLiteral("contents")).toString());
    annotation->setBoundingRectangle(boundsFromJson(geometry));
    annotation->style().setColor(QColor(style.value(QStringLiteral("color")).toString(QStringLiteral("#2580b4"))));
    annotation->style().setOpacity(style.value(QStringLiteral("opacity")).toDouble(0.92));
    annotation->style().setWidth(style.value(QStringLiteral("width")).toDouble(2.0));
    annotation->setCreationDate(QDateTime::currentDateTime());
    annotation->setModificationDate(QDateTime::currentDateTime());
    return annotation;
}
