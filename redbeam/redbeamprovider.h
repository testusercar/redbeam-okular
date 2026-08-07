/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPROVIDER_H
#define REDBEAMPROVIDER_H

#include "redbeamprojectexport.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class RedbeamProjectSession;

enum class RedbeamProviderAuthState {
    Unknown,
    SignedOut,
    Authorizing,
    Ready,
    Error,
};

struct RedbeamAgentTurnRequest {
    QString localTurnId;
    QPointer<RedbeamProjectSession> session;
    QString taskId;
    QString prompt;
    QString model;
    QJsonObject context;
};

class REDBEAMPROJECT_EXPORT IProviderAdapter : public QObject
{
    Q_OBJECT

public:
    explicit IProviderAdapter(QObject *parent = nullptr);
    ~IProviderAdapter() override;

    virtual QString providerId() const = 0;
    virtual RedbeamProviderAuthState authState() const = 0;
    virtual void start() = 0;
    virtual void stop() = 0;
    virtual void refreshAuthentication() = 0;
    virtual void authenticate(const QString &mode, const QString &secret = QString()) = 0;
    virtual void signOut() = 0;
    virtual void listModels() = 0;
    virtual QString startTurn(const RedbeamAgentTurnRequest &request) = 0;
    virtual void cancelTurn(const QString &localTurnId) = 0;

Q_SIGNALS:
    void authenticationChanged(RedbeamProviderAuthState state, const QString &message);
    void authorizationRequired(const QUrl &url, const QString &userCode);
    void modelsChanged(const QJsonArray &models);
    void turnStarted(const QString &localTurnId, const QString &providerTurnId);
    void turnDelta(const QString &localTurnId, const QString &delta);
    void turnCompleted(const QString &localTurnId, const QJsonObject &result);
    void turnFailed(const QString &localTurnId, const QString &errorCode, const QString &message, bool recoverable);
    void toolCallCompleted(const QString &localTurnId, const QString &toolName, const QJsonObject &result);
};

class REDBEAMPROJECT_EXPORT RedbeamProviderManager : public QObject
{
    Q_OBJECT

public:
    static RedbeamProviderManager *instance();

    QString activeProviderId() const;
    IProviderAdapter *activeProvider() const;
    void setActiveProviderId(const QString &providerId);
    void start();
    void stop();
    void refreshAuthentication();
    void authenticate(const QString &mode, const QString &secret = QString());
    void signOut();
    void listModels();
    QString startTurn(RedbeamProjectSession *session, const QString &taskId, const QString &prompt, const QString &model = QString(), const QJsonObject &context = {});
    void cancelTurn(const QString &localTurnId);

Q_SIGNALS:
    void activeProviderChanged(const QString &providerId);
    void authenticationChanged(RedbeamProviderAuthState state, const QString &message);
    void authorizationRequired(const QUrl &url, const QString &userCode);
    void modelsChanged(const QJsonArray &models);
    void turnStarted(const QString &localTurnId, const QString &providerTurnId);
    void turnDelta(const QString &localTurnId, const QString &delta);
    void turnCompleted(const QString &localTurnId, const QJsonObject &result);
    void turnFailed(const QString &localTurnId, const QString &errorCode, const QString &message, bool recoverable);
    void toolCallCompleted(const QString &localTurnId, const QString &toolName, const QJsonObject &result);

private:
    explicit RedbeamProviderManager(QObject *parent = nullptr);
    void connectAdapter(IProviderAdapter *adapter);

    QHash<QString, IProviderAdapter *> m_adapters;
    QHash<QString, QPointer<RedbeamProjectSession>> m_sessionsByTurn;
    QString m_activeProviderId;
};

#endif
