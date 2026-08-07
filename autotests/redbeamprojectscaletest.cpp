/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../redbeam/redbeamprojectsession.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

class RedbeamProjectScaleTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void pilotScaleQueriesRemainResponsiveDuringWriteLoad();
};

namespace
{
QString fixtureId(const QString &prefix, int value)
{
    return QStringLiteral("%1-0000-4000-8000-%2").arg(prefix, QString::number(value).rightJustified(12, QLatin1Char('0')));
}

void requireExec(QSqlQuery &query, const char *operation)
{
    if (!query.exec()) qFatal("%s failed: %s", operation, qPrintable(query.lastError().text()));
}
}

void RedbeamProjectScaleTest::pilotScaleQueriesRemainResponsiveDuringWriteLoad()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    RedbeamProjectSession session;
    QString error;
    QVERIFY2(session.open(directory.path(), {}, &error), qPrintable(error));

    const QString writerConnection = QStringLiteral("redbeam-scale-writer");
    {
        QSqlDatabase writer = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), writerConnection);
        writer.setDatabaseName(session.store()->databasePath());
        QVERIFY2(writer.open(), qPrintable(writer.lastError().text()));
        QSqlQuery pragma(writer);
        QVERIFY2(pragma.exec(QStringLiteral("PRAGMA foreign_keys=ON")), qPrintable(pragma.lastError().text()));
        QVERIFY2(pragma.exec(QStringLiteral("PRAGMA journal_mode=WAL")), qPrintable(pragma.lastError().text()));
        QVERIFY(writer.transaction());

        const QString now = QStringLiteral("2026-01-01T00:00:00.000Z");
        QSqlQuery document(writer);
        document.prepare(QStringLiteral(
            "INSERT INTO documents(id, relative_path, display_name, kind, status, size_bytes, availability, created_at, updated_at) "
            "VALUES(?, ?, ?, 'drawing', 'current', 1000, 'local', ?, ?)"));
        QSqlQuery page(writer);
        page.prepare(QStringLiteral(
            "INSERT INTO pages(id, document_id, page_number, label, width_pdf_points, height_pdf_points, native_text_available, created_at, updated_at) "
            "VALUES(?, ?, 0, ?, 612, 792, 1, ?, ?)"));
        for (int index = 0; index < 2000; ++index) {
            const QString documentId = fixtureId(QStringLiteral("doc0"), index);
            const QString pageId = fixtureId(QStringLiteral("page"), index);
            const QString fileName = QStringLiteral("Drawings/A%1.pdf").arg(index, 4, 10, QLatin1Char('0'));
            document.bindValue(0, documentId);
            document.bindValue(1, fileName);
            document.bindValue(2, fileName);
            document.bindValue(3, now);
            document.bindValue(4, now);
            requireExec(document, "insert scale document");
            page.bindValue(0, pageId);
            page.bindValue(1, documentId);
            page.bindValue(2, QStringLiteral("A%1").arg(index, 4, 10, QLatin1Char('0')));
            page.bindValue(3, now);
            page.bindValue(4, now);
            requireExec(page, "insert scale page");
        }

        QSqlQuery scope(writer);
        scope.prepare(QStringLiteral(
            "INSERT INTO scopes(id, label, scope_type, color, specifications_json, created_at, updated_at) "
            "VALUES(?, ?, 'panels', '#6f7785', '{}', ?, ?)"));
        for (int index = 0; index < 50; ++index) {
            scope.bindValue(0, fixtureId(QStringLiteral("scop"), index));
            scope.bindValue(1, QStringLiteral("Scope %1").arg(index + 1));
            scope.bindValue(2, now);
            scope.bindValue(3, now);
            requireExec(scope, "insert scale scope");
        }

        QSqlQuery markup(writer);
        markup.prepare(QStringLiteral(
            "INSERT INTO markups(id, document_id, page_id, scope_id, kind, geometry_json, origin, review_state, created_at, updated_at) "
            "VALUES(?, ?, ?, ?, 'area', '{}', 'import', 'accepted', ?, ?)"));
        for (int index = 0; index < 100000; ++index) {
            const int documentIndex = index % 2000;
            markup.bindValue(0, fixtureId(QStringLiteral("mark"), index));
            markup.bindValue(1, fixtureId(QStringLiteral("doc0"), documentIndex));
            markup.bindValue(2, fixtureId(QStringLiteral("page"), documentIndex));
            markup.bindValue(3, fixtureId(QStringLiteral("scop"), index % 50));
            markup.bindValue(4, now);
            markup.bindValue(5, now);
            requireExec(markup, "insert scale markup");
        }

        // A second viewer/query connection must remain responsive while indexing
        // or import work owns an uncommitted WAL write transaction.
        QElapsedTimer timer;
        timer.start();
        const RedbeamQueryResult liveSummary = session.queries()->execute({RedbeamQueryType::ProjectSummary, {}});
        QVERIFY2(liveSummary.ok, qPrintable(liveSummary.errorMessage));
        QVERIFY2(timer.elapsed() < 500, "Project summary blocked behind the scale write transaction.");

        document.finish();
        page.finish();
        scope.finish();
        markup.finish();
        pragma.finish();
        QVERIFY2(writer.commit(), qPrintable(writer.lastError().text()));

        timer.restart();
        const RedbeamQueryResult documents = session.queries()->execute({RedbeamQueryType::Documents, {}});
        QVERIFY2(documents.ok, qPrintable(documents.errorMessage));
        QCOMPARE(documents.data.value(QStringLiteral("documents")).toArray().size(), 2000);
        QVERIFY2(timer.elapsed() < 2000, "Loading the 2,000-document project list exceeded the pilot responsiveness gate.");

        timer.restart();
        const RedbeamQueryResult projection = session.queries()->execute(
            {RedbeamQueryType::PageMarkupProjection, {{QStringLiteral("pageId"), fixtureId(QStringLiteral("page"), 0)}}});
        QVERIFY2(projection.ok, qPrintable(projection.errorMessage));
        QCOMPARE(projection.data.value(QStringLiteral("markups")).toArray().size(), 50);
        QVERIFY2(timer.elapsed() < 500, "A page markup projection exceeded the pilot responsiveness gate.");

        timer.restart();
        const RedbeamQueryResult workspace = session.queries()->execute(
            {RedbeamQueryType::ScopeWorkspace, {{QStringLiteral("scopeId"), fixtureId(QStringLiteral("scop"), 0)}}});
        QVERIFY2(workspace.ok, qPrintable(workspace.errorMessage));
        QCOMPARE(workspace.data.value(QStringLiteral("markupCount")).toInt(), 2000);
        QVERIFY2(timer.elapsed() < 500, "A 100,000-markup scope count exceeded the pilot responsiveness gate.");

        writer.close();
    }
    QSqlDatabase::removeDatabase(writerConnection);
}

QTEST_GUILESS_MAIN(RedbeamProjectScaleTest)

#include "redbeamprojectscaletest.moc"
