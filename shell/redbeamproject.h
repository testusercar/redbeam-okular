/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPROJECT_H
#define REDBEAMPROJECT_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QSqlDatabase>
#include <QString>

#include <optional>

#include "../redbeam/redbeamprojectexport.h"

class QObject;

enum class RedbeamProjectStorageMode {
    LocalFolder,
    CloudSafe,
};

struct RedbeamProjectOpenOptions {
    std::optional<RedbeamProjectStorageMode> forcedStorageMode;
    QString localAppDataRoot;
};

struct RedbeamDocumentRecord {
    QString id;
    QString relativePath;
    QString displayName;
    QString kind;
    QString status;
    qint64 sizeBytes = 0;
    QDateTime modifiedAtObserved;
    QString contentFingerprint;
    QString baseContentFingerprint;
    QString annotationFingerprint;
    QString issueDate;
    QString fileDateHint;
    QString availability;
    bool preferredWorkingCopy = false;
    bool missing = false;

    bool canOpenInViewer() const;
};

struct RedbeamCatalogResult {
    bool ok = false;
    int documentCount = 0;
    QString error;
};

class REDBEAMPROJECT_EXPORT RedbeamProjectStore
{
public:
    RedbeamProjectStore();
    ~RedbeamProjectStore();

    RedbeamProjectStore(const RedbeamProjectStore &) = delete;
    RedbeamProjectStore &operator=(const RedbeamProjectStore &) = delete;

    bool open(const QString &rootPath, const RedbeamProjectOpenOptions &options = {}, QString *error = nullptr);
    void close();

    bool isOpen() const;
    QString projectId() const;
    QString projectName() const;
    QString rootPath() const;
    QString databasePath() const;
    QString databaseConnectionName() const;
    QString portableDatabasePath() const;
    int schemaVersion(QString *error = nullptr) const;
    bool integrityCheck(QString *error = nullptr) const;
    RedbeamProjectStorageMode storageMode() const;
    QString storageModeName() const;
    bool isRecoveryReadOnly() const;
    QJsonObject recoveryDetails() const;

    RedbeamCatalogResult reconcileDocuments();
    QList<RedbeamDocumentRecord> documents(QString *error = nullptr) const;
    bool publishPortableSnapshot(QString *error = nullptr);

    static QString canonicalProjectRoot(const QString &rootPath);
    static QString projectRootForPath(const QString &path);
    static RedbeamProjectStorageMode detectStorageMode(const QString &rootPath);
    static RedbeamCatalogResult reconcileDocumentCatalog(const QString &rootPath, const QString &databasePath);

private:
    bool loadOrCreateManifest(const RedbeamProjectOpenOptions &options, QString *error);
    bool prepareDatabase(const RedbeamProjectOpenOptions &options, QString *error);
    bool migrateDatabase(QString *error);
    bool initializeCloudSafeState(QString *error);
    bool writeSnapshotState(const QString &snapshotFingerprint, QString *error) const;
    QString readSnapshotState() const;

    QString m_projectId;
    QString m_projectName;
    QString m_rootPath;
    QString m_redbeamPath;
    QString m_databasePath;
    QString m_portableDatabasePath;
    QString m_localStatePath;
    QString m_connectionName;
    RedbeamProjectStorageMode m_storageMode = RedbeamProjectStorageMode::LocalFolder;
    bool m_recoveryReadOnly = false;
    QJsonObject m_recoveryDetails;
    QSqlDatabase m_database;
};

class REDBEAMPROJECT_EXPORT RedbeamProjectRegistry
{
public:
    static QObject *ownerForProject(const QString &rootPath);
    static bool registerProject(const QString &rootPath, QObject *owner, QObject **existingOwner = nullptr);
    static void unregisterOwner(QObject *owner);
    static void clearForTests();
};

#endif
