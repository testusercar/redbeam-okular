/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamsettingsservice.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace
{
struct LegacyBinding {
    QString fileName;
    QString group;
    QString key;
};

LegacyBinding legacyBinding(const QString &id)
{
    static const QHash<QString, LegacyBinding> bindings{
        {QStringLiteral("general.hints"), {QStringLiteral("okularpartrc"), QStringLiteral("General"), QStringLiteral("ShowOSD")}},
        {QStringLiteral("general.recentProjectLimit"), {QStringLiteral("okularpartrc"), QStringLiteral("General"), QStringLiteral("MaxRecentItems")}},
        {QStringLiteral("appearance.canvasBackground"), {QStringLiteral("okularpartrc"), QStringLiteral("Document"), QStringLiteral("PaperColor")}},
        {QStringLiteral("appearance.scrollbars"), {QStringLiteral("okularpartrc"), QStringLiteral("PageView"), QStringLiteral("ShowScrollBars")}},
        {QStringLiteral("input.smoothScrolling"), {QStringLiteral("okularpartrc"), QStringLiteral("PageView"), QStringLiteral("SmoothScrolling")}},
        {QStringLiteral("input.continuousPages"), {QStringLiteral("okularpartrc"), QStringLiteral("PageView"), QStringLiteral("ViewContinuous")}},
        {QStringLiteral("input.viewMode"), {QStringLiteral("okularpartrc"), QStringLiteral("PageView"), QStringLiteral("ViewMode")}},
        {QStringLiteral("input.defaultZoom"), {QStringLiteral("okularpartrc"), QStringLiteral("Zoom"), QStringLiteral("CustomZoomFactor")}},
        {QStringLiteral("input.pageOverlap"), {QStringLiteral("okularpartrc"), QStringLiteral("PageView"), QStringLiteral("ScrollOverlap")}},
        {QStringLiteral("input.linkThumbnails"), {QStringLiteral("okularpartrc"), QStringLiteral("Nav Panel"), QStringLiteral("SyncThumbnailsViewport")}},
        {QStringLiteral("takeoff.markupAuthor"), {QStringLiteral("okularpartrc"), QStringLiteral("Identity"), QStringLiteral("IdentityAuthor")}},
        {QStringLiteral("takeoff.continuousTool"), {QStringLiteral("okularpartrc"), QStringLiteral("Reviews"), QStringLiteral("AnnotationContinuousMode")}},
        {QStringLiteral("files.changedPdfReview"), {QStringLiteral("okularpartrc"), QStringLiteral("General"), QStringLiteral("WatchFile")}},
        {QStringLiteral("files.embeddedNotices"), {QStringLiteral("okularpartrc"), QStringLiteral("General"), QStringLiteral("ShowEmbeddedContentMessages")}},
        {QStringLiteral("accessibility.linkHighlighting"), {QStringLiteral("okularpartrc"), QStringLiteral("Dlg Accessibility"), QStringLiteral("HighlightLinks")}},
        {QStringLiteral("accessibility.recolorEnabled"), {QStringLiteral("okularpartrc"), QStringLiteral("Document"), QStringLiteral("ChangeColors")}},
        {QStringLiteral("accessibility.colorMode"), {QStringLiteral("okularpartrc"), QStringLiteral("Document"), QStringLiteral("RenderMode")}},
        {QStringLiteral("accessibility.recolorForeground"), {QStringLiteral("okularpartrc"), QStringLiteral("Dlg Accessibility"), QStringLiteral("RecolorForeground")}},
        {QStringLiteral("accessibility.recolorBackground"), {QStringLiteral("okularpartrc"), QStringLiteral("Dlg Accessibility"), QStringLiteral("RecolorBackground")}},
        {QStringLiteral("accessibility.bwThreshold"), {QStringLiteral("okularpartrc"), QStringLiteral("Dlg Accessibility"), QStringLiteral("BWThreshold")}},
        {QStringLiteral("accessibility.bwContrast"), {QStringLiteral("okularpartrc"), QStringLiteral("Dlg Accessibility"), QStringLiteral("BWContrast")}},
        {QStringLiteral("advanced.memoryProfile"), {QStringLiteral("okularpartrc"), QStringLiteral("Core Performance"), QStringLiteral("MemoryLevel")}},
        {QStringLiteral("advanced.textAntialiasing"), {QStringLiteral("okularpartrc"), QStringLiteral("Core Performance"), QStringLiteral("TextAntialias")}},
        {QStringLiteral("advanced.graphicsAntialiasing"), {QStringLiteral("okularpartrc"), QStringLiteral("Core Performance"), QStringLiteral("GraphicsAntialias")}},
        {QStringLiteral("advanced.textHinting"), {QStringLiteral("okularpartrc"), QStringLiteral("Core Performance"), QStringLiteral("TextHinting")}},
        {QStringLiteral("advanced.thinLines"), {QStringLiteral("okular-generator-popplerrc"), QStringLiteral("General"), QStringLiteral("EnhanceThinLines")}},
        {QStringLiteral("advanced.overprint"), {QStringLiteral("okular-generator-popplerrc"), QStringLiteral("General"), QStringLiteral("OverprintPreviewEnabled")}},
        {QStringLiteral("advanced.printScaling"), {QStringLiteral("okular-generator-popplerrc"), QStringLiteral("PDF Printing"), QStringLiteral("PrintScaleMode")}},
    };
    return bindings.value(id);
}

QList<RedbeamSettingChoice> choices(std::initializer_list<std::pair<const char *, const char *>> values)
{
    QList<RedbeamSettingChoice> result;
    for (const auto &value : values) {
        result.append({QString::fromLatin1(value.first), QString::fromUtf8(value.second)});
    }
    return result;
}

RedbeamSettingDescriptor booleanSetting(const char *id,
                                        const char *category,
                                        const char *section,
                                        const char *title,
                                        const char *description,
                                        bool defaultValue,
                                        std::initializer_list<const char *> aliases = {})
{
    RedbeamSettingDescriptor descriptor;
    descriptor.id = QString::fromLatin1(id);
    descriptor.categoryId = QString::fromLatin1(category);
    descriptor.section = QString::fromUtf8(section);
    descriptor.title = QString::fromUtf8(title);
    descriptor.description = QString::fromUtf8(description);
    descriptor.type = RedbeamSettingType::Boolean;
    descriptor.defaultValue = defaultValue;
    for (const char *alias : aliases) descriptor.searchAliases.append(QString::fromUtf8(alias));
    return descriptor;
}

RedbeamSettingDescriptor actionSetting(const char *id,
                                       const char *category,
                                       const char *section,
                                       const char *title,
                                       const char *description,
                                       std::initializer_list<const char *> aliases = {})
{
    auto descriptor = booleanSetting(id, category, section, title, description, false, aliases);
    descriptor.type = RedbeamSettingType::Action;
    descriptor.defaultValue.clear();
    descriptor.explicitActionRequired = true;
    return descriptor;
}
}

RedbeamSettingsService *RedbeamSettingsService::instance()
{
    static RedbeamSettingsService service;
    return &service;
}

RedbeamSettingsService::RedbeamSettingsService(QObject *parent, const QString &settingsFile, bool runMigration)
    : QObject(parent)
    , m_isolatedStorage(!settingsFile.isEmpty())
{
    if (settingsFile.isEmpty()) {
        m_settings = std::make_unique<QSettings>();
    } else {
        m_settings = std::make_unique<QSettings>(settingsFile, QSettings::IniFormat);
    }
    buildRegistry();
    if (runMigration) migrateLegacySettings();
}

RedbeamSettingsService::~RedbeamSettingsService() = default;

void RedbeamSettingsService::buildRegistry()
{
    m_categories = {
        {QStringLiteral("general"), QStringLiteral("General"), QStringLiteral("settings-configure")},
        {QStringLiteral("appearance"), QStringLiteral("Appearance"), QStringLiteral("preferences-desktop-theme")},
        {QStringLiteral("input"), QStringLiteral("Input & Navigation"), QStringLiteral("input-mouse")},
        {QStringLiteral("takeoff"), QStringLiteral("Takeoff Defaults"), QStringLiteral("draw-freehand")},
        {QStringLiteral("files"), QStringLiteral("Files & Projects"), QStringLiteral("folder-documents")},
        {QStringLiteral("agent"), QStringLiteral("Agent & Privacy"), QStringLiteral("system-run")},
        {QStringLiteral("accessibility"), QStringLiteral("Accessibility"), QStringLiteral("preferences-desktop-accessibility")},
        {QStringLiteral("shortcuts"), QStringLiteral("Keyboard Shortcuts"), QStringLiteral("preferences-desktop-keyboard")},
        {QStringLiteral("advanced"), QStringLiteral("Advanced"), QStringLiteral("preferences-other")},
        {QStringLiteral("about"), QStringLiteral("About & Diagnostics"), QStringLiteral("help-about")},
    };

    m_descriptors = {
        booleanSetting("general.restoreProjectWindows", "general", "Startup", "Restore prior project windows", "Reopen project windows from the previous REDBEAM session.", true, {"startup", "session", "reopen"}),
        booleanSetting("general.hints", "general", "Behavior", "Show helpful status messages", "Show concise hints and status messages while working.", true, {"hints", "notifications", "OSD"}),
        {QStringLiteral("general.recentProjectLimit"), QStringLiteral("general"), QStringLiteral("Behavior"), QStringLiteral("Recent project limit"), QStringLiteral("Maximum number of projects retained in the recent-project list."), {QStringLiteral("history"), QStringLiteral("recent files")}, RedbeamSettingType::Integer, 10, {}, 0, 100, 1, false},
        {QStringLiteral("general.newProjectStartup"), QStringLiteral("general"), QStringLiteral("Startup"), QStringLiteral("New-project startup"), QStringLiteral("Choose what REDBEAM shows after a new project is created."), {QStringLiteral("welcome"), QStringLiteral("first screen")}, RedbeamSettingType::Choice, QStringLiteral("documents"), choices({{"documents", "Project documents"}, {"lastLocation", "Last project location"}, {"empty", "Empty workspace"}}), 0, 0, 1, false},

        {QStringLiteral("appearance.theme"), QStringLiteral("appearance"), QStringLiteral("Theme"), QStringLiteral("Application theme"), QStringLiteral("Use the Windows theme or choose a fixed light or dark appearance."), {QStringLiteral("dark"), QStringLiteral("night"), QStringLiteral("light"), QStringLiteral("system")}, RedbeamSettingType::Choice, QStringLiteral("system"), choices({{"system", "System"}, {"light", "Light"}, {"dark", "Dark"}}), 0, 0, 1, false},
        {QStringLiteral("appearance.applicationBackground"), QStringLiteral("appearance"), QStringLiteral("Colors"), QStringLiteral("Application background"), QStringLiteral("Background used by REDBEAM chrome and workspaces, never by source files or exports."), {QStringLiteral("chrome"), QStringLiteral("window background")}, RedbeamSettingType::Color, QStringLiteral("#171717"), {}, 0, 0, 1, false},
        {QStringLiteral("appearance.canvasBackground"), QStringLiteral("appearance"), QStringLiteral("Colors"), QStringLiteral("Canvas background"), QStringLiteral("Color shown around drawing pages. Source PDFs and exports are unchanged."), {QStringLiteral("paper"), QStringLiteral("page background")}, RedbeamSettingType::Color, QStringLiteral("#ffffff"), {}, 0, 0, 1, false},
        booleanSetting("appearance.scrollbars", "appearance", "Chrome", "Show scrollbars", "Show document and settings scrollbars.", true, {"scroll bar"}),
        booleanSetting("appearance.dimPageContent", "appearance", "Drawing preview", "Dim page content behind scope previews", "Fade source drawing content while computed scope layout previews are visible. This applies across REDBEAM, not to one scope.", false, {"dim PDF", "scope preview", "takeoff overlay"}),

        {QStringLiteral("input.deviceMode"), QStringLiteral("input"), QStringLiteral("Pointer"), QStringLiteral("Pointer input mode"), QStringLiteral("Tune gestures explicitly for a mouse or touchpad. New installations default to Mouse."), {QStringLiteral("trackpad"), QStringLiteral("touch pad"), QStringLiteral("mouse")}, RedbeamSettingType::Choice, QStringLiteral("mouse"), choices({{"mouse", "Mouse"}, {"touchpad", "Touchpad"}}), 0, 0, 1, false},
        booleanSetting("input.smoothScrolling", "input", "Navigation", "Smooth scrolling", "Animate document scrolling between positions.", true, {"scroll animation"}),
        booleanSetting("input.continuousPages", "input", "Navigation", "Continuous-page mode", "Lay drawing pages out in one continuously scrollable document.", true, {"continuous view", "page mode"}),
        {QStringLiteral("input.viewMode"),
         QStringLiteral("input"),
         QStringLiteral("Navigation"),
         QStringLiteral("Page layout"),
         QStringLiteral("Show one page at a time or lay out multiple pages. Single page keeps fewer pages loaded on large drawing sets."),
         {QStringLiteral("single page"), QStringLiteral("facing"), QStringLiteral("overview"), QStringLiteral("view mode")},
         RedbeamSettingType::Choice,
         QStringLiteral("single"),
         choices({{"single", "Single page"}, {"facing", "Facing pages"}, {"facingFirst", "Facing pages, centered first"}, {"overview", "Overview grid"}}),
         0,
         0,
         1,
         false},
        {QStringLiteral("input.defaultZoom"), QStringLiteral("input"), QStringLiteral("Navigation"), QStringLiteral("Default zoom"), QStringLiteral("Default zoom percentage used when a document does not have saved view state."), {QStringLiteral("magnification"), QStringLiteral("scale")}, RedbeamSettingType::Integer, 100, {}, 10, 500, 5, false},
        {QStringLiteral("input.pageOverlap"), QStringLiteral("input"), QStringLiteral("Navigation"), QStringLiteral("Page overlap"), QStringLiteral("Percentage of the previous view retained when moving by a screenful."), {QStringLiteral("scroll overlap")}, RedbeamSettingType::Integer, 10, {}, 0, 50, 1, false},
        booleanSetting("input.linkThumbnails", "input", "Navigation", "Link thumbnails to the current page", "Keep the thumbnail strip aligned with the page visible on the canvas.", true, {"thumbnail sync", "page linking"}),

        {QStringLiteral("takeoff.newProjectUnits"), QStringLiteral("takeoff"), QStringLiteral("Units"), QStringLiteral("New-project unit behavior"), QStringLiteral("Ask for units when creating each project while remembering the previous answer."), {QStringLiteral("imperial"), QStringLiteral("metric"), QStringLiteral("remember last")}, RedbeamSettingType::Choice, QStringLiteral("askRememberLast"), choices({{"askRememberLast", "Ask each time; remember last answer"}, {"imperial", "Imperial"}, {"metric", "Metric"}}), 0, 0, 1, false},
        booleanSetting("takeoff.allowUnscopedMarkup", "takeoff", "Markups", "Allow unscoped markup", "Allow markup before a scope is selected and flag it clearly for later assignment.", true, {"unassigned", "scope"}),
        {QStringLiteral("takeoff.markupAuthor"), QStringLiteral("takeoff"), QStringLiteral("Markups"), QStringLiteral("Markup author"), QStringLiteral("Name recorded on newly created markups."), {QStringLiteral("annotation author"), QStringLiteral("review author")}, RedbeamSettingType::String, QString(), {}, 0, 0, 1, false},
        booleanSetting("takeoff.continuousTool", "takeoff", "Tools", "Keep takeoff tool active", "Continue using the selected markup or measurement preset after placing an item.", true, {"continuous annotation", "repeat tool"}),
        {QStringLiteral("takeoff.favoritePresets"), QStringLiteral("takeoff"), QStringLiteral("Tools"), QStringLiteral("Favorite presets"), QStringLiteral("Curated markup and measurement presets shown first in takeoff tools."), {QStringLiteral("annotation favorites"), QStringLiteral("measurement favorites")}, RedbeamSettingType::String, QStringLiteral("length,area,count,highlighter,note"), {}, 0, 0, 1, false},

        {QStringLiteral("files.supportedFormats"), QStringLiteral("files"), QStringLiteral("Supported files"), QStringLiteral("Official viewer formats"), QStringLiteral("REDBEAM opens PDF, PNG, JPEG, and TIFF. Other project files remain visible and open externally."), {QStringLiteral("mime"), QStringLiteral("extensions"), QStringLiteral("images")}, RedbeamSettingType::Action, QVariant(), {}, 0, 0, 1, true},
        booleanSetting("files.changedPdfReview", "files", "Source monitoring", "Review changed PDFs before reload", "Detect changed project PDFs and require review before replacing the open source.", true, {"watch file", "external changes", "reload"}),
        booleanSetting("files.embeddedNotices", "files", "PDF inspection", "Show embedded-content notices", "Show notices for forms, attachments, and existing digital signatures.", true, {"forms", "attachments", "signatures"}),
        {QStringLiteral("files.sourceHandling"), QStringLiteral("files"), QStringLiteral("Source files"), QStringLiteral("Source-file handling"), QStringLiteral("Choose whether imported drawings remain linked or are copied into the project."), {QStringLiteral("copy files"), QStringLiteral("linked files")}, RedbeamSettingType::Choice, QStringLiteral("ask"), choices({{"ask", "Ask for each source"}, {"link", "Keep linked"}, {"copy", "Copy into project"}}), 0, 0, 1, false},
        {QStringLiteral("agent.provider"), QStringLiteral("agent"), QStringLiteral("Provider"), QStringLiteral("Agent provider"), QStringLiteral("Provider used for REDBEAM project assistance."), {QStringLiteral("Codex"), QStringLiteral("Claude"), QStringLiteral("AI")}, RedbeamSettingType::Choice, QStringLiteral("codex"), choices({{"codex", "Codex"}, {"claude", "Claude API"}}), 0, 0, 1, false},
        {QStringLiteral("agent.authentication"), QStringLiteral("agent"), QStringLiteral("Provider"), QStringLiteral("Authentication"), QStringLiteral("Sign-in method supported by the selected provider. Credentials stay in Windows Credential Manager."), {QStringLiteral("API key"), QStringLiteral("ChatGPT sign in"), QStringLiteral("credential")}, RedbeamSettingType::Action, QVariant(), {}, 0, 0, 1, true},
        {QStringLiteral("agent.model"), QStringLiteral("agent"), QStringLiteral("Provider"), QStringLiteral("Model"), QStringLiteral("Model used for new project-assistant messages."), {QStringLiteral("AI model")}, RedbeamSettingType::String, QString(), {}, 0, 0, 1, false},
        {QStringLiteral("agent.connectionStatus"), QStringLiteral("agent"), QStringLiteral("Provider"), QStringLiteral("Connection status"), QStringLiteral("View or refresh the active provider connection."), {QStringLiteral("signed in"), QStringLiteral("online")}, RedbeamSettingType::Action, QVariant(), {}, 0, 0, 1, true},
        booleanSetting("agent.evaluationHistory", "agent", "Privacy", "Store evaluation history", "Store local acceptance, rejection, and revision outcomes for quality evaluation.", false, {"feedback history", "privacy"}),
        {QStringLiteral("agent.defaultContext"), QStringLiteral("agent"), QStringLiteral("Privacy"), QStringLiteral("Default chat context"), QStringLiteral("Start each message with the current document. The composer can choose all open documents or explicit @file mentions."), {QStringLiteral("current document"), QStringLiteral("all documents"), QStringLiteral("@file"), QStringLiteral("AI context")}, RedbeamSettingType::Choice, QStringLiteral("currentDocument"), choices({{"currentDocument", "Current document"}, {"allOpenDocuments", "All currently open documents"}}), 0, 0, 1, false},

        booleanSetting("accessibility.recolorEnabled", "accessibility", "Color", "Enable document recoloring", "Apply an accessible viewing color mode without modifying source PDFs or exports.", false, {"color mode", "dark PDF", "night"}),
        {QStringLiteral("accessibility.colorMode"), QStringLiteral("accessibility"), QStringLiteral("Color"), QStringLiteral("Contrast and color mode"), QStringLiteral("Select the transformation used when document recoloring is enabled."), {QStringLiteral("invert"), QStringLiteral("black white"), QStringLiteral("contrast")}, RedbeamSettingType::Choice, QStringLiteral("inverted"), choices({{"inverted", "Invert colors"}, {"paper", "Paper color"}, {"recolor", "Custom recolor"}, {"blackWhite", "Black and white"}, {"invertLightness", "Invert lightness"}}), 0, 0, 1, false},
        booleanSetting("accessibility.linkHighlighting", "accessibility", "Color", "Highlight links", "Visually emphasize links in PDF pages.", false, {"URL", "hyperlink"}),
        {QStringLiteral("accessibility.recolorForeground"), QStringLiteral("accessibility"), QStringLiteral("Color"), QStringLiteral("Recolor foreground"), QStringLiteral("Foreground used by the custom recolor mode."), {QStringLiteral("text color")}, RedbeamSettingType::Color, QStringLiteral("#600000"), {}, 0, 0, 1, false},
        {QStringLiteral("accessibility.recolorBackground"), QStringLiteral("accessibility"), QStringLiteral("Color"), QStringLiteral("Recolor background"), QStringLiteral("Background used by the custom recolor mode."), {QStringLiteral("page color")}, RedbeamSettingType::Color, QStringLiteral("#f0f0f0"), {}, 0, 0, 1, false},
        {QStringLiteral("accessibility.bwThreshold"), QStringLiteral("accessibility"), QStringLiteral("Color"), QStringLiteral("Black-and-white threshold"), QStringLiteral("Threshold used by black-and-white viewing mode."), {QStringLiteral("monochrome")}, RedbeamSettingType::Integer, 127, {}, 2, 253, 1, false},
        {QStringLiteral("accessibility.bwContrast"), QStringLiteral("accessibility"), QStringLiteral("Color"), QStringLiteral("Black-and-white contrast"), QStringLiteral("Contrast used by black-and-white viewing mode."), {QStringLiteral("monochrome")}, RedbeamSettingType::Integer, 2, {}, 2, 6, 1, false},
        booleanSetting("accessibility.reducedMotion", "accessibility", "Interaction", "Reduced motion", "Reduce non-essential animation and smooth movement.", false, {"animation"}),
        booleanSetting("accessibility.visibleFocus", "accessibility", "Interaction", "Always show keyboard focus", "Keep a strong focus indicator visible during keyboard navigation.", true, {"focus ring", "keyboard"}),
        booleanSetting("accessibility.screenReader", "accessibility", "Interaction", "Enhanced screen-reader descriptions", "Use expanded control and document descriptions for assistive technology.", true, {"narrator", "assistive technology"}),
        {QStringLiteral("accessibility.windowsScaling"), QStringLiteral("accessibility"), QStringLiteral("Windows"), QStringLiteral("Windows text and display scaling"), QStringLiteral("REDBEAM follows Windows scaling from 100% through 200%; change it in Windows Settings."), {QStringLiteral("DPI"), QStringLiteral("125%"), QStringLiteral("150%"), QStringLiteral("200%")}, RedbeamSettingType::Action, QVariant(), {}, 0, 0, 1, true},

        actionSetting("shortcuts.commandTable", "shortcuts", "Commands", "Command shortcuts", "Search commands, edit overrides, and identify shortcut conflicts.", {"hotkeys", "key bindings"}),
        actionSetting("shortcuts.resetAll", "shortcuts", "Commands", "Reset all shortcuts", "Remove all shortcut overrides and restore REDBEAM defaults."),

        {QStringLiteral("advanced.thinLines"), QStringLiteral("advanced"), QStringLiteral("PDF rendering"), QStringLiteral("Thin-line enhancement"), QStringLiteral("Improve visibility of very thin vector lines in PDF drawings."), {QStringLiteral("hairline")}, RedbeamSettingType::Choice, QStringLiteral("no"), choices({{"no", "Off"}, {"solid", "Solid"}, {"shape", "Shape"}}), 0, 0, 1, false},
        {QStringLiteral("advanced.overprint"), QStringLiteral("advanced"), QStringLiteral("PDF rendering"), QStringLiteral("Overprint preview"), QStringLiteral("Control overprint simulation when inspecting PDFs."), {QStringLiteral("print production")}, RedbeamSettingType::Choice, QStringLiteral("automatic"), choices({{"automatic", "Automatic"}, {"always", "Always"}, {"never", "Never"}}), 0, 0, 1, false},
        {QStringLiteral("advanced.printScaling"), QStringLiteral("advanced"), QStringLiteral("Printing"), QStringLiteral("Default print scaling"), QStringLiteral("Default scaling applied when printing drawings."), {QStringLiteral("fit page"), QStringLiteral("actual size")}, RedbeamSettingType::Choice, QStringLiteral("fitPrintable"), choices({{"fitPrintable", "Fit to printable area"}, {"fitPage", "Fit to page"}, {"none", "Actual size"}}), 0, 0, 1, false},
        {QStringLiteral("advanced.memoryProfile"), QStringLiteral("advanced"), QStringLiteral("Performance"), QStringLiteral("Cache and memory profile"), QStringLiteral("Balance drawing cache size against memory use."), {QStringLiteral("performance"), QStringLiteral("RAM")}, RedbeamSettingType::Choice, QStringLiteral("normal"), choices({{"low", "Low"}, {"normal", "Normal"}, {"aggressive", "Aggressive"}, {"greedy", "Maximum cache"}}), 0, 0, 1, false},
        booleanSetting("advanced.textAntialiasing", "advanced", "Rendering", "Text antialiasing", "Smooth text edges in the viewer.", true),
        booleanSetting("advanced.graphicsAntialiasing", "advanced", "Rendering", "Graphics antialiasing", "Smooth vector drawing edges in the viewer.", true),
        booleanSetting("advanced.textHinting", "advanced", "Rendering", "Text hinting", "Align rendered text to the display pixel grid.", false),
        {QStringLiteral("advanced.fileMonitoring"), QStringLiteral("advanced"), QStringLiteral("Troubleshooting"), QStringLiteral("File-monitoring detail"), QStringLiteral("Choose how aggressively REDBEAM watches linked source PDFs."), {QStringLiteral("watcher"), QStringLiteral("reload")}, RedbeamSettingType::Choice, QStringLiteral("balanced"), choices({{"conservative", "Conservative"}, {"balanced", "Balanced"}, {"responsive", "Responsive"}}), 0, 0, 1, false},
        booleanSetting("advanced.chatEnabled", "advanced", "Preview features", "Enable project chat panel", "Show the retired Chat tab in the estimates workspace. Requires reopening the project window.", false, {"assistant", "codex", "ai chat"}),
        actionSetting("advanced.resetAll", "advanced", "Reset", "Reset all preferences", "Restore application preferences without deleting projects, recent projects, credentials, or project data.", {"factory defaults"}),

        actionSetting("about.systemInformation", "about", "REDBEAM", "System information", "Copy REDBEAM version, build, architecture, Windows, and supported-format information."),
        actionSetting("about.openLogs", "about", "Diagnostics", "Open logs", "Open the REDBEAM diagnostics log folder.", {"log files"}),
        actionSetting("about.runDiagnostics", "about", "Diagnostics", "Run diagnostics", "Create a fresh diagnostic snapshot without including credentials.", {"troubleshoot"}),
        actionSetting("about.licenses", "about", "Legal", "Open-source licenses", "Review third-party notices, source offers, and open-source licenses.", {"third party notices"}),
    };
}

const QList<RedbeamSettingsCategory> &RedbeamSettingsService::categories() const
{
    return m_categories;
}

const QList<RedbeamSettingDescriptor> &RedbeamSettingsService::descriptors() const
{
    return m_descriptors;
}

QList<RedbeamSettingDescriptor> RedbeamSettingsService::descriptorsForCategory(const QString &categoryId) const
{
    QList<RedbeamSettingDescriptor> result;
    for (const auto &descriptor : m_descriptors) {
        if (descriptor.categoryId == categoryId) result.append(descriptor);
    }
    return result;
}

const RedbeamSettingDescriptor *RedbeamSettingsService::descriptor(const QString &settingId) const
{
    for (const auto &descriptor : m_descriptors) {
        if (descriptor.id == settingId) return &descriptor;
    }
    return nullptr;
}

QString RedbeamSettingsService::storageKey(const QString &settingId) const
{
    return QStringLiteral("Redbeam/AppSettings/%1").arg(settingId);
}

QVariant RedbeamSettingsService::value(const QString &settingId) const
{
    const auto *setting = descriptor(settingId);
    if (!setting || setting->type == RedbeamSettingType::Action) return {};
    return m_settings->value(storageKey(settingId), setting->defaultValue);
}

bool RedbeamSettingsService::hasExplicitValue(const QString &settingId) const
{
    return m_settings->contains(storageKey(settingId));
}

QVariant RedbeamSettingsService::normalizedValue(const RedbeamSettingDescriptor &descriptor, const QVariant &candidate, bool *valid) const
{
    *valid = true;
    if (descriptor.id == QLatin1String("takeoff.favoritePresets")) {
        const QSet<QString> allowed{
            QStringLiteral("length"),
            QStringLiteral("area"),
            QStringLiteral("count"),
            QStringLiteral("highlighter"),
            QStringLiteral("note"),
        };
        QStringList normalized;
        for (const QString &id : candidate.toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString trimmed = id.trimmed();
            if (!allowed.contains(trimmed)) {
                *valid = false;
                return {};
            }
            if (!normalized.contains(trimmed)) normalized.append(trimmed);
        }
        return normalized.join(QLatin1Char(','));
    }
    switch (descriptor.type) {
    case RedbeamSettingType::Boolean:
        return candidate.toBool();
    case RedbeamSettingType::Integer: {
        bool ok = false;
        const int number = candidate.toInt(&ok);
        *valid = ok && number >= descriptor.minimum && number <= descriptor.maximum;
        return number;
    }
    case RedbeamSettingType::String:
        return candidate.toString().trimmed();
    case RedbeamSettingType::Choice: {
        const QString value = candidate.toString();
        *valid = std::any_of(descriptor.choices.cbegin(), descriptor.choices.cend(), [&](const auto &choice) { return choice.value == value; });
        return value;
    }
    case RedbeamSettingType::Color: {
        const QColor color(candidate.toString());
        *valid = color.isValid();
        return color.name(QColor::HexRgb);
    }
    case RedbeamSettingType::Action:
        *valid = false;
        return {};
    }
    *valid = false;
    return {};
}

bool RedbeamSettingsService::syncOrRollback(const QString &key, const QVariant &oldValue, bool hadOldValue, QString *errorMessage)
{
    m_settings->sync();
    if (m_settings->status() == QSettings::NoError) return true;
    if (hadOldValue) m_settings->setValue(key, oldValue);
    else m_settings->remove(key);
    m_settings->sync();
    if (errorMessage) *errorMessage = QStringLiteral("REDBEAM could not save this preference. The previous value was restored.");
    return false;
}

bool RedbeamSettingsService::setValue(const QString &settingId, const QVariant &candidate, QString *errorMessage)
{
    const auto *setting = descriptor(settingId);
    if (!setting || setting->type == RedbeamSettingType::Action) {
        if (errorMessage) *errorMessage = QStringLiteral("This setting is not writable.");
        return false;
    }
    bool valid = false;
    const QVariant normalized = normalizedValue(*setting, candidate, &valid);
    if (!valid) {
        if (errorMessage) *errorMessage = QStringLiteral("The selected value is not valid for this setting.");
        return false;
    }
    const QString key = storageKey(settingId);
    const bool hadOldValue = m_settings->contains(key);
    const QVariant oldValue = m_settings->value(key);
    if (value(settingId) == normalized) return true;
    m_settings->setValue(key, normalized);
    if (!syncOrRollback(key, oldValue, hadOldValue, errorMessage)) return false;
    mirrorLegacyValue(settingId, normalized);
    Q_EMIT settingChanged(settingId, normalized);
    return true;
}

bool RedbeamSettingsService::resetCategory(const QString &categoryId, QString *errorMessage)
{
    if (categoryId == QLatin1String("shortcuts")) {
        const QStringList commandIds = shortcutOverrideIds();
        for (const QString &commandId : commandIds) {
            if (!resetShortcutOverride(commandId, errorMessage)) return false;
        }
    }
    const auto settings = descriptorsForCategory(categoryId);
    for (const auto &setting : settings) {
        if (setting.type == RedbeamSettingType::Action) continue;
        const QString key = storageKey(setting.id);
        if (m_settings->contains(key)) {
            const QVariant oldValue = m_settings->value(key);
            m_settings->remove(key);
            if (!syncOrRollback(key, oldValue, true, errorMessage)) return false;
        }
        mirrorLegacyValue(setting.id, setting.defaultValue);
        Q_EMIT settingChanged(setting.id, setting.defaultValue);
    }
    return true;
}

bool RedbeamSettingsService::resetAll(QString *errorMessage)
{
    for (const auto &category : m_categories) {
        if (category.id == QLatin1String("shortcuts")) continue;
        if (!resetCategory(category.id, errorMessage)) return false;
    }
    const QStringList commandIds = shortcutOverrideIds();
    for (const QString &commandId : commandIds) {
        if (!resetShortcutOverride(commandId, errorMessage)) return false;
    }
    Q_EMIT settingsReset();
    return true;
}

QString RedbeamSettingsService::shortcutStorageKey(const QString &commandId) const
{
    return QStringLiteral("Redbeam/AppSettings/ShortcutOverrides/%1").arg(commandId);
}

QString RedbeamSettingsService::shortcutOverride(const QString &commandId) const
{
    return m_settings->value(shortcutStorageKey(commandId)).toString();
}

QStringList RedbeamSettingsService::shortcutOverrideIds() const
{
    m_settings->beginGroup(QStringLiteral("Redbeam/AppSettings/ShortcutOverrides"));
    const QStringList ids = m_settings->childKeys();
    m_settings->endGroup();
    return ids;
}

bool RedbeamSettingsService::setShortcutOverride(const QString &commandId, const QString &portableSequence, QString *errorMessage)
{
    if (commandId.trimmed().isEmpty()) {
        if (errorMessage) *errorMessage = QStringLiteral("The command does not have a stable identifier.");
        return false;
    }
    const QString key = shortcutStorageKey(commandId);
    const bool hadOldValue = m_settings->contains(key);
    const QVariant oldValue = m_settings->value(key);
    m_settings->setValue(key, portableSequence);
    if (!syncOrRollback(key, oldValue, hadOldValue, errorMessage)) return false;
    Q_EMIT settingChanged(QStringLiteral("shortcuts.override.%1").arg(commandId), portableSequence);
    return true;
}

bool RedbeamSettingsService::resetShortcutOverride(const QString &commandId, QString *errorMessage)
{
    const QString key = shortcutStorageKey(commandId);
    if (!m_settings->contains(key)) return true;
    const QVariant oldValue = m_settings->value(key);
    m_settings->remove(key);
    if (!syncOrRollback(key, oldValue, true, errorMessage)) return false;
    Q_EMIT settingChanged(QStringLiteral("shortcuts.override.%1").arg(commandId), QString());
    return true;
}

int RedbeamSettingsService::schemaVersion() const
{
    return m_settings->value(QStringLiteral("Redbeam/AppSettings/schemaVersion"), 0).toInt();
}

QVariant RedbeamSettingsService::legacyValue(const QString &settingId, bool *found) const
{
    *found = false;
    if (settingId == QLatin1String("agent.provider")) {
        const QString key = QStringLiteral("Redbeam/Providers/active");
        if (m_settings->contains(key)) {
            *found = true;
            return m_settings->value(key);
        }
    }
    if (settingId == QLatin1String("agent.evaluationHistory")) {
        const QString key = QStringLiteral("Redbeam/Evaluation/optIn");
        if (m_settings->contains(key)) {
            *found = true;
            return m_settings->value(key);
        }
    }
    if (settingId == QLatin1String("agent.model")) {
        const QString provider = m_settings->value(QStringLiteral("Redbeam/Providers/active"), QStringLiteral("codex")).toString();
        const QString key = QStringLiteral("Redbeam/Providers/%1/model").arg(provider);
        if (m_settings->contains(key)) {
            *found = true;
            return m_settings->value(key);
        }
    }

    const LegacyBinding binding = legacyBinding(settingId);
    if (m_isolatedStorage) return {};
    if (binding.key.isEmpty()) return {};
    QString path = binding.fileName;
    if (!QDir::isAbsolutePath(path)) path = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QLatin1Char('/') + path;
    const KConfigGroup group(KSharedConfig::openConfig(path), binding.group);
    if (!group.hasKey(binding.key)) return {};
    *found = true;
    return group.readEntry(binding.key, QVariant());
}

void RedbeamSettingsService::migrateLegacySettings()
{
    if (schemaVersion() >= CurrentSchemaVersion) return;
    for (const auto &setting : m_descriptors) {
        if (setting.type == RedbeamSettingType::Action || m_settings->contains(storageKey(setting.id))) continue;
        bool found = false;
        const QVariant oldValue = legacyValue(setting.id, &found);
        if (!found) continue;
        bool valid = false;
        QVariant normalized = normalizedValue(setting, oldValue, &valid);

        // KConfig enums are often stored as their historic display names or
        // numeric indexes. Convert only retained values; retired keys are left
        // untouched and deliberately not migrated.
        if (!valid && setting.type == RedbeamSettingType::Choice) {
            const QString folded = oldValue.toString().remove(QLatin1Char(' ')).toLower();
            for (const auto &choice : setting.choices) {
                QString foldedValue = choice.value;
                QString foldedLabel = choice.label;
                if (foldedValue.remove(QLatin1Char(' ')).toLower() == folded || foldedLabel.remove(QLatin1Char(' ')).toLower() == folded) {
                    normalized = choice.value;
                    valid = true;
                    break;
                }
            }
            if (!valid) {
                bool indexOk = false;
                const int index = oldValue.toInt(&indexOk);
                if (indexOk && index >= 0 && index < setting.choices.size()) {
                    normalized = setting.choices.at(index).value;
                    valid = true;
                }
            }
        }
        if (valid) m_settings->setValue(storageKey(setting.id), normalized);
    }
    m_settings->setValue(QStringLiteral("Redbeam/AppSettings/schemaVersion"), CurrentSchemaVersion);
    m_settings->sync();
}

void RedbeamSettingsService::mirrorLegacyValue(const QString &settingId, const QVariant &value)
{
    if (settingId == QLatin1String("agent.provider")) {
        m_settings->setValue(QStringLiteral("Redbeam/Providers/active"), value);
        m_settings->sync();
        return;
    }
    if (settingId == QLatin1String("agent.evaluationHistory")) {
        m_settings->setValue(QStringLiteral("Redbeam/Evaluation/optIn"), value);
        m_settings->sync();
        return;
    }
    if (settingId == QLatin1String("agent.model")) {
        const QString provider = this->value(QStringLiteral("agent.provider")).toString();
        m_settings->setValue(QStringLiteral("Redbeam/Providers/%1/model").arg(provider), value);
        m_settings->sync();
        return;
    }

    const LegacyBinding binding = legacyBinding(settingId);
    if (m_isolatedStorage) return;
    if (binding.key.isEmpty()) return;
    QString path = binding.fileName;
    if (!QDir::isAbsolutePath(path)) path = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QLatin1Char('/') + path;
    const KSharedConfigPtr config = KSharedConfig::openConfig(path);
    KConfigGroup group(config, binding.group);
    QVariant legacy = value;
    if (settingId == QLatin1String("advanced.memoryProfile")
        || settingId == QLatin1String("advanced.thinLines")
        || settingId == QLatin1String("advanced.overprint")
        || settingId == QLatin1String("accessibility.colorMode")) {
        QString text = value.toString();
        text[0] = text[0].toUpper();
        legacy = text;
    } else if (settingId == QLatin1String("advanced.textAntialiasing")
               || settingId == QLatin1String("advanced.graphicsAntialiasing")
               || settingId == QLatin1String("advanced.textHinting")) {
        legacy = value.toBool() ? QStringLiteral("Enabled") : QStringLiteral("Disabled");
    } else if (settingId == QLatin1String("advanced.printScaling")) {
        const QString text = value.toString();
        legacy = text == QLatin1String("fitPrintable") ? 0 : text == QLatin1String("fitPage") ? 1 : 2;
    } else if (settingId == QLatin1String("input.viewMode")) {
        // Okular stores the ViewMode enum by name.
        const QString text = value.toString();
        legacy = text == QLatin1String("facing")            ? QStringLiteral("Facing")
                 : text == QLatin1String("facingFirst")     ? QStringLiteral("FacingFirstCentered")
                 : text == QLatin1String("overview")        ? QStringLiteral("Summary")
                                                            : QStringLiteral("Single");
    }
    group.writeEntry(binding.key, legacy);
    config->sync();
}
