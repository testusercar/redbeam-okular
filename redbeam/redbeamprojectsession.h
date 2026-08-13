/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPROJECTSESSION_H
#define REDBEAMPROJECTSESSION_H

#include "redbeamprojectservice.h"
#include "../shell/redbeamproject.h"

#include <QObject>
#include <QHash>
#include <memory>

struct REDBEAMPROJECT_EXPORT RedbeamPageDescriptor {
    int pageNumber = 0;
    QString label;
    double widthPdfPoints = 0.0;
    double heightPdfPoints = 0.0;
    int rotation = 0;
    bool nativeTextAvailable = false;
};

class REDBEAMPROJECT_EXPORT RedbeamProjectSession : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamProjectSession(QObject *parent = nullptr);
    ~RedbeamProjectSession() override;

    bool open(const QString &rootPath, const RedbeamProjectOpenOptions &options = {}, QString *error = nullptr);
    void close();

    bool isOpen() const;
    QString projectId() const;
    QString projectName() const;
    QString rootPath() const;
    QString activeEstimateId() const;
    bool setActiveEstimateId(const QString &estimateId, QString *error = nullptr);
    RedbeamProjectStore *store() const;

    RedbeamCommandBus *commands() const;
    RedbeamQueryService *queries() const;
    RedbeamActivityService *activity() const;
    RedbeamJobManager *jobs() const;
    RedbeamAgentActivityService *agents() const;

    bool synchronizeDocumentPages(const QString &documentId,
                                  const QList<RedbeamPageDescriptor> &pages,
                                  QHash<int, QString> *pageIds = nullptr,
                                  QString *error = nullptr);
    QString pageId(const QString &documentId, int pageNumber, QString *error = nullptr) const;
    QString documentIdForPath(const QString &absolutePath, QString *error = nullptr) const;
    bool indexPageText(const QString &documentId, const QString &pageId, const QString &text, QString *error = nullptr);
    /// Zero-based page numbers of a document that already have indexed text,
    /// so background indexing can resume instead of re-extracting every page.
    QSet<int> indexedPageNumbers(const QString &documentId) const;
    QString recordLegacyImportReport(const QString &documentId,
                                     const QString &sourceKind,
                                     const QString &sourceFingerprint,
                                     const QString &state,
                                     const QJsonObject &details,
                                     QString *error = nullptr);

Q_SIGNALS:
    void opened(const QString &projectId);
    void aboutToClose(const QString &projectId);
    void projectChanged(const QString &entityType, const QString &entityId);
    void activeEstimateChanged(const QString &estimateId);

private:
    friend class RedbeamCommandBus;
    friend class RedbeamQueryService;
    friend class RedbeamActivityService;
    friend class RedbeamJobManager;
    friend class RedbeamAgentActivityService;

    RedbeamCommandResult executeCommand(const RedbeamCommand &command);
    RedbeamQueryResult executeQuery(const RedbeamQuery &query) const;

    std::unique_ptr<RedbeamProjectStore> m_store;
    RedbeamCommandBus *m_commands = nullptr;
    RedbeamQueryService *m_queries = nullptr;
    RedbeamActivityService *m_activity = nullptr;
    RedbeamJobManager *m_jobs = nullptr;
    RedbeamAgentActivityService *m_agents = nullptr;
    QString m_activeEstimateId;
};

#endif
