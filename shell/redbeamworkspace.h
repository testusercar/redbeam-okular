/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMWORKSPACE_H
#define REDBEAMWORKSPACE_H

#include <QElapsedTimer>
#include <QJsonArray>
#include <QHash>
#include <QMainWindow>
#include <QJsonObject>
#include <QPointer>
#include <QRectF>
#include <QToolBar>
#include <QUrl>
#include <QVariant>
#include <QWidget>

class KPluginFactory;
class QAction;
class QComboBox;
class QDoubleSpinBox;
class QDockWidget;
class QEvent;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPoint;
class QResizeEvent;
class QScrollArea;
class QSpinBox;
class QStackedWidget;
class QSplitter;
class QTabWidget;
class QTabBar;
class QTextEdit;
class QTimer;
class QToolButton;
class QTreeWidget;
class QVBoxLayout;
namespace KParts
{
class ReadWritePart;
}
class RedbeamProjectSession;

class RedbeamWorkspaceTopBar : public QToolBar
{
    Q_OBJECT

public:
    explicit RedbeamWorkspaceTopBar(QWidget *parent = nullptr);
    void setSession(RedbeamProjectSession *session);
    void setViewer(KParts::ReadWritePart *part);
    void setContextMode(bool contextMode);
    void setSettingsMode(bool settingsMode);
    void setDocumentTabs(QTabWidget *tabs);
    void setRecentProjects(const QList<QUrl> &projects, const QString &currentProjectRoot);
    void noteProjectActivity();
    void setSaveState(bool saving);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

Q_SIGNALS:
    void openProjectRequested();
    void projectRequested(const QUrl &projectUrl);
    void projectMenuAboutToShow();
    void newDocumentRequested();
    void contextWindowRequested();
    void designLibraryRequested();
    void unscopedMarkupsRequested();
    void rightWorkspaceRequested();
    void documentCloseRequested(int index);
    void documentContextRequested(int index);

private Q_SLOTS:
    void refreshState();
    void refreshDocumentTabs();
    void goToEnteredPage();

private:
    void rebuildProjectMenu();
    void refreshWindowControls();
    void updateAdaptiveLayout();
    void updateDocumentTabHover(const QPoint &position);
    void applyStatusChip();

    QPointer<RedbeamProjectSession> m_session;
    QPointer<KParts::ReadWritePart> m_part;
    QToolButton *m_logoButton = nullptr;
    QToolButton *m_projectButton = nullptr;
    QAction *m_projectAction = nullptr;
    QMenu *m_projectMenu = nullptr;
    QList<QUrl> m_recentProjects;
    QString m_currentProjectRoot;
    QString m_projectTitle;
    QPointer<QTabWidget> m_sourceDocumentTabs;
    QTabBar *m_documentTabs = nullptr;
    QAction *m_documentTabsAction = nullptr;
    QToolButton *m_newDocumentButton = nullptr;
    QAction *m_newDocumentAction = nullptr;
    QWidget *m_titleDragArea = nullptr;
    bool m_syncingDocumentTabs = false;
    bool m_settingsMode = false;
    int m_lastDocumentTabsWidth = -1;
    QWidget *m_saveStateWidget = nullptr;
    QLabel *m_saveStateDot = nullptr;
    QLabel *m_saveStateLabel = nullptr;
    QAction *m_saveStateAction = nullptr;
    QTimer *m_saveTimer = nullptr;
    bool m_saving = false;
    bool m_backgroundJobActive = false;
    QString m_statusChipText;
    QString m_statusChipToolTip;
    // ProjectSummary polling cache: re-query on projectChanged plus a slow
    // fallback instead of hammering SQLite from the 350 ms refresh timer.
    QJsonObject m_cachedSummary;
    bool m_summaryDirty = true;
    QElapsedTimer m_summaryAge;
    QLabel *m_documentLabel = nullptr;
    QAction *m_documentLabelAction = nullptr;
    QSpinBox *m_pageField = nullptr;
    QLabel *m_pageCountLabel = nullptr;
    QLabel *m_scaleLabel = nullptr;
    QToolButton *m_zoomOutButton = nullptr;
    QToolButton *m_zoomInButton = nullptr;
    QToolButton *m_backgroundButton = nullptr;
    QToolButton *m_unscopedButton = nullptr;
    QToolButton *m_contextButton = nullptr;
    QToolButton *m_rightWorkspaceButton = nullptr;
    QAction *m_backgroundAction = nullptr;
    QAction *m_unscopedAction = nullptr;
    QAction *m_contextAction = nullptr;
    QAction *m_rightWorkspaceAction = nullptr;
    QToolButton *m_minimizeButton = nullptr;
    QToolButton *m_maximizeButton = nullptr;
    QToolButton *m_closeButton = nullptr;
    QWidget *m_captionInset = nullptr;
    QAction *m_pageFieldAction = nullptr;
    QAction *m_pageCountAction = nullptr;
    QAction *m_scaleAction = nullptr;
    QAction *m_zoomOutAction = nullptr;
    QAction *m_zoomInAction = nullptr;
    QTimer *m_refreshTimer = nullptr;
};

class RedbeamScopeDock : public QWidget
{
    Q_OBJECT

public:
    enum class State {
        Collapsed,
        Shelf,
        Workbench,
    };

    explicit RedbeamScopeDock(QWidget *parent = nullptr);
    void setSession(RedbeamProjectSession *session);
    void setViewer(KParts::ReadWritePart *part);
    void setState(State state);
    State state() const;
    QString activeScopeId() const;
    void setActiveScopeId(const QString &scopeId);
    void startTakeoff(const QString &scopeId);
    void setWorkbenchAllowed(bool allowed);
    int preferredHeight(int windowHeight) const;

Q_SIGNALS:
    void activeScopeChanged(const QString &scopeId);
    void stateChanged();
    void popOutRequested();
    void scopeCreationRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;

private Q_SLOTS:
    void refreshScopes();
    void openOverflowMenu();

private:
    void rebuildVisibleChips();
    void applyResponsiveLayout();
    void refreshScopeWorkspace();
    void refreshDocumentControls();
    void updateToolColors();
    void updateTakeoffPresentation();
    bool takeoffToolsVisible() const;
    void activateScope(const QString &scopeId, bool enterTakeoff = false);
    void activateTool(const QString &toolId);
    QToolButton *scopeChip(const QJsonObject &scope, bool activeToolHost = false);

    QPointer<RedbeamProjectSession> m_session;
    QPointer<KParts::ReadWritePart> m_part;
    QJsonArray m_scopes;
    QString m_activeScopeId;
    State m_state = State::Collapsed;
    bool m_workbenchAllowed = true;
    QWidget *m_scopeRow = nullptr;
    QWidget *m_floatingControls = nullptr;
    QWidget *m_activeScopeGroup = nullptr;
    QHBoxLayout *m_activeScopeLayout = nullptr;
    QWidget *m_panShelf = nullptr;
    QWidget *m_markupShelf = nullptr;
    QWidget *m_documentControls = nullptr;
    QWidget *m_scaleControls = nullptr;
    QWidget *m_zoomControls = nullptr;
    QWidget *m_scopeActions = nullptr;
    QList<QToolButton *> m_toolButtons;
    QToolButton *m_panButton = nullptr;
    QToolButton *m_stateButton = nullptr;
    QToolButton *m_overflowButton = nullptr;
    QToolButton *m_beginTakeoffButton = nullptr;
    bool m_takeoffMode = false;
    QToolButton *m_popOutButton = nullptr;
    QWidget *m_toolShelf = nullptr;
    QSpinBox *m_pageField = nullptr;
    QLabel *m_pageCountLabel = nullptr;
    QToolButton *m_previousPageButton = nullptr;
    QToolButton *m_nextPageButton = nullptr;
    QToolButton *m_scaleButton = nullptr;
    QMenu *m_scaleMenu = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QTimer *m_controlTimer = nullptr;
    // DocumentNavigation polling cache (same policy as the top bar summary).
    QJsonArray m_cachedNavigationPages;
    QString m_cachedNavigationDocumentId;
    bool m_navigationDirty = true;
    QElapsedTimer m_navigationAge;
    QWidget *m_workbenchContainer = nullptr;
    QSplitter *m_workbenchSplitter = nullptr;
    QWidget *m_scopeDetailsHost = nullptr;
    QVBoxLayout *m_workbenchLayout = nullptr;
    QLabel *m_markupCountLabel = nullptr;
    QTreeWidget *m_markupTree = nullptr;
};

class RedbeamRightWorkspace : public QWidget
{
    Q_OBJECT

public:
    explicit RedbeamRightWorkspace(QWidget *parent = nullptr);
    void setSession(RedbeamProjectSession *session);
    void setViewer(KParts::ReadWritePart *part);
    void setOpenDocuments(const QJsonArray &documents)
    {
        m_openDocuments = documents;
    }
    // Reveals the estimates panel on the active estimate and opens the inline
    // scope-creation editor (used by the dock's scope picker "New scope" row).
    void beginScopeCreation();

Q_SIGNALS:
    void showChangeOnCanvasRequested(const QString &changeSetId);
    void collapseRequested();
    void takeOffRequested(const QString &scopeId);
    // Row navigation: jump the canvas to a markup, or open a project document.
    void markupNavigationRequested(const QString &relativePath, int pageNumber, const QRectF &normalizedBounds);
    void documentNavigationRequested(const QString &relativePath);

private Q_SLOTS:
    void refresh();
    void createTask();
    void createEstimate();
    void commitEstimateCreation();
    void cancelEstimateCreation();
    void copyEstimate();
    void createEstimateScope();
    void commitEstimateScopeCreation();
    void cancelEstimateScopeCreation();
    void sendMessage();
    void selectTask(int index);
    void acceptReview();
    void rejectReview();
    void requestReviewRevision();
    void openProviderSettings();
    void providerTurnDelta(const QString &turnId, const QString &delta);
    void providerTurnCompleted(const QString &turnId, const QJsonObject &result);
    void providerTurnFailed(const QString &turnId, const QString &errorCode, const QString &message, bool recoverable);
    void providerToolCallCompleted(const QString &turnId, const QString &toolName, const QJsonObject &result);
    void pinCurrentPage();

private:
    void refreshTasks();
    void refreshCurrentConversation();
    void refreshEstimates();
    void refreshEstimate();
    void refreshEstimateScope();
    void rebuildScopeDefinitionEditor(const QJsonObject &scope);
    void commitScopeDefinition(const QJsonObject &scope);
    void rebuildScopeMarkupList();
    void showEstimateList();
    void openEstimate(const QString &estimateId);
    void openEstimateScope(const QString &scopeId);
    void showEstimateOverview();
    void refreshArtifacts();
    void refreshReviews();
    void refreshActivity();
    QString selectedReviewId() const;
    void updateComposerState();
    void updatePendingContextState();

    QPointer<RedbeamProjectSession> m_session;
    QPointer<KParts::ReadWritePart> m_part;
    QTabWidget *m_tabs = nullptr;
    QComboBox *m_taskSelector = nullptr;
    QStackedWidget *m_estimateStack = nullptr;
    QWidget *m_estimateListPage = nullptr;
    QWidget *m_estimateOverviewPage = nullptr;
    QWidget *m_estimateScopePage = nullptr;
    QWidget *m_estimateEmptyState = nullptr;
    QListWidget *m_estimateList = nullptr;
    QFrame *m_estimateCreateEditor = nullptr;
    QLineEdit *m_estimateCreateName = nullptr;
    QToolButton *m_estimateCreateAccept = nullptr;
    QToolButton *m_estimateCreateCancel = nullptr;
    QLabel *m_estimateTitle = nullptr;
    QLabel *m_estimateSummary = nullptr;
    QListWidget *m_estimateFileList = nullptr;
    QListWidget *m_estimateScopeList = nullptr;
    QFrame *m_scopeCreateEditor = nullptr;
    QLineEdit *m_scopeCreateName = nullptr;
    QComboBox *m_scopeCreateType = nullptr;
    QComboBox *m_scopeCreateColor = nullptr;
    QToolButton *m_scopeCreateAccept = nullptr;
    QToolButton *m_scopeCreateCancel = nullptr;
    QLabel *m_estimateScopeTitle = nullptr;
    QLabel *m_estimateScopeColorDot = nullptr;
    QLabel *m_estimateScopeSummary = nullptr;
    QLabel *m_estimateBreadcrumb = nullptr;
    QFrame *m_estimateScopeIdentity = nullptr;
    QFrame *m_estimateScopeColorStrip = nullptr;
    QFrame *m_scopeDefinitionSection = nullptr;
    QFrame *m_scopeQuantitySection = nullptr;
    QFrame *m_scopeMarkupSection = nullptr;
    QFrame *m_scopeOutputSection = nullptr;
    QScrollArea *m_estimateScopeScroll = nullptr;
    QToolButton *m_takeOffButton = nullptr;
    QWidget *m_scopeDefinitionEditor = nullptr;
    QVBoxLayout *m_scopeDefinitionLayout = nullptr;
    QLabel *m_scopeDefinitionState = nullptr;
    QListWidget *m_scopeQuantityList = nullptr;
    QListWidget *m_scopeMarkupList = nullptr;
    QComboBox *m_scopeMarkupGrouping = nullptr;
    QJsonArray m_scopeMarkupData;
    QListWidget *m_messages = nullptr;
    QTextEdit *m_messageInput = nullptr;
    QLabel *m_providerStatus = nullptr;
    QLabel *m_contextStatus = nullptr;
    QComboBox *m_contextMode = nullptr;
    QToolButton *m_clearContextButton = nullptr;
    QToolButton *m_sendButton = nullptr;
    QToolButton *m_cancelButton = nullptr;
    QListWidget *m_artifactList = nullptr;
    QListWidget *m_reviewList = nullptr;
    QListWidget *m_activityList = nullptr;
    QString m_activeTurnId;
    QHash<QString, QString> m_taskByTurn;
    QHash<QString, QString> m_providerByTurn;
    QHash<QString, QString> m_streamedTextByTurn;
    QHash<QString, QString> m_revisionOfByTurn;
    QString m_pendingRevisionId;
    QJsonArray m_pendingContext;
    QJsonArray m_openDocuments;
    QString m_openEstimateId;
    QString m_openEstimateName;
    QString m_openEstimateScopeId;
    QJsonObject m_scopeDefinitionData;
};

class RedbeamContextWindow : public QMainWindow
{
    Q_OBJECT

public:
    RedbeamContextWindow(KPluginFactory *partFactory, RedbeamProjectSession *session, QWidget *parent = nullptr, const QUrl &initialDocument = {});
    ~RedbeamContextWindow() override;
    void focusWindow();
    QString activeScopeId() const;
    bool scopeLinked() const;
    void setLinkedScopeId(const QString &scopeId);
    void applyRedbeamApplicationSetting(const QString &settingId, const QVariant &value);

Q_SIGNALS:
    void closed();
    void activeScopeChanged(const QString &scopeId);

protected:
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void openSelectedDocument(int index);
    void updateBottomHeight();

private:
    QPointer<RedbeamProjectSession> m_session;
    QPointer<KParts::ReadWritePart> m_part;
    QString m_windowId;
    QComboBox *m_documentSelector = nullptr;
    QToolButton *m_scopeLinkButton = nullptr;
    bool m_scopeLinked = true;
    RedbeamWorkspaceTopBar *m_topBar = nullptr;
    RedbeamScopeDock *m_scopeDock = nullptr;
    QDockWidget *m_bottomDock = nullptr;
};

#endif
