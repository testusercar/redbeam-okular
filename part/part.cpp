/*
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2002 Chris Cheney <ccheney@cheney.cx>
    SPDX-FileCopyrightText: 2002 Malcolm Hunter <malcolm.hunter@gmx.co.uk>
    SPDX-FileCopyrightText: 2003-2004 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2003 Daniel Molkentin <molkentin@kde.org>
    SPDX-FileCopyrightText: 2003 Andy Goossens <andygoossens@telenet.be>
    SPDX-FileCopyrightText: 2003 Dirk Mueller <mueller@kde.org>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2004 Dominique Devriese <devriese@kde.org>
    SPDX-FileCopyrightText: 2004 Christoph Cullmann <crossfire@babylon2k.de>
    SPDX-FileCopyrightText: 2004 Henrique Pinto <stampede@coltec.ufmg.br>
    SPDX-FileCopyrightText: 2004 Waldo Bastian <bastian@kde.org>
    SPDX-FileCopyrightText: 2004-2008 Albert Astals Cid <aacid@kde.org>
    SPDX-FileCopyrightText: 2004 Antti Markus <antti.markus@starman.ee>

    Work sponsored by the LiMux project of the city of Munich:
    SPDX-FileCopyrightText: 2017 Klarälvdalens Datakonsult AB a KDAB Group company <info@kdab.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "part.h"
#include "../redbeam/redbeamprojectsession.h"
#include "redbeamannotationadapter.h"
#include "redbeamicons.h"

#include "config-okular.h"

// qt/kde includes
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QDateTime>
#if HAVE_DBUS
#include <QDBusConnection>
#endif // HAVE_DBUS
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFontMetrics>
#include <QGraphicsDropShadowEffect>
#include <QHideEvent>
#include <QHash>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMimeDatabase>
#include <QPainter>
#include <QPrintDialog>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QPointer>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTemporaryFile>
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QWindow>

#include <KAboutPluginDialog>
#include <KActionCollection>
#include <KActionMenu>
#include <KBookmarkAction>
#include <KColorSchemeManager>
#include <KColorSchemeMenu>
#include <KCompressionDevice>
#include <KDirWatch>
#include <KFilterBase>
#include <KHamburgerMenu>
#include <KIO/FileCopyJob>
#include <KIO/Global>
#include <KIO/OpenFileManagerWindowJob>
#include <KIO/StatJob>
#include <KJobWidgets>
#include <KMainWindow>
#include <KMessageBox>
#include <KParts/GUIActivateEvent>
#include <KPasswordDialog>
#include <KPluginMetaData>
#include <KSharedDataCache>
#include <KStandardShortcut>
#include <KToggleAction>
#include <KToggleFullScreenAction>
#include <KToolBar>
#if HAVE_KWALLET
#include <KWallet>
#endif
#include <KXMLGUIClient>
#include <KXMLGUIFactory>

#if HAVE_PURPOSE
#include <Purpose/AlternativesModel>
#include <Purpose/Menu>
#include <purpose_version.h>
#endif

// local includes
#include "aboutdata.h"
#include "bookmarklist.h"
#include "core/action.h"
#include "core/annotations.h"
#include "core/bookmarkmanager.h"
#include "core/document_p.h"
#include "core/form.h"
#include "core/generator.h"
#include "core/page.h"
#include "core/printoptionswidget.h"
#include "core/utils.h"
#include "drawingtoolactions.h"
#include "embeddedfilesdialog.h"
#include "extensions.h"
#include "fileprinterpreview.h"
#include "findbar.h"
#include "gui/signatureguiutils.h"
#include "layers.h"
#include "minibar.h"
#include "okmenutitle.h"
#include "pagesizelabel.h"
#include "pageview.h"
#include "pageviewannotator.h"
#include "preferencesdialog.h"
#include "presentationwidget.h"
#include "propertiesdialog.h"
#include "redbeamautomationbridge.h"
#include "redbeamperflog.h"
#include "redbeamscalecontext.h"
#include "redbeamscopehud.h"
#include "redbeamscopepanel.h"
#include "../redbeam/redbeamsettingsservice.h"
#include "searchwidget.h"
#include "settings.h"
#include "side_reviews.h"
#include "sidebar.h"
#include "signaturepanel.h"
#include "thumbnaillist.h"
#include "toc.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

#ifdef OKULAR_KEEP_FILE_OPEN
class FileKeeper
{
public:
    FileKeeper()
        : m_handle(nullptr)
    {
    }

    ~FileKeeper()
    {
    }

    void open(const QString &path)
    {
        if (!m_handle)
            m_handle = std::fopen(QFile::encodeName(path).constData(), "r");
    }

    void close()
    {
        if (m_handle) {
            int ret = std::fclose(m_handle);
            Q_UNUSED(ret)
            m_handle = nullptr;
        }
    }

    QTemporaryFile *copyToTemporary() const
    {
        if (!m_handle)
            return nullptr;

        QTemporaryFile *retFile = new QTemporaryFile;
        retFile->open();

        std::rewind(m_handle);
        do {
            int c = std::fgetc(m_handle);
            if (c == EOF)
                break;
            if (!retFile->putChar((char)c))
                break;
        } while (!feof(m_handle));

        retFile->flush();

        return retFile;
    }

private:
    std::FILE *m_handle;
};
#endif

K_PLUGIN_FACTORY_WITH_JSON(OkularPartFactory, "okular_part.json", registerPlugin<Okular::Part>();)

static QAction *actionForExportFormat(const Okular::ExportFormat &format, QObject *parent = Q_NULLPTR)
{
    QAction *act = new QAction(format.description(), parent);
    if (!format.icon().isNull()) {
        act->setIcon(format.icon());
    }
    return act;
}

static KCompressionDevice::CompressionType compressionTypeFor(const QString &mime_to_check)
{
    // The compressedMimeMap is here in case you have a very old shared mime database
    // that doesn't have inheritance info for things like gzeps, etc
    // Otherwise the "is()" calls below are just good enough
    static QHash<QString, KCompressionDevice::CompressionType> compressedMimeMap;
    static bool supportBzip = false;
    static bool supportXz = false;
    static bool supportZstd = false;

    const QString app_gzip(QStringLiteral("application/x-gzip"));
    const QString app_bzip(QStringLiteral("application/x-bzip"));
    const QString app_xz(QStringLiteral("application/x-xz"));
    const QString app_zstd(QStringLiteral("application/zstd"));
    if (compressedMimeMap.isEmpty()) {
        std::unique_ptr<KFilterBase> f;
        compressedMimeMap[QStringLiteral("image/x-gzeps")] = KCompressionDevice::GZip;
        // check we can read bzip2-compressed files
        f.reset(KCompressionDevice::filterForCompressionType(KCompressionDevice::BZip2));
        if (f.get()) {
            supportBzip = true;
            compressedMimeMap[QStringLiteral("application/x-bzpdf")] = KCompressionDevice::BZip2;
            compressedMimeMap[QStringLiteral("application/x-bzpostscript")] = KCompressionDevice::BZip2;
            compressedMimeMap[QStringLiteral("application/x-bzdvi")] = KCompressionDevice::BZip2;
            compressedMimeMap[QStringLiteral("image/x-bzeps")] = KCompressionDevice::BZip2;
        }
        // check if we can read XZ-compressed files
        f.reset(KCompressionDevice::filterForCompressionType(KCompressionDevice::Xz));
        if (f.get()) {
            supportXz = true;
        }
        // check if we can read zstd-compressed files
        f.reset(KCompressionDevice::filterForCompressionType(KCompressionDevice::Zstd));
        if (f.get()) {
            supportZstd = true;
        }
    }
    QHash<QString, KCompressionDevice::CompressionType>::const_iterator it = compressedMimeMap.constFind(mime_to_check);
    if (it != compressedMimeMap.constEnd()) {
        return it.value();
    }

    QMimeDatabase db;
    QMimeType mime = db.mimeTypeForName(mime_to_check);
    if (mime.isValid()) {
        if (mime.inherits(app_gzip)) {
            return KCompressionDevice::GZip;
        } else if (supportBzip && mime.inherits(app_bzip)) {
            return KCompressionDevice::BZip2;
        } else if (supportXz && mime.inherits(app_xz)) {
            return KCompressionDevice::Xz;
        } else if (supportZstd && mime.inherits(app_zstd)) {
            return KCompressionDevice::Zstd;
        }
    }

    return KCompressionDevice::None;
}

static Okular::EmbedMode detectEmbedMode(QWidget *parentWidget, QObject *parent, const QVariantList &args)
{
    Q_UNUSED(parentWidget);

    if (parent && (parent->objectName().startsWith(QLatin1String("okular::Shell")) || parent->objectName().startsWith(QLatin1String("okular/okular__Shell")))) {
        return Okular::NativeShellMode;
    }

    for (const QVariant &arg : args) {
        if (arg.metaType().id() == QMetaType::QString) {
            if (arg.toString() == QLatin1String("Print/Preview")) {
                return Okular::PrintPreviewMode;
            } else if (arg.toString() == QLatin1String("ViewerWidget")) {
                return Okular::ViewerWidgetMode;
            }
        }
    }

    return Okular::UnknownEmbedMode;
}

static QString detectConfigFileName(const QVariantList &args)
{
    for (const QVariant &arg : args) {
        if (arg.metaType().id() == QMetaType::QString) {
            QString argString = arg.toString();
            int separatorIndex = argString.indexOf(QStringLiteral("="));
            if (separatorIndex >= 0 && argString.left(separatorIndex) == QLatin1String("ConfigFileName")) {
                return argString.mid(separatorIndex + 1);
            }
        }
    }

    return QString();
}

static QList<QPair<QString, double>> redbeamScalePresetFeetPerDrawingInch()
{
    return {
        {QStringLiteral("1/32\" = 1'-0\""), 32.0},
        {QStringLiteral("1/16\" = 1'-0\""), 16.0},
        {QStringLiteral("3/32\" = 1'-0\""), 32.0 / 3.0},
        {QStringLiteral("1/8\" = 1'-0\""), 8.0},
        {QStringLiteral("3/16\" = 1'-0\""), 16.0 / 3.0},
        {QStringLiteral("1/4\" = 1'-0\""), 4.0},
        {QStringLiteral("3/8\" = 1'-0\""), 8.0 / 3.0},
        {QStringLiteral("1/2\" = 1'-0\""), 2.0},
        {QStringLiteral("3/4\" = 1'-0\""), 4.0 / 3.0},
        {QStringLiteral("1\" = 1'-0\""), 1.0},
        {QStringLiteral("1\" = 10'"), 10.0},
        {QStringLiteral("1\" = 20'"), 20.0},
        {QStringLiteral("1\" = 30'"), 30.0},
        {QStringLiteral("1\" = 40'"), 40.0},
        {QStringLiteral("1\" = 50'"), 50.0},
        {QStringLiteral("1\" = 60'"), 60.0},
        {QStringLiteral("1:10"), 10.0 / 12.0},
        {QStringLiteral("1:20"), 20.0 / 12.0},
        {QStringLiteral("1:25"), 25.0 / 12.0},
        {QStringLiteral("1:50"), 50.0 / 12.0},
        {QStringLiteral("1:75"), 75.0 / 12.0},
        {QStringLiteral("1:100"), 100.0 / 12.0},
        {QStringLiteral("1:125"), 125.0 / 12.0},
        {QStringLiteral("1:200"), 200.0 / 12.0},
        {QStringLiteral("1:250"), 250.0 / 12.0},
        {QStringLiteral("1:500"), 500.0 / 12.0},
    };
}

static QString redbeamCustomScaleComboData()
{
    return QStringLiteral("redbeam-custom-scale");
}

static QString redbeamFormatScaleFeet(double feet)
{
    if (feet <= 0.0 || !std::isfinite(feet)) {
        return QStringLiteral("--");
    }

    int totalEighths = qMax(1, qRound(feet * 12.0 * 8.0));
    const int feetPart = totalEighths / (12 * 8);
    totalEighths -= feetPart * 12 * 8;
    const int inchPart = totalEighths / 8;
    int eighthPart = totalEighths % 8;
    if (eighthPart == 0) {
        return QStringLiteral("%1'-%2\"").arg(feetPart).arg(inchPart);
    }
    int denominator = 8;
    while (eighthPart % 2 == 0 && denominator > 1) {
        eighthPart /= 2;
        denominator /= 2;
    }
    return QStringLiteral("%1'-%2 %3/%4\"").arg(feetPart).arg(inchPart).arg(eighthPart).arg(denominator);
}

static QString redbeamScaleLabelForFeetPerDrawingInch(double feetPerDrawingInch)
{
    return QStringLiteral("1\" = %1").arg(redbeamFormatScaleFeet(feetPerDrawingInch));
}

static bool redbeamScaleCalibrationMatches(double expectedCalibration, double currentCalibration)
{
    return expectedCalibration > 0.0 && currentCalibration > 0.0 && qAbs(expectedCalibration - currentCalibration) / expectedCalibration <= 0.001;
}

static constexpr int RedbeamAutosaveDelayMs = 4000;
static constexpr int RedbeamAutosaveStartupGraceMs = 10000;

static bool redbeamAutosavePathLooksCloudSynced(const QString &path)
{
    const QString normalized = QDir::fromNativeSeparators(path).toLower();
    return normalized.contains(QStringLiteral("/onedrive")) || normalized.contains(QStringLiteral("/sharepoint")) || normalized.contains(QStringLiteral("/dropbox"))
        || normalized.contains(QStringLiteral("/google drive")) || normalized.contains(QStringLiteral("/box/")) || normalized.contains(QStringLiteral("/teams/"))
        || normalized.contains(QStringLiteral(" team site -"));
}

namespace Okular
{
static QUrl resolveSymlinksIfFileExists(const QUrl &saveUrl);
}

static void redbeamPartSaveLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-scope.log"));
    if (!logFile.isOpen()) {
        (void)logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" part-save ") + message + QLatin1Char('\n')).toUtf8());
        logFile.flush();
    }
}

static void redbeamPartUiLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-scope.log"));
    if (!logFile.isOpen()) {
        (void)logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" part-ui ") + message + QLatin1Char('\n')).toUtf8());
        logFile.flush();
    }
}

struct RedbeamPartViewportSnapshot {
    Okular::DocumentViewport viewport;
    int horizontalScroll = 0;
    int verticalScroll = 0;
    bool valid = false;
};

static RedbeamPartViewportSnapshot redbeamPartCaptureViewport(Okular::Document *document, PageView *pageView)
{
    RedbeamPartViewportSnapshot snapshot;
    if (!document || !pageView) {
        return snapshot;
    }

    snapshot.viewport = document->viewport();
    snapshot.horizontalScroll = pageView->horizontalScrollBar() ? pageView->horizontalScrollBar()->value() : 0;
    snapshot.verticalScroll = pageView->verticalScrollBar() ? pageView->verticalScrollBar()->value() : 0;
    snapshot.valid = snapshot.viewport.isValid();
    return snapshot;
}

static void redbeamPartRestoreViewportScrollbars(PageView *pageView, const RedbeamPartViewportSnapshot &snapshot, const QString &reason)
{
    if (!snapshot.valid || !pageView) {
        return;
    }

    const int beforeHorizontal = pageView->horizontalScrollBar() ? pageView->horizontalScrollBar()->value() : -1;
    const int beforeVertical = pageView->verticalScrollBar() ? pageView->verticalScrollBar()->value() : -1;
    if (pageView->horizontalScrollBar()) {
        pageView->horizontalScrollBar()->setValue(qBound(pageView->horizontalScrollBar()->minimum(), snapshot.horizontalScroll, pageView->horizontalScrollBar()->maximum()));
    }
    if (pageView->verticalScrollBar()) {
        pageView->verticalScrollBar()->setValue(qBound(pageView->verticalScrollBar()->minimum(), snapshot.verticalScroll, pageView->verticalScrollBar()->maximum()));
    }
    if (pageView->viewport()) {
        pageView->viewport()->update();
    }

    const int afterHorizontal = pageView->horizontalScrollBar() ? pageView->horizontalScrollBar()->value() : -1;
    const int afterVertical = pageView->verticalScrollBar() ? pageView->verticalScrollBar()->value() : -1;
    if (beforeHorizontal != afterHorizontal || beforeVertical != afterVertical) {
        redbeamPartSaveLog(QStringLiteral("viewport-restore reason=%1 page=%2 h=%3->%4 targetH=%5 v=%6->%7 targetV=%8")
                               .arg(reason)
                               .arg(snapshot.viewport.pageNumber)
                               .arg(beforeHorizontal)
                               .arg(afterHorizontal)
                               .arg(snapshot.horizontalScroll)
                               .arg(beforeVertical)
                               .arg(afterVertical)
                               .arg(snapshot.verticalScroll));
    }
}

static void redbeamPartRestoreViewport(Okular::Document *document, PageView *pageView, const RedbeamPartViewportSnapshot &snapshot, const QString &reason)
{
    if (snapshot.valid && document) {
        document->setViewport(snapshot.viewport, nullptr, false, false);
    }
    redbeamPartRestoreViewportScrollbars(pageView, snapshot, reason);
    if (!snapshot.valid || !pageView) {
        return;
    }
    QPointer<PageView> guardedPageView(pageView);
    QTimer::singleShot(0, pageView, [guardedPageView, snapshot, reason]() {
        if (!guardedPageView) {
            return;
        }
        redbeamPartRestoreViewportScrollbars(guardedPageView.data(), snapshot, reason + QStringLiteral("-deferred"));
    });
}

static QString redbeamCalibrationPagePresetSettingsKey(const QString &documentPath, int pageNumber)
{
    return QStringLiteral("%1/page-%2/presetFeetPerDrawingInch").arg(Redbeam::calibrationSettingsPrefix(documentPath)).arg(pageNumber);
}

static double redbeamPageCalibrationFeetPerPdfPoint(Okular::Document *document, const QString &documentPath, int pageNumber)
{
    const Redbeam::ScaleContext context = Redbeam::scaleContextForPage(document, pageNumber);
    return Redbeam::calibrationFeetPerPdfPoint(documentPath, pageNumber, context);
}

static double redbeamPageCalibrationPresetFeetPerDrawingInch(const QString &documentPath, int pageNumber)
{
    QSettings settings;
    bool ok = false;
    const double value = settings.value(redbeamCalibrationPagePresetSettingsKey(documentPath, pageNumber), 0.0).toDouble(&ok);
    return ok && value > 0.0 ? value : 0.0;
}

static void redbeamSetPageCalibrationPresetFeetPerDrawingInch(const QString &documentPath, int pageNumber, double value)
{
    QSettings settings;
    if (pageNumber < 0 || value <= 0.0 || !std::isfinite(value)) {
        settings.remove(redbeamCalibrationPagePresetSettingsKey(documentPath, pageNumber));
        return;
    }
    settings.setValue(redbeamCalibrationPagePresetSettingsKey(documentPath, pageNumber), value);
}

static double redbeamScalePresetFeetPerPdfPoint(double feetPerDrawingInch)
{
    return Redbeam::presetFeetPerPdfPoint(feetPerDrawingInch);
}

static void redbeamSetPageCalibrationFeetPerPdfPoint(Okular::Document *document, const QString &documentPath, int pageNumber, double value, const QString &reason)
{
    const Redbeam::ScaleContext context = Redbeam::scaleContextForPage(document, pageNumber);
    Redbeam::setCalibrationFeetPerPdfPoint(documentPath, pageNumber, value, reason, context);
}

static QString redbeamPartPageDisplayLabel(Okular::Document *document, int pageIndex)
{
    const Okular::Page *page = document ? document->page(pageIndex) : nullptr;
    QString label = page ? page->label() : QString();
    // Some PDF producers pad page labels with NUL/control characters, which
    // would otherwise leak into every UI string this label is embedded in.
    label.removeIf([](QChar character) { return character.category() == QChar::Other_Control; });
    label = label.trimmed();
    return label.isEmpty() ? QString::number(pageIndex + 1) : label;
}

// Sheet-code series for a page label: the leading token up to the first
// separator, with the trailing sheet number reduced to its first digit, so
// "A-413A - REFLECTED CEILING PLAN" belongs to series "A-4" and "G-002" to
// "G-0". Labels without a code-like prefix form a series of their own.
// NOTE: keep in sync with the duplicate in part/toc.cpp (redbeamTocSheetSeries).
static QString redbeamPartSheetSeries(const QString &pageLabel, bool *codeLike = nullptr)
{
    if (codeLike) {
        *codeLike = false;
    }
    const QString label = pageLabel.trimmed();
    QString token = label;
    for (int i = 0; i < label.size(); ++i) {
        if (label.at(i).isSpace()) {
            token = label.left(i);
            break;
        }
    }
    static const QRegularExpression codeExpression(QStringLiteral("^([A-Za-z]{1,3}[-.]?)(\\d)\\d*[A-Za-z]*$"));
    const QRegularExpressionMatch match = codeExpression.match(token);
    if (!match.hasMatch()) {
        return label;
    }
    if (codeLike) {
        *codeLike = true;
    }
    return match.captured(1).toUpper() + match.captured(2);
}

#undef OKULAR_KEEP_FILE_OPEN

#ifdef OKULAR_KEEP_FILE_OPEN
static bool keepFileOpen()
{
    static bool keep_file_open = !qgetenv("OKULAR_NO_KEEP_FILE_OPEN").toInt();
    return keep_file_open;
}
#endif

int Okular::Part::numberOfParts = 0;

namespace Okular
{
namespace
{
QString commandPaletteLabel(const QAction *action)
{
    QString label = action->iconText().isEmpty() ? action->text() : action->iconText();
    label.remove(QLatin1Char('&'));
    return label.trimmed();
}

QString commandPaletteShortcut(const QAction *action)
{
    const QList<QKeySequence> shortcuts = action->shortcuts();
    if (!shortcuts.isEmpty() && !shortcuts.constFirst().isEmpty()) {
        return shortcuts.constFirst().toString(QKeySequence::NativeText);
    }
    return action->shortcut().toString(QKeySequence::NativeText);
}

bool isCommandPaletteAction(const QAction *action)
{
    return action && !action->isSeparator() && !action->menu() && !qobject_cast<const QWidgetAction *>(action) && !commandPaletteLabel(action).isEmpty();
}

bool isCommandPaletteShortcut(const QKeyEvent *event)
{
    if (!event || (event->key() != Qt::Key_K && event->key() != Qt::Key_P)) {
        return false;
    }

    const Qt::KeyboardModifiers modifiers = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    return modifiers == Qt::ControlModifier;
}

struct CommandPaletteEntry {
    QAction *action = nullptr;
    QString label;
    QString shortcut;
    QString keywords;
    QString section;
    QIcon icon;
    // Non-action entries: run `invoke` on Enter, or drill into `children`
    // (shown as a nested palette level; also reachable through root search
    // as "Parent › Child" rows).
    std::function<void()> invoke;
    QList<CommandPaletteEntry> children;
    QString toolTip;
    bool enabled = true;

    bool isGroup() const
    {
        return !children.isEmpty();
    }
    bool isEnabled() const
    {
        return action ? action->isEnabled() : enabled;
    }
    QString effectiveToolTip() const
    {
        if (!toolTip.isEmpty()) {
            return toolTip;
        }
        if (action) {
            return action->toolTip().isEmpty() ? action->whatsThis() : action->toolTip();
        }
        return QString();
    }
};

QString commandPaletteSection(const QAction *action)
{
    const QString haystack = QStringLiteral("%1 %2").arg(action->objectName(), commandPaletteLabel(action)).toLower();
    if (action->objectName().startsWith(QLatin1String("redbeam_scale_"))
        || action->objectName() == QLatin1String("redbeam_manual_calibration")
        || action->objectName().startsWith(QLatin1String("redbeam_tool_"))) {
        return i18nc("@title:group command palette", "Takeoff");
    }
    if (haystack.contains(QLatin1String("annot")) || haystack.contains(QLatin1String("draw"))
        || haystack.contains(QLatin1String("highlight")) || haystack.contains(QLatin1String("stamp"))
        || haystack.contains(QLatin1String("signature"))) {
        return i18nc("@title:group command palette", "Markup");
    }
    if (haystack.contains(QLatin1String("setting")) || haystack.contains(QLatin1String("config"))
        || haystack.contains(QLatin1String("preference"))) {
        return i18nc("@title:group command palette", "Settings");
    }
    if (haystack.contains(QLatin1String("zoom")) || haystack.contains(QLatin1String("view"))
        || haystack.contains(QLatin1String("page")) || haystack.contains(QLatin1String("presentation"))
        || haystack.contains(QLatin1String("fullscreen")) || haystack.contains(QLatin1String("rotate"))) {
        return i18nc("@title:group command palette", "View");
    }
    if (haystack.contains(QLatin1String("open")) || haystack.contains(QLatin1String("find"))
        || haystack.contains(QLatin1String("search")) || haystack.contains(QLatin1String("go to"))) {
        return i18nc("@title:group command palette", "Suggested");
    }
    if (haystack.contains(QLatin1String("save")) || haystack.contains(QLatin1String("print"))
        || haystack.contains(QLatin1String("export")) || haystack.contains(QLatin1String("document"))
        || haystack.contains(QLatin1String("file")) || haystack.contains(QLatin1String("close"))
        || haystack.contains(QLatin1String("reload"))) {
        return i18nc("@title:group command palette", "Document");
    }
    return i18nc("@title:group command palette", "More");
}

int commandPaletteSectionRank(const QString &section)
{
    const QStringList order = {
        i18nc("@title:group command palette", "Suggested"),
        i18nc("@title:group command palette", "Document"),
        i18nc("@title:group command palette", "View"),
        i18nc("@title:group command palette", "Takeoff"),
        i18nc("@title:group command palette", "Markup"),
        i18nc("@title:group command palette", "Settings"),
        i18nc("@title:group command palette", "More"),
    };
    const int index = order.indexOf(section);
    return index < 0 ? order.size() : index;
}

QIcon commandPaletteIcon(const QAction *action, const QString &section)
{
    const RedbeamIcons::Role role = action->isEnabled() ? RedbeamIcons::Role::Default : RedbeamIcons::Role::Disabled;
    static const QHash<QString, QString> iconByActionName = {
        {QStringLiteral("edit_find"), QStringLiteral("search")},
        {QStringLiteral("edit_find_next"), QStringLiteral("arrow-down")},
        {QStringLiteral("edit_find_prev"), QStringLiteral("arrow-up")},
        {QStringLiteral("file_open"), QStringLiteral("folder-open")},
        {QStringLiteral("open_containing_folder"), QStringLiteral("folder-open")},
        {QStringLiteral("file_save"), QStringLiteral("export")},
        {QStringLiteral("file_save_as"), QStringLiteral("export")},
        {QStringLiteral("file_export_as"), QStringLiteral("export")},
        {QStringLiteral("file_redbeam_takeoff_export"), QStringLiteral("export")},
        {QStringLiteral("file_close"), QStringLiteral("x")},
        {QStringLiteral("reload"), QStringLiteral("refresh")},
        {QStringLiteral("view_zoom_in"), QStringLiteral("zoom-in")},
        {QStringLiteral("view_zoom_out"), QStringLiteral("zoom-out")},
        {QStringLiteral("first_page"), QStringLiteral("arrow-up")},
        {QStringLiteral("last_page"), QStringLiteral("arrow-down")},
        {QStringLiteral("go_previous"), QStringLiteral("arrow-up")},
        {QStringLiteral("go_next"), QStringLiteral("arrow-down")},
        {QStringLiteral("redbeam_manual_calibration"), QStringLiteral("ruler")},
        {QStringLiteral("redbeam_apply_scale_series"), QStringLiteral("ruler")},
        {QStringLiteral("redbeam_tool_pan"), QStringLiteral("move")},
        {QStringLiteral("redbeam_tool_area"), QStringLiteral("polygon")},
        {QStringLiteral("redbeam_tool_linear"), QStringLiteral("direction")},
        {QStringLiteral("redbeam_tool_count"), QStringLiteral("crosshair")},
        {QStringLiteral("redbeam_tool_cutout"), QStringLiteral("rectangle-selection")},
        {QStringLiteral("redbeam_tool_highlight"), QStringLiteral("highlighter")},
        {QStringLiteral("redbeam_tool_callout"), QStringLiteral("comment")},
        {QStringLiteral("redbeam_settings"), QStringLiteral("settings")},
        {QStringLiteral("options_configure"), QStringLiteral("settings")},
        {QStringLiteral("command_palette"), QStringLiteral("search")},
    };
    const auto mapped = iconByActionName.constFind(action->objectName());
    if (mapped != iconByActionName.constEnd()) {
        return RedbeamIcons::icon(*mapped, role);
    }
    if (action->objectName().startsWith(QLatin1String("redbeam_scale_preset_"))) return RedbeamIcons::icon(QStringLiteral("ruler"), role);
    if (section == i18nc("@title:group command palette", "Takeoff")) return RedbeamIcons::icon(QStringLiteral("ruler"), role);
    if (section == i18nc("@title:group command palette", "Settings")) return RedbeamIcons::icon(QStringLiteral("settings"), role);
    if (section == i18nc("@title:group command palette", "Markup")) return RedbeamIcons::icon(QStringLiteral("pencil"), role);
    if (section == i18nc("@title:group command palette", "View")) return RedbeamIcons::icon(QStringLiteral("visible"), role);
    return RedbeamIcons::icon(QStringLiteral("document"), role);
}

class CommandPaletteDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        // Resolve the theme from the window property; widget palettes under the
        // part can lag behind a runtime theme switch.
        const QWidget *paletteWindow = option.widget ? option.widget->window() : nullptr;
        const QString themeName = paletteWindow ? paletteWindow->property("redbeamTheme").toString() : QString();
        const bool dark = themeName.isEmpty()
            ? option.palette.color(QPalette::Window).lightness() < 128
            : themeName != QLatin1String("light");
        if (index.data(Qt::UserRole + 2).toBool()) {
            painter->save();
            QFont sectionFont = option.font;
            sectionFont.setPixelSize(10);
            sectionFont.setWeight(QFont::DemiBold);
            sectionFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
            painter->setFont(sectionFont);
            painter->setPen(QColor(dark ? QStringLiteral("#646b76") : QStringLiteral("#9096a0")));
            painter->drawText(option.rect.adjusted(12, 5, -12, 0), Qt::AlignLeft | Qt::AlignVCenter, index.data(Qt::DisplayRole).toString().toUpper());
            painter->restore();
            return;
        }

        QStyleOptionViewItem background(option);
        initStyleOption(&background, index);
        background.text.clear();
        background.icon = QIcon();
        // The hover/selection fill is painted below with token colors; the
        // native highlight would use the (possibly stale) widget palette.
        background.state.setFlag(QStyle::State_Selected, false);
        background.state.setFlag(QStyle::State_MouseOver, false);
        const QWidget *widget = option.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter, widget);

        const QRect row = option.rect.adjusted(2, 1, -2, -1);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool enabled = option.state.testFlag(QStyle::State_Enabled);
        painter->save();
        if (selected || option.state.testFlag(QStyle::State_MouseOver)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(selected
                                  ? QColor(dark ? QStringLiteral("#22252b") : QStringLiteral("#e9eaee"))
                                  : QColor(dark ? QStringLiteral("#1e2126") : QStringLiteral("#eef0f3")));
            painter->drawRoundedRect(row, 6, 6);
        }

        const QRect iconRect(row.left() + 11, row.center().y() - 9, 18, 18);
        const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        icon.paint(painter, iconRect, Qt::AlignCenter, enabled ? (selected ? QIcon::Selected : QIcon::Normal) : QIcon::Disabled);

        const QRect labelRect = row.adjusted(40, 0, -12, 0);
        painter->setPen(!enabled
                            ? QColor(dark ? QStringLiteral("#646b76") : QStringLiteral("#9096a0"))
                            : (selected
                                   ? QColor(dark ? QStringLiteral("#e8eaed") : QStringLiteral("#1b1d22"))
                                   : QColor(dark ? QStringLiteral("#9ba1aa") : QStringLiteral("#5a6069"))));
        painter->drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, index.data(Qt::DisplayRole).toString());
        const QString shortcut = index.data(Qt::UserRole + 1).toString();
        if (!shortcut.isEmpty()) {
            QFont shortcutFont = option.font;
            shortcutFont.setFamilies({QStringLiteral("IBM Plex Mono"), QStringLiteral("Consolas")});
            shortcutFont.setPixelSize(10);
            painter->setFont(shortcutFont);
            const QFontMetrics metrics(shortcutFont);
            const int pillWidth = metrics.horizontalAdvance(shortcut) + 14;
            const QRect pill(row.right() - pillWidth - 8, row.center().y() - 9, pillWidth, 18);
            painter->setPen(QColor(dark ? QStringLiteral("#24272d") : QStringLiteral("#e4e6ea")));
            painter->setBrush(QColor(dark ? QStringLiteral("#101114") : QStringLiteral("#ebecef")));
            painter->drawRoundedRect(pill, 4, 4);
            painter->setPen(QColor(dark ? QStringLiteral("#646b76") : QStringLiteral("#9096a0")));
            painter->drawText(pill, Qt::AlignCenter, shortcut);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize result = QStyledItemDelegate::sizeHint(option, index);
        result.setHeight(index.data(Qt::UserRole + 2).toBool() ? 24 : qMax(36, result.height()));
        return result;
    }
};

class CommandPalettePopup final : public QFrame
{
public:
    explicit CommandPalettePopup(QWidget *parent = nullptr)
        : QFrame(parent)
    {
        setObjectName(QStringLiteral("okularCommandPalette"));
        setAttribute(Qt::WA_DeleteOnClose, false);
        setAutoFillBackground(true);
        setAttribute(Qt::WA_StyledBackground, true);
        setFrameShape(QFrame::StyledPanel);
        setFrameShadow(QFrame::Raised);

        auto *shadow = new QGraphicsDropShadowEffect(this);
        shadow->setBlurRadius(18);
        shadow->setOffset(0, 8);
        shadow->setColor(QColor(0, 0, 0, 150));
        setGraphicsEffect(shadow);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(12, 12, 12, 12);
        layout->setSpacing(6);

        m_filterEdit = new QLineEdit(this);
        m_filterEdit->setObjectName(QStringLiteral("redbeamCommandPaletteSearch"));
        m_filterEdit->setPlaceholderText(i18nc("@info:placeholder", "Search actions or run a command"));
        m_filterEdit->addAction(RedbeamIcons::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
        m_filterEdit->setClearButtonEnabled(true);
        m_filterEdit->installEventFilter(this);
        layout->addWidget(m_filterEdit);

        m_results = new QListWidget(this);
        m_results->setObjectName(QStringLiteral("redbeamCommandPaletteResults"));
        m_results->setAlternatingRowColors(false);
        m_results->setFocusPolicy(Qt::NoFocus);
        m_results->setSelectionMode(QAbstractItemView::SingleSelection);
        m_results->setUniformItemSizes(true);
        m_results->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_results->setMouseTracking(true);
        m_results->setItemDelegate(new CommandPaletteDelegate(m_results));
        layout->addWidget(m_results);

        connect(m_filterEdit, &QLineEdit::textChanged, this, &CommandPalettePopup::updateResults);
        connect(m_filterEdit, &QLineEdit::returnPressed, this, &CommandPalettePopup::triggerCurrentAction);
        connect(m_results, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
            triggerAction(item);
        });
        connect(m_results, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
            triggerAction(item);
        });
        connect(m_results, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
            triggerAction(item);
        });
    }

    void setEntries(QList<CommandPaletteEntry> entries)
    {
        m_levels.clear();
        m_levels.append(Level{QString(), std::move(entries)});
        updatePlaceholder();
    }

    void showCentered(QWidget *anchor)
    {
        if (!anchor) {
            return;
        }

        const int preferredWidth = std::clamp(anchor->width() - 64, 440, 760);
        const int preferredHeight = std::clamp((anchor->height() * 3) / 5, 320, 560);
        resize(preferredWidth, preferredHeight);

        int x = (anchor->width() - width()) / 2;
        int y = std::clamp(anchor->height() / 12, 24, 64);
        const int minX = 12;
        const int maxX = std::max(minX, anchor->width() - width() - 12);
        const int minY = 12;
        const int maxY = std::max(minY, anchor->height() - height() - 12);
        x = std::clamp(x, minX, maxX);
        y = std::clamp(y, minY, maxY);
        move(x, y);

        {
            const QSignalBlocker blocker(m_filterEdit);
            m_filterEdit->clear();
        }
        updateResults();
        if (!m_backdrop || m_backdrop->parentWidget() != anchor) {
            delete m_backdrop;
            m_backdrop = new QWidget(anchor);
            m_backdrop->setObjectName(QStringLiteral("redbeamCommandPaletteBackdrop"));
            m_backdrop->setAttribute(Qt::WA_StyledBackground, true);
            m_backdrop->setStyleSheet(QStringLiteral("background:rgba(6,7,9,140);"));
        }
        m_backdrop->setGeometry(anchor->rect());
        m_backdrop->show();
        m_backdrop->raise();
        show();
        raise();
        m_filterEdit->setFocus(Qt::ShortcutFocusReason);
    }

protected:
    void hideEvent(QHideEvent *event) override
    {
        if (m_backdrop) {
            m_backdrop->hide();
        }
        QFrame::hideEvent(event);
    }

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::WindowDeactivate) {
            hide();
        }
        return QFrame::event(event);
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_filterEdit && event->type() == QEvent::KeyPress) {
            auto *keyEvent = static_cast<QKeyEvent *>(event);
            switch (keyEvent->key()) {
            case Qt::Key_Down:
                moveSelection(+1);
                return true;
            case Qt::Key_Up:
                moveSelection(-1);
                return true;
            case Qt::Key_PageDown:
                moveSelection(+8);
                return true;
            case Qt::Key_PageUp:
                moveSelection(-8);
                return true;
            case Qt::Key_Escape:
                if (m_levels.size() > 1) {
                    popLevel();
                } else {
                    hide();
                }
                return true;
            case Qt::Key_Backspace:
                if (m_filterEdit->text().isEmpty() && m_levels.size() > 1) {
                    popLevel();
                    return true;
                }
                break;
            default:
                break;
            }
        } else if (watched == m_filterEdit && event->type() == QEvent::FocusOut) {
            QTimer::singleShot(0, this, [this]() {
                QWidget *focusWidget = QApplication::focusWidget();
                if (!focusWidget || (focusWidget != this && !isAncestorOf(focusWidget))) {
                    hide();
                }
            });
        }
        return QFrame::eventFilter(watched, event);
    }

private:
    void updateResults()
    {
        const QStringList needles = m_filterEdit->text().simplified().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);

        m_results->clear();
        m_visibleEntries.clear();
        if (m_levels.isEmpty()) {
            return;
        }
        const Level level = m_levels.constLast();

        if (m_levels.size() > 1 && needles.isEmpty()) {
            auto *back = new QListWidgetItem(i18nc("@item:inlist command palette", "‹ Back"), m_results);
            back->setIcon(RedbeamIcons::icon(QStringLiteral("arrow-up")));
            back->setData(Qt::UserRole, BackRow);
        }

        auto matches = [&needles](const QString &keywords) {
            for (const QString &needle : needles) {
                if (!keywords.contains(needle)) {
                    return false;
                }
            }
            return true;
        };

        QString currentSection;
        auto appendRow = [this, &currentSection](const CommandPaletteEntry &entry) {
            if (entry.section != currentSection) {
                currentSection = entry.section;
                auto *section = new QListWidgetItem(currentSection, m_results);
                section->setData(Qt::UserRole + 2, true);
                section->setFlags(Qt::NoItemFlags);
            }

            auto *item = new QListWidgetItem(entry.label, m_results);
            item->setIcon(entry.icon);
            item->setData(Qt::UserRole + 1, entry.isGroup() && entry.shortcut.isEmpty() ? QStringLiteral("›") : entry.shortcut);
            item->setData(Qt::UserRole, m_visibleEntries.size());
            const QString toolTip = entry.effectiveToolTip();
            if (!toolTip.isEmpty()) {
                item->setToolTip(toolTip);
            }
            if (!entry.isEnabled()) {
                item->setFlags(item->flags() & ~Qt::ItemIsEnabled & ~Qt::ItemIsSelectable);
            }
            m_visibleEntries.append(entry);
        };

        if (needles.isEmpty()) {
            // Browse mode: only the current level, so option-heavy groups stay
            // collapsed behind their parent entry.
            for (const CommandPaletteEntry &entry : level.entries) {
                appendRow(entry);
            }
        } else {
            // Search mode: also descend into groups so nested options remain
            // one query away, shown as "Parent › Child".
            std::function<bool(const CommandPaletteEntry &, const QString &)> appendMatching = [&](const CommandPaletteEntry &entry, const QString &crumb) -> bool {
                const QString shownLabel = crumb.isEmpty() ? entry.label : crumb + QStringLiteral(" › ") + entry.label;
                bool shown = false;
                if (entry.isGroup()) {
                    QString groupCrumb = entry.label;
                    groupCrumb.remove(QChar(0x2026)); // drop the ellipsis; '…' overflows a Latin-1 literal
                    groupCrumb = crumb.isEmpty() ? groupCrumb.trimmed() : crumb + QStringLiteral(" › ") + groupCrumb.trimmed();
                    for (const CommandPaletteEntry &child : entry.children) {
                        shown = appendMatching(child, groupCrumb) || shown;
                    }
                    if (!shown && matches(entry.keywords)) {
                        CommandPaletteEntry copy = entry;
                        copy.label = shownLabel;
                        appendRow(copy);
                        shown = true;
                    }
                } else if (matches(entry.keywords)) {
                    CommandPaletteEntry copy = entry;
                    copy.label = shownLabel;
                    appendRow(copy);
                    shown = true;
                }
                return shown;
            };
            for (const CommandPaletteEntry &entry : level.entries) {
                appendMatching(entry, QString());
            }
        }

        if (m_results->count() == 0) {
            auto *emptyItem = new QListWidgetItem(i18nc("@item:inlist", "No matching actions"), m_results);
            emptyItem->setData(Qt::UserRole, -1);
            emptyItem->setFlags(emptyItem->flags() & ~Qt::ItemIsEnabled & ~Qt::ItemIsSelectable);
            return;
        }

        for (int row = 0; row < m_results->count(); ++row) {
            if (m_results->item(row)->flags().testFlag(Qt::ItemIsSelectable)) {
                m_results->setCurrentRow(row);
                break;
            }
        }
    }

    void moveSelection(int delta)
    {
        if (m_results->count() == 0) {
            return;
        }

        int nextRow = std::clamp(std::max(0, m_results->currentRow()) + delta, 0, m_results->count() - 1);
        const int direction = delta < 0 ? -1 : 1;
        while (nextRow >= 0 && nextRow < m_results->count()
               && !m_results->item(nextRow)->flags().testFlag(Qt::ItemIsSelectable)) {
            nextRow += direction;
        }
        if (nextRow < 0 || nextRow >= m_results->count()) {
            return;
        }
        m_results->setCurrentRow(nextRow);
        m_results->scrollToItem(m_results->currentItem());
    }

    void triggerCurrentAction()
    {
        triggerAction(m_results->currentItem());
    }

    void triggerAction(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }

        const int index = item->data(Qt::UserRole).toInt();
        if (index == BackRow) {
            popLevel();
            return;
        }
        if (index < 0 || index >= m_visibleEntries.size()) {
            return;
        }
        const CommandPaletteEntry entry = m_visibleEntries.at(index);
        if (!entry.isEnabled()) {
            return;
        }
        if (entry.isGroup()) {
            pushLevel(entry);
            return;
        }

        hide();
        if (entry.action) {
            QTimer::singleShot(0, entry.action, &QAction::trigger);
        } else if (entry.invoke) {
            const std::function<void()> invoke = entry.invoke;
            QTimer::singleShot(0, this, [invoke]() { invoke(); });
        }
    }

    void pushLevel(const CommandPaletteEntry &group)
    {
        QString title = group.label;
        title.remove(QChar(0x2026)); // drop the ellipsis; '…' overflows a Latin-1 literal
        m_levels.append(Level{title.trimmed(), group.children});
        resetFilterForLevel();
    }

    void popLevel()
    {
        if (m_levels.size() <= 1) {
            return;
        }
        m_levels.removeLast();
        resetFilterForLevel();
    }

    void resetFilterForLevel()
    {
        updatePlaceholder();
        if (m_filterEdit->text().isEmpty()) {
            updateResults();
        } else {
            m_filterEdit->clear(); // textChanged refreshes the results
        }
        m_filterEdit->setFocus(Qt::ShortcutFocusReason);
    }

    void updatePlaceholder()
    {
        if (m_levels.size() > 1 && !m_levels.constLast().title.isEmpty()) {
            m_filterEdit->setPlaceholderText(i18nc("@info:placeholder command palette submenu; %1 is the group name", "%1 — type to filter, Backspace to go back", m_levels.constLast().title));
        } else {
            m_filterEdit->setPlaceholderText(i18nc("@info:placeholder", "Search actions or run a command"));
        }
    }

    struct Level {
        QString title;
        QList<CommandPaletteEntry> entries;
    };
    static constexpr int BackRow = -2;

    QList<Level> m_levels;
    QList<CommandPaletteEntry> m_visibleEntries;
    QPointer<QWidget> m_backdrop;
    QLineEdit *m_filterEdit = nullptr;
    QListWidget *m_results = nullptr;
};

class PdfSearchResultDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const bool dark = option.palette.color(QPalette::Window).lightness() < 128;
        if (!index.data(Qt::UserRole).isValid()) {
            painter->save();
            painter->setPen(QColor(dark ? QStringLiteral("#8f8f8f") : QStringLiteral("#6a6a66")));
            painter->drawText(option.rect.adjusted(8, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                              index.data(Qt::DisplayRole).toString());
            painter->restore();
            return;
        }
        painter->save();
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        const bool firstOnPage = index.data(Qt::UserRole + 4).toBool();
        if (selected || hovered) {
            painter->fillRect(option.rect,
                              selected ? QColor(dark ? QStringLiteral("#202020") : QStringLiteral("#dededa"))
                                       : QColor(dark ? QStringLiteral("#181818") : QStringLiteral("#e8e8e5")));
        }
        painter->setPen(QColor(dark ? QStringLiteral("#2a2a2a") : QStringLiteral("#d0d0cc")));
        painter->drawLine(option.rect.bottomLeft(), option.rect.bottomRight());
        if (firstOnPage && index.row() > 0) {
            painter->setPen(QColor(dark ? QStringLiteral("#3a3a3a") : QStringLiteral("#b8b8b2")));
            painter->drawLine(option.rect.topLeft(), option.rect.topRight());
        }

        QFont metadataFont = option.font;
        metadataFont.setPointSizeF(8.25);
        metadataFont.setWeight(QFont::DemiBold);
        painter->setFont(metadataFont);
        painter->setPen(selected
                            ? QColor(dark ? QStringLiteral("#f2f2f2") : QStringLiteral("#1f1f1f"))
                            : QColor(dark ? QStringLiteral("#8f8f8f") : QStringLiteral("#6a6a66")));
        const int page = index.data(Qt::UserRole).toInt() + 1;
        const int occurrence = index.data(Qt::UserRole + 3).toInt();
        painter->drawText(option.rect.adjusted(8, 5, -8, 0), Qt::AlignLeft | Qt::AlignTop,
                          i18n("Page %1  ·  result %2", page, occurrence));

        const QString snippet = index.data(Qt::UserRole + 1).toString();
        const QString query = index.data(Qt::UserRole + 2).toString();
        QFont snippetFont = option.font;
        snippetFont.setPointSizeF(9.0);
        QTextLayout layout(snippet, snippetFont);
        QVector<QTextLayout::FormatRange> formats;
        int match = snippet.indexOf(query, 0, Qt::CaseInsensitive);
        while (match >= 0 && !query.isEmpty()) {
            QTextLayout::FormatRange range;
            range.start = match;
            range.length = query.size();
            range.format.setForeground(selected
                                           ? QColor(dark ? QStringLiteral("#050505") : QStringLiteral("#ffffff"))
                                           : QColor(dark ? QStringLiteral("#f2f2f2") : QStringLiteral("#1f1f1f")));
            range.format.setBackground(selected
                                           ? QColor(dark ? QStringLiteral("#d8d8d8") : QStringLiteral("#555552"))
                                           : QColor(dark ? QStringLiteral("#3a3a3a") : QStringLiteral("#d0d0cc")));
            range.format.setFontWeight(QFont::DemiBold);
            formats.push_back(range);
            match = snippet.indexOf(query, match + qMax(1, query.size()), Qt::CaseInsensitive);
        }
        layout.setFormats(formats);
        layout.beginLayout();
        qreal y = 0;
        for (int lineNumber = 0; lineNumber < 2; ++lineNumber) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(qMax(40, option.rect.width() - 16));
            line.setPosition(QPointF(0, y));
            y += line.height();
        }
        layout.endLayout();
        painter->setPen(selected
                            ? QColor(dark ? QStringLiteral("#f2f2f2") : QStringLiteral("#1f1f1f"))
                            : QColor(dark ? QStringLiteral("#b8b8b8") : QStringLiteral("#555552")));
        layout.draw(painter, QPointF(option.rect.left() + 8, option.rect.top() + 23));
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override
    {
        return QSize(0, index.data(Qt::UserRole + 4).toBool() ? 68 : 64);
    }
};
}

Part::Part(QObject *parent, const QVariantList &args)
    : KParts::ReadWritePart(parent)
    , m_tempfile(nullptr)
    , m_documentOpenWithPassword(false)
    , m_swapInsteadOfOpening(false)
    , m_tocEnabled(false)
    , m_isReloading(false)
    , m_fileWasRemoved(false)
    , m_showMenuBarAction(nullptr)
    , m_showFullScreenAction(nullptr)
    , m_cliPresentation(false)
    , m_cliPrint(false)
    , m_cliPrintAndExit(false)
    , m_embedMode(detectEmbedMode(widget(), parent, args))
    , m_generatorGuiClient(nullptr)
    , m_keeper(nullptr)
{
    // make sure that the component name is okular otherwise the XMLGUI .rc files are not found
    // when this part is used in an application other than okular (e.g. unit tests)
    setComponentName(QStringLiteral("okular"), QString());

    setupConfigSkeleton(args);

#if HAVE_DBUS
    numberOfParts++;
    if (numberOfParts == 1) {
        m_registerDbusName = QStringLiteral("/okular");
    } else {
        m_registerDbusName = QStringLiteral("/okular%1").arg(numberOfParts);
    }
    QDBusConnection::sessionBus().registerObject(m_registerDbusName, this, QDBusConnection::ExportScriptableSlots);
#endif // HAVE_DBUS

    // connect the started signal to tell the job the mimetypes we like,
    // and get some more information from it
    connect(this, &KParts::ReadOnlyPart::started, this, &Part::slotJobStarted);

    // connect the completed signal so we can put the window caption when loading remote files
    connect(this, QOverload<>::of(&Part::completed), this, &Part::setWindowTitleFromDocument);
    connect(this, &KParts::ReadOnlyPart::canceled, this, &Part::loadCancelled);

    // create browser extension (for printing when embedded into browser)
    m_bExtension = new BrowserExtension(this);

    const QStringList iconDirs = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, QStringLiteral("okular/pics"), QStandardPaths::LocateDirectory);
    QIcon::setFallbackSearchPaths(QIcon::fallbackSearchPaths() << iconDirs);

    m_sidebar = new Sidebar(widget());
    setWidget(m_sidebar);
    if (qApp) {
        qApp->installEventFilter(this);
    }
    connect(m_sidebar, &Sidebar::urlsDropped, this, &Part::handleDroppedUrls);

    // build the document
    m_document = new Okular::Document(widget());
    connect(m_document, &Document::linkFind, this, &Part::slotFind);
    connect(m_document, &Document::linkGoToPage, this, &Part::slotGoToPage);
#ifndef REDBEAM_FOCUSED_BUILD
    connect(m_document, &Document::linkPresentation, this, &Part::slotShowPresentation);
    connect(m_document, &Document::linkEndPresentation, this, &Part::slotHidePresentation);
#endif
    connect(m_document, &Document::openUrl, this, &Part::openUrlFromDocument);
    connect(m_document->bookmarkManager(), &BookmarkManager::openUrl, this, &Part::openUrlFromBookmarks);
    connect(m_document, &Document::close, this, &Part::close);
    connect(m_document, &Document::requestPrint, this, &Part::slotPrint);
    connect(m_document, &Document::requestSaveAs, this, [this] { slotSaveFileAs(); });
    connect(m_document, &Document::undoHistoryCleanChanged, this, [this](bool clean) {
        setModified(!clean);
        setWindowTitleFromDocument();
    });

    if (parent && parent->metaObject()->indexOfSlot(QMetaObject::normalizedSignature("slotQuit()").constData()) != -1) {
        connect(m_document, SIGNAL(quit()), parent, SLOT(slotQuit())); // clazy:exclude=old-style-connect
    } else {
        connect(m_document, &Document::quit, this, &Part::cannotQuit);
    }
    // widgets: ^searchbar (toolbar containing label and SearchWidget)
    //      m_searchToolBar = new KToolBar( parentWidget, "searchBar" );
    //      m_searchToolBar->boxLayout()->setSpacing( KDialog::spacingHint() );
    //      QLabel * sLabel = new QLabel( i18n( "&Search:" ), m_searchToolBar, "kde toolbar widget" );
    //      m_searchWidget = new SearchWidget( m_searchToolBar, m_document );
    //      sLabel->setBuddy( m_searchWidget );
    //      m_searchToolBar->setStretchableWidget( m_searchWidget );

    // [left toolbox optional item: Table of Contents] | []
    m_toc = new TOC(nullptr, m_document);
    connect(m_toc.data(), &TOC::hasTOC, this, &Part::enableTOC);
    connect(m_toc.data(), &TOC::rightClick, this, &Part::slotShowTOCMenu);

    // [left toolbox optional item: Layers] | []
    m_layers = new Layers(nullptr, m_document);
    connect(m_layers.data(), &Layers::hasLayers, this, &Part::enableLayers);

    // REDBEAM PDF navigation: Pages, combined Contents/Bookmarks, and a
    // current-document search view. Project Files is supplied by the shell.
    QWidget *thumbsBox = new ThumbnailsBox(nullptr);
    m_redbeamPagesBox = thumbsBox;
    thumbsBox->layout()->setSpacing(6);
    m_thumbnailList = new ThumbnailList(thumbsBox, m_document);
    thumbsBox->layout()->addWidget(m_thumbnailList);
    if (auto *pagesBox = qobject_cast<ThumbnailsBox *>(thumbsBox)) {
        connect(pagesBox, &ThumbnailsBox::thumbnailModeRequested, m_thumbnailList.data(), [this] {
            if (m_thumbnailList) m_thumbnailList->setCompactListMode(false);
        });
        connect(pagesBox, &ThumbnailsBox::listModeRequested, m_thumbnailList.data(), [this] {
            if (m_thumbnailList) m_thumbnailList->setCompactListMode(true);
        });
    }
    connect(m_thumbnailList.data(), &ThumbnailList::rightClick, this, &Part::slotShowMenu);
    m_sidebar->addItem(thumbsBox, RedbeamIcons::icon(QStringLiteral("view-preview"), RedbeamIcons::Role::Default), i18n("Pages"));

    m_sidebar->setCurrentItem(thumbsBox);

    // The annotations model remains available to application actions, but is
    // intentionally not a primary navigation destination.
    m_reviewsWidget = new Reviews(nullptr, m_document);

    m_redbeamOutlineContainer = new QWidget(nullptr);
    m_redbeamOutlineContainer->setObjectName(QStringLiteral("redbeamOutlineContainer"));
    auto *outlineLayout = new QVBoxLayout(m_redbeamOutlineContainer);
    outlineLayout->setContentsMargins(0, 0, 0, 0);
    outlineLayout->setSpacing(0);
    m_redbeamOutlineTabs = new QTabWidget(m_redbeamOutlineContainer);
    m_redbeamOutlineTabs->setObjectName(QStringLiteral("redbeamOutlineTabs"));
    m_redbeamOutlineTabs->setDocumentMode(true);
    m_bookmarkList = new BookmarkList(m_document, nullptr);
    m_redbeamOutlineTabs->addTab(m_toc, i18n("Contents"));
    m_redbeamOutlineTabs->addTab(m_bookmarkList, i18n("Bookmarks"));
    outlineLayout->addWidget(m_redbeamOutlineTabs);
    m_sidebar->addItem(m_redbeamOutlineContainer,
                       RedbeamIcons::icon(QStringLiteral("contents"), RedbeamIcons::Role::Default),
                       i18n("Contents and bookmarks"));

    m_redbeamSearchPanel = new QWidget(nullptr);
    m_redbeamSearchPanel->setObjectName(QStringLiteral("redbeamSearchPanel"));
    auto *searchLayout = new QVBoxLayout(m_redbeamSearchPanel);
    searchLayout->setContentsMargins(8, 8, 8, 8);
    searchLayout->setSpacing(6);
    auto *searchTitle = new QLabel(i18n("Search current PDF").toUpper(), m_redbeamSearchPanel);
    searchTitle->setObjectName(QStringLiteral("redbeamSearchTitle"));
    {
        // Section headers are uppercase micro-labels with +0.8px tracking;
        // stylesheets cannot express letter-spacing, so set it on the font.
        QFont sectionFont = searchTitle->font();
        sectionFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        searchTitle->setFont(sectionFont);
    }
    searchLayout->addWidget(searchTitle);
    m_searchWidget = new SearchWidget(m_redbeamSearchPanel, m_document);
    m_searchWidget->setObjectName(QStringLiteral("redbeamPdfSearchInput"));
    searchLayout->addWidget(m_searchWidget);
    m_redbeamSearchResults = new QListWidget(m_redbeamSearchPanel);
    m_redbeamSearchResults->setObjectName(QStringLiteral("redbeamPdfSearchResults"));
    m_redbeamSearchResults->setWordWrap(true);
    m_redbeamSearchResults->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_redbeamSearchResults->setSelectionMode(QAbstractItemView::SingleSelection);
    m_redbeamSearchResults->setMouseTracking(true);
    m_redbeamSearchResults->setItemDelegate(new PdfSearchResultDelegate(m_redbeamSearchResults));
    searchLayout->addWidget(m_redbeamSearchResults, 1);
    auto rebuildSearchResults = [this, searchTitle](const QString &requestedQuery) {
        if (!m_redbeamSearchResults || !m_searchWidget) return;
        QElapsedTimer presentationTimer;
        presentationTimer.start();
        m_redbeamSearchResults->clear();
        const QString query = requestedQuery.trimmed();
        if (query.size() < 3) {
            searchTitle->setText(i18n("Search current PDF").toUpper());
            return;
        }
        int displayedCount = 0;
        int totalCount = 0;
        if (m_redbeamProjectSession && !m_redbeamProjectDocumentId.isEmpty()) {
            const RedbeamQueryResult indexed = m_redbeamProjectSession->queries()->execute(
                {RedbeamQueryType::SearchProject,
                 {{QStringLiteral("text"), query},
                  {QStringLiteral("documentId"), m_redbeamProjectDocumentId},
                  {QStringLiteral("limit"), 60}}});
            if (indexed.ok) {
                const QJsonArray matches = indexed.data.value(QStringLiteral("matches")).toArray();
                for (const QJsonValue &value : matches) {
                    const QJsonObject match = value.toObject();
                    QString excerpt = match.value(QStringLiteral("snippet")).toString();
                    excerpt.replace(QStringLiteral("<b>"), QString()).replace(QStringLiteral("</b>"), QString());
                    auto *item = new QListWidgetItem(m_redbeamSearchResults);
                    item->setData(Qt::UserRole, match.value(QStringLiteral("pageNumber")).toInt());
                    item->setData(Qt::UserRole + 1, excerpt);
                    item->setData(Qt::UserRole + 2, query);
                    item->setData(Qt::UserRole + 3, 1);
                    item->setData(Qt::UserRole + 4, true);
                    item->setToolTip(excerpt);
                    ++displayedCount;
                }
                totalCount = matches.size();
            }
        }
        if (totalCount == 0) {
            auto *item = new QListWidgetItem(i18n("No matches in this PDF"), m_redbeamSearchResults);
            item->setFlags(Qt::NoItemFlags);
            item->setSizeHint(QSize(0, 36));
            searchTitle->setText(i18n("0 results").toUpper());
        } else if (displayedCount < totalCount) {
            searchTitle->setText(i18n("Showing %1 of %2", displayedCount, totalCount).toUpper());
        } else {
            searchTitle->setText(i18np("%1 result", "%1 results", totalCount).toUpper());
        }
        redbeamPartUiLog(QStringLiteral("search-sidebar queryLength=%1 results=%2 durationMs=%3 indexed=%4")
                             .arg(query.size())
                             .arg(totalCount)
                             .arg(presentationTimer.elapsed())
                             .arg(m_redbeamProjectSession && !m_redbeamProjectDocumentId.isEmpty() ? QStringLiteral("true") : QStringLiteral("false")));
    };
    auto *searchPresentationTimer = new QTimer(m_redbeamSearchPanel);
    searchPresentationTimer->setSingleShot(true);
    searchPresentationTimer->setInterval(160);
    connect(searchPresentationTimer, &QTimer::timeout, this, [this, rebuildSearchResults] {
        if (m_searchWidget) rebuildSearchResults(m_searchWidget->searchText());
    });
    if (QLineEdit *searchLineEdit = m_searchWidget->findChild<QLineEdit *>(QStringLiteral("redbeamPdfSearchLineEdit"))) {
        connect(searchLineEdit, &QLineEdit::textChanged, this, [searchTitle, searchPresentationTimer, rebuildSearchResults](const QString &query) {
            if (query.trimmed().size() < 3) {
                searchPresentationTimer->stop();
                rebuildSearchResults(query);
                return;
            }
            searchTitle->setText(i18n("Searching current PDF…").toUpper());
            searchPresentationTimer->start();
        });
    }
    connect(m_document, &Okular::Document::searchFinished, this, [this, rebuildSearchResults](int searchId, Okular::Document::SearchStatus status) {
        if (searchId == SW_SEARCH_ID && status != Okular::Document::SearchCancelled && m_searchWidget) {
            rebuildSearchResults(m_searchWidget->searchText());
        }
    });
    const auto centerSearchResult = [this](QListWidgetItem *item) {
        if (!item || !item->data(Qt::UserRole).isValid() || !m_document || !m_pageView) return;
        const int pageIndex = item->data(Qt::UserRole).toInt();
        const QString query = item->data(Qt::UserRole + 2).toString();
        const int occurrence = qMax(1, item->data(Qt::UserRole + 3).toInt());
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page || query.isEmpty()) return;
        std::unique_ptr<Okular::RegularAreaRect> lastMatch;
        for (int index = 0; index < occurrence; ++index) {
            Okular::RegularAreaRect *found = page->findText(920001,
                                                            query,
                                                            lastMatch ? Okular::NextResult : Okular::FromTop,
                                                            Qt::CaseInsensitive,
                                                            lastMatch.get());
            if (!found) break;
            lastMatch.reset(found);
        }
        if (!lastMatch || lastMatch->isEmpty()) {
            m_document->setViewportPage(pageIndex, nullptr, true);
            return;
        }
        QRectF target;
        for (const Okular::NormalizedRect &rect : *lastMatch) {
            const QRectF next(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
            target = target.isNull() ? next : target.united(next);
        }
        m_pageView->redbeamAutomationCenterOn(pageIndex, target, 0.0);
    };
    connect(m_redbeamSearchResults, &QListWidget::itemActivated, this, centerSearchResult);
    connect(m_redbeamSearchResults, &QListWidget::itemClicked, this, centerSearchResult);
    m_sidebar->addItem(m_redbeamSearchPanel,
                       RedbeamIcons::icon(QStringLiteral("search"), RedbeamIcons::Role::Default),
                       i18n("Search current PDF"));

    m_redbeamScopeStore = new RedbeamScopeStore(this);

    // [left toolbox optional item: Signature Panel] | []
    m_signaturePanel = new SignaturePanel(m_document, nullptr);
    connect(m_signaturePanel.data(), &SignaturePanel::documentHasSignatures, this, &Part::enableSidebarSignaturesItem);

    // widgets: [../miniBarContainer] | []
#ifdef OKULAR_ENABLE_MINIBAR
    QWidget *miniBarContainer = new QWidget(0);
    m_sidebar->setBottomWidget(miniBarContainer);
    QVBoxLayout *miniBarLayout = new QVBoxLayout(miniBarContainer);
    miniBarLayout->setContentsMargins(0, 0, 0, 0);
    // widgets: [../[spacer/..]] | []
    miniBarLayout->addItem(new QSpacerItem(6, 6, QSizePolicy::Fixed, QSizePolicy::Fixed));
    // widgets: [../[../MiniBar]] | []
    QFrame *bevelContainer = new QFrame(miniBarContainer);
    bevelContainer->setFrameStyle(QFrame::StyledPanel | QFrame::Sunken);
    QVBoxLayout *bevelContainerLayout = new QVBoxLayout(bevelContainer);
    bevelContainerLayout->setContentsMargins(4, 4, 4, 4);
    m_progressWidget = new ProgressWidget(bevelContainer, m_document);
    bevelContainerLayout->addWidget(m_progressWidget);
    miniBarLayout->addWidget(bevelContainer);
    miniBarLayout->addItem(new QSpacerItem(6, 6, QSizePolicy::Fixed, QSizePolicy::Fixed));
#endif

    // widgets: [] | [right 'pageView']
    QWidget *rightContainer = new QWidget(nullptr);
    m_sidebar->setMainWidget(rightContainer);
    QVBoxLayout *rightLayout = new QVBoxLayout(rightContainer);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);
    //	KToolBar * rtb = new KToolBar( rightContainer, "mainToolBarSS" );
    //	rightLayout->addWidget( rtb );
    m_migrationMessage = new KMessageWidget(rightContainer);
    m_migrationMessage->setVisible(false);
    m_migrationMessage->setWordWrap(true);
    m_migrationMessage->setMessageType(KMessageWidget::Warning);
    m_migrationMessage->setPosition(KMessageWidget::Position::Header);
    m_migrationMessage->setText(
        i18n("This document contains annotations or form data that were saved internally by a previous Okular version. Internal storage is <b>no longer supported</b>.<br/>Please save to a file in order to move them if you want to continue "
             "to edit the document."));
    rightLayout->addWidget(m_migrationMessage);
    m_topMessage = new KMessageWidget(rightContainer);
    m_topMessage->setVisible(false);
    m_topMessage->setWordWrap(true);
    m_topMessage->setMessageType(KMessageWidget::Information);
    m_topMessage->setPosition(KMessageWidget::Position::Header);
    m_topMessage->setText(i18n("This document has embedded files. <a href=\"okular:/embeddedfiles\">Click here to see them</a> or go to File -> Embedded Files."));
    m_topMessage->setIcon(QIcon::fromTheme(QStringLiteral("mail-attachment")));
    connect(m_topMessage, &KMessageWidget::linkActivated, this, &Part::slotShowEmbeddedFiles);
    rightLayout->addWidget(m_topMessage);
    m_formsMessage = new KMessageWidget(rightContainer);
    m_formsMessage->setVisible(false);
    m_formsMessage->setWordWrap(true);
    m_formsMessage->setMessageType(KMessageWidget::Information);
    m_formsMessage->setPosition(KMessageWidget::Position::Header);
    rightLayout->addWidget(m_formsMessage);
    m_infoMessage = new KMessageWidget(rightContainer);
    m_infoMessage->setVisible(false);
    m_infoMessage->setWordWrap(true);
    m_infoMessage->setMessageType(KMessageWidget::Information);
    m_infoMessage->setPosition(KMessageWidget::Position::Header);
    rightLayout->addWidget(m_infoMessage);
    m_infoTimer = new QTimer();
    m_infoTimer->setSingleShot(true);
    connect(m_infoTimer, &QTimer::timeout, m_infoMessage, &KMessageWidget::animatedHide);
    m_signatureMessage = new KMessageWidget(rightContainer);
    m_signatureMessage->setVisible(false);
    m_signatureMessage->setWordWrap(true);
    m_signatureMessage->setPosition(KMessageWidget::Position::Header);
    rightLayout->addWidget(m_signatureMessage);
#if HAVE_NEW_SIGNATURE_API
    m_signatureInProgressMessage = new KMessageWidget(rightContainer);
    m_signatureInProgressMessage->setCloseButtonVisible(false);
    m_signatureInProgressMessage->setVisible(false);
    m_signatureInProgressMessage->setWordWrap(true);
    m_signatureInProgressMessage->setText(i18n("Signing in progress. You can adjust the position and size of the signature"));
    m_signatureInProgressMessage->setPosition(KMessageWidget::Position::Header);
    QAction *finishSigningAction = new QAction(QIcon::fromTheme(QStringLiteral("dialog-ok-apply")), i18nc("@action:button finish the signing process", "Finish Signing"), this);
    connect(finishSigningAction, &QAction::triggered, this, &Part::finishSigning);
    m_signatureInProgressMessage->addAction(finishSigningAction);
    rightLayout->addWidget(m_signatureInProgressMessage);
#endif
    auto *contentSplitter = new QSplitter(Qt::Horizontal, rightContainer);
    contentSplitter->setChildrenCollapsible(false);
    rightLayout->addWidget(contentSplitter, 1);

    auto *documentPane = new QWidget(nullptr);
    auto *documentPaneLayout = new QVBoxLayout(documentPane);
    documentPaneLayout->setContentsMargins(0, 0, 0, 0);
    documentPaneLayout->setSpacing(0);

    m_pageView = new PageView(documentPane, m_document);
    m_pageView->setObjectName(QStringLiteral("redbeamDocumentViewport"));
    rightContainer->setFocusProxy(m_pageView);
    QMetaObject::invokeMethod(m_pageView, "setFocus", Qt::QueuedConnection); // usability setting
    //    m_splitter->setFocusProxy(m_pageView);
    connect(m_pageView.data(), &PageView::rightClick, this, &Part::slotShowMenu);
    connect(m_pageView, &PageView::triggerSearch, this, [this](const QString &searchText) {
        m_findBar->startSearch(searchText);
        slotShowFindBar();
    });
    connect(m_document, &Document::error, this, &Part::errorMessage);
    connect(m_document, &Document::warning, this, &Part::warningMessage);
    connect(m_document, &Document::notice, this, &Part::noticeMessage);
#ifndef REDBEAM_FOCUSED_BUILD
    connect(m_document, &Document::sourceReferenceActivated, this, &Part::slotHandleActivatedSourceReference);
#endif
    connect(m_pageView.data(), &PageView::fitWindowToPage, this, &Part::fitWindowToPage);
    documentPaneLayout->addWidget(m_pageView);
    m_layers->setPageView(m_pageView);
    m_signaturePanel->setPageView(m_pageView);
    m_findBar = new FindBar(m_document, documentPane);
    documentPaneLayout->addWidget(m_findBar);
    m_bottomBar = new QWidget(documentPane);
    QHBoxLayout *bottomBarLayout = new QHBoxLayout(m_bottomBar);
    m_pageSizeLabel = new PageSizeLabel(m_bottomBar, m_document);
    bottomBarLayout->setContentsMargins(0, 0, 0, 0);
    bottomBarLayout->setSpacing(0);
    bottomBarLayout->addItem(new QSpacerItem(5, 5, QSizePolicy::Expanding, QSizePolicy::Minimum));
    m_miniBarLogic = new MiniBarLogic(this, m_document);
    m_miniBar = new MiniBar(m_bottomBar, m_miniBarLogic);
    bottomBarLayout->addWidget(m_miniBar);
    bottomBarLayout->addWidget(m_pageSizeLabel);
    documentPaneLayout->addWidget(m_bottomBar);

    m_redbeamScopePanel = new RedbeamScopePanel(m_redbeamScopeStore, m_document, m_pageView, m_pageView ? m_pageView->annotator() : nullptr, nullptr);
    connect(m_redbeamScopePanel, &RedbeamScopePanel::documentContextHydrated, this, [this](const QString &documentPath, int generation) {
        if (documentPath == realUrl().toDisplayString(QUrl::PreferLocalFile)) {
            redbeamCompleteDocumentContextHydration(documentPath, generation);
            redbeamSynchronizeProjectPages();
            redbeamImportLegacyCalibrations();
            redbeamProjectAllMarkups();
            updateRedbeamScalePresetCombo();
        }
    });
    m_redbeamScopePanel->setMinimumWidth(280);
    m_redbeamScopePanel->setMaximumWidth(330);
    m_redbeamScopeHud = new RedbeamScopeHud(m_redbeamScopeStore, m_pageView, m_pageView ? m_pageView->annotator() : nullptr, documentPane);
    m_redbeamScopeHud->setScopePanel(m_redbeamScopePanel);
    contentSplitter->addWidget(documentPane);
    contentSplitter->addWidget(m_redbeamScopePanel);
    contentSplitter->setStretchFactor(0, 1);
    contentSplitter->setStretchFactor(1, 0);
    contentSplitter->setSizes({1200, 320});

    m_pageNumberTool = new MiniBar(nullptr, m_miniBarLogic);

    connect(m_findBar, &FindBar::forwardKeyPressEvent, m_pageView, &PageView::externalKeyPressEvent);
    connect(m_findBar, &FindBar::onCloseButtonPressed, m_pageView, QOverload<>::of(&PageView::setFocus));
    connect(m_miniBar, &MiniBar::forwardKeyPressEvent, m_pageView, &PageView::externalKeyPressEvent);
    connect(m_pageView.data(), &PageView::escPressed, m_findBar, &FindBar::resetSearch);
    connect(m_pageNumberTool, &MiniBar::forwardKeyPressEvent, m_pageView, &PageView::externalKeyPressEvent);
    connect(m_pageView.data(), &PageView::requestOpenNewlySignedFile, this, &Part::requestOpenNewlySignedFile);

    updateRedbeamScopeDocumentContext();
#if HAVE_NEW_SIGNATURE_API
    connect(m_pageView.data(), &PageView::signingStarted, this, [this] { m_signatureInProgressMessage->setVisible(true); });
#endif

    connect(m_reviewsWidget.data(), &Reviews::openAnnotationWindow, m_pageView.data(), &PageView::openAnnotationWindow);

    // add document observers
    m_document->addObserver(this);
    m_document->addObserver(m_thumbnailList);
    m_document->addObserver(m_pageView);
    m_document->registerView(m_pageView);
    m_document->addObserver(m_toc);
    m_document->addObserver(m_miniBarLogic);
#ifdef OKULAR_ENABLE_MINIBAR
    m_document->addObserver(m_progressWidget);
#endif
    m_document->addObserver(m_reviewsWidget);
    m_document->addObserver(m_pageSizeLabel);
    m_document->addObserver(m_bookmarkList);
    m_document->addObserver(m_signaturePanel);

    connect(m_document->bookmarkManager(), &BookmarkManager::saved, this, &Part::slotRebuildBookmarkMenu);

    setupViewerActions();

    if (m_embedMode != ViewerWidgetMode) {
        setupActions();
    } else {
        setViewerShortcuts();
    }

    // document watcher and reloader
    m_watcher = new KDirWatch(this);
    connect(m_watcher, &KDirWatch::dirty, this, &Part::slotFileDirty);
    connect(m_watcher, &KDirWatch::created, this, &Part::slotFileDirty);
    connect(m_watcher, &KDirWatch::deleted, this, &Part::slotFileDirty);
    m_dirtyHandler = new QTimer(this);
    m_dirtyHandler->setSingleShot(true);
    connect(m_dirtyHandler, &QTimer::timeout, this, [this] { slotAttemptReload(); });

    m_redbeamAutosaveTimer = new QTimer(this);
    m_redbeamAutosaveTimer->setSingleShot(true);
    connect(m_redbeamAutosaveTimer, &QTimer::timeout, this, &Part::redbeamRunAutosave);

    m_maxRecentItems = Okular::Settings::maxRecentItems();

    slotNewConfig();

    // keep us informed when the user changes settings
    connect(Okular::Settings::self(), &KCoreConfigSkeleton::configChanged, this, &Part::slotNewConfig);

#if HAVE_SPEECH
    // [SPEECH] check for TTS presence and usability
    Okular::Settings::setUseTTS(true);
    Okular::Settings::self()->save();
#endif

    rebuildBookmarkMenu(false);

    if (m_embedMode == ViewerWidgetMode) {
        // set the XML-UI resource file for the viewer mode
        setXMLFile(QStringLiteral("part-viewermode.rc"));
    } else {
        // set our main XML-UI resource file
        setXMLFile(QStringLiteral("part.rc"));
    }

    m_pageView->setupBaseActions(actionCollection());

    m_sidebar->setSidebarVisibility(false);
    if (m_embedMode != PrintPreviewMode) {
        // now set up actions that are required for all remaining modes
        m_pageView->setupViewerActions(actionCollection());
        // and if we are not in viewer mode, we want the full GUI
        if (m_embedMode != ViewerWidgetMode) {
            unsetDummyMode();
        }
    }

    // ensure history actions are in the correct state
    updateViewActions();

    // also update the state of the actions in the page view
    m_pageView->updateActionState(false, false);

    // Apply the retired-action policy before any project is attached so the
    // focused product never exposes upstream-only commands on its welcome or
    // standalone-document surfaces.
    setRedbeamWorkspaceMode(RedbeamWorkspaceMode::Classic);

    if (m_embedMode == NativeShellMode) {
        m_sidebar->setAutoFillBackground(false);
    }

    m_redbeamAutomationBridge = new RedbeamAutomationBridge(this);

#ifdef OKULAR_KEEP_FILE_OPEN
    m_keeper = new FileKeeper();
#endif
}

void Part::setupConfigSkeleton(const QVariantList &args)
{
    const QLatin1String configFileName("okularpartrc");

    // first, we check if a config file name has been specified
    QString configFilePath = detectConfigFileName(args);

    if (configFilePath.isEmpty()) {
        configFilePath = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QLatin1Char('/') + configFileName;
    }

    KSharedConfigPtr config = KSharedConfig::openConfig(configFilePath);

    // Configuration update: SlidesTransitionsEnabled -> SlidesTransition = NoTransitions.
    // See https://invent.kde.org/graphics/okular/-/merge_requests/357
    KConfigGroup slidesConfigGroup = config.data()->group(QStringLiteral("Dlg Presentation"));
    if (slidesConfigGroup.readEntry<bool>("SlidesTransitionsEnabled", true) == false) {
        slidesConfigGroup.writeEntry("SlidesTransition", "NoTransitions");
    }
    slidesConfigGroup.deleteEntry("SlidesTransitionsEnabled");
    config.data()->sync();

    Okular::Settings::instance(config);
}

void Part::setupViewerActions()
{
    // ACTIONS
    KActionCollection *ac = actionCollection();

    // Page Traversal actions
    m_gotoPage = KStandardAction::gotoPage(this, SLOT(slotGoToPage()), ac);
    ac->setDefaultShortcuts(m_gotoPage, KStandardShortcut::gotoLine());
    // dirty way to activate gotopage when pressing miniBar's button
    connect(m_miniBar.data(), &MiniBar::gotoPage, m_gotoPage, &QAction::trigger);
    connect(m_pageNumberTool.data(), &MiniBar::gotoPage, m_gotoPage, &QAction::trigger);

    m_prevPage = KStandardAction::prior(this, SLOT(slotPreviousPage()), ac);
    m_prevPage->setIconText(i18nc("Previous page", "Previous"));
    m_prevPage->setToolTip(i18n("Go back to the Previous Page"));
    m_prevPage->setWhatsThis(i18n("Moves to the previous page of the document"));
    ac->setDefaultShortcut(m_prevPage, QKeySequence());
    // dirty way to activate prev page when pressing miniBar's button
    connect(m_miniBar.data(), &MiniBar::prevPage, m_prevPage, &QAction::trigger);
    connect(m_pageNumberTool.data(), &MiniBar::prevPage, m_prevPage, &QAction::trigger);
#ifdef OKULAR_ENABLE_MINIBAR
    connect(m_progressWidget, SIGNAL(prevPage()), m_prevPage, SLOT(trigger()));
#endif

    m_nextPage = KStandardAction::next(this, SLOT(slotNextPage()), ac);
    m_nextPage->setIconText(i18nc("Next page", "Next"));
    m_nextPage->setToolTip(i18n("Advance to the Next Page"));
    m_nextPage->setWhatsThis(i18n("Moves to the next page of the document"));
    ac->setDefaultShortcut(m_nextPage, QKeySequence());
    // dirty way to activate next page when pressing miniBar's button
    connect(m_miniBar.data(), &MiniBar::nextPage, m_nextPage, &QAction::trigger);
    connect(m_pageNumberTool.data(), &MiniBar::nextPage, m_nextPage, &QAction::trigger);
#ifdef OKULAR_ENABLE_MINIBAR
    connect(m_progressWidget, SIGNAL(nextPage()), m_nextPage, SLOT(trigger()));
#endif

    m_beginningOfDocument = KStandardAction::firstPage(this, SLOT(slotGotoFirst()), ac);
    ac->addAction(QStringLiteral("first_page"), m_beginningOfDocument);
    m_beginningOfDocument->setText(i18n("Beginning of the document"));
    m_beginningOfDocument->setWhatsThis(i18n("Moves to the beginning of the document"));

    m_endOfDocument = KStandardAction::lastPage(this, SLOT(slotGotoLast()), ac);
    ac->addAction(QStringLiteral("last_page"), m_endOfDocument);
    m_endOfDocument->setText(i18n("End of the document"));
    m_endOfDocument->setWhatsThis(i18n("Moves to the end of the document"));

    // we do not want back and next in history in the dummy mode
    m_historyBack = nullptr;
    m_historyNext = nullptr;

    m_addBookmark = KStandardAction::addBookmark(this, SLOT(slotAddBookmark()), ac);
    m_addBookmarkText = m_addBookmark->text();
    m_addBookmarkIcon = m_addBookmark->icon();
    m_bookmarkList->setAddBookmarkAction(m_addBookmark);

    m_renameBookmark = ac->addAction(QStringLiteral("rename_bookmark"));
    m_renameBookmark->setText(i18n("Rename Bookmark"));
    m_renameBookmark->setIcon(QIcon::fromTheme(QStringLiteral("edit-rename")));
    m_renameBookmark->setWhatsThis(i18n("Rename the current bookmark"));
    connect(m_renameBookmark, &QAction::triggered, this, &Part::slotRenameCurrentViewportBookmark);

    m_prevBookmark = ac->addAction(QStringLiteral("previous_bookmark"));
    m_prevBookmark->setText(i18n("Previous Bookmark"));
    m_prevBookmark->setIcon(QIcon::fromTheme(QStringLiteral("go-up-search")));
    m_prevBookmark->setWhatsThis(i18n("Go to the previous bookmark"));
    connect(m_prevBookmark, &QAction::triggered, this, &Part::slotPreviousBookmark);

    m_nextBookmark = ac->addAction(QStringLiteral("next_bookmark"));
    m_nextBookmark->setText(i18n("Next Bookmark"));
    m_nextBookmark->setIcon(QIcon::fromTheme(QStringLiteral("go-down-search")));
    m_nextBookmark->setWhatsThis(i18n("Go to the next bookmark"));
    connect(m_nextBookmark, &QAction::triggered, this, &Part::slotNextBookmark);

    m_copy = nullptr;
    m_copyWithoutLineBreaks = nullptr;

    m_selectAll = nullptr;
    m_selectCurrentPage = nullptr;

    // Find and other actions
    m_find = KStandardAction::find(this, SLOT(slotShowFindBar()), ac);
    QList<QKeySequence> s = m_find->shortcuts();
    s.append(QKeySequence(Qt::Key_Slash));
    ac->setDefaultShortcuts(m_find, s);
    m_find->setEnabled(false);

    m_findNext = KStandardAction::findNext(this, SLOT(slotFindNext()), ac);
    m_findNext->setEnabled(false);

    m_findPrev = KStandardAction::findPrev(this, SLOT(slotFindPrev()), ac);
    m_findPrev->setEnabled(false);

    m_commandPalette = nullptr;
    m_save = nullptr;
    m_saveAs = nullptr;
    m_openContainingFolder = nullptr;

    m_hamburgerMenuAction = nullptr;

    QAction *prefs = KStandardAction::preferences(this, SLOT(slotPreferences()), ac);
    if (m_embedMode == NativeShellMode) {
        prefs->setText(i18n("Settings…"));
    } else {
        // TODO: improve this message
        prefs->setText(i18n("Configure Viewer…"));
    }

    QAction *genPrefs = new QAction(ac);
    ac->addAction(QStringLiteral("options_configure_generators"), genPrefs);
    if (m_embedMode == ViewerWidgetMode) {
        genPrefs->setText(i18n("Viewer rendering settings…"));
    } else {
        genPrefs->setText(i18n("PDF rendering settings…"));
    }
    genPrefs->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
    genPrefs->setEnabled(m_document->configurableGenerators() > 0);
    connect(genPrefs, &QAction::triggered, this, &Part::slotGeneratorPreferences);

    m_printPreview = KStandardAction::printPreview(this, SLOT(slotPrintPreview()), ac);
    m_printPreview->setEnabled(false);

    m_showLeftPanel = nullptr;
    m_showBottomBar = nullptr;
    m_showSignaturePanel = nullptr;

    m_showProperties = ac->addAction(QStringLiteral("properties"));
    m_showProperties->setText(i18n("&Properties"));
    m_showProperties->setIcon(QIcon::fromTheme(QStringLiteral("document-properties")));
    ac->setDefaultShortcuts(m_showProperties, {QKeySequence(Qt::ALT | Qt::Key_Return)});
    connect(m_showProperties, &QAction::triggered, this, &Part::slotShowProperties);
    m_showProperties->setEnabled(false);

    m_showEmbeddedFiles = nullptr;
    m_showPresentation = nullptr;

    m_exportAs = nullptr;
    m_redbeamTakeoffExport = nullptr;
    m_exportAsMenu = nullptr;
    m_exportAsText = nullptr;
    m_exportAsDocArchive = nullptr;

#if HAVE_PURPOSE
    m_share = nullptr;
    m_shareMenu = nullptr;
#endif

    m_presentationDrawingActions = nullptr;

    m_aboutBackend = ac->addAction(QStringLiteral("help_about_backend"));
    m_aboutBackend->setText(i18n("About Backend"));
    m_aboutBackend->setEnabled(false);
    connect(m_aboutBackend, &QAction::triggered, this, &Part::slotAboutBackend);

    QAction *reloadAction = ac->add<QAction>(QStringLiteral("file_reload"));
    reloadAction->setText(i18n("Reloa&d"));
    reloadAction->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh")));
    reloadAction->setWhatsThis(i18n("Reload the current document from disk."));
    connect(reloadAction, &QAction::triggered, this, &Part::slotReload);
    ac->setDefaultShortcuts(reloadAction, KStandardShortcut::reload());
    m_reload = reloadAction;

    m_closeFindBar = ac->addAction(QStringLiteral("close_find_bar"), this, SLOT(slotHideFindBar()));
    m_closeFindBar->setText(i18n("Close &Find Bar"));
    ac->setDefaultShortcut(m_closeFindBar, QKeySequence(Qt::Key_Escape));
    m_closeFindBar->setEnabled(false);

    m_redbeamScalePresetCombo = new QComboBox(nullptr);
    m_redbeamScalePresetCombo->setObjectName(QStringLiteral("redbeamScalePresetCombo"));
    m_redbeamScalePresetCombo->setToolTip(i18n("Apply a Redbeam drawing scale preset to the current page only."));
    m_redbeamScalePresetCombo->setMaximumWidth(220);
    m_redbeamScalePresetCombo->addItem(i18n("Scale"), QVariant());
    for (const auto &preset : redbeamScalePresetFeetPerDrawingInch()) {
        // Store drawing-scale feet per plotted inch. Convert to Okular page
        // units only when applying because Okular page coordinates are scaled
        // by the generator DPI, not fixed 72-point PDF units.
        m_redbeamScalePresetCombo->addItem(preset.first, preset.second);
    }
    connect(m_redbeamScalePresetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &Part::slotRedbeamScalePresetSelected);
    QWidgetAction *redbeamScalePreset = new QWidgetAction(ac);
    redbeamScalePreset->setText(i18n("Redbeam Scale"));
    redbeamScalePreset->setDefaultWidget(m_redbeamScalePresetCombo);
    ac->addAction(QStringLiteral("redbeam_preset_scale"), redbeamScalePreset);

    int redbeamScalePresetIndex = 0;
    for (const auto &preset : redbeamScalePresetFeetPerDrawingInch()) {
        QAction *presetAction = ac->addAction(QStringLiteral("redbeam_scale_preset_%1").arg(redbeamScalePresetIndex++));
        presetAction->setText(i18n("Set Page Scale: %1", preset.first));
        presetAction->setIcon(RedbeamIcons::icon(QStringLiteral("ruler")));
        presetAction->setToolTip(i18n("Apply %1 to the current page.", preset.first));
        presetAction->setProperty("redbeamScalePresetAction", true);
        presetAction->setProperty("redbeamScalePresetFeetPerDrawingInch", preset.second);
        connect(presetAction, &QAction::triggered, this, [this, preset]() {
            if (!m_redbeamScalePresetCombo) {
                return;
            }
            for (int index = 1; index < m_redbeamScalePresetCombo->count(); ++index) {
                bool ok = false;
                const double value = m_redbeamScalePresetCombo->itemData(index).toDouble(&ok);
                if (ok && qAbs(value - preset.second) <= 1e-9) {
                    slotRedbeamScalePresetSelected(index);
                    return;
                }
            }
        });
    }

    QAction *redbeamManualCalibration = ac->addAction(QStringLiteral("redbeam_manual_calibration"));
    redbeamManualCalibration->setText(i18n("Set Page Scale: Calibrate from Drawing"));
    redbeamManualCalibration->setIcon(RedbeamIcons::icon(QStringLiteral("ruler")));
    redbeamManualCalibration->setToolTip(i18n("Draw a calibration line and enter its real-world length for the current page."));
    connect(redbeamManualCalibration, &QAction::triggered, this, [this]() {
        if (!m_pageView || !m_pageView->annotator()) {
            return;
        }
        constexpr int RedbeamCalibrateScaleToolId = 19;
        m_pageView->annotator()->activateBuiltinTool(RedbeamCalibrateScaleToolId, PageViewAnnotator::ShowTip::Yes);
        m_pageView->setFocus();
    });

    QAction *redbeamApplyScaleSeries = ac->addAction(QStringLiteral("redbeam_apply_scale_series"));
    redbeamApplyScaleSeries->setText(i18n("Apply Scale to Series Pages"));
    redbeamApplyScaleSeries->setIcon(RedbeamIcons::icon(QStringLiteral("ruler")));
    redbeamApplyScaleSeries->setToolTip(i18n("Apply the current page's scale calibration to every sheet in the same series (for example A-4xx)."));
    ac->setDefaultShortcut(redbeamApplyScaleSeries, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    connect(redbeamApplyScaleSeries, &QAction::triggered, this, &Part::slotRedbeamApplyScaleToSeries);

    struct RedbeamPaletteTool {
        const char *id;
        QString label;
        const char *icon;
    };
    const RedbeamPaletteTool redbeamPaletteTools[] = {
        {"area", i18n("Area Takeoff"), "polygon"},
        {"linear", i18n("Linear Takeoff"), "direction"},
        {"count", i18n("Count Takeoff"), "crosshair"},
        {"cutout", i18n("Cutout"), "rectangle-selection"},
        {"highlight", i18n("Highlight"), "highlighter"},
        {"callout", i18n("Callout"), "comment"},
    };
    QAction *redbeamPanTool = ac->addAction(QStringLiteral("redbeam_tool_pan"));
    redbeamPanTool->setText(i18n("Pan Tool"));
    redbeamPanTool->setIcon(RedbeamIcons::icon(QStringLiteral("move")));
    connect(redbeamPanTool, &QAction::triggered, this, [this]() {
        if (QAction *pan = actionCollection()->action(QStringLiteral("mouse_drag"))) pan->trigger();
    });
    for (const RedbeamPaletteTool &tool : redbeamPaletteTools) {
        const QString toolId = QString::fromLatin1(tool.id);
        QAction *toolAction = ac->addAction(QStringLiteral("redbeam_tool_%1").arg(toolId));
        toolAction->setText(tool.label);
        toolAction->setIcon(RedbeamIcons::icon(QString::fromLatin1(tool.icon)));
        toolAction->setToolTip(i18n("Activate %1 for the current scope.", tool.label));
        connect(toolAction, &QAction::triggered, this, [this, toolId]() {
            if (!m_redbeamScopePanel) return;
            const QString scopeId = m_redbeamScopePanel->activeScopeId();
            if (scopeId.isEmpty()) {
                displayInfoMessage(i18n("Select a scope before choosing a scope tool."), KMessageWidget::Information, 2500);
                return;
            }
            m_redbeamScopePanel->activateWorkspaceTool(scopeId, toolId);
        });
    }

    QWidgetAction *pageno = new QWidgetAction(ac);
    pageno->setText(i18n("Page Number"));
    pageno->setDefaultWidget(m_pageNumberTool);
    ac->addAction(QStringLiteral("page_number"), pageno);

    QAction *configureColorModes = new QAction(i18nc("@action", "Accessibility color settings…"), ac);
    ac->addAction(QStringLiteral("options_configure_color_modes"), configureColorModes);
    configureColorModes->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
    connect(configureColorModes, &QAction::triggered, this, &Part::slotAccessibilityPreferences);
}

void Part::setViewerShortcuts()
{
    KActionCollection *ac = actionCollection();

    ac->setDefaultShortcut(m_gotoPage, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_G));
    ac->setDefaultShortcut(m_find, QKeySequence());

    ac->setDefaultShortcut(m_findNext, QKeySequence());
    ac->setDefaultShortcut(m_findPrev, QKeySequence());

    ac->setDefaultShortcut(m_addBookmark, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B));

    ac->setDefaultShortcut(m_beginningOfDocument, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Home));
    ac->setDefaultShortcut(m_endOfDocument, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_End));

    QAction *action = static_cast<QAction *>(ac->action(QStringLiteral("file_reload")));
    if (action) {
        ac->setDefaultShortcut(action, QKeySequence(Qt::ALT | Qt::Key_F5));
    }
}

void Part::setupActions()
{
    KActionCollection *ac = actionCollection();

    auto manager = new KColorSchemeManager(this);
    KActionMenu *schemeMenu = KColorSchemeMenu::createMenu(manager, this);
    ac->addAction(QStringLiteral("colorscheme_menu"), schemeMenu->menu()->menuAction());

    m_copy = KStandardAction::create(KStandardAction::Copy, nullptr, nullptr, ac);
    connect(m_copy, &QAction::triggered, m_pageView, [this]() { m_pageView->copyTextSelection(PageView::TextCopyMode::AsProvided); });

    // Copy-without-line-breaks action
    m_copyWithoutLineBreaks = ac->addAction(QStringLiteral("edit_copy_without_line_breaks"));
    m_copyWithoutLineBreaks->setText(i18n("Copy Text (Without line breaks)"));
    ac->setDefaultShortcut(m_copyWithoutLineBreaks, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    m_copyWithoutLineBreaks->setIcon(QIcon::fromTheme(QStringLiteral("edit-copy")));
    connect(m_copyWithoutLineBreaks, &QAction::triggered, this, [this]() { m_pageView->copyTextSelection(PageView::TextCopyMode::WithoutLineBreaks); });
    m_copyWithoutLineBreaks->setEnabled(false);

    m_selectAll = KStandardAction::selectAll(m_pageView, SLOT(selectAll()), ac);

    // Setup select all action for the current page
    m_selectCurrentPage = ac->addAction(QStringLiteral("edit_select_all_current_page"));
    m_selectCurrentPage->setText(i18n("Select All Text on Current Page"));
    connect(m_selectCurrentPage, &QAction::triggered, m_pageView, &PageView::slotSelectPage);
    m_selectCurrentPage->setEnabled(false);

    m_commandPalette = ac->addAction(QStringLiteral("command_palette"));
    m_commandPalette->setText(i18nc("@action", "Command Palette…"));
    m_commandPalette->setIcon(QIcon::fromTheme(QStringLiteral("search")));
    m_commandPalette->setToolTip(i18n("Search and run available actions"));
    m_commandPalette->setWhatsThis(i18n("Opens a searchable list of available actions, including their shortcuts."));
    // Ctrl+K/Ctrl+P are consumed in Part::eventFilter(). Do not also register
    // them as QAction shortcuts: the shell Print action and XMLGUI shortcut
    // resolution can otherwise see the same key sequence in multi-window/focus
    // transitions before the palette has a chance to open in-place.
    m_commandPalette->setShortcuts(QList<QKeySequence>());
    m_commandPalette->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    if (widget()) {
        widget()->addAction(m_commandPalette);
    }
    connect(m_commandPalette, &QAction::triggered, this, &Part::slotShowCommandPalette);

    QAction *redbeamSettings = ac->addAction(QStringLiteral("redbeam_settings"));
    redbeamSettings->setText(i18n("Settings…"));
    redbeamSettings->setIcon(QIcon::fromTheme(QStringLiteral("settings-configure")));
    redbeamSettings->setToolTip(i18n("Open REDBEAM Settings"));
    connect(redbeamSettings, &QAction::triggered, this, &Part::slotPreferences);

    m_save = KStandardAction::save(this, [this] { saveFile(); }, ac);

    m_save->setEnabled(false);

    m_saveAs = KStandardAction::saveAs(this, SLOT(slotSaveFileAs()), ac);
    m_saveAs->setEnabled(false);
    m_migrationMessage->addAction(m_saveAs);

    m_showLeftPanel = ac->add<KToggleAction>(QStringLiteral("show_leftpanel"));
    m_showLeftPanel->setText(i18n("Show S&idebar"));
    const QString preferredSidebarIcon = m_sidebar->layoutDirection() == Qt::LeftToRight ? QStringLiteral("sidebar-expand-left") : QStringLiteral("sidebar-expand-right");
    m_showLeftPanel->setIcon(QIcon::fromTheme(preferredSidebarIcon, QIcon::fromTheme(QStringLiteral("view-sidetree"))));
    connect(m_showLeftPanel, &QAction::toggled, this, &Part::slotShowLeftPanel);
    ac->setDefaultShortcut(m_showLeftPanel, QKeySequence(Qt::Key_F7));
    m_showLeftPanel->setChecked(Okular::Settings::showLeftPanel());
    slotShowLeftPanel();

    m_showBottomBar = ac->add<KToggleAction>(QStringLiteral("show_bottombar"));
    m_showBottomBar->setText(i18n("Show &Page Bar"));
    connect(m_showBottomBar, &QAction::toggled, this, &Part::slotShowBottomBar);
    m_showBottomBar->setChecked(Okular::Settings::showBottomBar());
    slotShowBottomBar();

    m_showSignaturePanel = ac->add<QAction>(QStringLiteral("show_signatures"));
    m_showSignaturePanel->setText(i18n("Show &Signatures Panel"));
    connect(m_showSignaturePanel, &QAction::triggered, this, [this] {
        if (m_sidebar->currentItem() != m_signaturePanel) {
            m_sidebar->setCurrentItem(m_signaturePanel);
        }
        if (!m_showLeftPanel->isChecked()) {
            m_showLeftPanel->trigger();
        }
    });

    m_showEmbeddedFiles = ac->addAction(QStringLiteral("embedded_files"));
    m_showEmbeddedFiles->setText(i18n("&Embedded Files"));
    m_showEmbeddedFiles->setIcon(QIcon::fromTheme(QStringLiteral("mail-attachment")));
    connect(m_showEmbeddedFiles, &QAction::triggered, this, &Part::slotShowEmbeddedFiles);
    m_showEmbeddedFiles->setEnabled(false);

    m_exportAs = ac->addAction(QStringLiteral("file_export_as"));
    m_exportAs->setText(i18n("E&xport As"));
    m_exportAs->setIcon(QIcon::fromTheme(QStringLiteral("document-export")));
    m_exportAsMenu = new QMenu();
    connect(m_exportAsMenu, &QMenu::triggered, this, &Part::slotExportAs);
    m_exportAs->setMenu(m_exportAsMenu);
    m_exportAsText = actionForExportFormat(Okular::ExportFormat::standardFormat(Okular::ExportFormat::PlainText), m_exportAsMenu);
    m_exportAsMenu->addAction(m_exportAsText);
    m_exportAs->setEnabled(false);
    m_exportAsText->setEnabled(false);

    m_redbeamTakeoffExport = ac->addAction(QStringLiteral("file_redbeam_takeoff_export"));
    m_redbeamTakeoffExport->setText(i18n("Redbeam Takeoff Export…"));
    m_redbeamTakeoffExport->setIcon(QIcon::fromTheme(QStringLiteral("document-export")));
    m_redbeamTakeoffExport->setToolTip(i18n("Create a Redbeam takeoff report PDF and TSV sidecar."));
    connect(m_redbeamTakeoffExport, &QAction::triggered, this, &Part::slotRedbeamTakeoffExport);
    m_redbeamTakeoffExport->setEnabled(false);

#if HAVE_PURPOSE
    m_share = ac->addAction(QStringLiteral("file_share"));
    m_share->setText(i18n("S&hare"));
    m_share->setIcon(QIcon::fromTheme(QStringLiteral("document-share")));
    m_share->setEnabled(false);
    m_shareMenu = new Purpose::Menu();
    connect(m_shareMenu, &Purpose::Menu::finished, this, &Part::slotShareActionFinished);
    m_share->setMenu(m_shareMenu);
#endif

    m_showPresentation = ac->addAction(QStringLiteral("presentation"));
    m_showPresentation->setText(i18n("P&resentation"));
    m_showPresentation->setIcon(QIcon::fromTheme(QStringLiteral("view-presentation")));
    connect(m_showPresentation, &QAction::triggered, this, &Part::slotShowPresentation);
    ac->setDefaultShortcut(m_showPresentation, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P));
    m_showPresentation->setEnabled(false);

    m_openContainingFolder = ac->addAction(QStringLiteral("open_containing_folder"));
    m_openContainingFolder->setText(i18n("Open Con&taining Folder"));
    m_openContainingFolder->setIcon(QIcon::fromTheme(QStringLiteral("document-open-folder")));
    connect(m_openContainingFolder, &QAction::triggered, this, &Part::slotOpenContainingFolder);
    m_openContainingFolder->setEnabled(false);

    if (m_embedMode == Okular::NativeShellMode) { // This hamburger menu is designed to be quite Okular-specific.
        m_hamburgerMenuAction = KStandardAction::hamburgerMenu(nullptr, nullptr, ac);
        if (auto *mainWindow = findMainWindow()) {
            m_hamburgerMenuAction->setMenuBar(mainWindow->menuBar());
        }
        connect(m_hamburgerMenuAction, &KHamburgerMenu::aboutToShowMenu, this, &Part::slotUpdateHamburgerMenu);
    }

    QAction *importPS = ac->addAction(QStringLiteral("import_ps"));
    importPS->setText(i18n("&Import PostScript as PDF…"));
    importPS->setIcon(QIcon::fromTheme(QStringLiteral("document-import")));
    connect(importPS, &QAction::triggered, this, &Part::slotImportPSFile);

    KToggleAction *blackscreenAction = new KToggleAction(i18n("Switch Blackscreen Mode"), ac);
    ac->addAction(QStringLiteral("switch_blackscreen_mode"), blackscreenAction);
    ac->setDefaultShortcut(blackscreenAction, QKeySequence(Qt::Key_B));
    blackscreenAction->setIcon(QIcon::fromTheme(QStringLiteral("view-presentation")));
    blackscreenAction->setEnabled(false);

    m_presentationDrawingActions = new DrawingToolActions(ac);

    QAction *eraseDrawingAction = new QAction(i18n("Erase Drawing"), ac);
    ac->addAction(QStringLiteral("presentation_erase_drawings"), eraseDrawingAction);
    eraseDrawingAction->setIcon(QIcon::fromTheme(QStringLiteral("draw-eraser-delete-objects")));
    eraseDrawingAction->setEnabled(false);

    QAction *configureAnnotations = new QAction(i18n("Takeoff defaults…"), ac);
    ac->addAction(QStringLiteral("options_configure_annotations"), configureAnnotations);
    configureAnnotations->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
    connect(configureAnnotations, &QAction::triggered, this, &Part::slotAnnotationPreferences);

    QAction *playPauseAction = new QAction(i18n("Play/Pause Presentation"), ac);
    ac->addAction(QStringLiteral("presentation_play_pause"), playPauseAction);
    playPauseAction->setEnabled(false);
}

Part::~Part()
{
    if (qApp) {
        qApp->removeEventFilter(this);
    }

#if HAVE_DBUS
    QDBusConnection::sessionBus().unregisterObject(m_registerDbusName);
#endif // HAVE_DBUS

    m_document->removeObserver(this);

    if (m_document->isOpened()) {
        Part::closeUrl(false);
    }

    delete m_redbeamAutomationBridge;
    m_redbeamAutomationBridge = nullptr;

    delete m_toc;
    delete m_layers;
    delete m_pageView;
    delete m_thumbnailList;
    delete m_miniBar;
    delete m_pageNumberTool;
    delete m_miniBarLogic;
    delete m_bottomBar;
#ifdef OKULAR_ENABLE_MINIBAR
    delete m_progressWidget;
#endif
    delete m_pageSizeLabel;
    delete m_reviewsWidget;
    delete m_bookmarkList;
    delete m_infoTimer;
    delete m_signaturePanel;

    delete m_document;

    delete m_tempfile;

    qDeleteAll(m_bookmarkActions);

    delete m_exportAsMenu;
#if HAVE_PURPOSE
    delete m_shareMenu;
#endif

#ifdef OKULAR_KEEP_FILE_OPEN
    delete m_keeper;
#endif
}

bool Part::openDocument(const QUrl &url, uint page)
{
    Okular::DocumentViewport vp(page - 1);
    vp.rePos.enabled = true;
    vp.rePos.normalizedX = 0;
    vp.rePos.normalizedY = 0;
    vp.rePos.pos = Okular::DocumentViewport::TopLeft;
    if (vp.isValid()) {
        m_document->setNextDocumentViewport(vp);
    }
    return openUrl(url);
}

void Part::startPresentation()
{
#ifdef REDBEAM_FOCUSED_BUILD
    return;
#else
    m_cliPresentation = true;
#endif
}

QStringList Part::supportedMimeTypes() const
{
    return m_document->supportedMimeTypes();
}

QUrl Part::realUrl() const
{
    if (!m_realUrl.isEmpty()) {
        return m_realUrl;
    }

    return url();
}

// ViewerInterface

void Part::showSourceLocation(const QString &fileName, int line, int column, bool showGraphically)
{
    Q_UNUSED(column);

    const QString u = QStringLiteral("src:%1 %2").arg(line + 1).arg(fileName);
    GotoAction action(QString(), u);
    m_document->processAction(&action);
    if (showGraphically) {
        m_pageView->setLastSourceLocationViewport(m_document->viewport());
    }
}

void Part::clearLastShownSourceLocation()
{
    m_pageView->clearLastSourceLocationViewport();
}

bool Part::isWatchFileModeEnabled() const
{
    return !m_watcher->signalsBlocked();
}

void Part::setWatchFileModeEnabled(bool enabled)
{
    // Don't call 'KDirWatch::stopScan()' in here (as of KDE Frameworks 5.51.0, see bug 400541)!
    // 'KDirWatch::stopScan' has a bug that may affect other code paths that make use of KDirWatch
    // (other loaded KParts, for example).
    if (isWatchFileModeEnabled() == enabled) {
        return;
    }

    m_watcher->blockSignals(!enabled);

    if (!enabled) {
        m_dirtyHandler->stop();
    }
}

bool Part::areSourceLocationsShownGraphically() const
{
    return m_pageView->areSourceLocationsShownGraphically();
}

void Part::setShowSourceLocationsGraphically(bool show)
{
    m_pageView->setShowSourceLocationsGraphically(show);
}

bool Part::openNewFilesInTabs() const
{
    return Okular::Settings::self()->shellOpenFileInTabs();
}

QWidget *Part::getSideContainer() const
{
    return m_sidebar->getSideContainer();
}

void Part::attachRedbeamProject(RedbeamProjectSession *session,
                                const QString &documentId,
                                const QString &windowId,
                                RedbeamWindowRole role)
{
    if (m_redbeamProjectSession) {
        disconnect(m_redbeamProjectSession, nullptr, this, nullptr);
    }
    m_redbeamProjectSession = session;
    m_redbeamProjectDocumentId = documentId;
    m_redbeamProjectWindowId = windowId;
    m_redbeamProjectWindowRole = role;
    m_redbeamPageCalibrationCacheValid = false;
    if (m_redbeamScopeStore) {
        m_redbeamScopeStore->attachProjectSession(session);
    }

    if (m_pageView) {
        m_pageView->setProperty("redbeamProjectSession", QVariant::fromValue(static_cast<QObject *>(session)));
        m_pageView->setProperty("redbeamProjectId", session ? session->projectId() : QString());
        m_pageView->setProperty("redbeamProjectDocumentId", documentId);
        m_pageView->setProperty("redbeamProjectWindowId", windowId);
        m_pageView->setProperty("redbeamProjectWindowRole", role == RedbeamWindowRole::Context ? QStringLiteral("context") : QStringLiteral("project"));
    }

    if (session) {
        connect(session, &RedbeamProjectSession::projectChanged, this, [this](const QString &entityType, const QString &) {
            if (entityType == QLatin1String("calibration") || entityType == QLatin1String("page")) {
                m_redbeamPageCalibrationCacheValid = false;
            }
            if (entityType == QLatin1String("markup") || entityType == QLatin1String("scope") || entityType == QLatin1String("calibration")
                || entityType == QLatin1String("change_set")) {
                if (m_pageView) {
                    m_pageView->update();
                }
                if ((entityType == QLatin1String("markup") || entityType == QLatin1String("change_set")) && !m_redbeamProjectingMarkups) {
                    QTimer::singleShot(0, this, [this] { redbeamProjectAllMarkups(); });
                }
            }
        });
        // Switching the active estimate swaps which scopes' markups the canvas
        // projects, so the whole document re-projects.
        connect(session, &RedbeamProjectSession::activeEstimateChanged, this, [this](const QString &) {
            if (!m_redbeamProjectingMarkups) {
                QTimer::singleShot(0, this, [this] { redbeamProjectAllMarkups(); });
            }
        });
        redbeamSynchronizeProjectPages();
    }
}

void Part::detachRedbeamProject()
{
    if (m_redbeamProjectSession) {
        disconnect(m_redbeamProjectSession, nullptr, this, nullptr);
    }
    m_redbeamProjectSession.clear();
    m_redbeamProjectDocumentId.clear();
    m_redbeamProjectWindowId.clear();
    m_redbeamProjectWindowRole = RedbeamWindowRole::Project;
    m_redbeamKnownMarkupIds.clear();
    if (m_redbeamScopeStore) {
        m_redbeamScopeStore->attachProjectSession(nullptr);
    }
    if (m_pageView) {
        m_pageView->setProperty("redbeamProjectSession", QVariant());
        m_pageView->setProperty("redbeamProjectId", QString());
        m_pageView->setProperty("redbeamProjectDocumentId", QString());
        m_pageView->setProperty("redbeamProjectWindowId", QString());
        m_pageView->setProperty("redbeamProjectWindowRole", QString());
    }
}

QString Part::redbeamDocumentId() const
{
    return m_redbeamProjectDocumentId;
}

QString Part::redbeamWindowId() const
{
    return m_redbeamProjectWindowId;
}

RedbeamWindowRole Part::redbeamWindowRole() const
{
    return m_redbeamProjectWindowRole;
}

QWidget *Part::redbeamScopeWorkspaceWidget() const
{
    return m_redbeamScopePanel;
}

void Part::setRedbeamWorkspaceMode(RedbeamWorkspaceMode mode)
{
    m_redbeamWorkspaceMode = mode;
    const bool workspace = mode != RedbeamWorkspaceMode::Classic;
    if (workspace && m_redbeamProjectSession) {
        // A project PDF is a read-only source. REDBEAM geometry and calibration
        // are durable in project.db and exported copies are artifacts; neither
        // an autosave nor the generic Okular save path may overwrite the source.
        redbeamDisarmAutosave(QStringLiteral("project-sidecar-authority"));
        KParts::ReadWritePart::setModified(false);
        if (m_save) m_save->setEnabled(false);
        if (m_saveAs) m_saveAs->setEnabled(false);
    }
    if (m_redbeamScopeHud) {
        m_redbeamScopeHud->setWorkspaceHidden(workspace);
    }
    if (m_bottomBar) {
        m_bottomBar->setVisible(!workspace);
    }
    if (m_redbeamScopePanel && workspace) {
        m_redbeamScopePanel->setMinimumWidth(0);
        m_redbeamScopePanel->setMaximumWidth(QWIDGETSIZE_MAX);
    }
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->setWorkspacePresentation(workspace);
    }
    const QStringList retiredActions{
        QStringLiteral("get_new_stuff"),
        QStringLiteral("import_ps"),
        QStringLiteral("file_share"),
        QStringLiteral("presentation"),
        QStringLiteral("presentation_play_pause"),
        QStringLiteral("presentation_erase_drawings"),
        QStringLiteral("switch_blackscreen_mode"),
        QStringLiteral("add_digital_signature"),
        QStringLiteral("speak_document"),
        QStringLiteral("speak_from_current_page"),
        QStringLiteral("speak_current_page"),
        QStringLiteral("speak_stop_all"),
        QStringLiteral("speak_pause_resume"),
        QStringLiteral("help_about_backend"),
        QStringLiteral("options_configure"),
        QStringLiteral("options_configure_generators"),
        QStringLiteral("options_configure_color_modes"),
        QStringLiteral("options_configure_annotations"),
        QStringLiteral("colorscheme_menu"),
    };
    for (const QString &actionName : retiredActions) {
        if (QAction *action = actionCollection()->action(actionName)) {
            action->setVisible(false);
            action->setEnabled(false);
        }
    }
    if (workspace && m_pageView) {
        auto *settings = RedbeamSettingsService::instance();
        m_pageView->setRedbeamInputDeviceMode(settings->value(QStringLiteral("input.deviceMode")).toString());
        m_pageView->setRedbeamReducedMotion(settings->value(QStringLiteral("accessibility.reducedMotion")).toBool());
    }
}

void Part::applyRedbeamApplicationSetting(const QString &settingId, const QVariant &value)
{
    if (m_pageView && settingId == QLatin1String("input.deviceMode")) {
        m_pageView->setRedbeamInputDeviceMode(value.toString());
    }
    if (m_pageView && settingId == QLatin1String("accessibility.reducedMotion")) {
        m_pageView->setRedbeamReducedMotion(value.toBool());
    }
    // View layout settings must go through the page view's own actions: the
    // config reload below does not relayout pages, so mirroring the value to
    // okularpartrc alone would only take effect on the next document open.
    if (settingId == QLatin1String("input.viewMode")) {
        static const QHash<QString, QString> viewModeActionNames{
            {QStringLiteral("single"), QStringLiteral("view_render_mode_single")},
            {QStringLiteral("facing"), QStringLiteral("view_render_mode_facing")},
            {QStringLiteral("facingFirst"), QStringLiteral("view_render_mode_facing_center_first")},
            {QStringLiteral("overview"), QStringLiteral("view_render_mode_overview")},
        };
        if (QAction *modeAction = actionCollection()->action(viewModeActionNames.value(value.toString()))) {
            if (!modeAction->isChecked()) {
                modeAction->trigger();
            }
        }
    }
    if (settingId == QLatin1String("input.continuousPages")) {
        if (QAction *continuousAction = actionCollection()->action(QStringLiteral("view_continuous"))) {
            if (continuousAction->isChecked() != value.toBool()) {
                continuousAction->trigger();
            }
        }
    }
    if (m_redbeamScopePanel && settingId == QLatin1String("appearance.dimPageContent")) {
        m_redbeamScopePanel->refreshScopeViews();
    }
    Okular::Settings::self()->load();
    Okular::SettingsCore::self()->load();
    slotNewConfig();
}

bool Part::openRedbeamSettingsRoute(const QString &categoryId, const QString &settingId)
{
    if (!widget()) return false;
#ifndef REDBEAM_FOCUSED_BUILD
    if (m_redbeamWorkspaceMode == RedbeamWorkspaceMode::Classic) return false;
#endif
    QWidget *window = widget()->window();
    if (!window) return false;
    return QMetaObject::invokeMethod(window,
                                     "openSettings",
                                     Qt::DirectConnection,
                                     Q_ARG(QString, categoryId),
                                     Q_ARG(QString, settingId));
}

void Part::setRedbeamActiveScope(const QString &scopeId)
{
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->setActiveScopeId(scopeId);
    }
}

void Part::activateRedbeamTool(const QString &scopeId, const QString &toolId)
{
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->activateWorkspaceTool(scopeId, toolId);
    }
}

QJsonObject Part::redbeamScopeCalculationStatus(const QString &scopeId) const
{
    return m_redbeamScopePanel ? m_redbeamScopePanel->scopeCalculationStatus(scopeId) : QJsonObject();
}

double Part::redbeamCalibratedFeetPerPdfPoint(int pageIndex) const
{
    if (!m_document || pageIndex < 0) {
        return 0.0;
    }
    return redbeamPageCalibrationFeetPerPdfPoint(m_document, localFilePath(), pageIndex);
}

QString Part::createRedbeamScope(const QString &label, const QString &scopeType)
{
    if (!m_redbeamScopeStore || label.trimmed().isEmpty()) return {};
    QString productType = QStringLiteral("Baffle");
    if (scopeType == QLatin1String("baffle_cassette")) productType = QStringLiteral("Baffle Cassette");
    else if (scopeType == QLatin1String("panels")) productType = QStringLiteral("Panels");
    else if (scopeType == QLatin1String("planks")) productType = QStringLiteral("Planks");
    else if (scopeType == QLatin1String("custom_assembly")) productType = QStringLiteral("Custom Assembly");
    return m_redbeamScopeStore->addScope(label, productType).id;
}

bool Part::openRedbeamScopeEditor(const QString &scopeId)
{
    if (!m_redbeamScopePanel || scopeId.isEmpty()) return false;
    m_redbeamScopePanel->setActiveScopeId(scopeId);
    return QMetaObject::invokeMethod(m_redbeamScopePanel, "popOut", Qt::QueuedConnection);
}

double Part::redbeamZoomPercent() const
{
    if (!m_pageView) return 100.0;
    return m_pageView->redbeamAutomationViewportState().value(QStringLiteral("zoomFactor")).toDouble(1.0) * 100.0;
}

void Part::redbeamSynchronizeProjectPages()
{
    if (!m_redbeamProjectSession || !m_document || m_redbeamProjectDocumentId.isEmpty() || m_document->pages() == 0) {
        return;
    }
    QList<RedbeamPageDescriptor> descriptors;
    descriptors.reserve(static_cast<qsizetype>(m_document->pages()));
    for (uint index = 0; index < m_document->pages(); ++index) {
        const Okular::Page *page = m_document->page(static_cast<int>(index));
        if (!page) {
            continue;
        }
        RedbeamPageDescriptor descriptor;
        descriptor.pageNumber = static_cast<int>(index);
        descriptor.label = page->label();
        // Okular::Page::width() is a device-dependent unit (72 dpi times the
        // display ratio), which poisoned every consumer that combined stored
        // dimensions with feet-per-PDF-point calibrations (the cross-document
        // aggregate came out 5.53x high on this machine). Store true PDF
        // points; rows refresh on the next open via the upsert.
        const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(m_document, static_cast<int>(index));
        descriptor.widthPdfPoints = scaleContext.isValid() ? scaleContext.pageWidthPdfPoints : page->width();
        descriptor.heightPdfPoints = scaleContext.isValid() ? scaleContext.pageHeightPdfPoints : page->height();
        descriptor.rotation = static_cast<int>(page->orientation());
        descriptor.nativeTextAvailable = page->hasTextPage() && !page->text().trimmed().isEmpty();
        descriptors.append(descriptor);
    }
    QString error;
    if (!m_redbeamProjectSession->synchronizeDocumentPages(m_redbeamProjectDocumentId, descriptors, nullptr, &error)) {
        qWarning() << "REDBEAM could not synchronize project pages:" << error;
        // Transient SQLite contention (another window or a background job held
        // the write lock): retry once after the writer has had time to finish.
        if (error.contains(QLatin1String("locked"), Qt::CaseInsensitive) && !m_redbeamPageSyncRetryPending) {
            m_redbeamPageSyncRetryPending = true;
            QTimer::singleShot(1500, this, [this] {
                m_redbeamPageSyncRetryPending = false;
                redbeamSynchronizeProjectPages();
            });
        }
        return;
    }
    m_redbeamPageSyncRetryPending = false;
    m_redbeamPageCalibrationCacheValid = false;
    if (!m_redbeamTextIndexTimer) {
        m_redbeamTextIndexTimer = new QTimer(this);
        // Drip pace: one page per tick keeps the UI and the automation bridge
        // responsive while the whole document indexes in the background.
        m_redbeamTextIndexTimer->setInterval(120);
        connect(m_redbeamTextIndexTimer, &QTimer::timeout, this, &Part::redbeamProcessNextTextIndex);
    }
    if (!m_redbeamTextIndexJobId.isEmpty()) {
        m_redbeamProjectSession->jobs()->update(m_redbeamTextIndexJobId,
                                                QStringLiteral("cancelled"),
                                                0.0,
                                                {{QStringLiteral("reason"), QStringLiteral("document-changed")}});
    }
    m_redbeamTextIndexQueue.clear();
    m_redbeamTextIndexRetries.clear();
    // Round 3 defect #06: only pages whose text page had already been
    // generated by VIEWING them were queued, so project search silently
    // covered visited pages only (11 of 118 after a whole campaign). Queue
    // every page that has not been indexed before; the tick requests missing
    // text pages and retries.
    const QSet<int> alreadyIndexed = m_redbeamProjectSession->indexedPageNumbers(m_redbeamProjectDocumentId);
    for (uint index = 0; index < m_document->pages(); ++index) {
        if (m_document->page(static_cast<int>(index)) && !alreadyIndexed.contains(static_cast<int>(index))) {
            m_redbeamTextIndexQueue.append(static_cast<int>(index));
        }
    }
    m_redbeamTextIndexTotal = m_redbeamTextIndexQueue.size();
    m_redbeamTextIndexJobId.clear();
    if (m_redbeamTextIndexTotal > 0) {
        m_redbeamTextIndexJobId = m_redbeamProjectSession->jobs()->create(
            QStringLiteral("native_text_index"),
            {{QStringLiteral("documentId"), m_redbeamProjectDocumentId}, {QStringLiteral("pageCount"), m_redbeamTextIndexTotal}});
        if (!m_redbeamTextIndexJobId.isEmpty()) {
            m_redbeamProjectSession->jobs()->update(m_redbeamTextIndexJobId, QStringLiteral("running"), 0.0, {});
        }
        m_redbeamTextIndexTimer->start();
    }
}

void Part::redbeamProcessNextTextIndex()
{
    if (!m_redbeamProjectSession || !m_document || m_redbeamTextIndexQueue.isEmpty()) {
        if (m_redbeamTextIndexTimer) m_redbeamTextIndexTimer->stop();
        if (m_redbeamProjectSession && !m_redbeamTextIndexJobId.isEmpty()) {
            m_redbeamProjectSession->jobs()->update(m_redbeamTextIndexJobId,
                                                    QStringLiteral("completed"),
                                                    1.0,
                                                    {{QStringLiteral("indexedPages"), m_redbeamTextIndexTotal}});
        }
        m_redbeamTextIndexJobId.clear();
        m_redbeamTextIndexTotal = 0;
        return;
    }
    // Never drive the generator from two pipelines at once: a takeoff render
    // job owns it while active, and the drip resumes afterwards.
    if (m_redbeamAutomationBridge && m_redbeamAutomationBridge->takeoffRenderActive()) {
        return;
    }
    // Text extraction is synchronous on this thread and can take hundreds of
    // milliseconds on a dense sheet; while the user is scrolling, yield the
    // tick so the canvas never fights the indexer for the UI thread.
    if (m_pageView && m_pageView->redbeamUserScrolledRecently(750)) {
        return;
    }
    RB_PERF_SCOPE("part.textIndexTick", 30);
    const int pageNumber = m_redbeamTextIndexQueue.takeFirst();
    const Okular::Page *page = m_document->page(pageNumber);
    if (page && !page->hasTextPage()) {
        // Text pages generate asynchronously; request one and revisit. After a
        // few attempts record the page as textless so coverage metrics stay
        // honest instead of pretending the page was never looked at.
        const int attempts = m_redbeamTextIndexRetries.value(pageNumber, 0);
        if (attempts < 5) {
            m_document->requestTextPage(static_cast<uint>(pageNumber));
            m_redbeamTextIndexRetries.insert(pageNumber, attempts + 1);
            m_redbeamTextIndexQueue.append(pageNumber);
            return;
        }
        QString error;
        const QString pageIdValue = m_redbeamProjectSession->pageId(m_redbeamProjectDocumentId, pageNumber, &error);
        if (!pageIdValue.isEmpty()) {
            m_redbeamProjectSession->indexPageText(m_redbeamProjectDocumentId, pageIdValue, QString(), &error);
        }
    } else {
        redbeamIndexAvailablePageText(pageNumber);
    }
    if (!m_redbeamTextIndexJobId.isEmpty() && m_redbeamTextIndexTotal > 0) {
        const int completed = m_redbeamTextIndexTotal - m_redbeamTextIndexQueue.size();
        // A progress write per tick doubled the SQLite traffic of the drip;
        // batch it. The empty-queue branch above records exact completion.
        if (completed % 8 == 0 || m_redbeamTextIndexQueue.isEmpty()) {
            m_redbeamProjectSession->jobs()->update(m_redbeamTextIndexJobId,
                                                    QStringLiteral("running"),
                                                    static_cast<double>(completed) / m_redbeamTextIndexTotal,
                                                    {{QStringLiteral("indexedPages"), completed}});
        }
    }
}

void Part::redbeamIndexAvailablePageText(int pageNumber)
{
    if (!m_redbeamProjectSession || !m_document || m_redbeamProjectDocumentId.isEmpty() || pageNumber < 0
        || pageNumber >= static_cast<int>(m_document->pages())) {
        return;
    }
    const Okular::Page *page = m_document->page(pageNumber);
    if (!page || !page->hasTextPage()) {
        return;
    }
    QString error;
    const QString pageIdValue = m_redbeamProjectSession->pageId(m_redbeamProjectDocumentId, pageNumber, &error);
    if (pageIdValue.isEmpty() || !m_redbeamProjectSession->indexPageText(m_redbeamProjectDocumentId, pageIdValue, page->text(), &error)) {
        qWarning() << "REDBEAM could not index project page text:" << error;
    }
}

double Part::redbeamProjectCalibrationForPage(int pageNumber, QString *pageIdValue) const
{
    if (!m_redbeamProjectSession || m_redbeamProjectDocumentId.isEmpty()) {
        return 0.0;
    }
    // This runs on every page crossing while scrolling; one cached
    // DocumentNavigation query replaces a whole-document SQL round-trip plus
    // JSON scan per call. Calibration and page-sync writers invalidate.
    if (!m_redbeamPageCalibrationCacheValid) {
        const RedbeamQueryResult navigation = m_redbeamProjectSession->queries()->execute(
            {RedbeamQueryType::DocumentNavigation, {{QStringLiteral("documentId"), m_redbeamProjectDocumentId}}});
        if (!navigation.ok) {
            return 0.0;
        }
        m_redbeamPageCalibrationCache.clear();
        const QJsonArray pages = navigation.data.value(QStringLiteral("pages")).toArray();
        for (const QJsonValue &value : pages) {
            const QJsonObject page = value.toObject();
            const int cachedPageNumber = page.value(QStringLiteral("pageNumber")).toInt(-1);
            if (cachedPageNumber >= 0) {
                m_redbeamPageCalibrationCache.insert(cachedPageNumber, {page.value(QStringLiteral("id")).toString(), page.value(QStringLiteral("feetPerPdfPoint")).toDouble()});
            }
        }
        m_redbeamPageCalibrationCacheValid = true;
    }
    const auto cached = m_redbeamPageCalibrationCache.constFind(pageNumber);
    if (cached == m_redbeamPageCalibrationCache.constEnd()) {
        return 0.0;
    }
    if (pageIdValue) {
        *pageIdValue = cached->first;
    }
    return cached->second;
}

void Part::redbeamPersistProjectCalibration(int pageNumber, double feetPerPdfPoint, const QString &source, RedbeamCommandOrigin origin)
{
    if (!m_redbeamProjectSession || m_redbeamProjectDocumentId.isEmpty() || feetPerPdfPoint <= 0.0) {
        return;
    }
    QString pageIdValue;
    redbeamProjectCalibrationForPage(pageNumber, &pageIdValue);
    if (pageIdValue.isEmpty()) {
        redbeamSynchronizeProjectPages();
        pageIdValue = m_redbeamProjectSession->pageId(m_redbeamProjectDocumentId, pageNumber);
    }
    if (pageIdValue.isEmpty()) {
        return;
    }
    const RedbeamCommandResult saved = m_redbeamProjectSession->commands()->execute(
        {RedbeamCommandType::SetPageCalibration,
         {{QStringLiteral("documentId"), m_redbeamProjectDocumentId},
          {QStringLiteral("pageId"), pageIdValue},
          {QStringLiteral("feetPerPdfPoint"), feetPerPdfPoint},
          {QStringLiteral("source"), source}},
         origin,
         QStringLiteral("viewer"),
         {}});
    if (!saved.ok) {
        qWarning() << "REDBEAM could not persist project calibration:" << saved.errorCode << saved.errorMessage;
    }
    m_redbeamPageCalibrationCacheValid = false;
}

void Part::redbeamImportLegacyCalibrations()
{
    if (!m_redbeamProjectSession || !m_document || m_redbeamProjectDocumentId.isEmpty()) {
        return;
    }
    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    for (uint index = 0; index < m_document->pages(); ++index) {
        const int pageNumber = static_cast<int>(index);
        const double projectValue = redbeamProjectCalibrationForPage(pageNumber);
        const double legacyValue = redbeamPageCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber);
        if (projectValue > 0.0) {
            if (legacyValue > 0.0) {
                const QByteArray evidence = QStringLiteral("%1|%2|%3")
                                                .arg(pageNumber)
                                                .arg(projectValue, 0, 'g', 17)
                                                .arg(legacyValue, 0, 'g', 17)
                                                .toUtf8();
                const bool conflict = !qFuzzyCompare(projectValue, legacyValue);
                m_redbeamProjectSession->recordLegacyImportReport(
                    m_redbeamProjectDocumentId,
                    QStringLiteral("legacy-calibration"),
                    QString::fromLatin1(QCryptographicHash::hash(evidence, QCryptographicHash::Sha256).toHex()),
                    conflict ? QStringLiteral("conflict") : QStringLiteral("ignored"),
                    {{QStringLiteral("summary"),
                      conflict ? QStringLiteral("A legacy page calibration differs from the authoritative project database value.")
                               : QStringLiteral("The legacy page calibration matches the authoritative project database value.")},
                     {QStringLiteral("pageNumber"), pageNumber},
                     {QStringLiteral("projectFeetPerPdfPoint"), projectValue},
                     {QStringLiteral("legacyFeetPerPdfPoint"), legacyValue}});
            }
            redbeamSetPageCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber, projectValue, QStringLiteral("project-database"));
            if (m_redbeamScopePanel) {
                m_redbeamScopePanel->setPageCalibrationFeetPerPdfPoint(pageNumber, projectValue, QStringLiteral("project-database"));
            }
            continue;
        }
        if (legacyValue > 0.0) {
            redbeamPersistProjectCalibration(pageNumber, legacyValue, QStringLiteral("legacy-import"), RedbeamCommandOrigin::Import);
            const QByteArray evidence = QStringLiteral("%1|%2").arg(pageNumber).arg(legacyValue, 0, 'g', 17).toUtf8();
            m_redbeamProjectSession->recordLegacyImportReport(
                m_redbeamProjectDocumentId,
                QStringLiteral("legacy-calibration"),
                QString::fromLatin1(QCryptographicHash::hash(evidence, QCryptographicHash::Sha256).toHex()),
                QStringLiteral("imported"),
                {{QStringLiteral("summary"), QStringLiteral("Imported a legacy page calibration because the project database had no value.")},
                 {QStringLiteral("pageNumber"), pageNumber},
                 {QStringLiteral("feetPerPdfPoint"), legacyValue}});
        }
    }
}

static bool redbeamGeometryMatchesRecord(const Okular::Annotation *annotation, const QJsonObject &recordGeometry);
static bool redbeamStyleMatchesRecord(const Okular::Annotation *annotation, const QJsonObject &recordStyle);

void Part::redbeamSynchronizePageMarkups(int pageNumber, bool allowDeletes)
{
    if (m_redbeamProjectingMarkups || !m_redbeamProjectSession || !m_document || !m_redbeamScopeStore || m_redbeamProjectDocumentId.isEmpty()
        || pageNumber < 0 || pageNumber >= static_cast<int>(m_document->pages())) {
        return;
    }
    if (m_redbeamScopePanel) {
        QString hydrationReason;
        if (!m_redbeamScopePanel->isDocumentContextHydrated(realUrl().toDisplayString(QUrl::PreferLocalFile), &hydrationReason)) {
            return;
        }
    }
    const Okular::Page *page = m_document->page(pageNumber);
    if (!page) {
        return;
    }
    const QString pageIdValue = m_redbeamProjectSession->pageId(m_redbeamProjectDocumentId, pageNumber);
    if (pageIdValue.isEmpty()) {
        return;
    }

    const RedbeamQueryResult projection = m_redbeamProjectSession->queries()->execute(
        {RedbeamQueryType::PageMarkupProjection, {{QStringLiteral("pageId"), pageIdValue}}});
    if (!projection.ok) {
        return;
    }
    QSet<QString> existingIds;
    QHash<QString, QJsonObject> existingById;
    for (const QJsonValue &value : projection.data.value(QStringLiteral("markups")).toArray()) {
        const QJsonObject markup = value.toObject();
        existingIds.insert(markup.value(QStringLiteral("id")).toString());
        existingById.insert(markup.value(QStringLiteral("id")).toString(), markup);
    }

    QScopedValueRollback<bool> projectingGuard(m_redbeamProjectingMarkups, true);
    QSet<QString> currentIds;
    QJsonArray legacySnapshot;
    for (Okular::Annotation *annotation : page->annotations()) {
        if (!RedbeamAnnotationAdapter::isManaged(annotation)) {
            continue;
        }
        // Calibration references persist in the calibrations table, never as
        // markup rows (CreateMarkup rejects the kind). Counting them here made
        // every calibrated, marked-up page report a false legacy conflict on
        // each open: the PDF side was always one annotation ahead of the
        // markup projection.
        if (RedbeamAnnotationAdapter::kind(annotation) == QLatin1String("calibration_reference")) {
            continue;
        }
        const QString id = RedbeamAnnotationAdapter::markupId(annotation, m_redbeamProjectSession->projectId());
        if (id.isEmpty()) {
            continue;
        }
        currentIds.insert(id);
        legacySnapshot.append(QJsonObject{{QStringLiteral("id"), id},
                                          {QStringLiteral("scopeId"), RedbeamAnnotationAdapter::scopeId(annotation, m_redbeamScopeStore->scopes())},
                                          {QStringLiteral("kind"), RedbeamAnnotationAdapter::kind(annotation)},
                                          {QStringLiteral("geometry"), RedbeamAnnotationAdapter::geometry(annotation)},
                                          {QStringLiteral("style"), RedbeamAnnotationAdapter::style(annotation)},
                                          {QStringLiteral("content"), RedbeamAnnotationAdapter::content(annotation)}});
    }

    if (!allowDeletes && !existingIds.isEmpty() && !legacySnapshot.isEmpty()) {
        bool equivalent = currentIds == existingIds;
        if (equivalent) {
            for (const QJsonValue &value : std::as_const(legacySnapshot)) {
                const QJsonObject legacy = value.toObject();
                const QJsonObject project = existingById.value(legacy.value(QStringLiteral("id")).toString());
                if (legacy.value(QStringLiteral("geometry")) != project.value(QStringLiteral("geometry"))
                    || legacy.value(QStringLiteral("style")) != project.value(QStringLiteral("style"))
                    || legacy.value(QStringLiteral("content")) != project.value(QStringLiteral("content"))) {
                    equivalent = false;
                    break;
                }
            }
        }
        const QByteArray evidence = QJsonDocument(legacySnapshot).toJson(QJsonDocument::Compact);
        m_redbeamProjectSession->recordLegacyImportReport(
            m_redbeamProjectDocumentId,
            QStringLiteral("embedded-v3-or-settings-markups"),
            QString::fromLatin1(QCryptographicHash::hash(evidence, QCryptographicHash::Sha256).toHex()),
            equivalent ? QStringLiteral("ignored") : QStringLiteral("conflict"),
            {{QStringLiteral("summary"),
              equivalent ? QStringLiteral("Legacy markups match project.db and were ignored by precedence.")
                         : QStringLiteral("Legacy markups differ from project.db. Project data was kept and the legacy source was staged for review.")},
             {QStringLiteral("pageNumber"), pageNumber},
             {QStringLiteral("projectMarkupCount"), existingIds.size()},
             {QStringLiteral("legacyMarkupCount"), legacySnapshot.size()}});
        m_redbeamKnownMarkupIds.insert(pageNumber, existingIds);
        return;
    }

    for (Okular::Annotation *annotation : page->annotations()) {
        if (!RedbeamAnnotationAdapter::isManaged(annotation)) continue;
        // Same exclusion as the snapshot above: never import a calibration
        // reference as a markup row.
        if (RedbeamAnnotationAdapter::kind(annotation) == QLatin1String("calibration_reference")) continue;
        const QString id = RedbeamAnnotationAdapter::markupId(annotation, m_redbeamProjectSession->projectId());
        if (id.isEmpty()) continue;
        RedbeamCommand command;
        command.origin = allowDeletes ? RedbeamCommandOrigin::Manual : RedbeamCommandOrigin::Import;
        command.actorId = allowDeletes ? QStringLiteral("viewer") : QStringLiteral("legacy-annotation-import");
        if (existingIds.contains(id)) {
            // A materialized annotation that still matches its record is not a
            // user edit: emitting UpdateMarkup for it would spam the activity
            // log and overwrite MCP/Chat-authored content with the adapter's
            // canonical shape. Push updates only when something changed, and
            // preserve foreign content unless the record is adapter-shaped.
            const QJsonObject stored = existingById.value(id);
            const QJsonObject storedContent = stored.value(QStringLiteral("content")).toObject();
            const bool contentIsAdapterShaped = storedContent.contains(QStringLiteral("subType"));
            const QJsonObject liveGeometry = RedbeamAnnotationAdapter::geometry(annotation);
            const QJsonObject liveStyle = RedbeamAnnotationAdapter::style(annotation);
            const QJsonObject liveContent = RedbeamAnnotationAdapter::content(annotation);
            const bool geometryChanged = !redbeamGeometryMatchesRecord(annotation, stored.value(QStringLiteral("geometry")).toObject());
            const bool styleChanged = !redbeamStyleMatchesRecord(annotation, stored.value(QStringLiteral("style")).toObject());
            const bool contentChanged = contentIsAdapterShaped && liveContent != storedContent;
            if (!geometryChanged && !styleChanged && !contentChanged) {
                continue;
            }
            command.type = RedbeamCommandType::UpdateMarkup;
            command.payload = {{QStringLiteral("markupId"), id},
                               {QStringLiteral("geometry"), liveGeometry},
                               {QStringLiteral("style"), liveStyle}};
            if (contentIsAdapterShaped) {
                command.payload.insert(QStringLiteral("content"), liveContent);
            }
        } else {
            command.type = RedbeamCommandType::CreateMarkup;
            command.payload = {{QStringLiteral("id"), id},
                               {QStringLiteral("documentId"), m_redbeamProjectDocumentId},
                               {QStringLiteral("pageId"), pageIdValue},
                               {QStringLiteral("scopeId"), RedbeamAnnotationAdapter::scopeId(annotation, m_redbeamScopeStore->scopes())},
                               {QStringLiteral("kind"), RedbeamAnnotationAdapter::kind(annotation)},
                               {QStringLiteral("geometry"), RedbeamAnnotationAdapter::geometry(annotation)},
                               {QStringLiteral("style"), RedbeamAnnotationAdapter::style(annotation)},
                               {QStringLiteral("content"), RedbeamAnnotationAdapter::content(annotation)}};
        }
        const RedbeamCommandResult result = m_redbeamProjectSession->commands()->execute(command);
        if (!result.ok) {
            qWarning() << "REDBEAM could not synchronize markup:" << result.errorCode << result.errorMessage;
        }
    }

    if (!allowDeletes && existingIds.isEmpty() && !legacySnapshot.isEmpty()) {
        const QByteArray evidence = QJsonDocument(legacySnapshot).toJson(QJsonDocument::Compact);
        m_redbeamProjectSession->recordLegacyImportReport(
            m_redbeamProjectDocumentId,
            QStringLiteral("embedded-v3-or-settings-markups"),
            QString::fromLatin1(QCryptographicHash::hash(evidence, QCryptographicHash::Sha256).toHex()),
            QStringLiteral("imported"),
            {{QStringLiteral("summary"), QStringLiteral("Imported legacy markups because project.db had no markup state for this page.")},
             {QStringLiteral("pageNumber"), pageNumber},
             {QStringLiteral("legacyMarkupCount"), legacySnapshot.size()}});
    }

    if (allowDeletes) {
        const QSet<QString> previouslyKnown = m_redbeamKnownMarkupIds.value(pageNumber);
        for (const QString &id : previouslyKnown) {
            if (!currentIds.contains(id)) {
                const RedbeamCommandResult removed = m_redbeamProjectSession->commands()->execute(
                    {RedbeamCommandType::DeleteMarkup,
                     {{QStringLiteral("markupId"), id}},
                     RedbeamCommandOrigin::Manual,
                     QStringLiteral("viewer"),
                     {}});
                if (!removed.ok) {
                    qWarning() << "REDBEAM could not soft-delete markup:" << removed.errorCode << removed.errorMessage;
                }
            }
        }
    }
    m_redbeamKnownMarkupIds.insert(pageNumber, currentIds);
}

// Structural record comparison for the canvas projection: records authored
// over MCP/Chat may carry only a subset of the adapter's fields (a bare color,
// bounds without points). Comparing full JSON made every projection pass
// remove and re-add such annotations. Compare only what the record specifies.
static bool redbeamGeometryMatchesRecord(const Okular::Annotation *annotation, const QJsonObject &recordGeometry)
{
    const QJsonObject live = RedbeamAnnotationAdapter::geometry(annotation);
    if (recordGeometry.contains(QStringLiteral("bounds"))
        && live.value(QStringLiteral("bounds")).toObject() != recordGeometry.value(QStringLiteral("bounds")).toObject()) {
        return false;
    }
    const QJsonArray recordPoints = recordGeometry.value(QStringLiteral("points")).toArray();
    if (!recordPoints.isEmpty() && live.value(QStringLiteral("points")).toArray() != recordPoints) {
        return false;
    }
    return true;
}

static bool redbeamStyleMatchesRecord(const Okular::Annotation *annotation, const QJsonObject &recordStyle)
{
    if (recordStyle.contains(QStringLiteral("color"))
        && QColor(recordStyle.value(QStringLiteral("color")).toString()) != annotation->style().color()) {
        return false;
    }
    if (recordStyle.contains(QStringLiteral("opacity"))
        && !qFuzzyCompare(recordStyle.value(QStringLiteral("opacity")).toDouble() + 1.0, annotation->style().opacity() + 1.0)) {
        return false;
    }
    if (recordStyle.contains(QStringLiteral("width"))
        && !qFuzzyCompare(recordStyle.value(QStringLiteral("width")).toDouble() + 1.0, annotation->style().width() + 1.0)) {
        return false;
    }
    return true;
}

void Part::redbeamProjectMarkupsOntoPage(int pageNumber)
{
    if (m_redbeamProjectingMarkups || !m_redbeamProjectSession || !m_document || m_redbeamProjectDocumentId.isEmpty() || pageNumber < 0
        || pageNumber >= static_cast<int>(m_document->pages())) {
        return;
    }
    const QString pageIdValue = m_redbeamProjectSession->pageId(m_redbeamProjectDocumentId, pageNumber);
    const Okular::Page *page = m_document->page(pageNumber);
    if (pageIdValue.isEmpty() || !page) {
        return;
    }
    const RedbeamQueryResult projection = m_redbeamProjectSession->queries()->execute(
        {RedbeamQueryType::PageMarkupProjection, {{QStringLiteral("pageId"), pageIdValue}}});
    if (!projection.ok) {
        return;
    }

    QHash<QString, Okular::Annotation *> current;
    for (Okular::Annotation *annotation : page->annotations()) {
        if (RedbeamAnnotationAdapter::isManaged(annotation)) {
            current.insert(RedbeamAnnotationAdapter::markupId(annotation, m_redbeamProjectSession->projectId()), annotation);
        }
    }

    // The canvas projects the ACTIVE estimate only (Round 3 defect #09):
    // markups whose scope belongs to another bidding round stay in the
    // database but leave the canvas. Unscoped kinds (calibration references,
    // measurements, dimensions) are estimate-independent and always render.
    QSet<QString> activeScopeIds;
    if (m_redbeamScopeStore) {
        const QList<RedbeamScopeDefinition> activeScopes = m_redbeamScopeStore->scopes();
        for (const RedbeamScopeDefinition &scope : activeScopes) {
            activeScopeIds.insert(scope.id);
        }
    }

    QScopedValueRollback<bool> projectingGuard(m_redbeamProjectingMarkups, true);
    QSet<QString> activeIds;
    for (const QJsonValue &value : projection.data.value(QStringLiteral("markups")).toArray()) {
        const QJsonObject record = value.toObject();
        const QString id = record.value(QStringLiteral("id")).toString();
        const QString recordScopeId = record.value(QStringLiteral("scopeId")).toString();
        if (!recordScopeId.isEmpty() && !activeScopeIds.contains(recordScopeId)) {
            continue; // hidden estimate: the prune loop below removes any canvas annotation for it
        }
        activeIds.insert(id);
        Okular::Annotation *existing = current.value(id, nullptr);
        // A record authored outside the viewer (MCP/Chat) carries free-form
        // content; comparing it against the adapter's canonical content made
        // every projection pass remove and re-add the annotation. Compare
        // content only when the record is adapter-shaped.
        const QJsonObject recordContent = record.value(QStringLiteral("content")).toObject();
        const bool differs = existing
            && (existing->uniqueName() != RedbeamAnnotationAdapter::expectedUniqueName(record)
                || !redbeamGeometryMatchesRecord(existing, record.value(QStringLiteral("geometry")).toObject())
                || !redbeamStyleMatchesRecord(existing, record.value(QStringLiteral("style")).toObject())
                || (recordContent.contains(QStringLiteral("subType")) && RedbeamAnnotationAdapter::content(existing) != recordContent));
        if (differs) {
            m_document->removePageAnnotation(pageNumber, existing);
            existing = nullptr;
        }
        if (!existing) {
            if (Okular::Annotation *annotation = RedbeamAnnotationAdapter::fromProjectRecord(record)) {
                m_document->addPageAnnotation(pageNumber, annotation);
            }
        }
    }

    for (auto iterator = current.begin(); iterator != current.end(); ++iterator) {
        if (!activeIds.contains(iterator.key())) {
            m_document->removePageAnnotation(pageNumber, iterator.value());
        }
    }
    // Register only the projected (active-estimate) set: the canvas->DB
    // delete-differ must never treat a hidden estimate's markups as deleted.
    m_redbeamKnownMarkupIds.insert(pageNumber, activeIds);
}

void Part::redbeamProjectAllMarkups()
{
    if (!m_redbeamProjectSession || !m_document || m_redbeamProjectDocumentId.isEmpty()) {
        return;
    }
    for (uint pageNumber = 0; pageNumber < m_document->pages(); ++pageNumber) {
        redbeamSynchronizePageMarkups(static_cast<int>(pageNumber), false);
        redbeamProjectMarkupsOntoPage(static_cast<int>(pageNumber));
    }
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->refreshScopeViews();
    }
}

bool Part::activateTabIfAlreadyOpenFile() const
{
    return Okular::Settings::self()->switchToTabIfOpen();
}

void Part::setModified(bool modified)
{
    if (m_redbeamProjectSession && m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic) {
        KParts::ReadWritePart::setModified(false);
        if (m_redbeamAutosaveTimer) m_redbeamAutosaveTimer->stop();
        if (m_save) m_save->setEnabled(false);
        if (m_saveAs) m_saveAs->setEnabled(false);
        return;
    }
    KParts::ReadWritePart::setModified(modified);

    if (modified) {
        redbeamScheduleAutosave(QStringLiteral("modified"));
    } else if (m_redbeamAutosaveTimer && m_redbeamAutosaveTimer->isActive()) {
        redbeamPartSaveLog(QStringLiteral("autosave-cancel reason=clean"));
        m_redbeamAutosaveTimer->stop();
    }

    const bool saveEnabled = m_save && m_save->isEnabled();
    const bool saveAsEnabled = m_saveAs && m_saveAs->isEnabled();
    const bool documentCanSave = m_document && m_document->canSaveChanges();
    if (modified && !saveEnabled && !saveAsEnabled && !documentCanSave) {
        if (!m_warnedAboutModifyingUnsaveableDocument) {
            m_warnedAboutModifyingUnsaveableDocument = true;
            KMessageBox::information(widget(),
                                     i18n("You have just modified the open document, but this kind of document can not be saved.\nAny modification will be lost once Okular is closed."),
                                     i18n("Document can't be saved"),
                                     QStringLiteral("warnAboutUnsaveableDocuments"));
        }
    }
}

void Part::slotHandleActivatedSourceReference(const QString &absFileName, int line, int col, bool *handled)
{
    Q_EMIT openSourceReference(absFileName, line, col);
    if (m_embedMode == Okular::ViewerWidgetMode) {
        *handled = true;
    }
}

void Part::openUrlFromDocument(const QUrl &url)
{
    if (m_embedMode == PrintPreviewMode) {
        return;
    }

    if (url.isLocalFile()) {
        if (!QFile::exists(url.toLocalFile())) {
            KMessageBox::error(widget(), i18n("Could not open '%1'. File does not exist", url.toDisplayString()));
            return;
        }
    } else {
        KIO::StatJob *statJob = KIO::stat(url, KIO::StatJob::SourceSide);
        KJobWidgets::setWindow(statJob, widget());
        if (!statJob->exec() || statJob->error()) {
            KMessageBox::error(widget(), i18n("Could not open '%1' (%2) ", url.toDisplayString(), statJob->errorString()));
            return;
        }
    }

    Q_EMIT m_bExtension->openUrlNotify();
    Q_EMIT m_bExtension->setLocationBarUrl(url.toDisplayString());
    openUrl(url);
}

void Part::openUrlFromBookmarks(const QUrl &_url)
{
    QUrl url = _url;
    Okular::DocumentViewport vp(_url.fragment(QUrl::FullyDecoded));
    if (vp.isValid()) {
        m_document->setNextDocumentViewport(vp);
    }
    url.setFragment(QString());
    if (m_document->currentDocument() == url) {
        if (vp.isValid()) {
            m_document->setViewport(vp);
        }
    } else {
        openUrl(url);
    }
}

void Part::handleDroppedUrls(const QList<QUrl> &urls)
{
    if (urls.isEmpty()) {
        return;
    }

    if (m_embedMode != NativeShellMode || !openNewFilesInTabs()) {
        openUrlFromDocument(urls.first());
        return;
    }

    Q_EMIT urlsDropped(urls);
}

void Part::slotJobStarted(KIO::Job *job)
{
    if (job) {
        job->addMetaData(QStringLiteral("accept"), supportedMimeTypes().join(QStringLiteral(", ")) + QStringLiteral(", */*;q=0.5"));

        connect(job, &KJob::result, this, &Part::slotJobFinished);
    }
}

void Part::slotJobFinished(KJob *job)
{
    if (job->error() == KIO::ERR_USER_CANCELED) {
        m_pageView->displayMessage(i18n("The loading of %1 has been canceled.", realUrl().toDisplayString(QUrl::PreferLocalFile)));
    }
}

void Part::loadCancelled(const QString &reason)
{
    Q_EMIT setWindowCaption(QString());
    resetStartArguments();

    // when m_viewportDirty.pageNumber != -1 we come from slotAttemptReload
    // so we don't want to show an ugly messagebox just because the document is
    // taking more than usual to be recreated
    if (m_viewportDirty.pageNumber == -1) {
        if (m_urlWithFragment.isValid() && !m_urlWithFragment.isLocalFile()) {
            tryOpeningUrlWithFragmentAsName();
        } else if (!reason.isEmpty()) {
            KMessageBox::error(widget(), i18n("Could not open %1. Reason: %2", url().toDisplayString(), reason));
        }
    }
}

void Part::setWindowTitleFromDocument()
{
    // If 'DocumentTitle' should be used, check if the document has one. If
    // either case is false, use the file name.
    QString title = Okular::Settings::displayDocumentNameOrPath() == Okular::Settings::EnumDisplayDocumentNameOrPath::Path ? realUrl().toDisplayString(QUrl::PreferLocalFile) : realUrl().fileName();

    if (Okular::Settings::displayDocumentTitle()) {
        const QString docTitle = m_document->metaData(QStringLiteral("DocumentTitle")).toString();
        if (!docTitle.isEmpty() && !docTitle.trimmed().isEmpty()) {
            title = docTitle;
        }
    }

    Q_EMIT setWindowCaption(title);
}

KConfigDialog *Part::slotGeneratorPreferences()
{
    if (openRedbeamSettingsRoute(QStringLiteral("advanced"), QStringLiteral("advanced.thinLines"))) return nullptr;
    // Create dialog
    KConfigDialog *dialog = new Okular::BackendConfigDialog(m_pageView, QStringLiteral("generator_prefs"), Okular::Settings::self());
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    if (m_embedMode == ViewerWidgetMode) {
        dialog->setWindowTitle(i18n("Configure Viewer Backends"));
    } else {
        dialog->setWindowTitle(i18n("Viewer rendering settings"));
    }

    m_document->fillConfigDialog(dialog);

    // Show it
    dialog->setWindowModality(Qt::ApplicationModal);
    dialog->show();

    return dialog;
}

void Part::notifySetup(const QList<Okular::Page *> & /*pages*/, int setupFlags)
{
    // Hide the migration message if the user has just migrated. Otherwise,
    // if m_migrationMessage is already hidden, this does nothing.
    if (!m_document->isDocdataMigrationNeeded()) {
        m_migrationMessage->animatedHide();
    }

    if (!(setupFlags & Okular::DocumentObserver::DocumentChanged)) {
        return;
    }

    m_redbeamSheetSeriesCountsValid = false;
    updateRedbeamScopeDocumentContext();
    if (m_redbeamProjectSession && m_redbeamProjectDocumentId.isEmpty()) {
        m_redbeamProjectDocumentId = m_redbeamProjectSession->documentIdForPath(realUrl().toLocalFile());
    }
    redbeamSynchronizeProjectPages();
    rebuildBookmarkMenu();
    updateAboutBackendAction();
    m_findBar->resetSearch();
    m_searchWidget->setEnabled(m_document->supportsSearching());
}

void Part::updateRedbeamScopeDocumentContext()
{
    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    if (!documentPath.isEmpty() && m_redbeamExpectedDocumentContextPath != documentPath) {
        redbeamBeginDocumentContextHydration(documentPath, QStringLiteral("document-context"));
    }
    redbeamDisarmAutosave(QStringLiteral("document-context"));
    if (m_pageView) {
        m_pageView->setProperty("redbeamDocumentPath", documentPath);
    }
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->setDocumentPath(documentPath);
    }
    updateRedbeamScalePresetCombo();
    if (!documentPath.isEmpty()) {
        redbeamArmAutosaveAfterStartupGrace(QStringLiteral("document-context"));
    }
}

void Part::slotRedbeamScalePresetSelected(int index)
{
    if (!m_redbeamScalePresetCombo || !m_document || index <= 0) {
        return;
    }
    bool ok = false;
    const double feetPerDrawingInch = m_redbeamScalePresetCombo->itemData(index).toDouble(&ok);
    if (!ok || feetPerDrawingInch <= 0.0) {
        return;
    }

    const int pageNumber = static_cast<int>(m_document->currentPage());
    const double feetPerPdfPoint = redbeamScalePresetFeetPerPdfPoint(feetPerDrawingInch);
    if (feetPerPdfPoint <= 0.0 || !std::isfinite(feetPerPdfPoint)) {
        return;
    }

    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    const Redbeam::ScaleContext scaleContext = Redbeam::scaleContextForPage(m_document, pageNumber);
    redbeamPartUiLog(QStringLiteral("scale-preset page=%1 presetFeetPerDrawingInch=%2 canonicalFeetPerPdfPoint=%3 %4 doc=%5")
                         .arg(pageNumber)
                         .arg(feetPerDrawingInch, 0, 'g', 16)
                         .arg(feetPerPdfPoint, 0, 'g', 16)
                         .arg(Redbeam::scaleContextDiagnostic(scaleContext), documentPath));
    redbeamSetPageCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber, feetPerPdfPoint, QStringLiteral("scale-preset"));
    redbeamPersistProjectCalibration(pageNumber, feetPerPdfPoint, QStringLiteral("scale-preset"));
    redbeamSetPageCalibrationPresetFeetPerDrawingInch(documentPath, pageNumber, feetPerDrawingInch);
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->setPageCalibrationFeetPerPdfPoint(pageNumber, feetPerPdfPoint, QStringLiteral("scale-preset"));
        m_redbeamScopePanel->refreshScopeViews();
    }
    displayInfoMessage(i18n("Redbeam scale %1 applied to page %2.", m_redbeamScalePresetCombo->itemText(index), pageNumber + 1), KMessageWidget::Information, 2500);
}

double Part::redbeamEffectiveCalibrationForPage(int pageNumber) const
{
    const double projectCalibration = redbeamProjectCalibrationForPage(pageNumber);
    if (projectCalibration > 0.0 && std::isfinite(projectCalibration)) {
        return projectCalibration;
    }
    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    const double legacyCalibration = redbeamPageCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber);
    return legacyCalibration > 0.0 && std::isfinite(legacyCalibration) ? legacyCalibration : 0.0;
}

void Part::redbeamApplyCalibrationToPage(int pageNumber, double feetPerPdfPoint, double presetFeetPerDrawingInch, const QString &reason)
{
    // Mirrors the scale-preset apply flow so persistence stays correct: legacy
    // per-page store, project database command, preset bookkeeping, scope panel.
    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    redbeamSetPageCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber, feetPerPdfPoint, reason);
    redbeamPersistProjectCalibration(pageNumber, feetPerPdfPoint, reason);
    redbeamSetPageCalibrationPresetFeetPerDrawingInch(documentPath, pageNumber, presetFeetPerDrawingInch);
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->setPageCalibrationFeetPerPdfPoint(pageNumber, feetPerPdfPoint, reason);
    }
}

void Part::slotRedbeamApplyScaleToSeries()
{
    if (!m_document || m_document->pages() == 0) {
        return;
    }

    const int pageNumber = static_cast<int>(m_document->currentPage());
    const double calibration = redbeamEffectiveCalibrationForPage(pageNumber);
    if (calibration <= 0.0) {
        if (m_pageView) {
            m_pageView->displayMessage(i18n("Set a scale on this sheet first."),
                                       i18n("The current page has no scale calibration, so there is nothing to apply to the matching sheets."),
                                       PageViewMessage::Warning,
                                       5000);
        }
        return;
    }

    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    const QString series = redbeamPartSheetSeries(redbeamPartPageDisplayLabel(m_document, pageNumber));
    const double presetFeetPerDrawingInch = redbeamPageCalibrationPresetFeetPerDrawingInch(documentPath, pageNumber);
    int updated = 0;
    for (uint index = 0; index < m_document->pages(); ++index) {
        const int candidate = static_cast<int>(index);
        if (candidate == pageNumber) {
            continue;
        }
        if (redbeamPartSheetSeries(redbeamPartPageDisplayLabel(m_document, candidate)) != series) {
            continue;
        }
        redbeamApplyCalibrationToPage(candidate, calibration, presetFeetPerDrawingInch, QStringLiteral("scale-series"));
        ++updated;
    }
    if (m_redbeamScopePanel && updated > 0) {
        m_redbeamScopePanel->refreshScopeViews();
    }
    redbeamPartUiLog(QStringLiteral("scale-series page=%1 series=%2 feetPerPdfPoint=%3 updated=%4 doc=%5")
                         .arg(pageNumber)
                         .arg(series)
                         .arg(calibration, 0, 'g', 16)
                         .arg(updated)
                         .arg(documentPath));
    if (updated > 0) {
        displayInfoMessage(i18np("Applied the current sheet scale to %1 other sheet in series %2.", "Applied the current sheet scale to %1 other sheets in series %2.", updated, series), KMessageWidget::Information, 3500);
    } else {
        displayInfoMessage(i18n("No other sheets match series %1.", series), KMessageWidget::Information, 3500);
    }
}

int Part::redbeamSheetSeriesPageCount(const QString &series) const
{
    if (!m_document || series.isEmpty()) {
        return 0;
    }
    if (!m_redbeamSheetSeriesCountsValid) {
        m_redbeamSheetSeriesCounts.clear();
        for (uint index = 0; index < m_document->pages(); ++index) {
            ++m_redbeamSheetSeriesCounts[redbeamPartSheetSeries(redbeamPartPageDisplayLabel(m_document, static_cast<int>(index)))];
        }
        m_redbeamSheetSeriesCountsValid = true;
    }
    return m_redbeamSheetSeriesCounts.value(series, 0);
}

// Keeps the "Apply Scale to Series Pages" command honest about what it would
// do from the current sheet: which series, how many other sheets, and whether
// there is a calibration to copy at all.
void Part::updateRedbeamScaleSeriesAction()
{
    QAction *seriesAction = actionCollection() ? actionCollection()->action(QStringLiteral("redbeam_apply_scale_series")) : nullptr;
    if (!seriesAction) {
        return;
    }
    const QString genericText = i18n("Apply Scale to Series Pages");
    if (!m_document || m_document->pages() == 0) {
        seriesAction->setText(genericText);
        seriesAction->setEnabled(false);
        return;
    }

    const int pageNumber = static_cast<int>(m_document->currentPage());
    bool codeLike = false;
    const QString series = redbeamPartSheetSeries(redbeamPartPageDisplayLabel(m_document, pageNumber), &codeLike);
    const int others = qMax(0, redbeamSheetSeriesPageCount(series) - 1);
    const bool calibrated = redbeamEffectiveCalibrationForPage(pageNumber) > 0.0;

    if (codeLike && others > 0) {
        seriesAction->setText(i18nc("@action; %1 sheet series code, %2 number of other sheets", "Apply Scale to All %1 Sheets (%2)", series, others));
    } else {
        seriesAction->setText(genericText);
    }
    seriesAction->setEnabled(calibrated && others > 0);
    if (!calibrated) {
        seriesAction->setToolTip(i18n("Set a scale on this sheet first, then apply it to the rest of its series."));
    } else if (others <= 0) {
        seriesAction->setToolTip(i18n("No other sheet shares this sheet's series code."));
    } else {
        seriesAction->setToolTip(i18np("Copy this sheet's scale to the %1 other sheet in series %2.", "Copy this sheet's scale to the %1 other sheets in series %2.", others, series));
    }
}

void Part::updateRedbeamScalePresetCombo()
{
    updateRedbeamScaleSeriesAction();
    if (!m_redbeamScalePresetCombo) {
        return;
    }
    const QSignalBlocker blocker(m_redbeamScalePresetCombo);
    const QString customScaleData = redbeamCustomScaleComboData();
    for (int index = m_redbeamScalePresetCombo->count() - 1; index >= 0; --index) {
        if (m_redbeamScalePresetCombo->itemData(index).toString() == customScaleData) {
            m_redbeamScalePresetCombo->removeItem(index);
        }
    }
    m_redbeamScalePresetCombo->setCurrentIndex(0);
    if (!m_document || m_document->pages() == 0) {
        return;
    }

    const int pageNumber = static_cast<int>(m_document->currentPage());
    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
    const double projectCalibration = redbeamProjectCalibrationForPage(pageNumber);
    const double currentCalibration = projectCalibration > 0.0 ? projectCalibration : redbeamPageCalibrationFeetPerPdfPoint(m_document, documentPath, pageNumber);
    if (currentCalibration <= 0.0) {
        return;
    }

    const double storedPreset = redbeamPageCalibrationPresetFeetPerDrawingInch(documentPath, pageNumber);
    if (storedPreset > 0.0) {
        const double expectedCalibration = redbeamScalePresetFeetPerPdfPoint(storedPreset);
        if (redbeamScaleCalibrationMatches(expectedCalibration, currentCalibration)) {
            for (int index = 1; index < m_redbeamScalePresetCombo->count(); ++index) {
                bool ok = false;
                const double itemPreset = m_redbeamScalePresetCombo->itemData(index).toDouble(&ok);
                if (ok && qAbs(itemPreset - storedPreset) <= 1e-9) {
                    m_redbeamScalePresetCombo->setCurrentIndex(index);
                    return;
                }
            }
        }
    }

    for (int index = 1; index < m_redbeamScalePresetCombo->count(); ++index) {
        bool ok = false;
        const double itemPreset = m_redbeamScalePresetCombo->itemData(index).toDouble(&ok);
        if (!ok || itemPreset <= 0.0) {
            continue;
        }
        const double expectedCalibration = redbeamScalePresetFeetPerPdfPoint(itemPreset);
        if (redbeamScaleCalibrationMatches(expectedCalibration, currentCalibration)) {
            m_redbeamScalePresetCombo->setCurrentIndex(index);
            return;
        }
    }

    const double feetPerDrawingInch = Redbeam::feetPerDrawingInchForCalibration(currentCalibration);
    if (feetPerDrawingInch <= 0.0 || !std::isfinite(feetPerDrawingInch)) {
        m_redbeamScalePresetCombo->insertItem(1, i18n("Custom"), customScaleData);
    } else {
        const QString scaleLabel = redbeamScaleLabelForFeetPerDrawingInch(feetPerDrawingInch);
        m_redbeamScalePresetCombo->insertItem(1, i18n("Custom [%1]", scaleLabel), customScaleData);
    }
    m_redbeamScalePresetCombo->setCurrentIndex(1);
}

void Part::notifyViewportChanged(bool /*smoothMove*/)
{
    updateViewActions();
}

void Part::notifyCurrentPageChanged(int previous, int current)
{
    Q_UNUSED(previous)
    RB_PERF_SCOPE("part.currentPageChanged", 4);
    // Page crossings fire on every scroll tick in continuous mode. Indexing
    // does a synchronous full-page text extraction plus an FTS write, so while
    // the user is scrolling leave the page to the background indexer instead.
    if (!m_pageView || !m_pageView->redbeamUserScrolledRecently(750)) {
        redbeamIndexAvailablePageText(current);
    }
    updateRedbeamScalePresetCombo();
}

void Part::notifyPageChanged(int page, int flags)
{
    if (flags & Okular::DocumentObserver::Annotations) {
        if (!m_redbeamProjectingMarkups) {
            updateRedbeamScalePresetCombo();
            if (m_redbeamScopePanel) {
                m_redbeamScopePanel->syncPageCalibrationFromRuntime(page, QStringLiteral("annotations"));
                m_redbeamScopePanel->refreshScopeViews();
            }
            redbeamSynchronizePageMarkups(page, true);
            redbeamScheduleAutosave(QStringLiteral("annotations page=%1").arg(page));
        }
    }

    if (!(flags & Okular::DocumentObserver::Bookmark)) {
        return;
    }

    rebuildBookmarkMenu();
    if (page == m_document->viewport().pageNumber) {
        updateBookmarksActions();
    }
}

void Part::goToPage(uint page)
{
    if (page <= m_document->pages()) {
        m_document->setViewportPage(page - 1);
    }
}

void Part::redbeamCenterOnRect(int pageIndex, double left, double top, double right, double bottom)
{
    if (!m_document || !m_pageView || pageIndex < 0 || pageIndex >= static_cast<int>(m_document->pages())) {
        return;
    }
    QRectF rect(QPointF(left, top), QPointF(right, bottom));
    if (rect.isNull() || rect.isEmpty()) {
        rect = QRectF(0.45, 0.45, 0.1, 0.1);
    }
    m_pageView->redbeamAutomationCenterOn(pageIndex, rect, 0.0);
}

void Part::openDocument(const QString &doc)
{
    openUrl(QUrl::fromUserInput(doc));
}

uint Part::pages()
{
    return m_document->pages();
}

uint Part::currentPage()
{
    return m_document->pages() ? m_document->currentPage() + 1 : 0;
}

QString Part::currentDocument()
{
    return m_document->currentDocument().toDisplayString(QUrl::PreferLocalFile);
}

QString Part::documentMetaData(const QString &metaData) const
{
    const Okular::DocumentInfo info = m_document->documentInfo();
    return info.get(metaData);
}

bool Part::slotImportPSFile()
{
    QString app = QStandardPaths::findExecutable(QStringLiteral("ps2pdf"));
    if (app.isEmpty()) {
        // TODO point the user to their distro packages?
        KMessageBox::error(widget(), i18n("The program \"ps2pdf\" was not found, so Okular can not import PS files using it."), i18n("ps2pdf not found"));
        return false;
    }

    QMimeDatabase mimeDatabase;
    QString filter = i18n("PostScript files (%1)", mimeDatabase.mimeTypeForName(QStringLiteral("application/postscript")).globPatterns().join(QLatin1Char(' ')));

    QUrl url = QFileDialog::getOpenFileUrl(widget(), QString(), QUrl(), filter);
    if (url.isLocalFile()) {
        QTemporaryFile tf(QDir::tempPath() + QLatin1String("/okular_XXXXXX.pdf"));
        tf.setAutoRemove(false);
        if (!tf.open()) {
            return false;
        }
        m_temporaryLocalFile = tf.fileName();
        tf.close();

        setLocalFilePath(url.toLocalFile());
        QStringList args;
        QProcess *p = new QProcess();
        args << url.toLocalFile() << m_temporaryLocalFile;
        m_pageView->displayMessage(i18n("Importing PS file as PDF (this may take a while)…"));
        connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &Part::psTransformEnded);
        p->start(app, args);
        return true;
    }

    m_temporaryLocalFile.clear();
    return false;
}

void Part::setFileToWatch(const QString &filePath)
{
    if (!m_watchedFilePath.isEmpty()) {
        unsetFileToWatch();
    }

    const QFileInfo fi(filePath);

    m_watchedFilePath = filePath;
    m_watcher->addFile(m_watchedFilePath);

    if (fi.isSymLink()) {
        m_watchedFileSymlinkTarget = fi.symLinkTarget();
        m_watcher->addFile(m_watchedFileSymlinkTarget);
    } else {
        m_watchedFileSymlinkTarget.clear();
    }
}

void Part::unsetFileToWatch()
{
    if (m_watchedFilePath.isEmpty()) {
        return;
    }

    m_watcher->removeFile(m_watchedFilePath);

    if (!m_watchedFileSymlinkTarget.isEmpty()) {
        m_watcher->removeFile(m_watchedFileSymlinkTarget);
    }

    m_watchedFilePath.clear();
    m_watchedFileSymlinkTarget.clear();
}

Document::OpenResult Part::doOpenFile(const QMimeType &mimeA, const QString &fileNameToOpenA, bool *isCompressedFile)
{
    QMimeDatabase db;
    Document::OpenResult openResult = Document::OpenError;
    bool uncompressOk = true;
    QMimeType mime = mimeA;
    QString fileNameToOpen = fileNameToOpenA;
    KCompressionDevice::CompressionType compressionType = compressionTypeFor(mime.name());
    if (compressionType != KCompressionDevice::None) {
        *isCompressedFile = true;
        uncompressOk = handleCompressed(fileNameToOpen, localFilePath(), compressionType);
        mime = db.mimeTypeForFile(fileNameToOpen);
    } else {
        *isCompressedFile = false;
    }

    if (m_swapInsteadOfOpening) {
        m_swapInsteadOfOpening = false;

        if (!uncompressOk) {
            return Document::OpenError;
        }

        if (mime.inherits(QStringLiteral("application/vnd.kde.okular-archive"))) {
            isDocumentArchive = true;
            if (!m_document->swapBackingFileArchive(fileNameToOpen, url())) {
                return Document::OpenError;
            }
        } else {
            isDocumentArchive = false;
            if (!m_document->swapBackingFile(fileNameToOpen, url())) {
                return Document::OpenError;
            }
        }

        m_fileLastModified = QFileInfo(localFilePath()).lastModified();
        return Document::OpenSuccess;
    }

    isDocumentArchive = false;
    if (uncompressOk) {
        if (mime.inherits(QStringLiteral("application/vnd.kde.okular-archive"))) {
            openResult = m_document->openDocumentArchive(fileNameToOpen, url());
            isDocumentArchive = true;
        } else {
            openResult = m_document->openDocument(fileNameToOpen, url(), mime);
        }
        m_documentOpenWithPassword = false;

        // if the file didn't open correctly it might be encrypted, so ask for a pass
#if HAVE_KWALLET
        QString walletName, walletFolder, walletKey;
        m_document->walletDataForFile(fileNameToOpen, &walletName, &walletFolder, &walletKey);
        bool triedWallet = false;
        KWallet::Wallet *wallet = nullptr;
        bool keep = true;
#endif
        bool firstInput = true;
        while (openResult == Document::OpenNeedsPassword) {
            QString password;

#if HAVE_KWALLET
            // 1.A. try to retrieve the first password from the kde wallet system
            if (!triedWallet && !walletKey.isNull()) {
                const WId parentwid = widget()->effectiveWinId();
                wallet = KWallet::Wallet::openWallet(walletName, parentwid);
                if (wallet) {
                    // use the KPdf folder (and create if missing)
                    if (!wallet->hasFolder(walletFolder)) {
                        wallet->createFolder(walletFolder);
                    }
                    wallet->setFolder(walletFolder);

                    // look for the pass in that folder
                    QString retrievedPass;
                    if (!wallet->readPassword(walletKey, retrievedPass)) {
                        password = retrievedPass;
                    }
                }
                triedWallet = true;
            }
#endif

            // 1.B. if not retrieved, ask the password using the kde password dialog
            if (password.isNull()) {
                QString prompt;
                if (firstInput) {
                    prompt = i18n("Please enter the password to read the document:");
                } else {
                    prompt = i18n("Incorrect password. Try again:");
                }
                firstInput = false;

                // if the user presses cancel, abort opening
#if HAVE_KWALLET
                const KPasswordDialog::KPasswordDialogFlags dlgFlags = wallet ? KPasswordDialog::ShowKeepPassword : KPasswordDialog::KPasswordDialogFlags();
#else
                const KPasswordDialog::KPasswordDialogFlags dlgFlags;
#endif
                KPasswordDialog dlg(widget(), dlgFlags);
                dlg.setWindowTitle(i18n("Document Password"));
                dlg.setPrompt(prompt);
                if (!dlg.exec()) {
                    break;
                }
                password = dlg.password();
#if HAVE_KWALLET
                if (wallet) {
                    keep = dlg.keepPassword();
                }
#endif
            }

            // 2. reopen the document using the password
            if (mime.inherits(QStringLiteral("application/vnd.kde.okular-archive"))) {
                openResult = m_document->openDocumentArchive(fileNameToOpen, url(), password);
                isDocumentArchive = true;
            } else {
                openResult = m_document->openDocument(fileNameToOpen, url(), mime, password);
            }

            if (openResult == Document::OpenSuccess) {
                m_documentOpenWithPassword = true;

#if HAVE_KWALLET
                // 3. if the password is correct and the user chose to remember it, store it to the wallet
                if (wallet && /*safety check*/ wallet->isOpen() && keep) {
                    wallet->writePassword(walletKey, password);
                }
#endif
            }
        }
    }

    if (openResult == Document::OpenSuccess) {
        m_fileLastModified = QFileInfo(localFilePath()).lastModified();
        m_warnedAboutModifyingUnsaveableDocument = false;
    }
    return openResult;
}

bool Part::openFile()
{
    QList<QMimeType> mimes;
    QString fileNameToOpen = localFilePath();
    const bool isstdin = url().isLocalFile() && url().fileName() == QLatin1String("-");
    const QFileInfo fileInfo(fileNameToOpen);
    if ((!isstdin) && (!fileInfo.exists())) {
        return false;
    }
    QMimeDatabase db;
    QMimeType pathMime = db.mimeTypeForFile(fileNameToOpen);
    if (!arguments().mimeType().isEmpty()) {
        QMimeType argMime = db.mimeTypeForName(arguments().mimeType());

        // Select the "childmost" mimetype, if none of them
        // inherits the other trust more what pathMime says
        // but still do a second try if that one fails
        if (argMime.inherits(pathMime.name())) {
            mimes << argMime;
        } else if (pathMime.inherits(argMime.name())) {
            mimes << pathMime;
        } else {
            mimes << pathMime << argMime;
        }

        // text is super annoying because it always succeeds when opening so try to make sure
        // that we don't set it as first mime unless we're really sure it is that.
        // If it could be something else based on the content we try that first but only if that content itself
        // is not text or if it's a supported text child like markdown
        if (mimes[0].inherits(QStringLiteral("text/plain"))) {
            const QMimeType contentMime = db.mimeTypeForFile(fileNameToOpen, QMimeDatabase::MatchContent);
            if (!contentMime.inherits(QStringLiteral("text/plain"))) {
                mimes.prepend(contentMime);
            } else if (contentMime.name() != QLatin1String("text/plain")) {
                const QStringList supportedMimes = m_document->supportedMimeTypes();
                if (supportedMimes.contains(contentMime.name())) {
                    mimes.prepend(contentMime);
                }
            }
        }
    } else {
        mimes << pathMime;
    }

    QMimeType mime;
    Document::OpenResult openResult = Document::OpenError;
    bool isCompressedFile = false;
    while (!mimes.isEmpty() && openResult == Document::OpenError) {
        mime = mimes.takeFirst();
        openResult = doOpenFile(mime, fileNameToOpen, &isCompressedFile);
    }

    bool canSearch = m_document->supportsSearching();
    Q_EMIT mimeTypeChanged(mime);

    // update one-time actions
    const bool ok = openResult == Document::OpenSuccess;
    Q_EMIT enableCloseAction(ok);
    m_find->setEnabled(ok && canSearch);
    m_findNext->setEnabled(ok && canSearch);
    m_findPrev->setEnabled(ok && canSearch);
    if (m_save) {
        m_save->setEnabled(m_redbeamWorkspaceMode == RedbeamWorkspaceMode::Classic && ok && !(isstdin || mime.inherits(QStringLiteral("inode/directory"))));
    }
    if (m_saveAs) {
        m_saveAs->setEnabled(m_redbeamWorkspaceMode == RedbeamWorkspaceMode::Classic && ok && !(isstdin || mime.inherits(QStringLiteral("inode/directory"))));
    }
    Q_EMIT enablePrintAction(ok && m_document->printingSupport() != Okular::Document::NoPrinting);
    m_printPreview->setEnabled(ok && m_document->printingSupport() != Okular::Document::NoPrinting);
    m_showProperties->setEnabled(ok);
    if (m_openContainingFolder) {
        m_openContainingFolder->setEnabled(ok);
    }
    bool hasEmbeddedFiles = ok && m_document->embeddedFiles() && m_document->embeddedFiles()->count() > 0;
    if (m_showEmbeddedFiles) {
        m_showEmbeddedFiles->setEnabled(hasEmbeddedFiles);
    }
    m_topMessage->setVisible(hasEmbeddedFiles && Okular::Settings::showEmbeddedContentMessages());
    m_migrationMessage->setVisible(m_document->isDocdataMigrationNeeded());

    // Warn the user that XFA forms are not supported yet (NOTE: poppler generator only)
    if (ok && Okular::Settings::showEmbeddedContentMessages() && m_document->metaData(QStringLiteral("HasUnsupportedXfaForm")).toBool() == true) {
        m_formsMessage->setText(i18n("This document has XFA forms, which are currently <b>unsupported</b>."));
        m_formsMessage->setIcon(QIcon::fromTheme(QStringLiteral("dialog-warning")));
        m_formsMessage->setMessageType(KMessageWidget::Warning);
        m_formsMessage->setVisible(true);
    }
    // m_pageView->toggleFormsAction() may be null on dummy mode
    else if (ok && Okular::Settings::showEmbeddedContentMessages() && m_pageView->toggleFormsAction() && m_pageView->toggleFormsAction()->isEnabled()) {
        m_formsMessage->setText(i18n("This document has forms. Click on the button to interact with them, or use View -> Show Forms."));
        m_formsMessage->setMessageType(KMessageWidget::Information);
        m_formsMessage->setVisible(true);
    } else {
        m_formsMessage->setVisible(false);
    }

    if (ok) {
        KMessageWidget::MessageType messageType;
        QString message;

        std::tie(messageType, message) = SignatureGuiUtils::documentSignatureMessageWidgetText(m_document);

        if (!message.isEmpty()) {
            if (m_embedMode == PrintPreviewMode) {
                if (Okular::Settings::showEmbeddedContentMessages()) {
                    m_signatureMessage->setText(i18n("All editing and interactive features for this document are disabled. Please save a copy and reopen to edit this document."));
                    m_signatureMessage->setVisible(true);
                }
            } else {
                if (Okular::Settings::showEmbeddedContentMessages() || messageType > KMessageWidget::Information) {
                    m_signatureMessage->setMessageType(messageType);
                    m_signatureMessage->setText(message);
                    m_signatureMessage->setVisible(true);
                }
            }
        }
    }

    if (m_showPresentation) {
        m_showPresentation->setEnabled(ok);
    }
    if (ok) {
        if (m_exportAs) {
            m_exportFormats = m_document->exportFormats();
            QList<Okular::ExportFormat>::ConstIterator it = m_exportFormats.constBegin();
            QList<Okular::ExportFormat>::ConstIterator itEnd = m_exportFormats.constEnd();
            QMenu *menu = m_exportAs->menu();
            for (; it != itEnd; ++it) {
                menu->addAction(actionForExportFormat(*it));
            }
        }
#if HAVE_PURPOSE
        if (m_share) {
            m_shareMenu->model()->setInputData(QJsonObject {{QStringLiteral("mimeType"), mime.name()}, {QStringLiteral("urls"), QJsonArray {url().toString()}}});
            m_shareMenu->model()->setPluginType(QStringLiteral("Export"));
            m_shareMenu->reload();
        }
#endif
        if (isCompressedFile) {
            m_realUrl = url();
        }
#ifdef OKULAR_KEEP_FILE_OPEN
        if (keepFileOpen())
            m_keeper->open(fileNameToOpen);
#endif

        // Tries to find the text passed from terminal after the file is open
        if (!m_textToFindOnOpen.isEmpty()) {
            m_findBar->startSearch(m_textToFindOnOpen);
            m_textToFindOnOpen = QString();
        }
    }
    if (m_exportAsText) {
        m_exportAsText->setEnabled(ok && m_document->canExportToText());
    }
    if (m_exportAs) {
        m_exportAs->setEnabled(ok);
    }
    if (m_redbeamTakeoffExport) {
        m_redbeamTakeoffExport->setEnabled(ok);
    }
#if HAVE_PURPOSE
    if (m_share) {
        m_share->setEnabled(ok);
    }
#endif

    // update viewing actions
    updateViewActions();

    m_fileWasRemoved = false;

    if (!ok) {
        // if can't open document, update windows so they display blank contents
        m_pageView->viewport()->update();
        m_thumbnailList->update();
        setUrl(QUrl());
        return false;
    }

    // set the file to the fileWatcher
    if (url().isLocalFile()) {
        setFileToWatch(localFilePath());
    }

    // if the 'OpenTOC' flag is set, open the TOC
    if (m_document->metaData(QStringLiteral("OpenTOC")).toBool() && m_tocEnabled && m_redbeamOutlineContainer
        && m_sidebar->currentItem() != m_redbeamOutlineContainer) {
        if (m_redbeamOutlineTabs) m_redbeamOutlineTabs->setCurrentWidget(m_toc);
        m_sidebar->setCurrentItem(m_redbeamOutlineContainer);
    }
    // if the 'StartFullScreen' flag is set and we're not in viewer widget mode, or the command line flag was
    // specified, start presentation
    const bool presentationBecauseOfDocumentMetadata = (m_embedMode != ViewerWidgetMode) && m_document->metaData(QStringLiteral("StartFullScreen")).toBool();
    if ((presentationBecauseOfDocumentMetadata || m_cliPresentation) && !m_isReloading) {
        bool goAheadWithPresentationMode = true;
        if (!m_cliPresentation) {
            const QString text = i18n(
                "This document wants to be shown full screen.\n"
                "Leave normal mode and enter presentation mode?");
            const QString caption = i18n("Request to Change Viewing Mode");
            const KGuiItem yesItem = KGuiItem(i18n("Enter Presentation Mode"), QStringLiteral("dialog-ok"));
            const KGuiItem noItem = KGuiItem(i18n("Deny Request"), QStringLiteral("dialog-cancel"));
            const int result = KMessageBox::questionTwoActions(widget(), text, caption, yesItem, noItem);
            if (result == KMessageBox::SecondaryAction) {
                goAheadWithPresentationMode = false;
            }
        }
        m_cliPresentation = false;
        if (goAheadWithPresentationMode) {
            QMetaObject::invokeMethod(this, "slotShowPresentation", Qt::QueuedConnection);
        }
    }
    m_generatorGuiClient = factory() ? m_document->guiClient() : nullptr;
    if (m_generatorGuiClient) {
        factory()->addClient(m_generatorGuiClient);
    }
    if (m_cliPrint) {
        m_cliPrint = false;
        slotPrint();
    } else if (m_cliPrintAndExit) {
        slotPrint();
    }
    return true;
}

bool Part::openUrl(const QUrl &url)
{
    return openUrl(url, false /* swapInsteadOfOpening */);
}

bool Part::openUrl(const QUrl &_url, bool swapInsteadOfOpening)
{
    /* Store swapInsteadOfOpening, so that closeUrl and openFile will be able
     * to read it */
    m_swapInsteadOfOpening = swapInsteadOfOpening;

    // The subsequent call to closeUrl clears the arguments.
    // We want to save them and restore them later.
    const KParts::OpenUrlArguments args = arguments();

    // Close current document if any
    if (!closeUrl()) {
        return false;
    }

    setArguments(args);

    QUrl url(_url);
    if (url.hasFragment()) {
        m_urlWithFragment = _url;
        const QString dest = url.fragment(QUrl::FullyDecoded);
        bool ok = true;
        int page = dest.toInt(&ok);

        if (!ok) {
            const QList<QStringView> parameters = QStringView(dest).split(QLatin1Char('&'));
            for (const QStringView parameter : parameters) {
                if (parameter.startsWith(QLatin1String("page="), Qt::CaseInsensitive)) {
                    page = QStringView(dest).mid(5).toInt(&ok);
                }
            }
        }

        if (ok) {
            Okular::DocumentViewport vp(page - 1);
            vp.rePos.enabled = true;
            vp.rePos.normalizedX = 0;
            vp.rePos.normalizedY = 0;
            vp.rePos.pos = Okular::DocumentViewport::TopLeft;
            m_document->setNextDocumentViewport(vp);
        } else {
            m_document->setNextDocumentDestination(dest);
        }
        url.setFragment(QString());
    } else {
        m_urlWithFragment.clear();
    }

    redbeamBeginDocumentContextHydration(url.toDisplayString(QUrl::PreferLocalFile), QStringLiteral("open-url"));

    // this calls in sequence the 'closeUrl' and 'openFile' methods
    bool openOk = KParts::ReadWritePart::openUrl(url);

    if (openOk) {
        m_viewportDirty.pageNumber = -1;

        setWindowTitleFromDocument();
    } else {
        if (m_urlWithFragment.isValid() && m_urlWithFragment.isLocalFile()) {
            openOk = tryOpeningUrlWithFragmentAsName();
        } else {
            resetStartArguments();
            /* TRANSLATORS: Adding the reason (%2) why the opening failed (if any). */
            QString errorMessageString = i18n("Could not open %1. %2", url.toDisplayString(), QStringLiteral("\n%1").arg(m_document->openError()));
            KMessageBox::error(widget(), errorMessageString);
        }
    }

    return openOk;
}

bool Part::tryOpeningUrlWithFragmentAsName()
{
    QUrl url = m_urlWithFragment;
    url.setPath(url.path() + QLatin1Char('#') + url.fragment());
    url.setFragment(QString());
    return openUrl(url);
}

bool Part::queryClose()
{
    if (!isReadWrite() || !isModified()) {
        return true;
    }

    // TODO When we get different saving backends we need to query the backend
    // as to if it can save changes even if the open file has been modified,
    // since we only have poppler as saving backend for now we're skipping that check
    if (m_fileLastModified != QFileInfo(localFilePath()).lastModified()) {
        int res;
        if (m_isReloading) {
            res = KMessageBox::warningContinueCancel(widget(),
                                                     xi18nc("@info",
                                                            "The file <filename>%1</filename> has unsaved changes but has been modified by another program. Reloading it "
                                                            "will replace the unsaved changes with the changes made in the other "
                                                            "program.<nl/><nl/>Do you want to continue reloading the file?",
                                                            url().fileName()),
                                                     i18n("File Changed"),
                                                     KGuiItem(i18n("Continue Reloading")), // <- KMessageBox::Continue
                                                     KGuiItem(i18n("Abort Reloading")));
        } else {
            res = KMessageBox::warningContinueCancel(widget(),
                                                     xi18nc("@info",
                                                            "The file <filename>%1</filename> has unsaved changes but has been modified by another program. Closing it "
                                                            "will replace the unsaved changes with the changes made in the other "
                                                            "program.<nl/><nl/>Do you want to continue closing the file?",
                                                            url().fileName()),
                                                     i18n("File Changed"),
                                                     KGuiItem(i18n("Continue Closing")), // <- KMessageBox::Continue
                                                     KGuiItem(i18n("Abort Closing")));
        }
        return res == KMessageBox::Continue;
    }

    // Not all things are saveable (e.g. files opened from stdin, folders)
    if (m_save->isEnabled()) {
        const int res = KMessageBox::warningTwoActionsCancel(widget(), i18n("Do you want to save your changes to \"%1\" or discard them?", url().fileName()), i18n("Close Document"), KStandardGuiItem::save(), KStandardGuiItem::discard());

        switch (res) {
        case KMessageBox::PrimaryAction: // Save
            saveFile();
            return !isModified();          // Only allow closing if file was really saved
        case KMessageBox::SecondaryAction: // Discard
            return true;
        default: // Cancel
            return false;
        }
    } else {
        return true;
    }
}

bool Part::closeUrl(bool promptToSave)
{
    if (promptToSave && !queryClose()) {
        return false;
    }

    if (m_swapInsteadOfOpening) {
        // If we're swapping the backing file, we don't want to close the
        // current one when openUrl() calls us internally
        return true; // pretend it worked
    }

    redbeamDisarmAutosave(QStringLiteral("close"));

    // A text-index job left "running" after its document closes would keep
    // the title-bar status chip stuck on "Indexing N%" forever.
    if (m_redbeamTextIndexTimer) {
        m_redbeamTextIndexTimer->stop();
    }
    m_redbeamTextIndexQueue.clear();
    if (m_redbeamProjectSession && !m_redbeamTextIndexJobId.isEmpty()) {
        m_redbeamProjectSession->jobs()->update(m_redbeamTextIndexJobId,
                                                QStringLiteral("cancelled"),
                                                0.0,
                                                {{QStringLiteral("reason"), QStringLiteral("document-closed")}});
        m_redbeamTextIndexJobId.clear();
        m_redbeamTextIndexTotal = 0;
    }

    m_document->setHistoryClean(true);

    if (!m_temporaryLocalFile.isNull() && m_temporaryLocalFile != localFilePath()) {
        QFile::remove(m_temporaryLocalFile);
        m_temporaryLocalFile.clear();
    }

    slotHidePresentation();
    Q_EMIT enableCloseAction(false);
    m_find->setEnabled(false);
    m_findNext->setEnabled(false);
    m_findPrev->setEnabled(false);
    if (m_save) {
        m_save->setEnabled(false);
    }
    if (m_saveAs) {
        m_saveAs->setEnabled(false);
    }
    m_printPreview->setEnabled(false);
    m_showProperties->setEnabled(false);
    if (m_showEmbeddedFiles) {
        m_showEmbeddedFiles->setEnabled(false);
    }
    if (m_exportAs) {
        m_exportAs->setEnabled(false);
    }
    if (m_redbeamTakeoffExport) {
        m_redbeamTakeoffExport->setEnabled(false);
    }
    if (m_exportAsText) {
        m_exportAsText->setEnabled(false);
    }
    m_exportFormats.clear();
    if (m_exportAs) {
        QMenu *menu = m_exportAs->menu();
        QList<QAction *> acts = menu->actions();
        int num = acts.count();
        for (int i = 1; i < num; ++i) {
            menu->removeAction(acts.at(i));
            delete acts.at(i);
        }
    }
#if HAVE_PURPOSE
    if (m_share) {
        m_share->setEnabled(false);
        m_shareMenu->clear();
    }
#endif
    if (m_showPresentation) {
        m_showPresentation->setEnabled(false);
    }
    Q_EMIT setWindowCaption(QLatin1String(""));
    Q_EMIT enablePrintAction(false);
    m_realUrl = QUrl();
    if (url().isLocalFile()) {
        unsetFileToWatch();
    }
    m_fileWasRemoved = false;
    if (m_generatorGuiClient) {
        factory()->removeClient(m_generatorGuiClient);
    }
    m_generatorGuiClient = nullptr;
    m_document->closeDocument();
    m_fileLastModified = QDateTime();
    updateViewActions();
    delete m_tempfile;
    m_tempfile = nullptr;
    if (widget()) {
        m_searchWidget->clearText();
        m_migrationMessage->setVisible(false);
        m_topMessage->setVisible(false);
        m_formsMessage->setVisible(false);
        m_signatureMessage->setVisible(false);
    }
#ifdef OKULAR_KEEP_FILE_OPEN
    m_keeper->close();
#endif
    bool r = KParts::ReadWritePart::closeUrl();
    setUrl(QUrl());

    return r;
}

bool Part::closeUrl()
{
    return closeUrl(true);
}

void Part::guiActivateEvent(KParts::GUIActivateEvent *event)
{
    updateViewActions();

    KParts::ReadWritePart::guiActivateEvent(event);

    setWindowTitleFromDocument();

    if (event->activated()) {
        m_pageView->setupActionsPostGUIActivated();
        rebuildBookmarkMenu();
        if (m_redbeamAutomationBridge) {
            m_redbeamAutomationBridge->refreshDiscovery();
        }
    }
}

void Part::close()
{
    if (m_embedMode == NativeShellMode) {
        closeUrl();
    } else {
        KMessageBox::information(widget(), i18n("This link points to a close document action that does not work when using the embedded viewer."), QString(), QStringLiteral("warnNoCloseIfNotInOkular"));
    }
}

void Part::cannotQuit()
{
    KMessageBox::information(widget(), i18n("This link points to a quit application action that does not work when using the embedded viewer."), QString(), QStringLiteral("warnNoQuitIfNotInOkular"));
}

void Part::slotShowLeftPanel()
{
    bool showLeft = m_showLeftPanel->isChecked();
    Okular::Settings::setShowLeftPanel(showLeft);
    Okular::Settings::self()->save();
    // show/hide left panel
    m_sidebar->setSidebarVisibility(showLeft);
}

void Part::slotShowBottomBar()
{
    const bool showBottom = m_showBottomBar->isChecked();
    Okular::Settings::setShowBottomBar(showBottom);
    Okular::Settings::self()->save();
    // show/hide bottom bar
    m_bottomBar->setVisible(showBottom);
}

void Part::slotFileDirty(const QString &path)
{
    // The beauty of this is that each start cancels the previous one.
    // This means that timeout() is only fired when there have
    // no changes to the file for the last 750 millisecs.
    // This ensures that we don't update on every other byte that gets
    // written to the file.
    if (path == localFilePath()) {
        // Only start watching the file in case if it wasn't removed
        if (QFile::exists(localFilePath())) {
            if (m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic
                && QFileInfo(localFilePath()).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0
                && RedbeamSettingsService::instance()->value(QStringLiteral("files.changedPdfReview")).toBool()) {
                if (m_redbeamExternalChangeReviewPending) return;
                m_redbeamExternalChangeReviewPending = true;
                QTimer::singleShot(0, this, [this] {
                    const int result = KMessageBox::questionTwoActions(
                        widget(),
                        i18n("The project PDF changed outside REDBEAM. Review the source change before replacing the open drawing."),
                        i18n("Project PDF changed"),
                        KGuiItem(i18n("Review and reload"), QStringLiteral("view-refresh")),
                        KGuiItem(i18n("Keep current view"), QStringLiteral("dialog-cancel")));
                    m_redbeamExternalChangeReviewPending = false;
                    if (result == KMessageBox::PrimaryAction) m_dirtyHandler->start(0);
                });
                return;
            }
            m_dirtyHandler->start(750);
        } else {
            m_fileWasRemoved = true;
        }
    } else {
        const QFileInfo fi(localFilePath());
        if (fi.absolutePath() == path) {
            // Our parent has been dirtified
            if (!QFile::exists(localFilePath())) {
                m_fileWasRemoved = true;
            } else if (m_fileWasRemoved && QFile::exists(localFilePath())) {
                // we need to watch the new file
                unsetFileToWatch();
                setFileToWatch(localFilePath());
                m_dirtyHandler->start(750);
            }
        } else if (fi.isSymLink() && fi.symLinkTarget() == path) {
            if (QFile::exists(fi.symLinkTarget())) {
                m_dirtyHandler->start(750);
            } else {
                m_fileWasRemoved = true;
            }
        }
    }
}

// Attempt to reload the document, one or more times, optionally from a different URL
bool Part::slotAttemptReload(bool oneShot, const QUrl &newUrl)
{
    // Skip reload when another reload is already in progress
    if (m_isReloading) {
        return false;
    }
    QScopedValueRollback<bool> rollback(m_isReloading, true);

    bool tocReloadPrepared = false;

    // do the following the first time the file is reloaded
    if (m_viewportDirty.pageNumber == -1) {
        // store the url of the current document
        m_oldUrl = newUrl.isEmpty() ? url() : newUrl;

        // store the current viewport
        m_viewportDirty = m_document->viewport();

        // store the current toolbox pane
        m_dirtyToolboxItem = m_sidebar->currentItem();
        m_wasSidebarVisible = m_sidebar->isSidebarVisible();

        // store if presentation view was open
        m_wasPresentationOpen = (m_presentationWidget != nullptr);

        // preserves the toc state after reload
        m_toc->prepareForReload();
        tocReloadPrepared = true;

        // store the page rotation
        m_dirtyPageRotation = m_document->rotation();

        // inform the user about the operation in progress
        // TODO: Remove this line and integrate reload info in queryClose
        m_pageView->displayMessage(i18n("Reloading the document…"));
    }

    // close and (try to) reopen the document
    if (!closeUrl()) {
        m_viewportDirty.pageNumber = -1;

        if (tocReloadPrepared) {
            m_toc->rollbackReload();
        }
        return false;
    }

    if (tocReloadPrepared) {
        m_toc->finishReload();
    }

    // inform the user about the operation in progress
    m_pageView->displayMessage(i18n("Reloading the document…"));

    bool reloadSucceeded = false;

    if (KParts::ReadWritePart::openUrl(m_oldUrl)) {
        // on successful opening, restore the previous viewport
        if (m_viewportDirty.pageNumber >= (int)m_document->pages()) {
            m_viewportDirty.pageNumber = (int)m_document->pages() - 1;
        }
        m_document->setViewport(m_viewportDirty);
        m_oldUrl = QUrl();
        m_viewportDirty.pageNumber = -1;
        m_document->setRotation(m_dirtyPageRotation);
        if (m_sidebar->currentItem() != m_dirtyToolboxItem) {
            m_sidebar->setCurrentItem(m_dirtyToolboxItem);
        }
        if (m_sidebar->isSidebarVisible() != m_wasSidebarVisible) {
            m_sidebar->setSidebarVisibility(m_wasSidebarVisible);
        }
        if (m_wasPresentationOpen) {
            slotShowPresentation();
        }
        Q_EMIT enablePrintAction(true && m_document->printingSupport() != Okular::Document::NoPrinting);

        reloadSucceeded = true;
    } else if (!oneShot) {
        // start watching the file again (since we dropped it on close)
        setFileToWatch(localFilePath());
        m_dirtyHandler->start(750);
    }

    return reloadSucceeded;
}

void Part::updateViewActions()
{
    bool opened = m_document->pages() > 0;
    if (opened) {
        m_gotoPage->setEnabled(m_document->pages() > 1);

        // Check if you are at the beginning or not
        if (m_document->currentPage() != 0) {
            m_beginningOfDocument->setEnabled(true);
            m_prevPage->setEnabled(true);
        } else {
            if (m_pageView->verticalScrollBar()->value() != 0) {
                // The page isn't at the very beginning
                m_beginningOfDocument->setEnabled(true);
            } else {
                // The page is at the very beginning of the document
                m_beginningOfDocument->setEnabled(false);
            }
            // The document is at the first page, you can go to a page before
            m_prevPage->setEnabled(false);
        }

        if (m_document->pages() == m_document->currentPage() + 1) {
            // If you are at the end, disable go to next page
            m_nextPage->setEnabled(false);
            if (m_pageView->verticalScrollBar()->value() == m_pageView->verticalScrollBar()->maximum()) {
                // If you are the end of the page of the last document, you can't go to the last page
                m_endOfDocument->setEnabled(false);
            } else {
                // Otherwise you can move to the endif
                m_endOfDocument->setEnabled(true);
            }
        } else {
            // If you are not at the end, enable go to next page
            m_nextPage->setEnabled(true);
            m_endOfDocument->setEnabled(true);
        }

        if (m_historyBack) {
            m_historyBack->setEnabled(!m_document->historyAtBegin());
        }
        if (m_historyNext) {
            m_historyNext->setEnabled(!m_document->historyAtEnd());
        }
        m_reload->setEnabled(true);
        if (m_copy) {
            m_copy->setEnabled(true);
        }
        if (m_copyWithoutLineBreaks) {
            m_copyWithoutLineBreaks->setEnabled(true);
        }
        if (m_selectAll) {
            m_selectAll->setEnabled(true);
        }
        if (m_selectCurrentPage) {
            m_selectCurrentPage->setEnabled(true);
        }
    } else {
        m_gotoPage->setEnabled(false);
        m_beginningOfDocument->setEnabled(false);
        m_endOfDocument->setEnabled(false);
        m_prevPage->setEnabled(false);
        m_nextPage->setEnabled(false);
        if (m_historyBack) {
            m_historyBack->setEnabled(false);
        }
        if (m_historyNext) {
            m_historyNext->setEnabled(false);
        }
        m_reload->setEnabled(false);
        if (m_copy) {
            m_copy->setEnabled(false);
        }
        if (m_copyWithoutLineBreaks) {
            m_copyWithoutLineBreaks->setEnabled(false);
        }
        if (m_selectAll) {
            m_selectAll->setEnabled(false);
        }
        if (m_selectCurrentPage) {
            m_selectCurrentPage->setEnabled(false);
        }
    }

    if (factory()) {
        QWidget *menu = factory()->container(QStringLiteral("menu_okular_part_viewer"), this);
        if (menu) {
            menu->setEnabled(opened);
        }

        menu = factory()->container(QStringLiteral("view_orientation"), this);
        if (menu) {
            menu->setEnabled(opened);
        }
    }
    Q_EMIT viewerMenuStateChange(opened);

    updateBookmarksActions();
}

void Part::updateBookmarksActions()
{
    bool opened = m_document->pages() > 0;
    if (opened) {
        m_addBookmark->setEnabled(true);
        if (m_document->bookmarkManager()->isBookmarked(m_document->viewport())) {
            m_addBookmark->setText(i18n("Remove Bookmark"));
            m_addBookmark->setIcon(QIcon::fromTheme(QStringLiteral("bookmark-remove"), QIcon::fromTheme(QStringLiteral("edit-delete-bookmark"))));
            m_renameBookmark->setEnabled(true);
        } else {
            m_addBookmark->setText(m_addBookmarkText);
            m_addBookmark->setIcon(m_addBookmarkIcon);
            m_renameBookmark->setEnabled(false);
        }
    } else {
        m_addBookmark->setEnabled(false);
        m_addBookmark->setText(m_addBookmarkText);
        m_addBookmark->setIcon(m_addBookmarkIcon);
        m_renameBookmark->setEnabled(false);
    }
}

void Part::enableTOC(bool enable)
{
    if (!enable) {
        m_tocEnabled = false;
        return;
    }

    m_tocEnabled = true;

    // If present, show the TOC when a document is opened
    if (m_redbeamOutlineTabs) m_redbeamOutlineTabs->setCurrentWidget(m_toc);
    if (m_redbeamOutlineContainer && m_sidebar->currentItem() != m_redbeamOutlineContainer) {
        m_sidebar->setCurrentItem(m_redbeamOutlineContainer);
    }
}

void Part::slotRebuildBookmarkMenu()
{
    rebuildBookmarkMenu();
}

void Part::enableLayers(bool enable)
{
    if (!enable) {
        return;
    }

    m_sidebar->addItem(m_layers, RedbeamIcons::icon(QStringLiteral("format-list-unordered")), i18n("Layers"));
}

void Part::enableSidebarSignaturesItem(bool enable)
{
    if (!enable) {
        return;
    }

    m_sidebar->addItem(m_signaturePanel, RedbeamIcons::icon(QStringLiteral("signature")), i18n("Signatures"));
}

void Part::slotShowCommandPalette()
{
    if (m_commandPalettePopup && m_commandPalettePopup->isVisible()) {
        m_commandPalettePopup->hide();
        return;
    }

    const QList<QAction *> actions = actionCollection()->actions();

    // Page context section: the current sheet's scale commands, shown above the
    // regular command list under a "PAGE · <sheet label>" header.
    QList<CommandPaletteEntry> pageEntries;
    const bool hasPageContext = m_document && m_document->isOpened() && m_document->pages() > 0;
    if (hasPageContext) {
        const int pageNumber = static_cast<int>(m_document->currentPage());
        const QString pageLabel = redbeamPartPageDisplayLabel(m_document, pageNumber);
        const QString pageSection = i18nc("@title:group command palette page context header", "PAGE · %1", pageLabel.toUpper());
        const QString takeoffSection = i18nc("@title:group command palette", "Takeoff");

        auto appendPageEntry = [&pageEntries, &pageSection, &takeoffSection](QAction *action, const QString &labelOverride = QString()) {
            if (!action) {
                return;
            }
            const QString label = labelOverride.isEmpty() ? commandPaletteLabel(action) : labelOverride;
            const QString shortcut = commandPaletteShortcut(action);
            pageEntries.append({action,
                                label,
                                shortcut,
                                QStringList{label, shortcut, action->toolTip(), action->whatsThis(), action->statusTip(), pageSection}.join(QLatin1Char(' ')).toLower(),
                                pageSection,
                                commandPaletteIcon(action, takeoffSection)});
        };

        appendPageEntry(actionCollection()->action(QStringLiteral("redbeam_manual_calibration")), i18nc("@item:inlist command palette", "Set scale for this page…"));

        // One "Set Scale…" entry that drills into the preset list on Enter;
        // the presets stay reachable from root search as "Set Scale › …".
        CommandPaletteEntry scaleGroup;
        scaleGroup.label = i18nc("@item:inlist command palette", "Set Scale…");
        scaleGroup.section = pageSection;
        scaleGroup.icon = RedbeamIcons::icon(QStringLiteral("ruler"));
        scaleGroup.toolTip = i18n("Apply a drawing scale preset to the current page.");
        QStringList scaleGroupKeywords{QStringLiteral("set scale preset drawing")};
        const QString presetSection = i18nc("@title:group command palette", "Scale Presets");
        for (QAction *action : actions) {
            if (!action || !action->property("redbeamScalePresetAction").toBool()) {
                continue;
            }
            CommandPaletteEntry presetEntry;
            presetEntry.action = action;
            QString presetLabel = commandPaletteLabel(action);
            const int prefixSplit = presetLabel.indexOf(QLatin1String(": "));
            if (prefixSplit >= 0) {
                presetLabel = presetLabel.mid(prefixSplit + 2);
            }
            presetEntry.label = presetLabel;
            presetEntry.shortcut = commandPaletteShortcut(action);
            presetEntry.section = presetSection;
            presetEntry.icon = commandPaletteIcon(action, takeoffSection);
            presetEntry.keywords = QStringList{presetLabel, QStringLiteral("scale preset")}.join(QLatin1Char(' ')).toLower();
            scaleGroup.children.append(presetEntry);
            scaleGroupKeywords.append(presetLabel);
        }
        scaleGroup.keywords = scaleGroupKeywords.join(QLatin1Char(' ')).toLower();
        if (!scaleGroup.children.isEmpty()) {
            pageEntries.append(scaleGroup);
        }

        int copySourcePage = -1;
        for (int candidate = pageNumber - 1; candidate >= 0; --candidate) {
            if (redbeamEffectiveCalibrationForPage(candidate) > 0.0) {
                copySourcePage = candidate;
                break;
            }
        }
        if (copySourcePage >= 0) {
            if (!m_redbeamCopyScaleAction) {
                m_redbeamCopyScaleAction = new QAction(this);
                m_redbeamCopyScaleAction->setObjectName(QStringLiteral("redbeam_copy_scale_from_page"));
                m_redbeamCopyScaleAction->setIcon(RedbeamIcons::icon(QStringLiteral("ruler")));
                connect(m_redbeamCopyScaleAction, &QAction::triggered, this, [this]() {
                    if (!m_document || m_document->pages() == 0 || !m_redbeamCopyScaleAction) {
                        return;
                    }
                    bool sourceOk = false;
                    const int sourcePage = m_redbeamCopyScaleAction->property("redbeamCopyScaleSourcePage").toInt(&sourceOk);
                    const int targetPage = static_cast<int>(m_document->currentPage());
                    if (!sourceOk || sourcePage < 0 || sourcePage >= static_cast<int>(m_document->pages()) || sourcePage == targetPage) {
                        return;
                    }
                    const double calibration = redbeamEffectiveCalibrationForPage(sourcePage);
                    if (calibration <= 0.0) {
                        return;
                    }
                    const QString documentPath = realUrl().toDisplayString(QUrl::PreferLocalFile);
                    redbeamApplyCalibrationToPage(targetPage, calibration, redbeamPageCalibrationPresetFeetPerDrawingInch(documentPath, sourcePage), QStringLiteral("scale-copy"));
                    if (m_redbeamScopePanel) {
                        m_redbeamScopePanel->refreshScopeViews();
                    }
                    updateRedbeamScalePresetCombo();
                    redbeamPartUiLog(QStringLiteral("scale-copy sourcePage=%1 targetPage=%2 feetPerPdfPoint=%3 doc=%4").arg(sourcePage).arg(targetPage).arg(calibration, 0, 'g', 16).arg(documentPath));
                    displayInfoMessage(i18n("Copied the scale from %1 to %2.", redbeamPartPageDisplayLabel(m_document, sourcePage), redbeamPartPageDisplayLabel(m_document, targetPage)), KMessageWidget::Information, 3500);
                });
            }
            m_redbeamCopyScaleAction->setProperty("redbeamCopyScaleSourcePage", copySourcePage);
            m_redbeamCopyScaleAction->setText(i18nc("@item:inlist command palette", "Copy scale from %1", redbeamPartPageDisplayLabel(m_document, copySourcePage)));
            m_redbeamCopyScaleAction->setToolTip(i18n("Apply the scale calibration of the nearest earlier calibrated sheet to the current page."));
            appendPageEntry(m_redbeamCopyScaleAction);
        }
    }

    QList<CommandPaletteEntry> entries;
    entries.reserve(actions.size());

    for (QAction *action : actions) {
        if (!isCommandPaletteAction(action) || action == m_commandPalette) {
            continue;
        }
        // Scale presets only ever appear behind the "Set Scale…" drill-down;
        // the page context section already lists the other per-page commands.
        if (action->property("redbeamScalePresetAction").toBool() || (hasPageContext && action->objectName() == QLatin1String("redbeam_manual_calibration"))) {
            continue;
        }

        const QString label = commandPaletteLabel(action);
        const QString shortcut = commandPaletteShortcut(action);
        const QString section = commandPaletteSection(action);
        entries.append({action,
                        label,
                        shortcut,
                        QStringList{label, shortcut, action->toolTip(), action->whatsThis(), action->statusTip(), section}.join(QLatin1Char(' ')).toLower(),
                        section,
                        commandPaletteIcon(action, section)});
    }

    std::sort(entries.begin(), entries.end(), [](const CommandPaletteEntry &lhs, const CommandPaletteEntry &rhs) {
        const int lhsRank = commandPaletteSectionRank(lhs.section);
        const int rhsRank = commandPaletteSectionRank(rhs.section);
        if (lhsRank != rhsRank) {
            return lhsRank < rhsRank;
        }
        return QString::localeAwareCompare(lhs.label, rhs.label) < 0;
    });

    // Collapse the regular list under a single "DOCUMENT" divider; the original
    // category keeps ordering (sorted above) and stays searchable via keywords.
    const QString documentSection = i18nc("@title:group command palette", "DOCUMENT");
    for (CommandPaletteEntry &entry : entries) {
        entry.section = documentSection;
    }

    // Every application setting is reachable behind one drill-down entry:
    // booleans toggle in place, choices drill one level deeper, and value or
    // action settings jump to their row in the settings page. Root search
    // descends into the group, so "smooth" still finds Smooth Scrolling.
    CommandPaletteEntry settingsGroup;
    settingsGroup.label = i18nc("@item:inlist command palette", "Change Setting…");
    settingsGroup.section = i18nc("@title:group command palette", "Settings");
    settingsGroup.icon = RedbeamIcons::icon(QStringLiteral("settings"));
    settingsGroup.toolTip = i18n("Browse and change any application setting.");
    if (RedbeamSettingsService *settingsService = RedbeamSettingsService::instance()) {
        QHash<QString, QString> categoryTitles;
        const QList<RedbeamSettingsCategory> serviceCategories = settingsService->categories();
        for (const RedbeamSettingsCategory &category : serviceCategories) {
            categoryTitles.insert(category.id, category.title);
        }
        QStringList groupKeywords{QStringLiteral("settings preferences options configure change setting")};
        const QList<RedbeamSettingDescriptor> serviceDescriptors = settingsService->descriptors();
        for (const RedbeamSettingDescriptor &descriptor : serviceDescriptors) {
            const QString categoryTitle = categoryTitles.value(descriptor.categoryId, descriptor.categoryId);
            const QString settingId = descriptor.id;
            const QString categoryId = descriptor.categoryId;
            const QString settingTitle = descriptor.title;
            CommandPaletteEntry settingEntry;
            settingEntry.section = categoryTitle;
            settingEntry.icon = RedbeamIcons::icon(QStringLiteral("settings"));
            settingEntry.toolTip = descriptor.description;
            QStringList keywords{settingTitle, categoryTitle, settingId};
            keywords += descriptor.searchAliases;

            switch (descriptor.type) {
            case RedbeamSettingType::Boolean: {
                const bool currentValue = settingsService->value(settingId).toBool();
                settingEntry.label = i18nc("@item:inlist command palette; %1 setting, %2 current state", "%1 — %2", settingTitle, currentValue ? i18n("On") : i18n("Off"));
                keywords << QStringLiteral("toggle") << QStringLiteral("on") << QStringLiteral("off");
                settingEntry.invoke = [this, settingId, settingTitle, currentValue]() {
                    QString error;
                    if (RedbeamSettingsService::instance()->setValue(settingId, !currentValue, &error)) {
                        displayInfoMessage(i18n("%1 is now %2.", settingTitle, !currentValue ? i18n("on") : i18n("off")), KMessageWidget::Information, 2500);
                    } else if (!error.isEmpty()) {
                        displayInfoMessage(error, KMessageWidget::Error, 3500);
                    }
                };
                break;
            }
            case RedbeamSettingType::Choice: {
                const QString currentValue = settingsService->value(settingId).toString();
                QString currentLabel;
                for (const RedbeamSettingChoice &choice : descriptor.choices) {
                    if (choice.value == currentValue) {
                        currentLabel = choice.label;
                    }
                }
                settingEntry.label = currentLabel.isEmpty() ? settingTitle : i18nc("@item:inlist command palette; %1 setting, %2 current choice", "%1 — %2", settingTitle, currentLabel);
                for (const RedbeamSettingChoice &choice : descriptor.choices) {
                    CommandPaletteEntry choiceEntry;
                    choiceEntry.label = choice.value == currentValue ? i18nc("@item:inlist command palette current choice", "%1 ✓", choice.label) : choice.label;
                    choiceEntry.section = settingTitle;
                    choiceEntry.icon = settingEntry.icon;
                    choiceEntry.keywords = QStringList{choice.label, settingTitle}.join(QLatin1Char(' ')).toLower();
                    const QString choiceValue = choice.value;
                    const QString choiceLabel = choice.label;
                    choiceEntry.invoke = [this, settingId, settingTitle, choiceValue, choiceLabel]() {
                        QString error;
                        if (RedbeamSettingsService::instance()->setValue(settingId, choiceValue, &error)) {
                            displayInfoMessage(i18n("%1 set to %2.", settingTitle, choiceLabel), KMessageWidget::Information, 2500);
                        } else if (!error.isEmpty()) {
                            displayInfoMessage(error, KMessageWidget::Error, 3500);
                        }
                    };
                    settingEntry.children.append(choiceEntry);
                    keywords << choice.label;
                }
                break;
            }
            default:
                settingEntry.label = settingTitle + QStringLiteral("…");
                settingEntry.invoke = [this, categoryId, settingId]() {
                    openRedbeamSettingsRoute(categoryId, settingId);
                };
                break;
            }

            settingEntry.keywords = keywords.join(QLatin1Char(' ')).toLower();
            settingsGroup.children.append(settingEntry);
            groupKeywords << settingTitle;
            groupKeywords += descriptor.searchAliases;
        }
        settingsGroup.keywords = groupKeywords.join(QLatin1Char(' ')).toLower();
    }

    QList<CommandPaletteEntry> allEntries = std::move(pageEntries);
    if (!settingsGroup.children.isEmpty()) {
        allEntries.append(settingsGroup);
    }
    allEntries += entries;

    QWidget *anchor = widget() ? widget()->window() : nullptr;
    if (!anchor) {
        return;
    }

    auto *popup = static_cast<CommandPalettePopup *>(m_commandPalettePopup.data());
    if (!popup) {
        popup = new CommandPalettePopup(anchor);
        m_commandPalettePopup = popup;
    }
    popup->setEntries(std::move(allEntries));
    popup->showCentered(anchor);
}

void Part::slotShowFindBar()
{
    m_findBar->show();
    m_findBar->focusAndSetCursor();
    m_closeFindBar->setEnabled(true);
}

void Part::slotHideFindBar()
{
    if (m_findBar->maybeHide()) {
        m_pageView->setFocus();
        m_closeFindBar->setEnabled(false);
    }
}

// BEGIN go to page dialog
class GotoPageDialog : public QDialog
{
    Q_OBJECT

public:
    GotoPageDialog(QWidget *p, int current, int max)
        : QDialog(p)
    {
        setWindowTitle(i18n("Go to Page"));
        buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

        QVBoxLayout *topLayout = new QVBoxLayout(this);
        topLayout->setContentsMargins(6, 6, 6, 6);
        QHBoxLayout *midLayout = new QHBoxLayout();
        spinbox = new QSpinBox(this);
        spinbox->setRange(1, max);
        spinbox->setValue(current);
        spinbox->setFocus();

        slider = new QSlider(Qt::Horizontal, this);
        slider->setRange(1, max);
        slider->setValue(current);
        slider->setSingleStep(1);
        slider->setTickPosition(QSlider::TicksBelow);
        slider->setTickInterval(max / 10);

        connect(slider, &QSlider::valueChanged, spinbox, &QSpinBox::setValue);
        connect(spinbox, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), slider, &QSlider::setValue);

        QLabel *label = new QLabel(i18n("&Page:"), this);
        label->setBuddy(spinbox);
        topLayout->addWidget(label);
        topLayout->addLayout(midLayout);
        midLayout->addWidget(slider);
        midLayout->addWidget(spinbox);

        // A little bit extra space
        topLayout->addStretch(10);
        topLayout->addWidget(buttonBox);
        spinbox->setFocus();
    }

    int getPage() const
    {
        return spinbox->value();
    }

protected:
    QSpinBox *spinbox;
    QSlider *slider;
    QDialogButtonBox *buttonBox;
};
// END go to page dialog

void Part::slotGoToPage()
{
    GotoPageDialog pageDialog(m_pageView, m_document->currentPage() + 1, m_document->pages());
    if (pageDialog.exec() == QDialog::Accepted) {
        m_document->setViewportPage(pageDialog.getPage() - 1, nullptr, true);
    }
}

void Part::slotPreviousPage()
{
    if (m_document->isOpened() && !(m_document->currentPage() < 1)) {
        m_document->setViewportPage(m_document->currentPage() - 1, nullptr, true);
    }
}

void Part::slotNextPage()
{
    if (m_document->isOpened() && m_document->currentPage() < (m_document->pages() - 1)) {
        m_document->setViewportPage(m_document->currentPage() + 1, nullptr, true);
    }
}

void Part::slotGotoFirst()
{
    if (m_document->isOpened()) {
        m_document->setViewportPage(0, nullptr, true);
        m_beginningOfDocument->setEnabled(false);
    }
}

void Part::slotGotoLast()
{
    if (m_document->isOpened()) {
        DocumentViewport endPage(m_document->pages() - 1);
        endPage.rePos.enabled = true;
        endPage.rePos.normalizedX = 0;
        endPage.rePos.normalizedY = 1;
        endPage.rePos.pos = Okular::DocumentViewport::TopLeft;
        m_document->setViewport(endPage, nullptr, true);
        m_endOfDocument->setEnabled(false);
    }
}

void Part::slotHistoryBack()
{
    m_document->setPrevViewport();
}

void Part::slotHistoryNext()
{
    m_document->setNextViewport();
}

void Part::slotAddBookmark()
{
    DocumentViewport vp = m_document->viewport();
    if (m_document->bookmarkManager()->isBookmarked(vp)) {
        m_document->bookmarkManager()->removeBookmark(vp);
    } else {
        m_document->bookmarkManager()->addBookmark(vp);
    }
}

void Part::slotRenameBookmark(const DocumentViewport &viewport)
{
    Q_ASSERT(m_document->bookmarkManager()->isBookmarked(viewport));
    if (m_document->bookmarkManager()->isBookmarked(viewport)) {
        KBookmark bookmark = m_document->bookmarkManager()->bookmark(viewport);
        const QString newName = QInputDialog::getText(widget(), i18n("Rename Bookmark"), i18n("Enter the new name of the bookmark:"), QLineEdit::Normal, bookmark.fullText());
        if (!newName.isEmpty()) {
            m_document->bookmarkManager()->renameBookmark(&bookmark, newName);
        }
    }
}

void Part::slotRenameBookmarkFromMenu()
{
    QAction *action = dynamic_cast<QAction *>(sender());
    Q_ASSERT(action);
    if (action) {
        DocumentViewport vp(action->data().toString());
        slotRenameBookmark(vp);
    }
}

void Part::slotRemoveBookmarkFromMenu()
{
    QAction *action = dynamic_cast<QAction *>(sender());
    Q_ASSERT(action);
    if (action) {
        DocumentViewport vp(action->data().toString());
        slotRemoveBookmark(vp);
    }
}

void Part::slotRemoveBookmark(const DocumentViewport &viewport)
{
    Q_ASSERT(m_document->bookmarkManager()->isBookmarked(viewport));
    if (m_document->bookmarkManager()->isBookmarked(viewport)) {
        m_document->bookmarkManager()->removeBookmark(viewport);
    }
}

void Part::slotRenameCurrentViewportBookmark()
{
    slotRenameBookmark(m_document->viewport());
}

bool Part::aboutToShowContextMenu(QMenu * /*menu*/, QAction *action, QMenu *contextMenu)
{
    KBookmarkAction *ba = dynamic_cast<KBookmarkAction *>(action);
    if (ba != nullptr) {
        QAction *separatorAction = contextMenu->addSeparator();
        separatorAction->setObjectName(QStringLiteral("OkularPrivateRenameBookmarkActions"));
        QAction *renameAction = contextMenu->addAction(QIcon::fromTheme(QStringLiteral("edit-rename")), i18n("Rename this Bookmark"), this, &Part::slotRenameBookmarkFromMenu);
        renameAction->setData(ba->property("htmlRef").toString());
        renameAction->setObjectName(QStringLiteral("OkularPrivateRenameBookmarkActions"));
        QAction *deleteAction = contextMenu->addAction(QIcon::fromTheme(QStringLiteral("bookmark-remove"), QIcon::fromTheme(QStringLiteral("edit-delete-bookmark"))), i18n("Remove this Bookmark"), this, &Part::slotRemoveBookmarkFromMenu);
        deleteAction->setData(ba->property("htmlRef").toString());
        deleteAction->setObjectName(QStringLiteral("OkularPrivateRenameBookmarkActions"));
    }
    return ba;
}

void Part::slotPreviousBookmark()
{
    const KBookmark bookmark = m_document->bookmarkManager()->previousBookmark(m_document->viewport());

    if (!bookmark.isNull()) {
        DocumentViewport vp(bookmark.url().fragment(QUrl::FullyDecoded));
        m_document->setViewport(vp, nullptr, true);
    }
}

void Part::slotNextBookmark()
{
    const KBookmark bookmark = m_document->bookmarkManager()->nextBookmark(m_document->viewport());

    if (!bookmark.isNull()) {
        DocumentViewport vp(bookmark.url().fragment(QUrl::FullyDecoded));
        m_document->setViewport(vp, nullptr, true);
    }
}

void Part::slotFind()
{
    // when in presentation mode, there's already a search bar, taking care of
    // the 'find' requests
    if (m_presentationWidget != nullptr) {
        m_presentationWidget->slotFind();
    } else {
        slotShowFindBar();
    }
}

void Part::slotFindNext()
{
    if (m_findBar->isHidden()) {
        slotShowFindBar();
    } else {
        m_findBar->findNext();
    }
}

void Part::slotFindPrev()
{
    if (m_findBar->isHidden()) {
        slotShowFindBar();
    } else {
        m_findBar->findPrev();
    }
}

void Part::redbeamBeginDocumentContextHydration(const QString &documentPath, const QString &reason)
{
    ++m_redbeamDocumentContextLoadGeneration;
    m_redbeamExpectedDocumentContextPath = documentPath;
    m_redbeamHydratedDocumentContextPath.clear();
    m_redbeamHydratedDocumentContextLoadGeneration = 0;
    m_redbeamDocumentContextPending = true;
    redbeamDisarmAutosave(QStringLiteral("document-context-%1").arg(reason));
    if (m_redbeamScopePanel) {
        m_redbeamScopePanel->beginDocumentContextHydration(documentPath, reason);
    }
    redbeamPartUiLog(QStringLiteral("document-context-begin gen=%1 reason=%2 doc=%3").arg(m_redbeamDocumentContextLoadGeneration).arg(reason, documentPath));
}

void Part::redbeamCompleteDocumentContextHydration(const QString &documentPath, int panelGeneration)
{
    if (documentPath.isEmpty() || documentPath != realUrl().toDisplayString(QUrl::PreferLocalFile)) {
        return;
    }
    const bool panelRestoreComplete = m_redbeamScopePanel && m_redbeamScopePanel->hasCompletedDocumentContextRestore(documentPath, panelGeneration);
    if (!panelRestoreComplete) {
        redbeamPartUiLog(QStringLiteral("document-context-complete-ignored loadGen=%1 panelGen=%2 panelCompletedGen=%3 restoreComplete=false doc=%4")
                             .arg(m_redbeamDocumentContextLoadGeneration)
                             .arg(panelGeneration)
                             .arg(m_redbeamScopePanel ? m_redbeamScopePanel->documentContextRestoreCompletedGeneration() : 0)
                             .arg(documentPath));
        return;
    }
    m_redbeamHydratedDocumentContextPath = documentPath;
    m_redbeamHydratedDocumentContextLoadGeneration = m_redbeamDocumentContextLoadGeneration;
    m_redbeamDocumentContextPending = false;
    redbeamPartUiLog(QStringLiteral("document-context-complete loadGen=%1 panelGen=%2 panelCompletedGen=%3 restoreComplete=true doc=%4")
                         .arg(m_redbeamHydratedDocumentContextLoadGeneration)
                         .arg(panelGeneration)
                         .arg(m_redbeamScopePanel ? m_redbeamScopePanel->documentContextRestoreCompletedGeneration() : 0)
                         .arg(documentPath));
}

QString Part::redbeamDocumentContextGateReason(const QString &documentPath) const
{
    if (documentPath.isEmpty()) {
        return QStringLiteral("document-path-empty");
    }
    if (m_redbeamExpectedDocumentContextPath != documentPath) {
        return QStringLiteral("redbeam-document-context-not-started");
    }
    if (m_redbeamDocumentContextPending) {
        if (m_redbeamScopePanel && m_redbeamScopePanel->documentContextHydrationPath() == documentPath) {
            return QStringLiteral("redbeam-restore-pending");
        }
        return QStringLiteral("redbeam-document-context-not-started");
    }
    if (m_redbeamHydratedDocumentContextPath != documentPath || m_redbeamHydratedDocumentContextLoadGeneration != m_redbeamDocumentContextLoadGeneration) {
        return QStringLiteral("redbeam-document-context-not-started");
    }
    return QString();
}

void Part::redbeamDisarmAutosave(const QString &reason)
{
    ++m_redbeamAutosaveArmGeneration;
    m_redbeamAutosaveArmed = false;
    m_redbeamLastAutosaveSuppressDiagnostic.clear();
    if (m_redbeamAutosaveTimer) {
        m_redbeamAutosaveTimer->stop();
    }
    redbeamPartSaveLog(QStringLiteral("autosave-disarm reason=%1").arg(reason));
}

void Part::redbeamArmAutosaveAfterStartupGrace(const QString &reason)
{
    const int generation = ++m_redbeamAutosaveArmGeneration;
    redbeamPartSaveLog(QStringLiteral("autosave-arm-pending reason=%1 delayMs=%2 target=%3").arg(reason).arg(RedbeamAutosaveStartupGraceMs).arg(url().toDisplayString(QUrl::PreferLocalFile)));
    QTimer::singleShot(RedbeamAutosaveStartupGraceMs, this, [this, generation, reason]() {
        if (generation != m_redbeamAutosaveArmGeneration) {
            return;
        }
        m_redbeamAutosaveArmed = true;
        m_redbeamLastAutosaveSuppressDiagnostic.clear();
        redbeamPartSaveLog(QStringLiteral("autosave-arm reason=%1 target=%2").arg(reason, url().toDisplayString(QUrl::PreferLocalFile)));
    });
}

QString Part::redbeamAutosaveSuppressionReason() const
{
    if (m_redbeamProjectSession && m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic) {
        return QStringLiteral("project-sidecar-authority");
    }
    if (m_redbeamAutosaveInProgress) {
        return QStringLiteral("in-progress");
    }
    if (m_isReloading || m_swapInsteadOfOpening) {
        return QStringLiteral("reload");
    }
    if (m_redbeamScopePanel) {
        const QString panelReason = m_redbeamScopePanel->autosaveSuppressionReason();
        if (!panelReason.isEmpty()) {
            return panelReason;
        }
    }
    if (!m_redbeamAutosaveArmed) {
        return QStringLiteral("startup-grace");
    }
    return QString();
}

void Part::redbeamLogAutosaveSuppressed(const QString &reason, const QString &trigger)
{
    const QString diagnostic = QStringLiteral("reason=%1 trigger=%2 target=%3").arg(reason, trigger, url().toDisplayString(QUrl::PreferLocalFile));
    if (diagnostic == m_redbeamLastAutosaveSuppressDiagnostic) {
        return;
    }
    m_redbeamLastAutosaveSuppressDiagnostic = diagnostic;
    redbeamPartSaveLog(QStringLiteral("autosave-suppress %1").arg(diagnostic));
}

bool Part::redbeamHasAutosaveContent() const
{
    if (m_redbeamScopeStore && !m_redbeamScopeStore->scopes().isEmpty()) {
        return true;
    }
    if (!m_document) {
        return false;
    }

    for (uint pageIndex = 0; pageIndex < m_document->pages(); ++pageIndex) {
        const Okular::Page *page = m_document->page(pageIndex);
        if (!page) {
            continue;
        }
        for (const Okular::Annotation *annotation : page->annotations()) {
            if (!annotation) {
                continue;
            }
            if (annotation->uniqueName().startsWith(QStringLiteral("redbeam-")) || annotation->contents().contains(QStringLiteral("Redbeam"), Qt::CaseInsensitive)) {
                return true;
            }
        }
    }

    return false;
}

bool Part::redbeamCanAutosaveCurrentDocument(QString *reason) const
{
    const auto reject = [reason](const QString &value) {
        if (reason) {
            *reason = value;
        }
        return false;
    };

    if (m_redbeamProjectSession && m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic) {
        return reject(QStringLiteral("project-sidecar-authority"));
    }
    if (m_redbeamAutosaveInProgress) {
        return reject(QStringLiteral("in-progress"));
    }
    if (!m_document) {
        return reject(QStringLiteral("no-document"));
    }
    if (!isModified()) {
        return reject(QStringLiteral("clean"));
    }
    if (m_embedMode == PrintPreviewMode) {
        return reject(QStringLiteral("print-preview"));
    }
    if (!url().isLocalFile()) {
        return reject(QStringLiteral("non-local-url"));
    }
    if (localFilePath().isEmpty()) {
        return reject(QStringLiteral("no-local-file"));
    }
    if (m_documentOpenWithPassword) {
        return reject(QStringLiteral("password-protected"));
    }
    if (!m_document->canSaveChanges()) {
        return reject(QStringLiteral("cannot-save-changes"));
    }
    if (!redbeamHasAutosaveContent()) {
        return reject(QStringLiteral("no-redbeam-content"));
    }

    const QSettings settings;
    if (!settings.value(QStringLiteral("Redbeam/autosaveCloudSynced"), false).toBool() && redbeamAutosavePathLooksCloudSynced(localFilePath())) {
        return reject(QStringLiteral("cloud-synced-target"));
    }

    const QUrl realSaveUrl = resolveSymlinksIfFileExists(url());
    if (!realSaveUrl.isLocalFile()) {
        return reject(QStringLiteral("non-local-target"));
    }

    const QFileInfo targetInfo(realSaveUrl.toLocalFile());
    if (!targetInfo.exists()) {
        return reject(QStringLiteral("target-missing"));
    }
    if (!targetInfo.isWritable()) {
        return reject(QStringLiteral("target-read-only"));
    }

    const QFileInfo backingInfo(localFilePath());
    if (backingInfo.exists() && m_fileLastModified.isValid() && m_fileLastModified != backingInfo.lastModified()) {
        return reject(QStringLiteral("external-modified"));
    }

    bool wontSaveForms = false;
    bool wontSaveAnnotations = false;
    checkNativeSaveDataLoss(&wontSaveForms, &wontSaveAnnotations);
    if (wontSaveForms || wontSaveAnnotations) {
        return reject(QStringLiteral("native-data-loss forms=%1 annotations=%2")
                          .arg(wontSaveForms ? QStringLiteral("true") : QStringLiteral("false"), wontSaveAnnotations ? QStringLiteral("true") : QStringLiteral("false")));
    }

    if (reason) {
        *reason = QString();
    }
    return true;
}

void Part::redbeamScheduleAutosave(const QString &reason)
{
    const QString suppressionReason = redbeamAutosaveSuppressionReason();
    if (!suppressionReason.isEmpty()) {
        redbeamLogAutosaveSuppressed(suppressionReason, reason);
        return;
    }

    QString skipReason;
    if (!redbeamCanAutosaveCurrentDocument(&skipReason)) {
        if (skipReason == QLatin1String("cloud-synced-target")) {
            redbeamLogAutosaveSuppressed(skipReason, reason);
        }
        if (m_redbeamAutosaveTimer && m_redbeamAutosaveTimer->isActive() && (skipReason == QLatin1String("clean") || skipReason == QLatin1String("external-modified") || skipReason == QLatin1String("target-read-only") || skipReason == QLatin1String("cloud-synced-target"))) {
            redbeamPartSaveLog(QStringLiteral("autosave-cancel reason=%1").arg(skipReason));
            m_redbeamAutosaveTimer->stop();
        }
        return;
    }

    if (!m_redbeamAutosaveTimer) {
        return;
    }

    redbeamPartSaveLog(QStringLiteral("autosave-schedule reason=%1 delayMs=%2 target=%3").arg(reason).arg(RedbeamAutosaveDelayMs).arg(url().toDisplayString(QUrl::PreferLocalFile)));
    m_redbeamAutosaveTimer->start(RedbeamAutosaveDelayMs);
}

void Part::redbeamRunAutosave()
{
    const QString suppressionReason = redbeamAutosaveSuppressionReason();
    if (!suppressionReason.isEmpty()) {
        redbeamLogAutosaveSuppressed(suppressionReason, QStringLiteral("timer"));
        return;
    }

    QString skipReason;
    if (!redbeamCanAutosaveCurrentDocument(&skipReason)) {
        redbeamPartSaveLog(QStringLiteral("autosave-skip reason=%1").arg(skipReason));
        return;
    }

    QScopedValueRollback<bool> autosaveGuard(m_redbeamAutosaveInProgress, true);
    const QString target = url().toDisplayString(QUrl::PreferLocalFile);
    redbeamPartSaveLog(QStringLiteral("autosave-start target=%1").arg(target));
    const bool ok = saveAs(url(), RedbeamAutosaveNoPrompt);
    redbeamPartSaveLog(QStringLiteral("autosave-%1 target=%2").arg(ok && !isModified() ? QStringLiteral("success") : QStringLiteral("failure"), target));
}

bool Part::saveFile()
{
    if (m_redbeamProjectSession && m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic) {
        return false;
    }
    if (!isModified()) {
        return true;
    } else {
        return saveAs(url());
    }
}

bool Part::slotSaveFileAs(bool showOkularArchiveAsDefaultFormat)
{
    if (m_redbeamProjectSession && m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic) {
        return false;
    }
    if (m_embedMode == PrintPreviewMode) {
        return false;
    }

    // Determine the document's mimetype
    QMimeDatabase db;
    QMimeType originalMimeType;
    const QString typeName = m_document->documentInfo().get(DocumentInfo::MimeType);
    if (!typeName.isEmpty()) {
        originalMimeType = db.mimeTypeForName(typeName);
    }

    // What data would we lose if we saved natively?
    bool wontSaveForms, wontSaveAnnotations;
    checkNativeSaveDataLoss(&wontSaveForms, &wontSaveAnnotations);

    const QMimeType okularArchiveMimeType = db.mimeTypeForName(QStringLiteral("application/vnd.kde.okular-archive"));

    // Prepare "Save As" dialog
    const QString originalMimeTypeFilter = i18nc("File type name and pattern", "%1 (%2)", originalMimeType.comment(), originalMimeType.globPatterns().join(QLatin1Char(' ')));
    const QString okularArchiveMimeTypeFilter = i18nc("File type name and pattern", "%1 (%2)", okularArchiveMimeType.comment(), okularArchiveMimeType.globPatterns().join(QLatin1Char(' ')));

    // What format choice should we show as default?
    QString selectedFilter = (isDocumentArchive || showOkularArchiveAsDefaultFormat || wontSaveForms || wontSaveAnnotations) ? okularArchiveMimeTypeFilter : originalMimeTypeFilter;

    QString filter = originalMimeTypeFilter + QStringLiteral(";;") + okularArchiveMimeTypeFilter;

    const QUrl saveUrl = QFileDialog::getSaveFileUrl(widget(), i18n("Save As"), url(), filter, &selectedFilter);

    if (!saveUrl.isValid() || saveUrl.isEmpty()) {
        return false;
    }

    // Has the user chosen to save in .okular archive format?
    const bool saveAsOkularArchive = (selectedFilter == okularArchiveMimeTypeFilter);

    if (saveAsOkularArchive) {
        // Non Plasma file dialogs are terrible and it's very easy to select saving a file as okular archive and call it hello.md
        // and that's bad because it is *not* an .md file so tell the user to fix it
        Q_ASSERT(okularArchiveMimeType.suffixes().count() == 1);
        Q_ASSERT(okularArchiveMimeType.suffixes().at(0) == okularArchiveMimeType.preferredSuffix());
        const QString wantedExtension = QLatin1Char('.') + okularArchiveMimeType.preferredSuffix();
        if (!saveUrl.path().endsWith(wantedExtension)) {
            const auto button = KMessageBox::questionTwoActions(widget(),
                                                                i18n("You have chosen to save an Okular Archive without the file name ending with the '%1' extension. That is not allowed, do you want to choose a new name?", wantedExtension),
                                                                i18n("Unsupported extension"),
                                                                KGuiItem(i18nc("@action:button", "Choose New Name"), QStringLiteral("edit-rename")),
                                                                KStandardGuiItem::cancel());

            return button == KMessageBox::PrimaryAction ? slotSaveFileAs(showOkularArchiveAsDefaultFormat) : false;
        }
    }

    return saveAs(saveUrl, saveAsOkularArchive ? SaveAsOkularArchive : NoSaveAsFlags);
}

bool Part::saveAs(const QUrl &saveUrl)
{
    if (m_redbeamProjectSession && m_redbeamWorkspaceMode != RedbeamWorkspaceMode::Classic) {
        return false;
    }
    // Save in the same format (.okular vs native) as the current file
    return saveAs(saveUrl, isDocumentArchive ? SaveAsOkularArchive : NoSaveAsFlags);
}

static QUrl resolveSymlinksIfFileExists(const QUrl &saveUrl)
{
    if (saveUrl.isLocalFile()) {
        const QFileInfo fi(saveUrl.toLocalFile());
        return fi.exists() ? QUrl::fromLocalFile(fi.canonicalFilePath()) : saveUrl;
    } else {
        return saveUrl;
    }
}

bool Part::saveAs(const QUrl &saveUrl, SaveAsFlags flags)
{
    const bool redbeamAutosave = flags.testFlag(RedbeamAutosaveNoPrompt);

    // TODO When we get different saving backends we need to query the backend
    // as to if it can save changes even if the open file has been modified,
    // since we only have poppler as saving backend for now we're skipping that check

    // Don't warn the user about external changes if what actually happened was that
    // the file on disk was deleted for some reason; in this case just go on normally
    // to avoid confusion or data loss.
    // Also don't warn if the file was modified on disk but the user is doing a Save As
    // with a different URL, since the original changed document is safe so there's
    // nothing to warn about.
    {
        const QFileInfo fi(localFilePath());
        if (fi.exists() && m_fileLastModified != fi.lastModified() && saveUrl == realUrl()) {
            if (redbeamAutosave) {
                redbeamPartSaveLog(QStringLiteral("autosave-skip reason=external-modified"));
                return false;
            }
            const int res = KMessageBox::warningTwoActionsCancel(widget(),
                                                                 xi18nc("@info",
                                                                        "The file <filename>%1</filename> has been modified by another program. If you save now, any "
                                                                        "changes made in the other program will be lost. Are you sure you want to continue?",
                                                                        realUrl().fileName()),
                                                                 i18n("Save - Warning"),
                                                                 KStandardGuiItem::cont(),                // <- KMessageBox::PrimaryAction
                                                                 KGuiItem(i18n("Save a Copy Elsewhere")), // <- KMessageBox::SecondaryAction
                                                                 KStandardGuiItem::cancel());             // <- KMessageBox::Cancel

            if (res == KMessageBox::SecondaryAction) {
                slotSaveFileAs(false);
            }
            if (res != KMessageBox::PrimaryAction) {
                return false;
            }
        }
    }

    bool hasUserAcceptedReload = false;
    if (m_documentOpenWithPassword) {
        if (redbeamAutosave) {
            redbeamPartSaveLog(QStringLiteral("autosave-skip reason=password-protected"));
            return false;
        }
        const int res = KMessageBox::warningContinueCancel(
            widget(),
            i18n("The current document is protected with a password.<br />In order to save, the file needs to be reloaded. You will be asked for the password again and your undo/redo history will be lost.<br />Do you want to continue?"),
            i18n("Save - Warning"),
            KStandardGuiItem::cont(),
            KStandardGuiItem::cancel());

        switch (res) {
        case KMessageBox::Continue:
            hasUserAcceptedReload = true;
            // do nothing
            break;
        case KMessageBox::Cancel: // User said no to continue, so return true even if save didn't happen otherwise we will get an error
            return true;
        }
    }

    bool setModifiedAfterSave = false;
    bool redbeamAnnotationsStrippedForNativeSave = false;
    bool redbeamSkipPostSaveReload = false;
    bool redbeamRestoreAfterCopyAndSwap = false;
    bool redbeamDirectSwapAfterCopySucceeded = false;
    RedbeamPartViewportSnapshot redbeamSaveViewport;

    QString tmpFileName;
    // don't turn the file_copy that use this to a file_move
    // doesn't work on Windows
    bool deleteTmpFileName = false;
    {
        // Own scope for the QTemporaryFile since we only care about the random name.
        // Give Poppler a .pdf suffix: some Windows/Poppler save paths report only a
        // generic OpenOutputError against extensionless QTemporaryFile names.
        // Destroy/close/remove it before pdfConverter writes, otherwise Windows may
        // keep the temp handle locked.
        QTemporaryFile tf(QDir::tempPath() + QLatin1String("/okular-redbeam-XXXXXX.pdf"));
        tf.setAutoRemove(false);
        if (!tf.open()) {
            if (redbeamAutosave) {
                redbeamPartSaveLog(QStringLiteral("autosave-failure reason=temp-open-failed"));
            } else {
                KMessageBox::information(widget(), i18n("Could not open the temporary file for saving."));
            }
            return false;
        }
        tmpFileName = tf.fileName();
        tf.close();
        QFile::remove(tmpFileName);
    }

    // Figure out the real save url, for symlinks we don't want to copy over the symlink but over the target file
    const QUrl realSaveUrl = resolveSymlinksIfFileExists(saveUrl);

    // Due to the way we write we can overwrite readonly files so check if it's one and just bail out early
    if (realSaveUrl.isLocalFile()) {
        const QFileInfo fi(realSaveUrl.toLocalFile());
        if (fi.exists() && !fi.isWritable()) {
            if (redbeamAutosave) {
                redbeamPartSaveLog(QStringLiteral("autosave-skip reason=target-read-only target=%1").arg(realSaveUrl.toLocalFile()));
            } else {
                KMessageBox::information(widget(), xi18nc("@info", "Could not overwrite <filename>%1</filename> because that file is read-only. Try saving to another location or changing that file's permissions.", realSaveUrl.toLocalFile()));
            }
            return false;
        }
    }

    QScopedPointer<QTemporaryFile> tempFile;
    KIO::Job *copyJob = nullptr; // this will be filled with the job that writes to saveUrl

    // Does the user want a .okular archive?
    if (flags & SaveAsOkularArchive) {
        if (!hasUserAcceptedReload && !m_document->canSwapBackingFile()) {
            if (redbeamAutosave) {
                redbeamPartSaveLog(QStringLiteral("autosave-skip reason=archive-reload-required"));
                return false;
            }
            const int res = KMessageBox::warningContinueCancel(widget(),
                                                               i18n("After saving, the current document format requires the file to be reloaded. Your undo/redo history will be lost.<br />Do you want to continue?"),
                                                               i18n("Save - Warning"),
                                                               KStandardGuiItem::cont(),
                                                               KStandardGuiItem::cancel());

            switch (res) {
            case KMessageBox::Continue:
                // do nothing
                break;
            case KMessageBox::Cancel: // User said no to continue, so return true even if save didn't happen otherwise we will get an error
                return true;
            }
        }

        if (!m_document->saveDocumentArchive(tmpFileName)) {
            if (redbeamAutosave) {
                redbeamPartSaveLog(QStringLiteral("autosave-failure reason=archive-save-failed tmp=%1").arg(tmpFileName));
            } else {
                KMessageBox::information(widget(), i18n("File could not be saved in '%1'. Try to save it to another location.", tmpFileName));
            }
            return false;
        }

        copyJob = KIO::file_copy(QUrl::fromLocalFile(tmpFileName), realSaveUrl, -1, KIO::Overwrite);
        deleteTmpFileName = true;
    } else {
        bool wontSaveForms, wontSaveAnnotations;
        checkNativeSaveDataLoss(&wontSaveForms, &wontSaveAnnotations);

        // If something can't be saved in this format, ask for confirmation
        QStringList listOfwontSaves;
        if (wontSaveForms) {
            listOfwontSaves << i18n("Filled form contents");
        }
        if (wontSaveAnnotations) {
            listOfwontSaves << i18n("User annotations");
        }
        if (!listOfwontSaves.isEmpty()) {
            if (redbeamAutosave) {
                redbeamPartSaveLog(QStringLiteral("autosave-skip reason=native-data-loss items=%1").arg(listOfwontSaves.join(QLatin1Char(','))));
                return false;
            }
            if (saveUrl == url()) {
                // Save
                const QString warningMessageString = i18n("You are about to save changes, but the current file format does not support saving the following elements. Please use the <i>Okular document archive</i> format to preserve them.");
                const int result = KMessageBox::warningContinueCancelList(widget(),
                                                                          warningMessageString,
                                                                          listOfwontSaves,
                                                                          i18n("Warning"),
                                                                          KGuiItem(i18n("Save as Okular document archive…"), QStringLiteral("document-save-as")), // <- KMessageBox::Continue
                                                                          KStandardGuiItem::cancel());

                switch (result) {
                case KMessageBox::Continue: // -> Save as Okular document archive
                    return slotSaveFileAs(true /* showOkularArchiveAsDefaultFormat */);
                default:
                    return false;
                }
            } else {
                // Save as
                const QString warningMessageString = m_document->canSwapBackingFile() ? i18n(
                                                                                            "You are about to save changes, but the current file format does not support saving the following elements. Please use the <i>Okular document "
                                                                                            "archive</i> format to preserve them. Click <i>Continue</i> to save the document and discard these elements.")
                                                                                      : i18n(
                                                                                            "You are about to save changes, but the current file format does not support saving the following elements. Please use the <i>Okular document "
                                                                                            "archive</i> format to preserve them. Click <i>Continue</i> to save, but you will lose these elements as well as the undo/redo history.");
                const QString continueMessage = m_document->canSwapBackingFile() ? i18n("Continue") : i18n("Continue losing changes");
                const int result = KMessageBox::warningTwoActionsCancelList(widget(),
                                                                            warningMessageString,
                                                                            listOfwontSaves,
                                                                            i18n("Warning"),
                                                                            KGuiItem(i18n("Save as Okular document archive…"), QStringLiteral("document-save-as")), // <- KMessageBox::PrimaryAction
                                                                            KGuiItem(continueMessage, QStringLiteral("arrow-right")));                              // <- KMessageBox::SecondaryAction

                switch (result) {
                case KMessageBox::PrimaryAction: // -> Save as Okular document archive
                    return slotSaveFileAs(true /* showOkularArchiveAsDefaultFormat */);
                case KMessageBox::SecondaryAction: // -> Continue
                    setModifiedAfterSave = m_document->canSwapBackingFile();
                    break;
                case KMessageBox::Cancel:
                    return false;
                }
            }
        }

        if (m_document->canSaveChanges()) {
            // If the generator supports saving changes, save them.
            // Redbeam stores its authoritative project payload in hidden
            // annotations, then strips visible Redbeam annotations before
            // native PDF conversion so fragile closed polygon annotations do
            // not crash the Poppler converter. The payload recreates them on
            // reopen.
            if (m_redbeamScopePanel) {
                redbeamSaveViewport = redbeamPartCaptureViewport(m_document, m_pageView);
                redbeamPartSaveLog(QStringLiteral("prepare-enter target=%1 tmp=%2 viewportValid=%3 page=%4 h=%5 v=%6")
                                       .arg(realSaveUrl.toDisplayString(),
                                            tmpFileName,
                                            redbeamSaveViewport.valid ? QStringLiteral("true") : QStringLiteral("false"))
                                       .arg(redbeamSaveViewport.viewport.pageNumber)
                                       .arg(redbeamSaveViewport.horizontalScroll)
                                       .arg(redbeamSaveViewport.verticalScroll));
                redbeamAnnotationsStrippedForNativeSave = m_redbeamScopePanel->prepareManagedAnnotationsForNativeSave();
                redbeamPartSaveLog(QStringLiteral("prepare-exit stripped=%1").arg(redbeamAnnotationsStrippedForNativeSave ? QStringLiteral("true") : QStringLiteral("false")));
            }

            QString errorText;
            redbeamPartSaveLog(QStringLiteral("saveChanges-enter stripped=%1").arg(redbeamAnnotationsStrippedForNativeSave ? QStringLiteral("true") : QStringLiteral("false")));
            if (!m_document->saveChanges(tmpFileName, &errorText)) {
                redbeamPartSaveLog(QStringLiteral("saveChanges-fail tmp=%1 exists=%2 size=%3 error=%4")
                                       .arg(tmpFileName)
                                       .arg(QFile::exists(tmpFileName) ? QStringLiteral("true") : QStringLiteral("false"))
                                       .arg(QFile::exists(tmpFileName) ? QFileInfo(tmpFileName).size() : -1)
                                       .arg(errorText));
                if (redbeamAnnotationsStrippedForNativeSave && m_redbeamScopePanel) {
                    m_redbeamScopePanel->restoreManagedAnnotationsFromPayload();
                }
                QFile::remove(tmpFileName);
                if (redbeamAutosave) {
                    redbeamPartSaveLog(QStringLiteral("autosave-failure reason=saveChanges tmp=%1 error=%2").arg(tmpFileName, errorText));
                } else if (errorText.isEmpty()) {
                    KMessageBox::information(widget(), i18n("File could not be saved in '%1'. Try to save it to another location.", tmpFileName));
                } else {
                    KMessageBox::information(widget(), i18n("File could not be saved in '%1'. %2", tmpFileName, errorText));
                }

                return false;
            }
            redbeamPartSaveLog(QStringLiteral("saveChanges-ok tmp=%1").arg(tmpFileName));

            if (redbeamAnnotationsStrippedForNativeSave && m_redbeamScopePanel) {
                // The temp PDF already contains the authoritative embedded Redbeam payload.
                const QFileInfo targetInfo(realSaveUrl.toLocalFile());
                const QFileInfo currentInfo(url().toLocalFile());
                redbeamSkipPostSaveReload = realSaveUrl.isLocalFile() && url().isLocalFile() && targetInfo.canonicalFilePath() == currentInfo.canonicalFilePath();

                if (redbeamSkipPostSaveReload) {
                    // Same-file Redbeam saves must not leave Poppler pointing at the old
                    // file after we overwrite it. That stale backing state is what makes
                    // the *next* saveChanges() return OpenOutputError/zero-byte temp files.
                    // Keep managed annotations stripped through the copy, swap Poppler to
                    // the newly written file, then recreate Redbeam overlays from payload.
                    redbeamRestoreAfterCopyAndSwap = true;
                    redbeamPartSaveLog(QStringLiteral("restore-deferred same-file=true"));
                } else {
                    // Normal Save As: restore before copy because the current open document
                    // is not being overwritten and does not need a same-file backing swap.
                    redbeamPartSaveLog(QStringLiteral("restore-enter skipReload=false"));
                    m_redbeamScopePanel->restoreManagedAnnotationsFromPayload();
                    redbeamPartRestoreViewport(m_document, m_pageView, redbeamSaveViewport, QStringLiteral("save-restore-before-copy"));
                    redbeamPartSaveLog(QStringLiteral("restore-exit"));
                    redbeamAnnotationsStrippedForNativeSave = false;
                }
            }

            copyJob = KIO::file_copy(QUrl::fromLocalFile(tmpFileName), realSaveUrl, -1, KIO::Overwrite);
            deleteTmpFileName = true;
        } else {
            // If the generators doesn't support saving changes, we will
            // just copy the original file.

            if (isDocumentArchive) {
                // Special case: if the user is extracting the contents of a
                // .okular archive back to the native format, we can't just copy
                // the open file (which is a .okular). So let's ask to core to
                // extract and give us the real file

                if (!m_document->extractArchivedFile(tmpFileName)) {
                    if (redbeamAutosave) {
                        redbeamPartSaveLog(QStringLiteral("autosave-failure reason=archive-extract-failed tmp=%1").arg(tmpFileName));
                    } else {
                        KMessageBox::information(widget(), i18n("File could not be saved in '%1'. Try to save it to another location.", tmpFileName));
                    }
                    return false;
                }

                copyJob = KIO::file_copy(QUrl::fromLocalFile(tmpFileName), realSaveUrl, -1, KIO::Overwrite);
                deleteTmpFileName = true;
            } else {
                // Otherwise just copy the open file.
                // make use of the already downloaded (in case of remote URLs) file,
                // no point in downloading that again
                QUrl srcUrl = QUrl::fromLocalFile(localFilePath());
                // duh, our local file disappeared...
                if (!QFile::exists(localFilePath())) {
                    if (url().isLocalFile()) {
#ifdef OKULAR_KEEP_FILE_OPEN
                        // local file: try to get it back from the open handle on it
                        tempFile.reset(m_keeper->copyToTemporary());
                        if (tempFile)
                            srcUrl = KUrl::fromPath(tempFile->fileName());
#else
                        const QString msg = i18n("Okular cannot copy %1 to the specified location.\n\nThe document does not exist anymore.", localFilePath());
                        if (redbeamAutosave) {
                            redbeamPartSaveLog(QStringLiteral("autosave-failure reason=source-missing path=%1").arg(localFilePath()));
                        } else {
                            KMessageBox::error(widget(), msg);
                        }
                        return false;
#endif
                    } else {
                        // we still have the original remote URL of the document,
                        // so copy the document from there
                        srcUrl = url();
                    }
                }

                if (srcUrl != saveUrl) {
                    copyJob = KIO::file_copy(srcUrl, realSaveUrl, -1, KIO::Overwrite);
                } else {
                    // Don't do a real copy in this case, just update the timestamps
                    copyJob = KIO::setModificationTime(realSaveUrl, QDateTime::currentDateTime());
                }
            }
        }
    }

    // Stop watching for changes while we write the new file (useful when
    // overwriting)
    if (url().isLocalFile()) {
        unsetFileToWatch();
    }

    const auto deleteTmpFileFunction = [deleteTmpFileName, tmpFileName] {
        Q_ASSERT(deleteTmpFileName == QFile::exists(tmpFileName));
        if (deleteTmpFileName) {
            QFile::remove(tmpFileName);
        }
    };

    KJobWidgets::setWindow(copyJob, widget());
    redbeamPartSaveLog(QStringLiteral("copy-enter"));
    bool copySucceeded = copyJob->exec();
    redbeamPartSaveLog(QStringLiteral("copy-exit ok=%1").arg(copySucceeded ? QStringLiteral("true") : QStringLiteral("false")));
    QString copyErrorString = copyJob->errorString();
    QString fallbackErrorString;
    if (!copySucceeded && realSaveUrl.isLocalFile() && QFile::exists(tmpFileName)) {
        const QString targetPath = realSaveUrl.toLocalFile();
        const QString stagingPath = targetPath + QStringLiteral(".redbeam-save-tmp");
        QFile::remove(stagingPath);
        if (!QFile::copy(tmpFileName, stagingPath)) {
            fallbackErrorString = i18n("Fallback copy to '%1' also failed.", stagingPath);
        } else if (QFile::exists(targetPath) && !QFile::remove(targetPath)) {
            fallbackErrorString = i18n("Fallback could not replace '%1'. Windows is likely still locking the destination PDF.", targetPath);
            QFile::remove(stagingPath);
        } else if (!QFile::rename(stagingPath, targetPath)) {
            if (QFile::copy(stagingPath, targetPath)) {
                QFile::remove(stagingPath);
                copySucceeded = true;
                copyErrorString.clear();
            } else {
                fallbackErrorString = i18n("Fallback could not rename '%1' to '%2'. The saved PDF was left at '%1'.", stagingPath, targetPath);
            }
        } else {
            copySucceeded = true;
            copyErrorString.clear();
        }
    }

    if (!copySucceeded) {
        const QString details = fallbackErrorString.isEmpty() ? copyErrorString : i18n("%1 %2", copyErrorString, fallbackErrorString);
        if (redbeamAutosave) {
            redbeamPartSaveLog(QStringLiteral("autosave-failure reason=copy target=%1 error=%2").arg(saveUrl.toDisplayString(), details));
        } else {
            KMessageBox::information(widget(), i18n("File could not be saved in '%1'. Error: '%2'. Try Save As to a new file, or close anything else that may be locking the destination PDF.", saveUrl.toDisplayString(), details));
        }

        if (redbeamAnnotationsStrippedForNativeSave && m_redbeamScopePanel) {
            m_redbeamScopePanel->restoreManagedAnnotationsFromPayload();
        }

        // Restore watcher
        if (url().isLocalFile()) {
            setFileToWatch(localFilePath());
        }

        deleteTmpFileFunction();

        return false;
    }
    deleteTmpFileFunction();

    if (redbeamRestoreAfterCopyAndSwap && m_redbeamScopePanel) {
        if (m_document->canSwapBackingFile() && !m_documentOpenWithPassword && realSaveUrl.isLocalFile()) {
            // Redbeam restore/remove operations add temporary undo commands that can make
            // Document::swapBackingFile refuse to refresh page references. A save boundary
            // is an acceptable point to clear that transient history for reliability.
            m_document->clearHistory();
            redbeamPartSaveLog(QStringLiteral("reload-direct-swap-enter path=%1").arg(realSaveUrl.toLocalFile()));
            redbeamDirectSwapAfterCopySucceeded = m_document->swapBackingFile(realSaveUrl.toLocalFile(), realSaveUrl);
            redbeamPartSaveLog(QStringLiteral("reload-direct-swap-exit ok=%1").arg(redbeamDirectSwapAfterCopySucceeded ? QStringLiteral("true") : QStringLiteral("false")));
        } else {
            redbeamPartSaveLog(QStringLiteral("reload-direct-swap-skip canSwap=%1 password=%2 local=%3")
                                   .arg(m_document->canSwapBackingFile() ? QStringLiteral("true") : QStringLiteral("false"))
                                   .arg(m_documentOpenWithPassword ? QStringLiteral("true") : QStringLiteral("false"))
                                   .arg(realSaveUrl.isLocalFile() ? QStringLiteral("true") : QStringLiteral("false")));
        }

        redbeamPartSaveLog(QStringLiteral("restore-enter afterCopy=true directSwap=%1").arg(redbeamDirectSwapAfterCopySucceeded ? QStringLiteral("true") : QStringLiteral("false")));
        m_redbeamScopePanel->restoreManagedAnnotationsFromPayload();
        redbeamPartRestoreViewport(m_document, m_pageView, redbeamSaveViewport, QStringLiteral("save-restore-after-copy"));
        redbeamPartSaveLog(QStringLiteral("restore-exit afterCopy=true"));
        m_document->clearHistory();
        redbeamAnnotationsStrippedForNativeSave = false;
        redbeamRestoreAfterCopyAndSwap = false;
    }

    m_document->setHistoryClean(true);

    if (m_document->isDocdataMigrationNeeded()) {
        m_document->docdataMigrationDone();
    }

    bool reloadedCorrectly = true;

    // Make the generator use the new file instead of the old one
    if (redbeamSkipPostSaveReload) {
        redbeamPartSaveLog(QStringLiteral("reload-skip-redbeam-same-file directSwap=%1").arg(redbeamDirectSwapAfterCopySucceeded ? QStringLiteral("true") : QStringLiteral("false")));
        if (url().isLocalFile()) {
            const QFileInfo savedInfo(localFilePath());
            if (savedInfo.exists()) {
                m_fileLastModified = savedInfo.lastModified();
                redbeamPartSaveLog(QStringLiteral("last-modified-refresh %1").arg(m_fileLastModified.toString(Qt::ISODateWithMs)));
            }
        }
    } else if (m_document->canSwapBackingFile() && !m_documentOpenWithPassword) {
        QWidget *currentSidebarItem = m_sidebar->currentItem();
        // this calls openFile internally, which in turn actually calls
        // m_document->swapBackingFile() instead of the regular loadDocument
        redbeamPartSaveLog(QStringLiteral("reload-swap-enter"));
        if (openUrl(saveUrl, true /* swapInsteadOfOpening */)) {
            if (setModifiedAfterSave) {
                m_document->setHistoryClean(false);
            }
        } else {
            reloadedCorrectly = false;
        }
        redbeamPartSaveLog(QStringLiteral("reload-swap-exit ok=%1").arg(reloadedCorrectly ? QStringLiteral("true") : QStringLiteral("false")));

        if (m_sidebar->currentItem() != currentSidebarItem) {
            m_sidebar->setCurrentItem(currentSidebarItem);
        }
    } else {
        // If the generator doesn't support swapping file, then just reload
        // the document from the new location
        if (!slotAttemptReload(true, saveUrl)) {
            reloadedCorrectly = false;
        }
    }

    // In case of file swapping errors, close the document to avoid inconsistencies
    if (!reloadedCorrectly) {
        qWarning() << "The document hasn't been reloaded/swapped correctly";
        closeUrl();
    }

    // Set correct permission taking into account the umask value
#ifndef Q_OS_WIN
    const QString saveFilePath = saveUrl.toLocalFile();
    if (QFile::exists(saveFilePath)) {
        const mode_t mask = umask(0);
        umask(mask);
        const mode_t fileMode = 0666 & ~mask;
        chmod(QFile::encodeName(saveFilePath).constData(), fileMode);
    }
#endif

    // Restore watcher
    if (url().isLocalFile()) {
        setFileToWatch(localFilePath());
    }

    return true;
}

// If the user wants to save in the original file's format, some features might
// not be available. Find out what cannot be saved in this format
void Part::checkNativeSaveDataLoss(bool *out_wontSaveForms, bool *out_wontSaveAnnotations) const
{
    bool wontSaveForms = false;
    bool wontSaveAnnotations = false;

    if (!m_document->canSaveChanges(Document::SaveFormsCapability)) {
        /* Set wontSaveForms only if there are forms */
        const int pagecount = m_document->pages();

        for (int pageno = 0; pageno < pagecount; ++pageno) {
            const Okular::Page *page = m_document->page(pageno);
            if (!page->formFields().empty()) {
                wontSaveForms = true;
                break;
            }
        }
    }

    if (!m_document->canSaveChanges(Document::SaveAnnotationsCapability)) {
        /* Set wontSaveAnnotations only if there are unmanaged local annotations */
        const int pagecount = m_document->pages();
        const auto isManagedRedbeamAnnotation = [](const Okular::Annotation *annotation) {
            if (!annotation) {
                return false;
            }
            const QString uniqueName = annotation->uniqueName();
            return uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-")) || uniqueName.startsWith(QStringLiteral("redbeam-pattern-"))
                || uniqueName.startsWith(QStringLiteral("redbeam-markup-")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-baffle")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-joint"))
                || uniqueName.startsWith(QStringLiteral("redbeam-layout-endcap")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-connector")) || uniqueName.startsWith(QStringLiteral("redbeam-measure-"))
                || uniqueName.startsWith(QStringLiteral("redbeam-calibration"));
        };

        for (int pageno = 0; pageno < pagecount; ++pageno) {
            const QList<Okular::Annotation *> annotations = m_document->page(pageno)->annotations();
            for (const Okular::Annotation *ann : annotations) {
                if (!(ann->flags() & Okular::Annotation::External) && !isManagedRedbeamAnnotation(ann)) {
                    wontSaveAnnotations = true;
                    break;
                }
            }
            if (wontSaveAnnotations) {
                break;
            }
        }
    }

    *out_wontSaveForms = wontSaveForms;
    *out_wontSaveAnnotations = wontSaveAnnotations;
}

void Part::slotPreferences()
{
    if (openRedbeamSettingsRoute(QStringLiteral("general"))) return;
    // Create dialog
    PreferencesDialog *dialog = new PreferencesDialog(m_pageView, Okular::Settings::self(), m_embedMode, m_document->editorCommandOverride());
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    // Show it
    dialog->show();
}

void Part::slotToggleChangeColors()
{
    slotSetChangeColors(!Okular::SettingsCore::changeColors());
}

void Part::slotSetChangeColors(bool active)
{
    Okular::SettingsCore::setChangeColors(active);
    Okular::Settings::self()->save();
}

void Part::slotAccessibilityPreferences()
{
    if (openRedbeamSettingsRoute(QStringLiteral("accessibility"))) return;
    // Create dialog
    PreferencesDialog *dialog = new PreferencesDialog(m_pageView, Okular::Settings::self(), m_embedMode, m_document->editorCommandOverride());
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    // Show it
    dialog->switchToAccessibilityPage();
    dialog->show();
}

void Part::slotAnnotationPreferences()
{
    if (openRedbeamSettingsRoute(QStringLiteral("takeoff"), QStringLiteral("takeoff.favoritePresets"))) return;
    // Create dialog
    PreferencesDialog *dialog = new PreferencesDialog(m_pageView, Okular::Settings::self(), m_embedMode, m_document->editorCommandOverride());
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    // Show it
    dialog->switchToAnnotationsPage();
    dialog->show();
}

void Part::slotNewConfig()
{
    // Apply settings here. A good policy is to check whether the setting has
    // changed before applying changes.

    // Watch File
    setWatchFileModeEnabled(Okular::Settings::watchFile());

    // Main View (pageView)
    m_pageView->reparseConfig();

    // update document settings
    m_document->reparseConfig();

    // update TOC settings
    if (m_tocEnabled) {
        m_toc->reparseConfig();
    }

    // update ThumbnailList contents
    if (Okular::Settings::showLeftPanel() && !m_thumbnailList->isHidden()) {
        m_thumbnailList->updateWidgets();
    }

    // update Reviews settings
    m_reviewsWidget->reparseConfig();

    setWindowTitleFromDocument();

    if (m_presentationDrawingActions) {
        m_presentationDrawingActions->reparseConfig();
        if (factory()) {
            factory()->refreshActionProperties();
        }
    }

    // Trigger the shell to sync recent files in File->Open Recent and the RecentItemsModel
    if (m_maxRecentItems != Okular::Settings::maxRecentItems()) {
        m_maxRecentItems = Okular::Settings::maxRecentItems();
        Q_EMIT maxRecentItemsChanged(m_maxRecentItems);
    }
}

void Part::slotPrintPreview()
{
    if (m_document->pages() == 0) {
        return;
    }

    QPrinter printer;
    QString tempFilePattern;

    if (m_document->printingSupport() == Okular::Document::PostscriptPrinting) {
        tempFilePattern = (QDir::tempPath() + QLatin1String("/okular_XXXXXX.ps"));
    } else if (m_document->printingSupport() == Okular::Document::NativePrinting) {
        tempFilePattern = (QDir::tempPath() + QLatin1String("/okular_XXXXXX.pdf"));
    } else {
        return;
    }

    // Generate a temp filename for Print to File, then release the file so generator can write to it
    QTemporaryFile tf(tempFilePattern);
    tf.setAutoRemove(true);
    if (!tf.open()) {
        return;
    }
    printer.setOutputFileName(tf.fileName());
    tf.close();
    setupPrint(printer);
    doPrint(printer);
    if (QFile::exists(printer.outputFileName())) {
        Okular::FilePrinterPreview previewdlg(printer.outputFileName(), widget());
        previewdlg.exec();
    }
}

void Part::slotShowTOCMenu(const Okular::DocumentViewport &vp, const QPoint point, const QString &title)
{
    showMenu(m_document->page(vp.pageNumber), point, title, vp, true);
}

void Part::slotShowMenu(const Okular::Page *page, const QPoint point)
{
    showMenu(page, point);
}

void Part::showMenu(const Okular::Page *page, const QPoint point, const QString &bookmarkTitle, const Okular::DocumentViewport &vp, bool showTOCActions)
{
    if (m_embedMode == PrintPreviewMode) {
        return;
    }

    bool reallyShow = false;
    const bool isCurrentPage = page && page->number() == m_document->viewport().pageNumber;

    if (!m_showMenuBarAction) {
        m_showMenuBarAction = findActionInKPartHierarchy<KToggleAction>(KStandardAction::name(KStandardAction::ShowMenubar));
    }
    if (!m_showFullScreenAction) {
        m_showFullScreenAction = findActionInKPartHierarchy<KToggleFullScreenAction>(KStandardAction::name(KStandardAction::FullScreen));
    }

    QMenu popup;
    if (showTOCActions) {
        popup.addAction(i18n("Expand Whole Section"), m_toc.data(), &TOC::expandRecursively);
        popup.addAction(i18n("Collapse Whole Section"), m_toc.data(), &TOC::collapseRecursively);
        popup.addAction(i18n("Expand All"), m_toc.data(), &TOC::expandAll);
        popup.addAction(i18n("Collapse All"), m_toc.data(), &TOC::collapseAll);
        reallyShow = true;
    }

    const QAction *addBookmark = nullptr;
    const QAction *removeBookmark = nullptr;
    const QAction *fitPageWidth = nullptr;
    if (page) {
        popup.addAction(new OKMenuTitle(&popup, i18n("Page %1", page->number() + 1)));
        if (m_thumbnailList->isVisible() && !Okular::Settings::syncThumbnailsViewport()) {
            const QIcon &syncIcon = QIcon::fromTheme(QStringLiteral("emblem-synchronizing"), QIcon::fromTheme(QStringLiteral("view-refresh")));
            popup.addAction(syncIcon, i18n("Sync Thumbnail with Page"), m_thumbnailList.data(), &ThumbnailList::syncThumbnail);
        }
        if ((!isCurrentPage && m_document->bookmarkManager()->isBookmarked(page->number())) || (isCurrentPage && m_document->bookmarkManager()->isBookmarked(m_document->viewport()))) {
            removeBookmark = popup.addAction(QIcon::fromTheme(QStringLiteral("bookmark-remove"), QIcon::fromTheme(QStringLiteral("edit-delete-bookmark"))), i18n("Remove Bookmark"));
        } else {
            addBookmark = popup.addAction(QIcon::fromTheme(QStringLiteral("bookmark-new")), i18n("Add Bookmark"));
        }
        if (m_pageView->canFitPageWidth()) {
            fitPageWidth = popup.addAction(QIcon::fromTheme(QStringLiteral("zoom-fit-best")), i18n("Fit Width"));
        }
        popup.addAction(m_prevBookmark);
        popup.addAction(m_nextBookmark);
        reallyShow = true;
    }

    const int amountOfActions = popup.actions().count();
    if (m_showMenuBarAction && !m_showMenuBarAction->isChecked()) {
        if (m_hamburgerMenuAction) {
            m_hamburgerMenuAction->addToMenu(&popup);
        } else {
            popup.addAction(m_showMenuBarAction);
        }
    }
    if (m_showFullScreenAction && m_showFullScreenAction->isChecked()) {
        popup.addAction(m_showFullScreenAction);
    }
    if (popup.actions().count() > amountOfActions && popup.actions().constLast()->isVisible()) {
        popup.insertAction(popup.actions().at(amountOfActions), new OKMenuTitle(&popup, i18n("Tools")));
        reallyShow = true;
    }

    if (reallyShow) {
        const QAction *res = popup.exec(point);
        if (res) {
            if (res == addBookmark) {
                if (isCurrentPage && bookmarkTitle.isEmpty()) {
                    m_document->bookmarkManager()->addBookmark(m_document->viewport());
                } else if (!bookmarkTitle.isEmpty()) {
                    m_document->bookmarkManager()->addBookmark(m_document->currentDocument(), vp, bookmarkTitle);
                } else {
                    m_document->bookmarkManager()->addBookmark(page->number());
                }
            } else if (res == removeBookmark) {
                if (isCurrentPage) {
                    m_document->bookmarkManager()->removeBookmark(m_document->viewport());
                } else {
                    m_document->bookmarkManager()->removeBookmark(page->number());
                }
            } else if (res == fitPageWidth) {
                m_pageView->fitPageWidth(page->number());
            }
        }
    }
}

template<class Action> Action *Part::findActionInKPartHierarchy(const QString &actionName)
{
    static_assert(std::is_base_of<QAction, Action>::value, "Calling this method to find something other than an Action makes no sense.");
    if (factory()) {
        const QList<KXMLGUIClient *> clients(factory()->clients());
        for (auto client : clients) {
            if (QAction *act = client->actionCollection()->action(actionName)) {
                if (Action *castedAction = qobject_cast<Action *>(act)) {
                    return castedAction;
                }
            }
        }
    }
    return nullptr;
}

KMainWindow *Part::findMainWindow()
{
    auto *potentialMainWindow = parent();
    while (potentialMainWindow) {
        if (auto *mainWindow = qobject_cast<KMainWindow *>(potentialMainWindow)) {
            return mainWindow;
        }
        potentialMainWindow = potentialMainWindow->parent();
    }
    return nullptr;
}

void Part::slotShowProperties()
{
    PropertiesDialog *d = new PropertiesDialog(widget(), m_document);
    connect(d, &QDialog::finished, d, &QObject::deleteLater);
    d->open();
}

void Part::slotShowEmbeddedFiles()
{
    EmbeddedFilesDialog *d = new EmbeddedFilesDialog(widget(), m_document);
    connect(d, &QDialog::finished, d, &QObject::deleteLater);
    d->open();
}

void Part::slotShowPresentation()
{
#ifdef REDBEAM_FOCUSED_BUILD
    return;
#else
    if (!m_presentationWidget) {
        m_presentationWidget = new PresentationWidget(widget(), m_document, m_presentationDrawingActions, actionCollection());
    }
#endif
}

void Part::slotHidePresentation()
{
    if (m_presentationWidget) {
        delete m_presentationWidget.data();
    }
}

void Part::slotUpdateHamburgerMenu()
{
    auto ac = actionCollection();

    auto menu = m_hamburgerMenuAction->menu();
    if (!menu) {
        menu = new QMenu(widget());
        m_hamburgerMenuAction->setMenu(menu);
        if (!m_showMenuBarAction) {
            m_showMenuBarAction = findActionInKPartHierarchy<KToggleAction>(KStandardAction::name(KStandardAction::ShowMenubar));
        }
        m_hamburgerMenuAction->setShowMenuBarAction(m_showMenuBarAction);
    } else {
        menu->clear();
    }

    QToolBar *visibleMainToolbar = nullptr;
    if (auto *mainWindow = findMainWindow()) {
        visibleMainToolbar = mainWindow->toolBar();
        if (!visibleMainToolbar->isVisible()) {
            visibleMainToolbar = nullptr;
        }
        const auto toolbars = mainWindow->toolBars();
        for (const auto &toolbar : toolbars) {
            m_hamburgerMenuAction->hideActionsOf(toolbar);
        }

        bool menuAvailable = false; // We already know the menu bar is hidden when this menu is opened.
        // If no menu is available, we want to add actions to the hamburger menu to show them again.
        // The hamburger menu serves as the fallback that is available through the right-click context menu.
        if (visibleMainToolbar && visibleMainToolbar->actions().contains(m_hamburgerMenuAction)) {
            menuAvailable = true;
        }
        if (!menuAvailable) {
            menu->addAction(m_showMenuBarAction);
            if (!visibleMainToolbar) {
                menu->addAction(findActionInKPartHierarchy(QStringLiteral("mainToolBar")));
            }
            menu->addSeparator();
        }
    }

    // When changing actions, keep "Simple by default, powerful when needed" in mind.
    // To retrieve an action, it is fastest to use a direct pointer if available (m_action), otherwise use
    // ac->action(actionName) and if the action isn't in the actionCollection() of this part,
    // use findActionInKPartHierarchy(actionName).
    menu->addAction(findActionInKPartHierarchy(KStandardAction::name(KStandardAction::Open)));
    menu->addAction(findActionInKPartHierarchy(KStandardAction::name(KStandardAction::OpenRecent)));
    menu->addAction(m_save);
    menu->addAction(m_saveAs);
    menu->addSeparator();
    menu->addAction(ac->action(QStringLiteral("mouse_drag")));
    if (!visibleMainToolbar || !visibleMainToolbar->actions().contains(ac->action(QStringLiteral("mouse_selecttools")))) {
        menu->addAction(ac->action(QStringLiteral("mouse_select")));
    }
    menu->addAction(m_copy);
    menu->addAction(m_copyWithoutLineBreaks);
    menu->addAction(m_find);
    menu->addAction(m_showLeftPanel);
    if (!visibleMainToolbar || visibleMainToolbar->actions().contains(ac->action(QStringLiteral("annotation_favorites")))) {
        menu->addAction(ac->action(QStringLiteral("mouse_toggle_annotate")));
    }
    menu->addAction(ac->action(KStandardAction::name(KStandardAction::Undo)));
    menu->addAction(ac->action(KStandardAction::name(KStandardAction::Redo)));
    menu->addSeparator();

    menu->addAction(findActionInKPartHierarchy(KStandardAction::name(KStandardAction::Print)));
    menu->addAction(m_printPreview);
    menu->addSeparator();
    menu->addAction(ac->action(QStringLiteral("add_digital_signature")));
    menu->addAction(m_showProperties);
    menu->addAction(m_openContainingFolder);
#if HAVE_PURPOSE
    menu->addAction(m_share);
#endif
    menu->addSeparator();

    menu->addAction(ac->action(QStringLiteral("zoom_to")));
    const QMenuBar *menuBar = m_hamburgerMenuAction->menuBar();
    if (menuBar && menuBar->actions().count() < 3) { // 3 to make sure none of the code below can crash.
        menuBar = nullptr;
    }
    auto curatedViewMenu = menu->addMenu(QIcon::fromTheme(QStringLiteral("page-2sides")), menuBar ? menuBar->actions().at(1)->text() : QStringLiteral("View"));
    if (!m_showFullScreenAction) {
        m_showFullScreenAction = findActionInKPartHierarchy<KToggleFullScreenAction>(KStandardAction::name(KStandardAction::FullScreen));
    }
    curatedViewMenu->addAction(m_showFullScreenAction);
    curatedViewMenu->addAction(m_showPresentation);
    curatedViewMenu->addSeparator();
    curatedViewMenu->addAction(findActionInKPartHierarchy(QStringLiteral("view_render_mode")));
    if (auto *viewOrientationMenu = qobject_cast<QMenu *>(factory()->container(QStringLiteral("view_orientation"), this))) {
        curatedViewMenu->addAction(viewOrientationMenu->menuAction());
    }
    curatedViewMenu->addAction(findActionInKPartHierarchy(QStringLiteral("view_trim_mode")));
    curatedViewMenu->addSeparator();
    curatedViewMenu->addAction(ac->action(QStringLiteral("view_toggle_forms")));
    m_hamburgerMenuAction->hideActionsOf(curatedViewMenu);

#if HAVE_SPEECH
    auto speakMenu = menu->addMenu(QIcon::fromTheme(QStringLiteral("text-speak")), i18nc("@action:inmenu menu that contains actions to control text to speach", "Speak"));
    speakMenu->addAction(ac->action(QStringLiteral("speak_document")));
    speakMenu->addAction(ac->action(QStringLiteral("speak_from_current_page")));
    speakMenu->addAction(ac->action(QStringLiteral("speak_current_page")));
    speakMenu->addAction(ac->action(QStringLiteral("speak_stop_all")));
    speakMenu->addAction(ac->action(QStringLiteral("speak_pause_resume")));
    m_hamburgerMenuAction->hideActionsOf(speakMenu);
#endif

    // Add the "Settings" menu from the menu bar.
    if (menuBar) {
        menu->addAction(menuBar->actions().at(menuBar->actions().count() - 3));
    }
}

void Part::slotTogglePresentation()
{
    if (m_document->isOpened()) {
        if (!m_presentationWidget) {
            m_presentationWidget = new PresentationWidget(widget(), m_document, m_presentationDrawingActions, actionCollection());
        } else {
            delete m_presentationWidget.data();
        }
    }
}

void Part::reload()
{
    if (m_document->isOpened()) {
        slotReload();
    }
}

void Part::enableStartWithPrint()
{
    m_cliPrint = true;
}

void Part::enableExitAfterPrint()
{
    m_cliPrintAndExit = true;
}

#define kKPlugin QStringLiteral("KPlugin")

void Part::slotAboutBackend()
{
    const KPluginMetaData data = m_document->generatorInfo();
    if (!data.isValid()) {
        return;
    }

    // Here we do a bit of magic because KPluginMetaData doesn't have setters
    // so we get the json info from it, modify it and use that for the KAboutPluginDialog
    // in case the internals of KPluginMetaData change it won't be too bad, at most we're
    // missing the icon or the generator extra description
    QJsonObject rawData = data.rawData();
    const QIcon icon = QIcon::fromTheme(data.iconName());

    // fall back to mime type icon
    if (icon.isNull()) {
        const Okular::DocumentInfo documentInfo = m_document->documentInfo(QSet<DocumentInfo::Key>() << DocumentInfo::MimeType);
        const QString mimeTypeName = documentInfo.get(DocumentInfo::MimeType);
        if (!mimeTypeName.isEmpty()) {
            QMimeDatabase db;
            QMimeType type = db.mimeTypeForName(mimeTypeName);
            if (type.isValid()) {
                QJsonObject kplugin = rawData[kKPlugin].toObject();
                kplugin[QStringLiteral("Icon")] = type.iconName();
                rawData[kKPlugin] = kplugin;
            }
        }
    }

    const QString extraDescription = m_document->metaData(QStringLiteral("GeneratorExtraDescription")).toString();

    if (!extraDescription.isEmpty()) {
        const QString descriptionAndLang = QStringLiteral("Description[%1]").arg(QLocale().name());
        QJsonObject kplugin = rawData[kKPlugin].toObject();
        kplugin[descriptionAndLang] = QStringLiteral("%1\n\n%2").arg(data.description(), extraDescription);
        rawData[kKPlugin] = kplugin;
    }

    KAboutPluginDialog dlg(KPluginMetaData(rawData, data.fileName()), widget());
    dlg.exec();
}

void Part::slotExportAs(QAction *act)
{
    QList<QAction *> acts = m_exportAs->menu() ? m_exportAs->menu()->actions() : QList<QAction *>();
    int id = acts.indexOf(act);
    if ((id < 0) || (id >= acts.count())) {
        return;
    }

    QMimeDatabase mimeDatabase;
    QMimeType mimeType;
    switch (id) {
    case 0:
        mimeType = mimeDatabase.mimeTypeForName(QStringLiteral("text/plain"));
        break;
    default:
        mimeType = m_exportFormats.at(id - 1).mimeType();
        break;
    }
    QString filter = i18nc("File type name and pattern", "%1 (%2)", mimeType.comment(), mimeType.globPatterns().join(QLatin1Char(' ')));

    QString fileName = QFileDialog::getSaveFileName(widget(), QString(), QString(), filter);

    if (!fileName.isEmpty()) {
        bool saved = false;
        switch (id) {
        case 0:
            saved = m_document->exportToText(fileName);
            break;
        default:
            saved = m_document->exportTo(fileName, m_exportFormats.at(id - 1));
            break;
        }
        if (!saved) {
            KMessageBox::information(widget(), i18n("File could not be saved in '%1'. Try to save it to another location.", fileName));
        }
    }
}

void Part::slotRedbeamTakeoffExport()
{
    if (!m_redbeamScopePanel) {
        KMessageBox::information(widget(), i18n("Redbeam scope panel is not available."));
        return;
    }
    m_redbeamScopePanel->exportTakeoffPackage();
}

void Part::slotReload()
{
    // stop the dirty handler timer, otherwise we may conflict with the
    // auto-refresh system
    m_dirtyHandler->stop();

    slotAttemptReload();
}

void Part::slotPrint()
{
    if (m_document->pages() == 0) {
        return;
    }

#ifdef Q_OS_WIN
    QPrinter printer(QPrinter::HighResolution);
#else
    QPrinter printer;
#endif
    QWidget *printConfigWidget = nullptr;

    // Must do certain QPrinter setup before creating QPrintDialog
    setupPrint(printer);

    // Create the Print Dialog with extra config widgets if required
    if (m_document->canConfigurePrinter()) {
        printConfigWidget = m_document->printConfigurationWidget();
    } else {
        printConfigWidget = new DefaultPrintOptionsWidget();
    }

    QPrintDialog printDialog(&printer, widget());
    printDialog.setWindowTitle(i18nc("@title:window", "Print"));
    QList<QWidget *> options;
    if (printConfigWidget) {
        options << printConfigWidget;
    }
    printDialog.setOptionTabs(options);

    // Set the available Print Range
    printDialog.setMinMax(1, m_document->pages());
    printDialog.setFromTo(1, m_document->pages());

    // If the user has bookmarked pages for printing, then enable Selection
    if (!m_document->bookmarkedPageRange().isEmpty()) {
        printDialog.setOption(QAbstractPrintDialog::PrintSelection);
    }

    // If the Document type doesn't support print to both PS & PDF then disable the Print Dialog option
    if (printDialog.testOption(QAbstractPrintDialog::PrintToFile) && !m_document->supportsPrintToFile()) {
        printDialog.setOption(QAbstractPrintDialog::PrintToFile, false);
    }

    // Enable the Current Page option in the dialog.
    if (m_document->pages() > 1 && currentPage() > 0) {
        printDialog.setOption(QAbstractPrintDialog::PrintCurrentPage);
    }

    bool success = true;
    if (printDialog.exec()) {
        // set option for margins if widget is of corresponding type that holds this information
        PrintOptionsWidget *optionWidget = dynamic_cast<PrintOptionsWidget *>(printConfigWidget);
        if (optionWidget != nullptr) {
            printer.setFullPage(optionWidget->ignorePrintMargins());
        } else {
            // printConfigurationWidget() method should always return an object of type Okular::PrintOptionsWidget,
            // (signature does not (yet) require it for ABI stability reasons), so Q_EMIT a warning if the object is of another type
            qWarning() << "printConfigurationWidget() method did not return an Okular::PrintOptionsWidget. This is strongly discouraged!";
        }

        success = doPrint(printer);
    }

    if (m_cliPrintAndExit) {
        exit(success ? EXIT_SUCCESS : EXIT_FAILURE);
    }
}

void Part::setupPrint(QPrinter &printer)
{
    printer.setPageOrientation(m_document->orientation());

    // title
    QString title = m_document->metaData(QStringLiteral("DocumentTitle")).toString();
    if (title.isEmpty()) {
        title = m_document->currentDocument().fileName();
    }
    if (!title.isEmpty()) {
        printer.setDocName(title);
    }
}

bool Part::doPrint(QPrinter &printer)
{
    if (!m_document->isAllowed(Okular::AllowPrint)) {
        KMessageBox::error(widget(), i18n("Printing this document is not allowed."));
        return false;
    }

    if (printer.printRange() == QPrinter::CurrentPage) {
        printer.setPrintRange(QPrinter::PageRange);
        printer.setFromTo(currentPage(), currentPage());
    }

    const Document::PrintError printError = m_document->print(printer);
    if (printError != Document::NoPrintError) {
        const QString error = Okular::Document::printErrorString(printError);
        if (error.isEmpty()) {
            KMessageBox::error(widget(), i18n("Could not print the document. Unknown error. Please report to bugs.kde.org"));
        } else {
            KMessageBox::error(widget(), i18n("Could not print the document. Detailed error is \"%1\". Please report to bugs.kde.org", error));
        }
        return false;
    }
    return true;
}

void Part::psTransformEnded(int exit, QProcess::ExitStatus status)
{
    Q_UNUSED(exit)
    if (status != QProcess::NormalExit) {
        return;
    }

    QProcess *senderobj = sender() ? qobject_cast<QProcess *>(sender()) : nullptr;
    if (senderobj) {
        senderobj->close();
        senderobj->deleteLater();
    }

    setLocalFilePath(m_temporaryLocalFile);
    openUrl(QUrl::fromLocalFile(m_temporaryLocalFile));
    m_temporaryLocalFile.clear();
}

void Part::displayInfoMessage(const QString &message, KMessageWidget::MessageType messageType, int duration)
{
    if (!Okular::Settings::showOSD()) {
        if (messageType == KMessageWidget::Error) {
            KMessageBox::error(widget(), message);
        }
        return;
    }

    // hide messageWindow if string is empty
    if (message.isEmpty()) {
        m_infoMessage->animatedHide();
    }

    // display message (duration is length dependent)
    if (duration < 0) {
        duration = 500 + 100 * message.length();
    }
    m_infoTimer->start(duration);
    m_infoMessage->setText(message);
    m_infoMessage->setMessageType(messageType);
    m_infoMessage->setVisible(true);
}

void Part::errorMessage(const QString &message, int duration)
{
    displayInfoMessage(message, KMessageWidget::Error, duration);
}

void Part::warningMessage(const QString &message, int duration)
{
    displayInfoMessage(message, KMessageWidget::Warning, duration);
}

void Part::noticeMessage(const QString &message, int duration)
{
    // less important message -> simpler display widget in the PageView
    m_pageView->displayMessage(message, QString(), PageViewMessage::Info, duration);
}

void Part::moveSplitter(int sideWidgetSize)
{
    m_sidebar->moveSplitter(sideWidgetSize);
}

#if HAVE_NEW_SIGNATURE_API
void Part::finishSigning()
{
    if (m_pageView->finishSigning() != PageView::FinishSigningResult::Cancelled) {
        m_signatureInProgressMessage->setVisible(false);
    }
}
#endif

void Part::unsetDummyMode()
{
    if (m_embedMode == PrintPreviewMode) {
        return;
    }

    m_sidebar->setSidebarVisibility(Okular::Settings::showLeftPanel());

    // add back and next in history
    m_historyBack = KStandardAction::documentBack(this, SLOT(slotHistoryBack()), actionCollection());
    m_historyBack->setWhatsThis(i18n("Go to the place you were before"));
    connect(m_pageView.data(), &PageView::mouseBackButtonClick, m_historyBack, &QAction::trigger);

    m_historyNext = KStandardAction::documentForward(this, SLOT(slotHistoryNext()), actionCollection());
    m_historyNext->setWhatsThis(i18n("Go to the place you were after"));
    connect(m_pageView.data(), &PageView::mouseForwardButtonClick, m_historyNext, &QAction::trigger);

    m_pageView->setupActions(actionCollection());

    // attach the actions of the children widgets too
    m_formsMessage->addAction(m_pageView->toggleFormsAction());

    m_signatureMessage->addAction(m_showSignaturePanel);

    // ensure history actions are in the correct state
    updateViewActions();
}

bool Part::handleCompressed(QString &destpath, const QString &path, KCompressionDevice::CompressionType compressionType)
{
    m_tempfile = nullptr;

    // we are working with a compressed file, decompressing
    // temporary file for decompressing
    QTemporaryFile *newtempfile = new QTemporaryFile();
    newtempfile->setAutoRemove(true);

    if (!newtempfile->open()) {
        KMessageBox::error(widget(),
                           i18n("<qt><strong>File Error!</strong> Could not create temporary file "
                                "<nobr><strong>%1</strong></nobr>.</qt>",
                                newtempfile->errorString()));
        delete newtempfile;
        return false;
    }

    // decompression filer
    KCompressionDevice dev(path, compressionType);

    if (!dev.open(QIODevice::ReadOnly)) {
        KMessageBox::detailedError(widget(),
                                   i18n("<qt><strong>File Error!</strong> Could not open the file "
                                        "<nobr><strong>%1</strong></nobr> for uncompression. "
                                        "The file will not be loaded.</qt>",
                                        path),
                                   i18n("<qt>This error typically occurs if you do "
                                        "not have enough permissions to read the file. "
                                        "You can check ownership and permissions if you "
                                        "right-click on the file in the Dolphin "
                                        "file manager, then choose the 'Properties' option, "
                                        "and select 'Permissions' tab in the opened window.</qt>"));

        delete newtempfile;
        return false;
    }

    char buf[65536];
    int read = 0;

    while ((read = dev.read(buf, sizeof(buf))) > 0) {
        int wrtn = newtempfile->write(buf, read);
        if (read != wrtn) {
            break;
        }
    }
    if ((read != 0) || (newtempfile->size() == 0)) {
        KMessageBox::detailedError(widget(),
                                   i18n("<qt><strong>File Error!</strong> Could not uncompress "
                                        "the file <nobr><strong>%1</strong></nobr>. "
                                        "The file will not be loaded.</qt>",
                                        path),
                                   i18n("<qt>This error typically occurs if the file is corrupt. "
                                        "If you want to be sure, try to decompress the file manually "
                                        "using command-line tools.</qt>"));
        delete newtempfile;
        return false;
    }
    m_tempfile = newtempfile;
    destpath = m_tempfile->fileName();
    return true;
}

void Part::rebuildBookmarkMenu(bool unplugActions)
{
    if (unplugActions) {
        unplugActionList(QStringLiteral("bookmarks_currentdocument"));
        qDeleteAll(m_bookmarkActions);
        m_bookmarkActions.clear();
    }
    QUrl u = m_document->currentDocument();
    if (u.isValid()) {
        m_bookmarkActions = m_document->bookmarkManager()->actionsForUrl(u);
    }
    bool havebookmarks = true;
    if (m_bookmarkActions.isEmpty()) {
        havebookmarks = false;
        QAction *a = new QAction(nullptr);
        a->setText(i18n("No Bookmarks"));
        a->setEnabled(false);
        m_bookmarkActions.append(a);
    }
    plugActionList(QStringLiteral("bookmarks_currentdocument"), m_bookmarkActions);

    if (factory()) {
        const QList<KXMLGUIClient *> clients(factory()->clients());
        bool containerFound = false;
        for (int i = 0; !containerFound && i < clients.size(); ++i) {
            QMenu *container = dynamic_cast<QMenu *>(factory()->container(QStringLiteral("bookmarks"), clients[i]));
            if (container && container->actions().contains(m_bookmarkActions.first())) {
                container->installEventFilter(this);
                containerFound = true;
            }
        }
    }

    m_prevBookmark->setEnabled(havebookmarks);
    m_nextBookmark->setEnabled(havebookmarks);
}

bool Part::canHandleCommandPaletteShortcut(QObject *receiver)
{
    QWidget *partWidget = widget();
    if (!partWidget || !m_commandPalette || !m_commandPalette->isEnabled()) {
        return false;
    }

    // Only the current Part supplies commands. It may be hidden behind the
    // project's empty state before a document is selected, which must not
    // disable an application-level command surface.
    for (QWidget *ancestor = partWidget->parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if (auto *tabs = qobject_cast<QTabWidget *>(ancestor)) {
            if (tabs->indexOf(partWidget) >= 0 && tabs->currentWidget() != partWidget) {
                return false;
            }
            break;
        }
    }

    QWidget *partWindow = partWidget->window();
    if (!partWindow || !partWindow->isActiveWindow() || QApplication::activeModalWidget()) {
        return false;
    }

    const auto isInCommandPalette = [this](const QWidget *candidate) {
        return candidate && m_commandPalettePopup && (candidate == m_commandPalettePopup || m_commandPalettePopup->isAncestorOf(candidate));
    };
    const auto isInThisPart = [partWidget](const QWidget *candidate) {
        return candidate && (candidate == partWidget || partWidget->isAncestorOf(candidate));
    };

    QWidget *receiverWidget = qobject_cast<QWidget *>(receiver);
    if (isInCommandPalette(receiverWidget) || isInThisPart(receiverWidget)) {
        return true;
    }

    QWidget *focusWidget = QApplication::focusWidget();
    if (focusWidget) {
        // The command palette is an application command surface, not a PDF-
        // canvas command. The active Part owns the action inventory, but the
        // shortcut must still work while focus is in project files, chat,
        // scopes, the title bar, or any other widget in the same window.
        return focusWidget->window() == partWindow;
    }

    // After external AppActivate/SendKeys automation, Windows can deliver the
    // key event to the active shell window before Qt restores a child focus
    // widget. In that narrow no-focus case, let the one visible Part in the
    // active window handle the palette shortcut.
    return receiverWidget && receiverWidget->window() == partWindow;
}

bool Part::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::ShortcutOverride: {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (isCommandPaletteShortcut(keyEvent) && canHandleCommandPaletteShortcut(watched)) {
            event->accept();
            return true;
        }
        break;
    }
    case QEvent::KeyPress: {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (isCommandPaletteShortcut(keyEvent) && canHandleCommandPaletteShortcut(watched)) {
            event->accept();
            if (!keyEvent->isAutoRepeat()) {
                redbeamPartUiLog(QStringLiteral("command-palette-shortcut key=%1 document=%2")
                                     .arg(keyEvent->key() == Qt::Key_K ? QStringLiteral("Ctrl+K") : QStringLiteral("Ctrl+P"))
                                     .arg(realUrl().toDisplayString(QUrl::PreferLocalFile)));
                slotShowCommandPalette();
            }
            return true;
        }
        break;
    }
    case QEvent::ContextMenu: {
        auto *menu = qobject_cast<QMenu *>(watched);
        if (!menu) {
            break;
        }

        QContextMenuEvent *e = static_cast<QContextMenuEvent *>(event);

        QScopedPointer<QMenu> ctxMenu(new QMenu);

        QPoint pos;
        bool ret = false;
        if (e->reason() == QContextMenuEvent::Mouse) {
            pos = e->pos();
            ret = aboutToShowContextMenu(menu, menu->actionAt(e->pos()), ctxMenu.data());
        } else if (menu->activeAction()) {
            pos = menu->actionGeometry(menu->activeAction()).center();
            ret = aboutToShowContextMenu(menu, menu->activeAction(), ctxMenu.data());
        }
        ctxMenu->exec(menu->mapToGlobal(pos));

        if (ret) {
            event->accept();
        }
        return ret;
    }

    default:
        break;
    }

    return KParts::ReadWritePart::eventFilter(watched, event);
}

void Part::updateAboutBackendAction()
{
    const KPluginMetaData data = m_document->generatorInfo();
    m_aboutBackend->setEnabled(data.isValid());
}

void Part::resetStartArguments()
{
    m_cliPrint = false;
    m_cliPrintAndExit = false;
}

#if HAVE_PURPOSE
void Part::slotShareActionFinished(const QJsonObject &output, int error, const QString &message)
{
    if (error) {
        KMessageBox::error(widget(), i18n("There was a problem sharing the document: %1", message), i18n("Share"));
    } else {
        const QString url = output[QStringLiteral("url")].toString();
        if (url.isEmpty()) {
            m_pageView->displayMessage(i18n("Document shared successfully"));
        } else {
            KMessageBox::information(widget(), i18n("You can find the shared document at: <a href=\"%1\">%1</a>", url), i18n("Share"), QString(), KMessageBox::Notify | KMessageBox::AllowLink);
        }
    }
}
#endif

void Part::setReadWrite(bool readwrite)
{
    m_document->setAnnotationEditingEnabled(readwrite);
    ReadWritePart::setReadWrite(readwrite);
}

void Part::enableStartWithFind(const QString &text)
{
    m_textToFindOnOpen = QString(text);
}

void Part::setEditorCmd(const QString &editorCmd)
{
    m_document->setEditorCommandOverride(editorCmd);
}

void Part::slotOpenContainingFolder()
{
    KIO::highlightInFileManager({QUrl(localFilePath())});
}

QAbstractItemModel *Part::annotationsModel() const
{
    return m_reviewsWidget ? m_reviewsWidget->annotationsModel() : nullptr;
}

} // namespace Okular

#include "part.moc"

/* kate: replace-tabs on; indent-width 4; */
