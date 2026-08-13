/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPROJECTSERVICE_H
#define REDBEAMPROJECTSERVICE_H

#include <QJsonObject>
#include <QObject>
#include <QString>

#include "redbeamprojectexport.h"

class RedbeamProjectSession;

enum class RedbeamCommandOrigin {
    Manual,
    Agent,
    Mcp,
    Import,
    System,
};

enum class RedbeamCommandType {
    CreateEstimate,
    CopyEstimate,
    CreateScope,
    UpdateScopeSpecifications,
    ArchiveScope,
    SetPageCalibration,
    CreateMarkup,
    UpdateMarkup,
    AssignMarkup,
    DeleteMarkup,
    RestoreMarkup,
    RunScopeCalculation,
    FreezeLayout,
    CreateTask,
    SubmitTaskMessage,
    ProposeChangeSet,
    AcceptChangeSet,
    RejectChangeSet,
    ReviseChangeSet,
    GenerateArtifact,
    ExportArtifact,
};

struct RedbeamCommand {
    RedbeamCommandType type = RedbeamCommandType::CreateScope;
    QJsonObject payload;
    RedbeamCommandOrigin origin = RedbeamCommandOrigin::Manual;
    QString actorId;
    QString idempotencyKey;
};

struct RedbeamCommandResult {
    bool ok = false;
    QString errorCode;
    QString errorMessage;
    QString activityId;
    QString changeSetId;
    QJsonObject data;
};

enum class RedbeamQueryType {
    ProjectSummary,
    Estimates,
    Estimate,
    Documents,
    DocumentNavigation,
    SearchProject,
    Scopes,
    ScopeWorkspace,
    PageMarkupProjection,
    CalculationResult,
    Tasks,
    Task,
    Reviews,
    Artifacts,
    LegacyImports,
    Activity,
    JobStatus,
};

struct RedbeamQuery {
    RedbeamQueryType type = RedbeamQueryType::ProjectSummary;
    QJsonObject parameters;
};

struct RedbeamQueryResult {
    bool ok = false;
    QString errorCode;
    QString errorMessage;
    QJsonObject data;
};

class REDBEAMPROJECT_EXPORT RedbeamCommandBus : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamCommandBus(RedbeamProjectSession *session);
    RedbeamCommandResult execute(const RedbeamCommand &command);

Q_SIGNALS:
    void commandCommitted(const QString &activityId, const QString &entityType, const QString &entityId);

private:
    RedbeamProjectSession *m_session = nullptr;
};

class REDBEAMPROJECT_EXPORT RedbeamQueryService : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamQueryService(RedbeamProjectSession *session);
    RedbeamQueryResult execute(const RedbeamQuery &query) const;

private:
    RedbeamProjectSession *m_session = nullptr;
};

class REDBEAMPROJECT_EXPORT RedbeamActivityService : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamActivityService(RedbeamProjectSession *session);
    QString append(const QString &eventType,
                   const QString &entityType,
                   const QString &entityId,
                   RedbeamCommandOrigin origin,
                   const QString &actorId,
                   const QJsonObject &details,
                   QString *error = nullptr);

private:
    RedbeamProjectSession *m_session = nullptr;
};

class REDBEAMPROJECT_EXPORT RedbeamJobManager : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamJobManager(RedbeamProjectSession *session);
    QString create(const QString &kind, const QJsonObject &input, QString *error = nullptr);
    bool update(const QString &jobId, const QString &state, double progress, const QJsonObject &result, QString *error = nullptr);
    bool requestCancellation(const QString &jobId, QString *error = nullptr);
    /// True when a durable cancellation request is pending for the job.
    /// Cooperative workers poll this between work units.
    bool cancellationRequested(const QString &jobId) const;

Q_SIGNALS:
    void jobChanged(const QString &jobId, const QString &state, double progress);

private:
    RedbeamProjectSession *m_session = nullptr;
};

class REDBEAMPROJECT_EXPORT RedbeamAgentActivityService : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamAgentActivityService(RedbeamProjectSession *session);
    QString beginTurn(const QString &turnId,
                      const QString &taskId,
                      const QString &provider,
                      const QString &model,
                      const QJsonObject &input,
                      QString *error = nullptr);
    bool markStarted(const QString &turnId, const QString &providerTurnId, QString *error = nullptr);
    QString recordToolCall(const QString &turnId,
                           const QString &toolName,
                           const QJsonObject &input,
                           const QJsonObject &output,
                           bool succeeded,
                           QString *error = nullptr);
    bool finishTurn(const QString &turnId,
                    const QString &state,
                    const QJsonObject &output,
                    const QJsonObject &usage,
                    const QJsonObject &errorDetails,
                    QString *error = nullptr);
    QString recordEvaluation(const QString &taskId,
                             const QString &eventType,
                             const QJsonObject &payload,
                             bool optedIn,
                             QString *error = nullptr);

private:
    RedbeamProjectSession *m_session = nullptr;
};

REDBEAMPROJECT_EXPORT QString redbeamCommandTypeName(RedbeamCommandType type);
REDBEAMPROJECT_EXPORT QString redbeamCommandOriginName(RedbeamCommandOrigin origin);

Q_DECLARE_METATYPE(RedbeamCommand)
Q_DECLARE_METATYPE(RedbeamCommandResult)
Q_DECLARE_METATYPE(RedbeamQuery)
Q_DECLARE_METATYPE(RedbeamQueryResult)

#endif
