/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAM_AUTOMATION_BRIDGE_H
#define REDBEAM_AUTOMATION_BRIDGE_H

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>

class QLocalServer;
class QLocalSocket;
class RedbeamTakeoffInferenceClient;

namespace Okular
{
class Part;
}

class RedbeamAutomationBridge : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamAutomationBridge(Okular::Part *part);
    ~RedbeamAutomationBridge() override;

    /// Re-advertise this bridge in the shared discovery file, e.g. when the
    /// owning part becomes the active document.
    void refreshDiscovery();

private Q_SLOTS:
    void handleNewConnection();
    void handleReadyRead();
    void handleDisconnected();

private:
    QJsonObject handleRequest(const QJsonObject &request);
    QJsonObject dispatch(const QString &method, const QJsonObject &params);
    void sendResponse(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &response);
    void writeDiscoveryFile();
    void removeDiscoveryFile();
    QJsonObject hydrationBlocker(const QString &method) const;
    QJsonObject projectTargetBlocker(const QJsonObject &params) const;
    QJsonObject scaleForPage(int pageIndex) const;
    QJsonObject capabilities() const;
    QJsonObject executeProjectCommand(const QJsonObject &params);
    QJsonObject executeProjectQuery(const QJsonObject &params) const;
    QJsonObject startTakeoffInference(const QJsonObject &params);
    QJsonObject resumeTakeoffInference(const QJsonObject &params);
    QJsonObject cancelTakeoffInference(const QJsonObject &params);
    void continueTakeoffRender(const QString &jobId);

    QJsonObject state() const;
    QJsonObject uiState() const;
    QJsonObject listUiActions() const;
    QJsonObject invokeUiAction(const QJsonObject &params);
    QJsonObject sendUiShortcut(const QJsonObject &params);
    QJsonObject prepareVisualTest(const QJsonObject &params);
    QJsonObject screenshotViewport() const;
    QJsonObject screenshotWindow(const QJsonObject &params) const;
    QJsonObject searchText(const QJsonObject &params) const;
    QJsonObject goToPage(const QJsonObject &params);
    QJsonObject centerOnRect(const QJsonObject &params);
    QJsonObject getScale() const;
    QJsonObject setScale(const QJsonObject &params);
    QJsonObject listScopes() const;
    QJsonObject getScopeCalculation(const QJsonObject &params) const;
    QJsonObject createScope(const QJsonObject &params);
    QJsonObject updateScope(const QJsonObject &params);
    QJsonObject deleteScope(const QJsonObject &params);
    QJsonObject createArea(const QJsonObject &params, bool cutout);
    QJsonObject createPatternDirection(const QJsonObject &params);
    QJsonObject createPolylineMeasurement(const QJsonObject &params, bool dimension);
    QJsonObject listAnnotations(const QJsonObject &params) const;
    QJsonObject deleteAnnotation(const QJsonObject &params);

    QPointer<Okular::Part> m_part;
    QLocalServer *m_server = nullptr;
    QString m_serverName;
    QString m_token;
    QString m_discoveryPath;
    QHash<QLocalSocket *, QByteArray> m_buffers;
    RedbeamTakeoffInferenceClient *m_takeoffInferenceClient = nullptr;
    QHash<QString, QJsonObject> m_takeoffJobContexts;
    QHash<QString, QString> m_takeoffRequestJobs;
    mutable QString m_lastHydrationGateDiagnostic;
};

#endif
