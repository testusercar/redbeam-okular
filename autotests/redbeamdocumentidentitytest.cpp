// SPDX-FileCopyrightText: 2026 Redbeam contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../part/redbeamdocumentidentity.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

class RedbeamDocumentIdentityTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void contentIdentitySurvivesRename();
    void contentIdentityChangesWithContent();
};

void RedbeamDocumentIdentityTest::contentIdentitySurvivesRename()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString originalPath = directory.filePath(QStringLiteral("original.pdf"));
    const QString renamedPath = directory.filePath(QStringLiteral("renamed.pdf"));

    QFile original(originalPath);
    QVERIFY(original.open(QIODevice::WriteOnly));
    QCOMPARE(original.write("%PDF-redbeam-test"), qint64(17));
    original.close();

    const QString originalContentIdentity = Redbeam::documentContentFingerprint(originalPath);
    const QString originalPathIdentity = Redbeam::documentPathFingerprint(originalPath);
    QVERIFY(!originalContentIdentity.isEmpty());
    QVERIFY(QFile::rename(originalPath, renamedPath));

    QCOMPARE(Redbeam::documentContentFingerprint(renamedPath), originalContentIdentity);
    QVERIFY(Redbeam::documentPathFingerprint(renamedPath) != originalPathIdentity);
}

void RedbeamDocumentIdentityTest::contentIdentityChangesWithContent()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString documentPath = directory.filePath(QStringLiteral("drawing.pdf"));

    QFile document(documentPath);
    QVERIFY(document.open(QIODevice::WriteOnly));
    QCOMPARE(document.write("%PDF-redbeam-a"), qint64(14));
    document.close();
    const QString firstIdentity = Redbeam::documentContentFingerprint(documentPath);

    QVERIFY(document.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(document.write("%PDF-redbeam-b"), qint64(14));
    document.close();

    QVERIFY(Redbeam::documentContentFingerprint(documentPath) != firstIdentity);
}

QTEST_GUILESS_MAIN(RedbeamDocumentIdentityTest)

#include "redbeamdocumentidentitytest.moc"
