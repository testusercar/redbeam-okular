/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../shell/redbeamproject.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

namespace
{
QString fileHash(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromLatin1(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex());
}

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}
}

class RedbeamProjectTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();
    void canonicalRootAndRegistryPreventDuplicateOwners();
    void projectRootForPathFindsNearestRedbeamProject();
    void localProjectCreatesManifestAndCatalogWithoutChangingSource();
    void catalogSurvivesProjectReopen();
    void renamedDocumentKeepsItsIdentity();
    void duplicateDocumentsKeepPathsAndShareFingerprint();
    void cloudSafeProjectUsesLocalActiveStoreAndPortableSnapshot();
};

void RedbeamProjectTest::init()
{
    RedbeamProjectRegistry::clearForTests();
}

void RedbeamProjectTest::cleanup()
{
    RedbeamProjectRegistry::clearForTests();
}

void RedbeamProjectTest::canonicalRootAndRegistryPreventDuplicateOwners()
{
    QTemporaryDir project;
    QVERIFY(project.isValid());

    QObject firstOwner;
    QObject secondOwner;
    QObject *existingOwner = nullptr;

    QVERIFY(RedbeamProjectRegistry::registerProject(project.path(), &firstOwner));
    QCOMPARE(RedbeamProjectRegistry::ownerForProject(project.path()), &firstOwner);
    QVERIFY(!RedbeamProjectRegistry::registerProject(project.path() + QStringLiteral("/../") + QFileInfo(project.path()).fileName(), &secondOwner, &existingOwner));
    QCOMPARE(existingOwner, &firstOwner);

    RedbeamProjectRegistry::unregisterOwner(&firstOwner);
    QVERIFY(!RedbeamProjectRegistry::ownerForProject(project.path()));
}

void RedbeamProjectTest::projectRootForPathFindsNearestRedbeamProject()
{
    QTemporaryDir project;
    QVERIFY(project.isValid());
    QVERIFY(QDir().mkpath(project.filePath(QStringLiteral(".redbeam"))));
    QVERIFY(writeFile(project.filePath(QStringLiteral(".redbeam/project.json")), QByteArrayLiteral("{}")));
    QVERIFY(QDir().mkpath(project.filePath(QStringLiteral("drawings/current"))));
    const QString documentPath = project.filePath(QStringLiteral("drawings/current/A-101.pdf"));
    QVERIFY(writeFile(documentPath, QByteArrayLiteral("%PDF-1.4\n%%EOF")));

    QCOMPARE(RedbeamProjectStore::projectRootForPath(documentPath), RedbeamProjectStore::canonicalProjectRoot(project.path()));
    QCOMPARE(RedbeamProjectStore::projectRootForPath(project.filePath(QStringLiteral("drawings/current"))),
             RedbeamProjectStore::canonicalProjectRoot(project.path()));

    QTemporaryDir outsideProject;
    QVERIFY(outsideProject.isValid());
    QCOMPARE(RedbeamProjectStore::projectRootForPath(outsideProject.filePath(QStringLiteral("outside.pdf"))), QString());
}

void RedbeamProjectTest::localProjectCreatesManifestAndCatalogWithoutChangingSource()
{
    QTemporaryDir project;
    QVERIFY(project.isValid());
    const QString sourcePath = project.filePath(QStringLiteral("A-101.pdf"));
    QVERIFY(writeFile(sourcePath, QByteArrayLiteral("%PDF-1.4\nsource-evidence\n%%EOF")));
    const QString beforeHash = fileHash(sourcePath);

    RedbeamProjectOpenOptions options;
    options.forcedStorageMode = RedbeamProjectStorageMode::LocalFolder;
    RedbeamProjectStore store;
    QString error;
    QVERIFY2(store.open(project.path(), options, &error), qPrintable(error));
    QCOMPARE(store.storageMode(), RedbeamProjectStorageMode::LocalFolder);
    QCOMPARE(store.databasePath(), project.filePath(QStringLiteral(".redbeam/project.db")));

    QFile manifest(project.filePath(QStringLiteral(".redbeam/project.json")));
    QVERIFY(manifest.open(QIODevice::ReadOnly));
    const QJsonObject object = QJsonDocument::fromJson(manifest.readAll()).object();
    QCOMPARE(object.value(QStringLiteral("format")).toString(), QStringLiteral("redbeam-project"));
    QCOMPARE(object.value(QStringLiteral("projectId")).toString(), store.projectId());
    QCOMPARE(object.value(QStringLiteral("resolvedStorageMode")).toString(), QStringLiteral("local-folder"));

    const RedbeamCatalogResult result = store.reconcileDocuments();
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.documentCount, 1);
    const QList<RedbeamDocumentRecord> documents = store.documents(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(documents.size(), 1);
    QCOMPARE(documents.constFirst().relativePath, QStringLiteral("A-101.pdf"));
    QCOMPARE(documents.constFirst().kind, QStringLiteral("drawing"));
    QVERIFY(documents.constFirst().canOpenInViewer());
    QCOMPARE(fileHash(sourcePath), beforeHash);
}

void RedbeamProjectTest::catalogSurvivesProjectReopen()
{
    QTemporaryDir project;
    QVERIFY(project.isValid());
    QVERIFY(writeFile(project.filePath(QStringLiteral("A-201.pdf")), QByteArrayLiteral("persistent catalog record")));

    RedbeamProjectOpenOptions options;
    options.forcedStorageMode = RedbeamProjectStorageMode::LocalFolder;
    QString originalProjectId;
    QString originalDocumentId;
    {
        RedbeamProjectStore store;
        QString error;
        QVERIFY2(store.open(project.path(), options, &error), qPrintable(error));
        const RedbeamCatalogResult catalogResult = store.reconcileDocuments();
        QVERIFY2(catalogResult.ok, qPrintable(catalogResult.error));
        originalProjectId = store.projectId();
        originalDocumentId = store.documents().constFirst().id;
    }

    RedbeamProjectStore reopenedStore;
    QString error;
    QVERIFY2(reopenedStore.open(project.path(), options, &error), qPrintable(error));
    QCOMPARE(reopenedStore.projectId(), originalProjectId);
    const QList<RedbeamDocumentRecord> documents = reopenedStore.documents(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(documents.size(), 1);
    QCOMPARE(documents.constFirst().id, originalDocumentId);
    QCOMPARE(documents.constFirst().relativePath, QStringLiteral("A-201.pdf"));
}

void RedbeamProjectTest::renamedDocumentKeepsItsIdentity()
{
    QTemporaryDir project;
    QVERIFY(project.isValid());
    const QString originalPath = project.filePath(QStringLiteral("original.pdf"));
    const QString renamedPath = project.filePath(QStringLiteral("renamed.pdf"));
    QVERIFY(writeFile(originalPath, QByteArrayLiteral("stable document bytes")));

    RedbeamProjectOpenOptions options;
    options.forcedStorageMode = RedbeamProjectStorageMode::LocalFolder;
    RedbeamProjectStore store;
    QString error;
    QVERIFY2(store.open(project.path(), options, &error), qPrintable(error));
    QVERIFY(store.reconcileDocuments().ok);
    const QString originalId = store.documents().constFirst().id;

    QVERIFY(QFile::rename(originalPath, renamedPath));
    const RedbeamCatalogResult result = store.reconcileDocuments();
    QVERIFY2(result.ok, qPrintable(result.error));
    const QList<RedbeamDocumentRecord> documents = store.documents(&error);
    QCOMPARE(documents.size(), 1);
    QCOMPARE(documents.constFirst().id, originalId);
    QCOMPARE(documents.constFirst().relativePath, QStringLiteral("renamed.pdf"));
    QVERIFY(!documents.constFirst().missing);
}

void RedbeamProjectTest::duplicateDocumentsKeepPathsAndShareFingerprint()
{
    QTemporaryDir project;
    QVERIFY(project.isValid());
    QVERIFY(QDir(project.path()).mkpath(QStringLiteral("one")));
    QVERIFY(QDir(project.path()).mkpath(QStringLiteral("two")));
    const QByteArray contents("same document");
    QVERIFY(writeFile(project.filePath(QStringLiteral("one/copy.pdf")), contents));
    QVERIFY(writeFile(project.filePath(QStringLiteral("two/copy.pdf")), contents));

    RedbeamProjectOpenOptions options;
    options.forcedStorageMode = RedbeamProjectStorageMode::LocalFolder;
    RedbeamProjectStore store;
    QString error;
    QVERIFY2(store.open(project.path(), options, &error), qPrintable(error));
    const RedbeamCatalogResult result = store.reconcileDocuments();
    QVERIFY2(result.ok, qPrintable(result.error));
    const QList<RedbeamDocumentRecord> documents = store.documents();
    QCOMPARE(documents.size(), 2);
    QVERIFY(documents[0].id != documents[1].id);
    QCOMPARE(documents[0].contentFingerprint, documents[1].contentFingerprint);
    QVERIFY(documents[0].relativePath != documents[1].relativePath);
}

void RedbeamProjectTest::cloudSafeProjectUsesLocalActiveStoreAndPortableSnapshot()
{
    QTemporaryDir project;
    QTemporaryDir localData;
    QVERIFY(project.isValid());
    QVERIFY(localData.isValid());
    const QString sourcePath = project.filePath(QStringLiteral("source.pdf"));
    QVERIFY(writeFile(sourcePath, QByteArrayLiteral("cloud source evidence")));
    const QString beforeHash = fileHash(sourcePath);

    RedbeamProjectOpenOptions options;
    options.forcedStorageMode = RedbeamProjectStorageMode::CloudSafe;
    options.localAppDataRoot = localData.path();
    RedbeamProjectStore store;
    QString error;
    QVERIFY2(store.open(project.path(), options, &error), qPrintable(error));
    QCOMPARE(store.storageMode(), RedbeamProjectStorageMode::CloudSafe);
    QVERIFY(!store.databasePath().startsWith(project.path()));
    QCOMPARE(store.portableDatabasePath(), project.filePath(QStringLiteral(".redbeam/project.db")));
    QVERIFY(QFileInfo::exists(store.portableDatabasePath()));

    const RedbeamCatalogResult result = store.reconcileDocuments();
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY2(store.publishPortableSnapshot(&error), qPrintable(error));
    QVERIFY(QFileInfo(store.portableDatabasePath()).size() > 0);
    QCOMPARE(fileHash(sourcePath), beforeHash);
}

QTEST_GUILESS_MAIN(RedbeamProjectTest)

#include "redbeamprojecttest.moc"
