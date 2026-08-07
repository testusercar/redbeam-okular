/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamprovider.h"

#include "redbeamprojectsession.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <QUrl>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#endif

namespace
{
QString localId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString credentialTarget(const QString &provider)
{
    return QStringLiteral("REDBEAM/Provider/%1").arg(provider);
}

bool writeCredential(const QString &provider, const QString &secret)
{
#ifdef Q_OS_WIN
    const QString target = credentialTarget(provider);
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(target.utf16()));
    credential.CredentialBlobSize = static_cast<DWORD>(secret.size() * sizeof(wchar_t));
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<ushort *>(secret.utf16()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = const_cast<wchar_t *>(L"REDBEAM");
    return CredWriteW(&credential, 0) == TRUE;
#else
    Q_UNUSED(provider)
    Q_UNUSED(secret)
    return false;
#endif
}

QString readCredential(const QString &provider)
{
#ifdef Q_OS_WIN
    PCREDENTIALW credential = nullptr;
    const QString target = credentialTarget(provider);
    if (!CredReadW(reinterpret_cast<LPCWSTR>(target.utf16()), CRED_TYPE_GENERIC, 0, &credential) || !credential) {
        return {};
    }
    const QString secret = QString::fromUtf16(reinterpret_cast<const char16_t *>(credential->CredentialBlob),
                                              static_cast<qsizetype>(credential->CredentialBlobSize / sizeof(char16_t)));
    CredFree(credential);
    return secret;
#else
    Q_UNUSED(provider)
    return {};
#endif
}

bool deleteCredential(const QString &provider)
{
#ifdef Q_OS_WIN
    const QString target = credentialTarget(provider);
    const bool deleted = CredDeleteW(reinterpret_cast<LPCWSTR>(target.utf16()), CRED_TYPE_GENERIC, 0) == TRUE;
    return deleted || GetLastError() == ERROR_NOT_FOUND;
#else
    Q_UNUSED(provider)
    return true;
#endif
}

bool commandType(const QString &name, RedbeamCommandType *type)
{
    static const QHash<QString, RedbeamCommandType> values{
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
        {QStringLiteral("generate_artifact"), RedbeamCommandType::GenerateArtifact},
    };
    const auto iterator = values.constFind(name.trimmed().toLower());
    if (iterator == values.constEnd()) return false;
    if (type) *type = iterator.value();
    return true;
}

bool queryType(const QString &name, RedbeamQueryType *type)
{
    static const QHash<QString, RedbeamQueryType> values{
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
    const auto iterator = values.constFind(name.trimmed().toLower());
    if (iterator == values.constEnd()) return false;
    if (type) *type = iterator.value();
    return true;
}

QJsonObject executeAgentTool(RedbeamProjectSession *session, const QString &toolName, const QJsonObject &arguments)
{
    if (!session) return {{QStringLiteral("ok"), false}, {QStringLiteral("errorCode"), QStringLiteral("RB_PROJECT_NOT_OPEN")}};
    if (toolName == QLatin1String("redbeam_query")) {
        RedbeamQueryType type;
        if (!queryType(arguments.value(QStringLiteral("query")).toString(), &type)) {
            return {{QStringLiteral("ok"), false}, {QStringLiteral("errorCode"), QStringLiteral("RB_QUERY_UNSUPPORTED")}};
        }
        const RedbeamQueryResult result = session->queries()->execute({type, arguments.value(QStringLiteral("parameters")).toObject()});
        return {{QStringLiteral("ok"), result.ok},
                {QStringLiteral("errorCode"), result.errorCode},
                {QStringLiteral("errorMessage"), result.errorMessage},
                {QStringLiteral("data"), result.data}};
    }
    if (toolName == QLatin1String("redbeam_propose_command")) {
        RedbeamCommandType type;
        if (!commandType(arguments.value(QStringLiteral("command")).toString(), &type)) {
            return {{QStringLiteral("ok"), false}, {QStringLiteral("errorCode"), QStringLiteral("RB_COMMAND_UNSUPPORTED")}};
        }
        RedbeamCommand command;
        command.type = type;
        command.payload = arguments.value(QStringLiteral("payload")).toObject();
        command.origin = RedbeamCommandOrigin::Agent;
        command.actorId = QStringLiteral("native-agent");
        command.idempotencyKey = arguments.value(QStringLiteral("idempotencyKey")).toString();
        const RedbeamCommandResult result = session->commands()->execute(command);
        return {{QStringLiteral("ok"), result.ok},
                {QStringLiteral("errorCode"), result.errorCode},
                {QStringLiteral("errorMessage"), result.errorMessage},
                {QStringLiteral("changeSetId"), result.changeSetId},
                {QStringLiteral("data"), result.data}};
    }
    return {{QStringLiteral("ok"), false}, {QStringLiteral("errorCode"), QStringLiteral("RB_TOOL_UNSUPPORTED")}};
}

QJsonArray dynamicTools()
{
    const QJsonObject querySchema{{QStringLiteral("type"), QStringLiteral("object")},
                                  {QStringLiteral("required"), QJsonArray{QStringLiteral("query")}},
                                  {QStringLiteral("properties"),
                                   QJsonObject{{QStringLiteral("query"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}},
                                               {QStringLiteral("parameters"), QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}}}}}};
    const QJsonObject commandSchema{{QStringLiteral("type"), QStringLiteral("object")},
                                    {QStringLiteral("required"), QJsonArray{QStringLiteral("command"), QStringLiteral("payload")}},
                                    {QStringLiteral("properties"),
                                     QJsonObject{{QStringLiteral("command"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}},
                                                 {QStringLiteral("payload"), QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}}},
                                                 {QStringLiteral("idempotencyKey"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}}}}};
    return QJsonArray{
        QJsonObject{{QStringLiteral("name"), QStringLiteral("redbeam_query")},
                    {QStringLiteral("description"), QStringLiteral("Read project estimates, documents, navigation, search, scopes, markups, calculations, tasks, artifacts, reviews, legacy import reports, activity, or job state through the authoritative REDBEAM query service.")},
                    {QStringLiteral("inputSchema"), querySchema}},
        QJsonObject{{QStringLiteral("name"), QStringLiteral("redbeam_propose_command")},
                    {QStringLiteral("description"), QStringLiteral("Propose a REDBEAM mutation for user review. This never directly changes accepted project state.")},
                    {QStringLiteral("inputSchema"), commandSchema}},
    };
}

QString providerInstructions()
{
    return QStringLiteral(
        "You are the native REDBEAM architectural takeoff assistant. Source PDFs are read-only. "
        "Use redbeam_query for project facts and redbeam_propose_command for every mutation. "
        "Proposed mutations require user acceptance in REDBEAM; never claim a proposal is accepted or an artifact is exported. "
        "Cite document, page, scope, and markup identifiers in conclusions. Do not write files directly.");
}

class CodexProviderAdapter final : public IProviderAdapter
{
public:
    explicit CodexProviderAdapter(QObject *parent = nullptr)
        : IProviderAdapter(parent)
        , m_process(new QProcess(this))
    {
        m_process->setProcessChannelMode(QProcess::SeparateChannels);
        connect(m_process, &QProcess::started, this, &CodexProviderAdapter::initialize);
        connect(m_process, &QProcess::readyReadStandardOutput, this, &CodexProviderAdapter::readStdout);
        connect(m_process, &QProcess::readyReadStandardError, this, [this] { m_lastStderr = QString::fromUtf8(m_process->readAllStandardError()).trimmed(); });
        connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
            m_state = RedbeamProviderAuthState::Error;
            Q_EMIT authenticationChanged(m_state, m_process->errorString());
            failQueued(QStringLiteral("RB_CODEX_PROCESS_FAILED"), m_process->errorString());
        });
        connect(m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this](int, QProcess::ExitStatus) {
            m_initialized = false;
            if (!m_stopping) {
                m_state = RedbeamProviderAuthState::Error;
                Q_EMIT authenticationChanged(m_state, m_lastStderr.isEmpty() ? QStringLiteral("Codex App Server stopped.") : m_lastStderr);
            }
        });
    }

    QString providerId() const override { return QStringLiteral("codex"); }
    RedbeamProviderAuthState authState() const override { return m_state; }

    void start() override
    {
        if (m_process->state() != QProcess::NotRunning) return;
        m_stopping = false;
        QString executable = QSettings().value(QStringLiteral("Redbeam/Providers/Codex/executable"), QStringLiteral("codex")).toString();
        const QString resolved = QStandardPaths::findExecutable(executable);
        if (!resolved.isEmpty()) executable = resolved;
        m_process->setProgram(executable);
        // App Server's stable transport is JSONL on stdio; no transport flag is
        // required. Keeping the argument list minimal also works with pinned
        // Codex versions that predate transport-selection switches.
        m_process->setArguments({QStringLiteral("app-server")});
        m_process->setProcessEnvironment(QProcessEnvironment::systemEnvironment());
        m_process->start();
        m_state = RedbeamProviderAuthState::Unknown;
        Q_EMIT authenticationChanged(m_state, QStringLiteral("Starting Codex App Server…"));
    }

    void stop() override
    {
        m_stopping = true;
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            if (!m_process->waitForFinished(1500)) m_process->kill();
        }
        m_initialized = false;
    }

    void refreshAuthentication() override
    {
        if (!m_initialized) {
            start();
            return;
        }
        sendRequest(QStringLiteral("account/read"), {{QStringLiteral("refreshToken"), true}}, QStringLiteral("account"));
    }

    void authenticate(const QString &mode, const QString &secret) override
    {
        m_pendingAuthMode = mode;
        m_pendingSecret = secret;
        if (mode == QLatin1String("apiKey") && !secret.isEmpty()) writeCredential(providerId(), secret);
        if (!m_initialized) {
            start();
            return;
        }
        sendAuthentication();
    }

    void signOut() override
    {
        deleteCredential(providerId());
        if (!m_initialized) {
            m_state = RedbeamProviderAuthState::SignedOut;
            Q_EMIT authenticationChanged(m_state, QStringLiteral("Signed out of Codex."));
            return;
        }
        sendRequest(QStringLiteral("account/logout"), {}, QStringLiteral("logout"));
    }

    void listModels() override
    {
        if (!m_initialized) {
            start();
            m_modelsPending = true;
            return;
        }
        sendRequest(QStringLiteral("model/list"), {{QStringLiteral("limit"), 100}}, QStringLiteral("models"));
    }

    QString startTurn(const RedbeamAgentTurnRequest &request) override
    {
        const QString id = request.localTurnId.isEmpty() ? localId() : request.localTurnId;
        m_turns.insert(id, request);
        m_queuedTurns.append(id);
        start();
        if (m_initialized) dispatchQueuedTurns();
        return id;
    }

    void cancelTurn(const QString &turnId) override
    {
        const QString providerTurn = m_providerTurnByLocal.value(turnId);
        const QString threadId = m_threadByLocal.value(turnId);
        if (!providerTurn.isEmpty() && !threadId.isEmpty()) {
            sendRequest(QStringLiteral("turn/interrupt"),
                        {{QStringLiteral("threadId"), threadId}, {QStringLiteral("turnId"), providerTurn}},
                        QStringLiteral("interrupt"), turnId);
        }
    }

private:
    struct Pending {
        QString kind;
        QString localTurnId;
        QString taskId;
    };

    void initialize()
    {
        sendRequest(QStringLiteral("initialize"),
                    {{QStringLiteral("clientInfo"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("redbeam")},
                                  {QStringLiteral("title"), QStringLiteral("REDBEAM")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion().isEmpty() ? QStringLiteral("0.1") : QCoreApplication::applicationVersion()}}},
                     {QStringLiteral("capabilities"), QJsonObject{{QStringLiteral("experimentalApi"), true}}}},
                    QStringLiteral("initialize"));
    }

    qint64 sendRequest(const QString &method, const QJsonObject &params, const QString &kind, const QString &turnId = QString(), const QString &taskId = QString())
    {
        const qint64 id = ++m_nextRequestId;
        m_pending.insert(id, {kind, turnId, taskId});
        writeMessage({{QStringLiteral("id"), static_cast<double>(id)}, {QStringLiteral("method"), method}, {QStringLiteral("params"), params}});
        return id;
    }

    void writeMessage(const QJsonObject &message)
    {
        if (m_process->state() != QProcess::Running) return;
        m_process->write(QJsonDocument(message).toJson(QJsonDocument::Compact));
        m_process->write("\n");
    }

    void readStdout()
    {
        m_buffer += m_process->readAllStandardOutput();
        int newline = -1;
        while ((newline = m_buffer.indexOf('\n')) >= 0) {
            const QByteArray line = m_buffer.left(newline).trimmed();
            m_buffer.remove(0, newline + 1);
            if (!line.isEmpty()) handleMessage(QJsonDocument::fromJson(line).object());
        }
    }

    void handleMessage(const QJsonObject &message)
    {
        if (message.contains(QStringLiteral("id")) && message.contains(QStringLiteral("method"))) {
            handleServerRequest(message);
            return;
        }
        if (message.contains(QStringLiteral("id"))) {
            const qint64 id = static_cast<qint64>(message.value(QStringLiteral("id")).toDouble());
            const Pending pending = m_pending.take(id);
            if (message.contains(QStringLiteral("error"))) {
                const QJsonObject error = message.value(QStringLiteral("error")).toObject();
                if (!pending.localTurnId.isEmpty()) Q_EMIT turnFailed(pending.localTurnId, QString::number(error.value(QStringLiteral("code")).toInt()), error.value(QStringLiteral("message")).toString(), true);
                else Q_EMIT authenticationChanged(RedbeamProviderAuthState::Error, error.value(QStringLiteral("message")).toString());
                return;
            }
            const QJsonObject result = message.value(QStringLiteral("result")).toObject();
            handleResponse(pending, result);
            return;
        }
        handleNotification(message.value(QStringLiteral("method")).toString(), message.value(QStringLiteral("params")).toObject());
    }

    void handleResponse(const Pending &pending, const QJsonObject &result)
    {
        if (pending.kind == QLatin1String("initialize")) {
            m_initialized = true;
            writeMessage({{QStringLiteral("method"), QStringLiteral("initialized")}});
            refreshAuthentication();
            if (!m_pendingAuthMode.isEmpty()) sendAuthentication();
            if (m_modelsPending) listModels();
            dispatchQueuedTurns();
        } else if (pending.kind == QLatin1String("account")) {
            const bool signedIn = !result.value(QStringLiteral("account")).isNull() && !result.value(QStringLiteral("account")).isUndefined();
            m_state = signedIn ? RedbeamProviderAuthState::Ready : RedbeamProviderAuthState::SignedOut;
            Q_EMIT authenticationChanged(m_state, signedIn ? QStringLiteral("Codex is signed in.") : QStringLiteral("Sign in to Codex."));
        } else if (pending.kind == QLatin1String("login")) {
            const QString url = result.value(QStringLiteral("authUrl")).toString(result.value(QStringLiteral("verificationUrl")).toString());
            const QString code = result.value(QStringLiteral("userCode")).toString();
            if (!url.isEmpty()) {
                m_state = RedbeamProviderAuthState::Authorizing;
                Q_EMIT authorizationRequired(QUrl(url), code);
                Q_EMIT authenticationChanged(m_state, QStringLiteral("Complete Codex sign-in in the browser."));
            } else {
                refreshAuthentication();
            }
        } else if (pending.kind == QLatin1String("logout")) {
            m_state = RedbeamProviderAuthState::SignedOut;
            Q_EMIT authenticationChanged(m_state, QStringLiteral("Signed out of Codex."));
        } else if (pending.kind == QLatin1String("models")) {
            m_modelsPending = false;
            Q_EMIT modelsChanged(result.value(QStringLiteral("data")).toArray());
        } else if (pending.kind == QLatin1String("thread_start")) {
            const QString threadId = result.value(QStringLiteral("thread")).toObject().value(QStringLiteral("id")).toString();
            if (threadId.isEmpty()) {
                Q_EMIT turnFailed(pending.localTurnId, QStringLiteral("RB_CODEX_THREAD_FAILED"), QStringLiteral("Codex did not return a thread identifier."), true);
                return;
            }
            m_threadByTask.insert(pending.taskId, threadId);
            m_threadByLocal.insert(pending.localTurnId, threadId);
            sendTurn(pending.localTurnId, threadId);
        } else if (pending.kind == QLatin1String("turn_start")) {
            const QString providerTurnId = result.value(QStringLiteral("turn")).toObject().value(QStringLiteral("id")).toString();
            m_providerTurnByLocal.insert(pending.localTurnId, providerTurnId);
            m_localByProviderTurn.insert(providerTurnId, pending.localTurnId);
            Q_EMIT turnStarted(pending.localTurnId, providerTurnId);
        }
    }

    void handleNotification(const QString &method, const QJsonObject &params)
    {
        if (method == QLatin1String("account/login/completed") || method == QLatin1String("account/updated")) {
            refreshAuthentication();
            return;
        }
        const QString providerTurnId = params.value(QStringLiteral("turnId")).toString(params.value(QStringLiteral("turn")).toObject().value(QStringLiteral("id")).toString());
        const QString turnId = m_localByProviderTurn.value(providerTurnId);
        if (method == QLatin1String("item/agentMessage/delta")) {
            Q_EMIT turnDelta(turnId, params.value(QStringLiteral("delta")).toString());
        } else if (method == QLatin1String("turn/completed")) {
            const QJsonObject turn = params.value(QStringLiteral("turn")).toObject();
            const QString status = turn.value(QStringLiteral("status")).toString();
            if (status == QLatin1String("completed")) Q_EMIT turnCompleted(turnId, {{QStringLiteral("providerTurnId"), providerTurnId}, {QStringLiteral("turn"), turn}});
            else Q_EMIT turnFailed(turnId, QStringLiteral("RB_CODEX_TURN_FAILED"), turn.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString(status), true);
        }
    }

    void handleServerRequest(const QJsonObject &message)
    {
        const QJsonValue requestId = message.value(QStringLiteral("id"));
        const QString method = message.value(QStringLiteral("method")).toString();
        if (method != QLatin1String("item/tool/call")) {
            writeMessage({{QStringLiteral("id"), requestId},
                          {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), -32601}, {QStringLiteral("message"), QStringLiteral("REDBEAM does not authorize direct execution requests.")}}}});
            return;
        }
        const QJsonObject params = message.value(QStringLiteral("params")).toObject();
        const QString providerTurnId = params.value(QStringLiteral("turnId")).toString();
        const QString turnId = m_localByProviderTurn.value(providerTurnId);
        const RedbeamAgentTurnRequest request = m_turns.value(turnId);
        const QString tool = params.value(QStringLiteral("tool")).toString();
        const QJsonObject result = executeAgentTool(request.session, tool, params.value(QStringLiteral("arguments")).toObject());
        Q_EMIT toolCallCompleted(turnId, tool, result);
        writeMessage({{QStringLiteral("id"), requestId},
                      {QStringLiteral("result"),
                       QJsonObject{{QStringLiteral("success"), result.value(QStringLiteral("ok")).toBool()},
                                   {QStringLiteral("contentItems"),
                                    QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("inputText")},
                                                           {QStringLiteral("text"), QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact))}}}}}}});
    }

    void dispatchQueuedTurns()
    {
        if (!m_initialized) return;
        const QStringList queued = m_queuedTurns;
        m_queuedTurns.clear();
        for (const QString &turnId : queued) {
            const RedbeamAgentTurnRequest request = m_turns.value(turnId);
            const QString existingThread = m_threadByTask.value(request.taskId);
            if (!existingThread.isEmpty()) {
                m_threadByLocal.insert(turnId, existingThread);
                sendTurn(turnId, existingThread);
                continue;
            }
            const QJsonObject params{{QStringLiteral("cwd"), request.session ? request.session->rootPath() : QString()},
                                     {QStringLiteral("runtimeWorkspaceRoots"), request.session ? QJsonArray{request.session->rootPath()} : QJsonArray()},
                                     {QStringLiteral("sandbox"), QStringLiteral("read-only")},
                                     {QStringLiteral("approvalPolicy"), QStringLiteral("never")},
                                     {QStringLiteral("developerInstructions"), providerInstructions()},
                                     {QStringLiteral("dynamicTools"), dynamicTools()},
                                     {QStringLiteral("ephemeral"), false},
                                     {QStringLiteral("model"), request.model.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(request.model)}};
            sendRequest(QStringLiteral("thread/start"), params, QStringLiteral("thread_start"), turnId, request.taskId);
        }
    }

    void sendTurn(const QString &turnId, const QString &threadId)
    {
        const RedbeamAgentTurnRequest request = m_turns.value(turnId);
        QString prompt = request.prompt;
        if (!request.context.isEmpty()) prompt += QStringLiteral("\n\nPinned REDBEAM context:\n") + QString::fromUtf8(QJsonDocument(request.context).toJson(QJsonDocument::Compact));
        const QJsonObject params{{QStringLiteral("threadId"), threadId},
                                 {QStringLiteral("input"), QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), prompt}}}},
                                 {QStringLiteral("cwd"), request.session ? request.session->rootPath() : QString()},
                                 {QStringLiteral("sandboxPolicy"), QJsonObject{{QStringLiteral("type"), QStringLiteral("readOnly")}}}};
        sendRequest(QStringLiteral("turn/start"), params, QStringLiteral("turn_start"), turnId, request.taskId);
    }

    void sendAuthentication()
    {
        QString secret = m_pendingSecret;
        if (m_pendingAuthMode == QLatin1String("apiKey") && secret.isEmpty()) secret = readCredential(providerId());
        QJsonObject params;
        if (m_pendingAuthMode == QLatin1String("apiKey")) params = {{QStringLiteral("type"), QStringLiteral("apiKey")}, {QStringLiteral("apiKey"), secret}};
        else if (m_pendingAuthMode == QLatin1String("chatgptDeviceCode")) params = {{QStringLiteral("type"), QStringLiteral("chatgptDeviceCode")}};
        else params = {{QStringLiteral("type"), QStringLiteral("chatgpt")}, {QStringLiteral("codexStreamlinedLogin"), true}};
        m_pendingAuthMode.clear();
        m_pendingSecret.clear();
        sendRequest(QStringLiteral("account/login/start"), params, QStringLiteral("login"));
    }

    void failQueued(const QString &code, const QString &message)
    {
        for (const QString &turnId : std::as_const(m_queuedTurns)) Q_EMIT turnFailed(turnId, code, message, true);
        m_queuedTurns.clear();
    }

    QProcess *m_process = nullptr;
    QByteArray m_buffer;
    QString m_lastStderr;
    RedbeamProviderAuthState m_state = RedbeamProviderAuthState::Unknown;
    bool m_initialized = false;
    bool m_stopping = false;
    bool m_modelsPending = false;
    qint64 m_nextRequestId = 0;
    QString m_pendingAuthMode;
    QString m_pendingSecret;
    QStringList m_queuedTurns;
    QHash<qint64, Pending> m_pending;
    QHash<QString, RedbeamAgentTurnRequest> m_turns;
    QHash<QString, QString> m_threadByTask;
    QHash<QString, QString> m_threadByLocal;
    QHash<QString, QString> m_providerTurnByLocal;
    QHash<QString, QString> m_localByProviderTurn;
};

class ClaudeProviderAdapter final : public IProviderAdapter
{
public:
    explicit ClaudeProviderAdapter(QObject *parent = nullptr)
        : IProviderAdapter(parent)
        , m_network(new QNetworkAccessManager(this))
    {
    }

    QString providerId() const override { return QStringLiteral("claude"); }
    RedbeamProviderAuthState authState() const override { return m_state; }
    void start() override { refreshAuthentication(); }
    void stop() override
    {
        const auto replies = m_replies.keys();
        for (QNetworkReply *reply : replies) reply->abort();
    }
    void refreshAuthentication() override
    {
        m_state = readCredential(providerId()).isEmpty() ? RedbeamProviderAuthState::SignedOut : RedbeamProviderAuthState::Ready;
        Q_EMIT authenticationChanged(m_state, m_state == RedbeamProviderAuthState::Ready ? QStringLiteral("Claude API key is available.") : QStringLiteral("Add an Anthropic API key in app settings."));
    }
    void authenticate(const QString &, const QString &secret) override
    {
        if (secret.isEmpty() || !writeCredential(providerId(), secret)) {
            m_state = RedbeamProviderAuthState::Error;
            Q_EMIT authenticationChanged(m_state, QStringLiteral("The Claude API key could not be stored in Windows Credential Manager."));
            return;
        }
        refreshAuthentication();
    }
    void signOut() override
    {
        if (!deleteCredential(providerId())) {
            m_state = RedbeamProviderAuthState::Error;
            Q_EMIT authenticationChanged(m_state, QStringLiteral("The Claude credential could not be removed from Windows Credential Manager."));
            return;
        }
        m_state = RedbeamProviderAuthState::SignedOut;
        Q_EMIT authenticationChanged(m_state, QStringLiteral("Signed out of Claude."));
    }
    void listModels() override
    {
        const QString key = readCredential(providerId());
        if (key.isEmpty()) {
            refreshAuthentication();
            return;
        }
        QNetworkRequest request(QUrl(QStringLiteral("https://api.anthropic.com/v1/models")));
        request.setRawHeader("x-api-key", key.toUtf8());
        request.setRawHeader("anthropic-version", "2023-06-01");
        QNetworkReply *reply = m_network->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const QJsonObject response = QJsonDocument::fromJson(reply->readAll()).object();
            if (reply->error() == QNetworkReply::NoError) Q_EMIT modelsChanged(response.value(QStringLiteral("data")).toArray());
            else Q_EMIT authenticationChanged(RedbeamProviderAuthState::Error, response.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString(reply->errorString()));
            reply->deleteLater();
        });
    }

    QString startTurn(const RedbeamAgentTurnRequest &request) override
    {
        const QString id = request.localTurnId.isEmpty() ? localId() : request.localTurnId;
        State state;
        state.request = request;
        state.messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), request.prompt}});
        m_states.insert(id, state);
        QTimer::singleShot(0, this, [this, id] { send(id); });
        return id;
    }

    void cancelTurn(const QString &turnId) override
    {
        for (auto iterator = m_replies.begin(); iterator != m_replies.end(); ++iterator) {
            if (iterator.value() == turnId) iterator.key()->abort();
        }
    }

private:
    struct ToolCall {
        QString id;
        QString name;
        QString json;
        QJsonObject initialInput;
    };
    struct State {
        RedbeamAgentTurnRequest request;
        QJsonArray messages;
        QString output;
        QString responseText;
        QByteArray buffer;
        QHash<int, ToolCall> tools;
        int loops = 0;
        bool messageStopped = false;
        bool continuationPending = false;
    };

    void send(const QString &turnId)
    {
        State &state = m_states[turnId];
        state.continuationPending = false;
        const QString key = readCredential(providerId());
        const QString model = state.request.model.isEmpty() ? QSettings().value(QStringLiteral("Redbeam/Providers/Claude/model")).toString() : state.request.model;
        if (key.isEmpty() || model.isEmpty()) {
            Q_EMIT turnFailed(turnId, QStringLiteral("RB_CLAUDE_NOT_CONFIGURED"), QStringLiteral("Claude requires an API key and selected model in app settings."), true);
            return;
        }
        QNetworkRequest networkRequest(QUrl(QStringLiteral("https://api.anthropic.com/v1/messages")));
        networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        networkRequest.setRawHeader("x-api-key", key.toUtf8());
        networkRequest.setRawHeader("anthropic-version", "2023-06-01");
        const QJsonArray tools{
            QJsonObject{{QStringLiteral("name"), QStringLiteral("redbeam_query")},
                        {QStringLiteral("description"), QStringLiteral("Read authoritative REDBEAM project state.")},
                        {QStringLiteral("input_schema"), dynamicTools().at(0).toObject().value(QStringLiteral("inputSchema"))}},
            QJsonObject{{QStringLiteral("name"), QStringLiteral("redbeam_propose_command")},
                        {QStringLiteral("description"), QStringLiteral("Propose a project mutation for user review.")},
                        {QStringLiteral("input_schema"), dynamicTools().at(1).toObject().value(QStringLiteral("inputSchema"))}},
        };
        const QJsonObject body{{QStringLiteral("model"), model},
                               {QStringLiteral("max_tokens"), 4096},
                               {QStringLiteral("stream"), true},
                               {QStringLiteral("system"), providerInstructions()},
                               {QStringLiteral("messages"), state.messages},
                               {QStringLiteral("tools"), tools}};
        QNetworkReply *reply = m_network->post(networkRequest, QJsonDocument(body).toJson(QJsonDocument::Compact));
        m_replies.insert(reply, turnId);
        Q_EMIT turnStarted(turnId, turnId);
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] { consume(reply); });
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const QString turnId = m_replies.take(reply);
            consume(reply);
            if (reply->error() != QNetworkReply::NoError && reply->error() != QNetworkReply::OperationCanceledError) {
                Q_EMIT turnFailed(turnId, QStringLiteral("RB_CLAUDE_REQUEST_FAILED"), reply->errorString(), true);
            } else if (reply->error() == QNetworkReply::OperationCanceledError) {
                Q_EMIT turnFailed(turnId, QStringLiteral("RB_PROVIDER_CANCELLED"), QStringLiteral("Claude turn cancelled."), true);
            } else if (!m_states.value(turnId).messageStopped && !m_states.value(turnId).continuationPending) {
                Q_EMIT turnFailed(turnId, QStringLiteral("RB_CLAUDE_STREAM_INCOMPLETE"), QStringLiteral("Claude stream ended before message completion."), true);
            }
            reply->deleteLater();
        });
    }

    void consume(QNetworkReply *reply)
    {
        const QString turnId = m_replies.value(reply);
        if (turnId.isEmpty() || !m_states.contains(turnId)) return;
        State &state = m_states[turnId];
        state.buffer += reply->readAll();
        state.buffer.replace("\r\n", "\n");
        int boundary = -1;
        while ((boundary = state.buffer.indexOf("\n\n")) >= 0) {
            const QByteArray event = state.buffer.left(boundary);
            state.buffer.remove(0, boundary + 2);
            for (const QByteArray &line : event.split('\n')) {
                if (!line.startsWith("data:")) continue;
                const QJsonObject data = QJsonDocument::fromJson(line.mid(5).trimmed()).object();
                handleEvent(turnId, data);
            }
        }
    }

    void handleEvent(const QString &turnId, const QJsonObject &event)
    {
        State &state = m_states[turnId];
        const QString type = event.value(QStringLiteral("type")).toString();
        const int index = event.value(QStringLiteral("index")).toInt(-1);
        if (type == QLatin1String("content_block_start")) {
            const QJsonObject block = event.value(QStringLiteral("content_block")).toObject();
            if (block.value(QStringLiteral("type")).toString() == QLatin1String("tool_use")) {
                state.tools.insert(index, {block.value(QStringLiteral("id")).toString(), block.value(QStringLiteral("name")).toString(), {}, block.value(QStringLiteral("input")).toObject()});
            } else {
                const QString text = block.value(QStringLiteral("text")).toString();
                state.responseText += text;
                state.output += text;
                if (!text.isEmpty()) Q_EMIT turnDelta(turnId, text);
            }
        } else if (type == QLatin1String("content_block_delta")) {
            const QJsonObject delta = event.value(QStringLiteral("delta")).toObject();
            if (delta.value(QStringLiteral("type")).toString() == QLatin1String("text_delta")) {
                const QString text = delta.value(QStringLiteral("text")).toString();
                state.responseText += text;
                state.output += text;
                Q_EMIT turnDelta(turnId, text);
            } else if (delta.value(QStringLiteral("type")).toString() == QLatin1String("input_json_delta")) {
                state.tools[index].json += delta.value(QStringLiteral("partial_json")).toString();
            }
        } else if (type == QLatin1String("message_stop")) {
            state.messageStopped = true;
            if (!state.tools.isEmpty() && state.loops++ < 8) {
                QJsonArray assistantContent;
                if (!state.responseText.isEmpty()) assistantContent.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), state.responseText}});
                QJsonArray toolResults;
                QList<int> indexes = state.tools.keys();
                std::sort(indexes.begin(), indexes.end());
                for (int toolIndex : indexes) {
                    const ToolCall call = state.tools.value(toolIndex);
                    QJsonObject input = call.initialInput;
                    if (!call.json.isEmpty()) input = QJsonDocument::fromJson(call.json.toUtf8()).object();
                    assistantContent.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("tool_use")},
                                                        {QStringLiteral("id"), call.id},
                                                        {QStringLiteral("name"), call.name},
                                                        {QStringLiteral("input"), input}});
                    const QJsonObject result = executeAgentTool(state.request.session, call.name, input);
                    Q_EMIT toolCallCompleted(turnId, call.name, result);
                    toolResults.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("tool_result")},
                                                   {QStringLiteral("tool_use_id"), call.id},
                                                   {QStringLiteral("is_error"), !result.value(QStringLiteral("ok")).toBool()},
                                                   {QStringLiteral("content"), QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact))}});
                }
                state.messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), assistantContent}});
                state.messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), toolResults}});
                state.tools.clear();
                state.responseText.clear();
                state.messageStopped = false;
                state.continuationPending = true;
                QTimer::singleShot(0, this, [this, turnId] { send(turnId); });
            } else {
                Q_EMIT turnCompleted(turnId, {{QStringLiteral("providerTurnId"), turnId}, {QStringLiteral("text"), state.output}});
            }
        } else if (type == QLatin1String("error")) {
            const QJsonObject error = event.value(QStringLiteral("error")).toObject();
            Q_EMIT turnFailed(turnId, error.value(QStringLiteral("type")).toString(QStringLiteral("RB_CLAUDE_ERROR")), error.value(QStringLiteral("message")).toString(), true);
        }
    }

    QNetworkAccessManager *m_network = nullptr;
    RedbeamProviderAuthState m_state = RedbeamProviderAuthState::Unknown;
    QHash<QString, State> m_states;
    QHash<QNetworkReply *, QString> m_replies;
};
}

IProviderAdapter::IProviderAdapter(QObject *parent)
    : QObject(parent)
{
}

IProviderAdapter::~IProviderAdapter() = default;

RedbeamProviderManager *RedbeamProviderManager::instance()
{
    static RedbeamProviderManager *manager = new RedbeamProviderManager(QCoreApplication::instance());
    return manager;
}

RedbeamProviderManager::RedbeamProviderManager(QObject *parent)
    : QObject(parent)
{
    auto *codex = new CodexProviderAdapter(this);
    auto *claude = new ClaudeProviderAdapter(this);
    m_adapters.insert(codex->providerId(), codex);
    m_adapters.insert(claude->providerId(), claude);
    connectAdapter(codex);
    connectAdapter(claude);
    m_activeProviderId = QSettings().value(QStringLiteral("Redbeam/Providers/active"), QStringLiteral("codex")).toString();
    if (!m_adapters.contains(m_activeProviderId)) m_activeProviderId = QStringLiteral("codex");
}

void RedbeamProviderManager::connectAdapter(IProviderAdapter *adapter)
{
    connect(adapter, &IProviderAdapter::authenticationChanged, this, [this, adapter](RedbeamProviderAuthState state, const QString &message) {
        if (adapter == activeProvider()) Q_EMIT authenticationChanged(state, message);
    });
    connect(adapter, &IProviderAdapter::authorizationRequired, this, [this, adapter](const QUrl &url, const QString &code) {
        if (adapter == activeProvider()) Q_EMIT authorizationRequired(url, code);
    });
    connect(adapter, &IProviderAdapter::modelsChanged, this, [this, adapter](const QJsonArray &models) {
        if (adapter == activeProvider()) Q_EMIT modelsChanged(models);
    });
    connect(adapter, &IProviderAdapter::turnStarted, this, [this](const QString &turnId, const QString &providerTurnId) {
        if (RedbeamProjectSession *session = m_sessionsByTurn.value(turnId)) session->agents()->markStarted(turnId, providerTurnId);
        Q_EMIT turnStarted(turnId, providerTurnId);
    });
    connect(adapter, &IProviderAdapter::turnDelta, this, &RedbeamProviderManager::turnDelta);
    connect(adapter, &IProviderAdapter::turnCompleted, this, [this](const QString &turnId, const QJsonObject &result) {
        if (RedbeamProjectSession *session = m_sessionsByTurn.value(turnId)) {
            session->agents()->finishTurn(turnId, QStringLiteral("completed"), result, result.value(QStringLiteral("usage")).toObject(), {});
        }
        Q_EMIT turnCompleted(turnId, result);
        m_sessionsByTurn.remove(turnId);
    });
    connect(adapter, &IProviderAdapter::turnFailed, this, [this](const QString &turnId, const QString &code, const QString &message, bool recoverable) {
        if (RedbeamProjectSession *session = m_sessionsByTurn.value(turnId)) {
            session->agents()->finishTurn(turnId,
                                          code == QLatin1String("RB_PROVIDER_CANCELLED") ? QStringLiteral("cancelled") : QStringLiteral("failed"),
                                          {},
                                          {},
                                          {{QStringLiteral("code"), code}, {QStringLiteral("message"), message}, {QStringLiteral("recoverable"), recoverable}});
        }
        Q_EMIT turnFailed(turnId, code, message, recoverable);
        m_sessionsByTurn.remove(turnId);
    });
    connect(adapter, &IProviderAdapter::toolCallCompleted, this, [this](const QString &turnId, const QString &toolName, const QJsonObject &result) {
        if (RedbeamProjectSession *session = m_sessionsByTurn.value(turnId)) {
            session->agents()->recordToolCall(turnId, toolName, {}, result, result.value(QStringLiteral("ok")).toBool());
        }
        Q_EMIT toolCallCompleted(turnId, toolName, result);
    });
}

QString RedbeamProviderManager::activeProviderId() const { return m_activeProviderId; }
IProviderAdapter *RedbeamProviderManager::activeProvider() const { return m_adapters.value(m_activeProviderId); }

void RedbeamProviderManager::setActiveProviderId(const QString &providerId)
{
    if (!m_adapters.contains(providerId) || providerId == m_activeProviderId) return;
    if (activeProvider()) activeProvider()->stop();
    m_activeProviderId = providerId;
    QSettings().setValue(QStringLiteral("Redbeam/Providers/active"), providerId);
    activeProvider()->start();
    Q_EMIT activeProviderChanged(providerId);
}

void RedbeamProviderManager::start() { if (activeProvider()) activeProvider()->start(); }
void RedbeamProviderManager::stop() { if (activeProvider()) activeProvider()->stop(); }
void RedbeamProviderManager::refreshAuthentication() { if (activeProvider()) activeProvider()->refreshAuthentication(); }
void RedbeamProviderManager::authenticate(const QString &mode, const QString &secret) { if (activeProvider()) activeProvider()->authenticate(mode, secret); }
void RedbeamProviderManager::signOut() { if (activeProvider()) activeProvider()->signOut(); }
void RedbeamProviderManager::listModels() { if (activeProvider()) activeProvider()->listModels(); }

QString RedbeamProviderManager::startTurn(RedbeamProjectSession *session,
                                          const QString &taskId,
                                          const QString &prompt,
                                          const QString &model,
                                          const QJsonObject &context)
{
    if (!activeProvider()) return {};
    const QString turnId = localId();
    QString error;
    if (!session || session->agents()->beginTurn(turnId,
                                                 taskId,
                                                 activeProviderId(),
                                                 model,
                                                 {{QStringLiteral("prompt"), prompt}, {QStringLiteral("context"), context}},
                                                 &error).isEmpty()) {
        return {};
    }
    m_sessionsByTurn.insert(turnId, session);
    return activeProvider()->startTurn({turnId, session, taskId, prompt, model, context});
}

void RedbeamProviderManager::cancelTurn(const QString &localTurnId)
{
    if (activeProvider()) activeProvider()->cancelTurn(localTurnId);
}
