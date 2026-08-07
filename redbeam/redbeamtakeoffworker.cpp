/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamtakeoffinference.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QTextStream>
#include <QUuid>

namespace
{
QJsonObject response(const QJsonValue &id, const QJsonObject &result)
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("result"), result}};
}

QJsonObject errorResponse(const QJsonValue &id, const QString &code, const QString &message)
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}};
}

RedbeamTakeoffPolygonRing fallbackOuter()
{
    return {{{0.02, 0.02}, {0.98, 0.02}, {0.98, 0.98}, {0.02, 0.98}}};
}

QJsonArray infer(const QJsonObject &params)
{
    const RedbeamTakeoffInferenceRequest request = RedbeamTakeoffInferenceRequest::fromJson(params);
    QJsonArray proposals;
    const QJsonArray seeded = request.drawingEvidence.value(QStringLiteral("seedPolygons")).toArray();
    for (const QJsonValue &value : seeded) {
        RedbeamTakeoffProposal proposal = RedbeamTakeoffProposal::fromJson(value.toObject());
        if (proposal.proposalId.isEmpty()) proposal.proposalId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        proposal.requestId = request.requestId;
        proposal.projectId = request.projectId;
        proposal.estimateId = request.estimateId;
        proposal.scopeId = request.scopeId;
        proposal.documentId = request.documentId;
        proposal.documentSha256 = request.documentSha256;
        if (proposal.pageId.isEmpty() && proposal.pageNumber > 0) {
            proposal.pageId = request.drawingEvidence.value(QStringLiteral("pageIds")).toObject().value(QString::number(proposal.pageNumber)).toString();
        }
        proposal.modelVersion = request.modelVersion;
        proposal.warnings.append(QStringLiteral("seed_geometry_shadow_or_protocol_test"));
        proposals.append(proposal.toJson());
    }
    if (!proposals.isEmpty()) return proposals;

    const int page = request.candidatePages.isEmpty() ? 1 : request.candidatePages.first();
    RedbeamTakeoffProposal proposal;
    proposal.proposalId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    proposal.requestId = request.requestId;
    proposal.projectId = request.projectId;
    proposal.estimateId = request.estimateId;
    proposal.scopeId = request.scopeId;
    proposal.documentId = request.documentId;
    proposal.documentSha256 = request.documentSha256;
    proposal.pageNumber = page;
    proposal.pageId = request.drawingEvidence.value(QStringLiteral("pageIds")).toObject().value(QString::number(page)).toString();
    proposal.outer = fallbackOuter();
    proposal.confidence = 0.01;
    proposal.modelVersion = request.modelVersion.isEmpty() ? QStringLiteral("unconfigured") : request.modelVersion;
    proposal.warnings = {QStringLiteral("model_unavailable_best_effort_full_page"), QStringLiteral("review_required_never_auto_accept")};
    proposals.append(proposal.toJson());
    return proposals;
}
}

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly | QIODevice::Text)) return 2;
    QFile output;
    if (!output.open(stdout, QIODevice::WriteOnly | QIODevice::Text)) return 3;
    QTextStream reader(&input);
    QTextStream writer(&output);
    QSet<QString> cancelled;
    while (!reader.atEnd()) {
        const QString line = reader.readLine().trimmed();
        if (line.isEmpty()) continue;
        const QJsonDocument document = QJsonDocument::fromJson(line.toUtf8());
        if (!document.isObject()) continue;
        const QJsonObject message = document.object();
        const QJsonValue id = message.value(QStringLiteral("id"));
        const QString method = message.value(QStringLiteral("method")).toString();
        QJsonObject result;
        if (method == QLatin1String("capabilities")) {
            result = response(id,
                              {{QStringLiteral("protocolVersion"), 2},
                               {QStringLiteral("localOnly"), true},
                               {QStringLiteral("alwaysPropose"), true},
                               {QStringLiteral("automaticAcceptanceAllowed"), false},
                               {QStringLiteral("onnxRuntimeAvailable"), false},
                               {QStringLiteral("mode"), QStringLiteral("protocol_and_shadow_fallback")}});
        } else if (method == QLatin1String("cancel")) {
            cancelled.insert(message.value(QStringLiteral("params")).toObject().value(QStringLiteral("requestId")).toString());
            result = response(id, {{QStringLiteral("cancelled"), true}});
        } else if (method == QLatin1String("infer")) {
            const QJsonObject params = message.value(QStringLiteral("params")).toObject();
            const QString requestId = params.value(QStringLiteral("requestId")).toString();
            if (cancelled.remove(requestId)) {
                result = errorResponse(id, QStringLiteral("RB_TAKEOFF_CANCELLED"), QStringLiteral("The takeoff request was cancelled."));
            } else {
                result = response(id, {{QStringLiteral("requestId"), requestId}, {QStringLiteral("proposals"), infer(params)}});
            }
        } else {
            result = errorResponse(id, QStringLiteral("RB_TAKEOFF_METHOD_NOT_FOUND"), QStringLiteral("Unknown worker method."));
        }
        writer << QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)) << Qt::endl;
        writer.flush();
    }
    return 0;
}
