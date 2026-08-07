/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../redbeam/redbeamtakeoffinference.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLineF>
#include <QProcess>
#include <QSignalSpy>
#include <QSize>
#include <QTest>

class RedbeamTakeoffInferenceTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void coordinateRoundTrip();
    void validatesTopology();
    void buildsReviewOnlyChangeSet();
    void requestAndProposalRoundTrip();
    void workerProtocolProducesReviewOnlyPageBoundProposal();
    void clientUsesLocalOnnxWorkerProtocol();
};

void RedbeamTakeoffInferenceTest::coordinateRoundTrip()
{
    const QPointF source(431.25, 287.75);
    for (int rotation : {0, 90, 180, 270}) {
        const QPointF normalized = RedbeamTakeoffGeometry::pdfPointToNormalized(source, 2592.0, 3456.0, rotation);
        const QPointF restored = RedbeamTakeoffGeometry::normalizedToPdfPoint(normalized, 2592.0, 3456.0, rotation);
        QVERIFY(std::abs(restored.x() - source.x()) < 1e-8);
        QVERIFY(std::abs(restored.y() - source.y()) < 1e-8);
        for (const QSize renderSize : {QSize(5400, 7200), QSize(10800, 14400)}) {
            const QPointF exactPixel(normalized.x() * renderSize.width(), normalized.y() * renderSize.height());
            const QPointF rasterPixel(qRound(exactPixel.x()), qRound(exactPixel.y()));
            QVERIFY2(QLineF(exactPixel, rasterPixel).length() < 1.0, "PDF-to-render round trip drift exceeded one render pixel.");
            const QPointF rasterNormalized(rasterPixel.x() / renderSize.width(), rasterPixel.y() / renderSize.height());
            const QPointF rasterRestored = RedbeamTakeoffGeometry::normalizedToPdfPoint(rasterNormalized, 2592.0, 3456.0, rotation);
            const QPointF rerendered = RedbeamTakeoffGeometry::pdfPointToNormalized(rasterRestored, 2592.0, 3456.0, rotation);
            QVERIFY(QLineF(QPointF(rerendered.x() * renderSize.width(), rerendered.y() * renderSize.height()), rasterPixel).length() < 1e-6);
        }
    }
}

void RedbeamTakeoffInferenceTest::validatesTopology()
{
    RedbeamTakeoffPolygonRing square{{{0.1, 0.1}, {0.9, 0.1}, {0.9, 0.9}, {0.1, 0.9}}};
    RedbeamTakeoffPolygonRing hole{{{0.3, 0.3}, {0.5, 0.3}, {0.5, 0.5}, {0.3, 0.5}}};
    RedbeamTakeoffPolygonRing bow{{{0.1, 0.1}, {0.9, 0.9}, {0.9, 0.1}, {0.1, 0.9}}};
    QVERIFY(RedbeamTakeoffGeometry::validateNormalizedRing(square).isEmpty());
    QVERIFY(RedbeamTakeoffGeometry::contains(square, hole));
    QVERIFY(RedbeamTakeoffGeometry::validateNormalizedRing(bow).contains(QStringLiteral("self_intersection")));
}

void RedbeamTakeoffInferenceTest::buildsReviewOnlyChangeSet()
{
    RedbeamTakeoffProposal proposal;
    proposal.proposalId = QStringLiteral("proposal-1");
    proposal.projectId = QStringLiteral("project-1");
    proposal.estimateId = QStringLiteral("estimate-1");
    proposal.scopeId = QStringLiteral("scope-1");
    proposal.documentId = QStringLiteral("document-1");
    proposal.pageId = QStringLiteral("page-7");
    proposal.pageNumber = 7;
    proposal.outer = {{{0.1, 0.1}, {0.9, 0.1}, {0.9, 0.9}, {0.1, 0.9}}};
    proposal.holes = {{{{0.3, 0.3}, {0.5, 0.3}, {0.5, 0.5}, {0.3, 0.5}}}};
    proposal.confidence = 0.42;
    proposal.warnings = {QStringLiteral("low_confidence")};
    const RedbeamCommand command = RedbeamTakeoffProposalCommands::proposedChangeSet({proposal}, QStringLiteral("Ceiling takeoff"));
    QCOMPARE(command.type, RedbeamCommandType::ProposeChangeSet);
    QCOMPARE(command.origin, RedbeamCommandOrigin::Agent);
    QVERIFY(command.payload.value(QStringLiteral("requiresReview")).toBool());
    QVERIFY(!command.payload.value(QStringLiteral("automaticAcceptanceAllowed")).toBool(true));
    QCOMPARE(command.payload.value(QStringLiteral("commands")).toArray().size(), 2);
    const QJsonObject createPayload = command.payload.value(QStringLiteral("commands")).toArray().first().toObject().value(QStringLiteral("payload")).toObject();
    QCOMPARE(createPayload.value(QStringLiteral("pageId")).toString(), proposal.pageId);
}

void RedbeamTakeoffInferenceTest::requestAndProposalRoundTrip()
{
    RedbeamTakeoffInferenceRequest request;
    request.requestId = QStringLiteral("request-1");
    request.projectId = QStringLiteral("project-1");
    request.estimateId = QStringLiteral("estimate-1");
    request.scopeId = QStringLiteral("scope-1");
    request.documentId = QStringLiteral("document-1");
    request.documentSha256 = QString(64, QLatin1Char('A'));
    request.candidatePages = {3, 7};
    request.drawingEvidence = {{QStringLiteral("drawingPrompt"), QStringLiteral("CLG-01 ceiling cloud")}};
    const RedbeamTakeoffInferenceRequest restored = RedbeamTakeoffInferenceRequest::fromJson(request.toJson());
    QCOMPARE(restored.requestId, request.requestId);
    QCOMPARE(restored.candidatePages, request.candidatePages);
    QCOMPARE(restored.renderProfile.boundaryDpi, 300);

    RedbeamTakeoffProposal proposal;
    proposal.proposalId = QStringLiteral("proposal-1");
    proposal.outer = {{{0.1, 0.2}, {0.7, 0.2}, {0.7, 0.8}, {0.1, 0.8}}};
    proposal.confidence = 0.25;
    proposal.warnings = {QStringLiteral("review_required")};
    const RedbeamTakeoffProposal proposalRestored = RedbeamTakeoffProposal::fromJson(proposal.toJson());
    QCOMPARE(proposalRestored.outer.points, proposal.outer.points);
    QCOMPARE(proposalRestored.warnings, proposal.warnings);
}

void RedbeamTakeoffInferenceTest::workerProtocolProducesReviewOnlyPageBoundProposal()
{
    QProcess worker;
    worker.setProgram(QCoreApplication::applicationDirPath() + QStringLiteral("/redbeam-takeoff-worker")
#ifdef Q_OS_WIN
                      + QStringLiteral(".exe")
#endif
    );
    worker.start();
    QVERIFY2(worker.waitForStarted(5000), qPrintable(worker.errorString()));
    const QJsonObject request{{QStringLiteral("requestId"), QStringLiteral("protocol-request")},
                              {QStringLiteral("projectId"), QStringLiteral("project-1")},
                              {QStringLiteral("estimateId"), QStringLiteral("estimate-1")},
                              {QStringLiteral("scopeId"), QStringLiteral("scope-1")},
                              {QStringLiteral("documentId"), QStringLiteral("document-1")},
                              {QStringLiteral("documentSha256"), QString(64, QLatin1Char('A'))},
                              {QStringLiteral("candidatePages"), QJsonArray{3}},
                              {QStringLiteral("drawingEvidence"), QJsonObject{{QStringLiteral("pageIds"), QJsonObject{{QStringLiteral("3"), QStringLiteral("page-3")}}}}},
                              {QStringLiteral("alwaysPropose"), true}};
    const QJsonObject message{{QStringLiteral("id"), 7}, {QStringLiteral("method"), QStringLiteral("infer")}, {QStringLiteral("params"), request}};
    worker.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    QVERIFY(worker.waitForBytesWritten(5000));
    QVERIFY(worker.waitForReadyRead(5000));
    const QJsonObject response = QJsonDocument::fromJson(worker.readLine()).object();
    QVERIFY(!response.value(QStringLiteral("error")).isObject());
    const QJsonArray proposals = response.value(QStringLiteral("result")).toObject().value(QStringLiteral("proposals")).toArray();
    QCOMPARE(proposals.size(), 1);
    const QJsonObject proposal = proposals.first().toObject();
    QCOMPARE(proposal.value(QStringLiteral("pageId")).toString(), QStringLiteral("page-3"));
    QVERIFY(proposal.value(QStringLiteral("confidence")).toDouble() < 0.1);
    QVERIFY(proposal.value(QStringLiteral("warnings")).toArray().contains(QStringLiteral("review_required_never_auto_accept")));
    worker.closeWriteChannel();
    QVERIFY(worker.waitForFinished(5000));
}

void RedbeamTakeoffInferenceTest::clientUsesLocalOnnxWorkerProtocol()
{
    RedbeamTakeoffInferenceClient client;
    QSignalSpy proposalsSpy(&client, &RedbeamTakeoffInferenceClient::proposalsReady);
    QSignalSpy failureSpy(&client, &RedbeamTakeoffInferenceClient::inferenceFailed);
    RedbeamTakeoffInferenceRequest request;
    request.requestId = QStringLiteral("client-request");
    request.projectId = QStringLiteral("project-1");
    request.estimateId = QStringLiteral("estimate-1");
    request.scopeId = QStringLiteral("scope-1");
    request.documentId = QStringLiteral("document-1");
    request.documentSha256 = QString(64, QLatin1Char('A'));
    request.candidatePages = {9};
    request.drawingEvidence = {{QStringLiteral("pageIds"), QJsonObject{{QStringLiteral("9"), QStringLiteral("page-9")}}}};
    client.infer(request);
    QVERIFY2(proposalsSpy.wait(15000), failureSpy.isEmpty() ? "The ONNX worker did not answer." : qPrintable(failureSpy.first().at(2).toString()));
    const QList<RedbeamTakeoffProposal> proposals = qvariant_cast<QList<RedbeamTakeoffProposal>>(proposalsSpy.first().at(1));
    QCOMPARE(proposals.size(), 1);
    QCOMPARE(proposals.first().pageId, QStringLiteral("page-9"));
    QVERIFY(proposals.first().warnings.contains(QStringLiteral("review_required_never_auto_accept")));
    QVERIFY(failureSpy.isEmpty());
    client.stop();
}

QTEST_GUILESS_MAIN(RedbeamTakeoffInferenceTest)
#include "redbeamtakeoffinferencetest.moc"
