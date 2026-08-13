/*
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2002 Chris Cheney <ccheney@cheney.cx>
    SPDX-FileCopyrightText: 2003 Benjamin Meyer <benjamin@csh.rit.edu>
    SPDX-FileCopyrightText: 2003-2004 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2003-2004 Albert Astals Cid <aacid@kde.org>
    SPDX-FileCopyrightText: 2003 Luboš Luňák <l.lunak@kde.org>
    SPDX-FileCopyrightText: 2003 Malcolm Hunter <malcolm.hunter@gmx.co.uk>
    SPDX-FileCopyrightText: 2004 Dominique Devriese <devriese@kde.org>
    SPDX-FileCopyrightText: 2004 Dirk Mueller <mueller@kde.org>

    Work sponsored by the LiMux project of the city of Munich:
    SPDX-FileCopyrightText: 2017 Klarälvdalens Datakonsult AB a KDAB Group company <info@kdab.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "shell.h"

#include <algorithm>

// qt/kde includes
#include <KActionCollection>
#include <KConfigGroup>
#include <KIO/Global>
#include <KLocalizedString>
#include <KMessageBox>
#include <KPluginFactory>
#include <KRecentFilesAction>
#include <KSharedConfig>
#include <KStandardAction>
#if !defined(Q_OS_WIN) && !defined(Q_OS_OSX) && !defined(Q_OS_HAIKU)
#include <KStartupInfo>
#include <KWindowInfo>
#endif
#include <KToggleFullScreenAction>
#include <KToolBar>
#include <KUrlMimeData>
#include <KWindowSystem>
#include <KXMLGUIFactory>
#include <QApplication>
#include <QAbstractButton>
#include <QColor>
#include <QDesktopServices>
#include <QDialog>
#include <QFutureWatcher>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#if HAVE_DBUS
#include <QDBusConnection>
#endif // HAVE_DBUS
#include <QDockWidget>
#include <QDragMoveEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QLabel>
#include <QLibrary>
#include <QMenuBar>
#include <QMimeData>
#include <QObject>
#include <QPointer>
#include <QResizeEvent>
#include <QScreen>
#include <QSizePolicy>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
#include <QWindow>
#include <QtConcurrentRun>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <qt_windows.h>
#include <windowsx.h>
#endif

#include <kio_version.h>
#include <kxmlgui_version.h>

// local includes
#include "../interfaces/viewerinterface.h"
#include "../redbeam/redbeamprojectsession.h"
#include "../redbeam/redbeamsettingsservice.h"
#include "../redbeam/redbeamviewerinterface.h"
#include "kdocumentviewer.h"
#include "redbeamproject.h"
#include "redbeamprojectnavigation.h"
#include "redbeamsettingspage.h"
#include "redbeamdesignsystem.h"
#include "redbeamdiagnostics.h"
#include "redbeamicons.h"
#include "redbeamworkspace.h"
#include "shellutils.h"

static const char *shouldShowMenuBarComingFromFullScreen = "shouldShowMenuBarComingFromFullScreen";
static const char *shouldShowToolBarComingFromFullScreen = "shouldShowToolBarComingFromFullScreen";

static const char *const SESSION_URL_KEY = "Urls";
static const char *const SESSION_TAB_KEY = "ActiveTab";
static const char *const SESSION_PROJECT_ROOT_KEY = "RedbeamProjectRoot";

static constexpr char SIDEBAR_LOCKED_KEY[] = "LockSidebar";
static constexpr char SIDEBAR_VISIBLE_KEY[] = "ShowSidebar";

static inline QString DesktopEntryGroupKey()
{
    return QStringLiteral("Desktop Entry");
}
static inline QString RecentFilesGroupKey()
{
    return QStringLiteral("Recent Files");
}
static inline QString RecentProjectsGroupKey()
{
    return QStringLiteral("Recent Projects");
}
static inline QString GeneralGroupKey()
{
    return QStringLiteral("General");
}
static inline QString RedbeamSessionGroupKey()
{
    return QStringLiteral("REDBEAM Session");
}

static bool isRedbeamViewerFormat(const QString &filePath)
{
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    return suffix == QLatin1String("pdf") || suffix == QLatin1String("png")
        || suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")
        || suffix == QLatin1String("tif") || suffix == QLatin1String("tiff");
}

#ifdef Q_OS_WIN
using DwmExtendFrameIntoClientAreaFunction = HRESULT(WINAPI *)(HWND, const MARGINS *);
using DwmSetWindowAttributeFunction = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);

static DwmExtendFrameIntoClientAreaFunction redbeamDwmExtendFrame()
{
    static const auto function = reinterpret_cast<DwmExtendFrameIntoClientAreaFunction>(
        QLibrary::resolve(QStringLiteral("dwmapi"), "DwmExtendFrameIntoClientArea"));
    return function;
}

static DwmSetWindowAttributeFunction redbeamDwmSetWindowAttribute()
{
    static const auto function = reinterpret_cast<DwmSetWindowAttributeFunction>(
        QLibrary::resolve(QStringLiteral("dwmapi"), "DwmSetWindowAttribute"));
    return function;
}

static void updateRedbeamCornerPreference(HWND hwnd, bool maximized)
{
    const auto setDwmAttribute = redbeamDwmSetWindowAttribute();
    if (!hwnd || !setDwmAttribute) {
        return;
    }

    constexpr DWORD windowCornerPreference = 33; // DWMWA_WINDOW_CORNER_PREFERENCE
    constexpr DWORD doNotRound = 1; // DWMWCP_DONOTROUND
    constexpr DWORD roundWhenAppropriate = 2; // DWMWCP_ROUND
    const DWORD preference = maximized ? doNotRound : roundWhenAppropriate;
    setDwmAttribute(hwnd, windowCornerPreference, &preference, sizeof(preference));
}

static bool configureRedbeamNativeFrame(QWidget *window)
{
    if (!window) {
        return false;
    }

    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) {
        return false;
    }

    // Preserve a normal Win32 top-level window from Qt, then remove only the
    // visible caption. WM_NCCALCSIZE gives REDBEAM the whole surface while
    // WS_THICKFRAME leaves sizing, shadows, Snap, and window animations under
    // Windows rather than Qt's frameless-window emulation.
    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style |= WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
    style &= ~WS_CAPTION;
    SetWindowLongPtr(hwnd, GWL_STYLE, style);

    const auto extendFrame = redbeamDwmExtendFrame();
    if (extendFrame) {
        const MARGINS shadowMargins{1, 1, 1, 1};
        extendFrame(hwnd, &shadowMargins);
    }
    const bool maximized = IsZoomed(hwnd);
    updateRedbeamCornerPreference(hwnd, maximized);
    if (const auto setDwmAttribute = redbeamDwmSetWindowAttribute()) {
        constexpr DWORD useImmersiveDarkMode = 20; // DWMWA_USE_IMMERSIVE_DARK_MODE
        constexpr DWORD borderColorAttribute = 34; // DWMWA_BORDER_COLOR
        constexpr DWORD captionColorAttribute = 35; // DWMWA_CAPTION_COLOR
        const bool dark = window->palette().color(QPalette::Window).lightness() < 128;
        const BOOL darkMode = dark ? TRUE : FALSE;
        const QColor border = dark ? QColor(QStringLiteral("#2A2A2A")) : QColor(QStringLiteral("#D0D0CC"));
        const QColor caption = dark ? QColor(QStringLiteral("#050505")) : QColor(QStringLiteral("#FBFBFA"));
        const DWORD borderColor = RGB(border.red(), border.green(), border.blue());
        const DWORD captionColor = RGB(caption.red(), caption.green(), caption.blue());
        setDwmAttribute(hwnd, useImmersiveDarkMode, &darkMode, sizeof(darkMode));
        setDwmAttribute(hwnd, borderColorAttribute, &borderColor, sizeof(borderColor));
        setDwmAttribute(hwnd, captionColorAttribute, &captionColor, sizeof(captionColor));
    }
    window->setProperty("redbeamNativeFrameMaximized", maximized);

    SetWindowPos(hwnd,
                 nullptr,
                 0,
                 0,
                 0,
                 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return (GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CAPTION) == 0;
}

static void setCaptionControlState(QWidget *window, int hitCode, bool hovered, bool pressed)
{
    const struct {
        const char *name;
        int hitCode;
    } controls[] = {
        {"redbeamCaptionMinimize", HTMINBUTTON},
        {"redbeamCaptionMaximize", HTMAXBUTTON},
        {"redbeamCaptionClose", HTCLOSE},
    };
    for (const auto &control : controls) {
        if (auto *button = window->findChild<QAbstractButton *>(QString::fromLatin1(control.name))) {
            const bool active = control.hitCode == hitCode;
            const bool hoverValue = hovered && active;
            const bool pressedValue = pressed && active;
            if (button->property("nativeHover").toBool() != hoverValue
                || button->property("nativePressed").toBool() != pressedValue) {
                button->setProperty("nativeHover", hoverValue);
                button->setProperty("nativePressed", pressedValue);
                button->style()->unpolish(button);
                button->style()->polish(button);
                button->update();
            }
        }
    }
}

static bool globalPointInside(QWidget *window, const char *objectName, const QPoint &globalPoint)
{
    QWidget *child = window ? window->findChild<QWidget *>(QString::fromLatin1(objectName)) : nullptr;
    return child && child->isVisible() && child->rect().contains(child->mapFromGlobal(globalPoint));
}
#endif

class ResizableStackedWidget : public QStackedWidget
{
    Q_OBJECT

public:
    explicit ResizableStackedWidget(QWidget *parent = nullptr)
        : QStackedWidget(parent)
    {
    }

    QSize sizeHint() const override
    {
        return currentWidget()->sizeHint();
    }
    QSize minimumSizeHint() const override
    {
        return currentWidget()->minimumSizeHint();
    }
};

/**
 * Groups sidebar containers in a QDockWidget.
 *
 * This control groups all the sidebar containers provided by each tab (the Part object),
 * allowing the user to dock it to the left and right sides of the window,
 * or detach it from the window altogether.
 */
class Sidebar : public QDockWidget
{
    Q_OBJECT

public:
    explicit Sidebar(QWidget *parent = nullptr)
        : QDockWidget(parent)
    {
        setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        setFeatures(defaultFeatures());

        m_stackedWidget = new QStackedWidget;
        setWidget(m_stackedWidget);
        // It seems that without requesting a specific minimum size, Qt
        // somehow calculates a (0,-1) minimum size, and then Qt gets angry
        // that negative sizes is not possible.
        setMinimumSize(10, 10);
    }

    bool isLocked() const
    {
        return features().testFlag(NoDockWidgetFeatures);
    }

    void setLocked(bool locked)
    {
        setFeatures(locked ? NoDockWidgetFeatures : defaultFeatures());

        // show titlebar only if not locked
        if (locked) {
            if (!m_dumbTitleWidget) {
                m_dumbTitleWidget = new QWidget;
            }
            setTitleBarWidget(m_dumbTitleWidget);
        } else {
            setTitleBarWidget(nullptr);
        }
    }

    int indexOf(QWidget *widget) const
    {
        return m_stackedWidget->indexOf(widget);
    }

    void addWidget(QWidget *widget)
    {
        m_stackedWidget->addWidget(widget);
        if (m_stackedWidget->currentWidget() == widget) {
            attachProjectWidget(widget);
        }
    }

    void removeWidget(QWidget *widget)
    {
        QTabWidget *tabs = navigationTabs(widget);
        if (tabs && tabs == m_projectNavigationTabs) {
            m_projectWasCurrent = tabs->currentWidget() == m_projectWidget;
            const int projectIndex = tabs->indexOf(m_projectWidget);
            if (projectIndex >= 0) {
                tabs->removeTab(projectIndex);
            }
            if (m_projectWidget) {
                m_projectWidget->setParent(this);
                m_projectWidget->hide();
            }
            m_projectNavigationTabs = nullptr;
        }
        m_stackedWidget->removeWidget(widget);
        attachProjectWidget(m_stackedWidget->currentWidget());
    }

    void setCurrentWidget(QWidget *widget)
    {
        m_stackedWidget->setCurrentWidget(widget);
        attachProjectWidget(widget);
    }

    void setProjectWidget(QWidget *widget)
    {
        if (m_projectWidget == widget) {
            return;
        }
        if (m_projectWidget) {
            const int oldIndex = m_projectNavigationTabs ? m_projectNavigationTabs->indexOf(m_projectWidget) : -1;
            if (oldIndex >= 0) {
                m_projectNavigationTabs->removeTab(oldIndex);
            }
        }
        m_projectWidget = widget;
        m_projectNavigationTabs = nullptr;
        attachProjectWidget(m_stackedWidget->currentWidget());
    }

    void showProjectWidget()
    {
        attachProjectWidget(m_stackedWidget->currentWidget());
        if (m_projectWidget && m_projectNavigationTabs) {
            m_projectNavigationTabs->setCurrentWidget(m_projectWidget);
        }
    }

Q_SIGNALS:
    void settingsRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_projectRail && event
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest)) {
            positionSettingsButton();
        }
        return QDockWidget::eventFilter(watched, event);
    }

private:
    QTabWidget *navigationTabs(QWidget *container) const
    {
        return container ? container->findChild<QTabWidget *>(QStringLiteral("redbeamNavigationTabs"), Qt::FindDirectChildrenOnly) : nullptr;
    }

    void attachProjectWidget(QWidget *container)
    {
        if (!m_projectWidget || !container) {
            return;
        }
        QTabWidget *tabs = navigationTabs(container);
        if (!tabs) {
            return;
        }
        const bool tabContainerChanged = m_projectNavigationTabs != tabs;
        const bool projectWasCurrent = m_projectWasCurrent
            || (m_projectNavigationTabs && m_projectNavigationTabs->currentWidget() == m_projectWidget);
        if (m_projectNavigationTabs && m_projectNavigationTabs != tabs) {
            const int oldIndex = m_projectNavigationTabs->indexOf(m_projectWidget);
            if (oldIndex >= 0) {
                m_projectNavigationTabs->removeTab(oldIndex);
            }
            m_projectWidget->setParent(this);
            m_projectWidget->hide();
        }
        if (tabs->indexOf(m_projectWidget) < 0) {
            const int projectIndex = tabs->insertTab(0, m_projectWidget, RedbeamIcons::icon(QStringLiteral("folder-documents")), QString());
            tabs->setTabToolTip(projectIndex, i18n("Project files"));
        }
        m_projectNavigationTabs = tabs;
        ensureSettingsButton(tabs);
        if (projectWasCurrent) {
            tabs->setCurrentWidget(m_projectWidget);
        }
        if (tabContainerChanged) {
            connect(tabs, &QTabWidget::currentChanged, this, [this, tabs] {
                if (tabs == m_projectNavigationTabs) m_projectWasCurrent = tabs->currentWidget() == m_projectWidget;
            });
        }
    }

    void ensureSettingsButton(QTabWidget *tabs)
    {
        QTabBar *rail = tabs ? tabs->tabBar() : nullptr;
        if (!rail || rail == m_projectRail) {
            positionSettingsButton();
            return;
        }
        if (m_projectRail) m_projectRail->removeEventFilter(this);
        delete m_settingsButton;
        m_projectRail = rail;
        m_projectRail->installEventFilter(this);
        m_settingsButton = RedbeamDesign::iconButton(QStringLiteral("settings-configure"), i18n("Settings"), m_projectRail);
        m_settingsButton->setObjectName(QStringLiteral("redbeamSettingsRailButton"));
        m_settingsButton->setFixedSize(44, 44);
        connect(m_settingsButton, &QToolButton::clicked, this, &Sidebar::settingsRequested);
        m_settingsButton->show();
        positionSettingsButton();
    }

    void positionSettingsButton()
    {
        if (!m_projectRail || !m_settingsButton) return;
        m_settingsButton->move(qMax(0, (m_projectRail->width() - m_settingsButton->width()) / 2),
                               qMax(0, m_projectRail->height() - m_settingsButton->height()));
        m_settingsButton->raise();
    }

    QPointer<QTabBar> m_projectRail;
    QToolButton *m_settingsButton = nullptr;

    static DockWidgetFeatures defaultFeatures()
    {
        DockWidgetFeatures dockFeatures = DockWidgetClosable | DockWidgetMovable;
        if (!KWindowSystem::isPlatformWayland()) { // TODO : Remove this check when QTBUG-87332 is fixed
            dockFeatures |= DockWidgetFloatable;
        }

        return dockFeatures;
    }

    QStackedWidget *m_stackedWidget = nullptr;
    QTabWidget *m_projectNavigationTabs = nullptr;
    QWidget *m_projectWidget = nullptr;
    bool m_projectWasCurrent = true;
    QWidget *m_dumbTitleWidget = nullptr;
};

Shell::Shell(const QString &serializedOptions)
    : KParts::MainWindow()
    , m_menuBarWasShown(true)
    , m_toolBarWasShown(true)
    , m_isValid(true)
{
    setObjectName(QStringLiteral("okular::Shell#"));
    m_redbeamWindowId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    setContextMenuPolicy(Qt::NoContextMenu);
    // otherwise .rc file won't be found by unit test
    setComponentName(QStringLiteral("okular"), QString());
    // set the shell's ui resource file
    setXMLFile(QStringLiteral("shell.rc"));
    m_fileformatsscanned = false;
    m_showMenuBarAction = nullptr;
    // this routine will find and load our Part.  it finds the Part by
    // name which is a bad idea usually.. but it's alright in this
    // case since our Part is made for this Shell

    const auto result = KPluginFactory::loadFactory(KPluginMetaData(QStringLiteral("kf6/parts/okularpart")));

    if (!result) {
        // if we couldn't find our Part, we exit since the Shell by
        // itself can't do anything useful
        m_isValid = false;
        KMessageBox::error(this, i18n("Unable to find the Okular component: %1", result.errorString));
        return;
    } else {
        m_partFactory = result.plugin;
    }

    // now that the Part plugin is loaded, create the part
    KParts::ReadWritePart *const firstPart = m_partFactory->create<KParts::ReadWritePart>(this);
    if (firstPart) {
        // Setup the central widget
        m_redbeamCentralHost = new QWidget(this);
        m_redbeamCentralHost->setObjectName(QStringLiteral("redbeamCentralHost"));
        m_redbeamCentralLayout = new QGridLayout(m_redbeamCentralHost);
        m_redbeamCentralLayout->setContentsMargins(0, 0, 0, 0);
        m_redbeamCentralLayout->setSpacing(0);
        m_centralStackedWidget = new ResizableStackedWidget(m_redbeamCentralHost);
        m_redbeamCentralLayout->addWidget(m_centralStackedWidget, 0, 0);
        setCentralWidget(m_redbeamCentralHost);

        // Setup the welcome screen
        m_welcomeScreen = new WelcomeScreen(this);
        connect(m_welcomeScreen, &WelcomeScreen::openClicked, this, &Shell::openProjectFolderDialog);
        connect(m_welcomeScreen, &WelcomeScreen::closeClicked, this, &Shell::close);
        connect(m_welcomeScreen, &WelcomeScreen::settingsClicked, this, [this] {
            const QRect launchGeometry = geometry();
            setWindowFlag(Qt::FramelessWindowHint, false);
            setWindowFlag(Qt::WindowTitleHint, true);
            setWindowFlag(Qt::WindowSystemMenuHint, true);
            setWindowFlag(Qt::WindowMinimizeButtonHint, true);
            setWindowFlag(Qt::WindowCloseButtonHint, true);
            setProperty("redbeamLaunchHub", false);
            show();
            setGeometry(launchGeometry);
            openSettings(QStringLiteral("general"), QStringLiteral("general.restoreProjectWindows"));
        });
        connect(m_welcomeScreen, &WelcomeScreen::recentItemClicked, this, [this](const QUrl &url) {
            if (url.isLocalFile()) {
                openProjectFolder(url.toLocalFile());
            }
        });
        connect(m_welcomeScreen, &WelcomeScreen::forgetRecentItem, this, &Shell::forgetRecentProject);
        m_centralStackedWidget->addWidget(m_welcomeScreen);

        m_welcomeScreen->installEventFilter(this);

        // Setup tab bar
        m_tabWidget = new QTabWidget(this);
        m_tabWidget->setTabsClosable(true);
        m_tabWidget->setElideMode(Qt::ElideRight);
        m_tabWidget->tabBar()->hide();
        m_tabWidget->setDocumentMode(true);
        m_tabWidget->setMovable(true);

        m_tabWidget->setAcceptDrops(true);
        m_tabWidget->tabBar()->installEventFilter(this);

        m_centralStackedWidget->addWidget(m_tabWidget);

        connect(m_tabWidget, &QTabWidget::currentChanged, this, &Shell::setActiveTab);
        connect(m_tabWidget, &QTabWidget::tabCloseRequested, this, &Shell::closeTab);
        connect(m_tabWidget->tabBar(), &QTabBar::tabMoved, this, &Shell::moveTabData);

        m_sidebar = new Sidebar;
        m_sidebar->setObjectName(QStringLiteral("okular_sidebar"));
        m_sidebar->setContextMenuPolicy(Qt::ActionsContextMenu);
        m_sidebar->setWindowTitle(i18n("Sidebar"));
        connect(m_sidebar, &QDockWidget::visibilityChanged, this, [this](bool visible) {
            // sync sidebar visibility with the m_showSidebarAction only if welcome screen is hidden
            if (m_showSidebarAction && m_centralStackedWidget->currentWidget() != m_welcomeScreen) {
                m_showSidebarAction->setChecked(visible);
            }
            if (m_centralStackedWidget->currentWidget() == m_welcomeScreen) {
                // MainWindow tries hard to make its child dockwidgets shown, but during
                // welcome screen we don't want to see the sidebar,
                // so try a bit more to actually hide it.
                m_sidebar->hide();
            }
        });
        addDockWidget(Qt::LeftDockWidgetArea, m_sidebar);

        m_catalogWatcher = new QFutureWatcher<RedbeamCatalogResult>(this);
        connect(m_catalogWatcher, &QFutureWatcher<RedbeamCatalogResult>::finished, this, &Shell::finishProjectCatalog);

        // then, setup our actions
        setupActions();
        connect(m_sidebar, &Sidebar::settingsRequested, this, [this] {
            if (QAction *settings = actionCollection()->action(QStringLiteral("redbeam_settings"))) settings->trigger();
            else openSettings();
        });
        connect(RedbeamSettingsService::instance(), &RedbeamSettingsService::settingChanged, this, [this](const QString &settingId, const QVariant &value) {
            if (settingId == QLatin1String("appearance.theme")
                || settingId == QLatin1String("appearance.applicationBackground")
                || settingId == QLatin1String("accessibility.visibleFocus")) {
                RedbeamDesign::apply(this);
                if (m_redbeamContextWindow) RedbeamDesign::apply(m_redbeamContextWindow);
            }
            if (settingId == QLatin1String("general.recentProjectLimit")) triggerUpdateRecentItems(value.toInt());
            for (const TabState &tab : std::as_const(m_tabs)) {
                if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(tab.part)) viewer->applyRedbeamApplicationSetting(settingId, value);
            }
            if (m_redbeamContextWindow) m_redbeamContextWindow->applyRedbeamApplicationSetting(settingId, value);
        });
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &QObject::deleteLater);
        // and integrate the part's GUI with the shell's
        setupGUI(Keys | ToolBar | Save);
        if (QAction *legacyShortcuts = actionCollection()->action(QStringLiteral("options_configure_keybinding"))) {
            disconnect(legacyShortcuts, nullptr, this, nullptr);
            legacyShortcuts->setText(i18n("Keyboard Shortcuts…"));
            connect(legacyShortcuts, &QAction::triggered, this, [this] { openSettings(QStringLiteral("shortcuts"), QStringLiteral("shortcuts.commandTable")); });
        }
        if (QAction *configureToolbars = actionCollection()->action(QStringLiteral("options_configure_toolbars"))) {
            configureToolbars->setVisible(false);
            configureToolbars->setEnabled(false);
        }

        // NOTE : apply default sidebar width only after calling setupGUI(...)
        resizeDocks({m_sidebar}, {200}, Qt::Horizontal);

        m_tabs.append(TabState(firstPart));
        m_tabWidget->addTab(firstPart->widget(), QString()); // triggers setActiveTab that calls createGUI( part )

        connectPart(firstPart);

        readSettings();

        m_unique = ShellUtils::unique(serializedOptions);
#if HAVE_DBUS
        if (m_unique) {
            m_unique = QDBusConnection::sessionBus().registerService(QStringLiteral("org.kde.okular"));
            if (!m_unique) {
                KMessageBox::information(this, i18n("There is already a unique Okular instance running. This instance won't be the unique one."));
            }
        } else {
            // TODO When porting to KF7 Remove
            // PID is not unique in containers and "-" in the name violates D-Bus naming conventions.
            // Was left for compatibility with 3rd-party scripts.
            QString serviceName = QStringLiteral("org.kde.okular-") + QString::number(qApp->applicationPid());
            QDBusConnection::sessionBus().registerService(serviceName);

            QDBusConnection::sessionBus().registerService(ShellUtils::currentProcessDbusName());
        }
        if (ShellUtils::noRaise(serializedOptions)) {
            setAttribute(Qt::WA_ShowWithoutActivating);
        }

        {
#ifndef REDBEAM_FOCUSED_BUILD
            const QString editorCmd = ShellUtils::editorCmd(serializedOptions);
            if (!editorCmd.isEmpty()) {
                QMetaObject::invokeMethod(firstPart, "setEditorCmd", Q_ARG(QString, editorCmd));
            }
#endif
        }

        QDBusConnection::sessionBus().registerObject(QStringLiteral("/okularshell"), this, QDBusConnection::ExportScriptableSlots);
#endif // HAVE_DBUS

        // Make sure that the welcome scren is visible on startup.
        showWelcomeScreen();
    } else {
        m_isValid = false;
        KMessageBox::error(this, i18n("Unable to find the Okular component."));
    }

    connect(guiFactory(), &KXMLGUIFactory::shortcutsSaved, this, &Shell::reloadAllXML);
}

void Shell::reloadAllXML()
{
    for (const TabState &tab : std::as_const(m_tabs)) {
        tab.part->reloadXML();
    }
}

void Shell::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && window()->isFullScreen()) {
        setFullScreen(false);
    }
}

bool Shell::eventFilter(QObject *obj, QEvent *event)
{
    QDragMoveEvent *dmEvent = dynamic_cast<QDragMoveEvent *>(event);
    if (dmEvent) {
        bool accept = dmEvent->mimeData()->hasUrls();
        event->setAccepted(accept);
        return accept;
    }

    QDropEvent *dEvent = dynamic_cast<QDropEvent *>(event);
    if (dEvent) {
        const QList<QUrl> list = KUrlMimeData::urlsFromMimeData(dEvent->mimeData());
        handleDroppedUrls(list);
        dEvent->setAccepted(true);
        return true;
    }

    // Handle middle button click events on the tab bar
    if (obj == m_tabWidget->tabBar() && event->type() == QEvent::MouseButtonRelease) {
        QMouseEvent *mEvent = static_cast<QMouseEvent *>(event);
        if (mEvent->button() == Qt::MiddleButton) {
            int tabIndex = m_tabWidget->tabBar()->tabAt(mEvent->pos());
            if (tabIndex != -1) {
                closeTab(tabIndex);
                return true;
            }
        }
    }
    return KParts::MainWindow::eventFilter(obj, event);
}

bool Shell::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    Q_UNUSED(eventType)
    auto *nativeMessage = static_cast<MSG *>(message);
    if (nativeMessage && property("redbeamCustomTitleBar").toBool()) {
        switch (nativeMessage->message) {
        case WM_NCACTIVATE:
            // REDBEAM owns the complete non-client appearance. Prevent Windows
            // from briefly repainting a light caption/frame during activation
            // transitions before Qt has repainted the OLED chrome.
            *result = TRUE;
            return true;
        case WM_NCCALCSIZE:
            if (nativeMessage->wParam == TRUE) {
                // Keep the native resizable frame but make its entire bounds
                // client-owned. This is the documented Win32 custom-frame
                // path and avoids Qt's less fluid frameless resize path.
                *result = 0;
                return true;
            }
            break;
        case WM_NCHITTEST: {
            const HWND hwnd = reinterpret_cast<HWND>(winId());
            RECT windowRect = {};
            GetWindowRect(hwnd, &windowRect);
            const LONG x = GET_X_LPARAM(nativeMessage->lParam);
            const LONG y = GET_Y_LPARAM(nativeMessage->lParam);
            const QPoint globalPoint(x, y);
            const UINT dpi = GetDpiForWindow(hwnd);
            const int resizeBorder = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
                + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            if (!isMaximized()) {
                const bool left = x >= windowRect.left && x < windowRect.left + resizeBorder;
                const bool right = x < windowRect.right && x >= windowRect.right - resizeBorder;
                const bool top = y >= windowRect.top && y < windowRect.top + resizeBorder;
                const bool bottom = y < windowRect.bottom && y >= windowRect.bottom - resizeBorder;
                if (top && left) { *result = HTTOPLEFT; return true; }
                if (top && right) { *result = HTTOPRIGHT; return true; }
                if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
                if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
                if (left) { *result = HTLEFT; return true; }
                if (right) { *result = HTRIGHT; return true; }
                if (top) { *result = HTTOP; return true; }
                if (bottom) { *result = HTBOTTOM; return true; }
            }

            if (globalPointInside(this, "redbeamCaptionClose", globalPoint)) { *result = HTCLOSE; return true; }
            if (globalPointInside(this, "redbeamCaptionMaximize", globalPoint)) { *result = HTMAXBUTTON; return true; }
            if (globalPointInside(this, "redbeamCaptionMinimize", globalPoint)) { *result = HTMINBUTTON; return true; }
            if (globalPointInside(this, "redbeamTitleDragArea", globalPoint)) { *result = HTCAPTION; return true; }
            *result = HTCLIENT;
            return true;
        }
        case WM_SIZE:
            if (nativeMessage->wParam == SIZE_MAXIMIZED || nativeMessage->wParam == SIZE_RESTORED) {
                const bool maximized = nativeMessage->wParam == SIZE_MAXIMIZED;
                updateRedbeamCornerPreference(reinterpret_cast<HWND>(winId()), maximized);
                if (property("redbeamNativeFrameMaximized").toBool() != maximized) {
                    setProperty("redbeamNativeFrameMaximized", maximized);
                    RedbeamDiagnostics::writeEvent(QStringLiteral("workspace"),
                                                   QStringLiteral("native window state maximized=%1 corners=%2")
                                                       .arg(maximized ? QStringLiteral("true") : QStringLiteral("false"),
                                                            maximized ? QStringLiteral("square") : QStringLiteral("system-rounded")));
                }
            }
            break;
        case WM_NCMOUSEMOVE: {
            const int hitCode = static_cast<int>(nativeMessage->wParam);
            setCaptionControlState(this, hitCode, true, false);
            TRACKMOUSEEVENT tracking = {sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT, reinterpret_cast<HWND>(winId()), 0};
            TrackMouseEvent(&tracking);
            break;
        }
        case WM_NCMOUSELEAVE:
            setCaptionControlState(this, 0, false, false);
            break;
        case WM_NCLBUTTONDOWN: {
            const int hitCode = static_cast<int>(nativeMessage->wParam);
            if (hitCode == HTMINBUTTON || hitCode == HTMAXBUTTON || hitCode == HTCLOSE) {
                setCaptionControlState(this, hitCode, true, true);
                *result = 0;
                return true;
            }
            break;
        }
        case WM_NCLBUTTONUP: {
            const int hitCode = static_cast<int>(nativeMessage->wParam);
            setCaptionControlState(this, hitCode, true, false);
            if (hitCode == HTMINBUTTON) showMinimized();
            else if (hitCode == HTMAXBUTTON) isMaximized() ? showNormal() : showMaximized();
            else if (hitCode == HTCLOSE) close();
            else break;
            *result = 0;
            return true;
        }
        case WM_NCLBUTTONDBLCLK:
            if (nativeMessage->wParam == HTCAPTION) {
                isMaximized() ? showNormal() : showMaximized();
                *result = 0;
                return true;
            }
            break;
        case WM_NCRBUTTONUP:
            if (nativeMessage->wParam == HTCAPTION) {
                const HWND hwnd = reinterpret_cast<HWND>(winId());
                HMENU systemMenu = GetSystemMenu(hwnd, FALSE);
                const int command = TrackPopupMenu(systemMenu,
                                                   TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                                   GET_X_LPARAM(nativeMessage->lParam),
                                                   GET_Y_LPARAM(nativeMessage->lParam),
                                                   0,
                                                   hwnd,
                                                   nullptr);
                if (command) PostMessage(hwnd, WM_SYSCOMMAND, command, 0);
                *result = 0;
                return true;
            }
            break;
        case WM_GETMINMAXINFO: {
            auto *minMax = reinterpret_cast<MINMAXINFO *>(nativeMessage->lParam);
            const HWND hwnd = reinterpret_cast<HWND>(winId());
            RECT currentRect = {};
            GetWindowRect(hwnd, &currentRect);
            const HMONITOR monitor = MonitorFromRect(&currentRect, MONITOR_DEFAULTTONEAREST);
            MONITORINFO info = {sizeof(MONITORINFO)};
            if (monitor && GetMonitorInfo(monitor, &info)) {
                minMax->ptMaxPosition.x = info.rcWork.left - info.rcMonitor.left;
                minMax->ptMaxPosition.y = info.rcWork.top - info.rcMonitor.top;
                minMax->ptMaxSize.x = info.rcWork.right - info.rcWork.left;
                minMax->ptMaxSize.y = info.rcWork.bottom - info.rcWork.top;
                minMax->ptMaxTrackSize = minMax->ptMaxSize;
                *result = 0;
                return true;
            }
            break;
        }
        default:
            break;
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return KParts::MainWindow::nativeEvent(eventType, message, result);
}

bool Shell::isValid() const
{
    return m_isValid;
}

void Shell::showOpenRecentMenu()
{
    m_recent->menu()->popup(QCursor::pos());
}

Shell::~Shell()
{
    restoreRedbeamScopeWorkspace();
    if (m_catalogWatcher && m_catalogWatcher->isRunning()) {
        m_catalogWatcher->waitForFinished();
    }
    if (m_projectSession) {
        m_projectSession->close();
    }
    RedbeamProjectRegistry::unregisterOwner(this);

    if (!m_tabs.empty()) {
        writeSettings();
        for (const TabState &tab : std::as_const(m_tabs)) {
            tab.part->closeUrl(false);
        }
        m_tabs.clear();
    }
#if HAVE_DBUS
    if (m_unique) {
        QDBusConnection::sessionBus().unregisterService(QStringLiteral("org.kde.okular"));
    }
#endif // HAVE_DBUS

    delete m_tabWidget;
}

// Open a new document if we have space for it
// This can hang if called on a unique instance and openUrl pops a messageBox
bool Shell::openDocument(const QUrl &url, const QString &serializedOptions)
{
    if (url.isLocalFile() && routeProjectDocumentOpen(url, serializedOptions)) {
        return true;
    }
    if (m_tabs.size() <= 0) {
        return false;
    }

    hideWelcomeScreen();

    KParts::ReadWritePart *const part = m_tabs[0].part;

    // Return false if we can't open new tabs and the only part is occupied
    if (!qobject_cast<Okular::ViewerInterface *>(part)->openNewFilesInTabs() && !part->url().isEmpty() && !ShellUtils::unique(serializedOptions)) {
        return false;
    }

    openUrl(url, serializedOptions);

    return true;
}

bool Shell::routeProjectDocumentOpen(const QUrl &url, const QString &serializedOptions)
{
    const QString projectRoot = RedbeamProjectStore::projectRootForPath(url.toLocalFile());
    if (projectRoot.isEmpty()) {
        return false;
    }
    if (!isRedbeamViewerFormat(url.toLocalFile())) {
        RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                       QStringLiteral("unsupported project reference opened externally path=%1")
                                           .arg(QDir::toNativeSeparators(url.toLocalFile())));
        QDesktopServices::openUrl(url);
        return true;
    }

    if (auto *projectShell = qobject_cast<Shell *>(RedbeamProjectRegistry::ownerForProject(projectRoot))) {
        if (RedbeamContextWindow *window = projectShell->openProjectDocumentInNewWindow(url)) {
            m_redbeamExternalOpenTarget = window;
            RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                           QStringLiteral("external open routed to project context root=%1 path=%2")
                                               .arg(QDir::toNativeSeparators(projectRoot), QDir::toNativeSeparators(url.toLocalFile())));
            return true;
        }
    }

    const bool currentWindowIsEmpty = !m_projectSession
        && std::none_of(m_tabs.cbegin(), m_tabs.cend(), [](const TabState &tab) { return tab.part && !tab.part->url().isEmpty(); });
    Shell *projectShell = currentWindowIsEmpty ? this : new Shell(serializedOptions);
    if (projectShell != this) {
        if (!projectShell->isValid()) {
            projectShell->deleteLater();
            return false;
        }
        projectShell->show();
    }
    if (!projectShell->openProjectFolder(projectRoot)) {
        if (projectShell != this) projectShell->deleteLater();
        return false;
    }
    if (!projectShell->m_projectSession) {
        auto *existingShell = qobject_cast<Shell *>(RedbeamProjectRegistry::ownerForProject(projectRoot));
        RedbeamContextWindow *window = existingShell ? existingShell->openProjectDocumentInNewWindow(url) : nullptr;
        if (projectShell != this) projectShell->deleteLater();
        if (!window) return false;
        m_redbeamExternalOpenTarget = window;
        return true;
    }
    projectShell->openProjectDocument(url);
    if (projectShell != this) {
        m_redbeamExternalOpenTarget = projectShell;
        projectShell->showNormal();
        projectShell->raise();
        projectShell->activateWindow();
    }
    RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                   QStringLiteral("external open created project window root=%1 path=%2")
                                       .arg(QDir::toNativeSeparators(projectRoot), QDir::toNativeSeparators(url.toLocalFile())));
    return true;
}

bool Shell::openDocument(const QString &urlString, const QString &serializedOptions)
{
    return openDocument(QUrl(urlString), serializedOptions);
}

void Shell::openNewlySignedFile(const QString &path, int pageNumber)
{
    // for now, this function just applies the "replace current document"
    // strategy for opening.
    // Given signing is slightly closer to annotating and saving, the over
    // all user experience should not be that different
    // The fact that we get a different file out of saving is a bit of a
    // implementation  detail that shouldn't leak that much onto the users
    QUrl url = QUrl::fromLocalFile(path);
    url.setFragment(QStringLiteral("page=%1").arg(pageNumber));

    const int activeTab = m_tabWidget->currentIndex();
    KParts::ReadWritePart *const activePart = m_tabs[activeTab].part;
    activePart->closeUrl(false);
    activePart->openUrl(url);
}

bool Shell::canOpenDocs(int numDocs, int desktop)
{
    if (m_tabs.size() <= 0 || numDocs <= 0 || m_unique) {
        return false;
    }

    KParts::ReadWritePart *const part = m_tabs[0].part;
    const bool allowTabs = qobject_cast<Okular::ViewerInterface *>(part)->openNewFilesInTabs();

    if (!allowTabs && (numDocs > 1 || !part->url().isEmpty())) {
        return false;
    }

#if !defined(Q_OS_WIN) && !defined(Q_OS_OSX) && !defined(Q_OS_HAIKU)
    const KWindowInfo winfo(window()->effectiveWinId(), NET::WMDesktop);
    if (winfo.desktop() != desktop) {
        return false;
    }
#else
    Q_UNUSED(desktop);
#endif

    return true;
}

bool Shell::ownsProjectForDocument(const QString &urlString) const
{
    if (!m_projectSession || !m_projectSession->isOpen()) {
        return false;
    }
    const QUrl url(urlString);
    if (!url.isLocalFile()) {
        return false;
    }
    const QString projectRoot = RedbeamProjectStore::projectRootForPath(url.toLocalFile());
#ifdef Q_OS_WIN
    return !projectRoot.isEmpty() && projectRoot.compare(m_projectRoot, Qt::CaseInsensitive) == 0;
#else
    return !projectRoot.isEmpty() && projectRoot == m_projectRoot;
#endif
}

void Shell::openUrl(const QUrl &url, const QString &serializedOptions)
{
    hideWelcomeScreen();

    const int activeTab = m_tabWidget->currentIndex();
    KParts::ReadWritePart *const activePart = m_tabs[activeTab].part;
    if (!activePart->url().isEmpty()) {
        if (m_unique) {
            applyOptionsToPart(activePart, serializedOptions);
            activePart->openUrl(url);
        } else {
            if (qobject_cast<Okular::ViewerInterface *>(activePart)->openNewFilesInTabs()) {
                openNewTab(url, serializedOptions);
            } else {
                Shell *newShell = new Shell(serializedOptions);
                newShell->show();
                newShell->openUrl(url, serializedOptions);
            }
        }
    } else {
        m_tabWidget->setTabText(activeTab, url.fileName());
        m_tabWidget->setTabToolTip(activeTab, url.fileName());

        applyOptionsToPart(activePart, serializedOptions);
        bool openOk = activePart->openUrl(url);
        const bool isstdin = url.fileName() == QLatin1String("-") || url.scheme() == QLatin1String("fd");
        if (!isstdin) {
            if (openOk) {
                m_recent->addUrl(url);
            } else {
                m_recent->removeUrl(url);
                closeTab(activeTab);
            }
        }
    }
}

void Shell::closeUrl()
{
    closeTab(m_tabWidget->currentIndex());

    // When closing the current tab two things can happen:
    //  * the focus was on the tab
    //  * the focus was somewhere in the toolbar
    // we don't have other places that accept focus
    //  * If it was on the tab, logic says it should go back to the next current tab
    //  * If it was on the toolbar, we could leave it there, but since we redo the menus/toolbars for the new tab, it gets kind of lost
    //    so it's easier to set it to the next current tab which also makes sense as consistency
    if (m_tabWidget->count() >= 0) {
        KParts::ReadWritePart *const newPart = m_tabs[m_tabWidget->currentIndex()].part;
        newPart->widget()->setFocus();
    }
}

void Shell::readSettings()
{
    readRecentFilesSettings();

    const KConfigGroup group = KSharedConfig::openConfig()->group(DesktopEntryGroupKey());
    bool fullScreen = group.readEntry("FullScreen", false);
    setFullScreen(fullScreen);

    if (fullScreen) {
        m_menuBarWasShown = group.readEntry(shouldShowMenuBarComingFromFullScreen, true);
        m_toolBarWasShown = group.readEntry(shouldShowToolBarComingFromFullScreen, true);
    }

    const KConfigGroup sidebarGroup = KSharedConfig::openConfig()->group(GeneralGroupKey());
    m_sidebar->setVisible(sidebarGroup.readEntry(SIDEBAR_VISIBLE_KEY, true));
    m_sidebar->setLocked(sidebarGroup.readEntry(SIDEBAR_LOCKED_KEY, true));

    m_showSidebarAction->setChecked(m_sidebar->isVisibleTo(this));
    m_lockSidebarAction->setChecked(m_sidebar->isLocked());
}

void Shell::writeSettings()
{
    saveRecents();
    saveRecentProjects();

    KConfigGroup sidebarGroup = KSharedConfig::openConfig()->group(GeneralGroupKey());
    sidebarGroup.writeEntry(SIDEBAR_LOCKED_KEY, m_sidebar->isLocked());
    // NOTE : Consider whether the m_showSidebarAction is checked, because
    // the sidebar can be forcibly hidden if the welcome screen is displayed
    sidebarGroup.writeEntry(SIDEBAR_VISIBLE_KEY, m_sidebar->isVisibleTo(this) || m_showSidebarAction->isChecked());

    KConfigGroup group = KSharedConfig::openConfig()->group(DesktopEntryGroupKey());
    group.writeEntry("FullScreen", m_fullScreenAction->isChecked());
    if (m_fullScreenAction->isChecked()) {
        group.writeEntry(shouldShowMenuBarComingFromFullScreen, m_menuBarWasShown);
        group.writeEntry(shouldShowToolBarComingFromFullScreen, m_toolBarWasShown);
    }
    if (!m_projectRoot.isEmpty()) {
        QStringList documentUrls;
        for (const TabState &tab : std::as_const(m_tabs)) {
            if (tab.part && !tab.part->url().isEmpty()) documentUrls.append(tab.part->url().toString());
        }
        KConfigGroup sessionGroup = KSharedConfig::openConfig()->group(RedbeamSessionGroupKey());
        sessionGroup.writePathEntry(QStringLiteral("ProjectRoot"), m_projectRoot);
        sessionGroup.writeEntry(QStringLiteral("DocumentUrls"), documentUrls);
        sessionGroup.writeEntry(QStringLiteral("ActiveTab"), m_tabWidget ? m_tabWidget->currentIndex() : 0);
    }
    KSharedConfig::openConfig()->sync();
}

void Shell::saveRecents()
{
    m_recent->saveEntries(KSharedConfig::openConfig()->group(RecentFilesGroupKey()));
}

void Shell::saveRecentProjects()
{
    if (m_recentProjects) {
        m_recentProjects->saveEntries(KSharedConfig::openConfig()->group(RecentProjectsGroupKey()));
    }
}

void Shell::setupActions()
{
    KStandardAction::open(this, SLOT(fileOpen()), actionCollection());
    m_openProjectAction = actionCollection()->addAction(QStringLiteral("redbeam_open_project"));
    m_openProjectAction->setText(i18n("Open Project Folder…"));
    m_openProjectAction->setIcon(QIcon::fromTheme(QStringLiteral("folder-open")));
    actionCollection()->setDefaultShortcut(m_openProjectAction, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    connect(m_openProjectAction, &QAction::triggered, this, &Shell::openProjectFolderDialog);
    QAction *settingsAction = actionCollection()->addAction(QStringLiteral("redbeam_settings"));
    settingsAction->setText(i18n("Settings"));
    settingsAction->setIcon(QIcon::fromTheme(QStringLiteral("settings-configure")));
    actionCollection()->setDefaultShortcut(settingsAction, QKeySequence(Qt::CTRL | Qt::Key_Comma));
    connect(settingsAction, &QAction::triggered, this, [this] { openSettings(); });
    QAction *diagnosticsAction = actionCollection()->addAction(QStringLiteral("redbeam_open_diagnostics"));
    diagnosticsAction->setText(i18n("About & Diagnostics"));
    diagnosticsAction->setIcon(QIcon::fromTheme(QStringLiteral("folder-log")));
    connect(diagnosticsAction, &QAction::triggered, this, [this] { openSettings(QStringLiteral("about"), QStringLiteral("about.runDiagnostics")); });
    m_recent = KStandardAction::openRecent(this, SLOT(openUrl(QUrl)), actionCollection());
    m_recent->setToolBarMode(KRecentFilesAction::MenuMode);
    connect(m_recent, &QAction::triggered, this, &Shell::showOpenRecentMenu);
    m_recentProjects = new KRecentFilesAction(this);
    connect(m_recentProjects, &KRecentFilesAction::recentListCleared, this, &Shell::refreshRecentProjectsOnWelcomeScreen);
    connect(m_welcomeScreen, &WelcomeScreen::forgetAllRecents, m_recentProjects, &KRecentFilesAction::clear);
    m_recent->setToolTip(i18n("Click to open a file\nClick and hold to open a recent file"));
    m_recent->setWhatsThis(i18n("<b>Click</b> to open a file or <b>Click and hold</b> to select a recent file"));
    m_printAction = KStandardAction::print(this, SLOT(print()), actionCollection());
    m_printAction->setEnabled(false);
    m_closeAction = KStandardAction::close(this, SLOT(closeUrl()), actionCollection());
    m_closeAction->setEnabled(false);
    KStandardAction::quit(this, SLOT(close()), actionCollection());

    setStandardToolBarMenuEnabled(true);

    m_showMenuBarAction = KStandardAction::showMenubar(this, SLOT(slotShowMenubar()), actionCollection());
    m_fullScreenAction = KStandardAction::fullScreen(this, SLOT(slotUpdateFullScreen()), this, actionCollection());

    m_nextTabAction = actionCollection()->addAction(QStringLiteral("tab-next"));
    m_nextTabAction->setText(i18n("Next Tab"));
    actionCollection()->setDefaultShortcuts(m_nextTabAction, KStandardShortcut::tabNext());
    m_nextTabAction->setEnabled(false);
    connect(m_nextTabAction, &QAction::triggered, this, &Shell::activateNextTab);

    m_prevTabAction = actionCollection()->addAction(QStringLiteral("tab-previous"));
    m_prevTabAction->setText(i18n("Previous Tab"));
    actionCollection()->setDefaultShortcuts(m_prevTabAction, KStandardShortcut::tabPrev());
    m_prevTabAction->setEnabled(false);
    connect(m_prevTabAction, &QAction::triggered, this, &Shell::activatePrevTab);

    // add shortcuts for Shift+Alt+1 to Shift+Alt+9 to switch tabs(browser logic- Shift+Alt+9 is always going to be last tab)
    for (int i = 1; i <= 9; ++i) {
        QAction *action = actionCollection()->addAction(QStringLiteral("tab-switch-%1").arg(i));
        action->setText(i18n("Switch to Tab %1", i));

        // static cast to Qt::Key satisfies Qt 6 strict type checking for QKeySequence
        actionCollection()->setDefaultShortcut(action, QKeySequence(Qt::SHIFT | Qt::ALT | static_cast<Qt::Key>(Qt::Key_0 + i)));
        connect(action, &QAction::triggered, this, [this, i]() {
            if (m_tabs.isEmpty()) {
                return;
            }
            int index = (i == 9) ? m_tabs.size() - 1 : i - 1;
            if (index >= 0 && index < m_tabs.size()) {
                setActiveTab(index);
            }
        });
    }

    m_undoCloseTab = actionCollection()->addAction(QStringLiteral("undo-close-tab"));
    m_undoCloseTab->setText(i18n("Undo close tab"));
    actionCollection()->setDefaultShortcut(m_undoCloseTab, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    m_undoCloseTab->setIcon(QIcon::fromTheme(QStringLiteral("edit-undo")));
    m_undoCloseTab->setEnabled(false);
    connect(m_undoCloseTab, &QAction::triggered, this, &Shell::undoCloseTab);

    m_lockSidebarAction = actionCollection()->addAction(QStringLiteral("okular_lock_sidebar"));
    m_lockSidebarAction->setCheckable(true);
    m_lockSidebarAction->setIcon(QIcon::fromTheme(QStringLiteral("lock")));
    m_lockSidebarAction->setText(i18n("Lock Sidebar"));
    connect(m_lockSidebarAction, &QAction::triggered, m_sidebar, &Sidebar::setLocked);
    m_sidebar->addAction(m_lockSidebarAction);

    applyShortcutOverrides(actionCollection());
}

void Shell::applyShortcutOverrides(KActionCollection *collection)
{
    if (!collection) return;
    auto *service = RedbeamSettingsService::instance();
    for (QAction *action : collection->actions()) {
        if (!action || action->objectName().isEmpty()) continue;
        if (!action->property("redbeamDefaultShortcuts").isValid()) {
            QStringList defaults;
            for (const QKeySequence &sequence : action->shortcuts()) {
                defaults.append(sequence.toString(QKeySequence::PortableText));
            }
            action->setProperty("redbeamDefaultShortcuts", defaults);
        }
        const QString override = service->shortcutOverride(action->objectName());
        if (!override.isNull()) {
            action->setShortcut(QKeySequence::fromString(override, QKeySequence::PortableText));
        }
    }
}

void Shell::saveProperties(KConfigGroup &group)
{
    if (!m_isValid) { // part couldn't be loaded, nothing to save
        return;
    }

    // Gather lists of settings to preserve
    QStringList urls;
    for (const TabState &tab : std::as_const(m_tabs)) {
        urls.append(tab.part->url().url());
    }
    group.writePathEntry(SESSION_URL_KEY, urls);
    group.writeEntry(SESSION_TAB_KEY, m_tabWidget->currentIndex());
    if (!m_projectRoot.isEmpty()) group.writePathEntry(SESSION_PROJECT_ROOT_KEY, m_projectRoot);
}

void Shell::readProperties(const KConfigGroup &group)
{
    // Reopen documents based on saved settings
    QStringList urls = group.readPathEntry(SESSION_URL_KEY, QStringList());
    int desiredTab = group.readEntry<int>(SESSION_TAB_KEY, 0);
    const QString projectRoot = group.readPathEntry(SESSION_PROJECT_ROOT_KEY, QString());

    if (!projectRoot.isEmpty()) openProjectFolder(projectRoot);

    while (!urls.isEmpty()) {
        openUrl(QUrl(urls.takeFirst()));
    }

    if (desiredTab < m_tabs.size()) {
        setActiveTab(desiredTab);
    }
}

void Shell::fileOpen()
{
    // this slot is called whenever the File->Open menu is selected,
    // the Open shortcut is pressed (usually CTRL+O) or the Open toolbar
    // button is clicked
    const int activeTab = m_tabWidget->currentIndex();
    if (!m_fileformatsscanned) {
        const KDocumentViewer *const doc = qobject_cast<KDocumentViewer *>(m_tabs[activeTab].part);
        Q_ASSERT(doc);

        m_fileformats = doc->supportedMimeTypes();

        m_fileformatsscanned = true;
    }

    QUrl startDir;
    const KParts::ReadWritePart *const curPart = m_tabs[activeTab].part;
    if (curPart->url().isLocalFile()) {
        startDir = KIO::upUrl(curPart->url());
    }
    if (startDir.isEmpty() || (startDir == QUrl::fromLocalFile(QDir::rootPath()))) {
        startDir = QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    }

    QPointer<QFileDialog> dlg(new QFileDialog(this));
    dlg->setDirectoryUrl(startDir);
    dlg->setAcceptMode(QFileDialog::AcceptOpen);
    dlg->setOption(QFileDialog::HideNameFilterDetails, true);
    dlg->setFileMode(QFileDialog::ExistingFiles); // Allow selection of more than one file

    QMimeDatabase mimeDatabase;
    // Unfortunately non Plasma file dialogs don't support the "All supported files" when using
    // setMimeTypeFilters instead of setNameFilters, so for those use setNameFilters which is a bit
    // worse because doesn't show you pdf files named bla.blo when you say "show me the pdf files", but
    // that's solvable by choosing "All Files" and it's not that common while it's more convenient to
    // only get shown the files that the application can open by default instead of all of them
    const bool useMimeTypeFilters = qgetenv("XDG_CURRENT_DESKTOP").toLower() == "kde";
    if (useMimeTypeFilters) {
        QStringList mimetypes;
        for (const QString &mimeName : std::as_const(m_fileformats)) {
            QMimeType mimeType = mimeDatabase.mimeTypeForName(mimeName);
            mimetypes << mimeType.name();
        }
        mimetypes.prepend(QStringLiteral("application/octet-stream"));
        dlg->setMimeTypeFilters(mimetypes);
    } else {
        QSet<QString> globPatterns;
        QMap<QString, QStringList> namedGlobs;
        for (const QString &mimeName : std::as_const(m_fileformats)) {
            QMimeType mimeType = mimeDatabase.mimeTypeForName(mimeName);
            const QStringList globs(mimeType.globPatterns());
            if (globs.isEmpty()) {
                continue;
            }

            globPatterns.unite(QSet<QString>(globs.begin(), globs.end()));

            namedGlobs[mimeType.comment()].append(globs);
        }
        QStringList namePatterns;
        for (auto it = namedGlobs.cbegin(); it != namedGlobs.cend(); ++it) {
            namePatterns.append(it.key() + QLatin1String(" (") + it.value().join(QLatin1Char(' ')) + QLatin1Char(')'));
        }

        const QStringList allGlobPatterns = globPatterns.values();
        namePatterns.prepend(i18n("All files (*)"));
        namePatterns.prepend(i18n("All supported files (%1)", allGlobPatterns.join(QLatin1Char(' '))));
        dlg->setNameFilters(namePatterns);
    }

    dlg->setWindowTitle(i18n("Open Document")); /* cppcheck-suppress nullPointerRedundantCheck ; QPointer things here is not understood*/
    if (dlg->exec() && dlg) {                   /* cppcheck-suppress nullPointerRedundantCheck ; QPointer things here is not understood*/
        const QList<QUrl> urlList = dlg->selectedUrls();
        for (const QUrl &url : urlList) {
            openUrl(url);
        }
    }

    if (dlg) {
        delete dlg.data();
    }
}

void Shell::openSettings(const QString &categoryId, const QString &settingId)
{
    if (!m_centralStackedWidget) return;
    if (!m_redbeamSettingsPage) {
        m_redbeamSettingsPage = new RedbeamSettingsPage(m_centralStackedWidget, !QStandardPaths::isTestModeEnabled());
        m_centralStackedWidget->addWidget(m_redbeamSettingsPage);
        connect(m_redbeamSettingsPage, &RedbeamSettingsPage::backRequested, this, &Shell::returnToWorkspace);
    }

    QList<KActionCollection *> collections{actionCollection()};
    const int currentIndex = m_tabWidget ? m_tabWidget->currentIndex() : -1;
    if (currentIndex >= 0 && currentIndex < m_tabs.size() && m_tabs.at(currentIndex).part) {
        collections.append(m_tabs.at(currentIndex).part->actionCollection());
    }
    m_redbeamSettingsPage->setActionCollections(collections);

    if (!m_settingsOpen) {
        m_settingsOpen = true;
        m_settingsReturnWidget = m_centralStackedWidget->currentWidget();
        m_settingsReturnFocus = QApplication::focusWidget();
        m_settingsSidebarWasVisible = m_sidebar && m_sidebar->isVisible();
        m_settingsRightDockWasVisible = m_redbeamRightDock && m_redbeamRightDock->isVisible();
        m_settingsBottomDockWasVisible = m_redbeamScopeDockHost && m_redbeamScopeDockHost->isVisible();
        if (m_sidebar) m_sidebar->hide();
        if (m_redbeamRightDock) m_redbeamRightDock->hide();
        if (m_redbeamScopeDockHost) m_redbeamScopeDockHost->hide();
        if (m_redbeamTopBar) m_redbeamTopBar->setSettingsMode(true);
    }
    m_centralStackedWidget->setCurrentWidget(m_redbeamSettingsPage);
    m_redbeamSettingsPage->openSetting(categoryId, settingId);
    raise();
    activateWindow();
}

void Shell::returnToWorkspace()
{
    if (!m_settingsOpen || !m_centralStackedWidget) return;
    QWidget *returnWidget = m_settingsReturnWidget.data();
    if (!returnWidget) {
        returnWidget = m_projectSession && m_tabs.isEmpty() ? m_redbeamEmptyState : m_tabWidget;
        if (!returnWidget) returnWidget = m_welcomeScreen;
    }
    m_centralStackedWidget->setCurrentWidget(returnWidget);
    if (m_sidebar) m_sidebar->setVisible(m_settingsSidebarWasVisible);
    if (m_redbeamRightDock) m_redbeamRightDock->setVisible(m_settingsRightDockWasVisible);
    if (m_redbeamScopeDockHost) {
        m_redbeamScopeDockHost->setVisible(m_settingsBottomDockWasVisible);
        m_redbeamScopeDockHost->raise();
    }
    if (m_redbeamTopBar) m_redbeamTopBar->setSettingsMode(false);
    m_settingsOpen = false;
    if (m_settingsReturnFocus && m_settingsReturnFocus->isVisible()) m_settingsReturnFocus->setFocus(Qt::OtherFocusReason);
    m_settingsReturnWidget = nullptr;
    m_settingsReturnFocus = nullptr;
    if (returnWidget == m_welcomeScreen) showWelcomeScreen();
}

void Shell::openProjectFolderDialog()
{
    const QString startDirectory = m_projectRoot.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : m_projectRoot;
    const QString folder = QFileDialog::getExistingDirectory(this, i18n("Open Project Folder"), startDirectory, QFileDialog::ShowDirsOnly);
    if (!folder.isEmpty()) {
        openProjectFolder(folder);
    }
}

bool Shell::openProjectFolder(const QString &rootPath)
{
    RedbeamDiagnostics::writeEvent(QStringLiteral("project"), QStringLiteral("open requested root=%1").arg(QDir::toNativeSeparators(rootPath)));
    const QString canonicalRoot = RedbeamProjectStore::canonicalProjectRoot(rootPath);
    if (canonicalRoot.isEmpty() || !QFileInfo(canonicalRoot).isDir()) {
        RedbeamDiagnostics::writeEvent(QStringLiteral("project"), QStringLiteral("open rejected: invalid folder"));
        KMessageBox::error(this, i18n("The selected project folder could not be opened."));
        return false;
    }

    if (QObject *existingOwner = RedbeamProjectRegistry::ownerForProject(canonicalRoot)) {
        if (existingOwner != this) {
            if (auto *existingShell = qobject_cast<Shell *>(existingOwner)) {
                existingShell->showNormal();
                existingShell->raise();
                existingShell->activateWindow();
            }
            return true;
        }
    }

    if (m_projectSession && m_projectSession->isOpen() && m_projectRoot != canonicalRoot) {
        auto *projectShell = new Shell;
        projectShell->show();
        return projectShell->openProjectFolder(canonicalRoot);
    }

    auto session = std::make_unique<RedbeamProjectSession>();
    QString error;
    if (!session->open(canonicalRoot, {}, &error)) {
        RedbeamDiagnostics::writeEvent(QStringLiteral("project"), QStringLiteral("open failed root=%1 error=%2").arg(canonicalRoot, error));
        KMessageBox::error(this, i18n("REDBEAM could not open this project: %1", error));
        return false;
    }

    QObject *existingOwner = nullptr;
    if (!RedbeamProjectRegistry::registerProject(canonicalRoot, this, &existingOwner)) {
        if (auto *existingShell = qobject_cast<Shell *>(existingOwner)) {
            existingShell->showNormal();
            existingShell->raise();
            existingShell->activateWindow();
        }
        return true;
    }

    m_projectSession = std::move(session);
    m_projectRoot = canonicalRoot;
    if (m_projectSession->store()->isRecoveryReadOnly()) {
        const QJsonObject details = m_projectSession->store()->recoveryDetails();
        KMessageBox::information(
            this,
            i18n("REDBEAM found a competing portable project snapshot. This project is open read-only and the copies were not merged.\n\nPortable snapshot: %1\nExpected fingerprint: %2\nObserved fingerprint: %3",
                 details.value(QStringLiteral("portablePath")).toString(),
                 details.value(QStringLiteral("lastPublishedSha256")).toString(),
                 details.value(QStringLiteral("observedSha256")).toString()),
            i18n("Project recovery mode"));
    }
    m_recentProjects->addUrl(QUrl::fromLocalFile(m_projectRoot), m_projectSession->projectName());
    saveRecentProjects();

    setupRedbeamWorkspace();
    // Changing to the REDBEAM custom frame recreates the native window on
    // Windows. Show it again after the complete project chrome exists so the
    // first launch cannot remain hidden between the old and new native frames.
    show();
    m_projectNavigation->setProject(m_projectRoot, m_projectSession->projectName(), m_projectSession->store()->storageModeName());
    m_projectNavigation->setDocuments(m_projectSession->store()->documents());

    hideWelcomeScreen();
    if (m_tabs.isEmpty() || m_tabs.constFirst().part->url().isEmpty()) {
        showRedbeamEmptyState();
    }
    setCaption(m_projectSession->projectName());
    for (const TabState &tab : std::as_const(m_tabs)) {
        attachProjectToPart(tab.part);
    }
    QTimer::singleShot(0, this, [this] {
        if (!m_projectSession) return;
        for (const TabState &tab : std::as_const(m_tabs)) {
            if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(tab.part)) {
                viewer->setRedbeamWorkspaceMode(RedbeamWorkspaceMode::Project);
            }
        }
    });
    updateRedbeamWorkspaceViewer();
    startProjectCatalog();
    RedbeamDiagnostics::writeEvent(QStringLiteral("project"),
                                   QStringLiteral("open complete id=%1 name=%2 root=%3")
                                       .arg(m_projectSession->projectId(), m_projectSession->projectName(), canonicalRoot));
    return true;
}

void Shell::refreshProjectCatalog()
{
    startProjectCatalog();
}

void Shell::startProjectCatalog()
{
    if (!m_projectSession || !m_projectSession->isOpen() || m_catalogWatcher->isRunning()) {
        return;
    }
    if (m_projectSession->store()->isRecoveryReadOnly()) {
        m_projectNavigation->setIndexing(false, i18n("Recovery read-only mode: the file catalog and project state will not be changed."));
        return;
    }
    m_projectNavigation->setIndexing(true);
    const QString rootPath = m_projectSession->rootPath();
    const QString databasePath = m_projectSession->store()->databasePath();
    m_catalogWatcher->setFuture(QtConcurrent::run([rootPath, databasePath]() {
        return RedbeamProjectStore::reconcileDocumentCatalog(rootPath, databasePath);
    }));
}

void Shell::finishProjectCatalog()
{
    if (!m_projectSession || !m_projectNavigation) {
        return;
    }
    const RedbeamCatalogResult result = m_catalogWatcher->result();
    if (!result.ok) {
        m_projectNavigation->setIndexing(false, i18n("Project indexing needs attention: %1", result.error));
        return;
    }

    QString error;
    const QList<RedbeamDocumentRecord> records = m_projectSession->store()->documents(&error);
    if (!error.isEmpty()) {
        m_projectNavigation->setIndexing(false, i18n("Project files could not be loaded: %1", error));
        return;
    }
    m_projectNavigation->setDocuments(records);
    m_projectNavigation->setIndexing(false, i18np("%1 project file ready", "%1 project files ready", records.size()));

    QString snapshotError;
    if (!m_projectSession->store()->publishPortableSnapshot(&snapshotError) && !snapshotError.isEmpty()) {
        m_projectNavigation->setIndexing(false, i18n("Files are ready, but the portable project snapshot needs attention: %1", snapshotError));
    }
}

void Shell::openProjectDocument(const QUrl &url)
{
    if (!m_projectSession || !url.isLocalFile()) {
        return;
    }
    const QFileInfo documentInfo(url.toLocalFile());
    const QString canonicalDocumentPath = documentInfo.canonicalFilePath();
    const QString documentPath = QDir::cleanPath(QDir::fromNativeSeparators(canonicalDocumentPath.isEmpty() ? documentInfo.absoluteFilePath() : canonicalDocumentPath));
    const QString projectRoot = QDir::cleanPath(QDir::fromNativeSeparators(m_projectSession->rootPath()));
    const QString rootWithSeparator = projectRoot + QLatin1Char('/');
    RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                   QStringLiteral("open requested root=%1 path=%2")
                                       .arg(QDir::toNativeSeparators(projectRoot), QDir::toNativeSeparators(documentPath)));
#ifdef Q_OS_WIN
    const bool insideProject = documentPath.compare(projectRoot, Qt::CaseInsensitive) == 0 || documentPath.startsWith(rootWithSeparator, Qt::CaseInsensitive);
#else
    const bool insideProject = documentPath == projectRoot || documentPath.startsWith(rootWithSeparator);
#endif
    if (!insideProject) {
        RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                       QStringLiteral("open rejected outside-project root=%1 path=%2")
                                           .arg(QDir::toNativeSeparators(projectRoot), QDir::toNativeSeparators(documentPath)));
        KMessageBox::error(this, i18n("This document is outside the current project folder."));
        return;
    }
    const QUrl projectUrl = QUrl::fromLocalFile(documentPath);
    if (!isRedbeamViewerFormat(documentPath)) {
        RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                       QStringLiteral("unsupported project reference opened externally path=%1")
                                           .arg(QDir::toNativeSeparators(documentPath)));
        if (!QDesktopServices::openUrl(projectUrl)) {
            KMessageBox::error(this, i18n("Windows could not open this project reference in its associated application."));
        }
        return;
    }
    const int existingTab = findTabIndex(projectUrl);
    if (existingTab >= 0) {
        setActiveTab(existingTab);
        m_tabWidget->tabBar()->hide();
        RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                       QStringLiteral("open focused existing tab=%1 path=%2")
                                           .arg(existingTab)
                                           .arg(QDir::toNativeSeparators(documentPath)));
        return;
    }
    const int activeTab = m_tabWidget->currentIndex();
    if (activeTab < 0 || activeTab >= m_tabs.size()) {
        return;
    }
    KParts::ReadWritePart *part = m_tabs[activeTab].part;
    if (!part->url().isEmpty()) {
        openNewTab(projectUrl, {});
        const int openedTab = findTabIndex(projectUrl);
        if (openedTab >= 0) {
            attachProjectToPart(m_tabs[openedTab].part, projectDocumentIdForUrl(projectUrl));
            m_tabWidget->tabBar()->hide();
            RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                           QStringLiteral("open complete documentId=%1 tab=%2 path=%3")
                                               .arg(projectDocumentIdForUrl(projectUrl))
                                               .arg(openedTab)
                                               .arg(QDir::toNativeSeparators(documentPath)));
        }
        return;
    }
    attachProjectToPart(part, projectDocumentIdForUrl(projectUrl));
    part->closeUrl(false);
    m_tabWidget->setTabText(activeTab, projectUrl.fileName());
    m_tabWidget->setTabToolTip(activeTab, QDir::toNativeSeparators(documentPath));
    if (part->openUrl(projectUrl)) {
        m_centralStackedWidget->setCurrentWidget(m_tabWidget);
        m_tabWidget->tabBar()->hide();
        m_recent->addUrl(projectUrl);
        updateRedbeamWorkspaceViewer();
        RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                       QStringLiteral("open complete documentId=%1 path=%2")
                                           .arg(projectDocumentIdForUrl(projectUrl), QDir::toNativeSeparators(documentPath)));
    } else {
        RedbeamDiagnostics::writeEvent(QStringLiteral("document"),
                                       QStringLiteral("open failed path=%1").arg(QDir::toNativeSeparators(url.toLocalFile())));
    }
}

void Shell::setupRedbeamWorkspace()
{
    if (!m_projectSession) {
        return;
    }
    const bool wasLaunchHub = property("redbeamLaunchHub").toBool();
    setMinimumSize(960, 640);
    setProperty("redbeamLaunchHub", false);
    setProperty("redbeamWorkspace", true);
    setAttribute(Qt::WA_LayoutOnEntireRect, false);
    if (!property("redbeamCustomTitleBar").toBool()) {
        const bool wasVisible = isVisible();
        const bool wasMaximized = isMaximized();
        const QRect previousGeometry = geometry();
        // Keep Qt on its native Windows frame path. REDBEAM removes the
        // visible non-client frame in nativeEvent(WM_NCCALCSIZE), so setting
        // FramelessWindowHint here would create two competing resize models.
        setWindowFlag(Qt::FramelessWindowHint, false);
        setWindowFlag(Qt::CustomizeWindowHint, false);
        setWindowFlag(Qt::WindowTitleHint, true);
        setWindowFlag(Qt::WindowSystemMenuHint, true);
        setWindowFlag(Qt::WindowMinimizeButtonHint, true);
        setWindowFlag(Qt::WindowMaximizeButtonHint, true);
        setWindowFlag(Qt::WindowCloseButtonHint, true);
        setWindowFlag(Qt::ExpandedClientAreaHint, false);
        setWindowFlag(Qt::NoTitleBarBackgroundHint, false);
        setProperty("redbeamCustomTitleBar", true);
        if (wasVisible) {
            if (wasMaximized) showMaximized();
            else {
                show();
                if (wasLaunchHub) {
                    QScreen *targetScreen = screen() ? screen() : QGuiApplication::primaryScreen();
                    const QRect available = targetScreen ? targetScreen->availableGeometry() : QRect(0, 0, 1600, 1000);
                    const QSize targetSize(qMin(1600, available.width()), qMin(1000, available.height()));
                    resize(targetSize);
                    move(available.center() - QPoint(width() / 2, height() / 2));
                } else {
                    setGeometry(previousGeometry);
                }
            }
        }
    }
#ifdef Q_OS_WIN
    const auto applyNativeFrame = [this] {
        const bool configured = configureRedbeamNativeFrame(this);
        if (!property("redbeamNativeFrameLogged").toBool()) {
            RedbeamDiagnostics::writeEvent(QStringLiteral("workspace"),
                                           QStringLiteral("custom client title bar native frame configured=%1")
                                               .arg(configured ? QStringLiteral("true") : QStringLiteral("false")));
            setProperty("redbeamNativeFrameLogged", true);
        }
    };
    applyNativeFrame();
    QTimer::singleShot(0, this, applyNativeFrame);
    QTimer::singleShot(100, this, applyNativeFrame);
#endif
    m_tabWidget->setObjectName(QStringLiteral("redbeamDocumentTabs"));
    m_tabWidget->tabBar()->setObjectName(QStringLiteral("redbeamDocumentTabBar"));
    m_tabWidget->setTabsClosable(true);
    m_tabWidget->setMovable(true);

    if (!m_redbeamEmptyState) {
        m_redbeamEmptyState = new QWidget(m_centralStackedWidget);
        m_redbeamEmptyState->setObjectName(QStringLiteral("redbeamProjectEmptyState"));
        auto *emptyLayout = new QVBoxLayout(m_redbeamEmptyState);
        emptyLayout->setContentsMargins(48, 48, 48, 48);
        emptyLayout->setSpacing(10);
        emptyLayout->addStretch(2);
        auto *emptyIcon = new QLabel(m_redbeamEmptyState);
        emptyIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("document-open")).pixmap(36, 36));
        emptyIcon->setAlignment(Qt::AlignCenter);
        emptyLayout->addWidget(emptyIcon);
        auto *emptyTitle = new QLabel(i18n("Open a project document"), m_redbeamEmptyState);
        emptyTitle->setObjectName(QStringLiteral("redbeamEmptyTitle"));
        emptyTitle->setAlignment(Qt::AlignCenter);
        emptyLayout->addWidget(emptyTitle);
        auto *emptyBody = new QLabel(i18n("Choose a drawing, specification, agreement, or reference from Documents."), m_redbeamEmptyState);
        emptyBody->setProperty("secondary", true);
        emptyBody->setAlignment(Qt::AlignCenter);
        emptyBody->setWordWrap(true);
        emptyLayout->addWidget(emptyBody);
        auto *emptyActionRow = new QHBoxLayout;
        emptyActionRow->addStretch();
        QToolButton *chooseDocument = RedbeamDesign::textButton(i18n("Find a document"), m_redbeamEmptyState, true);
        connect(chooseDocument, &QToolButton::clicked, this, [this] {
            if (m_sidebar) {
                m_sidebar->show();
                m_sidebar->showProjectWidget();
            }
            if (m_projectNavigation) m_projectNavigation->focusSearch();
        });
        emptyActionRow->addWidget(chooseDocument);
        emptyActionRow->addStretch();
        emptyLayout->addLayout(emptyActionRow);
        emptyLayout->addStretch(3);
        m_centralStackedWidget->addWidget(m_redbeamEmptyState);
    }

    if (!m_redbeamTopBar) {
        m_redbeamTopBar = new RedbeamWorkspaceTopBar(this);
        addToolBar(Qt::TopToolBarArea, m_redbeamTopBar);
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::openProjectRequested, this, &Shell::openProjectFolderDialog);
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::projectRequested, this, [this](const QUrl &url) {
            if (url.isLocalFile()) openProjectFolder(url.toLocalFile());
        });
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::projectMenuAboutToShow, this, [this] {
            if (!m_recentProjects || !m_redbeamTopBar) return;
            m_recentProjects->loadEntries(KSharedConfig::openConfig()->group(RecentProjectsGroupKey()));
            m_redbeamTopBar->setRecentProjects(m_recentProjects->urls(), m_projectRoot);
        });
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::newDocumentRequested, this, [this] {
            if (m_sidebar) {
                m_sidebar->show();
                m_sidebar->showProjectWidget();
            }
            if (m_projectNavigation) m_projectNavigation->focusSearch();
        });
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::contextWindowRequested, this, &Shell::openRedbeamContextWindow);
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::designLibraryRequested, this, [this] {
            RedbeamDesign::createComponentGallery(this)->show();
        });
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::rightWorkspaceRequested, this, [this] {
            if (!m_redbeamRightDock) return;
            m_redbeamRightDrawerOpened = !m_redbeamRightDock->isVisible();
            m_redbeamRightDock->setVisible(!m_redbeamRightDock->isVisible());
        });
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::documentCloseRequested, this, &Shell::closeTab);
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::documentContextRequested, this, [this](int sourceIndex) {
            if (sourceIndex < 0 || sourceIndex >= m_tabs.size()) return;
            const QUrl documentUrl = m_tabs.at(sourceIndex).part->url();
            if (!documentUrl.isEmpty()) openProjectDocumentInNewWindow(documentUrl);
        });
        connect(m_redbeamTopBar, &RedbeamWorkspaceTopBar::unscopedMarkupsRequested, this, [this] {
            if (m_redbeamScopeDock) m_redbeamScopeDock->setState(RedbeamScopeDock::State::Workbench);
            statusBar()->showMessage(i18n("Unscoped markups are ready for assignment in the markup list."), 4500);
        });
    }
    m_redbeamTopBar->setDocumentTabs(m_tabWidget);
    m_redbeamTopBar->setSession(m_projectSession.get());
    m_redbeamTopBar->setRecentProjects(m_recentProjects ? m_recentProjects->urls() : QList<QUrl>(), m_projectRoot);

    if (!m_projectNavigation) {
        m_sidebar->setObjectName(QStringLiteral("redbeamLeftDock"));
        m_sidebar->setAllowedAreas(Qt::LeftDockWidgetArea);
        m_sidebar->setLocked(true);
        if (m_lockSidebarAction) m_lockSidebarAction->setChecked(true);
        m_projectNavigation = new RedbeamProjectNavigation(m_sidebar);
        connect(m_projectNavigation, &RedbeamProjectNavigation::documentOpenRequested, this, &Shell::openProjectDocument);
        connect(m_projectNavigation, &RedbeamProjectNavigation::refreshRequested, this, &Shell::refreshProjectCatalog);
        m_sidebar->setProjectWidget(m_projectNavigation);
        m_sidebar->setMinimumWidth(324);
        // Default to the compact 44 px rail + 280 px contextual panel while
        // allowing Pages to reach its two- and three-column responsive states.
        m_sidebar->setMaximumWidth(664);
        resizeDocks({m_sidebar}, {324}, Qt::Horizontal);
    }
    m_sidebar->showProjectWidget();

    if (!m_redbeamRightDock) {
        m_redbeamRightDock = new QDockWidget(this);
        m_redbeamRightDock->setObjectName(QStringLiteral("redbeamRightDock"));
        m_redbeamRightDock->setAllowedAreas(Qt::RightDockWidgetArea);
        m_redbeamRightDock->setFeatures(QDockWidget::NoDockWidgetFeatures);
        m_redbeamRightDock->setTitleBarWidget(new QWidget(m_redbeamRightDock));
        m_redbeamRightWorkspace = new RedbeamRightWorkspace(m_redbeamRightDock);
        connect(m_redbeamRightWorkspace, &RedbeamRightWorkspace::collapseRequested, this, [this] {
            m_redbeamRightDrawerOpened = false;
            if (m_redbeamRightDock) m_redbeamRightDock->hide();
        });
        connect(m_redbeamRightWorkspace, &RedbeamRightWorkspace::takeOffRequested, this, [this](const QString &scopeId) {
            if (!m_redbeamScopeDock || scopeId.isEmpty()) return;
            m_redbeamScopeDock->startTakeoff(scopeId);
            if (m_tabWidget && m_tabWidget->currentIndex() >= 0) {
                if (QWidget *viewerWidget = m_tabs.at(m_tabWidget->currentIndex()).part->widget()) {
                    viewerWidget->setFocus();
                }
            }
        });
        connect(m_redbeamRightWorkspace, &RedbeamRightWorkspace::showChangeOnCanvasRequested, this, [this](const QString &changeSetId) {
            if (!m_projectSession) return;
            const RedbeamQueryResult reviews = m_projectSession->queries()->execute({RedbeamQueryType::Reviews, {{QStringLiteral("limit"), 1000}}});
            QString documentId;
            QString pageId;
            for (const QJsonValue &value : reviews.data.value(QStringLiteral("reviews")).toArray()) {
                const QJsonObject review = value.toObject();
                if (review.value(QStringLiteral("id")).toString() != changeSetId) continue;
                for (const QJsonValue &itemValue : review.value(QStringLiteral("items")).toArray()) {
                    const QJsonObject target = itemValue.toObject().value(QStringLiteral("canvasTarget")).toObject();
                    documentId = target.value(QStringLiteral("documentId")).toString();
                    pageId = target.value(QStringLiteral("pageId")).toString();
                    if (!documentId.isEmpty()) break;
                }
                break;
            }
            if (documentId.isEmpty()) return;
            for (const RedbeamDocumentRecord &document : m_projectSession->store()->documents()) {
                if (document.id != documentId) continue;
                openProjectDocument(QUrl::fromLocalFile(QDir(m_projectRoot).filePath(document.relativePath)));
                break;
            }
            if (pageId.isEmpty() || !m_tabWidget || m_tabWidget->currentIndex() < 0) return;
            const RedbeamQueryResult navigation = m_projectSession->queries()->execute(
                {RedbeamQueryType::DocumentNavigation, {{QStringLiteral("documentId"), documentId}}});
            for (const QJsonValue &value : navigation.data.value(QStringLiteral("pages")).toArray()) {
                const QJsonObject page = value.toObject();
                if (page.value(QStringLiteral("id")).toString() != pageId) continue;
                QMetaObject::invokeMethod(m_tabs.at(m_tabWidget->currentIndex()).part,
                                          "goToPage",
                                          Q_ARG(uint, static_cast<uint>(page.value(QStringLiteral("pageNumber")).toInt() + 1)));
                break;
            }
        });
        connect(m_redbeamRightWorkspace, &RedbeamRightWorkspace::documentNavigationRequested, this, [this](const QString &relativePath) {
            if (relativePath.isEmpty() || m_projectRoot.isEmpty()) return;
            openProjectDocument(QUrl::fromLocalFile(QDir(m_projectRoot).filePath(relativePath)));
        });
        connect(m_redbeamRightWorkspace,
                &RedbeamRightWorkspace::markupNavigationRequested,
                this,
                [this](const QString &relativePath, int pageNumber, const QRectF &bounds) {
                    if (relativePath.isEmpty() || m_projectRoot.isEmpty()) return;
                    openProjectDocument(QUrl::fromLocalFile(QDir(m_projectRoot).filePath(relativePath)));
                    // Navigate after the tab switch settles so the target part
                    // is current and its viewport exists.
                    QTimer::singleShot(0, this, [this, pageNumber, bounds] {
                        if (!m_tabWidget || m_tabWidget->currentIndex() < 0) return;
                        KParts::ReadWritePart *part = m_tabs.at(m_tabWidget->currentIndex()).part;
                        QMetaObject::invokeMethod(part, "goToPage", Q_ARG(uint, static_cast<uint>(pageNumber + 1)));
                        QMetaObject::invokeMethod(part,
                                                  "redbeamCenterOnRect",
                                                  Q_ARG(int, pageNumber),
                                                  Q_ARG(double, bounds.left()),
                                                  Q_ARG(double, bounds.top()),
                                                  Q_ARG(double, bounds.right()),
                                                  Q_ARG(double, bounds.bottom()));
                    });
                });
        m_redbeamRightDock->setWidget(m_redbeamRightWorkspace);
        m_redbeamRightDock->setMinimumWidth(380);
        m_redbeamRightDock->setMaximumWidth(380);
        addDockWidget(Qt::RightDockWidgetArea, m_redbeamRightDock);
        resizeDocks({m_redbeamRightDock}, {380}, Qt::Horizontal);
    }
    m_redbeamRightWorkspace->setSession(m_projectSession.get());
    if (m_projectSession && m_redbeamTopBar) {
        connect(m_projectSession.get(), &RedbeamProjectSession::projectChanged, m_redbeamTopBar,
                [this](const QString &, const QString &) {
                    if (m_redbeamTopBar) m_redbeamTopBar->noteProjectActivity();
                });
    }

    if (!m_redbeamScopeDock && m_redbeamCentralHost && m_redbeamCentralLayout) {
        m_redbeamScopeDockHost = new QWidget(m_redbeamCentralHost);
        m_redbeamScopeDockHost->setObjectName(QStringLiteral("redbeamScopeDockHost"));
        m_redbeamScopeDockHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        auto *scopeHostLayout = new QVBoxLayout(m_redbeamScopeDockHost);
        scopeHostLayout->setContentsMargins(0, 0, 0, 0);
        scopeHostLayout->setSpacing(0);
        m_redbeamScopeDock = new RedbeamScopeDock(m_redbeamScopeDockHost);
        scopeHostLayout->addWidget(m_redbeamScopeDock);
        m_redbeamCentralLayout->addWidget(m_redbeamScopeDockHost, 0, 0, Qt::AlignBottom);
        m_redbeamScopeDockHost->raise();
        connect(m_redbeamScopeDock, &RedbeamScopeDock::stateChanged, this, &Shell::updateRedbeamBottomHeight);
        connect(m_redbeamScopeDock, &RedbeamScopeDock::activeScopeChanged, this, [this](const QString &scopeId) {
            if (m_redbeamContextWindow) m_redbeamContextWindow->setLinkedScopeId(scopeId);
        });
        connect(m_redbeamScopeDock, &RedbeamScopeDock::popOutRequested, this, &Shell::popOutRedbeamScopeWorkspace);
        connect(m_redbeamScopeDock, &RedbeamScopeDock::scopeCreationRequested, this, [this] {
            // "New scope" in the dock's picker: reveal the estimates panel and
            // start the inline scope-creation editor there.
            if (m_redbeamRightDock) {
                m_redbeamRightDrawerOpened = true;
                m_redbeamRightDock->show();
            }
            if (m_redbeamRightWorkspace) m_redbeamRightWorkspace->beginScopeCreation();
        });
    }
    m_redbeamScopeDock->setSession(m_projectSession.get());
    m_redbeamScopeDockHost->show();
    m_redbeamScopeDockHost->raise();

    applyRedbeamChrome();
    RedbeamDesign::apply(this);
    updateRedbeamBottomHeight();
    RedbeamDiagnostics::writeEvent(QStringLiteral("workspace"), QStringLiteral("project workspace ready"));
    const QMargins safeArea = windowHandle() ? windowHandle()->safeAreaMargins() : QMargins();
    RedbeamDiagnostics::writeEvent(QStringLiteral("workspace"),
                                   QStringLiteral("custom client chrome visible=%1 handle=%2 safeArea=%3,%4,%5,%6")
                                       .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"), QString::number(winId()))
                                       .arg(safeArea.left())
                                       .arg(safeArea.top())
                                       .arg(safeArea.right())
                                       .arg(safeArea.bottom()));
}

void Shell::applyRedbeamChrome()
{
    if (!m_projectSession) return;
    menuBar()->hide();
    statusBar()->hide();
    m_sidebar->show();
    if (m_showSidebarAction) {
        m_showSidebarAction->setChecked(true);
        m_showSidebarAction->setEnabled(false);
    }
    const QList<QToolBar *> toolBars = findChildren<QToolBar *>();
    for (QToolBar *bar : toolBars) {
        if (bar != m_redbeamTopBar) bar->hide();
    }
    if (m_redbeamTopBar) {
        m_redbeamTopBar->setMovable(false);
        m_redbeamTopBar->setFloatable(false);
        m_redbeamTopBar->show();
        m_redbeamTopBar->raise();
    }
    m_sidebar->show();
}

void Shell::showRedbeamEmptyState()
{
    if (m_projectSession && m_redbeamEmptyState) {
        m_centralStackedWidget->setCurrentWidget(m_redbeamEmptyState);
    }
}

void Shell::updateRedbeamWorkspaceViewer()
{
    if (!m_redbeamTopBar || !m_redbeamScopeDock || !m_tabWidget) return;
    const int index = m_tabWidget->currentIndex();
    if (index < 0 || index >= m_tabs.size()) return;
    KParts::ReadWritePart *part = m_tabs.at(index).part;
    m_redbeamTopBar->setViewer(part);
    m_redbeamScopeDock->setViewer(part);
    if (m_projectNavigation) {
        QString currentPath;
        QMetaObject::invokeMethod(part, "currentDocument", Q_RETURN_ARG(QString, currentPath));
        m_projectNavigation->setCurrentDocument(currentPath);
    }
    if (m_redbeamRightWorkspace) {
        m_redbeamRightWorkspace->setViewer(part);
        QJsonArray openDocuments;
        for (int tabIndex = 0; tabIndex < m_tabs.size(); ++tabIndex) {
            KParts::ReadWritePart *openPart = m_tabs.at(tabIndex).part;
            auto *viewer = qobject_cast<RedbeamViewerInterface *>(openPart);
            if (!viewer || viewer->redbeamDocumentId().isEmpty()) continue;
            QString path;
            QMetaObject::invokeMethod(openPart, "currentDocument", Q_RETURN_ARG(QString, path));
            openDocuments.append(QJsonObject{{QStringLiteral("documentId"), viewer->redbeamDocumentId()},
                                             {QStringLiteral("label"), QFileInfo(path).fileName()},
                                             {QStringLiteral("path"), path},
                                             {QStringLiteral("current"), tabIndex == index}});
        }
        m_redbeamRightWorkspace->setOpenDocuments(openDocuments);
    }
}

void Shell::updateRedbeamBottomHeight()
{
    if (!m_redbeamScopeDockHost || !m_redbeamScopeDock) return;
    const int dockHeight = m_redbeamScopeDock->preferredHeight(height());
    m_redbeamScopeDockHost->setFixedHeight(dockHeight);
    m_redbeamScopeDockHost->raise();
}

void Shell::popOutRedbeamScopeWorkspace()
{
    if (!m_redbeamScopeDock || !m_redbeamScopeDockHost) {
        return;
    }
    if (m_redbeamScopeWindow) {
        m_redbeamScopeWindow->show();
        m_redbeamScopeWindow->raise();
        m_redbeamScopeWindow->activateWindow();
        return;
    }

    m_redbeamScopeDockedState = static_cast<int>(m_redbeamScopeDock->state());
    auto *dialog = new QDialog(this, Qt::Window);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    dialog->setObjectName(QStringLiteral("redbeamScopeWorkspaceWindow"));
    dialog->setWindowTitle(i18n("Scope workspace — %1", m_projectSession ? m_projectSession->projectName() : QStringLiteral("REDBEAM")));
    dialog->setMinimumSize(960, 420);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    if (m_redbeamScopeDockHost->layout()) {
        m_redbeamScopeDockHost->layout()->removeWidget(m_redbeamScopeDock);
    }
    m_redbeamScopeDock->setParent(dialog);
    layout->addWidget(m_redbeamScopeDock);
    m_redbeamScopeDock->setState(RedbeamScopeDock::State::Workbench);
    m_redbeamScopeDockHost->hide();
    m_redbeamScopeWindow = dialog;
    connect(dialog, &QDialog::finished, this, [this](int) { restoreRedbeamScopeWorkspace(); });
    RedbeamDesign::apply(dialog);
    dialog->resize(qMin(1440, qMax(960, width() - 120)), qMin(700, qMax(520, height() / 2)));
    dialog->show();
}

void Shell::restoreRedbeamScopeWorkspace()
{
    if (!m_redbeamScopeDock || !m_redbeamScopeDockHost) {
        return;
    }
    QDialog *dialog = m_redbeamScopeWindow.data();
    if (!dialog && m_redbeamScopeDock->parentWidget() == m_redbeamScopeDockHost) {
        return;
    }
    m_redbeamScopeWindow = nullptr;
    if (dialog && dialog->layout()) {
        dialog->layout()->removeWidget(m_redbeamScopeDock);
        disconnect(dialog, nullptr, this, nullptr);
    }
    m_redbeamScopeDock->setParent(m_redbeamScopeDockHost);
    if (m_redbeamScopeDockHost->layout()) {
        m_redbeamScopeDockHost->layout()->addWidget(m_redbeamScopeDock);
    }
    const int restored = qBound(static_cast<int>(RedbeamScopeDock::State::Collapsed),
                                m_redbeamScopeDockedState,
                                static_cast<int>(RedbeamScopeDock::State::Workbench));
    m_redbeamScopeDock->setState(static_cast<RedbeamScopeDock::State>(restored));
    m_redbeamScopeDockHost->show();
    m_redbeamScopeDockHost->raise();
    updateRedbeamBottomHeight();
}

void Shell::openRedbeamContextWindow()
{
    if (!m_projectSession || !m_partFactory) return;
    if (m_redbeamContextWindow) {
        m_redbeamContextWindow->focusWindow();
        return;
    }
    m_redbeamContextWindow = createRedbeamContextWindow();
}

RedbeamContextWindow *Shell::createRedbeamContextWindow(const QUrl &initialDocument)
{
    if (!m_projectSession || !m_partFactory) return nullptr;
    auto *window = new RedbeamContextWindow(m_partFactory, m_projectSession.get(), this, initialDocument);
    if (m_redbeamScopeDock) window->setLinkedScopeId(m_redbeamScopeDock->activeScopeId());
    connect(window, &RedbeamContextWindow::activeScopeChanged, this, [this, window](const QString &scopeId) {
        if (m_redbeamScopeDock && window->scopeLinked()) m_redbeamScopeDock->setActiveScopeId(scopeId);
    });
    window->show();
    return window;
}

RedbeamContextWindow *Shell::openProjectDocumentInNewWindow(const QUrl &url)
{
    if (!m_projectSession || !url.isLocalFile()) return nullptr;
    RedbeamContextWindow *window = createRedbeamContextWindow(url);
    if (window) {
        window->focusWindow();
    }
    return window;
}

QString Shell::projectDocumentIdForUrl(const QUrl &url) const
{
    if (!m_projectSession || !url.isLocalFile()) {
        return {};
    }
    const QString absolutePath = QFileInfo(url.toLocalFile()).canonicalFilePath();
    for (const RedbeamDocumentRecord &document : m_projectSession->store()->documents()) {
        const QString candidate = QFileInfo(QDir(m_projectRoot).filePath(document.relativePath)).canonicalFilePath();
#ifdef Q_OS_WIN
        if (candidate.compare(absolutePath, Qt::CaseInsensitive) == 0) {
#else
        if (candidate == absolutePath) {
#endif
            return document.id;
        }
    }
    return {};
}

void Shell::attachProjectToPart(KParts::ReadWritePart *part, const QString &documentId)
{
    if (!part || !m_projectSession || !m_projectSession->isOpen()) {
        return;
    }
    if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(part)) {
        viewer->attachRedbeamProject(m_projectSession.get(),
                                     documentId.isEmpty() ? projectDocumentIdForUrl(part->url()) : documentId,
                                     m_redbeamWindowId,
                                     RedbeamWindowRole::Project);
        viewer->setRedbeamWorkspaceMode(RedbeamWorkspaceMode::Project);
    }
}

void Shell::tryRaise(const QString &startupId)
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_OSX) && !defined(Q_OS_HAIKU)
    if (KWindowSystem::isPlatformWayland()) {
        KWindowSystem::setCurrentXdgActivationToken(startupId);
    } else if (KWindowSystem::isPlatformX11()) {
        KStartupInfo::setNewStartupId(window()->windowHandle(), startupId.toUtf8());
    }
#else
    Q_UNUSED(startupId);
#endif

    if (m_redbeamExternalOpenTarget) {
        QWidget *target = m_redbeamExternalOpenTarget;
        m_redbeamExternalOpenTarget.clear();
        target->showNormal();
        target->raise();
        target->activateWindow();
        if (target->windowHandle()) KWindowSystem::activateWindow(target->windowHandle());
        return;
    }
    KWindowSystem::activateWindow(window()->windowHandle());
}

// only called when starting the program
void Shell::setFullScreen(bool useFullScreen)
{
    if (useFullScreen) {
        setWindowState(windowState() | Qt::WindowFullScreen); // set
    } else {
        setWindowState(windowState() & ~Qt::WindowFullScreen); // reset
    }
}

void Shell::setCaption(const QString &caption)
{
    bool modified = false;

    const int activeTab = m_tabWidget->currentIndex();
    if (activeTab != -1) {
        KParts::ReadWritePart *const activePart = m_tabs[activeTab].part;
        QString tabCaption = activePart->url().fileName();
        if (activePart->isModified()) {
            modified = true;
            if (!tabCaption.isEmpty()) {
                tabCaption.append(QStringLiteral(" *"));
            }
        }

        // Caption updates can arrive while the active tab's document is still
        // loading (url not set yet). Blanking the tab text here made the top
        // document strip treat the tab as an untitled placeholder, collapse it
        // out of view, and re-route the selection back to another tab.
        if (!tabCaption.isEmpty()) {
            m_tabWidget->setTabText(activeTab, tabCaption);
        }
    }

    if (m_projectSession) {
        const QString projectCaption = m_projectSession->projectName().isEmpty() ? caption : m_projectSession->projectName();
        KParts::MainWindow::setCaption(projectCaption, modified);
    } else {
        setCaption(caption, modified);
    }
}

void Shell::showEvent(QShowEvent *e)
{
    if (!menuBar()->isNativeMenuBar() && m_showMenuBarAction) {
        m_showMenuBarAction->setChecked(menuBar()->isVisible());
    }

    KParts::MainWindow::showEvent(e);
    if (property("redbeamLaunchHub").toBool()) {
        QTimer::singleShot(0, this, [this] {
            QScreen *targetScreen = screen() ? screen() : QGuiApplication::primaryScreen();
            if (!targetScreen) return;
            const QRect available = targetScreen->availableGeometry();
            const QSize targetSize(qMin(1060, available.width() - 48), qMin(720, available.height() - 48));
            if (size() != targetSize) resize(targetSize);
            move(available.center() - QPoint(width() / 2, height() / 2));
        });
    }
    if (m_projectSession && m_tabWidget) {
        const int index = m_tabWidget->currentIndex();
        if (index >= 0 && index < m_tabs.size()) {
            if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(m_tabs.at(index).part)) {
                viewer->setRedbeamWorkspaceMode(RedbeamWorkspaceMode::Project);
            }
        }
    }
}

void Shell::resizeEvent(QResizeEvent *event)
{
    KParts::MainWindow::resizeEvent(event);
    updateRedbeamBottomHeight();
    if (m_sidebar && m_projectSession) {
        const bool railOnly = width() < 1120;
        if (railOnly != m_redbeamLeftRailOnly) {
            m_redbeamLeftRailOnly = railOnly;
            if (railOnly) {
                m_sidebar->setMinimumWidth(44);
                m_sidebar->setMaximumWidth(44);
                resizeDocks({m_sidebar}, {44}, Qt::Horizontal);
            } else {
                m_sidebar->setMinimumWidth(284);
                m_sidebar->setMaximumWidth(348);
                resizeDocks({m_sidebar}, {300}, Qt::Horizontal);
            }
        }
    }
    if (!m_redbeamRightDock || !m_projectSession) return;
    if (width() < 1280) {
        m_redbeamRightDock->setVisible(m_redbeamRightDrawerOpened);
    } else {
        m_redbeamRightDock->show();
    }
}

void Shell::slotUpdateFullScreen()
{
    if (m_fullScreenAction->isChecked()) {
        m_menuBarWasShown = !menuBar()->isHidden();
        menuBar()->hide();

        m_toolBarWasShown = !toolBar()->isHidden();
        toolBar()->hide();

        KToggleFullScreenAction::setFullScreen(this, true);
    } else {
        if (m_menuBarWasShown) {
            menuBar()->show();
        }
        if (m_toolBarWasShown) {
            toolBar()->show();
        }
        KToggleFullScreenAction::setFullScreen(this, false);
    }
}

void Shell::slotShowMenubar()
{
    if (menuBar()->isHidden()) {
        menuBar()->show();
    } else {
        menuBar()->hide();
    }
}

QSize Shell::sizeHint() const
{
    const QSize baseSize = QApplication::primaryScreen()->availableSize() * 0.6;
    // Set an arbitrary yet sensible sane minimum size for very small screens;
    // for example we don't want people using 1366x768 screens to get a tiny
    // default window size of 820 x 460 which will elide most of the toolbar buttons.
    return baseSize.expandedTo(QSize(1000, 700));
}

bool Shell::queryClose()
{
    if (m_tabs.count() > 1) {
        const QString dontAskAgainName = QStringLiteral("ShowTabWarning");
        KMessageBox::ButtonCode dummy = KMessageBox::PrimaryAction;
        if (KMessageBox::shouldBeShownTwoActions(dontAskAgainName, dummy)) {
            QDialog *dialog = new QDialog(this);
            dialog->setWindowTitle(i18n("Confirm Close"));

            QDialogButtonBox *buttonBox = new QDialogButtonBox(dialog);
            buttonBox->setStandardButtons(QDialogButtonBox::Yes | QDialogButtonBox::No);
            KGuiItem::assign(buttonBox->button(QDialogButtonBox::Yes), KGuiItem(i18n("Close Tabs"), QStringLiteral("tab-close")));
            KGuiItem::assign(buttonBox->button(QDialogButtonBox::No), KStandardGuiItem::cancel());

            bool checkboxResult = true;
            const int result = KMessageBox::createKMessageBox(dialog,
                                                              buttonBox,
                                                              QMessageBox::Question,
                                                              i18n("You are about to close %1 tabs. Are you sure you want to continue?", m_tabs.count()),
                                                              QStringList(),
                                                              i18n("Warn me when I attempt to close multiple tabs"),
                                                              &checkboxResult,
                                                              KMessageBox::Notify);

            if (!checkboxResult) {
                KMessageBox::saveDontShowAgainTwoActions(dontAskAgainName, dummy);
            }

            if (result != QDialogButtonBox::Yes) {
                return false;
            }
        }
    }

    for (int i = 0; i < m_tabs.size(); ++i) {
        KParts::ReadWritePart *const part = m_tabs[i].part;

        // To resolve confusion about multiple modified docs, switch to relevant tab
        if (part->isModified()) {
            setActiveTab(i);
        }

        if (!part->queryClose()) {
            return false;
        }
    }
    return true;
}

void Shell::setActiveTab(int tab)
{
    if (m_showSidebarAction) {
        m_showSidebarAction->disconnect(m_sidebar);
    }

    m_tabWidget->setCurrentIndex(tab);

    // NOTE : createGUI(...) breaks the visibility of the sidebar, so we need
    // to save and restore it
    const bool isSidebarVisible = m_sidebar->isVisible();
    createGUI(m_tabs[tab].part);
    m_sidebar->setVisible(isSidebarVisible);
    // KXMLGUI reapplies XML action visibility while merging the active part.
    // Reassert the focused-product policy after every merge so retired Okular
    // commands cannot reappear on the empty-project or document surfaces.
    if (auto *redbeamViewer = qobject_cast<RedbeamViewerInterface *>(m_tabs[tab].part)) {
        redbeamViewer->setRedbeamWorkspaceMode(m_projectSession ? RedbeamWorkspaceMode::Project : RedbeamWorkspaceMode::Classic);
    }

    // dock KPart's sidebar if new and make it current
    Okular::ViewerInterface *iPart = qobject_cast<Okular::ViewerInterface *>(m_tabs[tab].part);
    Q_ASSERT(iPart);
    QWidget *sideContainer = iPart->getSideContainer();
    if (m_sidebar->indexOf(sideContainer) == -1) {
        m_sidebar->addWidget(sideContainer);
        if (m_sidebar->maximumWidth() > sideContainer->maximumWidth()) {
            m_sidebar->setMaximumWidth(sideContainer->maximumWidth());
        }
    }
    m_sidebar->setCurrentWidget(sideContainer);

    m_showSidebarAction = m_tabs[tab].part->actionCollection()->action(QStringLiteral("show_leftpanel"));
    Q_ASSERT(m_showSidebarAction);
    m_showSidebarAction->disconnect(m_sidebar);
    m_showSidebarAction->setChecked(m_sidebar->isVisibleTo(this));
    connect(m_showSidebarAction, &QAction::triggered, m_sidebar, &Sidebar::setVisible);

    m_printAction->setEnabled(m_tabs[tab].printEnabled);
    m_closeAction->setEnabled(m_tabs[tab].closeEnabled);
    updateRedbeamWorkspaceViewer();
    applyRedbeamChrome();
}

void Shell::closeTab(int tab)
{
    KParts::ReadWritePart *const part = m_tabs[tab].part;
    QUrl url = part->url();
    bool closeSuccess = part->closeUrl();
    if (closeSuccess && m_tabs.count() > 1) {
        if (part->factory()) {
            part->factory()->removeClient(part);
        }
        part->disconnect(this);

        Okular::ViewerInterface *iPart = qobject_cast<Okular::ViewerInterface *>(m_tabs[tab].part);
        Q_ASSERT(iPart);
        QWidget *sideContainer = iPart->getSideContainer();
        m_sidebar->removeWidget(sideContainer);
        connect(part, &QObject::destroyed, sideContainer, &QObject::deleteLater);

        part->deleteLater();
        m_tabs.removeAt(tab);
        m_tabWidget->removeTab(tab);
        m_undoCloseTab->setEnabled(true);
        m_closedTabUrls.append(url);

        if (m_tabWidget->count() == 1 && !m_projectSession) {
            m_tabWidget->tabBar()->hide();
            m_nextTabAction->setEnabled(false);
            m_prevTabAction->setEnabled(false);
        }
    } else if (closeSuccess && m_tabs.count() == 1) {
        // Show welcome screen when the last tab is closed.

        showWelcomeScreen();
    }
}

void Shell::openNewTab(const QUrl &url, const QString &serializedOptions)
{
    const int previousActiveTab = m_tabWidget->currentIndex();
    KParts::ReadWritePart *const activePart = m_tabs[previousActiveTab].part;

    hideWelcomeScreen();

    bool activateTabIfAlreadyOpen;
    QMetaObject::invokeMethod(activePart, "activateTabIfAlreadyOpenFile", Q_RETURN_ARG(bool, activateTabIfAlreadyOpen));

    if (activateTabIfAlreadyOpen) {
        const int tabIndex = findTabIndex(url);

        if (tabIndex >= 0) {
            setActiveTab(tabIndex);
            m_recent->addUrl(url);
            return;
        }
    }

    // Tabs are hidden when there's only one, so show it
    if (m_tabs.size() == 1) {
        m_tabWidget->tabBar()->setVisible(!m_projectSession);
        m_nextTabAction->setEnabled(true);
        m_prevTabAction->setEnabled(true);
    }

    const int newIndex = m_tabs.size();

    // Make new part
    m_tabs.append(TabState(m_partFactory->create<KParts::ReadWritePart>(this)));
    connectPart(m_tabs[newIndex].part);

    // Update GUI
    KParts::ReadWritePart *const part = m_tabs[newIndex].part;
    m_tabWidget->addTab(part->widget(), url.fileName());
    m_tabWidget->setTabToolTip(newIndex, url.isLocalFile() ? QDir::toNativeSeparators(url.toLocalFile()) : url.toDisplayString());

    if (m_projectSession) {
        attachProjectToPart(part, projectDocumentIdForUrl(url));
    }

    applyOptionsToPart(part, serializedOptions);

    setActiveTab(m_tabs.size() - 1);

    if (part->openUrl(url)) {
        m_recent->addUrl(url);
    } else {
        setActiveTab(previousActiveTab);
        closeTab(m_tabs.size() - 1);
        m_recent->removeUrl(url);
    }
}

void Shell::applyOptionsToPart(QObject *part, const QString &serializedOptions)
{
    KDocumentViewer *const doc = qobject_cast<KDocumentViewer *>(part);
    const QString find = ShellUtils::find(serializedOptions);
    if (ShellUtils::startInPresentation(serializedOptions)) {
#ifndef REDBEAM_FOCUSED_BUILD
        doc->startPresentation();
#endif
    }
    if (ShellUtils::showPrintDialog(serializedOptions)) {
        QMetaObject::invokeMethod(part, "enableStartWithPrint");
    }
    if (ShellUtils::showPrintDialogAndExit(serializedOptions)) {
        QMetaObject::invokeMethod(part, "enableExitAfterPrint");
    }
    if (!find.isEmpty()) {
        QMetaObject::invokeMethod(part, "enableStartWithFind", Q_ARG(QString, find));
    }
}

void Shell::connectPart(const KParts::ReadWritePart *part)
{
    applyShortcutOverrides(part->actionCollection());

    // We're abusing the fact we know the part is our part here
    connect(this, SIGNAL(moveSplitter(int)), part, SLOT(moveSplitter(int)));                      // clazy:exclude=old-style-connect
    connect(part, SIGNAL(enablePrintAction(bool)), this, SLOT(setPrintEnabled(bool)));            // clazy:exclude=old-style-connect
    connect(part, SIGNAL(enableCloseAction(bool)), this, SLOT(setCloseEnabled(bool)));            // clazy:exclude=old-style-connect
    connect(part, SIGNAL(mimeTypeChanged(QMimeType)), this, SLOT(setTabIcon(QMimeType)));         // clazy:exclude=old-style-connect
    connect(part, SIGNAL(urlsDropped(QList<QUrl>)), this, SLOT(handleDroppedUrls(QList<QUrl>)));  // clazy:exclude=old-style-connect
    connect(part, SIGNAL(maxRecentItemsChanged(int)), this, SLOT(triggerUpdateRecentItems(int))); // clazy:exclude=old-style-connect

    // clang-format off
    connect(part, SIGNAL(requestOpenNewlySignedFile(QString,int)), this, SLOT(openNewlySignedFile(QString,int))); // clazy:exclude=old-style-connect
    // Otherwise the QSize,QSize gets turned into QSize, QSize that is not normalized signals and is slightly slower
    connect(part, SIGNAL(fitWindowToPage(QSize,QSize)), this, SLOT(slotFitWindowToPage(QSize,QSize)));   // clazy:exclude=old-style-connect
    // clang-format on

    attachProjectToPart(const_cast<KParts::ReadWritePart *>(part));
}

void Shell::print()
{
    QMetaObject::invokeMethod(m_tabs[m_tabWidget->currentIndex()].part, "slotPrint");
}

void Shell::setPrintEnabled(bool enabled)
{
    int i = findTabIndex(sender());
    if (i != -1) {
        m_tabs[i].printEnabled = enabled;
        if (i == m_tabWidget->currentIndex()) {
            m_printAction->setEnabled(enabled);
        }
    }
}

void Shell::setCloseEnabled(bool enabled)
{
    int i = findTabIndex(sender());
    if (i != -1) {
        m_tabs[i].closeEnabled = enabled;
        if (i == m_tabWidget->currentIndex()) {
            m_closeAction->setEnabled(enabled);
        }
    }
}

void Shell::activateNextTab()
{
    if (m_tabs.size() < 2) {
        return;
    }

    const int activeTab = m_tabWidget->currentIndex();
    const int nextTab = (activeTab == m_tabs.size() - 1) ? 0 : activeTab + 1;

    setActiveTab(nextTab);
}

void Shell::activatePrevTab()
{
    if (m_tabs.size() < 2) {
        return;
    }

    const int activeTab = m_tabWidget->currentIndex();
    const int prevTab = (activeTab == 0) ? m_tabs.size() - 1 : activeTab - 1;

    setActiveTab(prevTab);
}

void Shell::undoCloseTab()
{
    if (m_closedTabUrls.isEmpty()) {
        return;
    }

    const QUrl lastTabUrl = m_closedTabUrls.takeLast();

    if (m_closedTabUrls.isEmpty()) {
        m_undoCloseTab->setEnabled(false);
    }

    openUrl(lastTabUrl);
}

void Shell::setTabIcon(const QMimeType &mimeType)
{
    if (m_projectSession) {
        return;
    }
    int i = findTabIndex(sender());
    if (i != -1) {
        m_tabWidget->setTabIcon(i, QIcon::fromTheme(mimeType.iconName()));
    }
}

int Shell::findTabIndex(QObject *sender) const
{
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].part == sender) {
            return i;
        }
    }
    return -1;
}

int Shell::findTabIndex(const QUrl &url) const
{
    auto it = std::find_if(m_tabs.begin(), m_tabs.end(), [&url](const TabState state) { return state.part->url() == url; });
    return (it != m_tabs.end()) ? std::distance(m_tabs.begin(), it) : -1;
}

void Shell::handleDroppedUrls(const QList<QUrl> &urls)
{
    for (const QUrl &url : urls) {
        openUrl(url);
    }
}

void Shell::moveTabData(int from, int to)
{
    m_tabs.move(from, to);
}

void Shell::slotFitWindowToPage(const QSize pageViewSize, const QSize pageSize)
{
    const int xOffset = pageViewSize.width() - pageSize.width();
    const int yOffset = pageViewSize.height() - pageSize.height();
    showNormal();
    resize(width() - xOffset, height() - yOffset);
    Q_EMIT moveSplitter(pageSize.width());
}

void Shell::hideWelcomeScreen()
{
    m_centralStackedWidget->setCurrentWidget(m_tabWidget);
    if (m_projectSession) {
        m_sidebar->show();
        applyRedbeamChrome();
        return;
    }
    m_sidebar->setVisible(m_showSidebarAction->isChecked());
    m_showSidebarAction->setEnabled(true);
}

void Shell::showWelcomeScreen()
{
    if (m_projectSession && m_projectSession->isOpen()) {
        showRedbeamEmptyState();
        applyRedbeamChrome();
        return;
    }

    const bool wasVisible = isVisible();
    setProperty("redbeamWorkspace", false);
    setProperty("redbeamCustomTitleBar", false);
    setProperty("redbeamLaunchHub", true);
    setMinimumSize(760, 560);
    setWindowFlag(Qt::FramelessWindowHint, true);
    setWindowFlag(Qt::CustomizeWindowHint, false);
    if (wasVisible) show();

    menuBar()->hide();
    statusBar()->hide();
    for (QToolBar *bar : findChildren<QToolBar *>()) bar->hide();
    for (QDockWidget *dock : findChildren<QDockWidget *>()) dock->hide();
    RedbeamDesign::apply(this);
    setProperty("redbeamWorkspace", false);

    m_showSidebarAction->setEnabled(false);
    m_centralStackedWidget->setCurrentWidget(m_welcomeScreen);
    m_sidebar->setVisible(false);

    refreshRecentProjectsOnWelcomeScreen();

    QScreen *targetScreen = screen() ? screen() : QGuiApplication::primaryScreen();
    if (targetScreen) {
        const QRect available = targetScreen->availableGeometry();
        resize(qMin(1060, available.width() - 48), qMin(720, available.height() - 48));
        move(available.center() - QPoint(width() / 2, height() / 2));
    }
}

void Shell::refreshRecentProjectsOnWelcomeScreen()
{
    saveRecentProjects();
    m_welcomeScreen->loadRecents();
}

void Shell::forgetRecentProject(QUrl const &url)
{
    if (m_recentProjects != nullptr) {
        m_recentProjects->removeUrl(url);
        saveRecentProjects();
        refreshRecentProjectsOnWelcomeScreen();
    }
}

void Shell::triggerUpdateRecentItems(const int maxItems)
{
    m_recent->setMaxItems(maxItems);
    m_recentProjects->setMaxItems(maxItems);
    m_welcomeScreen->setMaxRecentItems(m_recent->maxItems());
    // Persist both lists after applying the new limit, discarding older items if needed.
    saveRecents();
    refreshRecentProjectsOnWelcomeScreen();
    m_recent->loadEntries(KSharedConfig::openConfig()->group(RecentFilesGroupKey()));
}

void Shell::readRecentFilesSettings()
{
    // Read no. of max. recent items from okularpartrc, populate File->Open Recent menu-item as well as recentsListView on welcome screen
    QString configFilePath = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QLatin1Char('/') + QLatin1String("okularpartrc");
    const KConfigGroup confgrp = KSharedConfig::openConfig(configFilePath).data()->group(QStringLiteral("General"));
    const int defaultMaxRecentItems = 10;
    int maxRecentItems = confgrp.readEntry<int>("MaxRecentItems", defaultMaxRecentItems);
    m_recent->setMaxItems(maxRecentItems);
    m_recentProjects->setMaxItems(maxRecentItems);
    m_welcomeScreen->setMaxRecentItems(m_recent->maxItems());
    m_recentProjects->loadEntries(KSharedConfig::openConfig()->group(RecentProjectsGroupKey()));
    m_welcomeScreen->loadRecents();
    m_recent->loadEntries(KSharedConfig::openConfig()->group(RecentFilesGroupKey()));
}

#include "shell.moc"

/* kate: replace-tabs on; indent-width 4; */
