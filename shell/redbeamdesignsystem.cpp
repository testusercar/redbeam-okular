/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamdesignsystem.h"

#include "../redbeam/redbeamsettingsservice.h"
#include "redbeamicons.h"

#include <KLocalizedString>

#include <QCheckBox>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileInfo>
#include <QFormLayout>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPalette>
#include <QProgressBar>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{
struct RedbeamTheme
{
    bool dark = true;
    QColor chrome;
    QColor panel;
    QColor raised;
    QColor selected;
    QColor canvas;
    QColor divider;
    QColor text;
    QColor secondary;
    QColor tertiary;
};

class RedbeamThemeWatcher final : public QObject
{
public:
    explicit RedbeamThemeWatcher(QWidget *root)
        : QObject(root)
        , m_root(root)
    {
        if (qApp) qApp->installEventFilter(this);
    }

    ~RedbeamThemeWatcher() override
    {
        if (qApp) qApp->removeEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event && event->type() == QEvent::Show) {
            if (auto *menu = qobject_cast<QMenu *>(watched)) {
                static const QHash<QString, QString> menuIcons = {
                    {QStringLiteral("file_open"), QStringLiteral("folder-open")},
                    {QStringLiteral("file_save"), QStringLiteral("export")},
                    {QStringLiteral("file_save_as"), QStringLiteral("export")},
                    {QStringLiteral("file_export_as"), QStringLiteral("export")},
                    {QStringLiteral("file_close"), QStringLiteral("x")},
                    {QStringLiteral("edit_copy"), QStringLiteral("copy")},
                    {QStringLiteral("edit_find"), QStringLiteral("search")},
                    {QStringLiteral("edit_find_next"), QStringLiteral("arrow-down")},
                    {QStringLiteral("edit_find_prev"), QStringLiteral("arrow-up")},
                    {QStringLiteral("reload"), QStringLiteral("refresh")},
                    {QStringLiteral("redbeam_settings"), QStringLiteral("settings")},
                    {QStringLiteral("command_palette"), QStringLiteral("search")},
                    {QStringLiteral("file_redbeam_takeoff_export"), QStringLiteral("export")},
                };
                for (QAction *action : menu->actions()) {
                    const auto mapped = menuIcons.constFind(action->objectName());
                    action->setIcon(mapped == menuIcons.constEnd()
                                        ? QIcon()
                                        : RedbeamIcons::icon(*mapped, RedbeamIcons::Role::Default));
                }
            }
        }
        if (event && event->type() == QEvent::ApplicationPaletteChange && !m_refreshPending) {
            m_refreshPending = true;
            QTimer::singleShot(0, this, [this] {
                m_refreshPending = false;
                if (m_root) RedbeamDesign::apply(m_root);
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QWidget> m_root;
    bool m_refreshPending = false;
};

void ensureRedbeamSystemFonts()
{
    static const bool initialized = [] {
#ifdef Q_OS_WIN
        const QString windowsDirectory = qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows"));
        const QString fontsDirectory = windowsDirectory + QStringLiteral("/Fonts/");
        const QStringList candidates{fontsDirectory + QStringLiteral("SegUIVar.ttf"),
                                     fontsDirectory + QStringLiteral("segoeui.ttf"),
                                     fontsDirectory + QStringLiteral("segoeuib.ttf")};
        for (const QString &candidate : candidates) {
            if (QFileInfo::exists(candidate)) QFontDatabase::addApplicationFont(candidate);
        }
#endif
        return true;
    }();
    Q_UNUSED(initialized)
}

RedbeamTheme systemTheme()
{
    const QPalette systemPalette = qApp ? qApp->palette() : QPalette();
    auto *settings = RedbeamSettingsService::instance();
    const QString preference = settings->value(QStringLiteral("appearance.theme")).toString();
    const QString themeOverride = qEnvironmentVariable("REDBEAM_THEME_OVERRIDE").trimmed().toLower();
    const bool dark = themeOverride == QLatin1String("dark")
        || (themeOverride != QLatin1String("light")
            && (preference == QLatin1String("dark")
                || (preference == QLatin1String("system") && systemPalette.color(QPalette::Window).lightness() < 128)));
    if (dark) {
        const auto tokens = RedbeamDesign::semanticTokens(true);
        RedbeamTheme theme{true, tokens.chrome, tokens.panel, tokens.raised, tokens.selected,
                           tokens.canvas, tokens.subtleBorder, tokens.primaryText,
                           tokens.secondaryText, tokens.mutedText};
        if (settings->hasExplicitValue(QStringLiteral("appearance.applicationBackground"))) {
            const QColor custom(settings->value(QStringLiteral("appearance.applicationBackground")).toString());
            if (custom.isValid()) theme.chrome = custom;
        }
        return theme;
    }
    const auto tokens = RedbeamDesign::semanticTokens(false);
    RedbeamTheme theme{false, tokens.chrome, tokens.panel, tokens.raised, tokens.selected,
                       tokens.canvas, tokens.subtleBorder, tokens.primaryText,
                       tokens.secondaryText, tokens.mutedText};
    if (settings->hasExplicitValue(QStringLiteral("appearance.applicationBackground"))) {
        const QColor custom(settings->value(QStringLiteral("appearance.applicationBackground")).toString());
        if (custom.isValid()) theme.chrome = custom;
    }
    return theme;
}

QString lightThemeStyle(QString style)
{
    const QList<QPair<QString, QString>> replacements = {
        {QStringLiteral("#171717"), QStringLiteral("#f6f6f5")},
        {QStringLiteral("#161616"), QStringLiteral("#f6f6f5")},
        {QStringLiteral("#151515"), QStringLiteral("#f6f6f5")},
        {QStringLiteral("#101010"), QStringLiteral("#d9d9d7")},
        {QStringLiteral("#1b1b1d"), QStringLiteral("#fbfbfa")},
        {QStringLiteral("#1b1b1b"), QStringLiteral("#fbfbfa")},
        {QStringLiteral("#202020"), QStringLiteral("#f0f0ef")},
        {QStringLiteral("#222222"), QStringLiteral("#efefee")},
        {QStringLiteral("#232323"), QStringLiteral("#ececeb")},
        {QStringLiteral("#242426"), QStringLiteral("#efefee")},
        {QStringLiteral("#242424"), QStringLiteral("#dededc")},
        {QStringLiteral("#252525"), QStringLiteral("#dededc")},
        {QStringLiteral("#292929"), QStringLiteral("#e6e6e4")},
        {QStringLiteral("#2a2a2c"), QStringLiteral("#fbfbfa")},
        {QStringLiteral("#2a2a2a"), QStringLiteral("#e6e6e4")},
        {QStringLiteral("#2b2b2b"), QStringLiteral("#e6e6e4")},
        {QStringLiteral("#2c2c2e"), QStringLiteral("#e2e2e0")},
        {QStringLiteral("#2d2d2d"), QStringLiteral("#e6e6e4")},
        {QStringLiteral("#303032"), QStringLiteral("#dededc")},
        {QStringLiteral("#323232"), QStringLiteral("#dededc")},
        {QStringLiteral("#343436"), QStringLiteral("#dededc")},
        {QStringLiteral("#343434"), QStringLiteral("#d4d4d1")},
        {QStringLiteral("#353535"), QStringLiteral("#d8d8d5")},
        {QStringLiteral("#3a3a3c"), QStringLiteral("#d4d4d1")},
        {QStringLiteral("#3a3a3a"), QStringLiteral("#d1d1ce")},
        {QStringLiteral("#3b3b3d"), QStringLiteral("#d4d4d1")},
        {QStringLiteral("#414141"), QStringLiteral("#c8c8c5")},
        {QStringLiteral("#444446"), QStringLiteral("#c4c4c1")},
        {QStringLiteral("#444444"), QStringLiteral("#d0d0cd")},
        {QStringLiteral("#474747"), QStringLiteral("#bebebb")},
        {QStringLiteral("#505050"), QStringLiteral("#b5b5b2")},
        {QStringLiteral("#535355"), QStringLiteral("#b4b4b1")},
        {QStringLiteral("#575757"), QStringLiteral("#aaa9a6")},
        {QStringLiteral("#5a5a5a"), QStringLiteral("#92928f")},
        {QStringLiteral("#686868"), QStringLiteral("#aaa9a6")},
        {QStringLiteral("#6f6f6f"), QStringLiteral("#aaa9a6")},
        {QStringLiteral("#777777"), QStringLiteral("#898985")},
        {QStringLiteral("#808080"), QStringLiteral("#777773")},
        {QStringLiteral("#858585"), QStringLiteral("#898985")},
        {QStringLiteral("#919191"), QStringLiteral("#6f6f6b")},
        {QStringLiteral("#969696"), QStringLiteral("#6a6a66")},
        {QStringLiteral("#9a9a9a"), QStringLiteral("#60605e")},
        {QStringLiteral("#9b9b9b"), QStringLiteral("#666662")},
        {QStringLiteral("#a0a0a0"), QStringLiteral("#60605e")},
        {QStringLiteral("#a5a5a5"), QStringLiteral("#666662")},
        {QStringLiteral("#a8a8a8"), QStringLiteral("#60605e")},
        {QStringLiteral("#cfcfcf"), QStringLiteral("#40403d")},
        {QStringLiteral("#d0d0d0"), QStringLiteral("#40403d")},
        {QStringLiteral("#d7d7d7"), QStringLiteral("#30302e")},
        {QStringLiteral("#d8d8d8"), QStringLiteral("#30302e")},
        {QStringLiteral("#dedede"), QStringLiteral("#30302e")},
        {QStringLiteral("#e5e5e5"), QStringLiteral("#242422")},
        {QStringLiteral("#e6e6e6"), QStringLiteral("#242422")},
        {QStringLiteral("#e7e7e7"), QStringLiteral("#242422")},
        {QStringLiteral("#ececec"), QStringLiteral("#242422")},
        {QStringLiteral("#ededed"), QStringLiteral("#1f1f1f")},
        {QStringLiteral("#eeeeee"), QStringLiteral("#1f1f1f")},
        {QStringLiteral("#f0f0f0"), QStringLiteral("#1f1f1f")},
        {QStringLiteral("#f1f1f1"), QStringLiteral("#1f1f1f")},
        {QStringLiteral("#f2f2f2"), QStringLiteral("#1f1f1f")},
        {QStringLiteral("#f4f4f4"), QStringLiteral("#1f1f1f")},
        {QStringLiteral("#111111"), QStringLiteral("#fbfbfa")},
        {QStringLiteral("#f5f5f5"), QStringLiteral("#151515")},
        {QStringLiteral("#ffffff"), QStringLiteral("#111111")},
        {QStringLiteral("#050505"), QStringLiteral("#ffffff")},
    };
    for (const auto &replacement : replacements) {
        style.replace(replacement.first, replacement.second, Qt::CaseInsensitive);
    }
    return style;
}

QString oledDarkThemeStyle(QString style)
{
    const QList<QPair<QString, QString>> replacements = {
        {QStringLiteral("#171717"), QStringLiteral("#050505")},
        {QStringLiteral("#161616"), QStringLiteral("#050505")},
        {QStringLiteral("#151515"), QStringLiteral("#050505")},
        {QStringLiteral("#101010"), QStringLiteral("#000000")},
        {QStringLiteral("#1b1b1d"), QStringLiteral("#080808")},
        {QStringLiteral("#1b1b1b"), QStringLiteral("#080808")},
        {QStringLiteral("#202020"), QStringLiteral("#0d0d0d")},
        {QStringLiteral("#222222"), QStringLiteral("#101010")},
        {QStringLiteral("#232323"), QStringLiteral("#111111")},
        {QStringLiteral("#242426"), QStringLiteral("#121212")},
        {QStringLiteral("#242424"), QStringLiteral("#151515")},
        {QStringLiteral("#252525"), QStringLiteral("#161616")},
        {QStringLiteral("#292929"), QStringLiteral("#181818")},
        {QStringLiteral("#2a2a2c"), QStringLiteral("#191919")},
        {QStringLiteral("#2a2a2a"), QStringLiteral("#191919")},
        {QStringLiteral("#2b2b2b"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("#2c2c2e"), QStringLiteral("#1b1b1b")},
        {QStringLiteral("#2c2c2c"), QStringLiteral("#1b1b1b")},
    };
    for (const auto &replacement : replacements) {
        style.replace(replacement.first, replacement.second, Qt::CaseInsensitive);
    }
    return style;
}
}

namespace RedbeamDesign
{
SemanticTokens semanticTokens(bool dark)
{
    if (dark) {
        return {QColor(QStringLiteral("#000000")), QColor(QStringLiteral("#050505")),
                QColor(QStringLiteral("#080808")), QColor(QStringLiteral("#111111")),
                QColor(QStringLiteral("#181818")), QColor(QStringLiteral("#202020")),
                QColor(QStringLiteral("#2A2A2A")), QColor(QStringLiteral("#3A3A3A")),
                QColor(QStringLiteral("#F2F2F2")), QColor(QStringLiteral("#B8B8B8")),
                QColor(QStringLiteral("#8F8F8F")), QColor(QStringLiteral("#A8A8A8")),
                QColor(QStringLiteral("#666666")), QColor(QStringLiteral("#D8D8D8")),
                QColor(QStringLiteral("#FF4D55")), QColor(QStringLiteral("#FF6B6B"))};
    }
    return {QColor(QStringLiteral("#F5F5F4")), QColor(QStringLiteral("#FBFBFA")),
            QColor(QStringLiteral("#FFFFFF")), QColor(QStringLiteral("#F0F0EE")),
            QColor(QStringLiteral("#E8E8E5")), QColor(QStringLiteral("#DEDEDA")),
            QColor(QStringLiteral("#D0D0CC")), QColor(QStringLiteral("#B8B8B2")),
            QColor(QStringLiteral("#1F1F1F")), QColor(QStringLiteral("#555552")),
            QColor(QStringLiteral("#6A6A66")), QColor(QStringLiteral("#60605E")),
            QColor(QStringLiteral("#9A9A96")), QColor(QStringLiteral("#555552")),
            QColor(QStringLiteral("#FF4D55")), QColor(QStringLiteral("#D63842"))};
}

QString applicationStyleSheet()
{
    QString style = QStringLiteral(R"QSS(
        QWidget[redbeamWorkspace="true"] {
            font-family: "Segoe UI Variable", "Segoe UI";
            font-size: 13px;
            color: #eeeeee;
            background: #171717;
        }
        QMainWindow, QDialog { background: #171717; color: #eeeeee; }
        QMainWindow::separator {
            width: 1px;
            height: 1px;
            background: #242424;
        }
        QMainWindow::separator:hover { background: #3a3a3a; }
        QToolBar#redbeamTopBar, QDockWidget#redbeamLeftDock, QDockWidget#redbeamRightDock,
        QWidget#redbeamRightWorkspace {
            background: #171717;
            border: 0;
        }
        QToolBar#redbeamTopBar {
            spacing: 0;
            padding: 0;
            min-height: 44px;
            max-height: 44px;
            background: #171717;
            border-bottom: 1px solid #242424;
        }
        QWidget#redbeamTitleDragArea { background: transparent; }
        QToolButton#redbeamLogoButton {
            min-width: 44px;
            max-width: 44px;
            min-height: 44px;
            max-height: 44px;
            padding: 0;
            border: 0;
            border-right: 1px solid #242424;
            border-radius: 0;
            background: transparent;
            qproperty-iconSize: 20px 20px;
        }
        QToolButton#redbeamLogoButton:hover { background: #202020; }
        QToolButton#redbeamLogoButton::menu-indicator { image:none; width:0; height:0; }
        QToolButton#redbeamProjectSwitcher {
            min-height: 44px;
            max-height: 44px;
            border: 0;
            border-right: 1px solid #242424;
            border-radius: 0;
            padding: 0 30px 0 14px;
            font-size: 13px;
        }
        QToolButton#redbeamProjectSwitcher:hover { background: #222222; }
        QToolButton#redbeamProjectSwitcher::menu-indicator {
            image: url(:/redbeam/icons/lucide-line/chevron-down.svg);
            subcontrol-origin: padding;
            subcontrol-position: center right;
            right: 7px;
            width: 16px;
            height: 16px;
        }
        QTabWidget#redbeamDocumentTabs::pane { border: 0; top: 0; }
        QTabBar#redbeamTopDocumentTabs {
            background: transparent;
            border: 0;
        }
        QTabBar#redbeamTopDocumentTabs::tab {
            min-width: 168px;
            max-width: 240px;
            min-height: 44px;
            max-height: 44px;
            padding: 0 12px;
            margin: 0;
            border: 0;
            border-right: 1px solid #242424;
            border-radius: 0;
            color: #a0a0a0;
            background: transparent;
        }
        QTabBar#redbeamTopDocumentTabs::tab:hover {
            color: #e7e7e7;
            background: #202020;
        }
        QTabBar#redbeamTopDocumentTabs::tab:selected {
            color: #f5f5f5;
            background: #242424;
        }
        QTabBar#redbeamTopDocumentTabs::close-button { margin-left: 4px; }
        QTabBar#redbeamTopDocumentTabs > QToolButton {
            min-width:32px; max-width:32px; min-height:44px; max-height:44px;
            padding:0; border:0; border-radius:0; background:transparent;
        }
        QTabBar#redbeamTopDocumentTabs > QToolButton:hover { background:#181818; }
        QLabel#redbeamSettingsTitle { padding-left:14px; border-right:1px solid #2A2A2A; font-weight:600; }
        QAbstractButton#redbeamDocumentTabClose {
            border: 0;
            border-radius: 6px;
            padding: 0;
            background: transparent;
        }
        QAbstractButton#redbeamDocumentTabClose:hover { background: #3a3a3a; }
        QWidget#redbeamDocumentTabActions { background: transparent; border: 0; }
        QToolButton#redbeamDocumentTabClose,
        QToolButton#redbeamDocumentTabPopOut {
            min-width:24px; max-width:24px; min-height:24px; max-height:24px;
            padding:0; margin:0; border:0; border-radius:5px; background:transparent;
        }
        QToolButton#redbeamDocumentTabClose:hover,
        QToolButton#redbeamDocumentTabPopOut:hover { background:#3a3a3a; }
        QToolButton#redbeamCaptionMinimize,
        QToolButton#redbeamCaptionMaximize,
        QToolButton#redbeamCaptionClose {
            min-width: 46px;
            max-width: 46px;
            min-height: 44px;
            max-height: 44px;
            padding: 0;
            border: 0;
            border-radius: 0;
            background: transparent;
            qproperty-iconSize: 16px 16px;
        }
        QToolButton#redbeamCaptionMinimize:hover,
        QToolButton#redbeamCaptionMaximize:hover,
        QToolButton#redbeamCaptionMinimize[nativeHover="true"],
        QToolButton#redbeamCaptionMaximize[nativeHover="true"] { background: #2b2b2b; }
        QToolButton#redbeamCaptionMinimize:pressed,
        QToolButton#redbeamCaptionMaximize:pressed,
        QToolButton#redbeamCaptionMinimize[nativePressed="true"],
        QToolButton#redbeamCaptionMaximize[nativePressed="true"] { background: #353535; }
        QToolButton#redbeamCaptionClose:hover,
        QToolButton#redbeamCaptionClose[nativeHover="true"] { background: #c42b1c; }
        QToolButton#redbeamCaptionClose:pressed,
        QToolButton#redbeamCaptionClose[nativePressed="true"] { background: #a62518; }
        QTabBar#redbeamDocumentTabBar {
            background: #161616;
            border: 0;
            border-bottom: 1px solid #252525;
        }
        QTabBar#redbeamDocumentTabBar::tab {
            min-width: 132px;
            max-width: 248px;
            min-height: 27px;
            padding: 4px 13px;
            margin: 4px 2px 4px 2px;
            border: 0;
            border-radius: 8px;
            color: #9b9b9b;
            background: transparent;
        }
        QTabBar#redbeamDocumentTabBar::tab:hover {
            color: #e5e5e5;
            background: #232323;
        }
        QTabBar#redbeamDocumentTabBar::tab:selected {
            color: #f5f5f5;
            background: #292929;
        }
        QTabBar#redbeamDocumentTabBar::close-button {
            margin-left: 7px;
        }
        QDockWidget#redbeamLeftDock {
            background: #171717;
            border-right: 1px solid #242424;
        }
        QTabWidget#redbeamNavigationTabs::pane { border: 0; left: -1px; }
        QTabBar#redbeamNavigationRail {
            background: #171717;
            border: 0;
            border-right: 1px solid #242424;
            padding: 0;
        }
        QTabBar#redbeamNavigationRail::tab {
            min-width: 44px;
            max-width: 44px;
            min-height: 44px;
            max-height: 44px;
            padding: 0;
            margin: 0;
            border: 0;
            border-radius: 0;
            background: transparent;
        }
        QTabBar#redbeamNavigationRail::tab:hover { background: #232323; }
        QTabBar#redbeamNavigationRail::tab:selected {
            border-left: 2px solid #ff4d55;
            background: #2b2b2b;
        }
        QToolButton#redbeamSettingsRailButton {
            min-width: 44px; max-width: 44px; min-height: 44px; max-height: 44px;
            padding: 0; border: 0; border-radius: 0; background: #171717;
            qproperty-iconSize: 18px 18px;
        }
        QToolButton#redbeamSettingsRailButton:hover { background: #232323; }
        QWidget#redbeamPagesHeader,
        QWidget#redbeamSearchPanel,
        QWidget#redbeamOutlineContainer {
            background: #080808;
            border: 0;
        }
        QLabel#redbeamPagesTitle,
        QLabel#redbeamSearchTitle {
            color: #d7d7d7;
            font-size: 13px;
            font-weight: 600;
        }
        QToolButton#redbeamPagesThumbnailMode,
        QToolButton#redbeamPagesListMode {
            min-width: 30px; max-width: 30px;
            min-height: 30px; max-height: 30px;
            padding: 0;
            border: 0;
            border-radius: 5px;
            background: transparent;
        }
        QToolButton#redbeamPagesThumbnailMode:hover,
        QToolButton#redbeamPagesListMode:hover { background: #171717; }
        QToolButton#redbeamPagesThumbnailMode:checked,
        QToolButton#redbeamPagesListMode:checked { background: #202020; }
        QTabWidget#redbeamOutlineTabs::pane { border: 0; top: -1px; background:#080808; }
        QTabWidget#redbeamOutlineTabs QTabBar::tab {
            min-height: 30px;
            padding: 0 10px;
            margin: 0;
            border: 0;
            border-right: 1px solid #242424;
            border-bottom: 1px solid #242424;
            border-radius: 0;
            color: #898989;
            background: #080808;
        }
        QTabWidget#redbeamOutlineTabs QTabBar::tab:selected {
            color: #f1f1f1;
            background: #151515;
            border-bottom-color: #151515;
        }
        QListWidget#redbeamPdfSearchResults {
            background:#080808;
            border:0;
            padding:0;
            outline:0;
        }
        QListWidget#redbeamPdfSearchResults::item {
            min-height:54px;
            padding:5px 3px;
            border:0;
            border-bottom:1px solid #202020;
            border-radius:0;
            color:#b8b8b8;
            background:transparent;
        }
        QListWidget#redbeamPdfSearchResults::item:hover,
        QListWidget#redbeamPdfSearchResults::item:selected { background:#141414; color:#eeeeee; }
        QDockWidget#redbeamRightDock {
            background: #171717;
            border-left: 1px solid #242424;
        }
        QDockWidget#redbeamBottomDock,
        QWidget#redbeamScopeDockHost,
        QWidget#redbeamScopeDock,
        QWidget#redbeamScopeRow,
        QWidget#redbeamScopeRow {
            background: transparent;
            border: 0;
        }
        QWidget#redbeamFloatingScopeControls {
            background: transparent;
            border: 0;
        }
        QWidget#redbeamScopeSelectorRail,
        QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf,
        QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamDocumentControlRail {
            background: #242426;
            border: 1px solid #3b3b3d;
            border-radius: 9px;
        }
        QFrame#redbeamDocumentControlDivider { background: #444446; border: 0; }
        QSpinBox#redbeamBottomPageField {
            min-height: 30px; max-height: 30px; padding: 0 2px;
            border: 0; border-radius: 5px; background: transparent;
        }
        QSpinBox#redbeamBottomPageField::up-button,
        QSpinBox#redbeamBottomPageField::down-button { width: 0; border: 0; }
        QLabel#redbeamBottomPageCount, QLabel#redbeamBottomZoom,
        QToolButton#redbeamBottomScale { font-size: 12px; padding: 0 6px; }
        QDockWidget::title { height: 0px; padding: 0px; }
        QToolButton[redbeamButton="true"], QPushButton[redbeamButton="true"] {
            color: #dedede;
            border: 1px solid transparent;
            border-radius: 8px;
            padding: 0 9px;
            min-height: 32px;
            background: transparent;
        }
        QToolButton[redbeamButton="true"]:hover, QPushButton[redbeamButton="true"]:hover {
            color: #ffffff;
            background: #292929;
        }
        QToolButton[redbeamButton="true"]:pressed, QToolButton[redbeamButton="true"]:checked,
        QPushButton[redbeamButton="true"]:pressed {
            background: #323232;
        }
        QToolButton[redbeamButton="true"]:focus, QPushButton[redbeamButton="true"]:focus {
            border-color: #5a5a5a;
        }
        QToolButton[redbeamButton="true"]:disabled, QPushButton[redbeamButton="true"]:disabled {
            color: #686868;
        }
    )QSS")
        + QStringLiteral(R"QSS(
        QToolButton[iconOnly="true"] {
            min-width: 32px;
            max-width: 32px;
            min-height: 32px;
            max-height: 32px;
            padding: 0;
            qproperty-iconSize: 18px 18px;
        }
        QToolButton[redbeamPrimary="true"], QPushButton[redbeamPrimary="true"] {
            color: #111111;
            background: #f2f2f2;
            border: 0;
        }
        QToolButton[redbeamPrimary="true"]:hover, QPushButton[redbeamPrimary="true"]:hover {
            color: #050505;
            background: #ffffff;
        }
        QToolButton#redbeamSendButton {
            min-width: 32px;
            max-width: 32px;
            min-height: 32px;
            max-height: 32px;
            padding: 0;
            border-radius: 16px;
        }
        QToolButton[scopeChip="true"] {
            color: #cfcfcf;
            border: 0;
            border-radius: 8px;
            padding: 0 9px;
            min-height: 32px;
            max-height: 32px;
            background: transparent;
        }
        QToolButton[scopeChip="true"]:hover { background: #2c2c2e; }
        QToolButton[scopeChip="true"]:checked {
            color: #ffffff;
            border-color: #535355;
            background: #303032;
        }
        QToolButton[scopeChip="true"][activeToolScope="true"] {
            color: #ffffff;
            border: 0;
            border-radius: 8px;
            padding: 0 8px;
            min-height: 32px;
            max-height: 32px;
            background: transparent;
            font-weight: 600;
        }
        QToolButton[scopeChip="true"][activeToolScope="true"]:hover {
            background: #343436;
        }
        QToolButton#redbeamScopeOverflowButton {
            min-width: 36px;
            max-width: 54px;
            min-height: 32px;
            max-height: 32px;
            padding: 0 8px;
            border: 0;
            border-radius: 8px;
            background: transparent;
        }
        QLabel[secondary="true"] { color: #9a9a9a; }
        QLabel#redbeamBrandLabel {
            font-size: 8pt;
            font-weight: 600;
            letter-spacing: 0.8px;
            color: #777777;
        }
        QLabel#redbeamEmptyTitle {
            font-size: 19px;
            font-weight: 600;
        }
        QWidget#redbeamProjectEmptyState { background: #171717; }
        QWidget#redbeamWorkspaceCollectionPage { background: #171717; }
        QLineEdit, QSpinBox, QComboBox, QTextEdit {
            color: #eeeeee;
            border: 1px solid #343434;
            border-radius: 8px;
            padding: 0 8px;
            min-height: 32px;
            background: #222222;
            selection-background-color: #444444;
            selection-color: #ffffff;
        }
        QLineEdit:hover, QSpinBox:hover, QComboBox:hover, QTextEdit:hover {
            border-color: #414141;
        }
        QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QTextEdit:focus {
            border-color: #5a5a5a;
        }
        QSpinBox#redbeamPageField {
            background: #222222;
            border: 1px solid transparent;
            border-radius: 8px;
            padding: 0 8px;
        }
        QSpinBox#redbeamPageField::up-button,
        QSpinBox#redbeamPageField::down-button {
            width: 0;
            border: 0;
        }
        QToolButton[workspaceIdentity="true"] {
            color: #f1f1f1;
            font-weight: 600;
            min-height: 38px;
            padding-left: 8px;
            padding-right: 10px;
        }
        QWidget#redbeamProjectFiles {
            background: #171717;
        }
        QLabel#redbeamProjectFilesTitle {
            color: #f0f0f0;
            font-size: 14px;
            font-weight: 600;
        }
        QLineEdit#redbeamProjectSearch {
            border: 0;
            min-height: 36px;
            max-height: 36px;
            border-radius: 10px;
            background: #202020;
            padding: 0 10px;
        }
        QTreeView#redbeamProjectTree {
            background: #171717;
            border: 0;
            padding: 0;
            outline: 0;
        }
        QTreeView#redbeamProjectTree::item {
            min-height: 24px;
            padding: 0 3px;
            border-radius: 3px;
        }
        QTreeView#redbeamProjectTree::item:hover { background: #232323; }
        QTreeView#redbeamProjectTree::item:selected {
            color: #f4f4f4;
            background: #2a2a2a;
        }
        QTreeView#redbeamProjectTree::branch { background: transparent; image: none; }
        QTreeView#redbeamProjectTree::branch:closed:has-children {
            image: none;
        }
        QTreeView#redbeamProjectTree::branch:open:has-children {
            image: none;
        }
        QLabel#redbeamProjectFileStatus {
            color: #777777;
            font-size: 11px;
            padding: 2px 2px 0 2px;
        }
        QTabWidget#redbeamRightTabs::pane { border: 0; margin-top: 0; }
        QTabWidget#redbeamRightTabs > QTabBar {
            background: #171717;
        }
        QTabWidget#redbeamRightTabs > QTabBar::tab {
            color: #969696;
            border: 0;
            border-bottom: 2px solid transparent;
            border-radius: 0;
            min-height: 40px;
            max-height: 40px;
            padding: 0 10px;
            margin: 0 1px;
            background: transparent;
        }
        QTabWidget#redbeamRightTabs > QTabBar::tab:hover { color: #d7d7d7; }
        QTabWidget#redbeamRightTabs > QTabBar::tab:selected {
            color: #f2f2f2;
            border-bottom-color: #d8d8d8;
            background: transparent;
        }
        QWidget#redbeamRightHeaderActions {
            background: #171717;
            border: 0;
        }
        QLabel[sectionTitle="true"] {
            color: #f0f0f0;
            font-size: 14px;
            font-weight: 600;
        }
        QWidget#redbeamChatHeader {
            background: #1b1b1d;
            border-bottom: 1px solid #292929;
        }
        QComboBox#redbeamChatSelector {
            border: 0;
            padding: 5px 7px;
            font-weight: 600;
            background: transparent;
        }
        QLabel#redbeamProviderStatus {
            color: #919191;
            font-size: 8.5pt;
            padding-left: 2px;
        }
        QListWidget#redbeamChatTimeline {
            border: 0;
            background: #171717;
            padding: 8px 4px 12px 4px;
        }
        QListWidget#redbeamChatTimeline::item,
        QListWidget#redbeamChatTimeline::item:hover,
        QListWidget#redbeamChatTimeline::item:selected {
            border: 0;
            border-radius: 0;
            padding: 0;
            background: transparent;
        }
        QFrame#redbeamChatCard {
            border: 0;
            border-radius: 0;
            background: transparent;
        }
        QFrame#redbeamChatCard[chatRole="user"] {
            border-radius: 16px;
            background: #2d2d2d;
        }
        QFrame#redbeamChatCard[chatRole="tool"] {
            color: #9b9b9b;
            background: transparent;
        }
        QFrame#redbeamChatCard[chatRole="progress"] {
            color: #a5a5a5;
            background: transparent;
        }
        QFrame#redbeamChatCard[chatRole="error"] {
            border: 0;
            border-radius: 0;
            background: transparent;
        }
        QFrame#redbeamChatCard[chatRole="error"] QLabel[chatBody="true"] {
            color: #e5b1b1;
        }
        QLabel[chatTitle="true"] {
            color: #a8a8a8;
            font-size: 12px;
            font-weight: 600;
        }
        QLabel[chatBody="true"] {
            color: #ededed;
            font-size: 13px;
        }
        QFrame#redbeamChatCard[chatRole="tool"] QLabel[chatBody="true"],
        QFrame#redbeamChatCard[chatRole="progress"] QLabel[chatBody="true"] {
            color: #a5a5a5;
            font-size: 12px;
        }
        QLabel[chatMeta="true"] {
            color: #808080;
            font-size: 11px;
        }
        QFrame#redbeamChatComposer {
            border: 1px solid #3a3a3c;
            border-radius: 16px;
            background: #2a2a2c;
        }
        QTextEdit#redbeamChatInput {
            border: 0;
            padding: 4px 3px;
            background: transparent;
        }
    )QSS")
        + QStringLiteral(R"QSS(
        QTabBar::tab {
            border: 1px solid transparent;
            border-radius: 8px;
            padding: 6px 8px;
            margin: 0 1px;
            color: #d7d7d7;
        }
        QTabBar::tab:selected {
            color: #ffffff;
            background: #292929;
            border-color: transparent;
        }
        QListWidget, QTreeWidget, QTreeView, QTableWidget {
            border: 0;
            color: #d8d8d8;
            background: #171717;
            alternate-background-color: #171717;
            outline: 0;
        }
        QListWidget::item, QTreeWidget::item, QTreeView::item {
            min-height: 26px;
            padding: 2px 5px;
            border-radius: 6px;
        }
        QListWidget::item:hover, QTreeWidget::item:hover, QTreeView::item:hover { background: #232323; }
        QListWidget::item:selected, QTreeWidget::item:selected, QTreeView::item:selected {
            color: #ffffff;
            background: #2d2d2d;
        }
        QLabel#redbeamScopeLabel {
            color: #9a9a9a;
            font-size: 9pt;
            font-weight: 600;
        }
        QWidget#redbeamActiveScopeTools,
        QWidget#redbeamScopeActions {
            background: transparent;
            border: 0;
        }
        QFrame#redbeamToolDivider {
            background: #444446;
            border: 0;
        }
        QWidget#redbeamToolShelf {
            background: transparent;
            border: 0;
            padding: 0;
        }
        QToolButton[scopeTool="true"] {
            min-width: 34px;
            max-width: 34px;
            min-height: 34px;
            max-height: 34px;
            padding: 0;
            border-radius: 8px;
            background: transparent;
            qproperty-iconSize: 18px 18px;
        }
        QToolButton[scopeTool="true"]:hover { background: #343436; }
        QToolButton[scopeTool="true"]:checked { background: #414143; }
        QToolButton[scopeTool="true"]:disabled { color: #5e5e60; }
        QWidget#redbeamScopeWorkbench {
            background: #171717;
            border-top: 1px solid #242424;
        }
        QWidget#redbeamScopePage,
        QWidget#redbeamScopeSpecificationPanel { background: #171717; }
        QWidget#redbeamScopeBom {
            border-left: 1px solid #252525;
            background: #171717;
        }
        QScrollArea#redbeamScopeSpecificationScroll {
            border: 0;
            background: #171717;
        }
        QWidget#redbeamScopeMarkups {
            border-left: 1px solid #252525;
            background: #171717;
        }
        QTreeWidget#redbeamScopeMarkupTable QHeaderView::section {
            background: #171717;
            color: #8f8f8f;
            border: 0;
            border-bottom: 1px solid #2c2c2c;
            padding: 4px 6px;
            font-size: 9pt;
        }
        QTableWidget#redbeamScopeQuantityTable {
            background: #171717;
            gridline-color: #2b2b2b;
        }
        QTableWidget#redbeamScopeQuantityTable QHeaderView::section,
        QTableWidget QHeaderView::section {
            color: #9b9b9b;
            background: #171717;
            border: 0;
            border-bottom: 1px solid #2d2d2d;
            padding: 3px 6px;
            font-size: 9pt;
        }
        QLabel#interpretedUnitLabel {
            color: #999999;
            font-size: 9pt;
            font-weight: 600;
            padding-left: 3px;
        }
        QCheckBox { spacing: 6px; }
        QCheckBox::indicator {
            width: 15px;
            height: 15px;
            border: 1px solid #4a4a4a;
            border-radius: 4px;
            background: #222222;
        }
        QCheckBox::indicator:hover { border-color: #666666; }
        QCheckBox::indicator:checked {
            border-color: #eeeeee;
            background: #eeeeee;
            image: url(:/redbeam/icons/lucide-line/check.svg);
        }
        QSlider::groove:horizontal {
            height: 4px;
            border-radius: 2px;
            background: #353535;
        }
        QSlider::handle:horizontal {
            width: 14px;
            height: 14px;
            margin: -5px 0;
            border: 2px solid #191919;
            border-radius: 7px;
            background: #eeeeee;
        }
        QToolButton[redbeamDanger="true"] { color: #e58b8b; }
        QToolButton[redbeamDanger="true"]:hover { background: #382424; }
        QSplitter::handle { background: #2b2b2b; width: 1px; height: 1px; }
        QFrame[redbeamCard="true"] {
            border: 1px solid #303030;
            border-radius: 10px;
            background: #202020;
        }
        QGroupBox {
            color: #bdbdbd;
            border: 1px solid #303030;
            border-radius: 10px;
            margin-top: 12px;
            padding-top: 8px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 10px;
            padding: 0 4px;
        }
        QMenu {
            color: #ececec;
            background: #242424;
            border: 1px solid #363636;
            border-radius: 6px;
            padding: 2px;
        }
        QMenu::item {
            padding: 3px 18px 3px 6px;
            border-radius: 3px;
        }
        QMenu::item:selected { background: #353535; }
        QMenu::separator { height: 1px; background: #383838; margin: 2px 4px; }
        QToolTip {
            color: #f1f1f1;
            background: #292929;
            border: 1px solid #3b3b3b;
            border-radius: 6px;
            padding: 5px 7px;
        }
        QFrame#okularCommandPalette {
            background: #181818;
            border: 1px solid #444444;
            border-radius: 12px;
        }
        QLineEdit#redbeamCommandPaletteSearch {
            min-height: 44px;
            max-height: 44px;
            border: 0;
            border-radius: 0;
            background: transparent;
            padding: 0 6px;
            font-size: 12pt;
        }
        QListWidget#redbeamCommandPaletteResults {
            border: 0;
            border-radius: 0;
            background: transparent;
            padding: 0;
            outline: 0;
        }
        QListWidget#redbeamCommandPaletteResults::item {
            padding: 0;
            border: 0;
            background: transparent;
        }
        QListWidget#redbeamCommandPaletteResults::item:hover,
        QListWidget#redbeamCommandPaletteResults::item:selected { background: transparent; }
        QWidget#redbeamSettingsPage { background: #171717; }
        QWidget#redbeamSettingsSidebar {
            background: #1b1b1b;
            border-right: 1px solid #2c2c2c;
        }
        QWidget#redbeamSettingsContent,
        QWidget[objectName^="redbeamSettingsCanvas_"] { background: #171717; }
        QLineEdit#redbeamSettingsSearch {
            min-height: 32px;
            border-radius: 8px;
            padding: 0 10px;
            background: #232323;
            border: 1px solid #343434;
        }
        QListWidget#redbeamSettingsCategories {
            background: transparent;
            border: 0;
            outline: 0;
        }
        QListWidget#redbeamSettingsCategories::item {
            min-height: 34px;
            padding: 0 9px;
            border-radius: 7px;
        }
        QListWidget#redbeamSettingsCategories::item:selected { background: #202020; }
        QLabel#redbeamSettingsHeading { color: #f0f0f0; font-size: 20pt; font-weight: 600; padding-bottom: 18px; }
        QLabel#redbeamSettingsSection { color: #8f8f8f; font-size: 10pt; font-weight: 600; }
        QFrame[settingRow="true"], QFrame[settingsPanel="true"] {
            background: #232323;
            border: 1px solid #343434;
            border-radius: 11px;
        }
        QFrame[settingRow="true"][searchHighlight="true"] { border: 2px solid #7aa2f7; background: #292929; }
        QLabel#redbeamSettingTitle { color: #dfdfdf; font-weight: 600; }
        QLabel#redbeamSettingDescription { color: #9d9d9d; }
        QLabel#error, QLabel[error="true"] { color: #ff8f8f; }
        QCheckBox#redbeamSettingControl { min-width: 42px; }
        QTreeWidget#redbeamShortcutTable { min-height: 300px; }
        QScrollBar:vertical {
            background: transparent;
            width: 10px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: #474747;
            min-height: 32px;
            border-radius: 4px;
        }
        QScrollBar::handle:vertical:hover { background: #5a5a5a; }
        QScrollBar:horizontal {
            background: transparent;
            height: 10px;
            margin: 2px;
        }
        QScrollBar::handle:horizontal {
            background: #474747;
            min-width: 32px;
            border-radius: 4px;
        }
        QScrollBar::handle:horizontal:hover { background: #5a5a5a; }
        QScrollBar::add-line, QScrollBar::sub-line,
        QScrollBar::add-page, QScrollBar::sub-page {
            width: 0;
            height: 0;
            background: transparent;
        }
    )QSS")
        + QStringLiteral(R"QSS(
        QWidget#redbeamEstimates,
        QWidget#redbeamEstimateListPage,
        QWidget#redbeamEstimateOverviewPage,
        QWidget#redbeamEstimateScopePage,
        QWidget#redbeamEstimateEmptyState {
            background: #171717;
            border: 0;
        }
        QLabel[estimateSectionTitle="true"] {
            color: #858585;
            font-size: 13px;
            font-weight: 600;
            padding: 3px 2px 1px 2px;
        }
        QLabel[estimatePageTitle="true"] {
            color: #f0f0f0;
            font-size: 14px;
            font-weight: 600;
        }
        QLabel#redbeamEstimateEmptyTitle {
            color: #ededed;
            font-size: 16px;
            font-weight: 600;
        }
        QToolButton#redbeamEstimateBack,
        QToolButton#redbeamEstimateScopeBack {
            min-width: 28px;
            max-width: 28px;
            min-height: 28px;
            max-height: 28px;
            padding: 0;
            border-radius: 7px;
            font-size: 22px;
            font-weight: 400;
        }
        QListWidget#redbeamEstimateList,
        QListWidget#redbeamEstimatePinnedFiles,
        QListWidget#redbeamEstimateScopeList,
        QListWidget#redbeamScopeSpecificationsList,
        QListWidget#redbeamScopeQuantitiesList,
        QListWidget#redbeamScopeMarkupsList {
            border: 0;
            padding: 0;
            background: transparent;
            outline: 0;
        }
        QListWidget#redbeamEstimateList::item,
        QListWidget#redbeamEstimatePinnedFiles::item,
        QListWidget#redbeamEstimateScopeList::item,
        QListWidget#redbeamScopeSpecificationsList::item,
        QListWidget#redbeamScopeQuantitiesList::item,
        QListWidget#redbeamScopeMarkupsList::item {
            border: 0;
            border-radius: 6px;
            padding: 3px 6px;
            background: transparent;
        }
        QListWidget#redbeamEstimateScopeList::item { padding: 0; border-radius: 0; }
        QListWidget#redbeamEstimateList::item:hover,
        QListWidget#redbeamEstimatePinnedFiles::item:hover,
        QListWidget#redbeamEstimateScopeList::item:hover,
        QListWidget#redbeamScopeSpecificationsList::item:hover,
        QListWidget#redbeamScopeQuantitiesList::item:hover,
        QListWidget#redbeamScopeMarkupsList::item:hover {
            background: #232323;
        }
        QListWidget#redbeamEstimateList::item:selected,
        QListWidget#redbeamEstimateScopeList::item:selected {
            color: #f4f4f4;
            background: #2a2a2a;
        }
        QScrollArea#redbeamEstimateScopeScroll,
        QWidget#redbeamEstimateScopeBody,
        QScrollArea#redbeamEstimateScopeScroll > QWidget > QWidget {
            background: #171717;
            border: 0;
        }
        QFrame#redbeamScopeDefinitionSection,
        QFrame#redbeamScopeQuantitySection,
        QFrame#redbeamScopeMarkupSection,
        QFrame#redbeamScopeOutputSection {
            background: #111111;
            border: 1px solid #2a2a2a;
            border-radius: 7px;
        }
        QListWidget#redbeamScopeSpecificationsList::item,
        QListWidget#redbeamScopeQuantitiesList::item,
        QListWidget#redbeamScopeMarkupsList::item,
        QListWidget#redbeamScopeOutputsList::item {
            min-height: 35px;
            padding: 0;
            border: 0;
            border-top: 1px solid #252525;
            border-radius: 0;
            background: transparent;
        }
        QWidget#redbeamKeyValueRow { background: transparent; border: 0; }
        QWidget#redbeamScopeDefinitionEditor {
            background: transparent;
            border: 0;
        }
        QFrame[scopeDefinitionRow="true"] {
            min-height: 40px;
            max-height: 40px;
            border: 0;
            border-top: 1px solid palette(mid);
            border-radius: 0;
        }
        QLabel[scopeDefinitionLabel="true"] {
            font-size: 12px;
            font-weight: 400;
        }
        QLineEdit[scopeDefinitionControl="true"],
        QDoubleSpinBox[scopeDefinitionControl="true"],
        QComboBox[scopeDefinitionControl="true"] {
            min-height: 27px;
            max-height: 27px;
            border-radius: 3px;
            padding: 0 7px;
        }
        QLabel#redbeamScopeDefinitionState {
            min-height: 20px;
            padding: 0 7px;
            border: 1px solid palette(mid);
            border-radius: 3px;
            font-size: 9px;
            font-weight: 600;
            text-transform: uppercase;
        }
        QLabel#redbeamScopeDefinitionState[saveError="true"] {
            color: #FF6B6B;
            border-color: #FF6B6B;
        }
        QLabel#redbeamScopeFixedUnit {
            min-height: 27px;
            max-height: 27px;
            border: 1px solid palette(mid);
            border-radius: 3px;
        }
        QComboBox#redbeamScopeMarkupGrouping {
            min-height: 28px;
            max-height: 28px;
            padding: 0 22px 0 8px;
            border: 1px solid #323232;
            border-radius: 6px;
            background: #1b1b1b;
        }
    )QSS");
    const RedbeamTheme theme = systemTheme();
    style = theme.dark ? oledDarkThemeStyle(style) : lightThemeStyle(style);
    style += theme.dark ? QStringLiteral(R"QSS(
        QWidget[redbeamWorkspace="true"], QMainWindow, QDialog { color:#F2F2F2; background:#050505; }
        QToolBar#redbeamTopBar { background:#050505; border-bottom:1px solid #2A2A2A; }
        QDockWidget#redbeamLeftDock, QDockWidget#redbeamRightDock, QWidget#redbeamRightWorkspace { background:#080808; }
        QToolButton#redbeamLogoButton, QToolButton#redbeamProjectSwitcher { border-right:1px solid #2A2A2A; }
        QTabBar#redbeamTopDocumentTabs::tab { color:#B8B8B8; background:transparent; border-right:1px solid #2A2A2A; }
        QTabBar#redbeamTopDocumentTabs::tab:hover { color:#F2F2F2; background:#151515; }
        QTabBar#redbeamTopDocumentTabs::tab:selected { color:#F2F2F2; background:#202020; }
        QTabBar#redbeamNavigationRail { background:#050505; border-right:1px solid #2A2A2A; }
        QTabBar#redbeamNavigationRail::tab:selected { border:0; background:#202020; }
        QTabBar#redbeamNavigationRail::tab:hover, QToolButton#redbeamSettingsRailButton:hover { background:#181818; }
        QToolButton#redbeamSettingsRailButton { background:#050505; }
        QTreeView#redbeamProjectTree { background:#080808; color:#B8B8B8; }
        QTreeView#redbeamProjectTree::item { min-height:22px; padding:0 2px; }
        QTreeView#redbeamProjectTree::item:hover { background:#181818; }
        QTreeView#redbeamProjectTree::item:selected { color:#F2F2F2; background:#202020; }
        QTreeView#redbeamProjectTree::item:focus { border:1px solid #D8D8D8; }
        QLabel#redbeamProjectFileStatus { color:#8F8F8F; }
        QTabWidget#redbeamRightTabs > QTabBar::tab { color:#8F8F8F; }
        QTabWidget#redbeamRightTabs > QTabBar::tab:hover { color:#B8B8B8; }
        QTabWidget#redbeamRightTabs > QTabBar::tab:selected { color:#F2F2F2; border-bottom-color:#D8D8D8; }
        QToolButton[redbeamButton="true"]:focus, QPushButton[redbeamButton="true"]:focus,
        QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QTextEdit:focus { border-color:#D8D8D8; }
        QToolButton[redbeamButton="true"]:disabled, QPushButton[redbeamButton="true"]:disabled { color:#666666; }
        QScrollBar:vertical { width:8px; background:transparent; margin:1px; }
        QScrollBar:horizontal { height:8px; background:transparent; margin:1px; }
        QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background:#3A3A3A; border-radius:3px; min-height:32px; min-width:32px; }
        QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background:#565656; }
        QMenu { color:#F2F2F2; background:#111111; border:1px solid #3A3A3A; border-radius:6px; padding:2px; }
        QMenu::item { min-height:20px; padding:3px 20px 3px 8px; border-radius:3px; }
        QMenu::item:selected { background:#202020; }
        QMenu::item:disabled { color:#666666; }
        QMenu::separator { height:1px; background:#2A2A2A; margin:2px 5px; }
        QToolButton#okularMenuSectionTitle { color:#8F8F8F; background:transparent; border:0; min-height:24px; padding:0 7px; text-align:left; }
        QFrame#okularCommandPalette { background:#111111; border:1px solid #3A3A3A; border-radius:10px; }
        QLineEdit#redbeamCommandPaletteSearch { color:#F2F2F2; background:#080808; border:1px solid #3A3A3A; }
        QLineEdit#redbeamCommandPaletteSearch:focus { border-color:#D8D8D8; }
        QFrame#redbeamScopeDefinitionSection, QFrame#redbeamScopeQuantitySection,
        QFrame#redbeamScopeMarkupSection, QFrame#redbeamScopeOutputSection {
            background:#080808; border:0; border-top:1px solid #2A2A2A; border-radius:0;
        }
        QFrame[scopeDefinitionRow="true"] { background:#080808; border-top-color:#2A2A2A; }
        QLabel[scopeDefinitionLabel="true"] { color:#B8B8B8; }
        QLineEdit[scopeDefinitionControl="true"], QDoubleSpinBox[scopeDefinitionControl="true"], QComboBox[scopeDefinitionControl="true"] {
            color:#F2F2F2; background:#111111; border:1px solid #3A3A3A;
        }
        QLineEdit[scopeDefinitionControl="true"]:hover, QDoubleSpinBox[scopeDefinitionControl="true"]:hover, QComboBox[scopeDefinitionControl="true"]:hover {
            border-color:#565656;
        }
        QLineEdit[scopeDefinitionControl="true"]:focus, QDoubleSpinBox[scopeDefinitionControl="true"]:focus, QComboBox[scopeDefinitionControl="true"]:focus {
            border-color:#D8D8D8;
        }
        QLabel#redbeamScopeDefinitionState { color:#B8B8B8; background:#111111; border-color:#3A3A3A; }
        QLabel#redbeamScopeFixedUnit { color:#B8B8B8; background:#111111; border-color:#3A3A3A; }
        QWidget#redbeamScopeSelectorRail, QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf, QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamScopeActions,
        QWidget#redbeamDocumentControlRail, QWidget#redbeamScaleControlRail,
        QWidget#redbeamZoomControlRail {
            background:#111111; border:1px solid #3A3A3A; border-radius:8px;
        }
        QWidget#redbeamScaleControlRail QToolButton { background:transparent; border:0; border-radius:7px; }
        QWidget#redbeamScaleControlRail QToolButton:hover { background:#181818; }
        QFrame#redbeamRailDivider { background:#3A3A3A; border:0; }
        QLabel#redbeamBottomPageCount, QLabel#redbeamBottomZoom,
        QToolButton#redbeamBottomScale { color:#B8B8B8; }
        QFrame#redbeamEstimateScopeIdentity { background:#111111; border:1px solid #2A2A2A; border-radius:0; }
        QFrame#redbeamEstimateCreateEditor, QFrame#redbeamScopeCreateEditor {
            background:#111111; border:0; border-top:1px solid #2A2A2A; border-bottom:1px solid #2A2A2A; border-radius:0;
        }
        QLineEdit#redbeamEstimateCreateName, QLineEdit#redbeamScopeCreateName,
        QComboBox#redbeamScopeCreateType, QComboBox#redbeamScopeCreateColor {
            color:#F2F2F2; background:#050505; border:1px solid #3A3A3A; border-radius:4px; min-height:32px;
        }
        QLineEdit#redbeamEstimateCreateName:focus, QLineEdit#redbeamScopeCreateName:focus,
        QComboBox#redbeamScopeCreateType:focus, QComboBox#redbeamScopeCreateColor:focus { border-color:#D8D8D8; }
        QLabel#redbeamScopeCreateHelp { color:#8F8F8F; font-size:10px; }
        QToolButton#redbeamEstimateCreateAccept, QToolButton#redbeamEstimateCreateCancel,
        QToolButton#redbeamScopeCreateAccept, QToolButton#redbeamScopeCreateCancel {
            min-width:32px; max-width:32px; min-height:32px; max-height:32px; padding:0; border-radius:4px;
        }
        QToolButton[redbeamAutomationHovered="true"], QPushButton[redbeamAutomationHovered="true"] { background:#181818; }
        QTreeView::item[redbeamAutomationHovered="true"], QListView::item[redbeamAutomationHovered="true"] { background:#181818; }
        QToolButton[objectName^="redbeamRestoreCategory_"] { border:1px solid #3A3A3A; background:transparent; }
        QToolButton[objectName^="redbeamRestoreCategory_"]:hover { background:#181818; }
        QWidget#redbeamSettingControlColumn { background:transparent; border:0; }
        QListWidget#redbeamScopeSpecificationsList::item,
        QListWidget#redbeamScopeQuantitiesList::item,
        QListWidget#redbeamScopeMarkupsList::item,
        QListWidget#redbeamScopeOutputsList::item { min-height:31px; }
        QFrame[settingRow="true"], QFrame[settingsPanel="true"] { background:#111111; border:1px solid #2A2A2A; }
        QLabel#redbeamSettingDescription { color:#8F8F8F; }
        QWidget#redbeamLaunchHub, QWidget#redbeamLaunchContent { background:#080808; color:#F2F2F2; }
        QWidget#redbeamLaunchTitleBar { background:#050505; }
        QFrame#redbeamLaunchDivider { background:#2A2A2A; border:0; }
        QLabel#redbeamLaunchBrand { color:#F2F2F2; font-size:12px; font-weight:600; }
        QLabel#redbeamLaunchHeading { color:#F2F2F2; font-size:28px; font-weight:600; }
        QLabel#redbeamLaunchIntro { color:#B8B8B8; font-size:12px; }
        QLabel#redbeamLaunchSectionLabel { color:#8F8F8F; font-size:10px; font-weight:600; }
        QLabel#redbeamLaunchSectionMeta, QLabel#redbeamLaunchEmpty,
        QLabel#redbeamLaunchProjectPath, QLabel#redbeamLaunchRestoreHelp { color:#8F8F8F; font-size:10px; }
        QLabel#redbeamLaunchProjectTitle, QLabel#redbeamLaunchRestoreTitle { color:#F2F2F2; font-size:12px; font-weight:600; }
        QLabel#redbeamLaunchProjectIcon { background:#111111; border-radius:6px; }
        QListWidget#redbeamLaunchPinnedList, QListWidget#redbeamLaunchRecentList {
            color:#F2F2F2; background:#080808; border:0; outline:0; padding:0;
        }
        QListWidget#redbeamLaunchPinnedList::item, QListWidget#redbeamLaunchRecentList::item {
            padding:0; margin:0; border:0; border-bottom:1px solid #2A2A2A; background:transparent;
        }
        QWidget#redbeamLaunchProjectRow { background:transparent; border:0; }
        QWidget#redbeamLaunchProjectRow:hover, QWidget#redbeamLaunchProjectRow:focus { background:#181818; }
        QLineEdit#redbeamLaunchSearch { color:#F2F2F2; background:#050505; border:1px solid #3A3A3A; border-radius:6px; }
        QLineEdit#redbeamLaunchSearch:focus { border-color:#D8D8D8; }
        QToolButton#redbeamLaunchOpenProject { min-height:38px; padding:0 16px; border-radius:6px; }
        QToolButton#redbeamLaunchMinimize, QToolButton#redbeamLaunchClose {
            min-width:36px; max-width:36px; min-height:32px; max-height:32px; padding:0; border-radius:5px;
        }
        QToolButton#redbeamLaunchClose:hover { background:#C42B1C; }
        QToolButton#redbeamLaunchViewAll, QToolButton#redbeamLaunchSettings { color:#B8B8B8; }
        QFrame#redbeamLaunchRestorePanel { background:#050505; border-top:1px solid #2A2A2A; }
    )QSS") : QStringLiteral(R"QSS(
        QWidget[redbeamWorkspace="true"], QMainWindow, QDialog { color:#1F1F1F; background:#FBFBFA; }
        QToolBar#redbeamTopBar { background:#FBFBFA; border-bottom:1px solid #D0D0CC; }
        QTabBar#redbeamTopDocumentTabs::tab { color:#555552; background:transparent; border-right:1px solid #D0D0CC; }
        QTabBar#redbeamTopDocumentTabs::tab:hover { color:#1F1F1F; background:#E8E8E5; }
        QTabBar#redbeamTopDocumentTabs::tab:selected { color:#1F1F1F; background:#DEDEDA; }
        QTabBar#redbeamNavigationRail::tab:selected { border:0; background:#DEDEDA; }
        QTreeView#redbeamProjectTree::item:hover { background:#E8E8E5; }
        QTreeView#redbeamProjectTree::item:selected { color:#1F1F1F; background:#DEDEDA; }
        QMenu { color:#1F1F1F; background:#FFFFFF; border:1px solid #D0D0CC; border-radius:6px; padding:2px; }
        QMenu::item { min-height:20px; padding:3px 20px 3px 8px; border-radius:3px; }
        QMenu::item:selected { background:#DEDEDA; }
        QMenu::item:disabled { color:#9A9A96; }
        QToolButton#okularMenuSectionTitle { color:#6A6A66; background:transparent; border:0; min-height:24px; padding:0 7px; text-align:left; }
        QWidget#redbeamScopeSelectorRail, QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf, QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamScopeActions,
        QWidget#redbeamDocumentControlRail, QWidget#redbeamScaleControlRail,
        QWidget#redbeamZoomControlRail { background:#FFFFFF; border:1px solid #D0D0CC; border-radius:8px; }
        QWidget#redbeamScaleControlRail QToolButton:hover { background:#E8E8E5; }
        QFrame#redbeamEstimateScopeIdentity { background:#FFFFFF; border:1px solid #D0D0CC; border-radius:0; }
        QFrame#redbeamEstimateCreateEditor, QFrame#redbeamScopeCreateEditor { background:#F0F0EE; border-color:#D0D0CC; }
        QLineEdit#redbeamEstimateCreateName, QLineEdit#redbeamScopeCreateName,
        QComboBox#redbeamScopeCreateType, QComboBox#redbeamScopeCreateColor {
            color:#1F1F1F; background:#FFFFFF; border:1px solid #D0D0CC;
        }
        QLabel#redbeamScopeCreateHelp { color:#6A6A66; }
        QWidget#redbeamLaunchHub, QWidget#redbeamLaunchContent { background:#FFFFFF; color:#1F1F1F; }
        QWidget#redbeamLaunchTitleBar, QFrame#redbeamLaunchRestorePanel { background:#FBFBFA; }
        QFrame#redbeamLaunchDivider, QFrame#redbeamLaunchRestorePanel { border-color:#D0D0CC; }
        QLabel#redbeamLaunchBrand, QLabel#redbeamLaunchHeading,
        QLabel#redbeamLaunchProjectTitle, QLabel#redbeamLaunchRestoreTitle { color:#1F1F1F; }
        QLabel#redbeamLaunchIntro, QLabel#redbeamLaunchSectionLabel, QLabel#redbeamLaunchSectionMeta,
        QLabel#redbeamLaunchEmpty, QLabel#redbeamLaunchProjectPath, QLabel#redbeamLaunchRestoreHelp { color:#6A6A66; }
        QLabel#redbeamLaunchProjectIcon { background:#F0F0EE; }
        QListWidget#redbeamLaunchPinnedList, QListWidget#redbeamLaunchRecentList { color:#1F1F1F; background:#FFFFFF; border:0; }
        QListWidget#redbeamLaunchPinnedList::item, QListWidget#redbeamLaunchRecentList::item { border-bottom:1px solid #D0D0CC; }
        QWidget#redbeamLaunchProjectRow:hover, QWidget#redbeamLaunchProjectRow:focus { background:#E8E8E5; }
        QLineEdit#redbeamLaunchSearch { color:#1F1F1F; background:#FFFFFF; border:1px solid #D0D0CC; }
        QToolButton#redbeamLaunchViewAll, QToolButton#redbeamLaunchSettings { color:#555552; }
        QFrame#redbeamScopeDefinitionSection, QFrame#redbeamScopeQuantitySection,
        QFrame#redbeamScopeMarkupSection, QFrame#redbeamScopeOutputSection {
            background:#FFFFFF; border:0; border-top:1px solid #D0D0CC; border-radius:0;
        }
        QFrame[scopeDefinitionRow="true"] { background:#FFFFFF; border-top-color:#D0D0CC; }
        QLabel[scopeDefinitionLabel="true"] { color:#555552; }
        QLineEdit[scopeDefinitionControl="true"], QDoubleSpinBox[scopeDefinitionControl="true"], QComboBox[scopeDefinitionControl="true"] {
            color:#1F1F1F; background:#FFFFFF; border:1px solid #D0D0CC;
        }
        QLineEdit[scopeDefinitionControl="true"]:hover, QDoubleSpinBox[scopeDefinitionControl="true"]:hover, QComboBox[scopeDefinitionControl="true"]:hover {
            border-color:#9A9A96;
        }
        QLineEdit[scopeDefinitionControl="true"]:focus, QDoubleSpinBox[scopeDefinitionControl="true"]:focus, QComboBox[scopeDefinitionControl="true"]:focus {
            border-color:#555552;
        }
        QLabel#redbeamScopeDefinitionState { color:#555552; background:#F0F0EE; border-color:#D0D0CC; }
        QLabel#redbeamScopeFixedUnit { color:#555552; background:#F0F0EE; border-color:#D0D0CC; }
        QFrame#redbeamRailDivider { background:#D0D0CC; border:0; }
        QToolButton[objectName^="redbeamRestoreCategory_"] { border:1px solid #D0D0CC; background:transparent; }
        QScrollBar:vertical { width:8px; background:transparent; margin:1px; }
        QScrollBar:horizontal { height:8px; background:transparent; margin:1px; }
        QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background:#B8B8B2; border-radius:3px; min-height:32px; min-width:32px; }
    )QSS");
    return style;
}

void apply(QWidget *root)
{
    if (!root) {
        return;
    }
    ensureRedbeamSystemFonts();
    const RedbeamTheme theme = systemTheme();
    QPalette palette = root->palette();
    palette.setColor(QPalette::Window, theme.chrome);
    palette.setColor(QPalette::WindowText, theme.text);
    palette.setColor(QPalette::Base, theme.panel);
    palette.setColor(QPalette::AlternateBase, theme.raised);
    palette.setColor(QPalette::Text, theme.text);
    palette.setColor(QPalette::Button, theme.raised);
    palette.setColor(QPalette::ButtonText, theme.text);
    palette.setColor(QPalette::Highlight, theme.selected);
    palette.setColor(QPalette::HighlightedText, theme.text);
    palette.setColor(QPalette::PlaceholderText, theme.tertiary);
    palette.setColor(QPalette::ToolTipBase, theme.raised);
    palette.setColor(QPalette::ToolTipText, theme.text);
    palette.setColor(QPalette::Midlight, theme.selected);
    palette.setColor(QPalette::Mid, theme.divider);
    palette.setColor(QPalette::Dark, theme.canvas);
    palette.setColor(QPalette::Light, theme.raised);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, theme.tertiary);
    palette.setColor(QPalette::Disabled, QPalette::Text, theme.tertiary);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, theme.tertiary);
    if (qApp && qApp->palette() != palette) {
        qApp->setPalette(palette);
    }
    root->setPalette(palette);
    root->setProperty("redbeamWorkspace", true);
    root->setProperty("redbeamTheme", theme.dark ? QStringLiteral("dark") : QStringLiteral("light"));
    const QString style = applicationStyleSheet();
    if (qApp && qApp->styleSheet() != style) {
        qApp->setStyleSheet(style);
    }
    root->setStyleSheet(style);
    if (qApp && !root->property("redbeamThemeWatcher").toBool()) {
        root->setProperty("redbeamThemeWatcher", true);
        new RedbeamThemeWatcher(root);
    }
}

QToolButton *iconButton(const QString &iconName, const QString &accessibleName, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setIcon(RedbeamIcons::icon(iconName));
    button->setToolTip(accessibleName);
    button->setAccessibleName(accessibleName);
    button->setProperty("redbeamButton", true);
    button->setProperty("iconOnly", true);
    button->setIconSize(QSize(18, 18));
    button->setFixedSize(32, 32);
    button->setAutoRaise(true);
    return button;
}

QToolButton *textButton(const QString &text, QWidget *parent, bool primary)
{
    auto *button = new QToolButton(parent);
    button->setText(text);
    button->setAccessibleName(text);
    button->setProperty("redbeamButton", true);
    button->setProperty("redbeamPrimary", primary);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return button;
}

QDialog *createComponentGallery(QWidget *parent)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(i18n("REDBEAM Design Library"));
    dialog->resize(760, 620);
    apply(dialog);

    auto *outer = new QVBoxLayout(dialog);
    auto *scroll = new QScrollArea(dialog);
    scroll->setWidgetResizable(true);
    auto *page = new QWidget(scroll);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(18);

    auto addSection = [layout, page](const QString &title) {
        auto *label = new QLabel(title, page);
        QFont font = label->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() * 1.15);
        label->setFont(font);
        layout->addWidget(label);
    };

    addSection(i18n("Controls"));
    auto *controls = new QHBoxLayout;
    controls->addWidget(textButton(i18n("Secondary"), page));
    controls->addWidget(textButton(i18n("Primary"), page, true));
    controls->addWidget(iconButton(QStringLiteral("edit-find"), i18n("Search"), page));
    controls->addStretch();
    layout->addLayout(controls);

    auto *form = new QFormLayout;
    auto *field = new QLineEdit(page);
    field->setPlaceholderText(i18n("Project search"));
    form->addRow(i18n("Text field"), field);
    auto *combo = new QComboBox(page);
    combo->addItems({i18n("Current work"), i18n("References"), i18n("Deliverables")});
    form->addRow(i18n("Selection"), combo);
    form->addRow(QString(), new QCheckBox(i18n("Keyboard reachable"), page));
    layout->addLayout(form);

    addSection(i18n("States"));
    for (const auto &state : {qMakePair(i18n("Empty"), i18n("Nothing has been created yet.")),
                              qMakePair(i18n("Loading"), i18n("Indexing project documents…")),
                              qMakePair(i18n("Needs attention"), i18n("One item could not be reconciled."))}) {
        auto *card = new QFrame(page);
        card->setProperty("redbeamCard", true);
        auto *cardLayout = new QVBoxLayout(card);
        auto *title = new QLabel(state.first, card);
        QFont font = title->font();
        font.setBold(true);
        title->setFont(font);
        auto *body = new QLabel(state.second, card);
        body->setProperty("secondary", true);
        cardLayout->addWidget(title);
        cardLayout->addWidget(body);
        layout->addWidget(card);
    }

    addSection(i18n("Scope dock"));
    auto *chips = new QHBoxLayout;
    for (int index = 1; index <= 6; ++index) {
        auto *chip = textButton(i18n("Scope %1", index), page);
        chip->setProperty("scopeChip", true);
        chip->setCheckable(true);
        chip->setChecked(index == 1);
        chips->addWidget(chip);
    }
    chips->addWidget(textButton(QStringLiteral("+44"), page));
    chips->addStretch();
    layout->addLayout(chips);

    auto *progress = new QProgressBar(page);
    progress->setRange(0, 100);
    progress->setValue(62);
    progress->setFormat(i18n("Background indexing %p%"));
    layout->addWidget(progress);
    layout->addStretch();
    scroll->setWidget(page);
    outer->addWidget(scroll);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    outer->addWidget(buttons);
    return dialog;
}
}
