/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../redbeam/redbeamsettingsservice.h"

#include <QFile>
#include <QSettings>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class RedbeamSettingsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void registryAndFocusedDefaults();
    void validationPersistenceAndNotifications();
    void categoryAndAllResetPreserveUnrelatedData();
    void migrationIsIdempotentAndPreservesLegacyKeys();
    void persistenceFailureRollsBack();
    void shortcutOverridesPersistAndReset();
};

void RedbeamSettingsTest::registryAndFocusedDefaults()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    RedbeamSettingsService service(nullptr, directory.filePath(QStringLiteral("settings.ini")), false);
    QCOMPARE(service.categories().size(), 10);
    QSet<QString> categoryIds;
    for (const auto &category : service.categories()) {
        QVERIFY2(!service.descriptorsForCategory(category.id).isEmpty(), qPrintable(category.id));
        categoryIds.insert(category.id);
    }
    QSet<QString> settingIds;
    for (const auto &descriptor : service.descriptors()) {
        QVERIFY(!descriptor.id.isEmpty());
        QVERIFY(categoryIds.contains(descriptor.categoryId));
        QVERIFY(!settingIds.contains(descriptor.id));
        settingIds.insert(descriptor.id);
        if (descriptor.type == RedbeamSettingType::Action) QVERIFY(descriptor.explicitActionRequired);
    }
    QCOMPARE(service.value(QStringLiteral("input.deviceMode")).toString(), QStringLiteral("mouse"));
    QCOMPARE(service.value(QStringLiteral("takeoff.newProjectUnits")).toString(), QStringLiteral("askRememberLast"));
    QCOMPARE(service.value(QStringLiteral("agent.defaultContext")).toString(), QStringLiteral("currentDocument"));
    QCOMPARE(service.value(QStringLiteral("files.changedPdfReview")).toBool(), true);
    QCOMPARE(service.value(QStringLiteral("general.restoreProjectWindows")).toBool(), true);
    QCOMPARE(service.value(QStringLiteral("appearance.dimPageContent")).toBool(), false);
}

void RedbeamSettingsTest::validationPersistenceAndNotifications()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("settings.ini"));
    RedbeamSettingsService service(nullptr, path, false);
    QSignalSpy changes(&service, &RedbeamSettingsService::settingChanged);
    QString error;
    QVERIFY(!service.setValue(QStringLiteral("input.defaultZoom"), 501, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(service.value(QStringLiteral("input.defaultZoom")).toInt(), 100);
    QVERIFY(!service.setValue(QStringLiteral("takeoff.favoritePresets"), QStringLiteral("length,freehand-editor"), &error));
    QCOMPARE(service.value(QStringLiteral("takeoff.favoritePresets")).toString(), QStringLiteral("length,area,count,highlighter,note"));
    QVERIFY(service.setValue(QStringLiteral("input.defaultZoom"), 125, &error));
    QCOMPARE(changes.size(), 1);
    QSettings stored(path, QSettings::IniFormat);
    QCOMPARE(stored.value(QStringLiteral("Redbeam/AppSettings/input.defaultZoom")).toInt(), 125);
}

void RedbeamSettingsTest::categoryAndAllResetPreserveUnrelatedData()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("settings.ini"));
    QSettings unrelated(path, QSettings::IniFormat);
    unrelated.setValue(QStringLiteral("Redbeam/Projects/do-not-delete"), QStringLiteral("project-state"));
    unrelated.setValue(QStringLiteral("Redbeam/Providers/credential-reference"), QStringLiteral("credential-state"));
    unrelated.sync();
    RedbeamSettingsService service(nullptr, path, false);
    QVERIFY(service.setValue(QStringLiteral("appearance.theme"), QStringLiteral("dark")));
    QVERIFY(service.setValue(QStringLiteral("input.deviceMode"), QStringLiteral("touchpad")));
    QVERIFY(service.resetCategory(QStringLiteral("appearance")));
    QCOMPARE(service.value(QStringLiteral("appearance.theme")).toString(), QStringLiteral("system"));
    QCOMPARE(service.value(QStringLiteral("input.deviceMode")).toString(), QStringLiteral("touchpad"));
    QVERIFY(service.resetAll());
    QSettings after(path, QSettings::IniFormat);
    QCOMPARE(after.value(QStringLiteral("Redbeam/Projects/do-not-delete")).toString(), QStringLiteral("project-state"));
    QCOMPARE(after.value(QStringLiteral("Redbeam/Providers/credential-reference")).toString(), QStringLiteral("credential-state"));
}

void RedbeamSettingsTest::migrationIsIdempotentAndPreservesLegacyKeys()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("settings.ini"));
    QSettings legacy(path, QSettings::IniFormat);
    legacy.setValue(QStringLiteral("Redbeam/Providers/active"), QStringLiteral("claude"));
    legacy.setValue(QStringLiteral("Redbeam/Evaluation/optIn"), true);
    legacy.sync();
    RedbeamSettingsService service(nullptr, path, true);
    QCOMPARE(service.schemaVersion(), RedbeamSettingsService::CurrentSchemaVersion);
    QCOMPARE(service.value(QStringLiteral("agent.provider")).toString(), QStringLiteral("claude"));
    QCOMPARE(service.value(QStringLiteral("agent.evaluationHistory")).toBool(), true);
    service.migrateLegacySettings();
    QSettings after(path, QSettings::IniFormat);
    QCOMPARE(after.value(QStringLiteral("Redbeam/Providers/active")).toString(), QStringLiteral("claude"));
    QCOMPARE(after.value(QStringLiteral("Redbeam/Evaluation/optIn")).toBool(), true);
}

void RedbeamSettingsTest::persistenceFailureRollsBack()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString blocker = directory.filePath(QStringLiteral("not-a-directory"));
    QFile file(blocker);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("block");
    file.close();
    RedbeamSettingsService service(nullptr, blocker + QStringLiteral("/settings.ini"), false);
    QString error;
    QVERIFY(!service.setValue(QStringLiteral("input.deviceMode"), QStringLiteral("touchpad"), &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(service.value(QStringLiteral("input.deviceMode")).toString(), QStringLiteral("mouse"));
}

void RedbeamSettingsTest::shortcutOverridesPersistAndReset()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    RedbeamSettingsService service(nullptr, directory.filePath(QStringLiteral("settings.ini")), false);
    QVERIFY(service.setShortcutOverride(QStringLiteral("redbeam_settings"), QStringLiteral("Ctrl+,")));
    QCOMPARE(service.shortcutOverride(QStringLiteral("redbeam_settings")), QStringLiteral("Ctrl+,"));
    QVERIFY(service.shortcutOverrideIds().contains(QStringLiteral("redbeam_settings")));
    QVERIFY(service.resetShortcutOverride(QStringLiteral("redbeam_settings")));
    QVERIFY(!service.shortcutOverrideIds().contains(QStringLiteral("redbeam_settings")));
}

QTEST_GUILESS_MAIN(RedbeamSettingsTest)

#include "redbeamsettingstest.moc"
