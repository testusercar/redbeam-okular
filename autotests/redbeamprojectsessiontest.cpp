/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../redbeam/redbeamprojectsession.h"

#include <QJsonArray>
#include <QCryptographicHash>
#include <QFile>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

class RedbeamProjectSessionTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void schemaAndProjectSummary();
    void estimateCopyCreatesIndependentScopeRound();
    void acceptedCalculationKeepsSpecificationSnapshot();
    void agentMutationRequiresAcceptedChangeSet();
    void artifactExportRequiresConfirmedSaveAs();
    void idempotentCommandsReplayWithoutDuplicateMutation();
    void agentActivityLifecycleIsDurable();
    void sidecarCommandsNeverModifySourcePdf();
    void interruptedWorkRecoversOnOpen();
    void cloudSnapshotConflictOpensRecoveryReadOnly();
    void pinnedContextAndReplacementReviewRemainTraceable();
    void projectSearchOcrReadinessAndOptInEvaluation();
    void legacyImportReportsAreIdempotentAndReviewable();
};

namespace
{
std::unique_ptr<RedbeamProjectSession> openSession(QTemporaryDir &directory)
{
    auto session = std::make_unique<RedbeamProjectSession>();
    QString error;
    if (!session->open(directory.path(), {}, &error)) {
        qFatal("Could not open temporary REDBEAM project: %s", qPrintable(error));
    }
    return session;
}

void seedDocumentAndPage(RedbeamProjectSession *session, QString *documentId, QString *pageId)
{
    *documentId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    *pageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlDatabase database = QSqlDatabase::database(session->store()->databaseConnectionName());
    QSqlQuery document(database);
    document.prepare(QStringLiteral(
        "INSERT INTO documents(id, relative_path, display_name, kind, status, size_bytes, availability, created_at, updated_at) "
        "VALUES(?, 'A101.pdf', 'A101.pdf', 'drawing', 'current', 10, 'local', datetime('now'), datetime('now'))"));
    document.addBindValue(*documentId);
    QVERIFY(document.exec());

    QSqlQuery page(database);
    page.prepare(QStringLiteral(
        "INSERT INTO pages(id, document_id, page_number, label, width_pdf_points, height_pdf_points, created_at, updated_at) "
        "VALUES(?, ?, 0, 'A101', 612, 792, datetime('now'), datetime('now'))"));
    page.addBindValue(*pageId);
    page.addBindValue(*documentId);
    QVERIFY(page.exec());
}

QString ensureEstimate(RedbeamProjectSession *session, const QString &name = QStringLiteral("Test Estimate"))
{
    if (!session->activeEstimateId().isEmpty()) return session->activeEstimateId();
    const RedbeamCommandResult result = session->commands()->execute({RedbeamCommandType::CreateEstimate,
                                                                      {{QStringLiteral("name"), name}},
                                                                      RedbeamCommandOrigin::Manual,
                                                                      QStringLiteral("test-user"),
                                                                      {}});
    if (!result.ok) qFatal("Could not create test estimate: %s", qPrintable(result.errorMessage));
    const QString estimateId = result.data.value(QStringLiteral("entityId")).toString();
    QString error;
    if (!session->setActiveEstimateId(estimateId, &error)) qFatal("Could not activate test estimate: %s", qPrintable(error));
    return estimateId;
}

RedbeamCommandResult createPanelScope(RedbeamProjectSession *session, double width)
{
    ensureEstimate(session);
    QJsonObject specifications;
    specifications.insert(QStringLiteral("panelWidthInches"), width);
    specifications.insert(QStringLiteral("panelHeightInches"), 48.0);
    return session->commands()->execute({RedbeamCommandType::CreateScope,
                                         {{QStringLiteral("label"), QStringLiteral("Wood Panels")},
                                          {QStringLiteral("scopeType"), QStringLiteral("panels")},
                                          {QStringLiteral("specifications"), specifications}},
                                         RedbeamCommandOrigin::Manual,
                                         QStringLiteral("test-user"),
                                         {}});
}
}

void RedbeamProjectSessionTest::schemaAndProjectSummary()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto session = openSession(directory);
    QCOMPARE(session->store()->schemaVersion(), 6);

    const RedbeamQueryResult summary = session->queries()->execute({RedbeamQueryType::ProjectSummary, {}});
    QVERIFY2(summary.ok, qPrintable(summary.errorMessage));
    QCOMPARE(summary.data.value(QStringLiteral("projectId")).toString(), session->projectId());
    QCOMPARE(summary.data.value(QStringLiteral("schemaVersion")).toInt(), 6);
    QCOMPARE(summary.data.value(QStringLiteral("estimateCount")).toInt(), 0);
    QVERIFY(summary.data.value(QStringLiteral("activeEstimateId")).toString().isEmpty());
    QCOMPARE(summary.data.value(QStringLiteral("scopeCount")).toInt(), 0);
}

void RedbeamProjectSessionTest::estimateCopyCreatesIndependentScopeRound()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    const QString originalEstimateId = ensureEstimate(session.get(), QStringLiteral("Tender Round 1"));
    QVERIFY(!originalEstimateId.isEmpty());

    QString documentId;
    QString pageId;
    seedDocumentAndPage(session.get(), &documentId, &pageId);
    const RedbeamCommandResult originalScope = createPanelScope(session.get(), 24.0);
    QVERIFY2(originalScope.ok, qPrintable(originalScope.errorMessage));
    const RedbeamCommandResult markup = session->commands()->execute(
        {RedbeamCommandType::CreateMarkup,
         {{QStringLiteral("documentId"), documentId},
          {QStringLiteral("pageId"), pageId},
          {QStringLiteral("scopeId"), originalScope.data.value(QStringLiteral("entityId")).toString()},
          {QStringLiteral("kind"), QStringLiteral("area")},
          {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("space"), QStringLiteral("normalized")},
                                                    {QStringLiteral("rect"), QJsonArray{0.1, 0.1, 0.2, 0.2}}}}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(markup.ok, qPrintable(markup.errorMessage));

    RedbeamQueryResult estimate = session->queries()->execute(
        {RedbeamQueryType::Estimate, {{QStringLiteral("estimateId"), originalEstimateId}}});
    QVERIFY2(estimate.ok, qPrintable(estimate.errorMessage));
    QCOMPARE(estimate.data.value(QStringLiteral("scopes")).toArray().size(), 1);
    QCOMPARE(estimate.data.value(QStringLiteral("documents")).toArray().size(), 1);

    const RedbeamCommandResult copied = session->commands()->execute(
        {RedbeamCommandType::CopyEstimate,
         {{QStringLiteral("sourceEstimateId"), originalEstimateId}, {QStringLiteral("name"), QStringLiteral("Tender Round 2")}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(copied.ok, qPrintable(copied.errorMessage));
    QCOMPARE(copied.data.value(QStringLiteral("scopeCount")).toInt(), 1);
    const QString copiedEstimateId = copied.data.value(QStringLiteral("entityId")).toString();
    QVERIFY(session->setActiveEstimateId(copiedEstimateId));

    const RedbeamQueryResult copiedEstimate = session->queries()->execute({RedbeamQueryType::Estimate, {}});
    QVERIFY2(copiedEstimate.ok, qPrintable(copiedEstimate.errorMessage));
    const QJsonArray copiedScopes = copiedEstimate.data.value(QStringLiteral("scopes")).toArray();
    QCOMPARE(copiedScopes.size(), 1);
    QVERIFY(copiedScopes.at(0).toObject().value(QStringLiteral("id")).toString()
            != originalScope.data.value(QStringLiteral("entityId")).toString());
    QCOMPARE(copiedEstimate.data.value(QStringLiteral("documents")).toArray().size(), 0);

    const RedbeamCommandResult update = session->commands()->execute(
        {RedbeamCommandType::UpdateScopeSpecifications,
         {{QStringLiteral("scopeId"), copiedScopes.at(0).toObject().value(QStringLiteral("id")).toString()},
          {QStringLiteral("specifications"), QJsonObject{{QStringLiteral("panelWidthInches"), 30.0}}}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(update.ok, qPrintable(update.errorMessage));
    const RedbeamQueryResult originalEstimate = session->queries()->execute(
        {RedbeamQueryType::Estimate, {{QStringLiteral("estimateId"), originalEstimateId}}});
    QCOMPARE(originalEstimate.data.value(QStringLiteral("scopes")).toArray().at(0).toObject()
                 .value(QStringLiteral("specifications")).toObject().value(QStringLiteral("panelWidthInches")).toDouble(),
             24.0);
}

void RedbeamProjectSessionTest::acceptedCalculationKeepsSpecificationSnapshot()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    QString documentId;
    QString pageId;
    seedDocumentAndPage(session.get(), &documentId, &pageId);
    const RedbeamCommandResult scope = createPanelScope(session.get(), 24.0);
    QVERIFY2(scope.ok, qPrintable(scope.errorMessage));
    const QString scopeId = scope.data.value(QStringLiteral("entityId")).toString();

    QJsonObject quantity;
    quantity.insert(QStringLiteral("key"), QStringLiteral("panels"));
    quantity.insert(QStringLiteral("label"), QStringLiteral("Panels"));
    quantity.insert(QStringLiteral("quantity"), 10.0);
    quantity.insert(QStringLiteral("unit"), QStringLiteral("ea"));
    const QJsonObject layoutComponent{{QStringLiteral("documentId"), documentId},
                                      {QStringLiteral("pageId"), pageId},
                                      {QStringLiteral("componentKind"), QStringLiteral("panel")},
                                      {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("x"), 0.1}, {QStringLiteral("y"), 0.2}}},
                                      {QStringLiteral("stockKind"), QStringLiteral("full")}};
    const RedbeamCommandResult calculation = session->commands()->execute(
        {RedbeamCommandType::RunScopeCalculation,
         {{QStringLiteral("scopeId"), scopeId},
          {QStringLiteral("accepted"), true},
          {QStringLiteral("quantities"), QJsonArray{quantity}},
          {QStringLiteral("layoutComponents"), QJsonArray{layoutComponent}},
          {QStringLiteral("resultSummary"), QJsonObject{{QStringLiteral("panelCount"), 10}}}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(calculation.ok, qPrintable(calculation.errorMessage));

    const RedbeamCommandResult update = session->commands()->execute(
        {RedbeamCommandType::UpdateScopeSpecifications,
         {{QStringLiteral("scopeId"), scopeId},
          {QStringLiteral("specifications"), QJsonObject{{QStringLiteral("panelWidthInches"), 30.0}, {QStringLiteral("panelHeightInches"), 48.0}}}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(update.ok, qPrintable(update.errorMessage));

    const RedbeamQueryResult stored = session->queries()->execute(
        {RedbeamQueryType::CalculationResult, {{QStringLiteral("calculationId"), calculation.data.value(QStringLiteral("entityId")).toString()}}});
    QVERIFY2(stored.ok, qPrintable(stored.errorMessage));
    const QJsonObject snapshot = stored.data.value(QStringLiteral("calculation")).toObject().value(QStringLiteral("specificationsSnapshot")).toObject();
    QCOMPARE(snapshot.value(QStringLiteral("panelWidthInches")).toDouble(), 24.0);

    const RedbeamCommandResult freeze = session->commands()->execute(
        {RedbeamCommandType::FreezeLayout,
         {{QStringLiteral("calculationId"), calculation.data.value(QStringLiteral("entityId")).toString()}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(freeze.ok, qPrintable(freeze.errorMessage));
    QSqlDatabase database = QSqlDatabase::database(session->store()->databaseConnectionName());
    QSqlQuery frozen(database);
    frozen.prepare(QStringLiteral("SELECT frozen, properties_json FROM layout_components WHERE calculation_run_id=?"));
    frozen.addBindValue(calculation.data.value(QStringLiteral("entityId")).toString());
    QVERIFY(frozen.exec());
    QVERIFY(frozen.next());
    QCOMPARE(frozen.value(0).toInt(), 1);
    QVERIFY(frozen.value(1).toString().contains(QStringLiteral("stockKind")));
}

void RedbeamProjectSessionTest::agentMutationRequiresAcceptedChangeSet()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    QString documentId;
    QString pageId;
    seedDocumentAndPage(session.get(), &documentId, &pageId);

    const RedbeamCommandResult proposed = session->commands()->execute(
        {RedbeamCommandType::CreateMarkup,
         {{QStringLiteral("documentId"), documentId},
          {QStringLiteral("pageId"), pageId},
          {QStringLiteral("kind"), QStringLiteral("area")},
          {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("space"), QStringLiteral("normalized")},
                                                    {QStringLiteral("points"), QJsonArray{QJsonArray{0.1, 0.1}, QJsonArray{0.2, 0.2}}}}}},
         RedbeamCommandOrigin::Agent,
         QStringLiteral("codex"),
         {}});
    QVERIFY2(proposed.ok, qPrintable(proposed.errorMessage));
    QVERIFY(!proposed.changeSetId.isEmpty());

    RedbeamQueryResult projection = session->queries()->execute(
        {RedbeamQueryType::PageMarkupProjection, {{QStringLiteral("pageId"), pageId}}});
    QCOMPARE(projection.data.value(QStringLiteral("markups")).toArray().size(), 0);

    const RedbeamCommandResult accepted = session->commands()->execute(
        {RedbeamCommandType::AcceptChangeSet,
         {{QStringLiteral("changeSetId"), proposed.changeSetId}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(accepted.ok, qPrintable(accepted.errorMessage));
    projection = session->queries()->execute(
        {RedbeamQueryType::PageMarkupProjection, {{QStringLiteral("pageId"), pageId}}});
    QCOMPARE(projection.data.value(QStringLiteral("markups")).toArray().size(), 1);
}

void RedbeamProjectSessionTest::artifactExportRequiresConfirmedSaveAs()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    const RedbeamCommandResult artifact = session->commands()->execute(
        {RedbeamCommandType::GenerateArtifact,
         {{QStringLiteral("title"), QStringLiteral("Takeoff Report")},
          {QStringLiteral("artifactType"), QStringLiteral("quantity_report")},
          {QStringLiteral("initialState"), QStringLiteral("accepted_pending_save")}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(artifact.ok, qPrintable(artifact.errorMessage));

    const RedbeamCommandResult exportResult = session->commands()->execute(
        {RedbeamCommandType::ExportArtifact,
         {{QStringLiteral("artifactId"), artifact.data.value(QStringLiteral("entityId")).toString()},
          {QStringLiteral("destinationPath"), directory.filePath(QStringLiteral("report.pdf"))}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY(!exportResult.ok);
    QCOMPARE(exportResult.errorCode, QStringLiteral("RB_SAVE_CONFIRMATION_REQUIRED"));
    const RedbeamQueryResult artifacts = session->queries()->execute({RedbeamQueryType::Artifacts, {}});
    QCOMPARE(artifacts.data.value(QStringLiteral("artifacts")).toArray().at(0).toObject().value(QStringLiteral("state")).toString(),
             QStringLiteral("accepted_pending_save"));
}

void RedbeamProjectSessionTest::idempotentCommandsReplayWithoutDuplicateMutation()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    const RedbeamCommand command{RedbeamCommandType::CreateTask,
                                 {{QStringLiteral("title"), QStringLiteral("Review A101" )}},
                                 RedbeamCommandOrigin::Manual,
                                 QStringLiteral("test-user"),
                                 QStringLiteral("task-review-a101")};
    const RedbeamCommandResult first = session->commands()->execute(command);
    const RedbeamCommandResult second = session->commands()->execute(command);
    QVERIFY2(first.ok, qPrintable(first.errorMessage));
    QVERIFY2(second.ok, qPrintable(second.errorMessage));
    QCOMPARE(first.data.value(QStringLiteral("entityId")), second.data.value(QStringLiteral("entityId")));
    QVERIFY(second.data.value(QStringLiteral("idempotentReplay")).toBool());
    const RedbeamQueryResult tasks = session->queries()->execute({RedbeamQueryType::Tasks, {}});
    QCOMPARE(tasks.data.value(QStringLiteral("tasks")).toArray().size(), 1);
}

void RedbeamProjectSessionTest::agentActivityLifecycleIsDurable()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    const RedbeamCommandResult task = session->commands()->execute(
        {RedbeamCommandType::CreateTask,
         {{QStringLiteral("title"), QStringLiteral("Check reflected ceiling plans")}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(task.ok, qPrintable(task.errorMessage));
    const QString taskId = task.data.value(QStringLiteral("entityId")).toString();
    const QString turnId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString error;
    QCOMPARE(session->agents()->beginTurn(turnId,
                                          taskId,
                                          QStringLiteral("codex"),
                                          QStringLiteral("test-model"),
                                          {{QStringLiteral("prompt"), QStringLiteral("Find ceiling plan pages")}},
                                          &error),
             turnId);
    QVERIFY2(session->agents()->markStarted(turnId, QStringLiteral("provider-turn-1"), &error), qPrintable(error));
    QVERIFY(!session->agents()->recordToolCall(turnId,
                                               QStringLiteral("redbeam_query"),
                                               {{QStringLiteral("query"), QStringLiteral("documents")}},
                                               {{QStringLiteral("ok"), true}},
                                               true,
                                               &error).isEmpty());
    QVERIFY2(session->agents()->finishTurn(turnId,
                                           QStringLiteral("completed"),
                                           {{QStringLiteral("text"), QStringLiteral("Found two plans.")}},
                                           {{QStringLiteral("inputTokens"), 12}},
                                           {},
                                           &error),
             qPrintable(error));

    QSqlDatabase database = QSqlDatabase::database(session->store()->databaseConnectionName());
    QSqlQuery stored(database);
    stored.prepare(QStringLiteral("SELECT state, provider_turn_id, output_json FROM agent_turns WHERE id=?"));
    stored.addBindValue(turnId);
    QVERIFY(stored.exec());
    QVERIFY(stored.next());
    QCOMPARE(stored.value(0).toString(), QStringLiteral("completed"));
    QCOMPARE(stored.value(1).toString(), QStringLiteral("provider-turn-1"));
    QVERIFY(stored.value(2).toString().contains(QStringLiteral("Found two plans")));
    QVERIFY(stored.exec(QStringLiteral("SELECT COUNT(*) FROM agent_tool_calls")));
    QVERIFY(stored.next());
    QCOMPARE(stored.value(0).toInt(), 1);

    const RedbeamQueryResult conversation = session->queries()->execute(
        {RedbeamQueryType::Task, {{QStringLiteral("taskId"), taskId}}});
    QVERIFY2(conversation.ok, qPrintable(conversation.errorMessage));
    const QJsonArray turns = conversation.data.value(QStringLiteral("task")).toObject().value(QStringLiteral("turns")).toArray();
    QCOMPARE(turns.size(), 1);
    QCOMPARE(turns.at(0).toObject().value(QStringLiteral("state")).toString(), QStringLiteral("completed"));
    const QJsonArray toolCalls = turns.at(0).toObject().value(QStringLiteral("toolCalls")).toArray();
    QCOMPARE(toolCalls.size(), 1);
    QCOMPARE(toolCalls.at(0).toObject().value(QStringLiteral("name")).toString(), QStringLiteral("redbeam_query"));
}

void RedbeamProjectSessionTest::projectSearchOcrReadinessAndOptInEvaluation()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    QString documentId;
    QString pageId;
    seedDocumentAndPage(session.get(), &documentId, &pageId);

    RedbeamQueryResult summary = session->queries()->execute({RedbeamQueryType::ProjectSummary, {}});
    QVERIFY2(summary.ok, qPrintable(summary.errorMessage));
    QCOMPARE(summary.data.value(QStringLiteral("pageCount")).toInt(), 1);
    QCOMPARE(summary.data.value(QStringLiteral("ocrCandidatePageCount")).toInt(), 1);
    QCOMPARE(summary.data.value(QStringLiteral("ocrRecommended")).toBool(), true);

    QString error;
    QVERIFY2(session->indexPageText(documentId,
                                    pageId,
                                    QStringLiteral("Acoustic wood panel ceiling specification and reflected plan"),
                                    &error),
             qPrintable(error));
    const RedbeamQueryResult search = session->queries()->execute(
        {RedbeamQueryType::SearchProject, {{QStringLiteral("text"), QStringLiteral("acoustic AND panel")}}});
    QVERIFY2(search.ok, qPrintable(search.errorMessage));
    QCOMPARE(search.data.value(QStringLiteral("matches")).toArray().size(), 1);
    QCOMPARE(search.data.value(QStringLiteral("matches")).toArray().at(0).toObject().value(QStringLiteral("pageId")).toString(), pageId);

    QSqlDatabase database = QSqlDatabase::database(session->store()->databaseConnectionName());
    const QString otherDocumentId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString otherPageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery otherDocument(database);
    otherDocument.prepare(QStringLiteral(
        "INSERT INTO documents(id, relative_path, display_name, kind, status, size_bytes, availability, created_at, updated_at) "
        "VALUES(?, 'A102.pdf', 'A102.pdf', 'drawing', 'current', 10, 'local', datetime('now'), datetime('now'))"));
    otherDocument.addBindValue(otherDocumentId);
    QVERIFY(otherDocument.exec());
    QSqlQuery otherPage(database);
    otherPage.prepare(QStringLiteral(
        "INSERT INTO pages(id, document_id, page_number, label, width_pdf_points, height_pdf_points, created_at, updated_at) "
        "VALUES(?, ?, 0, 'A102', 612, 792, datetime('now'), datetime('now'))"));
    otherPage.addBindValue(otherPageId);
    otherPage.addBindValue(otherDocumentId);
    QVERIFY(otherPage.exec());
    QVERIFY2(session->indexPageText(otherDocumentId,
                                    otherPageId,
                                    QStringLiteral("Acoustic wood panel ceiling specification in another document"),
                                    &error),
             qPrintable(error));
    const RedbeamQueryResult scopedSearch = session->queries()->execute(
        {RedbeamQueryType::SearchProject,
         {{QStringLiteral("text"), QStringLiteral("acoustic AND panel")},
          {QStringLiteral("documentId"), documentId}}});
    QVERIFY2(scopedSearch.ok, qPrintable(scopedSearch.errorMessage));
    QCOMPARE(scopedSearch.data.value(QStringLiteral("matches")).toArray().size(), 1);
    QCOMPARE(scopedSearch.data.value(QStringLiteral("matches")).toArray().at(0).toObject().value(QStringLiteral("documentId")).toString(), documentId);

    summary = session->queries()->execute({RedbeamQueryType::ProjectSummary, {}});
    QCOMPARE(summary.data.value(QStringLiteral("nativeTextPageCount")).toInt(), 2);
    QCOMPARE(summary.data.value(QStringLiteral("ocrCandidatePageCount")).toInt(), 0);
    QCOMPARE(summary.data.value(QStringLiteral("ocrRecommended")).toBool(), false);

    const RedbeamCommandResult task = session->commands()->execute(
        {RedbeamCommandType::CreateTask,
         {{QStringLiteral("title"), QStringLiteral("Evaluate panel takeoff")}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY(task.ok);
    const QString taskId = task.data.value(QStringLiteral("entityId")).toString();
    QCOMPARE(session->agents()->recordEvaluation(taskId,
                                                 QStringLiteral("accepted"),
                                                 {{QStringLiteral("changeSetId"), QStringLiteral("not-stored")}},
                                                 false,
                                                 &error),
             QString());
    QVERIFY(!session->agents()->recordEvaluation(taskId,
                                                 QStringLiteral("accepted"),
                                                 {{QStringLiteral("changeSetId"), QStringLiteral("stored")}},
                                                 true,
                                                 &error).isEmpty());
    QSqlQuery evaluation(QSqlDatabase::database(session->store()->databaseConnectionName()));
    QVERIFY(evaluation.exec(QStringLiteral("SELECT COUNT(*), MIN(opted_in) FROM evaluation_events")));
    QVERIFY(evaluation.next());
    QCOMPARE(evaluation.value(0).toInt(), 1);
    QCOMPARE(evaluation.value(1).toInt(), 1);
}

void RedbeamProjectSessionTest::legacyImportReportsAreIdempotentAndReviewable()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    QString documentId;
    QString pageId;
    seedDocumentAndPage(session.get(), &documentId, &pageId);
    QString error;
    const QJsonObject details{{QStringLiteral("summary"), QStringLiteral("Project calibration differs from embedded v3.")},
                              {QStringLiteral("pageId"), pageId}};
    const QString first = session->recordLegacyImportReport(documentId,
                                                            QStringLiteral("embedded-v3-calibration"),
                                                            QStringLiteral("sha256-fixture"),
                                                            QStringLiteral("conflict"),
                                                            details,
                                                            &error);
    QVERIFY2(!first.isEmpty(), qPrintable(error));
    QCOMPARE(session->recordLegacyImportReport(documentId,
                                               QStringLiteral("embedded-v3-calibration"),
                                               QStringLiteral("sha256-fixture"),
                                               QStringLiteral("conflict"),
                                               details,
                                               &error),
             first);
    const RedbeamQueryResult reports = session->queries()->execute(
        {RedbeamQueryType::LegacyImports, {{QStringLiteral("unresolvedOnly"), true}}});
    QVERIFY2(reports.ok, qPrintable(reports.errorMessage));
    const QJsonArray imports = reports.data.value(QStringLiteral("legacyImports")).toArray();
    QCOMPARE(imports.size(), 1);
    QCOMPARE(imports.at(0).toObject().value(QStringLiteral("state")).toString(), QStringLiteral("conflict"));
    QCOMPARE(imports.at(0).toObject().value(QStringLiteral("details")).toObject(), details);
}

void RedbeamProjectSessionTest::sidecarCommandsNeverModifySourcePdf()
{
    QTemporaryDir directory;
    QFile source(directory.filePath(QStringLiteral("A101.pdf")));
    QVERIFY(source.open(QIODevice::WriteOnly));
    const QByteArray original("%PDF-1.7\n% REDBEAM source immutability fixture\n");
    QCOMPARE(source.write(original), original.size());
    source.close();
    const QByteArray before = QCryptographicHash::hash(original, QCryptographicHash::Sha256);

    auto session = openSession(directory);
    const RedbeamCatalogResult catalog = session->store()->reconcileDocuments();
    QVERIFY2(catalog.ok, qPrintable(catalog.error));
    QString documentId;
    for (const RedbeamDocumentRecord &record : session->store()->documents()) {
        if (record.relativePath == QLatin1String("A101.pdf")) documentId = record.id;
    }
    QVERIFY(!documentId.isEmpty());
    QHash<int, QString> pages;
    QVERIFY(session->synchronizeDocumentPages(documentId, {{0, QStringLiteral("A101"), 612, 792, 0, true}}, &pages));
    QVERIFY(!pages.value(0).isEmpty());
    const RedbeamCommandResult scope = createPanelScope(session.get(), 24.0);
    QVERIFY(scope.ok);
    const RedbeamCommandResult markup = session->commands()->execute(
        {RedbeamCommandType::CreateMarkup,
         {{QStringLiteral("documentId"), documentId},
          {QStringLiteral("pageId"), pages.value(0)},
          {QStringLiteral("scopeId"), scope.data.value(QStringLiteral("entityId")).toString()},
          {QStringLiteral("kind"), QStringLiteral("area")},
          {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("space"), QStringLiteral("normalized")}, {QStringLiteral("rect"), QJsonArray{0.1, 0.1, 0.2, 0.2}}}}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(markup.ok, qPrintable(markup.errorMessage));

    QVERIFY(source.open(QIODevice::ReadOnly));
    const QByteArray afterBytes = source.readAll();
    source.close();
    QCOMPARE(QCryptographicHash::hash(afterBytes, QCryptographicHash::Sha256), before);
    QCOMPARE(afterBytes, original);
}

void RedbeamProjectSessionTest::interruptedWorkRecoversOnOpen()
{
    QTemporaryDir directory;
    QString turnId;
    QString jobId;
    QString artifactId;
    {
        auto session = openSession(directory);
        const RedbeamCommandResult task = session->commands()->execute(
            {RedbeamCommandType::CreateTask,
             {{QStringLiteral("title"), QStringLiteral("Interrupted workflow")}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("test-user"),
             {}});
        QVERIFY(task.ok);
        turnId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(!session->agents()->beginTurn(turnId,
                                              task.data.value(QStringLiteral("entityId")).toString(),
                                              QStringLiteral("codex"),
                                              QStringLiteral("test-model"),
                                              {{QStringLiteral("prompt"), QStringLiteral("Continue")}}).isEmpty());
        QVERIFY(session->agents()->markStarted(turnId, QStringLiteral("provider-running")));
        jobId = session->jobs()->create(QStringLiteral("index_project"), {});
        QVERIFY(!jobId.isEmpty());
        QVERIFY(session->jobs()->update(jobId, QStringLiteral("running"), 0.4, {}));
        const RedbeamCommandResult artifact = session->commands()->execute(
            {RedbeamCommandType::GenerateArtifact,
             {{QStringLiteral("title"), QStringLiteral("Pending report")},
              {QStringLiteral("artifactType"), QStringLiteral("quantity_report")},
              {QStringLiteral("initialState"), QStringLiteral("accepted_pending_save")}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("test-user"),
             {}});
        QVERIFY(artifact.ok);
        artifactId = artifact.data.value(QStringLiteral("entityId")).toString();
        QSqlQuery exportInsert(QSqlDatabase::database(session->store()->databaseConnectionName()));
        exportInsert.prepare(QStringLiteral("INSERT INTO artifact_exports(id, artifact_id, destination_path, state, created_at) VALUES(?, ?, 'report.pdf', 'writing', datetime('now'))"));
        exportInsert.addBindValue(QUuid::createUuid().toString(QUuid::WithoutBraces));
        exportInsert.addBindValue(artifactId);
        QVERIFY(exportInsert.exec());
    }

    auto recovered = openSession(directory);
    QSqlQuery query(QSqlDatabase::database(recovered->store()->databaseConnectionName()));
    query.prepare(QStringLiteral("SELECT state FROM jobs WHERE id=?"));
    query.addBindValue(jobId);
    QVERIFY(query.exec() && query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("interrupted"));
    query.prepare(QStringLiteral("SELECT state FROM agent_turns WHERE id=?"));
    query.addBindValue(turnId);
    QVERIFY(query.exec() && query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("interrupted"));
    query.prepare(QStringLiteral("SELECT state FROM artifacts WHERE id=?"));
    query.addBindValue(artifactId);
    QVERIFY(query.exec() && query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("accepted_pending_save"));
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM activity WHERE event_type='recovery.interrupted_work'")) && query.next());
    QCOMPARE(query.value(0).toInt(), 1);
}

void RedbeamProjectSessionTest::cloudSnapshotConflictOpensRecoveryReadOnly()
{
    QTemporaryDir directory;
    const QString localState = directory.filePath(QStringLiteral("local-state"));
    QDir().mkpath(localState);
    RedbeamProjectOpenOptions options;
    options.forcedStorageMode = RedbeamProjectStorageMode::CloudSafe;
    options.localAppDataRoot = localState;
    QString portablePath;
    {
        auto session = std::make_unique<RedbeamProjectSession>();
        QString error;
        QVERIFY2(session->open(directory.path(), options, &error), qPrintable(error));
        portablePath = session->store()->portableDatabasePath();
        QVERIFY(QFileInfo::exists(portablePath));
    }
    QFile competing(portablePath);
    QVERIFY(competing.open(QIODevice::Append));
    QCOMPARE(competing.write("competing-snapshot", 18), qint64(18));
    competing.close();

    auto recovered = std::make_unique<RedbeamProjectSession>();
    QString error;
    QVERIFY2(recovered->open(directory.path(), options, &error), qPrintable(error));
    QVERIFY(recovered->store()->isRecoveryReadOnly());
    QCOMPARE(recovered->store()->recoveryDetails().value(QStringLiteral("reason")).toString(), QStringLiteral("portable_snapshot_conflict"));
    const RedbeamCommandResult mutation = recovered->commands()->execute(
        {RedbeamCommandType::CreateTask,
         {{QStringLiteral("title"), QStringLiteral("Must not be written")}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY(!mutation.ok);
    QCOMPARE(mutation.errorCode, QStringLiteral("RB_PROJECT_RECOVERY_READ_ONLY"));
    const RedbeamQueryResult summary = recovered->queries()->execute({RedbeamQueryType::ProjectSummary, {}});
    QVERIFY(summary.ok);
}

void RedbeamProjectSessionTest::pinnedContextAndReplacementReviewRemainTraceable()
{
    QTemporaryDir directory;
    auto session = openSession(directory);
    QString documentId;
    QString pageId;
    seedDocumentAndPage(session.get(), &documentId, &pageId);
    const RedbeamCommandResult task = session->commands()->execute(
        {RedbeamCommandType::CreateTask,
         {{QStringLiteral("title"), QStringLiteral("Review A101 note")}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY(task.ok);
    const QString taskId = task.data.value(QStringLiteral("entityId")).toString();
    const RedbeamCommandResult message = session->commands()->execute(
        {RedbeamCommandType::SubmitTaskMessage,
         {{QStringLiteral("taskId"), taskId},
          {QStringLiteral("role"), QStringLiteral("user")},
          {QStringLiteral("content"), QJsonObject{{QStringLiteral("text"), QStringLiteral("Check this page")}}},
          {QStringLiteral("contextReferences"),
           QJsonArray{QJsonObject{{QStringLiteral("documentId"), documentId},
                                  {QStringLiteral("pageId"), pageId},
                                  {QStringLiteral("contentFingerprint"), QStringLiteral("sha256-fixture")},
                                  {QStringLiteral("label"), QStringLiteral("A101, page 1")}}}}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(message.ok, qPrintable(message.errorMessage));
    const RedbeamQueryResult conversation = session->queries()->execute({RedbeamQueryType::Task, {{QStringLiteral("taskId"), taskId}}});
    const QJsonObject storedMessage = conversation.data.value(QStringLiteral("task")).toObject().value(QStringLiteral("messages")).toArray().at(0).toObject();
    QCOMPARE(storedMessage.value(QStringLiteral("contextReferences")).toArray().size(), 1);
    QCOMPARE(storedMessage.value(QStringLiteral("contextReferences")).toArray().at(0).toObject().value(QStringLiteral("pageId")).toString(), pageId);

    auto proposeMarkup = [&](double x) {
        return session->commands()->execute(
            {RedbeamCommandType::CreateMarkup,
             {{QStringLiteral("taskId"), taskId},
              {QStringLiteral("documentId"), documentId},
              {QStringLiteral("pageId"), pageId},
              {QStringLiteral("kind"), QStringLiteral("area")},
              {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("space"), QStringLiteral("normalized")}, {QStringLiteral("rect"), QJsonArray{x, 0.1, 0.2, 0.2}}}}},
             RedbeamCommandOrigin::Agent,
             QStringLiteral("codex"),
             {}});
    };
    const RedbeamCommandResult original = proposeMarkup(0.1);
    const RedbeamCommandResult replacement = proposeMarkup(0.3);
    QVERIFY(original.ok && replacement.ok);
    const RedbeamCommandResult revised = session->commands()->execute(
        {RedbeamCommandType::ReviseChangeSet,
         {{QStringLiteral("changeSetId"), original.changeSetId}, {QStringLiteral("replacementChangeSetId"), replacement.changeSetId}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("test-user"),
         {}});
    QVERIFY2(revised.ok, qPrintable(revised.errorMessage));
    const RedbeamQueryResult reviews = session->queries()->execute({RedbeamQueryType::Reviews, {}});
    QString originalState;
    QString replacementState;
    QString revisionOf;
    QJsonObject target;
    for (const QJsonValue &value : reviews.data.value(QStringLiteral("reviews")).toArray()) {
        const QJsonObject review = value.toObject();
        if (review.value(QStringLiteral("id")).toString() == original.changeSetId) originalState = review.value(QStringLiteral("state")).toString();
        if (review.value(QStringLiteral("id")).toString() == replacement.changeSetId) {
            replacementState = review.value(QStringLiteral("state")).toString();
            revisionOf = review.value(QStringLiteral("revisionOfId")).toString();
            target = review.value(QStringLiteral("items")).toArray().at(0).toObject().value(QStringLiteral("canvasTarget")).toObject();
        }
    }
    QCOMPARE(originalState, QStringLiteral("revised"));
    QCOMPARE(replacementState, QStringLiteral("proposed"));
    QCOMPARE(revisionOf, original.changeSetId);
    QCOMPARE(target.value(QStringLiteral("documentId")).toString(), documentId);
    QCOMPARE(target.value(QStringLiteral("pageId")).toString(), pageId);
}

QTEST_MAIN(RedbeamProjectSessionTest)
#include "redbeamprojectsessiontest.moc"
