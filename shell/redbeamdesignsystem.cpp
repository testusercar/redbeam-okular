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
        const QStringList bundled{QStringLiteral(":/redbeam/fonts/Inter-Regular.otf"),
                                  QStringLiteral(":/redbeam/fonts/Inter-Medium.otf"),
                                  QStringLiteral(":/redbeam/fonts/Inter-SemiBold.otf"),
                                  QStringLiteral(":/redbeam/fonts/Inter-Bold.otf"),
                                  QStringLiteral(":/redbeam/fonts/IBMPlexMono-Regular.ttf"),
                                  QStringLiteral(":/redbeam/fonts/IBMPlexMono-Medium.ttf"),
                                  QStringLiteral(":/redbeam/fonts/IBMPlexMono-SemiBold.ttf")};
        for (const QString &resource : bundled) {
            QFontDatabase::addApplicationFont(resource);
        }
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
        {QStringLiteral("#171717"), QStringLiteral("#f4f6fa")},
        {QStringLiteral("#161616"), QStringLiteral("#f4f6fa")},
        {QStringLiteral("#151515"), QStringLiteral("#f4f6fa")},
        {QStringLiteral("#101010"), QStringLiteral("#d6d8dc")},
        {QStringLiteral("#1b1b1d"), QStringLiteral("#ffffff")},
        {QStringLiteral("#1b1b1b"), QStringLiteral("#ffffff")},
        {QStringLiteral("#202020"), QStringLiteral("#eef0f4")},
        {QStringLiteral("#222222"), QStringLiteral("#edeff3")},
        {QStringLiteral("#232323"), QStringLiteral("#eaecf0")},
        {QStringLiteral("#242426"), QStringLiteral("#edeff3")},
        {QStringLiteral("#242424"), QStringLiteral("#dbdde1")},
        {QStringLiteral("#252525"), QStringLiteral("#dbdde1")},
        {QStringLiteral("#292929"), QStringLiteral("#e3e5e9")},
        {QStringLiteral("#2a2a2c"), QStringLiteral("#ffffff")},
        {QStringLiteral("#2a2a2a"), QStringLiteral("#e3e5e9")},
        {QStringLiteral("#2b2b2b"), QStringLiteral("#e3e5e9")},
        {QStringLiteral("#2c2c2e"), QStringLiteral("#dfe1e5")},
        {QStringLiteral("#2d2d2d"), QStringLiteral("#e3e5e9")},
        {QStringLiteral("#303032"), QStringLiteral("#dbdde1")},
        {QStringLiteral("#323232"), QStringLiteral("#dbdde1")},
        {QStringLiteral("#343436"), QStringLiteral("#dbdde1")},
        {QStringLiteral("#343434"), QStringLiteral("#d1d3d7")},
        {QStringLiteral("#353535"), QStringLiteral("#d5d7db")},
        {QStringLiteral("#3a3a3c"), QStringLiteral("#d1d3d7")},
        {QStringLiteral("#3a3a3a"), QStringLiteral("#ced0d4")},
        {QStringLiteral("#3b3b3d"), QStringLiteral("#d1d3d7")},
        {QStringLiteral("#414141"), QStringLiteral("#c5c7cb")},
        {QStringLiteral("#444446"), QStringLiteral("#c1c3c7")},
        {QStringLiteral("#444444"), QStringLiteral("#cdcfd3")},
        {QStringLiteral("#474747"), QStringLiteral("#bbbdc1")},
        {QStringLiteral("#505050"), QStringLiteral("#b2b4b8")},
        {QStringLiteral("#535355"), QStringLiteral("#b1b3b7")},
        {QStringLiteral("#575757"), QStringLiteral("#a6a8ac")},
        {QStringLiteral("#5a5a5a"), QStringLiteral("#8f9195")},
        {QStringLiteral("#686868"), QStringLiteral("#a6a8ac")},
        {QStringLiteral("#6f6f6f"), QStringLiteral("#a6a8ac")},
        {QStringLiteral("#777777"), QStringLiteral("#86888c")},
        {QStringLiteral("#808080"), QStringLiteral("#74767a")},
        {QStringLiteral("#858585"), QStringLiteral("#86888c")},
        {QStringLiteral("#919191"), QStringLiteral("#6c6e72")},
        {QStringLiteral("#969696"), QStringLiteral("#67696d")},
        {QStringLiteral("#9a9a9a"), QStringLiteral("#5d5f63")},
        {QStringLiteral("#9b9b9b"), QStringLiteral("#636569")},
        {QStringLiteral("#a0a0a0"), QStringLiteral("#5d5f63")},
        {QStringLiteral("#a5a5a5"), QStringLiteral("#636569")},
        {QStringLiteral("#a8a8a8"), QStringLiteral("#5d5f63")},
        {QStringLiteral("#cfcfcf"), QStringLiteral("#3d3f43")},
        {QStringLiteral("#d0d0d0"), QStringLiteral("#3d3f43")},
        {QStringLiteral("#d7d7d7"), QStringLiteral("#2d2f33")},
        {QStringLiteral("#d8d8d8"), QStringLiteral("#2d2f33")},
        {QStringLiteral("#dedede"), QStringLiteral("#2d2f33")},
        {QStringLiteral("#e5e5e5"), QStringLiteral("#212327")},
        {QStringLiteral("#e6e6e6"), QStringLiteral("#212327")},
        {QStringLiteral("#e7e7e7"), QStringLiteral("#212327")},
        {QStringLiteral("#ececec"), QStringLiteral("#212327")},
        {QStringLiteral("#ededed"), QStringLiteral("#1d1f23")},
        {QStringLiteral("#eeeeee"), QStringLiteral("#1d1f23")},
        {QStringLiteral("#f0f0f0"), QStringLiteral("#1d1f23")},
        {QStringLiteral("#f1f1f1"), QStringLiteral("#1d1f23")},
        {QStringLiteral("#f2f2f2"), QStringLiteral("#1d1f23")},
        {QStringLiteral("#f4f4f4"), QStringLiteral("#1d1f23")},
        {QStringLiteral("#111111"), QStringLiteral("#ffffff")},
        {QStringLiteral("#f5f5f5"), QStringLiteral("#131519")},
        {QStringLiteral("#ffffff"), QStringLiteral("#0f1115")},
        {QStringLiteral("#050505"), QStringLiteral("#ffffff")},
    };
    // Two-phase replacement: earlier mappings must not be re-mapped by later
    // rules (e.g. "#1b1b1b" -> "#ffffff" would otherwise be clobbered by the
    // subsequent "#ffffff" -> "#0f1115" rule).
    for (qsizetype index = 0; index < replacements.size(); ++index) {
        style.replace(replacements.at(index).first,
                      QStringLiteral("@@L%1@@").arg(index),
                      Qt::CaseInsensitive);
    }
    for (qsizetype index = 0; index < replacements.size(); ++index) {
        style.replace(QStringLiteral("@@L%1@@").arg(index), replacements.at(index).second);
    }
    return style;
}

QString oledDarkThemeStyle(QString style)
{
    const QList<QPair<QString, QString>> replacements = {
        {QStringLiteral("#171717"), QStringLiteral("#101114")},
        {QStringLiteral("#161616"), QStringLiteral("#101114")},
        {QStringLiteral("#151515"), QStringLiteral("#101114")},
        {QStringLiteral("#101010"), QStringLiteral("#0b0c0e")},
        {QStringLiteral("#1b1b1d"), QStringLiteral("#14161a")},
        {QStringLiteral("#1b1b1b"), QStringLiteral("#14161a")},
        {QStringLiteral("#202020"), QStringLiteral("#16181c")},
        {QStringLiteral("#222222"), QStringLiteral("#17191d")},
        {QStringLiteral("#232323"), QStringLiteral("#1d2025")},
        {QStringLiteral("#242426"), QStringLiteral("#191b1f")},
        {QStringLiteral("#242424"), QStringLiteral("#1e2126")},
        {QStringLiteral("#252525"), QStringLiteral("#1f2227")},
        {QStringLiteral("#292929"), QStringLiteral("#22252b")},
        {QStringLiteral("#2a2a2c"), QStringLiteral("#23262c")},
        {QStringLiteral("#2a2a2a"), QStringLiteral("#23262c")},
        {QStringLiteral("#2b2b2b"), QStringLiteral("#24272d")},
        {QStringLiteral("#2c2c2e"), QStringLiteral("#25282e")},
        {QStringLiteral("#2c2c2c"), QStringLiteral("#25282e")},
    };
    // Two-phase replacement, mirroring lightThemeStyle: a rule's output must
    // never be treated as the input of a later rule.
    for (qsizetype index = 0; index < replacements.size(); ++index) {
        style.replace(replacements.at(index).first,
                      QStringLiteral("@@D%1@@").arg(index),
                      Qt::CaseInsensitive);
    }
    for (qsizetype index = 0; index < replacements.size(); ++index) {
        style.replace(QStringLiteral("@@D%1@@").arg(index), replacements.at(index).second);
    }
    return style;
}
}

namespace RedbeamDesign
{
SemanticTokens semanticTokens(bool dark)
{
    if (dark) {
        return {QColor(QStringLiteral("#0B0C0E")), QColor(QStringLiteral("#101114")),
                QColor(QStringLiteral("#14161A")), QColor(QStringLiteral("#1D2025")),
                QColor(QStringLiteral("#22252B")), QColor(QStringLiteral("#292D34")),
                QColor(QStringLiteral("#24272D")), QColor(QStringLiteral("#32363E")),
                QColor(QStringLiteral("#E8EAED")), QColor(QStringLiteral("#9BA1AA")),
                QColor(QStringLiteral("#7E848E")), QColor(QStringLiteral("#9BA1AA")),
                QColor(QStringLiteral("#646B76")), QColor(QStringLiteral("#5A9CFF")),
                QColor(QStringLiteral("#F0464F")), QColor(QStringLiteral("#FF6B6B"))};
    }
    return {QColor(QStringLiteral("#EDEEF1")), QColor(QStringLiteral("#FBFBFC")),
            QColor(QStringLiteral("#FFFFFF")), QColor(QStringLiteral("#F4F5F7")),
            QColor(QStringLiteral("#E9EAEE")), QColor(QStringLiteral("#E1E3E8")),
            QColor(QStringLiteral("#E4E6EA")), QColor(QStringLiteral("#D2D5DB")),
            QColor(QStringLiteral("#1B1D22")), QColor(QStringLiteral("#5A6069")),
            QColor(QStringLiteral("#9096A0")), QColor(QStringLiteral("#5A6069")),
            QColor(QStringLiteral("#9AA0AA")), QColor(QStringLiteral("#3B7DE0")),
            QColor(QStringLiteral("#E8414A")), QColor(QStringLiteral("#D63842"))};
}

QString applicationStyleSheet()
{
    QString style = QStringLiteral(R"QSS(
        QWidget[redbeamWorkspace="true"] {
            font-family: "Inter";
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
            min-height: 41px;
            max-height: 41px;
            background: #171717;
            border-bottom: 1px solid #242424;
        }
        QWidget#redbeamTitleDragArea { background: transparent; }
        QToolButton#redbeamLogoButton {
            min-width: 41px;
            max-width: 41px;
            min-height: 41px;
            max-height: 41px;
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
            min-height: 41px;
            max-height: 41px;
            border: 0;
            border-right: 1px solid #242424;
            border-radius: 0;
            padding: 0 30px 0 12px;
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
            min-width: 120px;
            max-width: 240px;
            min-height: 41px;
            max-height: 41px;
            padding: 0 10px 0 12px;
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
            min-width:32px; max-width:32px; min-height:41px; max-height:41px;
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
            border-left: 2px solid #f0464f;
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
        QLabel#redbeamBottomPageCount { font-size: 12px; padding: 0 4px; }
        QLabel#redbeamBottomZoom { font-size: 12px; padding: 0 6px; }
        QToolButton#redbeamBottomScale {
            font-size: 12px; min-height: 28px; max-height: 28px;
            border-radius: 7px; padding: 0 22px 0 10px;
        }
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
            border-radius: 7px;
            padding: 0 4px 0 10px;
            min-height: 28px;
            max-height: 28px;
            background: transparent;
            font-size: 12px;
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
            min-width: 28px;
            max-width: 28px;
            min-height: 28px;
            max-height: 28px;
            padding: 0;
            border: 0;
            border-radius: 7px;
            background: transparent;
            qproperty-iconSize: 16px 16px;
        }
        QToolButton[scopeTool="true"]:hover { background: #343436; }
        QToolButton[scopeTool="true"]:checked { background: #414143; }
        QToolButton[scopeTool="true"]:disabled { color: #5e5e60; }
        QToolButton#redbeamActiveScopeChevron {
            min-width: 18px;
            max-width: 18px;
            min-height: 28px;
            max-height: 28px;
            padding: 0;
            border: 0;
            border-radius: 7px;
            background: transparent;
            qproperty-iconSize: 11px 11px;
        }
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
        QLabel#redbeamSettingsSection { color: #8f8f8f; font-weight: 600; }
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
            color: #9a9a9a;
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
        QListWidget#redbeamScopeMarkupsList,
        QListWidget#redbeamScopeOutputsList {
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
            min-height: 32px;
            max-height: 32px;
            border: 0;
            border-radius: 0;
        }
        QLabel[scopeDefinitionLabel="true"] {
            font-size: 12px;
            font-weight: 400;
        }
        QLineEdit[scopeDefinitionControl="true"],
        QDoubleSpinBox[scopeDefinitionControl="true"],
        QComboBox[scopeDefinitionControl="true"] {
            min-height: 24px;
            max-height: 24px;
            border-radius: 6px;
            padding: 0 7px;
        }
        QDoubleSpinBox[scopeDefinitionControl="true"] {
            font-family: "IBM Plex Mono";
            font-size: 11px;
        }
        QLabel#redbeamScopeDefinitionState {
            min-height: 16px;
            padding: 2px 7px;
            border: 0;
            border-radius: 4px;
            font-size: 10px;
            font-weight: 600;
            text-transform: uppercase;
        }
        QLabel#redbeamScopeDefinitionState[saveError="true"] {
            color: #FF6B6B;
            border-color: #FF6B6B;
        }
        QLabel#redbeamScopeFixedUnit {
            min-height: 26px;
            max-height: 26px;
            border: 1px solid palette(mid);
            border-radius: 6px;
            font-size: 11px;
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
        QWidget[redbeamWorkspace="true"], QMainWindow, QDialog { color:#e8eaed; background:#101114; }
        QToolBar#redbeamTopBar { background:#101114; border-bottom:1px solid #24272d; }
        QDockWidget#redbeamLeftDock, QDockWidget#redbeamRightDock, QWidget#redbeamRightWorkspace { background:#14161a; }
        QToolButton#redbeamLogoButton, QToolButton#redbeamProjectSwitcher { border-right:1px solid #24272d; }
        QTabBar#redbeamTopDocumentTabs::tab { color:#9ba1aa; background:transparent; border-right:1px solid #24272d; }
        QTabBar#redbeamTopDocumentTabs::tab:hover { color:#e8eaed; background:#1e2126; }
        QTabBar#redbeamTopDocumentTabs::tab:selected { color:#e8eaed; background:#16181c; border-bottom:2px solid #32363e; }
        QTabBar#redbeamNavigationRail { background:#101114; border-right:1px solid #24272d; }
        QTabBar#redbeamNavigationRail::tab:selected { border:0; background:#292d34; }
        QTabBar#redbeamNavigationRail::tab:hover, QToolButton#redbeamSettingsRailButton:hover { background:#22252b; }
        QToolButton#redbeamSettingsRailButton { background:#101114; }
        QTreeView#redbeamProjectTree { background:#14161a; color:#9ba1aa; }
        QTreeView#redbeamProjectTree::item { min-height:22px; padding:0 2px; }
        QTreeView#redbeamProjectTree::item:hover { background:#22252b; }
        QTreeView#redbeamProjectTree::item:selected { color:#e8eaed; background:#292d34; }
        QTreeView#redbeamProjectTree::item:focus { border:1px solid #5a9cff; }
        QLabel#redbeamProjectFileStatus { color:#7e848e; }
        QTabWidget#redbeamRightTabs > QTabBar::tab { color:#7e848e; }
        QTabWidget#redbeamRightTabs > QTabBar::tab:hover { color:#9ba1aa; }
        QTabWidget#redbeamRightTabs > QTabBar::tab:selected { color:#e8eaed; border-bottom-color:#5a9cff; }
        QToolButton[redbeamButton="true"]:focus, QPushButton[redbeamButton="true"]:focus,
        QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QTextEdit:focus { border-color:#5a9cff; }
        QToolButton[redbeamButton="true"]:disabled, QPushButton[redbeamButton="true"]:disabled { color:#646b76; }
        QScrollBar:vertical { width:8px; background:transparent; margin:1px; }
        QScrollBar:horizontal { height:8px; background:transparent; margin:1px; }
        QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background:#32363e; border-radius:3px; min-height:32px; min-width:32px; }
        QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background:#4a4f57; }
        QMenu { color:#e8eaed; background:#1d2025; border:1px solid #32363e; border-radius:6px; padding:2px; }
        QMenu::item { min-height:20px; padding:3px 20px 3px 8px; border-radius:3px; }
        QMenu::item:selected { background:#292d34; }
        QMenu::item:disabled { color:#646b76; }
        QMenu::separator { height:1px; background:#24272d; margin:2px 5px; }
        QToolButton#okularMenuSectionTitle { color:#7e848e; background:transparent; border:0; min-height:24px; padding:0 7px; text-align:left; }
        QFrame#okularCommandPalette { background:#1d2025; border:1px solid #32363e; border-radius:10px; }
        QLineEdit#redbeamCommandPaletteSearch { color:#e8eaed; background:transparent; border:0; border-bottom:1px solid #24272d; border-radius:0; }
        QLineEdit#redbeamCommandPaletteSearch:focus { border-bottom-color:#24272d; }
        QListWidget#redbeamCommandPaletteResults { background:#1d2025; }
        QListWidget#redbeamCommandPaletteResults QScrollBar:vertical { background:#1d2025; }
        QFrame#redbeamScopeDefinitionSection, QFrame#redbeamScopeQuantitySection,
        QFrame#redbeamScopeMarkupSection, QFrame#redbeamScopeOutputSection {
            background:transparent; border:0; border-radius:0;
        }
        QFrame[scopeDefinitionRow="true"] { background:transparent; border:0; }
        QLabel[scopeDefinitionLabel="true"] { color:#9ba1aa; }
        QLineEdit[scopeDefinitionControl="true"], QDoubleSpinBox[scopeDefinitionControl="true"] {
            color:#e8eaed; background:#101114; border:1px solid #24272d;
        }
        QComboBox[scopeDefinitionControl="true"] {
            color:#e8eaed; background:#1d2025; border:1px solid #24272d;
        }
        QLineEdit[scopeDefinitionControl="true"]:hover, QDoubleSpinBox[scopeDefinitionControl="true"]:hover, QComboBox[scopeDefinitionControl="true"]:hover {
            border-color:#32363e;
        }
        QLineEdit[scopeDefinitionControl="true"]:focus, QDoubleSpinBox[scopeDefinitionControl="true"]:focus, QComboBox[scopeDefinitionControl="true"]:focus {
            border-color:#5a9cff;
        }
        QLabel#redbeamScopeDefinitionState { color:#646b76; background:#22252b; border:0; }
        QLabel#redbeamScopeFixedUnit { color:#9ba1aa; background:#1d2025; border-color:#24272d; }
        QWidget#redbeamScopeSelectorRail, QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf, QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamScopeActions,
        QWidget#redbeamDocumentControlRail, QWidget#redbeamScaleControlRail,
        QWidget#redbeamZoomControlRail {
            background:#1d2025; border:1px solid #32363e; border-radius:8px;
        }
        QWidget#redbeamScaleControlRail QToolButton { background:transparent; border:0; border-radius:7px; }
        QWidget#redbeamScaleControlRail QToolButton:hover { background:#22252b; }
        QFrame#redbeamRailDivider { background:#32363e; border:0; }
        QLabel#redbeamBottomPageCount, QLabel#redbeamBottomZoom,
        QToolButton#redbeamBottomScale { color:#9ba1aa; }
        QFrame#redbeamEstimateScopeIdentity { background:#1d2025; border:1px solid #24272d; border-radius:8px; }
        QFrame#redbeamEstimateCreateEditor, QFrame#redbeamScopeCreateEditor {
            background:#1d2025; border:0; border-top:1px solid #24272d; border-bottom:1px solid #24272d; border-radius:0;
        }
        QLineEdit#redbeamEstimateCreateName, QLineEdit#redbeamScopeCreateName,
        QComboBox#redbeamScopeCreateType, QComboBox#redbeamScopeCreateColor {
            color:#e8eaed; background:#101114; border:1px solid #32363e; border-radius:4px; min-height:32px;
        }
        QLineEdit#redbeamEstimateCreateName:focus, QLineEdit#redbeamScopeCreateName:focus,
        QComboBox#redbeamScopeCreateType:focus, QComboBox#redbeamScopeCreateColor:focus { border-color:#5a9cff; }
        QLabel#redbeamScopeCreateHelp { color:#7e848e; font-size:10px; }
        QToolButton#redbeamEstimateCreateAccept, QToolButton#redbeamEstimateCreateCancel,
        QToolButton#redbeamScopeCreateAccept, QToolButton#redbeamScopeCreateCancel {
            min-width:32px; max-width:32px; min-height:32px; max-height:32px; padding:0; border-radius:4px;
        }
        QToolButton[redbeamAutomationHovered="true"], QPushButton[redbeamAutomationHovered="true"] { background:#22252b; }
        QTreeView::item[redbeamAutomationHovered="true"], QListView::item[redbeamAutomationHovered="true"] { background:#22252b; }
        QToolButton[objectName^="redbeamRestoreCategory_"] { border:1px solid #32363e; background:transparent; }
        QToolButton[objectName^="redbeamRestoreCategory_"]:hover { background:#22252b; }
        QWidget#redbeamSettingControlColumn { background:transparent; border:0; }
        QListWidget#redbeamScopeSpecificationsList::item,
        QListWidget#redbeamScopeQuantitiesList::item,
        QListWidget#redbeamScopeMarkupsList::item,
        QListWidget#redbeamScopeOutputsList::item { min-height:26px; border-top:0; }
        QFrame[settingRow="true"], QFrame[settingsPanel="true"] { background:#1d2025; border:1px solid #24272d; }
        QLabel#redbeamSettingTitle { color:#e8eaed; }
        QLabel#redbeamSettingDescription { color:#7e848e; }
        QWidget#redbeamLaunchHub, QWidget#redbeamLaunchContent { background:#14161a; color:#e8eaed; }
        QWidget#redbeamLaunchTitleBar { background:#101114; }
        QFrame#redbeamLaunchDivider { background:#24272d; border:0; }
        QLabel#redbeamLaunchBrand { color:#e8eaed; font-size:12px; font-weight:600; }
        QLabel#redbeamLaunchHeading { color:#e8eaed; font-size:28px; font-weight:600; }
        QLabel#redbeamLaunchIntro { color:#9ba1aa; font-size:12px; }
        QLabel#redbeamLaunchSectionLabel { color:#7e848e; font-size:10px; font-weight:600; }
        QLabel#redbeamLaunchSectionMeta, QLabel#redbeamLaunchEmpty,
        QLabel#redbeamLaunchProjectPath, QLabel#redbeamLaunchRestoreHelp { color:#7e848e; font-size:10px; }
        QLabel#redbeamLaunchProjectTitle, QLabel#redbeamLaunchRestoreTitle { color:#e8eaed; font-size:12px; font-weight:600; }
        QLabel#redbeamLaunchProjectIcon { background:#1d2025; border-radius:6px; }
        QListWidget#redbeamLaunchPinnedList, QListWidget#redbeamLaunchRecentList {
            color:#e8eaed; background:#14161a; border:0; outline:0; padding:0;
        }
        QListWidget#redbeamLaunchPinnedList::item, QListWidget#redbeamLaunchRecentList::item {
            padding:0; margin:0; border:0; border-bottom:1px solid #24272d; background:transparent;
        }
        QWidget#redbeamLaunchProjectRow { background:transparent; border:0; }
        QWidget#redbeamLaunchProjectRow:hover, QWidget#redbeamLaunchProjectRow:focus { background:#22252b; }
        QLineEdit#redbeamLaunchSearch { color:#e8eaed; background:#101114; border:1px solid #32363e; border-radius:6px; }
        QLineEdit#redbeamLaunchSearch:focus { border-color:#5a9cff; }
        QToolButton#redbeamLaunchOpenProject { min-height:38px; padding:0 16px; border-radius:6px; }
        QToolButton#redbeamLaunchMinimize, QToolButton#redbeamLaunchClose {
            min-width:36px; max-width:36px; min-height:32px; max-height:32px; padding:0; border-radius:5px;
        }
        QToolButton#redbeamLaunchClose:hover { background:#C42B1C; }
        QToolButton#redbeamLaunchViewAll, QToolButton#redbeamLaunchSettings { color:#9ba1aa; }
        QFrame#redbeamLaunchRestorePanel { background:#101114; border-top:1px solid #24272d; }
        QToolButton#redbeamBottomScale[scaleUnset="true"] { color:#f2b33d; }
        QToolButton#redbeamBottomScale {
            min-height:28px; max-height:28px; border-radius:7px; padding:0 22px 0 10px;
        }
        QToolButton#redbeamBottomScale::menu-indicator {
            subcontrol-origin: padding; subcontrol-position: center right;
            right: 6px; width: 12px; height: 12px;
        }
        QToolButton[scopeTool="true"]:hover { background:#22252b; }
        QToolButton[scopeTool="true"]:checked { background:#292d34; }
        QWidget#redbeamFloatingScopeControls { background:#1d2025; border:1px solid #32363e; border-radius:11px; }
        QWidget#redbeamScopeSelectorRail, QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf, QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamScopeActions,
        QWidget#redbeamDocumentControlRail, QWidget#redbeamScaleControlRail,
        QWidget#redbeamZoomControlRail { background:transparent; border:0; border-radius:8px; }
        QWidget#redbeamSaveState { background:transparent; }
        QLabel#redbeamSaveLabel { color:#7e848e; font-size:11px; }
        QWidget#redbeamQuantityBlocker { background:rgba(242,179,61,0.09); border:1px solid rgba(242,179,61,0.28); border-radius:7px; }
        QLabel#redbeamQuantityBlockerText { color:#9ba1aa; font-size:12px; background:transparent; border:0; }
        QToolButton#redbeamQuantityBlockerAction { color:#5a9cff; background:transparent; border:0; font-weight:600; padding:0 4px; }
        QLabel[estimateSectionTitle="true"] { color:#9ba1aa; }
        QLabel#redbeamEstimateBreadcrumb { color:#646b76; font-size:11px; }
        QWidget#redbeamEstimates, QWidget#redbeamEstimateListPage, QWidget#redbeamEstimateOverviewPage,
        QWidget#redbeamEstimateScopePage, QWidget#redbeamEstimateEmptyState,
        QScrollArea#redbeamEstimateScopeScroll, QWidget#redbeamEstimateScopeBody,
        QScrollArea#redbeamEstimateScopeScroll > QWidget > QWidget { background:#14161a; }
        QListWidget#redbeamEstimateList::item:hover,
        QListWidget#redbeamEstimatePinnedFiles::item:hover,
        QListWidget#redbeamEstimateScopeList::item:hover,
        QListWidget#redbeamScopeSpecificationsList::item:hover,
        QListWidget#redbeamScopeQuantitiesList::item:hover,
        QListWidget#redbeamScopeMarkupsList::item:hover { background:#22252b; }
        QListWidget#redbeamEstimateList::item:selected,
        QListWidget#redbeamEstimateScopeList::item:selected { color:#e8eaed; background:#292d34; }
        QListWidget::item:hover, QTreeWidget::item:hover, QTreeView::item:hover { background:#22252b; }
        QListWidget::item:selected, QTreeWidget::item:selected, QTreeView::item:selected { color:#e8eaed; background:#292d34; }
        QComboBox#redbeamScopeMarkupGrouping {
            min-height:22px; max-height:22px; font-size:11px; color:#9ba1aa;
            padding:0 20px 0 8px; border:1px solid #24272d; border-radius:5px; background:#1d2025;
        }
        QWidget#redbeamPagesHeader, QWidget#redbeamSearchPanel, QWidget#redbeamOutlineContainer { background:#14161a; }
        QLabel#redbeamPagesTitle, QLabel#redbeamSearchTitle, QLabel#redbeamProjectFilesTitle {
            color:#9ba1aa; font-size:10px; font-weight:600;
        }
        QTabWidget#redbeamOutlineTabs::pane { border:0; top:0; background:#14161a; }
        QTabWidget#redbeamOutlineTabs QTabBar::tab {
            color:#646b76; background:transparent; border:0; border-bottom:2px solid transparent;
            border-radius:0; min-height:30px; padding:0 10px; font-size:12px; font-weight:500;
        }
        QTabWidget#redbeamOutlineTabs QTabBar::tab:hover { color:#9ba1aa; }
        QTabWidget#redbeamOutlineTabs QTabBar::tab:selected { color:#e8eaed; background:transparent; border-bottom:2px solid #e8eaed; }
        QWidget#redbeamOutlineContainer QLineEdit {
            min-height:28px; max-height:28px; background:#101114; border:1px solid #24272d;
            border-radius:6px; padding:0 9px; font-size:12px;
        }
        QWidget#redbeamOutlineContainer QLineEdit:focus { border-color:#5a9cff; }
        QWidget#redbeamOutlineContainer QListWidget { background:#14161a; }
        QTreeView#redbeamContentsTree { background:#14161a; }
        QTreeView#redbeamContentsTree::item { min-height:24px; border-radius:5px; padding:0 5px; }
        QTreeView#redbeamContentsTree::item:hover { background:#22252b; }
        QTreeView#redbeamContentsTree::item:selected { color:#e8eaed; background:#20303f; }
        QListWidget#redbeamPdfSearchResults { background:#14161a; }
        QListWidget#redbeamPdfSearchResults::item { color:#9ba1aa; border-bottom:1px solid #1e2126; }
        QListWidget#redbeamPdfSearchResults::item:hover,
        QListWidget#redbeamPdfSearchResults::item:selected { background:#1e2126; color:#e8eaed; }
        QSpinBox#redbeamBottomPageField {
            min-height:22px; max-height:22px; background:#101114; border:1px solid #24272d;
            border-radius:5px; padding:0 5px; font-family:"IBM Plex Mono"; font-size:11px; color:#e8eaed;
        }
        QLabel#redbeamBottomZoom { font-family:"IBM Plex Mono"; font-size:11px; color:#9ba1aa; }
        QLabel#redbeamBottomPageCount { font-size:11px; color:#646b76; }
        QToolButton#redbeamBottomScale { font-size:11px; }
        QLabel#redbeamSettingsSection { color:#9ba1aa; }
    )QSS") : QStringLiteral(R"QSS(
        QWidget[redbeamWorkspace="true"], QMainWindow, QDialog { color:#1d1f23; background:#ffffff; }
        QToolBar#redbeamTopBar { background:#ffffff; border-bottom:1px solid #cdcfd3; }
        QTabBar#redbeamTopDocumentTabs::tab { color:#525458; background:transparent; border-right:1px solid #cdcfd3; }
        QTabBar#redbeamTopDocumentTabs::tab:hover { color:#1d1f23; background:#e5e7eb; }
        QTabBar#redbeamTopDocumentTabs::tab:selected { color:#1d1f23; background:#f4f5f7; border-bottom:2px solid #d2d5db; }
        QTabBar#redbeamNavigationRail::tab:selected { border:0; background:#dbdde1; }
        QTreeView#redbeamProjectTree::item:hover { background:#e5e7eb; }
        QTreeView#redbeamProjectTree::item:selected { color:#1d1f23; background:#dbdde1; }
        QMenu { color:#1d1f23; background:#ffffff; border:1px solid #cdcfd3; border-radius:6px; padding:2px; }
        QMenu::item { min-height:20px; padding:3px 20px 3px 8px; border-radius:3px; }
        QMenu::item:selected { background:#dbdde1; }
        QMenu::item:disabled { color:#97999d; }
        QToolButton#okularMenuSectionTitle { color:#67696d; background:transparent; border:0; min-height:24px; padding:0 7px; text-align:left; }
        QWidget#redbeamScopeSelectorRail, QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf, QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamScopeActions,
        QWidget#redbeamDocumentControlRail, QWidget#redbeamScaleControlRail,
        QWidget#redbeamZoomControlRail { background:#ffffff; border:1px solid #cdcfd3; border-radius:8px; }
        QWidget#redbeamScaleControlRail QToolButton:hover { background:#e5e7eb; }
        QFrame#redbeamEstimateScopeIdentity { background:#ffffff; border:1px solid #e4e6ea; border-radius:8px; }
        QFrame#redbeamEstimateCreateEditor, QFrame#redbeamScopeCreateEditor { background:#edeff3; border-color:#cdcfd3; }
        QLineEdit#redbeamEstimateCreateName, QLineEdit#redbeamScopeCreateName,
        QComboBox#redbeamScopeCreateType, QComboBox#redbeamScopeCreateColor {
            color:#1d1f23; background:#ffffff; border:1px solid #cdcfd3;
        }
        QLabel#redbeamScopeCreateHelp { color:#67696d; }
        QWidget#redbeamLaunchHub, QWidget#redbeamLaunchContent { background:#ffffff; color:#1d1f23; }
        QWidget#redbeamLaunchTitleBar, QFrame#redbeamLaunchRestorePanel { background:#ffffff; }
        QFrame#redbeamLaunchDivider, QFrame#redbeamLaunchRestorePanel { border-color:#cdcfd3; }
        QLabel#redbeamLaunchBrand, QLabel#redbeamLaunchHeading,
        QLabel#redbeamLaunchProjectTitle, QLabel#redbeamLaunchRestoreTitle { color:#1d1f23; }
        QLabel#redbeamLaunchIntro, QLabel#redbeamLaunchSectionLabel, QLabel#redbeamLaunchSectionMeta,
        QLabel#redbeamLaunchEmpty, QLabel#redbeamLaunchProjectPath, QLabel#redbeamLaunchRestoreHelp { color:#67696d; }
        QLabel#redbeamLaunchProjectIcon { background:#edeff3; }
        QListWidget#redbeamLaunchPinnedList, QListWidget#redbeamLaunchRecentList { color:#1d1f23; background:#ffffff; border:0; }
        QListWidget#redbeamLaunchPinnedList::item, QListWidget#redbeamLaunchRecentList::item { border-bottom:1px solid #cdcfd3; }
        QWidget#redbeamLaunchProjectRow:hover, QWidget#redbeamLaunchProjectRow:focus { background:#e5e7eb; }
        QLineEdit#redbeamLaunchSearch { color:#1d1f23; background:#ffffff; border:1px solid #cdcfd3; }
        QToolButton#redbeamLaunchViewAll, QToolButton#redbeamLaunchSettings { color:#525458; }
        QFrame#redbeamScopeDefinitionSection, QFrame#redbeamScopeQuantitySection,
        QFrame#redbeamScopeMarkupSection, QFrame#redbeamScopeOutputSection {
            background:transparent; border:0; border-radius:0;
        }
        QFrame[scopeDefinitionRow="true"] { background:transparent; border:0; }
        QLabel[scopeDefinitionLabel="true"] { color:#5a6069; }
        QLineEdit[scopeDefinitionControl="true"], QDoubleSpinBox[scopeDefinitionControl="true"] {
            color:#1b1d22; background:#ebecef; border:1px solid #e4e6ea;
        }
        QComboBox[scopeDefinitionControl="true"] {
            color:#1b1d22; background:#ffffff; border:1px solid #e4e6ea;
        }
        QLineEdit[scopeDefinitionControl="true"]:hover, QDoubleSpinBox[scopeDefinitionControl="true"]:hover, QComboBox[scopeDefinitionControl="true"]:hover {
            border-color:#d2d5db;
        }
        QLineEdit[scopeDefinitionControl="true"]:focus, QDoubleSpinBox[scopeDefinitionControl="true"]:focus, QComboBox[scopeDefinitionControl="true"]:focus {
            border-color:#3b7de0;
        }
        QLabel#redbeamScopeDefinitionState { color:#9096a0; background:#e9eaee; border:0; }
        QLabel#redbeamScopeFixedUnit { color:#5a6069; background:#ffffff; border-color:#e4e6ea; }
        QFrame#redbeamRailDivider { background:#cdcfd3; border:0; }
        QToolButton[objectName^="redbeamRestoreCategory_"] { border:1px solid #cdcfd3; background:transparent; }
        QScrollBar:vertical { width:8px; background:transparent; margin:1px; }
        QScrollBar:horizontal { height:8px; background:transparent; margin:1px; }
        QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background:#b4b6ba; border-radius:3px; min-height:32px; min-width:32px; }
        QToolButton#redbeamBottomScale[scaleUnset="true"] { color:#c98a18; }
        QToolButton#redbeamBottomScale {
            min-height:28px; max-height:28px; border-radius:7px; padding:0 22px 0 10px;
        }
        QToolButton#redbeamBottomScale::menu-indicator {
            subcontrol-origin: padding; subcontrol-position: center right;
            right: 6px; width: 12px; height: 12px;
        }
        QToolButton[scopeTool="true"]:hover { background:#e5e7eb; }
        QToolButton[scopeTool="true"]:checked { background:#dbdde1; }
        QWidget#redbeamFloatingScopeControls { background:#ffffff; border:1px solid #d2d5db; border-radius:11px; }
        QWidget#redbeamScopeSelectorRail, QWidget#redbeamPanRail,
        QWidget#redbeamToolShelf, QWidget#redbeamMarkupToolShelf,
        QWidget#redbeamScopeActions,
        QWidget#redbeamDocumentControlRail, QWidget#redbeamScaleControlRail,
        QWidget#redbeamZoomControlRail { background:transparent; border:0; border-radius:8px; }
        QWidget#redbeamSaveState { background:transparent; }
        QLabel#redbeamSaveLabel { color:#9096a0; font-size:11px; }
        QWidget#redbeamQuantityBlocker { background:rgba(201,138,24,0.10); border:1px solid rgba(201,138,24,0.30); border-radius:7px; }
        QLabel#redbeamQuantityBlockerText { color:#5a6069; font-size:12px; background:transparent; border:0; }
        QToolButton#redbeamQuantityBlockerAction { color:#3b7de0; background:transparent; border:0; font-weight:600; padding:0 4px; }
        QLabel[estimateSectionTitle="true"] { color:#5a6069; }
        QLabel#redbeamEstimateBreadcrumb { color:#9096a0; font-size:11px; }
        QWidget#redbeamEstimates, QWidget#redbeamEstimateListPage, QWidget#redbeamEstimateOverviewPage,
        QWidget#redbeamEstimateScopePage, QWidget#redbeamEstimateEmptyState,
        QScrollArea#redbeamEstimateScopeScroll, QWidget#redbeamEstimateScopeBody,
        QScrollArea#redbeamEstimateScopeScroll > QWidget > QWidget { background:#f4f5f7; }
        QListWidget#redbeamEstimateList::item:hover,
        QListWidget#redbeamEstimatePinnedFiles::item:hover,
        QListWidget#redbeamEstimateScopeList::item:hover,
        QListWidget#redbeamScopeSpecificationsList::item:hover,
        QListWidget#redbeamScopeQuantitiesList::item:hover,
        QListWidget#redbeamScopeMarkupsList::item:hover { background:#e9eaee; }
        QListWidget#redbeamEstimateList::item:selected,
        QListWidget#redbeamEstimateScopeList::item:selected { color:#1b1d22; background:#e1e3e8; }
        QListWidget::item:hover, QTreeWidget::item:hover, QTreeView::item:hover { background:#e9eaee; }
        QListWidget::item:selected, QTreeWidget::item:selected, QTreeView::item:selected { color:#1b1d22; background:#e1e3e8; }
        QListWidget#redbeamScopeSpecificationsList::item,
        QListWidget#redbeamScopeQuantitiesList::item,
        QListWidget#redbeamScopeMarkupsList::item,
        QListWidget#redbeamScopeOutputsList::item { min-height:26px; border-top:0; }
        QComboBox#redbeamScopeMarkupGrouping {
            min-height:22px; max-height:22px; font-size:11px; color:#5a6069;
            padding:0 20px 0 8px; border:1px solid #e4e6ea; border-radius:5px; background:#ffffff;
        }
        QWidget#redbeamPagesHeader, QWidget#redbeamSearchPanel, QWidget#redbeamOutlineContainer { background:#f4f5f7; }
        QLabel#redbeamPagesTitle, QLabel#redbeamSearchTitle, QLabel#redbeamProjectFilesTitle {
            color:#5a6069; font-size:10px; font-weight:600;
        }
        QTabWidget#redbeamOutlineTabs::pane { border:0; top:0; background:#f4f5f7; }
        QTabWidget#redbeamOutlineTabs QTabBar::tab {
            color:#9096a0; background:transparent; border:0; border-bottom:2px solid transparent;
            border-radius:0; min-height:30px; padding:0 10px; font-size:12px; font-weight:500;
        }
        QTabWidget#redbeamOutlineTabs QTabBar::tab:hover { color:#5a6069; }
        QTabWidget#redbeamOutlineTabs QTabBar::tab:selected { color:#1b1d22; background:transparent; border-bottom:2px solid #1b1d22; }
        QWidget#redbeamOutlineContainer QLineEdit {
            min-height:28px; max-height:28px; background:#ebecef; border:1px solid #e4e6ea;
            border-radius:6px; padding:0 9px; font-size:12px; color:#1b1d22;
        }
        QWidget#redbeamOutlineContainer QLineEdit:focus { border-color:#3b7de0; }
        QWidget#redbeamOutlineContainer QListWidget { background:#f4f5f7; }
        QTreeView#redbeamContentsTree { background:#f4f5f7; color:#5a6069; }
        QTreeView#redbeamContentsTree::item { min-height:24px; border-radius:5px; padding:0 5px; }
        QTreeView#redbeamContentsTree::item:hover { background:#e9eaee; }
        QTreeView#redbeamContentsTree::item:selected { color:#1b1d22; background:#deeafb; }
        QListWidget#redbeamPdfSearchResults { background:#f4f5f7; }
        QListWidget#redbeamPdfSearchResults::item { color:#5a6069; border-bottom:1px solid #e9eaee; }
        QListWidget#redbeamPdfSearchResults::item:hover,
        QListWidget#redbeamPdfSearchResults::item:selected { background:#e9eaee; color:#1b1d22; }
        QSpinBox#redbeamBottomPageField {
            min-height:22px; max-height:22px; background:#ebecef; border:1px solid #e4e6ea;
            border-radius:5px; padding:0 5px; font-family:"IBM Plex Mono"; font-size:11px; color:#1b1d22;
        }
        QLabel#redbeamBottomZoom { font-family:"IBM Plex Mono"; font-size:11px; color:#5a6069; }
        QLabel#redbeamBottomPageCount { font-size:11px; color:#9096a0; }
        QToolButton#redbeamBottomScale { font-size:11px; }
        QLabel#redbeamSettingsSection { color:#5a6069; }
        QFrame[settingRow="true"], QFrame[settingsPanel="true"] { background:#ffffff; border:1px solid #e4e6ea; }
        QLabel#redbeamSettingTitle { color:#1b1d22; }
        QLabel#redbeamSettingDescription { color:#5a6069; }
        QLineEdit#redbeamCommandPaletteSearch { color:#1b1d22; background:transparent; border:0; border-bottom:1px solid #e4e6ea; border-radius:0; }
        QLineEdit#redbeamCommandPaletteSearch:focus { border-bottom-color:#e4e6ea; }
        QFrame#okularCommandPalette { background:#ffffff; border:1px solid #d2d5db; border-radius:10px; }
        QListWidget#redbeamCommandPaletteResults { background:#ffffff; }
        QListWidget#redbeamCommandPaletteResults QScrollBar:vertical { background:#ffffff; }
    )QSS");
    return style;
}

void apply(QWidget *root)
{
    if (!root) {
        return;
    }
    ensureRedbeamSystemFonts();
    if (qApp && qApp->font().family() != QLatin1String("Inter")) {
        QFont interFont(QStringLiteral("Inter"));
        interFont.setPointSizeF(9.75);
        qApp->setFont(interFont);
    }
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
        // Pixel-sized fonts report pointSizeF() == -1; never derive from it.
        if (font.pointSizeF() > 0.0) {
            font.setPointSizeF(font.pointSizeF() * 1.15);
        } else {
            font.setPixelSize(qRound(font.pixelSize() * 1.15));
        }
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
