/*
    SPDX-FileCopyrightText: 2004-2006 Albert Astals Cid <aacid@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "toc.h"

// qt/kde includes
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLayout>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyleOptionViewItem>
#include <QTreeView>
#include <QUrl>
#include <qdom.h>

#include <KLineEdit>
#include <KLocalizedString>
#include <KTitleWidget>

#include <kwidgetsaddons_version.h>

// local includes
#include "core/action.h"
#include "core/annotations.h"
#include "core/page.h"
#include "gui/tocmodel.h"
#include "ktreeviewsearchline.h"
#include "pageitemdelegate.h"
#include "settings.h"

namespace
{
QString redbeamTocScopeSlug(const QString &value)
{
    QString slug = value.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return slug.left(64);
}

QString redbeamTocDocumentFingerprint(const QString &documentPath)
{
    if (documentPath.isEmpty()) {
        return QStringLiteral("no-document");
    }
    return QString::fromLatin1(QCryptographicHash::hash(documentPath.toUtf8(), QCryptographicHash::Sha1).toHex());
}

constexpr int RedbeamTocSeriesBandHeight = 22;
constexpr int RedbeamTocMarkupDotDiameter = 5;

// Sheet-code series for an outline entry: the leading token up to the first
// separator, with the trailing sheet number reduced to its first digit, so
// "A-413A - REFLECTED CEILING PLAN" belongs to series "A-4" and "G-002" to
// "G-0". Entries without a code-like prefix form a series of their own.
// NOTE: keep in sync with the duplicate in part/part.cpp (redbeamPartSheetSeries).
QString redbeamTocSheetSeries(const QString &entryText, bool *codeLike = nullptr)
{
    if (codeLike) {
        *codeLike = false;
    }
    const QString label = entryText.trimmed();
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

// Middle segment of a sheet label, e.g. "DEMOLITION PLAN" from
// "A-113A - DEMOLITION PLAN - FLOOR 13".
QString redbeamTocMiddleSegment(const QString &entryText)
{
    static const QRegularExpression separator(QStringLiteral("\\s+[-\\x{2013}\\x{2014}]\\s+"));
    const QStringList parts = entryText.trimmed().split(separator, Qt::SkipEmptyParts);
    return parts.size() >= 2 ? parts.at(1).trimmed() : QString();
}

// True for annotations that count as Redbeam markups on a sheet (excludes the
// internal payload/preview/calibration bookkeeping annotations).
bool redbeamTocIsMarkupAnnotation(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-")) && !uniqueName.startsWith(QStringLiteral("redbeam-payload-")) && !uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-"))
        && !uniqueName.startsWith(QStringLiteral("redbeam-calibration"));
}
}

// Sheet outline delegate: keeps the stock contents rendering (via
// PageItemDelegate) but groups consecutive sheets of the same series under a
// muted header band, marks sheets that carry Redbeam markups with a small dot
// at the right edge, and renders the trailing page number in IBM Plex Mono.
class RedbeamSheetOutlineDelegate : public PageItemDelegate
{
public:
    RedbeamSheetOutlineDelegate(QTreeView *view, Okular::Document *document)
        : PageItemDelegate(view, document)
        , m_view(view)
        , m_document(document)
    {
    }

    void clearRedbeamCaches(int page = -1)
    {
        clearScopeMarkerCache(page);
        m_seriesHeaderCache.clear();
        if (page < 0) {
            m_markupCache.clear();
        } else {
            m_markupCache.remove(page);
        }
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        m_paintIndex = index;
        QString series;
        QStyleOptionViewItem adjusted(option);
        if (startsNewSeries(index, &series)) {
            drawSeriesBand(painter, option, index, series);
            adjusted.rect.setTop(adjusted.rect.top() + RedbeamTocSeriesBandHeight);
        }
        PageItemDelegate::paint(painter, adjusted, index);
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize size = PageItemDelegate::sizeHint(option, index);
        if (startsNewSeries(index, nullptr)) {
            size.setHeight(size.height() + RedbeamTocSeriesBandHeight);
        }
        return size;
    }

    bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &option, const QModelIndex &index) override
    {
        QStyleOptionViewItem adjusted(option);
        if (startsNewSeries(index, nullptr)) {
            adjusted.rect.setTop(adjusted.rect.top() + RedbeamTocSeriesBandHeight);
        }
        return PageItemDelegate::helpEvent(event, view, adjusted, index);
    }

protected:
    void drawDisplay(QPainter *painter, const QStyleOptionViewItem &option, const QRect &rect, const QString &text) const override
    {
        if (!(parent() && parent()->property("redbeamSingleLineContents").toBool())) {
            PageItemDelegate::drawDisplay(painter, option, rect, text);
            return;
        }

        bool pageOk = false;
        const QString page = m_paintIndex.data(TOCModel::PageRole).toString();
        const int pageIndex = page.toInt(&pageOk) - 1;

        QFont pageFont(option.font);
        pageFont.setFamily(QStringLiteral("IBM Plex Mono"));
        const QFontMetrics pageMetrics(pageFont);
        const QFontMetrics textMetrics(option.font);
        // A single clean markup dot sits immediately LEFT of the page number;
        // the old per-scope dot cluster is intentionally retired.
        const bool hasMarkup = pageOk && pageHasRedbeamMarkup(pageIndex);
        const int dotColumnWidth = RedbeamTocMarkupDotDiameter + 5;
        const int pageWidth = pageMetrics.horizontalAdvance(page) + 6;

        painter->save();
        painter->setClipRect(rect);

        const QRect textRect = rect.adjusted(0, 0, -(dotColumnWidth + pageWidth + 2), 0);
        painter->setPen(option.palette.color((option.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text));
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, textMetrics.elidedText(text.simplified(), Qt::ElideRight, qMax(0, textRect.width())));

        const QFont normalFont = painter->font();
        if (hasMarkup) {
            const qreal diameter = RedbeamTocMarkupDotDiameter;
            const QRectF dot(rect.right() - pageWidth - diameter - 3.0, rect.top() + (rect.height() - diameter) / 2.0, diameter, diameter);
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(QStringLiteral("#4BC7D8")));
            painter->drawEllipse(dot);
        }

        painter->setFont(pageFont);
        painter->setPen(option.palette.color((option.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::PlaceholderText));
        painter->drawText(QRect(rect.right() - pageWidth - 2, rect.top(), pageWidth, rect.height()), Qt::AlignRight | Qt::AlignVCenter, page);
        painter->setFont(normalFont);

        painter->restore();
    }

private:
    bool startsNewSeries(const QModelIndex &index, QString *seriesOut) const
    {
        if (!index.isValid() || !index.model()) {
            return false;
        }
        bool codeLike = false;
        const QString series = redbeamTocSheetSeries(index.data(Qt::DisplayRole).toString(), &codeLike);
        if (!codeLike) {
            // Entries without a sheet code form single-item "series"; a header
            // band above every such row would just duplicate the row text.
            return false;
        }
        if (seriesOut) {
            *seriesOut = series;
        }
        const QModelIndex parentIndex = index.parent();
        int row = index.row() - 1;
        while (row >= 0 && m_view && m_view->isRowHidden(row, parentIndex)) {
            --row;
        }
        if (row < 0) {
            return true;
        }
        const QModelIndex previous = index.model()->index(row, index.column(), parentIndex);
        bool previousCodeLike = false;
        const QString previousSeries = redbeamTocSheetSeries(previous.data(Qt::DisplayRole).toString(), &previousCodeLike);
        return !previousCodeLike || previousSeries != series;
    }

    QString seriesHeaderText(const QModelIndex &index, const QString &series) const
    {
        const auto cached = m_seriesHeaderCache.constFind(series);
        if (cached != m_seriesHeaderCache.cend()) {
            return cached.value();
        }

        // Prefer the dominant middle label segment of the series (e.g.
        // "DEMOLITION PLAN"); fall back to the series code itself.
        QHash<QString, int> counts;
        QString best;
        int bestCount = 0;
        const QAbstractItemModel *model = index.model();
        const QModelIndex parentIndex = index.parent();
        const int rows = model->rowCount(parentIndex);
        for (int row = 0; row < rows; ++row) {
            const QModelIndex sibling = model->index(row, index.column(), parentIndex);
            bool codeLike = false;
            if (redbeamTocSheetSeries(sibling.data(Qt::DisplayRole).toString(), &codeLike) != series || !codeLike) {
                continue;
            }
            const QString middle = redbeamTocMiddleSegment(sibling.data(Qt::DisplayRole).toString());
            if (middle.isEmpty()) {
                continue;
            }
            const int count = ++counts[middle];
            if (count > bestCount) {
                bestCount = count;
                best = middle;
            }
        }

        const QString header = best.isEmpty() ? series : best;
        m_seriesHeaderCache.insert(series, header);
        return header;
    }

    void drawSeriesBand(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index, const QString &series) const
    {
        const QRect band(option.rect.left(), option.rect.top(), option.rect.width(), RedbeamTocSeriesBandHeight);
        const QWidget *window = m_view ? m_view->window() : nullptr;
        const bool light = window && window->property("redbeamTheme").toString() == QLatin1String("light");

        painter->save();
        QFont bandFont(option.font);
        bandFont.setPixelSize(10);
        bandFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        bandFont.setWeight(QFont::DemiBold);
        painter->setFont(bandFont);
        painter->setPen(QColor(light ? QStringLiteral("#9096A0") : QStringLiteral("#7E848E")));
        const QFontMetrics bandMetrics(bandFont);
        const QRect bandTextRect = band.adjusted(2, 0, -2, 0);
        painter->drawText(bandTextRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, bandMetrics.elidedText(seriesHeaderText(index, series).toUpper(), Qt::ElideRight, qMax(0, bandTextRect.width())));
        painter->restore();
    }

    bool pageHasRedbeamMarkup(int pageIndex) const
    {
        if (!m_document || pageIndex < 0 || pageIndex >= static_cast<int>(m_document->pages())) {
            return false;
        }
        const auto cached = m_markupCache.constFind(pageIndex);
        if (cached != m_markupCache.cend()) {
            return cached.value();
        }

        bool hasMarkup = false;
        const Okular::Page *page = m_document->page(pageIndex);
        if (page) {
            for (const Okular::Annotation *annotation : page->annotations()) {
                if (annotation && redbeamTocIsMarkupAnnotation(annotation->uniqueName())) {
                    hasMarkup = true;
                    break;
                }
            }
        }
        m_markupCache.insert(pageIndex, hasMarkup);
        return hasMarkup;
    }

    QTreeView *m_view = nullptr;
    Okular::Document *m_document = nullptr;
    mutable QModelIndex m_paintIndex;
    mutable QHash<int, bool> m_markupCache;
    mutable QHash<QString, QString> m_seriesHeaderCache;
};

TOC::TOC(QWidget *parent, Okular::Document *document)
    : QWidget(parent)
    , m_document(document)
{
    QVBoxLayout *mainlay = new QVBoxLayout(this);
    mainlay->setSpacing(6);

    KTitleWidget *titleWidget = new KTitleWidget(this);
    titleWidget->setLevel(4);
    titleWidget->setText(i18n("Contents"));
    titleWidget->hide();
    m_searchLine = new KTreeViewSearchLine(this);
    mainlay->addWidget(m_searchLine);
    m_searchLine->setPlaceholderText(i18n("Search…"));
    m_searchLine->setCaseSensitivity(Okular::Settings::self()->contentsSearchCaseSensitive() ? Qt::CaseSensitive : Qt::CaseInsensitive);
    m_searchLine->setRegularExpression(Okular::Settings::self()->contentsSearchRegularExpression());
    connect(m_searchLine, &KTreeViewSearchLine::searchOptionsChanged, this, &TOC::saveSearchOptions);

    m_scopeFilterCombo = new QComboBox(this);
    m_scopeFilterCombo->setToolTip(i18n("Show only Contents entries whose destination page has Redbeam markups for the selected scope."));
    m_scopeFilterCombo->addItem(i18n("All Redbeam scopes"), QString());
    m_scopeFilterCombo->setVisible(false);
    connect(m_scopeFilterCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &TOC::slotScopeFilterChanged);
    mainlay->addWidget(m_scopeFilterCombo);

    m_treeView = new QTreeView(this);
    m_treeView->setObjectName(QStringLiteral("redbeamContentsTree"));
    mainlay->addWidget(m_treeView);
    m_model = new TOCModel(document, m_treeView);
    m_treeView->setModel(m_model);
    m_treeView->setSortingEnabled(false);
    m_treeView->setRootIsDecorated(true);
    m_treeView->setAlternatingRowColors(false);
    m_treeView->setTextElideMode(Qt::ElideRight);
    // Series header bands give individual rows taller size hints, so row
    // heights are no longer uniform.
    m_treeView->setUniformRowHeights(false);
    m_treeView->setIndentation(14);
    m_treeView->setProperty("redbeamSingleLineContents", true);
    m_outlineDelegate = new RedbeamSheetOutlineDelegate(m_treeView, m_document);
    m_treeView->setItemDelegate(m_outlineDelegate);
    m_treeView->header()->hide();
    m_treeView->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(m_treeView, &QTreeView::clicked, this, &TOC::slotExecuted);
    connect(m_treeView, &QTreeView::activated, this, &TOC::slotExecuted);
    m_searchLine->setTreeView(m_treeView);
}

TOC::~TOC()
{
    m_document->removeObserver(this);
}

void TOC::notifySetup(const QList<Okular::Page *> & /*pages*/, int setupFlags)
{
    if (!(setupFlags & Okular::DocumentObserver::DocumentChanged)) {
        return;
    }

    if (m_outlineDelegate) {
        m_outlineDelegate->clearRedbeamCaches();
    }

    // clear contents
    m_model->clear();

    // request synopsis description (is a dom tree)
    const Okular::DocumentSynopsis *syn = m_document->documentSynopsis();
    if (!syn) {
        if (m_document->isOpened()) {
            // Make sure we clear the reload old model data
            m_model->setOldModelData(nullptr, QList<QModelIndex>());
        }
        refreshScopeFilterCombo();
        Q_EMIT hasTOC(false);
        return;
    }

    m_model->fill(syn);
    refreshScopeFilterCombo();
    applyScopeFilter();
    Q_EMIT hasTOC(!m_model->isEmpty());
}

void TOC::notifyCurrentPageChanged(int, int)
{
    m_model->setCurrentViewport(m_document->viewport());
    refreshScopeFilterCombo();
    applyScopeFilter();
}

void TOC::notifyPageChanged(int page, int flags)
{
    if (!(flags & Okular::DocumentObserver::Annotations) || !m_treeView) {
        return;
    }

    if (m_outlineDelegate) {
        m_outlineDelegate->clearRedbeamCaches(page);
    }
    refreshScopeFilterCombo();
    applyScopeFilter();
    m_treeView->viewport()->update();
}

void TOC::notifyContentsCleared(int flags)
{
    if (!(flags & Okular::DocumentObserver::Annotations) || !m_treeView) {
        return;
    }

    if (m_outlineDelegate) {
        m_outlineDelegate->clearRedbeamCaches();
    }
    refreshScopeFilterCombo();
    applyScopeFilter();
    m_treeView->viewport()->update();
}

void TOC::prepareForReload()
{
    if (m_model->isEmpty()) {
        return;
    }

    const QList<QModelIndex> list = expandedNodes();
    TOCModel *m = m_model;
    m_model = new TOCModel(m_document, m_treeView);
    m_model->setOldModelData(m, list);
    m->setParent(nullptr);
}

void TOC::rollbackReload()
{
    if (!m_model->hasOldModelData()) {
        return;
    }

    TOCModel *m = m_model;
    m_model = m->clearOldModelData();
    m_model->setParent(m_treeView);
    delete m;
}

void TOC::finishReload()
{
    m_treeView->setModel(m_model);
    m_model->setParent(m_treeView);
    refreshScopeFilterCombo();
    applyScopeFilter();
}

QList<QModelIndex> TOC::expandedNodes(const QModelIndex &parent) const
{
    QList<QModelIndex> list;
    for (int i = 0; i < m_model->rowCount(parent); i++) {
        const QModelIndex index = m_model->index(i, 0, parent);
        if (m_treeView->isExpanded(index)) {
            list << index;
        }
        if (m_model->hasChildren(index)) {
            list << expandedNodes(index);
        }
    }
    return list;
}

void TOC::reparseConfig()
{
    m_searchLine->setCaseSensitivity(Okular::Settings::contentsSearchCaseSensitive() ? Qt::CaseSensitive : Qt::CaseInsensitive);
    m_searchLine->setRegularExpression(Okular::Settings::contentsSearchRegularExpression());
    m_treeView->update();
}

void TOC::slotExecuted(const QModelIndex &index)
{
    if (!index.isValid()) {
        return;
    }

    QString url = m_model->urlForIndex(index);
    if (!url.isEmpty()) {
        Okular::BrowseAction action(QUrl::fromLocalFile(url));
        m_document->processAction(&action);
        return;
    }

    QString externalFileName = m_model->externalFileNameForIndex(index);
    Okular::DocumentViewport viewport = m_model->viewportForIndex(index);
    if (!externalFileName.isEmpty()) {
        Okular::GotoAction action(externalFileName, viewport);
        m_document->processAction(&action);
    } else if (viewport.isValid()) {
        m_document->setViewport(viewport);
    }
}

void TOC::saveSearchOptions()
{
    Okular::Settings::setContentsSearchRegularExpression(m_searchLine->regularExpression());
    Okular::Settings::setContentsSearchCaseSensitive(m_searchLine->caseSensitivity() == Qt::CaseSensitive ? true : false);
    Okular::Settings::self()->save();
}

void TOC::slotScopeFilterChanged()
{
    applyScopeFilter();
}

void TOC::refreshScopeFilterCombo()
{
    if (!m_scopeFilterCombo || !m_document) {
        return;
    }

    const QString currentScope = m_scopeFilterCombo->currentData().toString();
    QSignalBlocker blocker(m_scopeFilterCombo);
    m_scopeFilterCombo->clear();
    m_scopeFilterCombo->addItem(i18n("All Redbeam scopes"), QString());

    const QString documentPath = m_document->currentDocument().toDisplayString(QUrl::PreferLocalFile);
    QSettings settings;
    const QByteArray raw = settings.value(QStringLiteral("Redbeam/ScopeSidebar/%1/scopes").arg(redbeamTocDocumentFingerprint(documentPath))).toByteArray();
    const QJsonArray scopes = QJsonDocument::fromJson(raw).array();
    for (const QJsonValue &value : scopes) {
        const QJsonObject object = value.toObject();
        const QString id = object.value(QStringLiteral("id")).toString();
        const QString label = object.value(QStringLiteral("label")).toString();
        if (id.isEmpty() || label.isEmpty()) {
            continue;
        }
        m_scopeFilterCombo->addItem(label, redbeamTocScopeSlug(id));
    }

    const int restoredIndex = m_scopeFilterCombo->findData(currentScope);
    m_scopeFilterCombo->setCurrentIndex(restoredIndex >= 0 ? restoredIndex : 0);
    m_scopeFilterCombo->setVisible(m_scopeFilterCombo->count() > 1);
}

void TOC::applyScopeFilter()
{
    if (!m_scopeFilterCombo || !m_model || !m_treeView) {
        return;
    }

    const QString scopeSlug = m_scopeFilterCombo->currentData().toString();
    const int rows = m_model->rowCount(QModelIndex());
    for (int row = 0; row < rows; ++row) {
        const QModelIndex index = m_model->index(row, 0, QModelIndex());
        const bool match = indexOrChildMatchesScope(index, scopeSlug);
        const bool hide = !scopeSlug.isEmpty() && !match;
        m_treeView->setRowHidden(row, QModelIndex(), hide);
    }
}

bool TOC::indexOrChildMatchesScope(const QModelIndex &index, const QString &scopeSlug) const
{
    if (!index.isValid()) {
        return false;
    }

    bool ok = false;
    const int pageIndex = index.data(TOCModel::PageRole).toString().toInt(&ok) - 1;
    if (ok && pageContainsScope(pageIndex, scopeSlug)) {
        return true;
    }

    const int childRows = m_model->rowCount(index);
    bool childMatch = false;
    for (int row = 0; row < childRows; ++row) {
        const QModelIndex child = m_model->index(row, 0, index);
        const bool match = indexOrChildMatchesScope(child, scopeSlug);
        m_treeView->setRowHidden(row, index, !scopeSlug.isEmpty() && !match);
        childMatch = childMatch || match;
    }
    return childMatch;
}

bool TOC::pageContainsScope(int pageIndex, const QString &scopeSlug) const
{
    if (!m_document || scopeSlug.isEmpty() || pageIndex < 0 || pageIndex >= static_cast<int>(m_document->pages())) {
        return false;
    }
    const Okular::Page *page = m_document->page(pageIndex);
    if (!page) {
        return false;
    }
    const QString marker = QStringLiteral("-scope-%1-").arg(scopeSlug);
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (annotation && annotation->uniqueName().contains(marker) && annotation->uniqueName().startsWith(QStringLiteral("redbeam-"))) {
            return true;
        }
    }
    return false;
}

void TOC::contextMenuEvent(QContextMenuEvent *e)
{
    QModelIndex index = m_treeView->currentIndex();
    if (!index.isValid()) {
        return;
    }

    Okular::DocumentViewport viewport = m_model->viewportForIndex(index);

    Q_EMIT rightClick(viewport, e->globalPos(), m_model->data(index).toString());
}

void TOC::expandRecursively()
{
    QList<QModelIndex> worklist = {m_treeView->currentIndex()};
    if (!worklist[0].isValid()) {
        return;
    }
    while (!worklist.isEmpty()) {
        QModelIndex index = worklist.takeLast();
        m_treeView->expand(index);
        for (int i = 0; i < m_model->rowCount(index); i++) {
            worklist += m_model->index(i, 0, index);
        }
    }
}

void TOC::collapseRecursively()
{
    QList<QModelIndex> worklist = {m_treeView->currentIndex()};
    if (!worklist[0].isValid()) {
        return;
    }
    while (!worklist.isEmpty()) {
        QModelIndex index = worklist.takeLast();
        m_treeView->collapse(index);
        for (int i = 0; i < m_model->rowCount(index); i++) {
            worklist += m_model->index(i, 0, index);
        }
    }
}

void TOC::expandAll()
{
    m_treeView->expandAll();
}

void TOC::collapseAll()
{
    m_treeView->collapseAll();
}
