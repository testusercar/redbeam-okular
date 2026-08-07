/*
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2003 Benjamin Meyer <benjamin@csh.rit.edu>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2003 Luboš Luňák <l.lunak@kde.org>
    SPDX-FileCopyrightText: 2004 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2004 Albert Astals Cid <aacid@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef _OKULAR_SHELL_H_
#define _OKULAR_SHELL_H_

#include "config-okular.h"
#include <QAction>
#include <QList>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPointer>
#include <kparts/mainwindow.h>
#include <kparts/readwritepart.h>

#if HAVE_DBUS
#include <QDBusAbstractAdaptor> // for Q_NOREPLY
#else
#define Q_NOREPLY
#endif
#include <QStackedWidget>

#include <memory>

#include "welcomescreen.h"

class Sidebar;
class RedbeamProjectNavigation;
class RedbeamProjectSession;
class RedbeamWorkspaceTopBar;
class RedbeamScopeDock;
class RedbeamRightWorkspace;
class RedbeamContextWindow;
class RedbeamSettingsPage;
class KRecentFilesAction;
class KToggleAction;
class QTabWidget;
class QDockWidget;
class QGridLayout;
class QDialog;
class QResizeEvent;
class KPluginFactory;
template<typename T>
class QFutureWatcher;
struct RedbeamCatalogResult;

/**
 * This is the application "Shell".  It has a menubar and a toolbar
 * but relies on the "Part" to do all the real work.
 *
 * @short Application Shell
 * @author Wilco Greven <greven@kde.org>
 * @version 0.1
 */
class Shell : public KParts::MainWindow
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.okular")

    friend class MainShellTest;
    friend class AnnotationToolBarTest;

public:
    /**
     * Constructor
     */
    explicit Shell(const QString &serializedOptions = QString());

    /**
     * Default Destructor
     */
    ~Shell() override;

    QSize sizeHint() const override;

    /**
     * Returns false if Okular component wasn't found
     **/
    bool isValid() const;

    bool openDocument(const QUrl &url, const QString &serializedOptions);

    bool openProjectFolder(const QString &rootPath);

public Q_SLOTS:
    Q_SCRIPTABLE Q_NOREPLY void tryRaise(const QString &startupId);
    Q_SCRIPTABLE bool openDocument(const QString &urlString, const QString &serializedOptions = QString());
    Q_SCRIPTABLE bool canOpenDocs(int numDocs, int desktop);
    void openSettings(const QString &categoryId = QStringLiteral("general"), const QString &settingId = QString());
    void returnToWorkspace();
    Q_SCRIPTABLE bool ownsProjectForDocument(const QString &urlString) const;

protected:
    /**
     * This method is called when it is time for the app to save its
     * properties for session management purposes.
     */
    void saveProperties(KConfigGroup &) override;

    /**
     * This method is called when this app is restored.  The KConfig
     * object points to the session management config file that was saved
     * with @ref saveProperties
     */
    void readProperties(const KConfigGroup &) override;

    void readSettings();
    void writeSettings();
    void setFullScreen(bool);

    using KParts::MainWindow::setCaption;
    void setCaption(const QString &caption) override;

    bool queryClose() override;

    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private Q_SLOTS:
    void fileOpen();
    void openProjectFolderDialog();
    void refreshProjectCatalog();
    void finishProjectCatalog();
    void openProjectDocument(const QUrl &url);

    void slotUpdateFullScreen();
    void slotShowMenubar();

    void openUrl(const QUrl &url, const QString &serializedOptions = QString());
    void showOpenRecentMenu();
    void closeUrl();
    void print();
    void setPrintEnabled(bool enabled);
    void setCloseEnabled(bool enabled);
    void setTabIcon(const QMimeType &mimeType);
    void handleDroppedUrls(const QList<QUrl> &urls);
    void triggerUpdateRecentItems(const int maxItems);

    /**
     * Opens of a newly signed file
     *
     * This is separated out from the "normal" open url
     * to be allowed to have different rules for this
     * (rules could be open in tab, open in new window, replace
     * current document)
     *
     * \param filePath path to signed file
     * \param pageNumber page to show (1-indexed)
     */
    void openNewlySignedFile(const QString &path, int pageNumber);

    // Tab event handlers
    void setActiveTab(int tab);
    void closeTab(int tab);
    void activateNextTab();
    void activatePrevTab();
    void undoCloseTab();
    void moveTabData(int from, int to);

    void slotFitWindowToPage(const QSize pageViewSize, const QSize pageSize);

    void hideWelcomeScreen();
    void showWelcomeScreen();
    void refreshRecentProjectsOnWelcomeScreen();

    void forgetRecentProject(QUrl const &url);

Q_SIGNALS:
    void moveSplitter(int sideWidgetSize);

private:
    void saveRecents();
    void saveRecentProjects();
    void setupAccel();
    void setupActions();
    void applyShortcutOverrides(KActionCollection *collection);
    void openNewTab(const QUrl &url, const QString &serializedOptions);
    void applyOptionsToPart(QObject *part, const QString &serializedOptions);
    void connectPart(const KParts::ReadWritePart *part);
    int findTabIndex(QObject *sender) const;
    int findTabIndex(const QUrl &url) const;
    void readRecentFilesSettings();
    void startProjectCatalog();
    QString projectDocumentIdForUrl(const QUrl &url) const;
    void attachProjectToPart(KParts::ReadWritePart *part, const QString &documentId = QString());
    void setupRedbeamWorkspace();
    void applyRedbeamChrome();
    void showRedbeamEmptyState();
    void updateRedbeamWorkspaceViewer();
    void updateRedbeamBottomHeight();
    void popOutRedbeamScopeWorkspace();
    void restoreRedbeamScopeWorkspace();
    bool routeProjectDocumentOpen(const QUrl &url, const QString &serializedOptions);
    RedbeamContextWindow *createRedbeamContextWindow(const QUrl &initialDocument = {});
    RedbeamContextWindow *openProjectDocumentInNewWindow(const QUrl &url);
    void openRedbeamContextWindow();

private:
    void reloadAllXML();
    bool eventFilter(QObject *obj, QEvent *event) override;

    KPluginFactory *m_partFactory;
    KRecentFilesAction *m_recent;
    KRecentFilesAction *m_recentProjects = nullptr;
    QStringList m_fileformats;
    bool m_fileformatsscanned;
    QAction *m_printAction;
    QAction *m_closeAction;
    KToggleAction *m_fullScreenAction;
    KToggleAction *m_showMenuBarAction;
    bool m_menuBarWasShown, m_toolBarWasShown;
    bool m_unique;
    QTabWidget *m_tabWidget;
    KToggleAction *m_openInTab;
    WelcomeScreen *m_welcomeScreen;
    QStackedWidget *m_centralStackedWidget;
    QWidget *m_redbeamCentralHost = nullptr;
    QGridLayout *m_redbeamCentralLayout = nullptr;
    Sidebar *m_sidebar = nullptr;

    struct TabState {
        explicit TabState(KParts::ReadWritePart *p)
            : part(p)
            , printEnabled(false)
            , closeEnabled(false)
        {
        }
        KParts::ReadWritePart *part;
        bool printEnabled;
        bool closeEnabled;
    };
    QList<TabState> m_tabs;
    QList<QUrl> m_closedTabUrls;
    QAction *m_nextTabAction;
    QAction *m_prevTabAction;
    QAction *m_undoCloseTab;
    QAction *m_showSidebarAction = nullptr;
    QAction *m_lockSidebarAction = nullptr;
    QAction *m_openProjectAction = nullptr;
    RedbeamProjectNavigation *m_projectNavigation = nullptr;
    std::unique_ptr<RedbeamProjectSession> m_projectSession;
    QFutureWatcher<RedbeamCatalogResult> *m_catalogWatcher = nullptr;
    QString m_projectRoot;
    QString m_redbeamWindowId;
    RedbeamWorkspaceTopBar *m_redbeamTopBar = nullptr;
    RedbeamScopeDock *m_redbeamScopeDock = nullptr;
    RedbeamRightWorkspace *m_redbeamRightWorkspace = nullptr;
    QDockWidget *m_redbeamRightDock = nullptr;
    QWidget *m_redbeamScopeDockHost = nullptr;
    QPointer<QDialog> m_redbeamScopeWindow;
    int m_redbeamScopeDockedState = 0;
    QWidget *m_redbeamEmptyState = nullptr;
    QPointer<RedbeamContextWindow> m_redbeamContextWindow;
    RedbeamSettingsPage *m_redbeamSettingsPage = nullptr;
    QPointer<QWidget> m_settingsReturnWidget;
    QPointer<QWidget> m_settingsReturnFocus;
    bool m_settingsSidebarWasVisible = false;
    bool m_settingsRightDockWasVisible = false;
    bool m_settingsBottomDockWasVisible = false;
    bool m_settingsOpen = false;
    QPointer<QWidget> m_redbeamExternalOpenTarget;
    bool m_redbeamRightDrawerOpened = false;
    bool m_redbeamLeftRailOnly = false;

    bool m_isValid;
};

#endif

// vim:ts=2:sw=2:tw=78:et
