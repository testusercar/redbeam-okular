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
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLayout>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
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
}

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
    m_treeView->setUniformRowHeights(true);
    m_treeView->setIndentation(14);
    m_treeView->setProperty("redbeamSingleLineContents", true);
    m_treeView->setItemDelegate(new PageItemDelegate(m_treeView, m_document));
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

    if (auto *delegate = qobject_cast<PageItemDelegate *>(m_treeView->itemDelegate())) {
        delegate->clearScopeMarkerCache(page);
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

    if (auto *delegate = qobject_cast<PageItemDelegate *>(m_treeView->itemDelegate())) {
        delegate->clearScopeMarkerCache();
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
