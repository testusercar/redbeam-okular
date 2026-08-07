/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMTAKEOFFINFERENCE_H
#define REDBEAMTAKEOFFINFERENCE_H

#include "redbeamprojectexport.h"
#include "redbeamprojectservice.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QProcess>
#include <QStringList>
#include <QVector>

struct REDBEAMPROJECT_EXPORT RedbeamTakeoffRenderProfile {
    QString profileId = QStringLiteral("redbeam-model-input-v1");
    int semanticDpi = 150;
    int boundaryDpi = 300;
    int tileSizePixels = 1024;
    int tileOverlapPixels = 128;
    bool hideAnnotations = true;
    bool hideHighlights = true;
    bool hideSelections = true;
    QString background = QStringLiteral("#ffffff");

    QJsonObject toJson() const;
    static RedbeamTakeoffRenderProfile fromJson(const QJsonObject &value);
};

struct REDBEAMPROJECT_EXPORT RedbeamTakeoffPolygonRing {
    QVector<QPointF> points;

    QJsonArray toJson() const;
    static RedbeamTakeoffPolygonRing fromJson(const QJsonValue &value);
};

struct REDBEAMPROJECT_EXPORT RedbeamTakeoffInferenceRequest {
    QString requestId;
    QString projectId;
    QString estimateId;
    QString scopeId;
    QString documentId;
    QString documentSha256;
    QString documentPath;
    QJsonObject drawingEvidence;
    QList<int> candidatePages;
    RedbeamTakeoffRenderProfile renderProfile;
    QString modelVersion;
    bool alwaysPropose = true;

    QJsonObject toJson() const;
    static RedbeamTakeoffInferenceRequest fromJson(const QJsonObject &value);
};

struct REDBEAMPROJECT_EXPORT RedbeamTakeoffProposal {
    QString proposalId;
    QString requestId;
    QString projectId;
    QString estimateId;
    QString scopeId;
    QString documentId;
    QString documentSha256;
    int pageNumber = 0;
    QString pageId;
    RedbeamTakeoffPolygonRing outer;
    QVector<RedbeamTakeoffPolygonRing> holes;
    double confidence = 0.0;
    QStringList evidenceRefs;
    QStringList warnings;
    QString modelVersion;
    QString coordinateSpace = QStringLiteral("normalized");

    QJsonObject toJson() const;
    static RedbeamTakeoffProposal fromJson(const QJsonObject &value);
};

class REDBEAMPROJECT_EXPORT RedbeamTakeoffGeometry final
{
public:
    static QPointF pdfPointToNormalized(const QPointF &point, double pageWidth, double pageHeight, int rotationDegrees);
    static QPointF normalizedToPdfPoint(const QPointF &point, double pageWidth, double pageHeight, int rotationDegrees);
    static QStringList validateNormalizedRing(const RedbeamTakeoffPolygonRing &ring);
    static bool contains(const RedbeamTakeoffPolygonRing &outer, const RedbeamTakeoffPolygonRing &inner);
};

class REDBEAMPROJECT_EXPORT RedbeamTakeoffProposalCommands final
{
public:
    static RedbeamCommand proposedChangeSet(const QList<RedbeamTakeoffProposal> &proposals,
                                            const QString &title,
                                            const QString &taskId = QString(),
                                            const QString &actorId = QStringLiteral("redbeam-takeoff"));
};

class REDBEAMPROJECT_EXPORT RedbeamTakeoffInferenceClient : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamTakeoffInferenceClient(QObject *parent = nullptr);
    ~RedbeamTakeoffInferenceClient() override;

    void setWorkerExecutable(const QString &executable);
    QString workerExecutable() const;
    bool isRunning() const;
    void start();
    void stop();
    QString infer(const RedbeamTakeoffInferenceRequest &request);
    void cancel(const QString &requestId);

Q_SIGNALS:
    void workerReady(const QJsonObject &capabilities);
    void proposalsReady(const QString &requestId, const QList<RedbeamTakeoffProposal> &proposals);
    void inferenceFailed(const QString &requestId, const QString &code, const QString &message);
    void workerStateChanged(bool running, const QString &message);

private:
    void writeMessage(const QJsonObject &message);
    void readStdout();
    void handleMessage(const QJsonObject &message);
    void failPending(const QString &code, const QString &message);
    QString resolvedWorkerExecutable() const;
    QStringList resolvedWorkerArguments(const QString &executable) const;

    QProcess *m_process = nullptr;
    QByteArray m_buffer;
    QString m_workerExecutable;
    qint64 m_nextMessageId = 0;
    QHash<qint64, QString> m_requestByMessage;
    QHash<QString, RedbeamTakeoffInferenceRequest> m_queued;
    bool m_stopping = false;
};

Q_DECLARE_METATYPE(RedbeamTakeoffProposal)
Q_DECLARE_METATYPE(QList<RedbeamTakeoffProposal>)

#endif
