/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamproject.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace
{
constexpr qint64 MaximumInitialFingerprintBytes = 128LL * 1024LL * 1024LL;

QString normalizedRelativePath(const QString &rootPath, const QString &absolutePath)
{
    return QDir::fromNativeSeparators(QDir(rootPath).relativeFilePath(absolutePath));
}

QString sha256ForFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}

QString sqlErrorText(const QSqlQuery &query, const QString &operation)
{
    return QStringLiteral("%1: %2").arg(operation, query.lastError().text());
}

bool executeSql(QSqlQuery &query, const QString &sql, QString *error)
{
    if (query.exec(sql)) {
        return true;
    }
    if (error) {
        *error = sqlErrorText(query, sql);
    }
    return false;
}

QString classifyKind(const QString &relativePath)
{
    const QFileInfo info(relativePath);
    const QString suffix = info.suffix().toLower();
    const QString lowerPath = relativePath.toLower();

    if (suffix == QLatin1String("xlsx") || suffix == QLatin1String("xls")) {
        return QStringLiteral("spreadsheet");
    }
    if (suffix == QLatin1String("dwg") || suffix == QLatin1String("skp") || suffix == QLatin1String("3dm") || suffix == QLatin1String("3dmbak")
        || suffix == QLatin1String("gh")) {
        return QStringLiteral("drawing");
    }
    if (lowerPath.contains(QLatin1String("spec"))) {
        return QStringLiteral("specification");
    }
    if (lowerPath.contains(QLatin1String("meeting")) || lowerPath.contains(QLatin1String("mtg")) || lowerPath.contains(QLatin1String("note"))) {
        return QStringLiteral("decision");
    }
    if (lowerPath.contains(QLatin1String("warranty")) || lowerPath.contains(QLatin1String("close-out")) || lowerPath.contains(QLatin1String("reference"))) {
        return QStringLiteral("reference");
    }
    if (lowerPath.contains(QLatin1String("design release")) || lowerPath.contains(QLatin1String("submittal")) || lowerPath.contains(QLatin1String("fabrication"))
        || lowerPath.contains(QLatin1String("install"))) {
        return QStringLiteral("deliverable");
    }
    if (suffix == QLatin1String("pdf") || lowerPath.contains(QLatin1String("drawing")) || lowerPath.contains(QLatin1String("plan"))
        || lowerPath.contains(QLatin1String("rcp"))) {
        return QStringLiteral("drawing");
    }
    if (suffix == QLatin1String("docx") || suffix == QLatin1String("dotx")) {
        return QStringLiteral("document");
    }
    if (suffix == QLatin1String("png") || suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")) {
        return QStringLiteral("image");
    }
    if (suffix == QLatin1String("msg")) {
        return QStringLiteral("message");
    }
    return QStringLiteral("other");
}

QString classifyStatus(const QString &relativePath)
{
    const QString lowerPath = relativePath.toLower();
    if (lowerPath.contains(QLatin1String("archive")) || lowerPath.contains(QLatin1String("superseded")) || lowerPath.contains(QLatin1String("obsolete"))) {
        return QStringLiteral("superseded");
    }
    if (lowerPath.contains(QLatin1String("draft")) || lowerPath.contains(QLatin1String("prelim"))) {
        return QStringLiteral("draft");
    }
    return QStringLiteral("current");
}

QString extractFileDateHint(const QString &relativePath)
{
    static const QRegularExpression eightDigit(QStringLiteral(R"((?<!\d)(20\d{6})(?!\d))"));
    static const QRegularExpression sixDigit(QStringLiteral(R"((?<!\d)(\d{6})(?!\d))"));

    QRegularExpressionMatch match = eightDigit.match(relativePath);
    if (match.hasMatch()) {
        const QDate date = QDate::fromString(match.captured(1), QStringLiteral("yyyyMMdd"));
        if (date.isValid()) {
            return date.toString(Qt::ISODate);
        }
    }

    match = sixDigit.match(relativePath);
    if (match.hasMatch()) {
        const QDate date = QDate::fromString(match.captured(1), QStringLiteral("yyMMdd"));
        if (date.isValid()) {
            return date.toString(Qt::ISODate);
        }
    }
    return {};
}

QString availabilityForPath(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        return QStringLiteral("unavailable");
    }

#ifdef Q_OS_WIN
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    if (attributes != INVALID_FILE_ATTRIBUTES) {
#ifndef FILE_ATTRIBUTE_RECALL_ON_OPEN
#define FILE_ATTRIBUTE_RECALL_ON_OPEN 0x00040000
#endif
#ifndef FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS
#define FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS 0x00400000
#endif
        if ((attributes & FILE_ATTRIBUTE_OFFLINE) || (attributes & FILE_ATTRIBUTE_RECALL_ON_OPEN) || (attributes & FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) {
            return QStringLiteral("online_only");
        }
    }
#endif

    return QStringLiteral("local");
}

bool isCloudPath(const QString &canonicalPath)
{
#ifdef Q_OS_WIN
    QString current = canonicalPath;
    while (!current.isEmpty()) {
        const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(current).utf16()));
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            return true;
        }
        const QString parent = QFileInfo(current).dir().absolutePath();
        if (parent == current) {
            break;
        }
        current = parent;
    }

    const QStringList cloudRoots = {
        qEnvironmentVariable("OneDrive"),
        qEnvironmentVariable("OneDriveCommercial"),
        qEnvironmentVariable("OneDriveConsumer"),
    };
    for (const QString &cloudRoot : cloudRoots) {
        if (cloudRoot.isEmpty()) {
            continue;
        }
        const QString canonicalCloudRoot = RedbeamProjectStore::canonicalProjectRoot(cloudRoot);
        if (canonicalPath.compare(canonicalCloudRoot, Qt::CaseInsensitive) == 0
            || canonicalPath.startsWith(canonicalCloudRoot + QDir::separator(), Qt::CaseInsensitive)) {
            return true;
        }
    }
#else
    Q_UNUSED(canonicalPath);
#endif
    return false;
}

QString escapedSqlString(QString value)
{
    value.replace(QLatin1Char('\''), QStringLiteral("''"));
    return value;
}

QHash<QString, QPointer<QObject>> &projectOwners()
{
    static QHash<QString, QPointer<QObject>> owners;
    return owners;
}

QMutex &projectOwnersMutex()
{
    static QMutex mutex;
    return mutex;
}

QString registryKey(const QString &rootPath)
{
    QString key = RedbeamProjectStore::canonicalProjectRoot(rootPath);
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return key;
}
}

bool RedbeamDocumentRecord::canOpenInViewer() const
{
    return QFileInfo(relativePath).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0;
}

RedbeamProjectStore::RedbeamProjectStore() = default;

RedbeamProjectStore::~RedbeamProjectStore()
{
    close();
}

bool RedbeamProjectStore::open(const QString &rootPath, const RedbeamProjectOpenOptions &options, QString *error)
{
    close();

    m_rootPath = canonicalProjectRoot(rootPath);
    if (m_rootPath.isEmpty() || !QFileInfo(m_rootPath).isDir()) {
        if (error) {
            *error = QStringLiteral("The selected project folder does not exist or is not a directory.");
        }
        close();
        return false;
    }

    m_storageMode = options.forcedStorageMode.value_or(detectStorageMode(m_rootPath));
    if (!loadOrCreateManifest(options, error) || !prepareDatabase(options, error) || !migrateDatabase(error)) {
        close();
        return false;
    }

    if (m_storageMode == RedbeamProjectStorageMode::CloudSafe && !initializeCloudSafeState(error)) {
        close();
        return false;
    }
    return true;
}

void RedbeamProjectStore::close()
{
    if (m_database.isValid()) {
        m_database.close();
    }
    const QString connectionName = m_connectionName;
    m_database = QSqlDatabase();
    m_connectionName.clear();
    if (!connectionName.isEmpty()) {
        QSqlDatabase::removeDatabase(connectionName);
    }

    m_projectId.clear();
    m_projectName.clear();
    m_rootPath.clear();
    m_redbeamPath.clear();
    m_databasePath.clear();
    m_portableDatabasePath.clear();
    m_localStatePath.clear();
    m_recoveryReadOnly = false;
    m_recoveryDetails = {};
}

bool RedbeamProjectStore::isOpen() const
{
    return m_database.isValid() && m_database.isOpen();
}

QString RedbeamProjectStore::projectId() const
{
    return m_projectId;
}

QString RedbeamProjectStore::projectName() const
{
    return m_projectName;
}

QString RedbeamProjectStore::rootPath() const
{
    return m_rootPath;
}

QString RedbeamProjectStore::databasePath() const
{
    return m_databasePath;
}

QString RedbeamProjectStore::databaseConnectionName() const
{
    return m_connectionName;
}

QString RedbeamProjectStore::portableDatabasePath() const
{
    return m_portableDatabasePath;
}

RedbeamProjectStorageMode RedbeamProjectStore::storageMode() const
{
    return m_storageMode;
}

QString RedbeamProjectStore::storageModeName() const
{
    return m_storageMode == RedbeamProjectStorageMode::CloudSafe ? QStringLiteral("cloud-safe") : QStringLiteral("local-folder");
}

bool RedbeamProjectStore::isRecoveryReadOnly() const
{
    return m_recoveryReadOnly;
}

QJsonObject RedbeamProjectStore::recoveryDetails() const
{
    return m_recoveryDetails;
}

int RedbeamProjectStore::schemaVersion(QString *error) const
{
    if (!isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return 0;
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral("SELECT COALESCE(MAX(version), 0) FROM schema_migrations")) || !query.next()) {
        if (error) {
            *error = query.lastError().text();
        }
        return 0;
    }
    return query.value(0).toInt();
}

bool RedbeamProjectStore::integrityCheck(QString *error) const
{
    if (!isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return false;
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral("PRAGMA quick_check")) || !query.next()) {
        if (error) {
            *error = query.lastError().text();
        }
        return false;
    }
    const QString result = query.value(0).toString();
    if (result.compare(QLatin1String("ok"), Qt::CaseInsensitive) != 0) {
        if (error) {
            *error = QStringLiteral("Project database integrity check failed: %1").arg(result);
        }
        return false;
    }
    return true;
}

QString RedbeamProjectStore::canonicalProjectRoot(const QString &rootPath)
{
    QFileInfo info(rootPath);
    QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty()) {
        canonical = info.absoluteFilePath();
    }
    canonical = QDir::cleanPath(canonical);
    while (canonical.size() > 1 && (canonical.endsWith(QLatin1Char('/')) || canonical.endsWith(QLatin1Char('\\')))) {
        canonical.chop(1);
    }
    return QDir::toNativeSeparators(canonical);
}

QString RedbeamProjectStore::projectRootForPath(const QString &path)
{
    const QFileInfo pathInfo(path);
    QDir candidate(pathInfo.isDir() ? pathInfo.absoluteFilePath() : pathInfo.absolutePath());
    while (candidate.exists()) {
        const QString manifestPath = candidate.filePath(QStringLiteral(".redbeam/project.json"));
        if (QFileInfo(manifestPath).isFile()) {
            return canonicalProjectRoot(candidate.absolutePath());
        }
        const QString currentPath = candidate.absolutePath();
        if (!candidate.cdUp() || candidate.absolutePath() == currentPath) {
            break;
        }
    }
    return {};
}

RedbeamProjectStorageMode RedbeamProjectStore::detectStorageMode(const QString &rootPath)
{
    return isCloudPath(canonicalProjectRoot(rootPath)) ? RedbeamProjectStorageMode::CloudSafe : RedbeamProjectStorageMode::LocalFolder;
}

bool RedbeamProjectStore::loadOrCreateManifest(const RedbeamProjectOpenOptions &options, QString *error)
{
    Q_UNUSED(options);
    m_redbeamPath = QDir(m_rootPath).filePath(QStringLiteral(".redbeam"));
    if (!QDir().mkpath(m_redbeamPath)) {
        if (error) {
            *error = QStringLiteral("REDBEAM could not create the hidden project data folder.");
        }
        return false;
    }

    const QString manifestPath = QDir(m_redbeamPath).filePath(QStringLiteral("project.json"));
    QFile manifestFile(manifestPath);
    QJsonObject manifest;
    if (manifestFile.exists()) {
        if (!manifestFile.open(QIODevice::ReadOnly)) {
            if (error) {
                *error = QStringLiteral("REDBEAM could not read project.json.");
            }
            return false;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(manifestFile.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            if (error) {
                *error = QStringLiteral("project.json is not valid JSON: %1").arg(parseError.errorString());
            }
            return false;
        }
        manifest = document.object();
        if (manifest.value(QStringLiteral("format")).toString() != QLatin1String("redbeam-project")) {
            if (error) {
                *error = QStringLiteral("The selected folder contains an unsupported REDBEAM project manifest.");
            }
            return false;
        }
        m_projectId = manifest.value(QStringLiteral("projectId")).toString();
        m_projectName = manifest.value(QStringLiteral("name")).toString();
        manifestFile.close();
    }

    if (m_projectId.isEmpty()) {
        m_projectId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    if (m_projectName.isEmpty()) {
        m_projectName = QFileInfo(m_rootPath).fileName();
    }

    manifest.insert(QStringLiteral("format"), QStringLiteral("redbeam-project"));
    manifest.insert(QStringLiteral("schemaVersion"), 1);
    manifest.insert(QStringLiteral("projectId"), m_projectId);
    manifest.insert(QStringLiteral("name"), m_projectName);
    if (!manifest.contains(QStringLiteral("createdAt"))) {
        manifest.insert(QStringLiteral("createdAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    }
    manifest.insert(QStringLiteral("database"), QStringLiteral("project.db"));
    manifest.insert(QStringLiteral("storageMode"), QStringLiteral("auto"));
    manifest.insert(QStringLiteral("resolvedStorageMode"), storageModeName());

    QSaveFile saveFile(manifestPath);
    if (!saveFile.open(QIODevice::WriteOnly) || saveFile.write(QJsonDocument(manifest).toJson(QJsonDocument::Indented)) < 0 || !saveFile.commit()) {
        if (error) {
            *error = QStringLiteral("REDBEAM could not save project.json.");
        }
        return false;
    }

    m_portableDatabasePath = QDir(m_redbeamPath).filePath(QStringLiteral("project.db"));
    return true;
}

bool RedbeamProjectStore::prepareDatabase(const RedbeamProjectOpenOptions &options, QString *error)
{
    if (m_storageMode == RedbeamProjectStorageMode::LocalFolder) {
        m_databasePath = m_portableDatabasePath;
    } else {
        QString localRoot = options.localAppDataRoot;
        if (localRoot.isEmpty()) {
            localRoot = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath(QStringLiteral("REDBEAM/Projects"));
        }
        const QString projectLocalRoot = QDir(localRoot).filePath(m_projectId);
        if (!QDir().mkpath(projectLocalRoot)) {
            if (error) {
                *error = QStringLiteral("REDBEAM could not create local recovery storage for this cloud-synced project.");
            }
            return false;
        }
        m_databasePath = QDir(projectLocalRoot).filePath(QStringLiteral("project.db"));
        m_localStatePath = QDir(projectLocalRoot).filePath(QStringLiteral("snapshot-state.json"));

        if (!QFileInfo::exists(m_databasePath) && QFileInfo::exists(m_portableDatabasePath)) {
            if (!QFile::copy(m_portableDatabasePath, m_databasePath)) {
                if (error) {
                    *error = QStringLiteral("REDBEAM could not restore the portable project snapshot into local recovery storage.");
                }
                return false;
            }
        }
    }

    m_connectionName = QStringLiteral("redbeam-project-%1-%2").arg(m_projectId, QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_database.setDatabaseName(m_databasePath);
    if (!m_database.open()) {
        if (error) {
            *error = QStringLiteral("REDBEAM could not open the project database: %1").arg(m_database.lastError().text());
        }
        return false;
    }
    return true;
}

bool RedbeamProjectStore::migrateDatabase(QString *error)
{
    QSqlQuery query(m_database);
    if (!executeSql(query, QStringLiteral("PRAGMA foreign_keys = ON"), error) || !executeSql(query, QStringLiteral("PRAGMA journal_mode = WAL"), error)
        || !executeSql(query, QStringLiteral("PRAGMA busy_timeout = 5000"), error)) {
        return false;
    }

    if (!m_database.transaction()) {
        if (error) {
            *error = QStringLiteral("REDBEAM could not begin the project database migration: %1").arg(m_database.lastError().text());
        }
        return false;
    }

    const QStringList schema1 = {
        QStringLiteral("CREATE TABLE IF NOT EXISTS redbeam_meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS schema_migrations (version INTEGER PRIMARY KEY, applied_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS documents ("
            "id TEXT PRIMARY KEY, relative_path TEXT NOT NULL UNIQUE, display_name TEXT NOT NULL, kind TEXT NOT NULL, status TEXT NOT NULL, "
            "size_bytes INTEGER NOT NULL, modified_at_observed TEXT, content_fingerprint TEXT, base_content_fingerprint TEXT, annotation_fingerprint TEXT, "
            "issue_date TEXT, file_date_hint TEXT, availability TEXT NOT NULL, preferred_working_copy INTEGER NOT NULL DEFAULT 0, missing INTEGER NOT NULL DEFAULT 0, "
            "created_at TEXT NOT NULL, updated_at TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS documents_fingerprint_index ON documents(content_fingerprint)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS documents_kind_index ON documents(kind, status)"),
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(1, datetime('now'))"),
    };

    const QStringList schema2 = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS pages ("
            "id TEXT PRIMARY KEY, document_id TEXT NOT NULL REFERENCES documents(id) ON DELETE CASCADE, page_number INTEGER NOT NULL, "
            "label TEXT, width_pdf_points REAL, height_pdf_points REAL, rotation INTEGER NOT NULL DEFAULT 0, native_text_available INTEGER NOT NULL DEFAULT 0, "
            "text_indexed_at TEXT, created_at TEXT NOT NULL, updated_at TEXT NOT NULL, UNIQUE(document_id, page_number))"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS pages_document_index ON pages(document_id, page_number)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS page_text ("
            "page_id TEXT PRIMARY KEY REFERENCES pages(id) ON DELETE CASCADE, document_id TEXT NOT NULL REFERENCES documents(id) ON DELETE CASCADE, "
            "content TEXT NOT NULL, source TEXT NOT NULL DEFAULT 'native', indexed_at TEXT NOT NULL)"),
        QStringLiteral("CREATE VIRTUAL TABLE IF NOT EXISTS page_text_fts USING fts5(page_id UNINDEXED, document_id UNINDEXED, content)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS calibrations ("
            "id TEXT PRIMARY KEY, document_id TEXT NOT NULL REFERENCES documents(id) ON DELETE CASCADE, page_id TEXT NOT NULL REFERENCES pages(id) ON DELETE CASCADE, "
            "feet_per_pdf_point REAL NOT NULL CHECK(feet_per_pdf_point > 0), source TEXT NOT NULL, created_at TEXT NOT NULL, updated_at TEXT NOT NULL, "
            "UNIQUE(document_id, page_id))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS markups ("
            "id TEXT PRIMARY KEY, document_id TEXT NOT NULL REFERENCES documents(id) ON DELETE CASCADE, page_id TEXT NOT NULL REFERENCES pages(id) ON DELETE CASCADE, "
            "scope_id TEXT REFERENCES scopes(id) ON DELETE SET NULL, kind TEXT NOT NULL, geometry_json TEXT NOT NULL, style_json TEXT NOT NULL DEFAULT '{}', "
            "content_json TEXT NOT NULL DEFAULT '{}', origin TEXT NOT NULL, review_state TEXT NOT NULL DEFAULT 'accepted', created_by TEXT, "
            "created_at TEXT NOT NULL, updated_at TEXT NOT NULL, deleted_at TEXT)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS markups_page_index ON markups(document_id, page_id, deleted_at)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS markups_scope_index ON markups(scope_id, review_state, deleted_at)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS legacy_import_reports ("
            "id TEXT PRIMARY KEY, document_id TEXT REFERENCES documents(id) ON DELETE SET NULL, source_kind TEXT NOT NULL, source_fingerprint TEXT, "
            "state TEXT NOT NULL, details_json TEXT NOT NULL DEFAULT '{}', created_at TEXT NOT NULL, resolved_at TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS activity ("
            "id TEXT PRIMARY KEY, event_type TEXT NOT NULL, entity_type TEXT NOT NULL, entity_id TEXT, origin TEXT NOT NULL, actor_id TEXT, "
            "details_json TEXT NOT NULL DEFAULT '{}', created_at TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS activity_created_index ON activity(created_at DESC)"),
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(2, datetime('now'))"),
    };

    const QStringList schema3 = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS scopes ("
            "id TEXT PRIMARY KEY, label TEXT NOT NULL, scope_type TEXT NOT NULL, color TEXT NOT NULL, specifications_json TEXT NOT NULL DEFAULT '{}', "
            "archived_at TEXT, created_at TEXT NOT NULL, updated_at TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS scopes_active_index ON scopes(archived_at, updated_at DESC)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS calculation_runs ("
            "id TEXT PRIMARY KEY, scope_id TEXT NOT NULL REFERENCES scopes(id) ON DELETE RESTRICT, state TEXT NOT NULL, engine_version TEXT NOT NULL, "
            "specifications_snapshot_json TEXT NOT NULL, calibration_snapshot_json TEXT NOT NULL, source_snapshot_json TEXT NOT NULL, "
            "geometry_snapshot_json TEXT NOT NULL, warnings_json TEXT NOT NULL DEFAULT '[]', formulas_json TEXT NOT NULL DEFAULT '{}', "
            "result_summary_json TEXT NOT NULL DEFAULT '{}', accepted_at TEXT, created_at TEXT NOT NULL, updated_at TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS calculation_scope_index ON calculation_runs(scope_id, created_at DESC)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS quantity_results ("
            "id TEXT PRIMARY KEY, calculation_run_id TEXT NOT NULL REFERENCES calculation_runs(id) ON DELETE CASCADE, item_key TEXT NOT NULL, "
            "label TEXT NOT NULL, quantity REAL NOT NULL, unit TEXT NOT NULL, details_json TEXT NOT NULL DEFAULT '{}', UNIQUE(calculation_run_id, item_key))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS layout_components ("
            "id TEXT PRIMARY KEY, calculation_run_id TEXT NOT NULL REFERENCES calculation_runs(id) ON DELETE CASCADE, document_id TEXT REFERENCES documents(id), "
            "page_id TEXT REFERENCES pages(id), component_kind TEXT NOT NULL, geometry_json TEXT NOT NULL, properties_json TEXT NOT NULL DEFAULT '{}', frozen INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(3, datetime('now'))"),
    };

    const QStringList schema4 = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS tasks ("
            "id TEXT PRIMARY KEY, title TEXT NOT NULL, state TEXT NOT NULL DEFAULT 'open', created_by TEXT, created_at TEXT NOT NULL, updated_at TEXT NOT NULL, completed_at TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS messages ("
            "id TEXT PRIMARY KEY, task_id TEXT NOT NULL REFERENCES tasks(id) ON DELETE CASCADE, role TEXT NOT NULL, content_json TEXT NOT NULL, "
            "provider TEXT, created_at TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS messages_task_index ON messages(task_id, created_at)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS context_references ("
            "id TEXT PRIMARY KEY, task_id TEXT NOT NULL REFERENCES tasks(id) ON DELETE CASCADE, message_id TEXT REFERENCES messages(id) ON DELETE CASCADE, "
            "document_id TEXT REFERENCES documents(id), page_id TEXT REFERENCES pages(id), markup_id TEXT REFERENCES markups(id), scope_id TEXT REFERENCES scopes(id), "
            "content_fingerprint TEXT, region_json TEXT NOT NULL DEFAULT '{}', label TEXT, created_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS change_sets ("
            "id TEXT PRIMARY KEY, task_id TEXT REFERENCES tasks(id), title TEXT NOT NULL, state TEXT NOT NULL DEFAULT 'proposed', origin TEXT NOT NULL, "
            "actor_id TEXT, revision_of_id TEXT REFERENCES change_sets(id), summary_json TEXT NOT NULL DEFAULT '{}', created_at TEXT NOT NULL, decided_at TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS change_set_items ("
            "id TEXT PRIMARY KEY, change_set_id TEXT NOT NULL REFERENCES change_sets(id) ON DELETE CASCADE, ordinal INTEGER NOT NULL, command_type TEXT NOT NULL, "
            "payload_json TEXT NOT NULL, result_json TEXT, UNIQUE(change_set_id, ordinal))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS artifacts ("
            "id TEXT PRIMARY KEY, task_id TEXT REFERENCES tasks(id), artifact_type TEXT NOT NULL, title TEXT NOT NULL, state TEXT NOT NULL DEFAULT 'draft', "
            "managed_path TEXT, metadata_json TEXT NOT NULL DEFAULT '{}', created_at TEXT NOT NULL, updated_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS artifact_exports ("
            "id TEXT PRIMARY KEY, artifact_id TEXT NOT NULL REFERENCES artifacts(id) ON DELETE CASCADE, destination_path TEXT NOT NULL, "
            "content_fingerprint TEXT, state TEXT NOT NULL, error_message TEXT, created_at TEXT NOT NULL, completed_at TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS jobs ("
            "id TEXT PRIMARY KEY, kind TEXT NOT NULL, state TEXT NOT NULL, progress REAL NOT NULL DEFAULT 0, cancellation_requested INTEGER NOT NULL DEFAULT 0, "
            "input_json TEXT NOT NULL DEFAULT '{}', result_json TEXT NOT NULL DEFAULT '{}', error_message TEXT, created_at TEXT NOT NULL, updated_at TEXT NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS jobs_state_index ON jobs(state, updated_at DESC)"),
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(4, datetime('now'))"),
    };

    const QStringList schema5 = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS agent_threads ("
            "id TEXT PRIMARY KEY, task_id TEXT REFERENCES tasks(id), provider TEXT NOT NULL, provider_thread_id TEXT, model TEXT, state TEXT NOT NULL, "
            "created_at TEXT NOT NULL, updated_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS agent_turns ("
            "id TEXT PRIMARY KEY, agent_thread_id TEXT NOT NULL REFERENCES agent_threads(id) ON DELETE CASCADE, provider_turn_id TEXT, state TEXT NOT NULL, "
            "input_json TEXT NOT NULL, output_json TEXT NOT NULL DEFAULT '{}', usage_json TEXT NOT NULL DEFAULT '{}', error_json TEXT NOT NULL DEFAULT '{}', "
            "started_at TEXT NOT NULL, completed_at TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS agent_tool_calls ("
            "id TEXT PRIMARY KEY, agent_turn_id TEXT NOT NULL REFERENCES agent_turns(id) ON DELETE CASCADE, tool_name TEXT NOT NULL, input_json TEXT NOT NULL, "
            "output_json TEXT NOT NULL DEFAULT '{}', state TEXT NOT NULL, started_at TEXT NOT NULL, completed_at TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS agent_provider_metadata ("
            "provider TEXT PRIMARY KEY, settings_json TEXT NOT NULL DEFAULT '{}', updated_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS evaluation_events ("
            "id TEXT PRIMARY KEY, task_id TEXT REFERENCES tasks(id), agent_turn_id TEXT REFERENCES agent_turns(id), event_type TEXT NOT NULL, "
            "payload_json TEXT NOT NULL DEFAULT '{}', opted_in INTEGER NOT NULL DEFAULT 0, created_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS command_idempotency ("
            "origin TEXT NOT NULL, idempotency_key TEXT NOT NULL, command_type TEXT NOT NULL, request_fingerprint TEXT NOT NULL, "
            "result_json TEXT NOT NULL, created_at TEXT NOT NULL, PRIMARY KEY(origin, idempotency_key))"),
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(5, datetime('now'))"),
    };

    const QStringList schema6 = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS estimates ("
            "id TEXT PRIMARY KEY, name TEXT NOT NULL COLLATE NOCASE UNIQUE, state TEXT NOT NULL DEFAULT 'working', "
            "source_estimate_id TEXT REFERENCES estimates(id) ON DELETE SET NULL, notes_json TEXT NOT NULL DEFAULT '{}', "
            "created_at TEXT NOT NULL, updated_at TEXT NOT NULL, exported_at TEXT)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS estimates_state_index ON estimates(state, updated_at DESC)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS estimate_scopes ("
            "estimate_id TEXT NOT NULL REFERENCES estimates(id) ON DELETE CASCADE, "
            "scope_id TEXT NOT NULL UNIQUE REFERENCES scopes(id) ON DELETE CASCADE, "
            "copied_from_scope_id TEXT REFERENCES scopes(id) ON DELETE SET NULL, position INTEGER NOT NULL DEFAULT 0, created_at TEXT NOT NULL, "
            "PRIMARY KEY(estimate_id, scope_id))"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS estimate_scopes_estimate_index ON estimate_scopes(estimate_id, position, created_at)"),
        QStringLiteral(
            "INSERT INTO estimates(id, name, state, notes_json, created_at, updated_at) "
            "SELECT 'estimate-' || lower(hex(randomblob(16))), 'Estimate 1', 'working', '{}', datetime('now'), datetime('now') "
            "WHERE NOT EXISTS (SELECT 1 FROM estimates) AND EXISTS (SELECT 1 FROM scopes)"),
        QStringLiteral(
            "INSERT OR IGNORE INTO estimate_scopes(estimate_id, scope_id, position, created_at) "
            "SELECT (SELECT id FROM estimates ORDER BY created_at LIMIT 1), s.id, "
            "(SELECT COUNT(*) FROM estimate_scopes), datetime('now') FROM scopes s "
            "WHERE NOT EXISTS (SELECT 1 FROM estimate_scopes es WHERE es.scope_id=s.id)"),
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(6, datetime('now'))"),
    };

    QStringList schema7 = {
        QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) VALUES(7, datetime('now'))"),
    };
    // ALTER TABLE ADD COLUMN is not idempotent, so guard on the live schema.
    {
        QSqlQuery columnCheck(m_database);
        if (columnCheck.exec(QStringLiteral("SELECT COUNT(*) FROM pragma_table_info('change_sets') WHERE name='last_error'")) && columnCheck.next()
            && columnCheck.value(0).toInt() == 0) {
            schema7.prepend(QStringLiteral("ALTER TABLE change_sets ADD COLUMN last_error TEXT"));
        }
    }

    QStringList statements;
    statements << schema1 << schema2 << schema3 << schema4 << schema5 << schema6 << schema7;
    for (const QString &statement : std::as_const(statements)) {
        if (!executeSql(query, statement, error)) {
            m_database.rollback();
            return false;
        }
    }

    // Round 3 defect #11 backfill: strip control characters (notably trailing
    // NULs from PDF page labels) already stored in the catalog. SQLite's
    // replace() cannot match a NUL needle, so the pass runs in C++.
    {
        QSqlQuery labelScan(m_database);
        if (labelScan.exec(QStringLiteral("SELECT id, label FROM pages"))) {
            QSqlQuery labelFix(m_database);
            labelFix.prepare(QStringLiteral("UPDATE pages SET label=? WHERE id=?"));
            while (labelScan.next()) {
                const QString original = labelScan.value(1).toString();
                QString sanitized = original;
                sanitized.removeIf([](QChar c) { return c.unicode() < 0x20 || c.unicode() == 0x7F; });
                sanitized = sanitized.trimmed();
                if (sanitized != original) {
                    labelFix.addBindValue(sanitized);
                    labelFix.addBindValue(labelScan.value(0).toString());
                    labelFix.exec();
                }
            }
        }
    }

    // Remediation plan WS2.2 backfill: scopes created before the scope-default
    // orientation vector lived on the scope get it copied from their existing
    // scope-default markup, so cross-document pages unblock on old projects.
    {
        QSqlQuery scopeScan(m_database);
        if (scopeScan.exec(QStringLiteral("SELECT id, specifications_json FROM scopes"))) {
            while (scopeScan.next()) {
                const QString scopeRowId = scopeScan.value(0).toString();
                QJsonObject specifications = QJsonDocument::fromJson(scopeScan.value(1).toString().toUtf8()).object();
                if (specifications.contains(QStringLiteral("scopeDefaultDirection"))) {
                    continue;
                }
                QSqlQuery markup(m_database);
                markup.prepare(QStringLiteral(
                    "SELECT m.geometry_json, p.page_number FROM markups m JOIN pages p ON p.id=m.page_id "
                    "WHERE m.scope_id=? AND m.kind='pattern_direction' AND m.deleted_at IS NULL AND m.content_json LIKE '%-default-scope-%' LIMIT 1"));
                markup.addBindValue(scopeRowId);
                if (!markup.exec() || !markup.next()) {
                    continue;
                }
                const QJsonArray points = QJsonDocument::fromJson(markup.value(0).toString().toUtf8()).object().value(QStringLiteral("points")).toArray();
                if (points.size() < 2) {
                    continue;
                }
                const QJsonObject first = points.at(0).toObject();
                const QJsonObject second = points.at(1).toObject();
                specifications.insert(QStringLiteral("scopeDefaultDirection"),
                                      QJsonObject{{QStringLiteral("x1"), first.value(QStringLiteral("x")).toDouble()},
                                                  {QStringLiteral("y1"), first.value(QStringLiteral("y")).toDouble()},
                                                  {QStringLiteral("x2"), second.value(QStringLiteral("x")).toDouble()},
                                                  {QStringLiteral("y2"), second.value(QStringLiteral("y")).toDouble()},
                                                  {QStringLiteral("sourcePage"), markup.value(1).toInt()}});
                QSqlQuery scopeFix(m_database);
                scopeFix.prepare(QStringLiteral("UPDATE scopes SET specifications_json=? WHERE id=?"));
                scopeFix.addBindValue(QString::fromUtf8(QJsonDocument(specifications).toJson(QJsonDocument::Compact)));
                scopeFix.addBindValue(scopeRowId);
                scopeFix.exec();
            }
        }
    }

    query.prepare(QStringLiteral("INSERT OR REPLACE INTO redbeam_meta(key, value) VALUES(?, ?)"));
    query.addBindValue(QStringLiteral("project_id"));
    query.addBindValue(m_projectId);
    if (!query.exec()) {
        if (error) {
            *error = sqlErrorText(query, QStringLiteral("store project identity"));
        }
        m_database.rollback();
        return false;
    }

    if (!m_database.commit()) {
        if (error) {
            *error = QStringLiteral("REDBEAM could not commit the project database migration: %1").arg(m_database.lastError().text());
        }
        return false;
    }
    return true;
}

bool RedbeamProjectStore::initializeCloudSafeState(QString *error)
{
    if (!QFileInfo::exists(m_portableDatabasePath)) {
        return publishPortableSnapshot(error);
    }

    const QString observedSnapshot = sha256ForFile(m_portableDatabasePath);
    const QString lastPublishedSnapshot = readSnapshotState();
    if (!lastPublishedSnapshot.isEmpty() && !observedSnapshot.isEmpty() && lastPublishedSnapshot != observedSnapshot) {
        m_recoveryReadOnly = true;
        m_recoveryDetails = {{QStringLiteral("reason"), QStringLiteral("portable_snapshot_conflict")},
                             {QStringLiteral("portablePath"), m_portableDatabasePath},
                             {QStringLiteral("lastPublishedSha256"), lastPublishedSnapshot},
                             {QStringLiteral("observedSha256"), observedSnapshot},
                             {QStringLiteral("localDatabasePath"), m_databasePath}};
        QSqlQuery readOnly(m_database);
        if (!readOnly.exec(QStringLiteral("PRAGMA query_only = ON"))) {
            if (error) *error = QStringLiteral("REDBEAM detected a portable snapshot conflict but could not enter recovery read-only mode: %1").arg(readOnly.lastError().text());
            return false;
        }
        return true;
    }
    if (lastPublishedSnapshot.isEmpty() && !observedSnapshot.isEmpty()) {
        return writeSnapshotState(observedSnapshot, error);
    }
    return true;
}

RedbeamCatalogResult RedbeamProjectStore::reconcileDocuments()
{
    if (!isOpen()) {
        return {false, 0, QStringLiteral("The project database is not open.")};
    }
    if (m_recoveryReadOnly) {
        return {false, 0, QStringLiteral("The project is open in recovery read-only mode; its file catalog was not changed.")};
    }
    return reconcileDocumentCatalog(m_rootPath, m_databasePath);
}

RedbeamCatalogResult RedbeamProjectStore::reconcileDocumentCatalog(const QString &rootPath, const QString &databasePath)
{
    RedbeamCatalogResult result;
    const QString connectionName = QStringLiteral("redbeam-catalog-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    database.setDatabaseName(databasePath);
    if (!database.open()) {
        result.error = database.lastError().text();
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
        return result;
    }

    {
        QSqlQuery pragma(database);
        pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));
    }

    struct ExistingDocument {
        QString id;
        QString relativePath;
        QString fingerprint;
        bool matched = false;
    };
    QList<ExistingDocument> existing;
    QHash<QString, int> existingByPath;
    QMultiHash<QString, int> existingByFingerprint;
    {
        QSqlQuery query(database);
        if (!query.exec(QStringLiteral("SELECT id, relative_path, content_fingerprint FROM documents"))) {
            result.error = query.lastError().text();
            database.close();
            database = QSqlDatabase();
            QSqlDatabase::removeDatabase(connectionName);
            return result;
        }
        while (query.next()) {
            ExistingDocument record{query.value(0).toString(), query.value(1).toString(), query.value(2).toString(), false};
            const int index = existing.size();
            existing.append(record);
            existingByPath.insert(record.relativePath, index);
            if (!record.fingerprint.isEmpty()) {
                existingByFingerprint.insert(record.fingerprint, index);
            }
        }
    }

    if (!database.transaction()) {
        result.error = database.lastError().text();
        database.close();
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
        return result;
    }

    const QString canonicalRoot = canonicalProjectRoot(rootPath);
    QDirIterator iterator(canonicalRoot, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    int documentCount = 0;
    while (iterator.hasNext()) {
        const QString absolutePath = iterator.next();
        const QString relativePath = normalizedRelativePath(canonicalRoot, absolutePath);
        if (relativePath == QLatin1String(".redbeam") || relativePath.startsWith(QLatin1String(".redbeam/"), Qt::CaseInsensitive)) {
            continue;
        }

        const QFileInfo info(absolutePath);
        const QString availability = availabilityForPath(absolutePath);
        QString fingerprint;
        if (availability == QLatin1String("local") && info.size() <= MaximumInitialFingerprintBytes) {
            fingerprint = sha256ForFile(absolutePath);
        }

        int existingIndex = existingByPath.value(relativePath, -1);
        if (existingIndex < 0 && !fingerprint.isEmpty()) {
            const QList<int> candidates = existingByFingerprint.values(fingerprint);
            for (const int candidate : candidates) {
                if (!existing[candidate].matched && !QFileInfo(QDir(canonicalRoot).filePath(existing[candidate].relativePath)).exists()) {
                    existingIndex = candidate;
                    break;
                }
            }
        }

        const QString id = existingIndex >= 0 ? existing[existingIndex].id : QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (existingIndex >= 0) {
            existing[existingIndex].matched = true;
        }

        const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        QSqlQuery query(database);
        query.prepare(QStringLiteral(
            "INSERT INTO documents(id, relative_path, display_name, kind, status, size_bytes, modified_at_observed, content_fingerprint, "
            "base_content_fingerprint, annotation_fingerprint, issue_date, file_date_hint, availability, preferred_working_copy, missing, created_at, updated_at) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, '', '', '', ?, ?, 0, 0, ?, ?) "
            "ON CONFLICT(id) DO UPDATE SET relative_path=excluded.relative_path, display_name=excluded.display_name, kind=excluded.kind, status=excluded.status, "
            "size_bytes=excluded.size_bytes, modified_at_observed=excluded.modified_at_observed, content_fingerprint=excluded.content_fingerprint, "
            "file_date_hint=excluded.file_date_hint, availability=excluded.availability, missing=0, updated_at=excluded.updated_at"));
        query.addBindValue(id);
        query.addBindValue(relativePath);
        query.addBindValue(info.fileName());
        query.addBindValue(classifyKind(relativePath));
        query.addBindValue(classifyStatus(relativePath));
        query.addBindValue(info.size());
        query.addBindValue(info.lastModified().toUTC().toString(Qt::ISODateWithMs));
        query.addBindValue(fingerprint);
        query.addBindValue(extractFileDateHint(relativePath));
        query.addBindValue(availability);
        query.addBindValue(now);
        query.addBindValue(now);
        if (!query.exec()) {
            result.error = sqlErrorText(query, QStringLiteral("catalog %1").arg(relativePath));
            database.rollback();
            database.close();
            database = QSqlDatabase();
            QSqlDatabase::removeDatabase(connectionName);
            return result;
        }
        ++documentCount;
    }

    QSqlQuery markMissing(database);
    markMissing.prepare(QStringLiteral("UPDATE documents SET missing=1, availability='unavailable', updated_at=? WHERE id=?"));
    for (const ExistingDocument &record : std::as_const(existing)) {
        if (record.matched) {
            continue;
        }
        markMissing.bindValue(0, QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        markMissing.bindValue(1, record.id);
        if (!markMissing.exec()) {
            result.error = sqlErrorText(markMissing, QStringLiteral("mark missing document"));
            database.rollback();
            database.close();
            database = QSqlDatabase();
            QSqlDatabase::removeDatabase(connectionName);
            return result;
        }
    }

    if (!database.commit()) {
        result.error = database.lastError().text();
    } else {
        result.ok = true;
        result.documentCount = documentCount;
    }
    database.close();
    database = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName);
    return result;
}

QList<RedbeamDocumentRecord> RedbeamProjectStore::documents(QString *error) const
{
    QList<RedbeamDocumentRecord> records;
    if (!isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return records;
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral(
            "SELECT id, relative_path, display_name, kind, status, size_bytes, modified_at_observed, content_fingerprint, base_content_fingerprint, "
            "annotation_fingerprint, issue_date, file_date_hint, availability, preferred_working_copy, missing FROM documents "
            "ORDER BY relative_path COLLATE NOCASE"))) {
        if (error) {
            *error = query.lastError().text();
        }
        return records;
    }

    while (query.next()) {
        RedbeamDocumentRecord record;
        record.id = query.value(0).toString();
        record.relativePath = query.value(1).toString();
        record.displayName = query.value(2).toString();
        record.kind = query.value(3).toString();
        record.status = query.value(4).toString();
        record.sizeBytes = query.value(5).toLongLong();
        record.modifiedAtObserved = QDateTime::fromString(query.value(6).toString(), Qt::ISODateWithMs);
        record.contentFingerprint = query.value(7).toString();
        record.baseContentFingerprint = query.value(8).toString();
        record.annotationFingerprint = query.value(9).toString();
        record.issueDate = query.value(10).toString();
        record.fileDateHint = query.value(11).toString();
        record.availability = query.value(12).toString();
        record.preferredWorkingCopy = query.value(13).toBool();
        record.missing = query.value(14).toBool();
        records.append(record);
    }
    return records;
}

bool RedbeamProjectStore::publishPortableSnapshot(QString *error)
{
    if (!isOpen()) {
        if (error) {
            *error = QStringLiteral("The project database is not open.");
        }
        return false;
    }
    if (m_recoveryReadOnly) {
        if (error) *error = QStringLiteral("The project is open in recovery read-only mode; no portable snapshot was published.");
        return false;
    }

    QSqlQuery checkpoint(m_database);
    if (!checkpoint.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"))) {
        if (error) {
            *error = sqlErrorText(checkpoint, QStringLiteral("checkpoint project database"));
        }
        return false;
    }
    checkpoint.finish();

    if (m_storageMode == RedbeamProjectStorageMode::LocalFolder) {
        return true;
    }

    const QString temporaryDatabase = QDir(QFileInfo(m_databasePath).absolutePath())
                                          .filePath(QStringLiteral("portable-%1.db").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    QSqlQuery vacuum(m_database);
    if (!vacuum.exec(QStringLiteral("VACUUM INTO '%1'").arg(escapedSqlString(QDir::fromNativeSeparators(temporaryDatabase))))) {
        if (error) {
            *error = sqlErrorText(vacuum, QStringLiteral("create portable project snapshot"));
        }
        return false;
    }

    QFile source(temporaryDatabase);
    QSaveFile destination(m_portableDatabasePath);
    bool copied = source.open(QIODevice::ReadOnly) && destination.open(QIODevice::WriteOnly);
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (copied) {
        const qint64 read = source.read(buffer.data(), buffer.size());
        if (read < 0) {
            copied = false;
            break;
        }
        if (read == 0) {
            break;
        }
        if (destination.write(buffer.constData(), read) != read) {
            copied = false;
            break;
        }
    }
    if (copied) {
        copied = destination.commit();
    }
    source.close();
    QFile::remove(temporaryDatabase);

    if (!copied) {
        destination.cancelWriting();
        if (error) {
            *error = QStringLiteral("REDBEAM could not publish the portable project snapshot.");
        }
        return false;
    }

    const QString fingerprint = sha256ForFile(m_portableDatabasePath);
    return !fingerprint.isEmpty() && writeSnapshotState(fingerprint, error);
}

bool RedbeamProjectStore::writeSnapshotState(const QString &snapshotFingerprint, QString *error) const
{
    if (m_localStatePath.isEmpty()) {
        return true;
    }
    QSaveFile stateFile(m_localStatePath);
    QJsonObject state;
    state.insert(QStringLiteral("projectId"), m_projectId);
    state.insert(QStringLiteral("snapshotSha256"), snapshotFingerprint);
    state.insert(QStringLiteral("publishedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    if (!stateFile.open(QIODevice::WriteOnly) || stateFile.write(QJsonDocument(state).toJson(QJsonDocument::Indented)) < 0 || !stateFile.commit()) {
        if (error) {
            *error = QStringLiteral("REDBEAM could not record portable snapshot state.");
        }
        return false;
    }
    return true;
}

QString RedbeamProjectStore::readSnapshotState() const
{
    QFile stateFile(m_localStatePath);
    if (!stateFile.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument state = QJsonDocument::fromJson(stateFile.readAll());
    return state.object().value(QStringLiteral("snapshotSha256")).toString();
}

QObject *RedbeamProjectRegistry::ownerForProject(const QString &rootPath)
{
    QMutexLocker locker(&projectOwnersMutex());
    return projectOwners().value(registryKey(rootPath));
}

bool RedbeamProjectRegistry::registerProject(const QString &rootPath, QObject *owner, QObject **existingOwner)
{
    if (!owner) {
        return false;
    }
    const QString key = registryKey(rootPath);
    {
        QMutexLocker locker(&projectOwnersMutex());
        QObject *existing = projectOwners().value(key);
        if (existing && existing != owner) {
            if (existingOwner) {
                *existingOwner = existing;
            }
            return false;
        }
        projectOwners().insert(key, owner);
    }

    QObject::connect(owner, &QObject::destroyed, [owner]() {
        RedbeamProjectRegistry::unregisterOwner(owner);
    });
    return true;
}

void RedbeamProjectRegistry::unregisterOwner(QObject *owner)
{
    QMutexLocker locker(&projectOwnersMutex());
    auto iterator = projectOwners().begin();
    while (iterator != projectOwners().end()) {
        if (iterator.value().isNull() || iterator.value() == owner) {
            iterator = projectOwners().erase(iterator);
        } else {
            ++iterator;
        }
    }
}

void RedbeamProjectRegistry::clearForTests()
{
    QMutexLocker locker(&projectOwnersMutex());
    projectOwners().clear();
}
