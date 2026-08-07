/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMSETTINGSSERVICE_H
#define REDBEAMSETTINGSSERVICE_H

#include "redbeamprojectexport.h"

#include <QObject>
#include <QStringList>
#include <QVariant>

#include <memory>

class QSettings;

enum class RedbeamSettingType {
    Boolean,
    Integer,
    String,
    Choice,
    Color,
    Action,
};

struct RedbeamSettingChoice {
    QString value;
    QString label;
};

struct RedbeamSettingDescriptor {
    QString id;
    QString categoryId;
    QString section;
    QString title;
    QString description;
    QStringList searchAliases;
    RedbeamSettingType type = RedbeamSettingType::String;
    QVariant defaultValue;
    QList<RedbeamSettingChoice> choices;
    int minimum = 0;
    int maximum = 100;
    int step = 1;
    bool explicitActionRequired = false;
};

struct RedbeamSettingsCategory {
    QString id;
    QString title;
    QString iconName;
};

/**
 * The application-owned preference boundary for REDBEAM.
 *
 * New code reads and writes settings only through this service. During the
 * migration release, selected values are mirrored to Okular's KConfig keys so
 * the existing viewer can keep applying them without rewriting project data.
 */
class REDBEAMPROJECT_EXPORT RedbeamSettingsService : public QObject
{
    Q_OBJECT

public:
    static constexpr int CurrentSchemaVersion = 1;

    static RedbeamSettingsService *instance();

    explicit RedbeamSettingsService(QObject *parent = nullptr, const QString &settingsFile = QString(), bool runMigration = true);
    ~RedbeamSettingsService() override;

    const QList<RedbeamSettingsCategory> &categories() const;
    const QList<RedbeamSettingDescriptor> &descriptors() const;
    QList<RedbeamSettingDescriptor> descriptorsForCategory(const QString &categoryId) const;
    const RedbeamSettingDescriptor *descriptor(const QString &settingId) const;

    QVariant value(const QString &settingId) const;
    bool hasExplicitValue(const QString &settingId) const;
    bool setValue(const QString &settingId, const QVariant &value, QString *errorMessage = nullptr);
    bool resetCategory(const QString &categoryId, QString *errorMessage = nullptr);
    bool resetAll(QString *errorMessage = nullptr);

    QString shortcutOverride(const QString &commandId) const;
    QStringList shortcutOverrideIds() const;
    bool setShortcutOverride(const QString &commandId, const QString &portableSequence, QString *errorMessage = nullptr);
    bool resetShortcutOverride(const QString &commandId, QString *errorMessage = nullptr);

    int schemaVersion() const;
    void migrateLegacySettings();

Q_SIGNALS:
    void settingChanged(const QString &settingId, const QVariant &value);
    void settingsReset();

private:
    void buildRegistry();
    QVariant normalizedValue(const RedbeamSettingDescriptor &descriptor, const QVariant &value, bool *valid) const;
    QVariant legacyValue(const QString &settingId, bool *found) const;
    void mirrorLegacyValue(const QString &settingId, const QVariant &value);
    QString storageKey(const QString &settingId) const;
    bool syncOrRollback(const QString &key, const QVariant &oldValue, bool hadOldValue, QString *errorMessage);
    QString shortcutStorageKey(const QString &commandId) const;

    std::unique_ptr<QSettings> m_settings;
    QList<RedbeamSettingsCategory> m_categories;
    QList<RedbeamSettingDescriptor> m_descriptors;
    bool m_isolatedStorage = false;
};

#endif
