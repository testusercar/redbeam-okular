/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMSETTINGSPAGE_H
#define REDBEAMSETTINGSPAGE_H

#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QPointer>
#include <QVariant>
#include <QWidget>

class QAction;
class KActionCollection;
class QComboBox;
class QFrame;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QScrollArea;
class QStackedWidget;
class QTreeWidget;

class RedbeamSettingsPage : public QWidget
{
    Q_OBJECT

public:
    explicit RedbeamSettingsPage(QWidget *parent = nullptr, bool initializeProvider = true);

    void openSetting(const QString &categoryId = QStringLiteral("general"), const QString &settingId = QString());
    void setActionCollections(const QList<KActionCollection *> &collections);

Q_SIGNALS:
    void backRequested();

private:
    QWidget *createCategoryPage(const QString &categoryId, const QString &title);
    QWidget *createSettingControl(const QString &settingId, QWidget *parent);
    QWidget *createProviderPanel(QWidget *parent);
    QWidget *createShortcutPanel(QWidget *parent);
    void rebuildSidebar();
    void showSearchResults(const QString &query);
    void syncControl(const QString &settingId);
    void writeControlValue(const QString &settingId, const QVariant &value);
    void showInlineError(const QString &message);
    void activateSidebarItem(int row);
    void handleExplicitAction(const QString &settingId);
    void refreshProviderControls();
    void refreshShortcutTable();
    QAction *shortcutAction(const QString &commandId) const;
    void applySelectedShortcut();
    void resetSelectedShortcut();
    void resetAllShortcuts();
    QString systemInformation() const;

    QListWidget *m_sidebar = nullptr;
    QLineEdit *m_search = nullptr;
    QStackedWidget *m_pages = nullptr;
    QLabel *m_error = nullptr;
    QHash<QString, QWidget *> m_pageByCategory;
    QHash<QString, QScrollArea *> m_scrollByCategory;
    QHash<QString, QWidget *> m_controlBySetting;
    QHash<QString, QFrame *> m_rowBySetting;
    QString m_currentCategory = QStringLiteral("general");
    bool m_syncingControl = false;

    QWidget *m_providerPanel = nullptr;
    QComboBox *m_providerAuth = nullptr;
    QLineEdit *m_providerSecret = nullptr;
    QComboBox *m_providerModel = nullptr;
    QLabel *m_providerStatus = nullptr;

    QList<KActionCollection *> m_actionCollections;
    QHash<QString, QList<QKeySequence>> m_defaultShortcuts;
    QTreeWidget *m_shortcutTable = nullptr;
    QLineEdit *m_shortcutSearch = nullptr;
    QKeySequenceEdit *m_shortcutEditor = nullptr;
    QLabel *m_shortcutConflict = nullptr;
    bool m_initializeProvider = true;
};

#endif
