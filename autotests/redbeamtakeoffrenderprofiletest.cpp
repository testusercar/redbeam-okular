/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../part/redbeamtakeoffrenderprofile.h"

#include <QTest>

class RedbeamTakeoffRenderProfileTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void protectsSharePointCacheDestinations();
    void contentAddressedCacheKeyIsStable();
};

void RedbeamTakeoffRenderProfileTest::protectsSharePointCacheDestinations()
{
    QVERIFY(RedbeamTakeoffRenderService::isProtectedSharePointPath(
        QStringLiteral("C:/Users/aaron/Maxxit Group/MAXXiT Systems Team Site - Ramp/project/cache")));
    QVERIFY(RedbeamTakeoffRenderService::isProtectedSharePointPath(
        QStringLiteral("c:\\users\\aaron\\maxxit group\\MAXXiT Systems Team Site - Ramp")));
    QVERIFY(!RedbeamTakeoffRenderService::isProtectedSharePointPath(
        QStringLiteral("C:/Users/aaron/Dev Projects/260807 - REDBEAM ML Training/REDBEAM TAKEOFF TRAINING DATASET/cache")));
}

void RedbeamTakeoffRenderProfileTest::contentAddressedCacheKeyIsStable()
{
    RedbeamTakeoffRenderProfile profile;
    const QString first = RedbeamTakeoffRenderService::cacheKey(QString(64, QLatin1Char('A')), 17, profile);
    const QString second = RedbeamTakeoffRenderService::cacheKey(QString(64, QLatin1Char('a')), 17, profile);
    QCOMPARE(first, second);
    QCOMPARE(first.size(), 64);

    profile.boundaryDpi = 301;
    QVERIFY(RedbeamTakeoffRenderService::cacheKey(QString(64, QLatin1Char('A')), 17, profile) != first);
    QVERIFY(RedbeamTakeoffRenderService::cacheKey(QString(64, QLatin1Char('A')), 18, RedbeamTakeoffRenderProfile()) != first);
}

QTEST_GUILESS_MAIN(RedbeamTakeoffRenderProfileTest)
#include "redbeamtakeoffrenderprofiletest.moc"
