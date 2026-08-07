/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamtakeoffinference.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLineF>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
constexpr double Epsilon = 1e-9;

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString onnxPythonExecutable()
{
    static const QString executable = [] {
        QStringList candidates;
        candidates.append(qEnvironmentVariable("REDBEAM_TAKEOFF_PYTHON"));
        candidates.append(QStandardPaths::findExecutable(QStringLiteral("python")));
#ifdef Q_OS_WIN
        candidates.append(QStringLiteral("C:/Python313/python.exe"));
        candidates.append(QStringLiteral("C:/Python312/python.exe"));
#endif
        candidates.removeAll(QString());
        candidates.removeDuplicates();
        for (const QString &candidate : std::as_const(candidates)) {
            if (!QFileInfo::exists(candidate)) continue;
            QProcess probe;
            probe.setProgram(candidate);
            probe.setArguments({QStringLiteral("-c"), QStringLiteral("import numpy, onnxruntime")});
            probe.start();
            if (probe.waitForStarted(3000) && probe.waitForFinished(7000) && probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0) {
                return candidate;
            }
        }
        return QString();
    }();
    return executable;
}

QJsonObject pointObject(const QPointF &point)
{
    return {{QStringLiteral("x"), point.x()}, {QStringLiteral("y"), point.y()}};
}

double orientation(const QPointF &a, const QPointF &b, const QPointF &c)
{
    return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
}

bool pointOnSegment(const QPointF &point, const QPointF &start, const QPointF &end)
{
    if (std::abs(orientation(start, end, point)) > Epsilon) return false;
    return point.x() >= std::min(start.x(), end.x()) - Epsilon && point.x() <= std::max(start.x(), end.x()) + Epsilon
        && point.y() >= std::min(start.y(), end.y()) - Epsilon && point.y() <= std::max(start.y(), end.y()) + Epsilon;
}

bool segmentsIntersect(const QPointF &a, const QPointF &b, const QPointF &c, const QPointF &d)
{
    const double o1 = orientation(a, b, c);
    const double o2 = orientation(a, b, d);
    const double o3 = orientation(c, d, a);
    const double o4 = orientation(c, d, b);
    if (((o1 > Epsilon && o2 < -Epsilon) || (o1 < -Epsilon && o2 > Epsilon))
        && ((o3 > Epsilon && o4 < -Epsilon) || (o3 < -Epsilon && o4 > Epsilon))) {
        return true;
    }
    return (std::abs(o1) <= Epsilon && pointOnSegment(c, a, b)) || (std::abs(o2) <= Epsilon && pointOnSegment(d, a, b))
        || (std::abs(o3) <= Epsilon && pointOnSegment(a, c, d)) || (std::abs(o4) <= Epsilon && pointOnSegment(b, c, d));
}

bool pointInPolygon(const QPointF &point, const RedbeamTakeoffPolygonRing &ring)
{
    bool inside = false;
    for (int index = 0; index < ring.points.size(); ++index) {
        const QPointF &left = ring.points.at(index);
        const QPointF &right = ring.points.at((index + 1) % ring.points.size());
        if (pointOnSegment(point, left, right)) return true;
        if ((left.y() > point.y()) != (right.y() > point.y())) {
            const double intersectionX = (right.x() - left.x()) * (point.y() - left.y()) / (right.y() - left.y()) + left.x();
            if (point.x() < intersectionX) inside = !inside;
        }
    }
    return inside;
}

QJsonObject markupPayload(const RedbeamTakeoffProposal &proposal,
                          const RedbeamTakeoffPolygonRing &ring,
                          const QString &kind,
                          const QString &markupId,
                          const QString &parentProposalId)
{
    double left = 1.0;
    double top = 1.0;
    double right = 0.0;
    double bottom = 0.0;
    QJsonArray points;
    for (const QPointF &point : ring.points) {
        left = std::min(left, point.x());
        top = std::min(top, point.y());
        right = std::max(right, point.x());
        bottom = std::max(bottom, point.y());
        points.append(pointObject(point));
    }
    QJsonObject evidence{{QStringLiteral("proposalId"), proposal.proposalId},
                         {QStringLiteral("modelVersion"), proposal.modelVersion},
                         {QStringLiteral("confidence"), proposal.confidence},
                         {QStringLiteral("warnings"), QJsonArray::fromStringList(proposal.warnings)},
                         {QStringLiteral("evidenceRefs"), QJsonArray::fromStringList(proposal.evidenceRefs)}};
    if (!parentProposalId.isEmpty()) evidence.insert(QStringLiteral("parentProposalId"), parentProposalId);
    return {{QStringLiteral("id"), markupId},
            {QStringLiteral("documentId"), proposal.documentId},
            {QStringLiteral("pageId"), proposal.pageId},
            {QStringLiteral("pageNumber"), proposal.pageNumber},
            {QStringLiteral("scopeId"), proposal.scopeId},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("geometry"),
             QJsonObject{{QStringLiteral("space"), QStringLiteral("normalized")},
                         {QStringLiteral("bounds"),
                          QJsonObject{{QStringLiteral("left"), left},
                                      {QStringLiteral("top"), top},
                                      {QStringLiteral("right"), right},
                                      {QStringLiteral("bottom"), bottom}}},
                         {QStringLiteral("points"), points}}},
            {QStringLiteral("style"),
             QJsonObject{{QStringLiteral("color"), QStringLiteral("#CCEF5350")},
                         {QStringLiteral("opacity"), 0.8},
                         {QStringLiteral("width"), 2.0}}},
            {QStringLiteral("content"),
             QJsonObject{{QStringLiteral("uniqueName"), QStringLiteral("redbeam-%1-scope-%2-%3").arg(kind, proposal.scopeId, markupId)},
                         {QStringLiteral("contents"), QStringLiteral("AI takeoff proposal — review required")},
                         {QStringLiteral("closed"), true},
                         {QStringLiteral("takeoffEvidence"), evidence}}}};
}
}

QJsonObject RedbeamTakeoffRenderProfile::toJson() const
{
    return {{QStringLiteral("profileId"), profileId},
            {QStringLiteral("semanticDpi"), semanticDpi},
            {QStringLiteral("boundaryDpi"), boundaryDpi},
            {QStringLiteral("tileSizePixels"), tileSizePixels},
            {QStringLiteral("tileOverlapPixels"), tileOverlapPixels},
            {QStringLiteral("hideAnnotations"), hideAnnotations},
            {QStringLiteral("hideHighlights"), hideHighlights},
            {QStringLiteral("hideSelections"), hideSelections},
            {QStringLiteral("background"), background}};
}

RedbeamTakeoffRenderProfile RedbeamTakeoffRenderProfile::fromJson(const QJsonObject &value)
{
    RedbeamTakeoffRenderProfile profile;
    profile.profileId = value.value(QStringLiteral("profileId")).toString(profile.profileId);
    profile.semanticDpi = value.value(QStringLiteral("semanticDpi")).toInt(profile.semanticDpi);
    profile.boundaryDpi = value.value(QStringLiteral("boundaryDpi")).toInt(profile.boundaryDpi);
    profile.tileSizePixels = value.value(QStringLiteral("tileSizePixels")).toInt(profile.tileSizePixels);
    profile.tileOverlapPixels = value.value(QStringLiteral("tileOverlapPixels")).toInt(profile.tileOverlapPixels);
    profile.hideAnnotations = value.value(QStringLiteral("hideAnnotations")).toBool(profile.hideAnnotations);
    profile.hideHighlights = value.value(QStringLiteral("hideHighlights")).toBool(profile.hideHighlights);
    profile.hideSelections = value.value(QStringLiteral("hideSelections")).toBool(profile.hideSelections);
    profile.background = value.value(QStringLiteral("background")).toString(profile.background);
    return profile;
}

QJsonArray RedbeamTakeoffPolygonRing::toJson() const
{
    QJsonArray values;
    for (const QPointF &point : points) values.append(pointObject(point));
    return values;
}

RedbeamTakeoffPolygonRing RedbeamTakeoffPolygonRing::fromJson(const QJsonValue &value)
{
    RedbeamTakeoffPolygonRing ring;
    const QJsonArray values = value.toArray();
    if (!values.isEmpty() && values.first().isDouble()) {
        for (int index = 0; index + 1 < values.size(); index += 2) ring.points.append(QPointF(values.at(index).toDouble(), values.at(index + 1).toDouble()));
        return ring;
    }
    for (const QJsonValue &item : values) {
        const QJsonObject point = item.toObject();
        ring.points.append(QPointF(point.value(QStringLiteral("x")).toDouble(), point.value(QStringLiteral("y")).toDouble()));
    }
    return ring;
}

QJsonObject RedbeamTakeoffInferenceRequest::toJson() const
{
    QJsonArray pages;
    for (int page : candidatePages) pages.append(page);
    return {{QStringLiteral("schemaVersion"), 2},
            {QStringLiteral("requestId"), requestId},
            {QStringLiteral("projectId"), projectId},
            {QStringLiteral("estimateId"), estimateId},
            {QStringLiteral("scopeId"), scopeId},
            {QStringLiteral("documentId"), documentId},
            {QStringLiteral("documentSha256"), documentSha256},
            {QStringLiteral("documentPath"), documentPath},
            {QStringLiteral("drawingEvidence"), drawingEvidence},
            {QStringLiteral("candidatePages"), pages},
            {QStringLiteral("renderProfile"), renderProfile.toJson()},
            {QStringLiteral("modelVersion"), modelVersion},
            {QStringLiteral("alwaysPropose"), alwaysPropose}};
}

RedbeamTakeoffInferenceRequest RedbeamTakeoffInferenceRequest::fromJson(const QJsonObject &value)
{
    RedbeamTakeoffInferenceRequest request;
    request.requestId = value.value(QStringLiteral("requestId")).toString();
    request.projectId = value.value(QStringLiteral("projectId")).toString();
    request.estimateId = value.value(QStringLiteral("estimateId")).toString();
    request.scopeId = value.value(QStringLiteral("scopeId")).toString();
    request.documentId = value.value(QStringLiteral("documentId")).toString();
    request.documentSha256 = value.value(QStringLiteral("documentSha256")).toString();
    request.documentPath = value.value(QStringLiteral("documentPath")).toString();
    request.drawingEvidence = value.value(QStringLiteral("drawingEvidence")).toObject();
    if (request.drawingEvidence.isEmpty()) request.drawingEvidence = value.value(QStringLiteral("scopeEvidence")).toObject();
    for (const QJsonValue &page : value.value(QStringLiteral("candidatePages")).toArray()) request.candidatePages.append(page.toInt());
    request.renderProfile = RedbeamTakeoffRenderProfile::fromJson(value.value(QStringLiteral("renderProfile")).toObject());
    request.modelVersion = value.value(QStringLiteral("modelVersion")).toString();
    request.alwaysPropose = value.value(QStringLiteral("alwaysPropose")).toBool(true);
    return request;
}

QJsonObject RedbeamTakeoffProposal::toJson() const
{
    QJsonArray holeValues;
    for (const RedbeamTakeoffPolygonRing &hole : holes) holeValues.append(hole.toJson());
    return {{QStringLiteral("schemaVersion"), 2},
            {QStringLiteral("proposalId"), proposalId},
            {QStringLiteral("requestId"), requestId},
            {QStringLiteral("projectId"), projectId},
            {QStringLiteral("estimateId"), estimateId},
            {QStringLiteral("scopeId"), scopeId},
            {QStringLiteral("documentId"), documentId},
            {QStringLiteral("documentSha256"), documentSha256},
            {QStringLiteral("pageNumber"), pageNumber},
            {QStringLiteral("pageId"), pageId},
            {QStringLiteral("outer"), outer.toJson()},
            {QStringLiteral("holes"), holeValues},
            {QStringLiteral("confidence"), confidence},
            {QStringLiteral("evidenceRefs"), QJsonArray::fromStringList(evidenceRefs)},
            {QStringLiteral("warnings"), QJsonArray::fromStringList(warnings)},
            {QStringLiteral("modelVersion"), modelVersion},
            {QStringLiteral("coordinateSpace"), coordinateSpace}};
}

RedbeamTakeoffProposal RedbeamTakeoffProposal::fromJson(const QJsonObject &value)
{
    RedbeamTakeoffProposal proposal;
    proposal.proposalId = value.value(QStringLiteral("proposalId")).toString();
    proposal.requestId = value.value(QStringLiteral("requestId")).toString();
    proposal.projectId = value.value(QStringLiteral("projectId")).toString();
    proposal.estimateId = value.value(QStringLiteral("estimateId")).toString();
    proposal.scopeId = value.value(QStringLiteral("scopeId")).toString();
    proposal.documentId = value.value(QStringLiteral("documentId")).toString();
    proposal.documentSha256 = value.value(QStringLiteral("documentSha256")).toString();
    proposal.pageNumber = value.value(QStringLiteral("pageNumber")).toInt();
    proposal.pageId = value.value(QStringLiteral("pageId")).toString();
    proposal.outer = RedbeamTakeoffPolygonRing::fromJson(value.value(QStringLiteral("outer")));
    for (const QJsonValue &hole : value.value(QStringLiteral("holes")).toArray()) proposal.holes.append(RedbeamTakeoffPolygonRing::fromJson(hole));
    proposal.confidence = value.value(QStringLiteral("confidence")).toDouble();
    for (const QJsonValue &item : value.value(QStringLiteral("evidenceRefs")).toArray()) proposal.evidenceRefs.append(item.toString());
    for (const QJsonValue &item : value.value(QStringLiteral("warnings")).toArray()) proposal.warnings.append(item.toString());
    proposal.modelVersion = value.value(QStringLiteral("modelVersion")).toString();
    proposal.coordinateSpace = value.value(QStringLiteral("coordinateSpace")).toString(QStringLiteral("normalized"));
    return proposal;
}

QPointF RedbeamTakeoffGeometry::pdfPointToNormalized(const QPointF &point, double pageWidth, double pageHeight, int rotationDegrees)
{
    if (pageWidth <= 0.0 || pageHeight <= 0.0) return {};
    const double horizontal = point.x() / pageWidth;
    const double vertical = 1.0 - point.y() / pageHeight;
    switch ((rotationDegrees % 360 + 360) % 360) {
    case 90: return QPointF(1.0 - vertical, horizontal);
    case 180: return QPointF(1.0 - horizontal, 1.0 - vertical);
    case 270: return QPointF(vertical, 1.0 - horizontal);
    default: return QPointF(horizontal, vertical);
    }
}

QPointF RedbeamTakeoffGeometry::normalizedToPdfPoint(const QPointF &point, double pageWidth, double pageHeight, int rotationDegrees)
{
    if (pageWidth <= 0.0 || pageHeight <= 0.0) return {};
    double horizontal = point.x();
    double vertical = point.y();
    switch ((rotationDegrees % 360 + 360) % 360) {
    case 90:
        horizontal = point.y();
        vertical = 1.0 - point.x();
        break;
    case 180:
        horizontal = 1.0 - point.x();
        vertical = 1.0 - point.y();
        break;
    case 270:
        horizontal = 1.0 - point.y();
        vertical = point.x();
        break;
    default: break;
    }
    return QPointF(horizontal * pageWidth, (1.0 - vertical) * pageHeight);
}

QStringList RedbeamTakeoffGeometry::validateNormalizedRing(const RedbeamTakeoffPolygonRing &ring)
{
    QStringList errors;
    if (ring.points.size() < 3) {
        errors.append(QStringLiteral("fewer_than_three_points"));
        return errors;
    }
    for (const QPointF &point : ring.points) {
        if (!std::isfinite(point.x()) || !std::isfinite(point.y()) || point.x() < -Epsilon || point.y() < -Epsilon || point.x() > 1.0 + Epsilon || point.y() > 1.0 + Epsilon) {
            errors.append(QStringLiteral("out_of_bounds"));
            break;
        }
    }
    double area2 = 0.0;
    for (int index = 0; index < ring.points.size(); ++index) {
        const QPointF &left = ring.points.at(index);
        const QPointF &right = ring.points.at((index + 1) % ring.points.size());
        area2 += left.x() * right.y() - right.x() * left.y();
        if (QLineF(left, right).length() <= Epsilon) errors.append(QStringLiteral("duplicate_edge"));
        for (int other = index + 1; other < ring.points.size(); ++other) {
            if (other == index + 1 || (index == 0 && other == ring.points.size() - 1)) continue;
            const QPointF &third = ring.points.at(other);
            const QPointF &fourth = ring.points.at((other + 1) % ring.points.size());
            if (segmentsIntersect(left, right, third, fourth)) errors.append(QStringLiteral("self_intersection"));
        }
    }
    if (std::abs(area2) <= Epsilon) errors.append(QStringLiteral("zero_area"));
    errors.removeDuplicates();
    return errors;
}

bool RedbeamTakeoffGeometry::contains(const RedbeamTakeoffPolygonRing &outer, const RedbeamTakeoffPolygonRing &inner)
{
    if (!validateNormalizedRing(outer).isEmpty() || !validateNormalizedRing(inner).isEmpty()) return false;
    for (const QPointF &point : inner.points) {
        if (!pointInPolygon(point, outer)) return false;
    }
    return true;
}

RedbeamCommand RedbeamTakeoffProposalCommands::proposedChangeSet(const QList<RedbeamTakeoffProposal> &proposals,
                                                                 const QString &title,
                                                                 const QString &taskId,
                                                                 const QString &actorId)
{
    QJsonArray commands;
    QJsonArray proposalSummaries;
    for (const RedbeamTakeoffProposal &proposal : proposals) {
        if (proposal.documentId.isEmpty() || proposal.pageId.isEmpty() || proposal.scopeId.isEmpty()
            || !RedbeamTakeoffGeometry::validateNormalizedRing(proposal.outer).isEmpty()) {
            continue;
        }
        const QString outerId = newId();
        commands.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("create_markup")},
                                    {QStringLiteral("payload"), markupPayload(proposal, proposal.outer, QStringLiteral("area"), outerId, QString())}});
        for (const RedbeamTakeoffPolygonRing &hole : proposal.holes) {
            if (!RedbeamTakeoffGeometry::validateNormalizedRing(hole).isEmpty() || !RedbeamTakeoffGeometry::contains(proposal.outer, hole)) continue;
            commands.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("create_markup")},
                                        {QStringLiteral("payload"), markupPayload(proposal, hole, QStringLiteral("cutout"), newId(), proposal.proposalId)}});
        }
        proposalSummaries.append(QJsonObject{{QStringLiteral("proposalId"), proposal.proposalId},
                                             {QStringLiteral("pageId"), proposal.pageId},
                                             {QStringLiteral("pageNumber"), proposal.pageNumber},
                                             {QStringLiteral("confidence"), proposal.confidence},
                                             {QStringLiteral("warnings"), QJsonArray::fromStringList(proposal.warnings)}});
    }
    RedbeamCommand command;
    command.type = RedbeamCommandType::ProposeChangeSet;
    command.origin = RedbeamCommandOrigin::Agent;
    command.actorId = actorId;
    command.idempotencyKey = QStringLiteral("takeoff-proposal-%1").arg(newId());
    command.payload = {{QStringLiteral("title"), title.isEmpty() ? QStringLiteral("AI ceiling takeoff proposal") : title},
                       {QStringLiteral("taskId"), taskId},
                       {QStringLiteral("commands"), commands},
                       {QStringLiteral("takeoffProposals"), proposalSummaries},
                       {QStringLiteral("requiresReview"), true},
                       {QStringLiteral("automaticAcceptanceAllowed"), false}};
    return command;
}

RedbeamTakeoffInferenceClient::RedbeamTakeoffInferenceClient(QObject *parent)
    : QObject(parent)
    , m_process(new QProcess(this))
{
    qRegisterMetaType<QList<RedbeamTakeoffProposal>>();
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_process, &QProcess::started, this, [this] {
        Q_EMIT workerStateChanged(true, QStringLiteral("Takeoff worker started."));
        writeMessage({{QStringLiteral("id"), ++m_nextMessageId}, {QStringLiteral("method"), QStringLiteral("capabilities")}});
        const auto queued = m_queued;
        m_queued.clear();
        for (const RedbeamTakeoffInferenceRequest &request : queued) infer(request);
    });
    connect(m_process, &QProcess::readyReadStandardOutput, this, &RedbeamTakeoffInferenceClient::readStdout);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        failPending(QStringLiteral("RB_TAKEOFF_WORKER_FAILED"), m_process->errorString());
        Q_EMIT workerStateChanged(false, m_process->errorString());
    });
    connect(m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this](int, QProcess::ExitStatus) {
        if (!m_stopping) failPending(QStringLiteral("RB_TAKEOFF_WORKER_STOPPED"), QStringLiteral("The local takeoff worker stopped unexpectedly."));
        Q_EMIT workerStateChanged(false, QStringLiteral("Takeoff worker stopped."));
    });
}

RedbeamTakeoffInferenceClient::~RedbeamTakeoffInferenceClient()
{
    stop();
}

void RedbeamTakeoffInferenceClient::setWorkerExecutable(const QString &executable) { m_workerExecutable = executable; }
QString RedbeamTakeoffInferenceClient::workerExecutable() const { return m_workerExecutable; }
bool RedbeamTakeoffInferenceClient::isRunning() const { return m_process->state() == QProcess::Running; }

QString RedbeamTakeoffInferenceClient::resolvedWorkerExecutable() const
{
    if (!m_workerExecutable.isEmpty()) return m_workerExecutable;
    const QString pythonWorker = QCoreApplication::applicationDirPath() + QStringLiteral("/redbeam-takeoff-onnx-worker.py");
    if (QFileInfo::exists(pythonWorker)) {
        const QString python = onnxPythonExecutable();
        if (!python.isEmpty()) return python;
    }
    const QString adjacent = QCoreApplication::applicationDirPath() + QStringLiteral("/redbeam-takeoff-worker")
#ifdef Q_OS_WIN
        + QStringLiteral(".exe")
#endif
        ;
    if (QFileInfo::exists(adjacent)) return adjacent;
    return QStandardPaths::findExecutable(QStringLiteral("redbeam-takeoff-worker"));
}

QStringList RedbeamTakeoffInferenceClient::resolvedWorkerArguments(const QString &executable) const
{
    const QString pythonWorker = QCoreApplication::applicationDirPath() + QStringLiteral("/redbeam-takeoff-onnx-worker.py");
    if (QFileInfo::exists(pythonWorker)
        && (QFileInfo(executable).baseName().compare(QStringLiteral("python"), Qt::CaseInsensitive) == 0
            || QFileInfo(executable).baseName().startsWith(QStringLiteral("python"), Qt::CaseInsensitive))) {
        return {QStringLiteral("-u"), pythonWorker};
    }
    return {};
}

void RedbeamTakeoffInferenceClient::start()
{
    if (m_process->state() != QProcess::NotRunning) return;
    m_stopping = false;
    const QString executable = resolvedWorkerExecutable();
    if (executable.isEmpty()) {
        failPending(QStringLiteral("RB_TAKEOFF_WORKER_MISSING"), QStringLiteral("The local takeoff worker is not installed."));
        Q_EMIT workerStateChanged(false, QStringLiteral("The local takeoff worker is not installed."));
        return;
    }
    m_process->setProgram(executable);
    m_process->setArguments(resolvedWorkerArguments(executable));
    m_process->start();
}

void RedbeamTakeoffInferenceClient::stop()
{
    m_stopping = true;
    if (m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
        if (!m_process->waitForFinished(1500)) m_process->kill();
    }
}

QString RedbeamTakeoffInferenceClient::infer(const RedbeamTakeoffInferenceRequest &input)
{
    RedbeamTakeoffInferenceRequest request = input;
    if (request.requestId.isEmpty()) request.requestId = newId();
    if (!isRunning()) {
        m_queued.insert(request.requestId, request);
        start();
        return request.requestId;
    }
    const qint64 messageId = ++m_nextMessageId;
    m_requestByMessage.insert(messageId, request.requestId);
    writeMessage({{QStringLiteral("id"), messageId}, {QStringLiteral("method"), QStringLiteral("infer")}, {QStringLiteral("params"), request.toJson()}});
    return request.requestId;
}

void RedbeamTakeoffInferenceClient::cancel(const QString &requestId)
{
    m_queued.remove(requestId);
    if (isRunning()) writeMessage({{QStringLiteral("id"), ++m_nextMessageId}, {QStringLiteral("method"), QStringLiteral("cancel")}, {QStringLiteral("params"), QJsonObject{{QStringLiteral("requestId"), requestId}}}});
}

void RedbeamTakeoffInferenceClient::writeMessage(const QJsonObject &message)
{
    if (!isRunning()) return;
    m_process->write(QJsonDocument(message).toJson(QJsonDocument::Compact));
    m_process->write("\n");
}

void RedbeamTakeoffInferenceClient::readStdout()
{
    m_buffer += m_process->readAllStandardOutput();
    qsizetype newline = -1;
    while ((newline = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(newline).trimmed();
        m_buffer.remove(0, newline + 1);
        if (line.isEmpty()) continue;
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(line, &error);
        if (error.error == QJsonParseError::NoError && document.isObject()) handleMessage(document.object());
    }
}

void RedbeamTakeoffInferenceClient::handleMessage(const QJsonObject &message)
{
    const qint64 messageId = static_cast<qint64>(message.value(QStringLiteral("id")).toDouble());
    const QString requestId = m_requestByMessage.take(messageId);
    if (message.value(QStringLiteral("error")).isObject()) {
        const QJsonObject error = message.value(QStringLiteral("error")).toObject();
        Q_EMIT inferenceFailed(requestId, error.value(QStringLiteral("code")).toString(QStringLiteral("RB_TAKEOFF_INFERENCE_FAILED")), error.value(QStringLiteral("message")).toString());
        return;
    }
    const QJsonObject result = message.value(QStringLiteral("result")).toObject();
    if (requestId.isEmpty()) {
        Q_EMIT workerReady(result);
        return;
    }
    QList<RedbeamTakeoffProposal> proposals;
    for (const QJsonValue &value : result.value(QStringLiteral("proposals")).toArray()) proposals.append(RedbeamTakeoffProposal::fromJson(value.toObject()));
    if (proposals.isEmpty()) {
        Q_EMIT inferenceFailed(requestId, QStringLiteral("RB_TAKEOFF_EMPTY_PROPOSAL"), QStringLiteral("The worker returned no reviewable geometry."));
    } else {
        Q_EMIT proposalsReady(requestId, proposals);
    }
}

void RedbeamTakeoffInferenceClient::failPending(const QString &code, const QString &message)
{
    const auto pending = m_requestByMessage.values();
    m_requestByMessage.clear();
    for (const QString &requestId : pending) Q_EMIT inferenceFailed(requestId, code, message);
    const auto queued = m_queued.keys();
    m_queued.clear();
    for (const QString &requestId : queued) Q_EMIT inferenceFailed(requestId, code, message);
}
