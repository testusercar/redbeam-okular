/*
    SPDX-FileCopyrightText: 2004-2006 Albert Astals Cid <aacid@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef _OKULAR_TOC_H_
#define _OKULAR_TOC_H_

#include "core/document.h"
#include "core/observer.h"
#include <QModelIndex>
#include <qwidget.h>

#include "okularpart_export.h"

class QModelIndex;
class QComboBox;
class QTreeView;
class KTreeViewSearchLine;
class TOCModel;
class RedbeamSheetOutlineDelegate;

namespace Okular
{
class Document;
class PartTest;
}

class OKULARPART_EXPORT TOC : public QWidget, public Okular::DocumentObserver
{
    Q_OBJECT
    friend class Okular::PartTest;

public:
    TOC(QWidget *parent, Okular::Document *document);
    ~TOC() override;

    // inherited from DocumentObserver
    void notifySetup(const QList<Okular::Page *> &pages, int setupFlags) override;
    void notifyCurrentPageChanged(int previous, int current) override;
    void notifyPageChanged(int page, int flags) override;
    void notifyContentsCleared(int flags) override;

    void reparseConfig();

    void prepareForReload();
    void rollbackReload();
    void finishReload();

public Q_SLOTS:
    void expandRecursively();
    void collapseRecursively();
    void expandAll();
    void collapseAll();

Q_SIGNALS:
    void hasTOC(bool has);
    void rightClick(const Okular::DocumentViewport &, const QPoint, const QString &);

private Q_SLOTS:
    void slotExecuted(const QModelIndex &);
    void saveSearchOptions();
    void slotScopeFilterChanged();

protected:
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    QList<QModelIndex> expandedNodes(const QModelIndex &parent = QModelIndex()) const;
    void refreshScopeFilterCombo();
    void applyScopeFilter();
    bool indexOrChildMatchesScope(const QModelIndex &index, const QString &scopeSlug) const;
    bool pageContainsScope(int pageIndex, const QString &scopeSlug) const;

    Okular::Document *m_document;
    QTreeView *m_treeView;
    KTreeViewSearchLine *m_searchLine;
    QComboBox *m_scopeFilterCombo;
    TOCModel *m_model;
    RedbeamSheetOutlineDelegate *m_outlineDelegate = nullptr;
};

#endif
