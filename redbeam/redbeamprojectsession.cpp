/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamprojectsession.h"

#include <cmath>

#include <QDateTime>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSet>
#include <QUuid>

namespace
{
QString uuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString nowUtc()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

QString jsonText(const QJsonValue &value)
{
    if (value.isArray()) {
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    }
    return QString::fromUtf8(QJsonDocument(value.isObject() ? value.toObject() : QJsonObject()).toJson(QJsonDocument::Compact));
}

QJsonValue parsedJson(const QVariant &value, const QJsonValue &fallback = QJsonObject())
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(value.toByteArray(), &error);
    if (error.error != QJsonParseError::NoError) {
        return fallback;
    }
    if (document.isArray()) {
        return document.array();
    }
    if (document.isObject()) {
        return document.object();
    }
    return fallback;
}

RedbeamCommandResult commandFailure(const QString &code, const QString &message)
{
    return {false, code, message};
}

RedbeamQueryResult queryFailure(const QString &code, const QString &message)
{
    return {false, code, message};
}

QString requiredString(const QJsonObject &object, const QString &key, QString *error)
{
    const QString value = object.value(key).toString().trimmed();
    if (value.isEmpty() && error) {
        *error = QStringLiteral("%1 is required.").arg(key);
    }
    return value;
}

bool executePrepared(QSqlQuery &query, QString *error)
{
    if (query.exec()) {
        return true;
    }
    if (error) {
        *error = query.lastError().text();
    }
    return false;
}

RedbeamCommandType commandTypeFromName(const QString &name, bool *ok)
{
    static const QHash<QString, RedbeamCommandType> types = {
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
        {QStringLiteral("export_artifact"), RedbeamCommandType::ExportArtifact},
    };
    const auto iterator = types.constFind(name);
    if (iterator == types.cend()) {
        if (ok) {
            *ok = false;
        }
        return RedbeamCommandType::CreateScope;
    }
    if (ok) {
        *ok = true;
    }
    return iterator.value();
}

bool isReviewCommand(RedbeamCommandType type)
{
    return type == RedbeamCommandType::ProposeChangeSet || type == RedbeamCommandType::AcceptChangeSet || type == RedbeamCommandType::RejectChangeSet
        || type == RedbeamCommandType::ReviseChangeSet;
}

bool ensureEntity(QSqlDatabase database, const QString &table, const QString &id, QString *error)
{
    static const QSet<QString> allowedTables = {
        QStringLiteral("documents"), QStringLiteral("pages"), QStringLiteral("estimates"), QStringLiteral("scopes"), QStringLiteral("markups"),
        QStringLiteral("calculation_runs"), QStringLiteral("tasks"), QStringLiteral("artifacts"), QStringLiteral("jobs"),
    };
    if (!allowedTables.contains(table) || id.isEmpty()) {
        if (error) {
            *error = QStringLiteral("A valid entity identifier is required.");
        }
        return false;
    }
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT 1 FROM %1 WHERE id=?").arg(table));
    query.addBindValue(id);
    if (!query.exec() || !query.next()) {
        if (error) {
            *error = QStringLiteral("The referenced %1 does not exist.").arg(table);
        }
        return false;
    }
    return true;
}

QString defaultEstimateId(QSqlDatabase database)
{
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("SELECT id FROM estimates WHERE state='working' ORDER BY updated_at DESC, created_at DESC LIMIT 1")) || !query.next()) {
        return {};
    }
    return query.value(0).toString();
}

struct AppliedCommand {
    bool ok = false;
    QString errorCode;
    QString errorMessage;
    QString entityType;
    QString entityId;
    QJsonObject data;
};

AppliedCommand applyImmediate(QSqlDatabase database, const RedbeamCommand &command)
{
    AppliedCommand result;
    const QJsonObject payload = command.payload;
    const QString timestamp = nowUtc();
    QString validationError;
    QSqlQuery query(database);

    switch (command.type) {
    case RedbeamCommandType::CreateEstimate: {
        const QString name = requiredString(payload, QStringLiteral("name"), &validationError);
        if (name.isEmpty()) {
            return {false, QStringLiteral("RB_ESTIMATE_INVALID"), validationError};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        query.prepare(QStringLiteral(
            "INSERT INTO estimates(id, name, state, notes_json, created_at, updated_at) VALUES(?, ?, 'working', ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(name);
        query.addBindValue(jsonText(payload.value(QStringLiteral("notes"))));
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_ESTIMATE_CREATE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("estimate"), id};
        result.data.insert(QStringLiteral("scopeCount"), 0);
        break;
    }
    case RedbeamCommandType::CopyEstimate: {
        const QString sourceEstimateId = requiredString(payload, QStringLiteral("sourceEstimateId"), &validationError);
        const QString name = requiredString(payload, QStringLiteral("name"), &validationError);
        if (sourceEstimateId.isEmpty() || name.isEmpty()) {
            return {false, QStringLiteral("RB_ESTIMATE_COPY_INVALID"), validationError};
        }
        if (!ensureEntity(database, QStringLiteral("estimates"), sourceEstimateId, &validationError)) {
            return {false, QStringLiteral("RB_ESTIMATE_NOT_FOUND"), validationError};
        }

        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        query.prepare(QStringLiteral(
            "INSERT INTO estimates(id, name, state, source_estimate_id, notes_json, created_at, updated_at) "
            "SELECT ?, ?, 'working', id, notes_json, ?, ? FROM estimates WHERE id=?"));
        query.addBindValue(id);
        query.addBindValue(name);
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        query.addBindValue(sourceEstimateId);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_ESTIMATE_COPY_FAILED");
            return result;
        }

        QSqlQuery sourceScopes(database);
        sourceScopes.prepare(QStringLiteral(
            "SELECT s.id, s.label, s.scope_type, s.color, s.specifications_json, es.position "
            "FROM estimate_scopes es JOIN scopes s ON s.id=es.scope_id "
            "WHERE es.estimate_id=? AND s.archived_at IS NULL ORDER BY es.position, s.created_at"));
        sourceScopes.addBindValue(sourceEstimateId);
        if (!sourceScopes.exec()) {
            return {false, QStringLiteral("RB_ESTIMATE_COPY_FAILED"), sourceScopes.lastError().text()};
        }
        QJsonArray scopesToCopy;
        while (sourceScopes.next()) {
            scopesToCopy.append(QJsonObject{{QStringLiteral("sourceScopeId"), sourceScopes.value(0).toString()},
                                            {QStringLiteral("label"), sourceScopes.value(1).toString()},
                                            {QStringLiteral("scopeType"), sourceScopes.value(2).toString()},
                                            {QStringLiteral("color"), sourceScopes.value(3).toString()},
                                            {QStringLiteral("specificationsJson"), sourceScopes.value(4).toString()},
                                            {QStringLiteral("position"), sourceScopes.value(5).toInt()}});
        }

        int copiedScopeCount = 0;
        for (const QJsonValue &value : std::as_const(scopesToCopy)) {
            const QJsonObject source = value.toObject();
            const QString copiedScopeId = uuid();
            QSqlQuery insertScope(database);
            insertScope.prepare(QStringLiteral(
                "INSERT INTO scopes(id, label, scope_type, color, specifications_json, created_at, updated_at) VALUES(?, ?, ?, ?, ?, ?, ?)"));
            insertScope.addBindValue(copiedScopeId);
            insertScope.addBindValue(source.value(QStringLiteral("label")).toString());
            insertScope.addBindValue(source.value(QStringLiteral("scopeType")).toString());
            insertScope.addBindValue(source.value(QStringLiteral("color")).toString());
            insertScope.addBindValue(source.value(QStringLiteral("specificationsJson")).toString());
            insertScope.addBindValue(timestamp);
            insertScope.addBindValue(timestamp);
            if (!executePrepared(insertScope, &result.errorMessage)) {
                result.errorCode = QStringLiteral("RB_ESTIMATE_SCOPE_COPY_FAILED");
                return result;
            }
            QSqlQuery link(database);
            link.prepare(QStringLiteral(
                "INSERT INTO estimate_scopes(estimate_id, scope_id, copied_from_scope_id, position, created_at) VALUES(?, ?, ?, ?, ?)"));
            link.addBindValue(id);
            link.addBindValue(copiedScopeId);
            link.addBindValue(source.value(QStringLiteral("sourceScopeId")).toString());
            link.addBindValue(source.value(QStringLiteral("position")).toInt());
            link.addBindValue(timestamp);
            if (!executePrepared(link, &result.errorMessage)) {
                result.errorCode = QStringLiteral("RB_ESTIMATE_SCOPE_COPY_FAILED");
                return result;
            }
            ++copiedScopeCount;
        }
        result = {true, {}, {}, QStringLiteral("estimate"), id};
        result.data.insert(QStringLiteral("sourceEstimateId"), sourceEstimateId);
        result.data.insert(QStringLiteral("scopeCount"), copiedScopeCount);
        break;
    }
    case RedbeamCommandType::CreateScope: {
        const QString label = requiredString(payload, QStringLiteral("label"), &validationError);
        const QString scopeType = requiredString(payload, QStringLiteral("scopeType"), &validationError);
        static const QSet<QString> supportedTypes = {
            QStringLiteral("baffle"), QStringLiteral("baffle_cassette"), QStringLiteral("panels"), QStringLiteral("planks"), QStringLiteral("custom_assembly"),
        };
        if (label.isEmpty() || !supportedTypes.contains(scopeType)) {
            return {false,
                    QStringLiteral("RB_SCOPE_INVALID"),
                    label.isEmpty() ? validationError : QStringLiteral("scopeType is not supported.")};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        const QString estimateId = payload.value(QStringLiteral("estimateId")).toString(defaultEstimateId(database));
        if (!ensureEntity(database, QStringLiteral("estimates"), estimateId, &validationError)) {
            return {false, QStringLiteral("RB_ESTIMATE_NOT_FOUND"), validationError};
        }
        query.prepare(QStringLiteral(
            "INSERT INTO scopes(id, label, scope_type, color, specifications_json, created_at, updated_at) VALUES(?, ?, ?, ?, ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(label);
        query.addBindValue(scopeType);
        query.addBindValue(payload.value(QStringLiteral("color")).toString(QStringLiteral("#4C8DFF")));
        query.addBindValue(jsonText(payload.value(QStringLiteral("specifications"))));
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_SCOPE_CREATE_FAILED");
            return result;
        }
        query.prepare(QStringLiteral(
            "INSERT INTO estimate_scopes(estimate_id, scope_id, position, created_at) "
            "VALUES(?, ?, (SELECT COUNT(*) FROM estimate_scopes WHERE estimate_id=?), ?)"));
        query.addBindValue(estimateId);
        query.addBindValue(id);
        query.addBindValue(estimateId);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_SCOPE_ESTIMATE_LINK_FAILED");
            return result;
        }
        query.prepare(QStringLiteral("UPDATE estimates SET updated_at=? WHERE id=?"));
        query.addBindValue(timestamp);
        query.addBindValue(estimateId);
        executePrepared(query, nullptr);
        result = {true, {}, {}, QStringLiteral("scope"), id};
        result.data.insert(QStringLiteral("estimateId"), estimateId);
        break;
    }
    case RedbeamCommandType::UpdateScopeSpecifications: {
        const QString id = requiredString(payload, QStringLiteral("scopeId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("scopes"), id, &validationError) || !payload.value(QStringLiteral("specifications")).isObject()) {
            return {false, QStringLiteral("RB_SCOPE_INVALID"), validationError.isEmpty() ? QStringLiteral("specifications must be an object.") : validationError};
        }
        const QString requestedType = payload.value(QStringLiteral("scopeType")).toString();
        static const QSet<QString> supportedTypes = {
            QStringLiteral("baffle"), QStringLiteral("baffle_cassette"), QStringLiteral("panels"), QStringLiteral("planks"), QStringLiteral("custom_assembly"),
        };
        if (!requestedType.isEmpty() && !supportedTypes.contains(requestedType)) {
            return {false, QStringLiteral("RB_SCOPE_INVALID"), QStringLiteral("scopeType is not supported.")};
        }
        query.prepare(QStringLiteral(
            "UPDATE scopes SET specifications_json=?, label=COALESCE(NULLIF(?, ''), label), color=COALESCE(NULLIF(?, ''), color), "
            "scope_type=COALESCE(NULLIF(?, ''), scope_type), updated_at=? WHERE id=?"));
        query.addBindValue(jsonText(payload.value(QStringLiteral("specifications"))));
        query.addBindValue(payload.value(QStringLiteral("label")).toString());
        query.addBindValue(payload.value(QStringLiteral("color")).toString());
        query.addBindValue(requestedType);
        query.addBindValue(timestamp);
        query.addBindValue(id);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_SCOPE_UPDATE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("scope"), id};
        break;
    }
    case RedbeamCommandType::ArchiveScope: {
        const QString id = requiredString(payload, QStringLiteral("scopeId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("scopes"), id, &validationError)) {
            return {false, QStringLiteral("RB_SCOPE_NOT_FOUND"), validationError};
        }
        query.prepare(QStringLiteral("UPDATE scopes SET archived_at=?, updated_at=? WHERE id=?"));
        query.addBindValue(payload.value(QStringLiteral("archived")).toBool(true) ? timestamp : QVariant());
        query.addBindValue(timestamp);
        query.addBindValue(id);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_SCOPE_ARCHIVE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("scope"), id};
        break;
    }
    case RedbeamCommandType::SetPageCalibration: {
        const QString documentId = requiredString(payload, QStringLiteral("documentId"), &validationError);
        const QString pageId = requiredString(payload, QStringLiteral("pageId"), &validationError);
        const double value = payload.value(QStringLiteral("feetPerPdfPoint")).toDouble();
        if (!ensureEntity(database, QStringLiteral("documents"), documentId, &validationError)
            || !ensureEntity(database, QStringLiteral("pages"), pageId, &validationError) || value <= 0.0) {
            return {false,
                    QStringLiteral("RB_CALIBRATION_INVALID"),
                    value <= 0.0 ? QStringLiteral("feetPerPdfPoint must be greater than zero.") : validationError};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        query.prepare(QStringLiteral(
            "INSERT INTO calibrations(id, document_id, page_id, feet_per_pdf_point, source, created_at, updated_at) VALUES(?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(document_id, page_id) DO UPDATE SET feet_per_pdf_point=excluded.feet_per_pdf_point, source=excluded.source, updated_at=excluded.updated_at"));
        query.addBindValue(id);
        query.addBindValue(documentId);
        query.addBindValue(pageId);
        query.addBindValue(value);
        query.addBindValue(payload.value(QStringLiteral("source")).toString(redbeamCommandOriginName(command.origin)));
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_CALIBRATION_SAVE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("calibration"), id};
        break;
    }
    case RedbeamCommandType::CreateMarkup: {
        const QString documentId = requiredString(payload, QStringLiteral("documentId"), &validationError);
        const QString pageId = requiredString(payload, QStringLiteral("pageId"), &validationError);
        const QString kind = requiredString(payload, QStringLiteral("kind"), &validationError);
        if (!ensureEntity(database, QStringLiteral("documents"), documentId, &validationError)
            || !ensureEntity(database, QStringLiteral("pages"), pageId, &validationError) || kind.isEmpty() || !payload.value(QStringLiteral("geometry")).isObject()) {
            return {false, QStringLiteral("RB_MARKUP_INVALID"), validationError.isEmpty() ? QStringLiteral("geometry must be an object.") : validationError};
        }
        const QString scopeId = payload.value(QStringLiteral("scopeId")).toString();
        if (!scopeId.isEmpty() && !ensureEntity(database, QStringLiteral("scopes"), scopeId, &validationError)) {
            return {false, QStringLiteral("RB_SCOPE_NOT_FOUND"), validationError};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        query.prepare(QStringLiteral(
            "INSERT INTO markups(id, document_id, page_id, scope_id, kind, geometry_json, style_json, content_json, origin, review_state, created_by, created_at, updated_at) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, 'accepted', ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(documentId);
        query.addBindValue(pageId);
        query.addBindValue(scopeId.isEmpty() ? QVariant() : QVariant(scopeId));
        query.addBindValue(kind);
        query.addBindValue(jsonText(payload.value(QStringLiteral("geometry"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("style"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("content"))));
        query.addBindValue(redbeamCommandOriginName(command.origin));
        query.addBindValue(command.actorId);
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_MARKUP_CREATE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("markup"), id};
        break;
    }
    case RedbeamCommandType::UpdateMarkup: {
        const QString id = requiredString(payload, QStringLiteral("markupId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("markups"), id, &validationError)) {
            return {false, QStringLiteral("RB_MARKUP_NOT_FOUND"), validationError};
        }
        QSqlQuery current(database);
        current.prepare(QStringLiteral("SELECT geometry_json, style_json, content_json FROM markups WHERE id=?"));
        current.addBindValue(id);
        if (!current.exec() || !current.next()) {
            return {false, QStringLiteral("RB_MARKUP_NOT_FOUND"), QStringLiteral("The markup does not exist.")};
        }
        const QString geometry = payload.value(QStringLiteral("geometry")).isObject() ? jsonText(payload.value(QStringLiteral("geometry"))) : current.value(0).toString();
        const QString style = payload.value(QStringLiteral("style")).isObject() ? jsonText(payload.value(QStringLiteral("style"))) : current.value(1).toString();
        const QString content = payload.value(QStringLiteral("content")).isObject() ? jsonText(payload.value(QStringLiteral("content"))) : current.value(2).toString();
        query.prepare(QStringLiteral("UPDATE markups SET geometry_json=?, style_json=?, content_json=?, updated_at=? WHERE id=? AND deleted_at IS NULL"));
        query.addBindValue(geometry);
        query.addBindValue(style);
        query.addBindValue(content);
        query.addBindValue(timestamp);
        query.addBindValue(id);
        if (!executePrepared(query, &result.errorMessage) || query.numRowsAffected() != 1) {
            result.errorCode = QStringLiteral("RB_MARKUP_UPDATE_FAILED");
            if (result.errorMessage.isEmpty()) result.errorMessage = QStringLiteral("Deleted markups cannot be edited.");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("markup"), id};
        break;
    }
    case RedbeamCommandType::AssignMarkup: {
        const QString id = requiredString(payload, QStringLiteral("markupId"), &validationError);
        const QString scopeId = payload.value(QStringLiteral("scopeId")).toString();
        if (!ensureEntity(database, QStringLiteral("markups"), id, &validationError)
            || (!scopeId.isEmpty() && !ensureEntity(database, QStringLiteral("scopes"), scopeId, &validationError))) {
            return {false, QStringLiteral("RB_ASSIGNMENT_INVALID"), validationError};
        }
        query.prepare(QStringLiteral("UPDATE markups SET scope_id=?, updated_at=? WHERE id=? AND deleted_at IS NULL"));
        query.addBindValue(scopeId.isEmpty() ? QVariant() : QVariant(scopeId));
        query.addBindValue(timestamp);
        query.addBindValue(id);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_ASSIGNMENT_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("markup"), id};
        break;
    }
    case RedbeamCommandType::DeleteMarkup:
    case RedbeamCommandType::RestoreMarkup: {
        const QString id = requiredString(payload, QStringLiteral("markupId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("markups"), id, &validationError)) {
            return {false, QStringLiteral("RB_MARKUP_NOT_FOUND"), validationError};
        }
        query.prepare(QStringLiteral("UPDATE markups SET deleted_at=?, updated_at=? WHERE id=?"));
        query.addBindValue(command.type == RedbeamCommandType::DeleteMarkup ? QVariant(timestamp) : QVariant());
        query.addBindValue(timestamp);
        query.addBindValue(id);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_MARKUP_DELETE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("markup"), id};
        break;
    }
    case RedbeamCommandType::RunScopeCalculation: {
        const QString scopeId = requiredString(payload, QStringLiteral("scopeId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("scopes"), scopeId, &validationError)) {
            return {false, QStringLiteral("RB_SCOPE_NOT_FOUND"), validationError};
        }
        QJsonObject specifications = payload.value(QStringLiteral("specificationsSnapshot")).toObject();
        if (specifications.isEmpty()) {
            QSqlQuery scopeQuery(database);
            scopeQuery.prepare(QStringLiteral("SELECT specifications_json FROM scopes WHERE id=?"));
            scopeQuery.addBindValue(scopeId);
            if (scopeQuery.exec() && scopeQuery.next()) {
                specifications = parsedJson(scopeQuery.value(0)).toObject();
            }
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        const bool accepted = payload.value(QStringLiteral("accepted")).toBool(false);
        query.prepare(QStringLiteral(
            "INSERT INTO calculation_runs(id, scope_id, state, engine_version, specifications_snapshot_json, calibration_snapshot_json, "
            "source_snapshot_json, geometry_snapshot_json, warnings_json, formulas_json, result_summary_json, accepted_at, created_at, updated_at) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(scopeId);
        query.addBindValue(accepted ? QStringLiteral("accepted") : QStringLiteral("draft"));
        query.addBindValue(payload.value(QStringLiteral("engineVersion")).toString(QStringLiteral("redbeam-core-1")));
        query.addBindValue(jsonText(specifications));
        query.addBindValue(jsonText(payload.value(QStringLiteral("calibrationSnapshot"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("sourceSnapshot"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("geometrySnapshot"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("warnings"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("formulas"))));
        query.addBindValue(jsonText(payload.value(QStringLiteral("resultSummary"))));
        query.addBindValue(accepted ? QVariant(timestamp) : QVariant());
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_CALCULATION_SAVE_FAILED");
            return result;
        }
        const QJsonArray quantities = payload.value(QStringLiteral("quantities")).toArray();
        for (const QJsonValue &value : quantities) {
            const QJsonObject item = value.toObject();
            QSqlQuery quantity(database);
            quantity.prepare(QStringLiteral(
                "INSERT INTO quantity_results(id, calculation_run_id, item_key, label, quantity, unit, details_json) VALUES(?, ?, ?, ?, ?, ?, ?)"));
            quantity.addBindValue(uuid());
            quantity.addBindValue(id);
            quantity.addBindValue(item.value(QStringLiteral("key")).toString(uuid()));
            quantity.addBindValue(item.value(QStringLiteral("label")).toString());
            quantity.addBindValue(item.value(QStringLiteral("quantity")).toDouble());
            quantity.addBindValue(item.value(QStringLiteral("unit")).toString());
            quantity.addBindValue(jsonText(item.value(QStringLiteral("details"))));
            if (!executePrepared(quantity, &result.errorMessage)) {
                result.errorCode = QStringLiteral("RB_CALCULATION_SAVE_FAILED");
                return result;
            }
        }
        const QJsonArray layoutComponents = payload.value(QStringLiteral("layoutComponents")).toArray();
        for (const QJsonValue &value : layoutComponents) {
            QJsonObject component = value.toObject();
            const QString documentId = component.take(QStringLiteral("documentId")).toString();
            const QString pageId = component.take(QStringLiteral("pageId")).toString();
            const QString kind = component.take(QStringLiteral("componentKind")).toString();
            const QJsonObject geometry = component.take(QStringLiteral("geometry")).toObject();
            component.remove(QStringLiteral("pageNumber"));
            if (kind.isEmpty() || geometry.isEmpty()) {
                result.errorCode = QStringLiteral("RB_CALCULATION_LAYOUT_INVALID");
                result.errorMessage = QStringLiteral("Every layout component requires a kind and geometry.");
                return result;
            }
            if ((!documentId.isEmpty() && !ensureEntity(database, QStringLiteral("documents"), documentId, &validationError))
                || (!pageId.isEmpty() && !ensureEntity(database, QStringLiteral("pages"), pageId, &validationError))) {
                return {false, QStringLiteral("RB_CALCULATION_LAYOUT_INVALID"), validationError};
            }
            QSqlQuery layout(database);
            layout.prepare(QStringLiteral(
                "INSERT INTO layout_components(id, calculation_run_id, document_id, page_id, component_kind, geometry_json, properties_json, frozen) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, 0)"));
            layout.addBindValue(uuid());
            layout.addBindValue(id);
            layout.addBindValue(documentId.isEmpty() ? QVariant() : QVariant(documentId));
            layout.addBindValue(pageId.isEmpty() ? QVariant() : QVariant(pageId));
            layout.addBindValue(kind);
            layout.addBindValue(jsonText(geometry));
            layout.addBindValue(jsonText(component));
            if (!executePrepared(layout, &result.errorMessage)) {
                result.errorCode = QStringLiteral("RB_CALCULATION_SAVE_FAILED");
                return result;
            }
        }
        result = {true, {}, {}, QStringLiteral("calculation"), id};
        break;
    }
    case RedbeamCommandType::FreezeLayout: {
        const QString calculationId = requiredString(payload, QStringLiteral("calculationId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("calculation_runs"), calculationId, &validationError)) {
            return {false, QStringLiteral("RB_CALCULATION_NOT_FOUND"), validationError};
        }
        query.prepare(QStringLiteral("UPDATE layout_components SET frozen=1 WHERE calculation_run_id=?"));
        query.addBindValue(calculationId);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_LAYOUT_FREEZE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("calculation"), calculationId};
        break;
    }
    case RedbeamCommandType::CreateTask: {
        const QString title = requiredString(payload, QStringLiteral("title"), &validationError);
        if (title.isEmpty()) {
            return {false, QStringLiteral("RB_TASK_INVALID"), validationError};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        query.prepare(QStringLiteral("INSERT INTO tasks(id, title, state, created_by, created_at, updated_at) VALUES(?, ?, 'open', ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(title);
        query.addBindValue(command.actorId);
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_TASK_CREATE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("task"), id};
        break;
    }
    case RedbeamCommandType::SubmitTaskMessage: {
        const QString taskId = requiredString(payload, QStringLiteral("taskId"), &validationError);
        if (!ensureEntity(database, QStringLiteral("tasks"), taskId, &validationError)) {
            return {false, QStringLiteral("RB_TASK_NOT_FOUND"), validationError};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        query.prepare(QStringLiteral("INSERT INTO messages(id, task_id, role, content_json, provider, created_at) VALUES(?, ?, ?, ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(taskId);
        query.addBindValue(payload.value(QStringLiteral("role")).toString(QStringLiteral("user")));
        query.addBindValue(jsonText(payload.value(QStringLiteral("content"))));
        query.addBindValue(payload.value(QStringLiteral("provider")).toString());
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_MESSAGE_CREATE_FAILED");
            return result;
        }
        const QJsonArray contextReferences = payload.value(QStringLiteral("contextReferences")).toArray();
        int contextOrdinal = 0;
        for (const QJsonValue &value : contextReferences) {
            const QJsonObject reference = value.toObject();
            const QList<QPair<QString, QString>> identities = {
                {QStringLiteral("documentId"), QStringLiteral("documents")},
                {QStringLiteral("pageId"), QStringLiteral("pages")},
                {QStringLiteral("markupId"), QStringLiteral("markups")},
                {QStringLiteral("scopeId"), QStringLiteral("scopes")},
            };
            for (const auto &identity : identities) {
                const QString entityId = reference.value(identity.first).toString();
                if (!entityId.isEmpty() && !ensureEntity(database, identity.second, entityId, &validationError)) {
                    return {false, QStringLiteral("RB_CONTEXT_REFERENCE_INVALID"), validationError};
                }
            }
            query.prepare(QStringLiteral(
                "INSERT INTO context_references(id, task_id, message_id, document_id, page_id, markup_id, scope_id, content_fingerprint, region_json, label, created_at) "
                "VALUES(?, ?, ?, NULLIF(?, ''), NULLIF(?, ''), NULLIF(?, ''), NULLIF(?, ''), ?, ?, ?, ?)"));
            query.addBindValue(reference.value(QStringLiteral("id")).toString(uuid()));
            query.addBindValue(taskId);
            query.addBindValue(id);
            query.addBindValue(reference.value(QStringLiteral("documentId")).toString());
            query.addBindValue(reference.value(QStringLiteral("pageId")).toString());
            query.addBindValue(reference.value(QStringLiteral("markupId")).toString());
            query.addBindValue(reference.value(QStringLiteral("scopeId")).toString());
            query.addBindValue(reference.value(QStringLiteral("contentFingerprint")).toString());
            query.addBindValue(jsonText(reference.value(QStringLiteral("region"))));
            query.addBindValue(reference.value(QStringLiteral("label")).toString(QStringLiteral("Context %1").arg(++contextOrdinal)));
            query.addBindValue(timestamp);
            if (!executePrepared(query, &result.errorMessage)) {
                result.errorCode = QStringLiteral("RB_CONTEXT_REFERENCE_CREATE_FAILED");
                return result;
            }
        }
        query.prepare(QStringLiteral("UPDATE tasks SET updated_at=? WHERE id=?"));
        query.addBindValue(timestamp);
        query.addBindValue(taskId);
        executePrepared(query, nullptr);
        result = {true, {}, {}, QStringLiteral("message"), id};
        result.data.insert(QStringLiteral("taskId"), taskId);
        break;
    }
    case RedbeamCommandType::GenerateArtifact: {
        const QString title = requiredString(payload, QStringLiteral("title"), &validationError);
        const QString artifactType = requiredString(payload, QStringLiteral("artifactType"), &validationError);
        if (title.isEmpty() || artifactType.isEmpty()) {
            return {false, QStringLiteral("RB_ARTIFACT_INVALID"), validationError};
        }
        const QString id = payload.value(QStringLiteral("id")).toString(uuid());
        const QString taskId = payload.value(QStringLiteral("taskId")).toString();
        if (!taskId.isEmpty() && !ensureEntity(database, QStringLiteral("tasks"), taskId, &validationError)) {
            return {false, QStringLiteral("RB_TASK_NOT_FOUND"), validationError};
        }
        const QString initialState = payload.value(QStringLiteral("initialState")).toString(QStringLiteral("draft"));
        const QSet<QString> allowedStates{QStringLiteral("draft"), QStringLiteral("under_review"), QStringLiteral("accepted_pending_save")};
        if (!allowedStates.contains(initialState)) {
            return {false, QStringLiteral("RB_ARTIFACT_STATE_INVALID"), QStringLiteral("The requested artifact state is not supported.")};
        }
        query.prepare(QStringLiteral(
            "INSERT INTO artifacts(id, task_id, artifact_type, title, state, managed_path, metadata_json, created_at, updated_at) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(taskId.isEmpty() ? QVariant() : QVariant(taskId));
        query.addBindValue(artifactType);
        query.addBindValue(title);
        query.addBindValue(initialState);
        query.addBindValue(payload.value(QStringLiteral("managedPath")).toString());
        query.addBindValue(jsonText(payload.value(QStringLiteral("metadata"))));
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_ARTIFACT_CREATE_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("artifact"), id};
        break;
    }
    case RedbeamCommandType::ExportArtifact: {
        const QString artifactId = requiredString(payload, QStringLiteral("artifactId"), &validationError);
        const QString destination = requiredString(payload, QStringLiteral("destinationPath"), &validationError);
        if (!ensureEntity(database, QStringLiteral("artifacts"), artifactId, &validationError)) {
            return {false, QStringLiteral("RB_ARTIFACT_NOT_FOUND"), validationError};
        }
        if (destination.isEmpty() || !payload.value(QStringLiteral("confirmedWritten")).toBool(false)) {
            return {false, QStringLiteral("RB_SAVE_CONFIRMATION_REQUIRED"), QStringLiteral("A confirmed Save As destination is required before export is recorded.")};
        }
        const QString id = uuid();
        query.prepare(QStringLiteral(
            "INSERT INTO artifact_exports(id, artifact_id, destination_path, content_fingerprint, state, created_at, completed_at) "
            "VALUES(?, ?, ?, ?, 'exported', ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(artifactId);
        query.addBindValue(QDir::cleanPath(destination));
        query.addBindValue(payload.value(QStringLiteral("contentFingerprint")).toString());
        query.addBindValue(timestamp);
        query.addBindValue(timestamp);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_ARTIFACT_EXPORT_FAILED");
            return result;
        }
        query.prepare(QStringLiteral("UPDATE artifacts SET state='exported', updated_at=? WHERE id=?"));
        query.addBindValue(timestamp);
        query.addBindValue(artifactId);
        if (!executePrepared(query, &result.errorMessage)) {
            result.errorCode = QStringLiteral("RB_ARTIFACT_EXPORT_FAILED");
            return result;
        }
        result = {true, {}, {}, QStringLiteral("artifact"), artifactId};
        result.data.insert(QStringLiteral("exportId"), id);
        break;
    }
    case RedbeamCommandType::ProposeChangeSet:
    case RedbeamCommandType::AcceptChangeSet:
    case RedbeamCommandType::RejectChangeSet:
    case RedbeamCommandType::ReviseChangeSet:
        return {false, QStringLiteral("RB_INTERNAL_COMMAND"), QStringLiteral("Review commands are handled by the command bus.")};
    }

    result.data.insert(QStringLiteral("entityType"), result.entityType);
    result.data.insert(QStringLiteral("entityId"), result.entityId);
    return result;
}

QJsonObject scopeRow(QSqlQuery &query)
{
    QJsonObject scope;
    scope.insert(QStringLiteral("id"), query.value(0).toString());
    scope.insert(QStringLiteral("label"), query.value(1).toString());
    scope.insert(QStringLiteral("scopeType"), query.value(2).toString());
    scope.insert(QStringLiteral("color"), query.value(3).toString());
    scope.insert(QStringLiteral("specifications"), parsedJson(query.value(4)));
    scope.insert(QStringLiteral("archivedAt"), query.value(5).toString());
    scope.insert(QStringLiteral("createdAt"), query.value(6).toString());
    scope.insert(QStringLiteral("updatedAt"), query.value(7).toString());
    return scope;
}

QJsonObject estimateRow(QSqlQuery &query)
{
    QJsonObject estimate;
    estimate.insert(QStringLiteral("id"), query.value(0).toString());
    estimate.insert(QStringLiteral("name"), query.value(1).toString());
    estimate.insert(QStringLiteral("state"), query.value(2).toString());
    estimate.insert(QStringLiteral("sourceEstimateId"), query.value(3).toString());
    estimate.insert(QStringLiteral("createdAt"), query.value(4).toString());
    estimate.insert(QStringLiteral("updatedAt"), query.value(5).toString());
    estimate.insert(QStringLiteral("exportedAt"), query.value(6).toString());
    estimate.insert(QStringLiteral("scopeCount"), query.value(7).toInt());
    estimate.insert(QStringLiteral("markupCount"), query.value(8).toInt());
    estimate.insert(QStringLiteral("documentCount"), query.value(9).toInt());
    return estimate;
}
}

RedbeamProjectSession::RedbeamProjectSession(QObject *parent)
    : QObject(parent)
    , m_store(std::make_unique<RedbeamProjectStore>())
{
    m_activity = new RedbeamActivityService(this);
    m_jobs = new RedbeamJobManager(this);
    m_agents = new RedbeamAgentActivityService(this);
    m_queries = new RedbeamQueryService(this);
    m_commands = new RedbeamCommandBus(this);
    connect(m_commands, &RedbeamCommandBus::commandCommitted, this, [this](const QString &, const QString &entityType, const QString &entityId) {
        Q_EMIT projectChanged(entityType, entityId);
    });
}

RedbeamProjectSession::~RedbeamProjectSession()
{
    close();
}

bool RedbeamProjectSession::open(const QString &rootPath, const RedbeamProjectOpenOptions &options, QString *error)
{
    close();
    if (!m_store->open(rootPath, options, error)) {
        return false;
    }
    QString integrityError;
    if (!m_store->integrityCheck(&integrityError)) {
        if (error) {
            *error = integrityError;
        }
        m_store->close();
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    if (!m_store->isRecoveryReadOnly() && !database.transaction()) {
        if (error) *error = QStringLiteral("REDBEAM could not begin interrupted-work recovery: %1").arg(database.lastError().text());
        m_store->close();
        return false;
    }
    const QString now = nowUtc();
    QJsonObject recovered;
    QSqlQuery recovery(database);
    if (!m_store->isRecoveryReadOnly()) {
    recovery.prepare(QStringLiteral("UPDATE artifacts SET state='accepted_pending_save', updated_at=? WHERE id IN (SELECT artifact_id FROM artifact_exports WHERE state IN ('writing', 'exporting'))"));
    recovery.addBindValue(now);
    bool recoveryOk = recovery.exec();
    recovered.insert(QStringLiteral("artifacts"), recovery.numRowsAffected());
    if (recoveryOk) {
        recovery.prepare(QStringLiteral("UPDATE artifact_exports SET state='interrupted', error_message='Export interrupted before completion.', completed_at=? WHERE state IN ('writing', 'exporting')"));
        recovery.addBindValue(now);
        recoveryOk = recovery.exec();
        recovered.insert(QStringLiteral("exports"), recovery.numRowsAffected());
    }
    if (recoveryOk) {
        recovery.prepare(QStringLiteral("UPDATE jobs SET state='interrupted', error_message='Job interrupted before completion.', updated_at=? WHERE state IN ('running', 'cancellation_requested')"));
        recovery.addBindValue(now);
        recoveryOk = recovery.exec();
        recovered.insert(QStringLiteral("jobs"), recovery.numRowsAffected());
    }
    if (recoveryOk) {
        recovery.prepare(QStringLiteral("UPDATE agent_turns SET state='interrupted', error_json='{\"code\":\"RB_PROVIDER_INTERRUPTED\",\"message\":\"Provider turn interrupted before completion.\"}', completed_at=? WHERE state IN ('queued', 'running')"));
        recovery.addBindValue(now);
        recoveryOk = recovery.exec();
        recovered.insert(QStringLiteral("agentTurns"), recovery.numRowsAffected());
    }
    if (!recoveryOk || !database.commit()) {
        const QString recoveryError = recovery.lastError().text().isEmpty() ? database.lastError().text() : recovery.lastError().text();
        database.rollback();
        if (error) *error = QStringLiteral("REDBEAM could not recover interrupted work: %1").arg(recoveryError);
        m_store->close();
        return false;
    }
    if (recovered.value(QStringLiteral("artifacts")).toInt() > 0 || recovered.value(QStringLiteral("exports")).toInt() > 0
        || recovered.value(QStringLiteral("jobs")).toInt() > 0 || recovered.value(QStringLiteral("agentTurns")).toInt() > 0) {
        m_activity->append(QStringLiteral("recovery.interrupted_work"), QStringLiteral("project"), m_store->projectId(), RedbeamCommandOrigin::System, QStringLiteral("recovery"), recovered);
    }
    }
    QSqlQuery activeEstimate(database);
    activeEstimate.prepare(QStringLiteral(
        "SELECT e.id FROM estimates e LEFT JOIN redbeam_meta m ON m.key='active_estimate_id' AND m.value=e.id "
        "WHERE e.state='working' ORDER BY m.key IS NOT NULL DESC, e.updated_at DESC, e.created_at DESC LIMIT 1"));
    if (activeEstimate.exec() && activeEstimate.next()) {
        m_activeEstimateId = activeEstimate.value(0).toString();
    }
    Q_EMIT opened(m_store->projectId());
    return true;
}

void RedbeamProjectSession::close()
{
    if (!m_store || !m_store->isOpen()) {
        return;
    }
    const QString id = m_store->projectId();
    Q_EMIT aboutToClose(id);
    if (!m_store->isRecoveryReadOnly()) {
        QString ignored;
        m_store->publishPortableSnapshot(&ignored);
    }
    m_store->close();
    m_activeEstimateId.clear();
}

bool RedbeamProjectSession::isOpen() const { return m_store && m_store->isOpen(); }
QString RedbeamProjectSession::projectId() const { return m_store ? m_store->projectId() : QString(); }
QString RedbeamProjectSession::projectName() const { return m_store ? m_store->projectName() : QString(); }
QString RedbeamProjectSession::rootPath() const { return m_store ? m_store->rootPath() : QString(); }
QString RedbeamProjectSession::activeEstimateId() const { return m_activeEstimateId; }

bool RedbeamProjectSession::setActiveEstimateId(const QString &estimateId, QString *error)
{
    if (!isOpen() || estimateId.isEmpty()) {
        if (error) *error = QStringLiteral("An open project and estimate are required.");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT 1 FROM estimates WHERE id=? AND state='working'"));
    query.addBindValue(estimateId);
    if (!query.exec() || !query.next()) {
        if (error) *error = QStringLiteral("The estimate does not exist or is not active.");
        return false;
    }
    if (m_activeEstimateId == estimateId) return true;
    if (!m_store->isRecoveryReadOnly()) {
        query.prepare(QStringLiteral("INSERT OR REPLACE INTO redbeam_meta(key, value) VALUES('active_estimate_id', ?)"));
        query.addBindValue(estimateId);
        if (!query.exec()) {
            if (error) *error = query.lastError().text();
            return false;
        }
    }
    m_activeEstimateId = estimateId;
    Q_EMIT activeEstimateChanged(estimateId);
    return true;
}

RedbeamProjectStore *RedbeamProjectSession::store() const { return m_store.get(); }
RedbeamCommandBus *RedbeamProjectSession::commands() const { return m_commands; }
RedbeamQueryService *RedbeamProjectSession::queries() const { return m_queries; }
RedbeamActivityService *RedbeamProjectSession::activity() const { return m_activity; }
RedbeamJobManager *RedbeamProjectSession::jobs() const { return m_jobs; }
RedbeamAgentActivityService *RedbeamProjectSession::agents() const { return m_agents; }

bool RedbeamProjectSession::synchronizeDocumentPages(const QString &documentId,
                                                     const QList<RedbeamPageDescriptor> &pages,
                                                     QHash<int, QString> *pageIds,
                                                     QString *error)
{
    if (!isOpen()) {
        if (error) *error = QStringLiteral("No project is open.");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    QString validationError;
    if (!ensureEntity(database, QStringLiteral("documents"), documentId, &validationError)) {
        if (error) *error = validationError;
        return false;
    }
    if (!database.transaction()) {
        if (error) *error = database.lastError().text();
        return false;
    }

    QHash<int, QString> existing;
    QSqlQuery read(database);
    read.prepare(QStringLiteral("SELECT page_number, id FROM pages WHERE document_id=?"));
    read.addBindValue(documentId);
    if (!read.exec()) {
        database.rollback();
        if (error) *error = read.lastError().text();
        return false;
    }
    while (read.next()) existing.insert(read.value(0).toInt(), read.value(1).toString());

    const QString timestamp = nowUtc();
    for (const RedbeamPageDescriptor &page : pages) {
        if (page.pageNumber < 0 || page.widthPdfPoints <= 0.0 || page.heightPdfPoints <= 0.0) {
            database.rollback();
            if (error) *error = QStringLiteral("Page descriptors require a non-negative page number and positive dimensions.");
            return false;
        }
        const QString id = existing.value(page.pageNumber, uuid());
        QSqlQuery upsert(database);
        upsert.prepare(QStringLiteral(
            "INSERT INTO pages(id, document_id, page_number, label, width_pdf_points, height_pdf_points, rotation, native_text_available, created_at, updated_at) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT(document_id, page_number) DO UPDATE SET label=excluded.label, "
            "width_pdf_points=excluded.width_pdf_points, height_pdf_points=excluded.height_pdf_points, rotation=excluded.rotation, "
            "native_text_available=excluded.native_text_available, updated_at=excluded.updated_at"));
        upsert.addBindValue(id);
        upsert.addBindValue(documentId);
        upsert.addBindValue(page.pageNumber);
        // PDF page labels arrive with embedded control characters (Round 3
        // defect #11: every PKG-B label carried a trailing NUL). Strip them
        // before they reach the catalog, FTS snippets, and JSON responses.
        QString sanitizedLabel = page.label;
        sanitizedLabel.removeIf([](QChar c) { return c.unicode() < 0x20 || c.unicode() == 0x7F; });
        upsert.addBindValue(sanitizedLabel.trimmed());
        upsert.addBindValue(page.widthPdfPoints);
        upsert.addBindValue(page.heightPdfPoints);
        upsert.addBindValue(page.rotation);
        upsert.addBindValue(page.nativeTextAvailable);
        upsert.addBindValue(timestamp);
        upsert.addBindValue(timestamp);
        if (!upsert.exec()) {
            database.rollback();
            if (error) *error = upsert.lastError().text();
            return false;
        }
        existing.insert(page.pageNumber, id);
    }

    QString activityError;
    const QString activityId = m_activity->append(QStringLiteral("document.pages_synchronized"),
                                                  QStringLiteral("document"),
                                                  documentId,
                                                  RedbeamCommandOrigin::System,
                                                  QStringLiteral("redbeam"),
                                                  {{QStringLiteral("pageCount"), pages.size()}},
                                                  &activityError);
    if (activityId.isEmpty() || !database.commit()) {
        database.rollback();
        if (error) *error = activityError.isEmpty() ? database.lastError().text() : activityError;
        return false;
    }
    if (pageIds) *pageIds = existing;
    Q_EMIT projectChanged(QStringLiteral("document"), documentId);
    return true;
}

QString RedbeamProjectSession::pageId(const QString &documentId, int pageNumber, QString *error) const
{
    if (!isOpen()) {
        if (error) *error = QStringLiteral("No project is open.");
        return {};
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT id FROM pages WHERE document_id=? AND page_number=?"));
    query.addBindValue(documentId);
    query.addBindValue(pageNumber);
    if (!query.exec() || !query.next()) {
        if (error) *error = query.lastError().text().isEmpty() ? QStringLiteral("The project page does not exist.") : query.lastError().text();
        return {};
    }
    return query.value(0).toString();
}

QString RedbeamProjectSession::documentIdForPath(const QString &absolutePath, QString *error) const
{
    if (!isOpen()) {
        if (error) *error = QStringLiteral("No project is open.");
        return {};
    }
    const QString canonicalPath = QFileInfo(absolutePath).canonicalFilePath();
    if (canonicalPath.isEmpty()) {
        if (error) *error = QStringLiteral("The document path does not exist.");
        return {};
    }
    for (const RedbeamDocumentRecord &document : m_store->documents(error)) {
        const QString candidate = QFileInfo(QDir(rootPath()).filePath(document.relativePath)).canonicalFilePath();
#ifdef Q_OS_WIN
        if (candidate.compare(canonicalPath, Qt::CaseInsensitive) == 0) {
#else
        if (candidate == canonicalPath) {
#endif
            return document.id;
        }
    }
    if (error && error->isEmpty()) *error = QStringLiteral("The document is not cataloged in this project.");
    return {};
}

bool RedbeamProjectSession::indexPageText(const QString &documentId, const QString &pageIdValue, const QString &text, QString *error)
{
    if (!isOpen()) {
        if (error) *error = QStringLiteral("No project is open.");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    QString validationError;
    if (!ensureEntity(database, QStringLiteral("documents"), documentId, &validationError)
        || !ensureEntity(database, QStringLiteral("pages"), pageIdValue, &validationError)) {
        if (error) *error = validationError;
        return false;
    }
    if (!database.transaction()) {
        if (error) *error = database.lastError().text();
        return false;
    }
    const QString timestamp = nowUtc();
    QSqlQuery upsert(database);
    upsert.prepare(QStringLiteral(
        "INSERT INTO page_text(page_id, document_id, content, source, indexed_at) VALUES(?, ?, ?, 'native', ?) "
        "ON CONFLICT(page_id) DO UPDATE SET content=excluded.content, source=excluded.source, indexed_at=excluded.indexed_at"));
    upsert.addBindValue(pageIdValue);
    upsert.addBindValue(documentId);
    upsert.addBindValue(text);
    upsert.addBindValue(timestamp);
    if (!upsert.exec()) {
        database.rollback();
        if (error) *error = upsert.lastError().text();
        return false;
    }
    QSqlQuery removeFts(database);
    removeFts.prepare(QStringLiteral("DELETE FROM page_text_fts WHERE page_id=?"));
    removeFts.addBindValue(pageIdValue);
    if (!removeFts.exec()) {
        database.rollback();
        if (error) *error = removeFts.lastError().text();
        return false;
    }
    // Keep the catalog's native-text flag in step with what indexing actually
    // found: the flag is written at page sync from hasTextPage(), which is
    // false for pages whose text was never requested, so summary metrics
    // claimed a searchable set had no native text (Round 3 defect #06).
    QSqlQuery flag(database);
    flag.prepare(QStringLiteral("UPDATE pages SET native_text_available=? WHERE id=?"));
    flag.addBindValue(!text.trimmed().isEmpty());
    flag.addBindValue(pageIdValue);
    flag.exec();
    QSqlQuery insertFts(database);
    insertFts.prepare(QStringLiteral("INSERT INTO page_text_fts(page_id, document_id, content) VALUES(?, ?, ?)"));
    insertFts.addBindValue(pageIdValue);
    insertFts.addBindValue(documentId);
    insertFts.addBindValue(text);
    if (!insertFts.exec()) {
        database.rollback();
        if (error) *error = insertFts.lastError().text();
        return false;
    }
    QSqlQuery updatePage(database);
    updatePage.prepare(QStringLiteral("UPDATE pages SET native_text_available=?, text_indexed_at=?, updated_at=? WHERE id=?"));
    updatePage.addBindValue(!text.trimmed().isEmpty());
    updatePage.addBindValue(timestamp);
    updatePage.addBindValue(timestamp);
    updatePage.addBindValue(pageIdValue);
    if (!updatePage.exec() || !database.commit()) {
        database.rollback();
        if (error) *error = updatePage.lastError().text().isEmpty() ? database.lastError().text() : updatePage.lastError().text();
        return false;
    }
    return true;
}

QString RedbeamProjectSession::recordLegacyImportReport(const QString &documentId,
                                                         const QString &sourceKind,
                                                         const QString &sourceFingerprint,
                                                         const QString &state,
                                                         const QJsonObject &details,
                                                         QString *error)
{
    if (!isOpen() || m_store->isRecoveryReadOnly() || sourceKind.isEmpty() || sourceFingerprint.isEmpty()
        || !QSet<QString>{QStringLiteral("imported"), QStringLiteral("conflict"), QStringLiteral("ignored")}.contains(state)) {
        if (error) *error = QStringLiteral("An open writable project and valid legacy import report are required.");
        return {};
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    if (!documentId.isEmpty()) {
        QString validationError;
        if (!ensureEntity(database, QStringLiteral("documents"), documentId, &validationError)) {
            if (error) *error = validationError;
            return {};
        }
    }
    QSqlQuery existing(database);
    existing.prepare(QStringLiteral(
        "SELECT id FROM legacy_import_reports WHERE COALESCE(document_id,'')=? AND source_kind=? AND source_fingerprint=? LIMIT 1"));
    existing.addBindValue(documentId);
    existing.addBindValue(sourceKind);
    existing.addBindValue(sourceFingerprint);
    if (existing.exec() && existing.next()) return existing.value(0).toString();

    const QString id = uuid();
    QSqlQuery insert(database);
    insert.prepare(QStringLiteral(
        "INSERT INTO legacy_import_reports(id, document_id, source_kind, source_fingerprint, state, details_json, created_at) "
        "VALUES(?, ?, ?, ?, ?, ?, ?)"));
    insert.addBindValue(id);
    insert.addBindValue(documentId.isEmpty() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(documentId));
    insert.addBindValue(sourceKind);
    insert.addBindValue(sourceFingerprint);
    insert.addBindValue(state);
    insert.addBindValue(jsonText(details));
    insert.addBindValue(nowUtc());
    if (!insert.exec()) {
        if (error) *error = insert.lastError().text();
        return {};
    }
    m_activity->append(QStringLiteral("legacy_import.%1").arg(state),
                       QStringLiteral("legacy_import_report"),
                       id,
                       RedbeamCommandOrigin::Import,
                       sourceKind,
                       details);
    Q_EMIT projectChanged(QStringLiteral("legacy_import_report"), id);
    return id;
}

// Round 3 defect #07: proposals referencing entities that do not exist (or
// carrying impossible values) were created ok:true and only failed at accept
// time with a generic dialog. Validate the payload while proposing so garbage
// never enters the review queue. Accept-time validation remains the backstop.
static bool redbeamProposedRowExists(QSqlDatabase &database, const QString &sql, const QString &id)
{
    QSqlQuery query(database);
    query.prepare(sql);
    query.addBindValue(id);
    return query.exec() && query.next();
}

static bool redbeamValidateProposedCommand(QSqlDatabase &database, RedbeamCommandType type, const QJsonObject &payload, const QString &activeEstimateId, QString *code, QString *message)
{
    const auto fail = [&](const QString &failureCode, const QString &failureMessage) {
        if (code) *code = failureCode;
        if (message) *message = failureMessage;
        return false;
    };
    const auto requireText = [&](const char *key, const QString &label) {
        return !payload.value(QLatin1String(key)).toString().trimmed().isEmpty() || fail(QStringLiteral("RB_INVALID_VALUE"), QStringLiteral("%1 is required and must not be empty.").arg(label));
    };
    const auto requireEstimate = [&](const QString &estimateId) {
        if (estimateId.isEmpty()) return true;
        return redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM estimates WHERE id=?"), estimateId)
            || fail(QStringLiteral("RB_ESTIMATE_NOT_FOUND"), QStringLiteral("Estimate \"%1\" does not exist.").arg(estimateId));
    };
    const auto requireScope = [&](const QString &scopeId) {
        return redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM scopes WHERE id=?"), scopeId)
            || fail(QStringLiteral("RB_SCOPE_NOT_FOUND"), QStringLiteral("Scope \"%1\" does not exist.").arg(scopeId));
    };
    const auto requireDocumentPage = [&]() {
        const QString documentId = payload.value(QStringLiteral("documentId")).toString();
        const QString pageId = payload.value(QStringLiteral("pageId")).toString();
        if (!redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM documents WHERE id=?"), documentId)) {
            return fail(QStringLiteral("RB_DOCUMENT_NOT_FOUND"), QStringLiteral("Document \"%1\" does not exist in this project.").arg(documentId));
        }
        QSqlQuery page(database);
        page.prepare(QStringLiteral("SELECT 1 FROM pages WHERE id=? AND document_id=?"));
        page.addBindValue(pageId);
        page.addBindValue(documentId);
        if (!page.exec() || !page.next()) {
            return fail(QStringLiteral("RB_PAGE_NOT_FOUND"), QStringLiteral("Page \"%1\" does not exist in document \"%2\".").arg(pageId, documentId));
        }
        return true;
    };
    const auto markupState = [&](const QString &markupId, bool *exists, bool *deleted) {
        QSqlQuery markup(database);
        markup.prepare(QStringLiteral("SELECT deleted_at FROM markups WHERE id=?"));
        markup.addBindValue(markupId);
        *exists = markup.exec() && markup.next();
        *deleted = *exists && !markup.value(0).toString().isEmpty();
    };

    switch (type) {
    case RedbeamCommandType::CreateEstimate:
        return requireText("name", QStringLiteral("The estimate name"));
    case RedbeamCommandType::CopyEstimate:
        if (!requireText("name", QStringLiteral("The estimate name"))) return false;
        return redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM estimates WHERE id=?"), payload.value(QStringLiteral("sourceEstimateId")).toString())
            || fail(QStringLiteral("RB_ESTIMATE_NOT_FOUND"), QStringLiteral("Source estimate \"%1\" does not exist.").arg(payload.value(QStringLiteral("sourceEstimateId")).toString()));
    case RedbeamCommandType::CreateScope: {
        if (!requireText("label", QStringLiteral("The scope label"))) return false;
        const QString estimateId = payload.value(QStringLiteral("estimateId")).toString();
        if (estimateId.isEmpty() && activeEstimateId.isEmpty()) {
            return fail(QStringLiteral("RB_ESTIMATE_NOT_FOUND"), QStringLiteral("No estimate was named and no estimate is active."));
        }
        return requireEstimate(estimateId);
    }
    case RedbeamCommandType::UpdateScopeSpecifications:
    case RedbeamCommandType::ArchiveScope:
    case RedbeamCommandType::RunScopeCalculation:
        return requireScope(payload.value(QStringLiteral("scopeId")).toString());
    case RedbeamCommandType::SetPageCalibration: {
        const double feetPerPdfPoint = payload.value(QStringLiteral("feetPerPdfPoint")).toDouble();
        if (!std::isfinite(feetPerPdfPoint) || feetPerPdfPoint <= 0.0) {
            return fail(QStringLiteral("RB_INVALID_VALUE"), QStringLiteral("feetPerPdfPoint must be a positive number."));
        }
        return requireDocumentPage();
    }
    case RedbeamCommandType::CreateMarkup: {
        if (!requireText("kind", QStringLiteral("The markup kind"))) return false;
        if (!payload.value(QStringLiteral("geometry")).isObject()) {
            return fail(QStringLiteral("RB_INVALID_VALUE"), QStringLiteral("A geometry object is required."));
        }
        const QString scopeId = payload.value(QStringLiteral("scopeId")).toString();
        if (!scopeId.isEmpty() && !requireScope(scopeId)) return false;
        return requireDocumentPage();
    }
    case RedbeamCommandType::UpdateMarkup: {
        bool exists = false, deleted = false;
        markupState(payload.value(QStringLiteral("markupId")).toString(), &exists, &deleted);
        if (!exists) return fail(QStringLiteral("RB_MARKUP_NOT_FOUND"), QStringLiteral("Markup \"%1\" does not exist.").arg(payload.value(QStringLiteral("markupId")).toString()));
        if (deleted) return fail(QStringLiteral("RB_MARKUP_DELETED"), QStringLiteral("Deleted markups cannot be edited. Restore the markup first."));
        return true;
    }
    case RedbeamCommandType::AssignMarkup: {
        bool exists = false, deleted = false;
        markupState(payload.value(QStringLiteral("markupId")).toString(), &exists, &deleted);
        if (!exists) return fail(QStringLiteral("RB_MARKUP_NOT_FOUND"), QStringLiteral("Markup \"%1\" does not exist.").arg(payload.value(QStringLiteral("markupId")).toString()));
        const QString scopeId = payload.value(QStringLiteral("scopeId")).toString();
        return scopeId.isEmpty() || requireScope(scopeId);
    }
    case RedbeamCommandType::DeleteMarkup: {
        bool exists = false, deleted = false;
        markupState(payload.value(QStringLiteral("markupId")).toString(), &exists, &deleted);
        if (!exists) return fail(QStringLiteral("RB_MARKUP_NOT_FOUND"), QStringLiteral("Markup \"%1\" does not exist.").arg(payload.value(QStringLiteral("markupId")).toString()));
        if (deleted) return fail(QStringLiteral("RB_MARKUP_DELETED"), QStringLiteral("The markup is already deleted."));
        return true;
    }
    case RedbeamCommandType::RestoreMarkup: {
        bool exists = false, deleted = false;
        markupState(payload.value(QStringLiteral("markupId")).toString(), &exists, &deleted);
        if (!exists) return fail(QStringLiteral("RB_MARKUP_NOT_FOUND"), QStringLiteral("Markup \"%1\" does not exist.").arg(payload.value(QStringLiteral("markupId")).toString()));
        if (!deleted) return fail(QStringLiteral("RB_MARKUP_NOT_DELETED"), QStringLiteral("The markup is not deleted, so it cannot be restored."));
        return true;
    }
    case RedbeamCommandType::FreezeLayout:
        return redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM calculation_runs WHERE id=?"), payload.value(QStringLiteral("calculationId")).toString())
            || fail(QStringLiteral("RB_CALCULATION_NOT_FOUND"), QStringLiteral("Calculation run \"%1\" does not exist.").arg(payload.value(QStringLiteral("calculationId")).toString()));
    case RedbeamCommandType::CreateTask:
        return requireText("title", QStringLiteral("The task title"));
    case RedbeamCommandType::SubmitTaskMessage:
        if (payload.value(QStringLiteral("content")).isUndefined() || payload.value(QStringLiteral("content")).isNull()) {
            return fail(QStringLiteral("RB_INVALID_VALUE"), QStringLiteral("Message content is required."));
        }
        return redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM tasks WHERE id=?"), payload.value(QStringLiteral("taskId")).toString())
            || fail(QStringLiteral("RB_TASK_NOT_FOUND"), QStringLiteral("Task \"%1\" does not exist.").arg(payload.value(QStringLiteral("taskId")).toString()));
    case RedbeamCommandType::GenerateArtifact:
        return requireText("artifactType", QStringLiteral("The artifact type")) && requireText("title", QStringLiteral("The artifact title"));
    default:
        return true;
    }
}

// Round 3 defect #18: MCP single-command proposals all carried the generic
// title "Proposed REDBEAM change", leaving reviewers guessing. Generate a
// command-specific title when the caller supplies none.
static QString redbeamGeneratedChangeSetTitle(RedbeamCommandType type, const QJsonObject &payload)
{
    const auto text = [&payload](const char *key) { return payload.value(QLatin1String(key)).toString().trimmed(); };
    switch (type) {
    case RedbeamCommandType::CreateEstimate:
        return QStringLiteral("Create estimate “%1”").arg(text("name"));
    case RedbeamCommandType::CopyEstimate:
        return QStringLiteral("Copy estimate to “%1”").arg(text("name"));
    case RedbeamCommandType::CreateScope:
        return QStringLiteral("Create scope “%1” (%2)").arg(text("label"), text("scopeType"));
    case RedbeamCommandType::UpdateScopeSpecifications:
        return QStringLiteral("Update scope specifications");
    case RedbeamCommandType::ArchiveScope:
        return payload.value(QStringLiteral("archived")).toBool(true) ? QStringLiteral("Archive scope") : QStringLiteral("Restore scope");
    case RedbeamCommandType::SetPageCalibration:
        return QStringLiteral("Set page calibration");
    case RedbeamCommandType::CreateMarkup:
        return QStringLiteral("Create %1 markup").arg(text("kind"));
    case RedbeamCommandType::UpdateMarkup:
        return QStringLiteral("Update markup");
    case RedbeamCommandType::AssignMarkup:
        return text("scopeId").isEmpty() ? QStringLiteral("Unassign markup from its scope") : QStringLiteral("Assign markup to a scope");
    case RedbeamCommandType::DeleteMarkup:
        return QStringLiteral("Delete markup");
    case RedbeamCommandType::RestoreMarkup:
        return QStringLiteral("Restore markup");
    case RedbeamCommandType::RunScopeCalculation:
        return QStringLiteral("Record scope calculation");
    case RedbeamCommandType::FreezeLayout:
        return QStringLiteral("Freeze calculation layout");
    case RedbeamCommandType::CreateTask:
        return QStringLiteral("Create task “%1”").arg(text("title"));
    case RedbeamCommandType::SubmitTaskMessage:
        return QStringLiteral("Add task message");
    case RedbeamCommandType::GenerateArtifact:
        return QStringLiteral("Generate artifact “%1”").arg(text("title"));
    default:
        return QStringLiteral("Proposed REDBEAM change");
    }
}

QSet<int> RedbeamProjectSession::indexedPageNumbers(const QString &documentId) const
{
    QSet<int> pages;
    if (!isOpen()) {
        return pages;
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    if (!database.isValid() || !database.isOpen()) {
        return pages;
    }
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT p.page_number FROM page_text t JOIN pages p ON p.id=t.page_id WHERE t.document_id=?"));
    query.addBindValue(documentId);
    if (query.exec()) {
        while (query.next()) {
            pages.insert(query.value(0).toInt());
        }
    }
    return pages;
}

RedbeamCommandResult RedbeamProjectSession::executeCommand(const RedbeamCommand &command)
{
    if (!isOpen()) {
        return commandFailure(QStringLiteral("RB_PROJECT_NOT_OPEN"), QStringLiteral("No project is open."));
    }
    if (m_store->isRecoveryReadOnly()) {
        return commandFailure(QStringLiteral("RB_PROJECT_RECOVERY_READ_ONLY"),
                              QStringLiteral("The project has competing portable snapshots and is open read-only until the conflict is resolved."));
    }

    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    if (!database.isValid() || !database.isOpen()) {
        return commandFailure(QStringLiteral("RB_DATABASE_UNAVAILABLE"), QStringLiteral("The project database is unavailable."));
    }

    const QString idempotencyKey = command.idempotencyKey.trimmed();
    const QString originName = redbeamCommandOriginName(command.origin);
    const QString commandName = redbeamCommandTypeName(command.type);
    QJsonObject effectivePayload = command.payload;
    if (command.type == RedbeamCommandType::CreateScope
        && effectivePayload.value(QStringLiteral("estimateId")).toString().isEmpty()
        && !m_activeEstimateId.isEmpty()) {
        effectivePayload.insert(QStringLiteral("estimateId"), m_activeEstimateId);
    }
    const QString requestFingerprint = QString::fromLatin1(
        QCryptographicHash::hash((commandName + QLatin1Char('|') + jsonText(effectivePayload)).toUtf8(), QCryptographicHash::Sha256).toHex());
    if (!idempotencyKey.isEmpty()) {
        QSqlQuery existing(database);
        existing.prepare(QStringLiteral("SELECT command_type, request_fingerprint, result_json FROM command_idempotency WHERE origin=? AND idempotency_key=?"));
        existing.addBindValue(originName);
        existing.addBindValue(idempotencyKey);
        if (existing.exec() && existing.next()) {
            if (existing.value(0).toString() != commandName || existing.value(1).toString() != requestFingerprint) {
                return commandFailure(QStringLiteral("RB_IDEMPOTENCY_CONFLICT"), QStringLiteral("The idempotency key was already used for a different command."));
            }
            const QJsonObject stored = parsedJson(existing.value(2)).toObject();
            RedbeamCommandResult replay;
            replay.ok = stored.value(QStringLiteral("ok")).toBool();
            replay.errorCode = stored.value(QStringLiteral("errorCode")).toString();
            replay.errorMessage = stored.value(QStringLiteral("errorMessage")).toString();
            replay.activityId = stored.value(QStringLiteral("activityId")).toString();
            replay.changeSetId = stored.value(QStringLiteral("changeSetId")).toString();
            replay.data = stored.value(QStringLiteral("data")).toObject();
            replay.data.insert(QStringLiteral("idempotentReplay"), true);
            return replay;
        }
    }

    const bool mustPropose = (command.origin == RedbeamCommandOrigin::Agent || command.origin == RedbeamCommandOrigin::Mcp) && !isReviewCommand(command.type);
    if (!database.transaction()) {
        return commandFailure(QStringLiteral("RB_TRANSACTION_FAILED"), database.lastError().text());
    }

    RedbeamCommandResult result;
    QString activityEvent;
    QString activityEntityType;
    QString activityEntityId;
    QJsonObject activityDetails;

    if (mustPropose || command.type == RedbeamCommandType::ProposeChangeSet) {
        const QString changeSetId = uuid();
        const QString timestamp = nowUtc();

        // Validate every proposed item (and the referenced task) BEFORE the
        // change_sets insert: a foreign-key failure there produced the generic
        // RB_CHANGESET_CREATE_FAILED instead of a diagnosable rejection.
        const QString taskId = command.payload.value(QStringLiteral("taskId")).toString();
        if (!taskId.isEmpty() && !redbeamProposedRowExists(database, QStringLiteral("SELECT 1 FROM tasks WHERE id=?"), taskId)) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_TASK_NOT_FOUND"), QStringLiteral("Task \"%1\" does not exist.").arg(taskId));
        }
        QJsonArray proposedCommands;
        if (mustPropose) {
            QJsonObject singleItem;
            singleItem.insert(QStringLiteral("type"), redbeamCommandTypeName(command.type));
            singleItem.insert(QStringLiteral("payload"), effectivePayload);
            proposedCommands.append(singleItem);
        } else {
            proposedCommands = command.payload.value(QStringLiteral("commands")).toArray();
        }
        if (proposedCommands.isEmpty()) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_CHANGESET_EMPTY"), QStringLiteral("A change set must contain at least one command."));
        }
        int validationOrdinal = 0;
        for (const QJsonValue &value : std::as_const(proposedCommands)) {
            const QJsonObject item = value.toObject();
            bool validType = false;
            const RedbeamCommandType itemType = commandTypeFromName(item.value(QStringLiteral("type")).toString(), &validType);
            if (!validType || !item.value(QStringLiteral("payload")).isObject()) {
                database.rollback();
                return commandFailure(QStringLiteral("RB_CHANGESET_ITEM_INVALID"), QStringLiteral("Every change-set item requires a supported type and payload."));
            }
            QString validationCode;
            QString validationMessage;
            if (!redbeamValidateProposedCommand(database, itemType, item.value(QStringLiteral("payload")).toObject(), m_activeEstimateId, &validationCode, &validationMessage)) {
                database.rollback();
                return commandFailure(validationCode,
                                      proposedCommands.size() > 1
                                          ? QStringLiteral("Item %1 (%2): %3").arg(validationOrdinal + 1).arg(item.value(QStringLiteral("type")).toString(), validationMessage)
                                          : validationMessage);
            }
            ++validationOrdinal;
        }

        QSqlQuery changeSet(database);
        changeSet.prepare(QStringLiteral(
            "INSERT INTO change_sets(id, task_id, title, state, origin, actor_id, summary_json, created_at) VALUES(?, ?, ?, 'proposed', ?, ?, ?, ?)"));
        changeSet.addBindValue(changeSetId);
        changeSet.addBindValue(taskId.isEmpty() ? QVariant() : QVariant(taskId));
        QString proposalTitle = command.payload.value(QStringLiteral("title")).toString().trimmed();
        if (proposalTitle.isEmpty()) {
            if (mustPropose) {
                proposalTitle = redbeamGeneratedChangeSetTitle(command.type, effectivePayload);
            } else {
                const QJsonArray firstCommands = command.payload.value(QStringLiteral("commands")).toArray();
                const QJsonObject first = firstCommands.isEmpty() ? QJsonObject() : firstCommands.first().toObject();
                bool knownType = false;
                const RedbeamCommandType firstType = commandTypeFromName(first.value(QStringLiteral("type")).toString(), &knownType);
                proposalTitle = knownType ? redbeamGeneratedChangeSetTitle(firstType, first.value(QStringLiteral("payload")).toObject()) : QStringLiteral("Proposed REDBEAM change");
                if (firstCommands.size() > 1) {
                    proposalTitle += QStringLiteral(" (+%1 more)").arg(firstCommands.size() - 1);
                }
            }
        }
        changeSet.addBindValue(proposalTitle);
        changeSet.addBindValue(redbeamCommandOriginName(command.origin));
        changeSet.addBindValue(command.actorId);
        changeSet.addBindValue(jsonText(command.payload.value(QStringLiteral("summary"))));
        changeSet.addBindValue(timestamp);
        if (!executePrepared(changeSet, &result.errorMessage)) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_CHANGESET_CREATE_FAILED"), result.errorMessage);
        }

        int ordinal = 0;
        for (const QJsonValue &value : std::as_const(proposedCommands)) {
            const QJsonObject item = value.toObject();
            QSqlQuery insertItem(database);
            insertItem.prepare(QStringLiteral(
                "INSERT INTO change_set_items(id, change_set_id, ordinal, command_type, payload_json) VALUES(?, ?, ?, ?, ?)"));
            insertItem.addBindValue(uuid());
            insertItem.addBindValue(changeSetId);
            insertItem.addBindValue(ordinal++);
            insertItem.addBindValue(item.value(QStringLiteral("type")).toString());
            insertItem.addBindValue(jsonText(item.value(QStringLiteral("payload"))));
            if (!executePrepared(insertItem, &result.errorMessage)) {
                database.rollback();
                return commandFailure(QStringLiteral("RB_CHANGESET_CREATE_FAILED"), result.errorMessage);
            }
        }
        result.ok = true;
        result.changeSetId = changeSetId;
        result.data.insert(QStringLiteral("entityType"), QStringLiteral("change_set"));
        result.data.insert(QStringLiteral("entityId"), changeSetId);
        result.data.insert(QStringLiteral("state"), QStringLiteral("proposed"));
        activityEvent = QStringLiteral("change_set.proposed");
        activityEntityType = QStringLiteral("change_set");
        activityEntityId = changeSetId;
    } else if (command.type == RedbeamCommandType::AcceptChangeSet) {
        const QString changeSetId = command.payload.value(QStringLiteral("changeSetId")).toString();
        QSqlQuery state(database);
        state.prepare(QStringLiteral("SELECT state FROM change_sets WHERE id=?"));
        state.addBindValue(changeSetId);
        if (changeSetId.isEmpty() || !state.exec() || !state.next() || state.value(0).toString() != QLatin1String("proposed")) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_CHANGESET_NOT_REVIEWABLE"), QStringLiteral("The change set is not available for acceptance."));
        }

        QSqlQuery items(database);
        items.prepare(QStringLiteral("SELECT id, command_type, payload_json FROM change_set_items WHERE change_set_id=? ORDER BY ordinal"));
        items.addBindValue(changeSetId);
        if (!items.exec()) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_CHANGESET_READ_FAILED"), items.lastError().text());
        }
        QJsonArray appliedResults;
        while (items.next()) {
            bool validType = false;
            const RedbeamCommandType type = commandTypeFromName(items.value(1).toString(), &validType);
            const QJsonObject payload = parsedJson(items.value(2)).toObject();
            if (!validType) {
                database.rollback();
                return commandFailure(QStringLiteral("RB_CHANGESET_ITEM_INVALID"), QStringLiteral("The change set contains an unsupported command."));
            }
            RedbeamCommand accepted{type, payload, RedbeamCommandOrigin::Manual, command.actorId, {}};
            const AppliedCommand applied = applyImmediate(database, accepted);
            if (!applied.ok) {
                database.rollback();
                // Record why acceptance failed on the change set itself (outside
                // the rolled-back transaction) so the review surface can show the
                // reason instead of a dismissed one-shot dialog.
                QSqlQuery storeError(database);
                storeError.prepare(QStringLiteral("UPDATE change_sets SET last_error=? WHERE id=?"));
                storeError.addBindValue(jsonText(QJsonObject{{QStringLiteral("code"), applied.errorCode},
                                                             {QStringLiteral("message"), applied.errorMessage},
                                                             {QStringLiteral("at"), nowUtc()}}));
                storeError.addBindValue(changeSetId);
                storeError.exec();
                return commandFailure(applied.errorCode, applied.errorMessage);
            }
            QJsonObject appliedJson = applied.data;
            appliedJson.insert(QStringLiteral("entityType"), applied.entityType);
            appliedJson.insert(QStringLiteral("entityId"), applied.entityId);
            appliedResults.append(appliedJson);

            QSqlQuery storeResult(database);
            storeResult.prepare(QStringLiteral("UPDATE change_set_items SET result_json=? WHERE id=?"));
            storeResult.addBindValue(jsonText(appliedJson));
            storeResult.addBindValue(items.value(0).toString());
            if (!executePrepared(storeResult, &result.errorMessage)) {
                database.rollback();
                return commandFailure(QStringLiteral("RB_CHANGESET_ACCEPT_FAILED"), result.errorMessage);
            }
        }
        QSqlQuery accept(database);
        accept.prepare(QStringLiteral("UPDATE change_sets SET state='accepted', decided_at=?, last_error=NULL WHERE id=?"));
        accept.addBindValue(nowUtc());
        accept.addBindValue(changeSetId);
        if (!executePrepared(accept, &result.errorMessage)) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_CHANGESET_ACCEPT_FAILED"), result.errorMessage);
        }
        result.ok = true;
        result.changeSetId = changeSetId;
        result.data.insert(QStringLiteral("entityType"), QStringLiteral("change_set"));
        result.data.insert(QStringLiteral("entityId"), changeSetId);
        result.data.insert(QStringLiteral("state"), QStringLiteral("accepted"));
        result.data.insert(QStringLiteral("results"), appliedResults);
        activityEvent = QStringLiteral("change_set.accepted");
        activityEntityType = QStringLiteral("change_set");
        activityEntityId = changeSetId;
    } else if (command.type == RedbeamCommandType::RejectChangeSet) {
        const QString changeSetId = command.payload.value(QStringLiteral("changeSetId")).toString();
        QSqlQuery reject(database);
        reject.prepare(QStringLiteral("UPDATE change_sets SET state='rejected', summary_json=?, decided_at=? WHERE id=? AND state='proposed'"));
        reject.addBindValue(jsonText(command.payload.value(QStringLiteral("reason"))));
        reject.addBindValue(nowUtc());
        reject.addBindValue(changeSetId);
        if (!executePrepared(reject, &result.errorMessage) || reject.numRowsAffected() != 1) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_CHANGESET_NOT_REVIEWABLE"), QStringLiteral("The change set is not available for rejection."));
        }
        result.ok = true;
        result.changeSetId = changeSetId;
        result.data.insert(QStringLiteral("entityType"), QStringLiteral("change_set"));
        result.data.insert(QStringLiteral("entityId"), changeSetId);
        result.data.insert(QStringLiteral("state"), QStringLiteral("rejected"));
        activityEvent = QStringLiteral("change_set.rejected");
        activityEntityType = QStringLiteral("change_set");
        activityEntityId = changeSetId;
    } else if (command.type == RedbeamCommandType::ReviseChangeSet) {
        const QString replacementId = command.payload.value(QStringLiteral("replacementChangeSetId")).toString();
        if (!replacementId.isEmpty()) {
            const QString originalId = command.payload.value(QStringLiteral("changeSetId")).toString();
            QSqlQuery updateOld(database);
            updateOld.prepare(QStringLiteral("UPDATE change_sets SET state='revised', decided_at=? WHERE id=? AND state='proposed'"));
            updateOld.addBindValue(nowUtc());
            updateOld.addBindValue(originalId);
            QSqlQuery updateNew(database);
            updateNew.prepare(QStringLiteral("UPDATE change_sets SET revision_of_id=? WHERE id=? AND state='proposed'"));
            updateNew.addBindValue(originalId);
            updateNew.addBindValue(replacementId);
            if (!updateOld.exec() || updateOld.numRowsAffected() != 1 || !updateNew.exec() || updateNew.numRowsAffected() != 1) {
                database.rollback();
                return commandFailure(QStringLiteral("RB_CHANGESET_REVISE_FAILED"), QStringLiteral("The replacement proposal could not be linked to the original review."));
            }
            result.ok = true;
            result.changeSetId = replacementId;
            result.data.insert(QStringLiteral("entityType"), QStringLiteral("change_set"));
            result.data.insert(QStringLiteral("entityId"), replacementId);
            result.data.insert(QStringLiteral("revisionOfId"), originalId);
            activityEvent = QStringLiteral("change_set.revised");
            activityEntityType = QStringLiteral("change_set");
            activityEntityId = originalId;
        } else {
        database.rollback();
        RedbeamCommand proposal = command;
        proposal.type = RedbeamCommandType::ProposeChangeSet;
        proposal.payload.insert(QStringLiteral("title"), command.payload.value(QStringLiteral("title")).toString(QStringLiteral("Revised REDBEAM change")));
        RedbeamCommandResult revised = executeCommand(proposal);
        if (revised.ok) {
            QSqlDatabase revisionDatabase = QSqlDatabase::database(m_store->databaseConnectionName());
            if (revisionDatabase.transaction()) {
                QSqlQuery updateOld(revisionDatabase);
                updateOld.prepare(QStringLiteral("UPDATE change_sets SET state='revised', decided_at=? WHERE id=? AND state='proposed'"));
                updateOld.addBindValue(nowUtc());
                updateOld.addBindValue(command.payload.value(QStringLiteral("changeSetId")).toString());
                QSqlQuery updateNew(revisionDatabase);
                updateNew.prepare(QStringLiteral("UPDATE change_sets SET revision_of_id=? WHERE id=?"));
                updateNew.addBindValue(command.payload.value(QStringLiteral("changeSetId")).toString());
                updateNew.addBindValue(revised.changeSetId);
                if (updateOld.exec() && updateOld.numRowsAffected() == 1 && updateNew.exec()) {
                    revisionDatabase.commit();
                } else {
                    revisionDatabase.rollback();
                    return commandFailure(QStringLiteral("RB_CHANGESET_REVISE_FAILED"), QStringLiteral("The original change set could not be revised."));
                }
            }
        }
        return revised;
        }
    } else {
        RedbeamCommand effectiveCommand = command;
        effectiveCommand.payload = effectivePayload;
        const AppliedCommand applied = applyImmediate(database, effectiveCommand);
        if (!applied.ok) {
            database.rollback();
            return commandFailure(applied.errorCode, applied.errorMessage);
        }
        result.ok = true;
        result.data = applied.data;
        result.data.insert(QStringLiteral("entityType"), applied.entityType);
        result.data.insert(QStringLiteral("entityId"), applied.entityId);
        activityEvent = QStringLiteral("command.%1").arg(redbeamCommandTypeName(command.type));
        activityEntityType = applied.entityType;
        activityEntityId = applied.entityId;
    }

    activityDetails.insert(QStringLiteral("command"), redbeamCommandTypeName(command.type));
    activityDetails.insert(QStringLiteral("payload"), effectivePayload);
    QString activityError;
    result.activityId = m_activity->append(activityEvent,
                                           activityEntityType,
                                           activityEntityId,
                                           command.origin,
                                           command.actorId,
                                           activityDetails,
                                           &activityError);
    if (result.activityId.isEmpty()) {
        database.rollback();
        return commandFailure(QStringLiteral("RB_ACTIVITY_FAILED"), activityError);
    }

    if (!idempotencyKey.isEmpty()) {
        const QJsonObject stored{{QStringLiteral("ok"), result.ok},
                                 {QStringLiteral("errorCode"), result.errorCode},
                                 {QStringLiteral("errorMessage"), result.errorMessage},
                                 {QStringLiteral("activityId"), result.activityId},
                                 {QStringLiteral("changeSetId"), result.changeSetId},
                                 {QStringLiteral("data"), result.data}};
        QSqlQuery saveIdempotency(database);
        saveIdempotency.prepare(QStringLiteral(
            "INSERT INTO command_idempotency(origin, idempotency_key, command_type, request_fingerprint, result_json, created_at) VALUES(?, ?, ?, ?, ?, ?)"));
        saveIdempotency.addBindValue(originName);
        saveIdempotency.addBindValue(idempotencyKey);
        saveIdempotency.addBindValue(commandName);
        saveIdempotency.addBindValue(requestFingerprint);
        saveIdempotency.addBindValue(jsonText(stored));
        saveIdempotency.addBindValue(nowUtc());
        if (!saveIdempotency.exec()) {
            database.rollback();
            return commandFailure(QStringLiteral("RB_IDEMPOTENCY_SAVE_FAILED"), saveIdempotency.lastError().text());
        }
    }

    if (!database.commit()) {
        return commandFailure(QStringLiteral("RB_TRANSACTION_COMMIT_FAILED"), database.lastError().text());
    }
    return result;
}

RedbeamQueryResult RedbeamProjectSession::executeQuery(const RedbeamQuery &request) const
{
    if (!isOpen()) {
        return queryFailure(QStringLiteral("RB_PROJECT_NOT_OPEN"), QStringLiteral("No project is open."));
    }
    QSqlDatabase database = QSqlDatabase::database(m_store->databaseConnectionName());
    if (!database.isValid() || !database.isOpen()) {
        return queryFailure(QStringLiteral("RB_DATABASE_UNAVAILABLE"), QStringLiteral("The project database is unavailable."));
    }

    RedbeamQueryResult result;
    result.ok = true;
    QSqlQuery query(database);

    switch (request.type) {
    case RedbeamQueryType::ProjectSummary: {
        result.data.insert(QStringLiteral("projectId"), projectId());
        result.data.insert(QStringLiteral("name"), projectName());
        result.data.insert(QStringLiteral("rootPath"), rootPath());
        result.data.insert(QStringLiteral("storageMode"), m_store->storageModeName());
        result.data.insert(QStringLiteral("activeEstimateId"), m_activeEstimateId);
        result.data.insert(QStringLiteral("recoveryReadOnly"), m_store->isRecoveryReadOnly());
        if (m_store->isRecoveryReadOnly()) result.data.insert(QStringLiteral("recoveryDetails"), m_store->recoveryDetails());
        result.data.insert(QStringLiteral("schemaVersion"), m_store->schemaVersion());
        const QList<QPair<QString, QString>> counts = {
            {QStringLiteral("documentCount"), QStringLiteral("documents")},
            {QStringLiteral("estimateCount"), QStringLiteral("estimates WHERE state='working'")},
            {QStringLiteral("scopeCount"), QStringLiteral("scopes WHERE archived_at IS NULL")},
            {QStringLiteral("unscopedMarkupCount"),
             QStringLiteral("markups WHERE scope_id IS NULL AND deleted_at IS NULL AND review_state='accepted' "
                            "AND kind IN ('area','cutout','polygon','count')")},
            {QStringLiteral("openTaskCount"), QStringLiteral("tasks WHERE state='open'")},
            {QStringLiteral("pendingArtifactCount"), QStringLiteral("artifacts WHERE state IN ('draft','under_review','accepted_pending_save')")},
        };
        for (const auto &count : counts) {
            if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM %1").arg(count.second)) || !query.next()) {
                return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
            }
            result.data.insert(count.first, query.value(0).toInt());
        }
        if (!query.exec(QStringLiteral(
                "SELECT COUNT(*), COALESCE(SUM(CASE WHEN native_text_available=1 THEN 1 ELSE 0 END), 0) FROM pages"))
            || !query.next()) {
            return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        }
        const int pageCount = query.value(0).toInt();
        const int nativeTextPageCount = query.value(1).toInt();
        const int ocrCandidatePageCount = qMax(0, pageCount - nativeTextPageCount);
        const double ocrCandidateRatio = pageCount > 0 ? static_cast<double>(ocrCandidatePageCount) / pageCount : 0.0;
        result.data.insert(QStringLiteral("pageCount"), pageCount);
        result.data.insert(QStringLiteral("nativeTextPageCount"), nativeTextPageCount);
        result.data.insert(QStringLiteral("ocrCandidatePageCount"), ocrCandidatePageCount);
        result.data.insert(QStringLiteral("ocrCandidateRatio"), ocrCandidateRatio);
        result.data.insert(QStringLiteral("ocrRecommended"), pageCount > 0 && ocrCandidateRatio > 0.10);
        if (!query.exec(QStringLiteral(
                "SELECT kind, state, progress FROM jobs WHERE state IN ('queued','running','cancellation_requested') "
                "ORDER BY updated_at DESC LIMIT 1"))) {
            return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        }
        if (query.next()) {
            result.data.insert(QStringLiteral("backgroundJob"),
                               QJsonObject{{QStringLiteral("kind"), query.value(0).toString()},
                                           {QStringLiteral("state"), query.value(1).toString()},
                                           {QStringLiteral("progress"), query.value(2).toDouble()}});
        }
        break;
    }
    case RedbeamQueryType::Estimates: {
        if (!query.exec(QStringLiteral(
                "SELECT e.id, e.name, e.state, e.source_estimate_id, e.created_at, e.updated_at, e.exported_at, "
                "(SELECT COUNT(*) FROM estimate_scopes es JOIN scopes s ON s.id=es.scope_id WHERE es.estimate_id=e.id AND s.archived_at IS NULL), "
                "(SELECT COUNT(*) FROM estimate_scopes es JOIN markups m ON m.scope_id=es.scope_id WHERE es.estimate_id=e.id AND m.deleted_at IS NULL AND m.review_state='accepted'), "
                "(SELECT COUNT(DISTINCT m.document_id) FROM estimate_scopes es JOIN markups m ON m.scope_id=es.scope_id WHERE es.estimate_id=e.id AND m.deleted_at IS NULL AND m.review_state='accepted') "
                "FROM estimates e WHERE e.state='working' ORDER BY e.updated_at DESC, e.created_at DESC"))) {
            return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        }
        QJsonArray estimates;
        while (query.next()) estimates.append(estimateRow(query));
        result.data.insert(QStringLiteral("estimates"), estimates);
        result.data.insert(QStringLiteral("activeEstimateId"), m_activeEstimateId);
        break;
    }
    case RedbeamQueryType::Estimate: {
        const QString estimateId = request.parameters.value(QStringLiteral("estimateId")).toString(m_activeEstimateId);
        query.prepare(QStringLiteral(
            "SELECT e.id, e.name, e.state, e.source_estimate_id, e.created_at, e.updated_at, e.exported_at, "
            "(SELECT COUNT(*) FROM estimate_scopes es JOIN scopes s ON s.id=es.scope_id WHERE es.estimate_id=e.id AND s.archived_at IS NULL), "
            "(SELECT COUNT(*) FROM estimate_scopes es JOIN markups m ON m.scope_id=es.scope_id WHERE es.estimate_id=e.id AND m.deleted_at IS NULL AND m.review_state='accepted'), "
            "(SELECT COUNT(DISTINCT m.document_id) FROM estimate_scopes es JOIN markups m ON m.scope_id=es.scope_id WHERE es.estimate_id=e.id AND m.deleted_at IS NULL AND m.review_state='accepted') "
            "FROM estimates e WHERE e.id=?"));
        query.addBindValue(estimateId);
        if (!query.exec() || !query.next()) {
            return queryFailure(QStringLiteral("RB_ESTIMATE_NOT_FOUND"), QStringLiteral("The estimate does not exist."));
        }
        result.data.insert(QStringLiteral("estimate"), estimateRow(query));

        QSqlQuery scopeQuery(database);
        scopeQuery.prepare(QStringLiteral(
            "SELECT s.id, s.label, s.scope_type, s.color, s.specifications_json, s.archived_at, s.created_at, s.updated_at "
            "FROM estimate_scopes es JOIN scopes s ON s.id=es.scope_id "
            "WHERE es.estimate_id=? AND s.archived_at IS NULL ORDER BY es.position, s.created_at"));
        scopeQuery.addBindValue(estimateId);
        if (!scopeQuery.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), scopeQuery.lastError().text());
        QJsonArray scopes;
        while (scopeQuery.next()) scopes.append(scopeRow(scopeQuery));
        result.data.insert(QStringLiteral("scopes"), scopes);

        QSqlQuery documentQuery(database);
        documentQuery.prepare(QStringLiteral(
            "SELECT d.id, d.relative_path, d.display_name, COUNT(m.id), MAX(m.updated_at) "
            "FROM estimate_scopes es JOIN markups m ON m.scope_id=es.scope_id "
            "JOIN documents d ON d.id=m.document_id "
            "WHERE es.estimate_id=? AND m.deleted_at IS NULL AND m.review_state='accepted' "
            "GROUP BY d.id, d.relative_path, d.display_name ORDER BY d.relative_path COLLATE NOCASE"));
        documentQuery.addBindValue(estimateId);
        if (!documentQuery.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), documentQuery.lastError().text());
        QJsonArray documents;
        while (documentQuery.next()) {
            documents.append(QJsonObject{{QStringLiteral("id"), documentQuery.value(0).toString()},
                                         {QStringLiteral("relativePath"), documentQuery.value(1).toString()},
                                         {QStringLiteral("displayName"), documentQuery.value(2).toString()},
                                         {QStringLiteral("markupCount"), documentQuery.value(3).toInt()},
                                         {QStringLiteral("updatedAt"), documentQuery.value(4).toString()}});
        }
        result.data.insert(QStringLiteral("documents"), documents);
        break;
    }
    case RedbeamQueryType::Documents: {
        QString error;
        const QList<RedbeamDocumentRecord> documents = m_store->documents(&error);
        if (!error.isEmpty()) {
            return queryFailure(QStringLiteral("RB_QUERY_FAILED"), error);
        }
        QJsonArray array;
        for (const RedbeamDocumentRecord &document : documents) {
            QJsonObject object;
            object.insert(QStringLiteral("id"), document.id);
            object.insert(QStringLiteral("relativePath"), document.relativePath);
            object.insert(QStringLiteral("displayName"), document.displayName);
            object.insert(QStringLiteral("kind"), document.kind);
            object.insert(QStringLiteral("status"), document.status);
            object.insert(QStringLiteral("contentFingerprint"), document.contentFingerprint);
            object.insert(QStringLiteral("availability"), document.availability);
            object.insert(QStringLiteral("missing"), document.missing);
            array.append(object);
        }
        result.data.insert(QStringLiteral("documents"), array);
        break;
    }
    case RedbeamQueryType::DocumentNavigation: {
        const QString documentId = request.parameters.value(QStringLiteral("documentId")).toString();
        query.prepare(QStringLiteral(
            "SELECT p.id, p.page_number, p.label, p.width_pdf_points, p.height_pdf_points, p.rotation, p.native_text_available, "
            "c.feet_per_pdf_point FROM pages p LEFT JOIN calibrations c ON c.page_id=p.id WHERE p.document_id=? ORDER BY p.page_number"));
        query.addBindValue(documentId);
        if (!query.exec()) {
            return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        }
        QJsonArray pages;
        while (query.next()) {
            QJsonObject page;
            page.insert(QStringLiteral("id"), query.value(0).toString());
            page.insert(QStringLiteral("pageNumber"), query.value(1).toInt());
            page.insert(QStringLiteral("label"), query.value(2).toString());
            page.insert(QStringLiteral("widthPdfPoints"), query.value(3).toDouble());
            page.insert(QStringLiteral("heightPdfPoints"), query.value(4).toDouble());
            page.insert(QStringLiteral("rotation"), query.value(5).toInt());
            page.insert(QStringLiteral("nativeTextAvailable"), query.value(6).toBool());
            if (!query.value(7).isNull()) page.insert(QStringLiteral("feetPerPdfPoint"), query.value(7).toDouble());
            pages.append(page);
        }
        result.data.insert(QStringLiteral("pages"), pages);
        break;
    }
    case RedbeamQueryType::SearchProject: {
        const QString text = request.parameters.value(QStringLiteral("text")).toString().trimmed();
        const QString documentId = request.parameters.value(QStringLiteral("documentId")).toString().trimmed();
        if (text.isEmpty()) {
            return queryFailure(QStringLiteral("RB_SEARCH_EMPTY"), QStringLiteral("Search text is required."));
        }
        // User text is not FTS5 syntax (Round 3 defect #12: an unbalanced quote
        // produced a raw fts5 parse error). Quote each whitespace token as a
        // phrase; FTS5 ANDs the phrases together, preserving word semantics.
        QStringList quotedTokens;
        const QStringList tokens = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        for (const QString &token : tokens) {
            QString escaped = token;
            escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
            quotedTokens.append(QStringLiteral("\"%1\"").arg(escaped));
        }
        const QString ftsQuery = quotedTokens.join(QLatin1Char(' '));
        query.prepare(documentId.isEmpty()
                          ? QStringLiteral(
                                "SELECT f.page_id, f.document_id, p.page_number, d.relative_path, snippet(page_text_fts, 2, '<b>', '</b>', ?, 24) "
                                "FROM page_text_fts f JOIN pages p ON p.id=f.page_id JOIN documents d ON d.id=f.document_id "
                                "WHERE page_text_fts MATCH ? ORDER BY p.page_number LIMIT ?")
                          : QStringLiteral(
                                "SELECT f.page_id, f.document_id, p.page_number, d.relative_path, snippet(page_text_fts, 2, '<b>', '</b>', ?, 24) "
                                "FROM page_text_fts f JOIN pages p ON p.id=f.page_id JOIN documents d ON d.id=f.document_id "
                                "WHERE page_text_fts MATCH ? AND f.document_id=? ORDER BY p.page_number LIMIT ?"));
        query.addBindValue(QStringLiteral("…"));
        query.addBindValue(ftsQuery);
        if (!documentId.isEmpty()) query.addBindValue(documentId);
        query.addBindValue(qBound(1, request.parameters.value(QStringLiteral("limit")).toInt(100), 500));
        if (!query.exec()) {
            return queryFailure(QStringLiteral("RB_SEARCH_FAILED"), query.lastError().text());
        }
        QJsonArray matches;
        while (query.next()) {
            QJsonObject match;
            match.insert(QStringLiteral("pageId"), query.value(0).toString());
            match.insert(QStringLiteral("documentId"), query.value(1).toString());
            match.insert(QStringLiteral("pageNumber"), query.value(2).toInt());
            match.insert(QStringLiteral("relativePath"), query.value(3).toString());
            match.insert(QStringLiteral("snippet"), query.value(4).toString());
            matches.append(match);
        }
        result.data.insert(QStringLiteral("matches"), matches);
        // Coverage is part of the answer: an empty result over a barely
        // indexed project must not read as "the text is not in the project".
        QSqlQuery coverage(database);
        if (coverage.exec(QStringLiteral("SELECT (SELECT COUNT(*) FROM page_text), (SELECT COUNT(*) FROM pages)")) && coverage.next()) {
            result.data.insert(QStringLiteral("indexedPageCount"), coverage.value(0).toInt());
            result.data.insert(QStringLiteral("totalPageCount"), coverage.value(1).toInt());
        }
        break;
    }
    case RedbeamQueryType::Scopes: {
        const bool includeArchived = request.parameters.value(QStringLiteral("includeArchived")).toBool(false);
        const QString estimateId = request.parameters.value(QStringLiteral("estimateId")).toString(m_activeEstimateId);
        QString sql;
        if (estimateId.isEmpty()) {
            sql = includeArchived
                ? QStringLiteral("SELECT id, label, scope_type, color, specifications_json, archived_at, created_at, updated_at FROM scopes ORDER BY archived_at IS NOT NULL, updated_at DESC")
                : QStringLiteral("SELECT id, label, scope_type, color, specifications_json, archived_at, created_at, updated_at FROM scopes WHERE archived_at IS NULL ORDER BY updated_at DESC");
        } else {
            sql = includeArchived
                ? QStringLiteral("SELECT s.id, s.label, s.scope_type, s.color, s.specifications_json, s.archived_at, s.created_at, s.updated_at FROM estimate_scopes es JOIN scopes s ON s.id=es.scope_id WHERE es.estimate_id=? ORDER BY s.archived_at IS NOT NULL, es.position, s.updated_at DESC")
                : QStringLiteral("SELECT s.id, s.label, s.scope_type, s.color, s.specifications_json, s.archived_at, s.created_at, s.updated_at FROM estimate_scopes es JOIN scopes s ON s.id=es.scope_id WHERE es.estimate_id=? AND s.archived_at IS NULL ORDER BY es.position, s.updated_at DESC");
            query.prepare(sql);
            query.addBindValue(estimateId);
        }
        const bool queryOk = estimateId.isEmpty() ? query.exec(sql) : query.exec();
        if (!queryOk) {
            return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        }
        QJsonArray scopes;
        while (query.next()) scopes.append(scopeRow(query));
        result.data.insert(QStringLiteral("scopes"), scopes);
        break;
    }
    case RedbeamQueryType::ScopeWorkspace: {
        const QString scopeId = request.parameters.value(QStringLiteral("scopeId")).toString();
        query.prepare(QStringLiteral("SELECT id, label, scope_type, color, specifications_json, archived_at, created_at, updated_at FROM scopes WHERE id=?"));
        query.addBindValue(scopeId);
        if (!query.exec() || !query.next()) {
            return queryFailure(QStringLiteral("RB_SCOPE_NOT_FOUND"), QStringLiteral("The scope does not exist."));
        }
        result.data.insert(QStringLiteral("scope"), scopeRow(query));
        QSqlQuery counts(database);
        counts.prepare(QStringLiteral("SELECT COUNT(*) FROM markups WHERE scope_id=? AND deleted_at IS NULL AND review_state='accepted'"));
        counts.addBindValue(scopeId);
        if (counts.exec() && counts.next()) result.data.insert(QStringLiteral("markupCount"), counts.value(0).toInt());
        const int markupLimit = qBound(1, request.parameters.value(QStringLiteral("markupLimit")).toInt(250), 1000);
        QSqlQuery markups(database);
        markups.prepare(QStringLiteral(
            "SELECT m.id, m.kind, d.relative_path, p.page_number, m.review_state, m.updated_at, m.content_json, m.geometry_json "
            "FROM markups m JOIN documents d ON d.id=m.document_id JOIN pages p ON p.id=m.page_id "
            "WHERE m.scope_id=? AND m.deleted_at IS NULL AND m.review_state='accepted' "
            "ORDER BY m.updated_at DESC LIMIT ?"));
        markups.addBindValue(scopeId);
        markups.addBindValue(markupLimit);
        if (!markups.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), markups.lastError().text());
        QJsonArray markupRows;
        while (markups.next()) {
            QJsonObject markup;
            markup.insert(QStringLiteral("id"), markups.value(0).toString());
            markup.insert(QStringLiteral("kind"), markups.value(1).toString());
            markup.insert(QStringLiteral("relativePath"), markups.value(2).toString());
            markup.insert(QStringLiteral("pageNumber"), markups.value(3).toInt());
            markup.insert(QStringLiteral("reviewState"), markups.value(4).toString());
            markup.insert(QStringLiteral("updatedAt"), markups.value(5).toString());
            markup.insert(QStringLiteral("content"), parsedJson(markups.value(6)));
            markup.insert(QStringLiteral("geometry"), parsedJson(markups.value(7)));
            markupRows.append(markup);
        }
        result.data.insert(QStringLiteral("markups"), markupRows);
        QSqlQuery calculations(database);
        calculations.prepare(QStringLiteral("SELECT id, state, engine_version, result_summary_json, accepted_at, created_at FROM calculation_runs WHERE scope_id=? ORDER BY created_at DESC LIMIT 20"));
        calculations.addBindValue(scopeId);
        if (!calculations.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), calculations.lastError().text());
        QJsonArray runs;
        while (calculations.next()) {
            QJsonObject run;
            run.insert(QStringLiteral("id"), calculations.value(0).toString());
            run.insert(QStringLiteral("state"), calculations.value(1).toString());
            run.insert(QStringLiteral("engineVersion"), calculations.value(2).toString());
            run.insert(QStringLiteral("resultSummary"), parsedJson(calculations.value(3)));
            run.insert(QStringLiteral("acceptedAt"), calculations.value(4).toString());
            run.insert(QStringLiteral("createdAt"), calculations.value(5).toString());
            runs.append(run);
        }
        result.data.insert(QStringLiteral("calculations"), runs);
        break;
    }
    case RedbeamQueryType::PageMarkupProjection: {
        const QString pageId = request.parameters.value(QStringLiteral("pageId")).toString();
        query.prepare(QStringLiteral(
            "SELECT id, document_id, page_id, scope_id, kind, geometry_json, style_json, content_json, origin, review_state, created_at, updated_at "
            "FROM markups WHERE page_id=? AND deleted_at IS NULL AND review_state='accepted' ORDER BY created_at"));
        query.addBindValue(pageId);
        if (!query.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        QJsonArray markups;
        while (query.next()) {
            QJsonObject markup;
            markup.insert(QStringLiteral("id"), query.value(0).toString());
            markup.insert(QStringLiteral("documentId"), query.value(1).toString());
            markup.insert(QStringLiteral("pageId"), query.value(2).toString());
            markup.insert(QStringLiteral("scopeId"), query.value(3).toString());
            markup.insert(QStringLiteral("kind"), query.value(4).toString());
            markup.insert(QStringLiteral("geometry"), parsedJson(query.value(5)));
            markup.insert(QStringLiteral("style"), parsedJson(query.value(6)));
            markup.insert(QStringLiteral("content"), parsedJson(query.value(7)));
            markup.insert(QStringLiteral("origin"), query.value(8).toString());
            markup.insert(QStringLiteral("reviewState"), query.value(9).toString());
            markup.insert(QStringLiteral("createdAt"), query.value(10).toString());
            markup.insert(QStringLiteral("updatedAt"), query.value(11).toString());
            markups.append(markup);
        }
        result.data.insert(QStringLiteral("markups"), markups);
        break;
    }
    case RedbeamQueryType::CalculationResult: {
        const QString id = request.parameters.value(QStringLiteral("calculationId")).toString();
        query.prepare(QStringLiteral(
            "SELECT id, scope_id, state, engine_version, specifications_snapshot_json, calibration_snapshot_json, source_snapshot_json, "
            "geometry_snapshot_json, warnings_json, formulas_json, result_summary_json, accepted_at, created_at FROM calculation_runs WHERE id=?"));
        query.addBindValue(id);
        if (!query.exec() || !query.next()) return queryFailure(QStringLiteral("RB_CALCULATION_NOT_FOUND"), QStringLiteral("The calculation does not exist."));
        QJsonObject calculation;
        calculation.insert(QStringLiteral("id"), query.value(0).toString());
        calculation.insert(QStringLiteral("scopeId"), query.value(1).toString());
        calculation.insert(QStringLiteral("state"), query.value(2).toString());
        calculation.insert(QStringLiteral("engineVersion"), query.value(3).toString());
        calculation.insert(QStringLiteral("specificationsSnapshot"), parsedJson(query.value(4)));
        calculation.insert(QStringLiteral("calibrationSnapshot"), parsedJson(query.value(5)));
        calculation.insert(QStringLiteral("sourceSnapshot"), parsedJson(query.value(6)));
        calculation.insert(QStringLiteral("geometrySnapshot"), parsedJson(query.value(7)));
        calculation.insert(QStringLiteral("warnings"), parsedJson(query.value(8), QJsonArray()));
        calculation.insert(QStringLiteral("formulas"), parsedJson(query.value(9)));
        calculation.insert(QStringLiteral("resultSummary"), parsedJson(query.value(10)));
        calculation.insert(QStringLiteral("acceptedAt"), query.value(11).toString());
        calculation.insert(QStringLiteral("createdAt"), query.value(12).toString());
        QSqlQuery quantities(database);
        quantities.prepare(QStringLiteral("SELECT item_key, label, quantity, unit, details_json FROM quantity_results WHERE calculation_run_id=? ORDER BY item_key"));
        quantities.addBindValue(id);
        quantities.exec();
        QJsonArray items;
        while (quantities.next()) {
            QJsonObject item;
            item.insert(QStringLiteral("key"), quantities.value(0).toString());
            item.insert(QStringLiteral("label"), quantities.value(1).toString());
            item.insert(QStringLiteral("quantity"), quantities.value(2).toDouble());
            item.insert(QStringLiteral("unit"), quantities.value(3).toString());
            item.insert(QStringLiteral("details"), parsedJson(quantities.value(4)));
            items.append(item);
        }
        calculation.insert(QStringLiteral("quantities"), items);
        result.data.insert(QStringLiteral("calculation"), calculation);
        break;
    }
    case RedbeamQueryType::Tasks: {
        query.prepare(QStringLiteral(
            "SELECT t.id, t.title, t.state, t.created_by, t.created_at, t.updated_at, t.completed_at, COUNT(m.id) "
            "FROM tasks t LEFT JOIN messages m ON m.task_id=t.id GROUP BY t.id ORDER BY t.updated_at DESC LIMIT ?"));
        query.addBindValue(qBound(1, request.parameters.value(QStringLiteral("limit")).toInt(200), 1000));
        if (!query.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        QJsonArray tasks;
        while (query.next()) {
            QJsonObject task;
            task.insert(QStringLiteral("id"), query.value(0).toString());
            task.insert(QStringLiteral("title"), query.value(1).toString());
            task.insert(QStringLiteral("state"), query.value(2).toString());
            task.insert(QStringLiteral("createdBy"), query.value(3).toString());
            task.insert(QStringLiteral("createdAt"), query.value(4).toString());
            task.insert(QStringLiteral("updatedAt"), query.value(5).toString());
            task.insert(QStringLiteral("completedAt"), query.value(6).toString());
            task.insert(QStringLiteral("messageCount"), query.value(7).toInt());
            tasks.append(task);
        }
        result.data.insert(QStringLiteral("tasks"), tasks);
        break;
    }
    case RedbeamQueryType::Task: {
        const QString taskId = request.parameters.value(QStringLiteral("taskId")).toString();
        query.prepare(QStringLiteral("SELECT id, title, state, created_by, created_at, updated_at, completed_at FROM tasks WHERE id=?"));
        query.addBindValue(taskId);
        if (!query.exec() || !query.next()) return queryFailure(QStringLiteral("RB_TASK_NOT_FOUND"), QStringLiteral("The task does not exist."));
        QJsonObject task;
        task.insert(QStringLiteral("id"), query.value(0).toString());
        task.insert(QStringLiteral("title"), query.value(1).toString());
        task.insert(QStringLiteral("state"), query.value(2).toString());
        task.insert(QStringLiteral("createdBy"), query.value(3).toString());
        task.insert(QStringLiteral("createdAt"), query.value(4).toString());
        task.insert(QStringLiteral("updatedAt"), query.value(5).toString());
        task.insert(QStringLiteral("completedAt"), query.value(6).toString());
        QSqlQuery messages(database);
        messages.prepare(QStringLiteral("SELECT id, role, content_json, provider, created_at FROM messages WHERE task_id=? ORDER BY created_at"));
        messages.addBindValue(taskId);
        messages.exec();
        QHash<QString, QJsonArray> referencesByMessage;
        QSqlQuery references(database);
        references.prepare(QStringLiteral(
            "SELECT message_id, id, document_id, page_id, markup_id, scope_id, content_fingerprint, region_json, label, created_at "
            "FROM context_references WHERE task_id=? ORDER BY created_at, id"));
        references.addBindValue(taskId);
        if (references.exec()) {
            while (references.next()) {
                QJsonObject reference;
                reference.insert(QStringLiteral("id"), references.value(1).toString());
                reference.insert(QStringLiteral("documentId"), references.value(2).toString());
                reference.insert(QStringLiteral("pageId"), references.value(3).toString());
                reference.insert(QStringLiteral("markupId"), references.value(4).toString());
                reference.insert(QStringLiteral("scopeId"), references.value(5).toString());
                reference.insert(QStringLiteral("contentFingerprint"), references.value(6).toString());
                reference.insert(QStringLiteral("region"), parsedJson(references.value(7)));
                reference.insert(QStringLiteral("label"), references.value(8).toString());
                reference.insert(QStringLiteral("createdAt"), references.value(9).toString());
                referencesByMessage[references.value(0).toString()].append(reference);
            }
        }
        QJsonArray messageArray;
        while (messages.next()) {
            QJsonObject message;
            message.insert(QStringLiteral("id"), messages.value(0).toString());
            message.insert(QStringLiteral("role"), messages.value(1).toString());
            message.insert(QStringLiteral("content"), parsedJson(messages.value(2)));
            message.insert(QStringLiteral("provider"), messages.value(3).toString());
            message.insert(QStringLiteral("createdAt"), messages.value(4).toString());
            message.insert(QStringLiteral("contextReferences"), referencesByMessage.value(messages.value(0).toString()));
            messageArray.append(message);
        }
        task.insert(QStringLiteral("messages"), messageArray);
        QSqlQuery turns(database);
        turns.prepare(QStringLiteral(
            "SELECT at.id, th.provider, th.model, at.state, at.input_json, at.output_json, at.usage_json, at.error_json, at.started_at, at.completed_at "
            "FROM agent_turns at JOIN agent_threads th ON th.id=at.agent_thread_id "
            "WHERE th.task_id=? ORDER BY at.started_at"));
        turns.addBindValue(taskId);
        if (!turns.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), turns.lastError().text());
        QJsonArray turnArray;
        while (turns.next()) {
            QJsonObject turn;
            const QString turnId = turns.value(0).toString();
            turn.insert(QStringLiteral("id"), turnId);
            turn.insert(QStringLiteral("provider"), turns.value(1).toString());
            turn.insert(QStringLiteral("model"), turns.value(2).toString());
            turn.insert(QStringLiteral("state"), turns.value(3).toString());
            turn.insert(QStringLiteral("input"), parsedJson(turns.value(4)));
            turn.insert(QStringLiteral("output"), parsedJson(turns.value(5)));
            turn.insert(QStringLiteral("usage"), parsedJson(turns.value(6)));
            turn.insert(QStringLiteral("error"), parsedJson(turns.value(7)));
            turn.insert(QStringLiteral("startedAt"), turns.value(8).toString());
            turn.insert(QStringLiteral("completedAt"), turns.value(9).toString());

            QSqlQuery tools(database);
            tools.prepare(QStringLiteral(
                "SELECT id, tool_name, input_json, output_json, state, started_at, completed_at "
                "FROM agent_tool_calls WHERE agent_turn_id=? ORDER BY started_at, id"));
            tools.addBindValue(turnId);
            if (!tools.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), tools.lastError().text());
            QJsonArray toolArray;
            while (tools.next()) {
                QJsonObject tool;
                tool.insert(QStringLiteral("id"), tools.value(0).toString());
                tool.insert(QStringLiteral("name"), tools.value(1).toString());
                tool.insert(QStringLiteral("input"), parsedJson(tools.value(2)));
                tool.insert(QStringLiteral("output"), parsedJson(tools.value(3)));
                tool.insert(QStringLiteral("state"), tools.value(4).toString());
                tool.insert(QStringLiteral("startedAt"), tools.value(5).toString());
                tool.insert(QStringLiteral("completedAt"), tools.value(6).toString());
                toolArray.append(tool);
            }
            turn.insert(QStringLiteral("toolCalls"), toolArray);
            turnArray.append(turn);
        }
        task.insert(QStringLiteral("turns"), turnArray);
        result.data.insert(QStringLiteral("task"), task);
        break;
    }
    case RedbeamQueryType::Reviews: {
        query.prepare(QStringLiteral(
            "SELECT id, task_id, title, state, origin, actor_id, revision_of_id, summary_json, created_at, decided_at, last_error "
            "FROM change_sets ORDER BY created_at DESC LIMIT ?"));
        query.addBindValue(qBound(1, request.parameters.value(QStringLiteral("limit")).toInt(200), 1000));
        if (!query.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        QJsonArray reviews;
        while (query.next()) {
            QJsonObject review;
            const QString changeSetId = query.value(0).toString();
            review.insert(QStringLiteral("id"), changeSetId);
            review.insert(QStringLiteral("taskId"), query.value(1).toString());
            review.insert(QStringLiteral("title"), query.value(2).toString());
            review.insert(QStringLiteral("state"), query.value(3).toString());
            review.insert(QStringLiteral("origin"), query.value(4).toString());
            review.insert(QStringLiteral("actorId"), query.value(5).toString());
            review.insert(QStringLiteral("revisionOfId"), query.value(6).toString());
            review.insert(QStringLiteral("summary"), parsedJson(query.value(7)));
            review.insert(QStringLiteral("createdAt"), query.value(8).toString());
            review.insert(QStringLiteral("decidedAt"), query.value(9).toString());
            if (!query.value(10).toString().isEmpty()) {
                review.insert(QStringLiteral("lastError"), parsedJson(query.value(10)));
            }
            QSqlQuery items(database);
            items.prepare(QStringLiteral("SELECT ordinal, command_type, payload_json, result_json FROM change_set_items WHERE change_set_id=? ORDER BY ordinal"));
            items.addBindValue(changeSetId);
            items.exec();
            QJsonArray itemArray;
            while (items.next()) {
                const QJsonObject payload = parsedJson(items.value(2)).toObject();
                QJsonObject canvasTarget{{QStringLiteral("documentId"), payload.value(QStringLiteral("documentId"))},
                                         {QStringLiteral("pageId"), payload.value(QStringLiteral("pageId"))},
                                         {QStringLiteral("markupId"), payload.value(QStringLiteral("markupId"))}};
                if ((canvasTarget.value(QStringLiteral("documentId")).toString().isEmpty() || canvasTarget.value(QStringLiteral("pageId")).toString().isEmpty())
                    && !canvasTarget.value(QStringLiteral("markupId")).toString().isEmpty()) {
                    QSqlQuery markup(database);
                    markup.prepare(QStringLiteral("SELECT document_id, page_id FROM markups WHERE id=?"));
                    markup.addBindValue(canvasTarget.value(QStringLiteral("markupId")).toString());
                    if (markup.exec() && markup.next()) {
                        canvasTarget.insert(QStringLiteral("documentId"), markup.value(0).toString());
                        canvasTarget.insert(QStringLiteral("pageId"), markup.value(1).toString());
                    }
                }
                itemArray.append(QJsonObject{{QStringLiteral("ordinal"), items.value(0).toInt()},
                                             {QStringLiteral("commandType"), items.value(1).toString()},
                                             {QStringLiteral("payload"), payload},
                                             {QStringLiteral("canvasTarget"), canvasTarget},
                                             {QStringLiteral("result"), parsedJson(items.value(3))}});
            }
            review.insert(QStringLiteral("items"), itemArray);
            reviews.append(review);
        }
        result.data.insert(QStringLiteral("reviews"), reviews);
        break;
    }
    case RedbeamQueryType::Artifacts: {
        query.prepare(QStringLiteral("SELECT id, task_id, artifact_type, title, state, managed_path, metadata_json, created_at, updated_at FROM artifacts ORDER BY updated_at DESC LIMIT ?"));
        query.addBindValue(qBound(1, request.parameters.value(QStringLiteral("limit")).toInt(200), 1000));
        if (!query.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        QJsonArray artifacts;
        while (query.next()) {
            QJsonObject artifact;
            artifact.insert(QStringLiteral("id"), query.value(0).toString());
            artifact.insert(QStringLiteral("taskId"), query.value(1).toString());
            artifact.insert(QStringLiteral("artifactType"), query.value(2).toString());
            artifact.insert(QStringLiteral("title"), query.value(3).toString());
            artifact.insert(QStringLiteral("state"), query.value(4).toString());
            artifact.insert(QStringLiteral("managedPath"), query.value(5).toString());
            artifact.insert(QStringLiteral("metadata"), parsedJson(query.value(6)));
            artifact.insert(QStringLiteral("createdAt"), query.value(7).toString());
            artifact.insert(QStringLiteral("updatedAt"), query.value(8).toString());
            artifacts.append(artifact);
        }
        result.data.insert(QStringLiteral("artifacts"), artifacts);
        break;
    }
    case RedbeamQueryType::LegacyImports: {
        const bool unresolvedOnly = request.parameters.value(QStringLiteral("unresolvedOnly")).toBool(false);
        query.prepare(QStringLiteral(
            "SELECT id, document_id, source_kind, source_fingerprint, state, details_json, created_at, resolved_at "
            "FROM legacy_import_reports WHERE (?=0 OR (state='conflict' AND resolved_at IS NULL)) ORDER BY created_at DESC LIMIT ?"));
        query.addBindValue(unresolvedOnly ? 1 : 0);
        query.addBindValue(qBound(1, request.parameters.value(QStringLiteral("limit")).toInt(200), 1000));
        if (!query.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        QJsonArray imports;
        while (query.next()) {
            imports.append(QJsonObject{{QStringLiteral("id"), query.value(0).toString()},
                                       {QStringLiteral("documentId"), query.value(1).toString()},
                                       {QStringLiteral("sourceKind"), query.value(2).toString()},
                                       {QStringLiteral("sourceFingerprint"), query.value(3).toString()},
                                       {QStringLiteral("state"), query.value(4).toString()},
                                       {QStringLiteral("details"), parsedJson(query.value(5))},
                                       {QStringLiteral("createdAt"), query.value(6).toString()},
                                       {QStringLiteral("resolvedAt"), query.value(7).toString()}});
        }
        result.data.insert(QStringLiteral("legacyImports"), imports);
        break;
    }
    case RedbeamQueryType::Activity: {
        query.prepare(QStringLiteral("SELECT id, event_type, entity_type, entity_id, origin, actor_id, details_json, created_at FROM activity ORDER BY created_at DESC LIMIT ?"));
        query.addBindValue(qBound(1, request.parameters.value(QStringLiteral("limit")).toInt(200), 1000));
        if (!query.exec()) return queryFailure(QStringLiteral("RB_QUERY_FAILED"), query.lastError().text());
        QJsonArray events;
        while (query.next()) {
            QJsonObject event;
            event.insert(QStringLiteral("id"), query.value(0).toString());
            event.insert(QStringLiteral("eventType"), query.value(1).toString());
            event.insert(QStringLiteral("entityType"), query.value(2).toString());
            event.insert(QStringLiteral("entityId"), query.value(3).toString());
            event.insert(QStringLiteral("origin"), query.value(4).toString());
            event.insert(QStringLiteral("actorId"), query.value(5).toString());
            event.insert(QStringLiteral("details"), parsedJson(query.value(6)));
            event.insert(QStringLiteral("createdAt"), query.value(7).toString());
            events.append(event);
        }
        result.data.insert(QStringLiteral("activity"), events);
        break;
    }
    case RedbeamQueryType::JobStatus: {
        const QString jobId = request.parameters.value(QStringLiteral("jobId")).toString();
        query.prepare(QStringLiteral("SELECT id, kind, state, progress, cancellation_requested, input_json, result_json, error_message, created_at, updated_at FROM jobs WHERE id=?"));
        query.addBindValue(jobId);
        if (!query.exec() || !query.next()) return queryFailure(QStringLiteral("RB_JOB_NOT_FOUND"), QStringLiteral("The job does not exist."));
        QJsonObject job;
        job.insert(QStringLiteral("id"), query.value(0).toString());
        job.insert(QStringLiteral("kind"), query.value(1).toString());
        job.insert(QStringLiteral("state"), query.value(2).toString());
        job.insert(QStringLiteral("progress"), query.value(3).toDouble());
        job.insert(QStringLiteral("cancellationRequested"), query.value(4).toBool());
        job.insert(QStringLiteral("input"), parsedJson(query.value(5)));
        job.insert(QStringLiteral("result"), parsedJson(query.value(6)));
        job.insert(QStringLiteral("errorMessage"), query.value(7).toString());
        job.insert(QStringLiteral("createdAt"), query.value(8).toString());
        job.insert(QStringLiteral("updatedAt"), query.value(9).toString());
        result.data.insert(QStringLiteral("job"), job);
        break;
    }
    }
    return result;
}
