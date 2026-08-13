/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamprojectservice.h"

#include "redbeamprojectsession.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace
{
QString compactJson(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QSqlDatabase sessionDatabase(RedbeamProjectSession *session)
{
    if (!session || !session->store() || !session->store()->isOpen()) {
        return {};
    }
    return QSqlDatabase::database(session->store()->databaseConnectionName());
}
}

RedbeamCommandBus::RedbeamCommandBus(RedbeamProjectSession *session)
    : QObject(session)
    , m_session(session)
{
}

RedbeamCommandResult RedbeamCommandBus::execute(const RedbeamCommand &command)
{
    if (!m_session) {
        return {false, QStringLiteral("RB_SESSION_UNAVAILABLE"), QStringLiteral("The project session is unavailable.")};
    }
    RedbeamCommandResult result = m_session->executeCommand(command);
    if (result.ok) {
        const QString entityType = result.data.value(QStringLiteral("entityType")).toString();
        const QString entityId = result.data.value(QStringLiteral("entityId")).toString();
        Q_EMIT commandCommitted(result.activityId, entityType, entityId);
    }
    return result;
}

RedbeamQueryService::RedbeamQueryService(RedbeamProjectSession *session)
    : QObject(session)
    , m_session(session)
{
}

RedbeamQueryResult RedbeamQueryService::execute(const RedbeamQuery &query) const
{
    if (!m_session) {
        return {false, QStringLiteral("RB_SESSION_UNAVAILABLE"), QStringLiteral("The project session is unavailable.")};
    }
    return m_session->executeQuery(query);
}

RedbeamActivityService::RedbeamActivityService(RedbeamProjectSession *session)
    : QObject(session)
    , m_session(session)
{
}

QString RedbeamActivityService::append(const QString &eventType,
                                       const QString &entityType,
                                       const QString &entityId,
                                       RedbeamCommandOrigin origin,
                                       const QString &actorId,
                                       const QJsonObject &details,
                                       QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return {};
    }

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
        "INSERT INTO activity(id, event_type, entity_type, entity_id, origin, actor_id, details_json, created_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(id);
    query.addBindValue(eventType);
    query.addBindValue(entityType);
    query.addBindValue(entityId);
    query.addBindValue(redbeamCommandOriginName(origin));
    query.addBindValue(actorId);
    query.addBindValue(compactJson(details));
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    if (!query.exec()) {
        if (error) {
            *error = query.lastError().text();
        }
        return {};
    }
    return id;
}

RedbeamJobManager::RedbeamJobManager(RedbeamProjectSession *session)
    : QObject(session)
    , m_session(session)
{
}

QString RedbeamJobManager::create(const QString &kind, const QJsonObject &input, QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen() || kind.trimmed().isEmpty()) {
        if (error) {
            *error = QStringLiteral("A project database and job kind are required.");
        }
        return {};
    }

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
        "INSERT INTO jobs(id, kind, state, progress, input_json, result_json, created_at, updated_at) VALUES(?, ?, 'queued', 0, ?, '{}', ?, ?)"));
    query.addBindValue(id);
    query.addBindValue(kind.trimmed());
    query.addBindValue(compactJson(input));
    query.addBindValue(now);
    query.addBindValue(now);
    if (!query.exec()) {
        if (error) {
            *error = query.lastError().text();
        }
        return {};
    }
    Q_EMIT jobChanged(id, QStringLiteral("queued"), 0.0);
    return id;
}

bool RedbeamJobManager::update(const QString &jobId, const QString &state, double progress, const QJsonObject &result, QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return false;
    }

    const double boundedProgress = qBound(0.0, progress, 1.0);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("UPDATE jobs SET state=?, progress=?, result_json=?, updated_at=? WHERE id=?"));
    query.addBindValue(state);
    query.addBindValue(boundedProgress);
    query.addBindValue(compactJson(result));
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.addBindValue(jobId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        if (error) {
            *error = query.lastError().text().isEmpty() ? QStringLiteral("The job does not exist.") : query.lastError().text();
        }
        return false;
    }
    Q_EMIT jobChanged(jobId, state, boundedProgress);
    return true;
}

bool RedbeamJobManager::requestCancellation(const QString &jobId, QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return false;
    }

    QSqlQuery query(database);
    query.prepare(QStringLiteral("UPDATE jobs SET cancellation_requested=1, updated_at=? WHERE id=? AND state NOT IN ('completed', 'failed', 'cancelled')"));
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.addBindValue(jobId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        if (error) {
            *error = QStringLiteral("The job cannot be cancelled.");
        }
        return false;
    }
    Q_EMIT jobChanged(jobId, QStringLiteral("cancellation_requested"), 0.0);
    return true;
}

bool RedbeamJobManager::cancellationRequested(const QString &jobId) const
{
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen() || jobId.isEmpty()) {
        return false;
    }
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT cancellation_requested FROM jobs WHERE id=?"));
    query.addBindValue(jobId);
    return query.exec() && query.next() && query.value(0).toBool();
}

RedbeamAgentActivityService::RedbeamAgentActivityService(RedbeamProjectSession *session)
    : QObject(session)
    , m_session(session)
{
}

QString RedbeamAgentActivityService::beginTurn(const QString &turnId,
                                               const QString &taskId,
                                               const QString &provider,
                                               const QString &model,
                                               const QJsonObject &input,
                                               QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen() || turnId.isEmpty() || taskId.isEmpty() || provider.isEmpty()) {
        if (error) *error = QStringLiteral("An open project, turn, task, and provider are required.");
        return {};
    }
    if (!database.transaction()) {
        if (error) *error = database.lastError().text();
        return {};
    }
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QString threadId;
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT id FROM agent_threads WHERE task_id=? AND provider=? AND state='active' ORDER BY updated_at DESC LIMIT 1"));
    query.addBindValue(taskId);
    query.addBindValue(provider);
    if (query.exec() && query.next()) threadId = query.value(0).toString();
    if (threadId.isEmpty()) {
        threadId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        query.prepare(QStringLiteral("INSERT INTO agent_threads(id, task_id, provider, model, state, created_at, updated_at) VALUES(?, ?, ?, ?, 'active', ?, ?)"));
        query.addBindValue(threadId);
        query.addBindValue(taskId);
        query.addBindValue(provider);
        query.addBindValue(model);
        query.addBindValue(now);
        query.addBindValue(now);
        if (!query.exec()) {
            database.rollback();
            if (error) *error = query.lastError().text();
            return {};
        }
    } else {
        query.prepare(QStringLiteral("UPDATE agent_threads SET model=?, updated_at=? WHERE id=?"));
        query.addBindValue(model);
        query.addBindValue(now);
        query.addBindValue(threadId);
        if (!query.exec()) {
            database.rollback();
            if (error) *error = query.lastError().text();
            return {};
        }
    }
    query.prepare(QStringLiteral("INSERT INTO agent_turns(id, agent_thread_id, state, input_json, started_at) VALUES(?, ?, 'queued', ?, ?)"));
    query.addBindValue(turnId);
    query.addBindValue(threadId);
    query.addBindValue(compactJson(input));
    query.addBindValue(now);
    if (!query.exec() || !database.commit()) {
        database.rollback();
        if (error) *error = query.lastError().text().isEmpty() ? database.lastError().text() : query.lastError().text();
        return {};
    }
    return turnId;
}

bool RedbeamAgentActivityService::markStarted(const QString &turnId, const QString &providerTurnId, QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("UPDATE agent_turns SET state='running', provider_turn_id=? WHERE id=?"));
    query.addBindValue(providerTurnId);
    query.addBindValue(turnId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        if (error) *error = query.lastError().text().isEmpty() ? QStringLiteral("The agent turn does not exist.") : query.lastError().text();
        return false;
    }
    return true;
}

QString RedbeamAgentActivityService::recordToolCall(const QString &turnId,
                                                    const QString &toolName,
                                                    const QJsonObject &input,
                                                    const QJsonObject &output,
                                                    bool succeeded,
                                                    QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("INSERT INTO agent_tool_calls(id, agent_turn_id, tool_name, input_json, output_json, state, started_at, completed_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(id);
    query.addBindValue(turnId);
    query.addBindValue(toolName);
    query.addBindValue(compactJson(input));
    query.addBindValue(compactJson(output));
    query.addBindValue(succeeded ? QStringLiteral("completed") : QStringLiteral("failed"));
    query.addBindValue(now);
    query.addBindValue(now);
    if (!query.exec()) {
        if (error) *error = query.lastError().text();
        return {};
    }
    return id;
}

bool RedbeamAgentActivityService::finishTurn(const QString &turnId,
                                             const QString &state,
                                             const QJsonObject &output,
                                             const QJsonObject &usage,
                                             const QJsonObject &errorDetails,
                                             QString *error)
{
    QSqlDatabase database = sessionDatabase(m_session);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("UPDATE agent_turns SET state=?, output_json=?, usage_json=?, error_json=?, completed_at=? WHERE id=?"));
    query.addBindValue(state);
    query.addBindValue(compactJson(output));
    query.addBindValue(compactJson(usage));
    query.addBindValue(compactJson(errorDetails));
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.addBindValue(turnId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        if (error) *error = query.lastError().text().isEmpty() ? QStringLiteral("The agent turn does not exist.") : query.lastError().text();
        return false;
    }
    return true;
}

QString RedbeamAgentActivityService::recordEvaluation(const QString &taskId,
                                                       const QString &eventType,
                                                       const QJsonObject &payload,
                                                       bool optedIn,
                                                       QString *error)
{
    if (!optedIn) {
        return {};
    }
    QSqlDatabase database = sessionDatabase(m_session);
    if (!database.isValid() || !database.isOpen() || taskId.isEmpty() || eventType.isEmpty()) {
        if (error) *error = QStringLiteral("An open project, task, and evaluation event type are required.");
        return {};
    }

    QString turnId;
    QSqlQuery latestTurn(database);
    latestTurn.prepare(QStringLiteral(
        "SELECT t.id FROM agent_turns t JOIN agent_threads th ON th.id=t.agent_thread_id "
        "WHERE th.task_id=? ORDER BY t.started_at DESC LIMIT 1"));
    latestTurn.addBindValue(taskId);
    if (latestTurn.exec() && latestTurn.next()) turnId = latestTurn.value(0).toString();

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery insert(database);
    insert.prepare(QStringLiteral(
        "INSERT INTO evaluation_events(id, task_id, agent_turn_id, event_type, payload_json, opted_in, created_at) "
        "VALUES(?, ?, ?, ?, ?, 1, ?)"));
    insert.addBindValue(id);
    insert.addBindValue(taskId);
    insert.addBindValue(turnId.isEmpty() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(turnId));
    insert.addBindValue(eventType);
    insert.addBindValue(compactJson(payload));
    insert.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    if (!insert.exec()) {
        if (error) *error = insert.lastError().text();
        return {};
    }
    return id;
}

QString redbeamCommandOriginName(RedbeamCommandOrigin origin)
{
    switch (origin) {
    case RedbeamCommandOrigin::Manual:
        return QStringLiteral("manual");
    case RedbeamCommandOrigin::Agent:
        return QStringLiteral("agent");
    case RedbeamCommandOrigin::Mcp:
        return QStringLiteral("mcp");
    case RedbeamCommandOrigin::Import:
        return QStringLiteral("import");
    case RedbeamCommandOrigin::System:
        return QStringLiteral("system");
    }
    return QStringLiteral("unknown");
}

QString redbeamCommandTypeName(RedbeamCommandType type)
{
    switch (type) {
    case RedbeamCommandType::CreateEstimate: return QStringLiteral("create_estimate");
    case RedbeamCommandType::CopyEstimate: return QStringLiteral("copy_estimate");
    case RedbeamCommandType::CreateScope: return QStringLiteral("create_scope");
    case RedbeamCommandType::UpdateScopeSpecifications: return QStringLiteral("update_scope_specifications");
    case RedbeamCommandType::ArchiveScope: return QStringLiteral("archive_scope");
    case RedbeamCommandType::SetPageCalibration: return QStringLiteral("set_page_calibration");
    case RedbeamCommandType::CreateMarkup: return QStringLiteral("create_markup");
    case RedbeamCommandType::UpdateMarkup: return QStringLiteral("update_markup");
    case RedbeamCommandType::AssignMarkup: return QStringLiteral("assign_markup");
    case RedbeamCommandType::DeleteMarkup: return QStringLiteral("delete_markup");
    case RedbeamCommandType::RestoreMarkup: return QStringLiteral("restore_markup");
    case RedbeamCommandType::RunScopeCalculation: return QStringLiteral("run_scope_calculation");
    case RedbeamCommandType::FreezeLayout: return QStringLiteral("freeze_layout");
    case RedbeamCommandType::CreateTask: return QStringLiteral("create_task");
    case RedbeamCommandType::SubmitTaskMessage: return QStringLiteral("submit_task_message");
    case RedbeamCommandType::ProposeChangeSet: return QStringLiteral("propose_change_set");
    case RedbeamCommandType::AcceptChangeSet: return QStringLiteral("accept_change_set");
    case RedbeamCommandType::RejectChangeSet: return QStringLiteral("reject_change_set");
    case RedbeamCommandType::ReviseChangeSet: return QStringLiteral("revise_change_set");
    case RedbeamCommandType::GenerateArtifact: return QStringLiteral("generate_artifact");
    case RedbeamCommandType::ExportArtifact: return QStringLiteral("export_artifact");
    }
    return QStringLiteral("unknown");
}
