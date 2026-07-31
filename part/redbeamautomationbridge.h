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
    QJsonObject scaleForPage(int pageIndex) const;

    QJsonObject state() const;
    QJsonObject screenshotViewport() const;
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
    mutable QString m_lastHydrationGateDiagnostic;
};

#endif
