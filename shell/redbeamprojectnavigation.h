/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPROJECTNAVIGATION_H
#define REDBEAMPROJECTNAVIGATION_H

#include "redbeamproject.h"

#include <QElapsedTimer>
#include <QUrl>
#include <QWidget>

class QFileSystemModel;
class QLabel;
class QLineEdit;
class QModelIndex;
class QPoint;
class QSortFilterProxyModel;
class QToolButton;
class QTreeView;

class RedbeamProjectNavigation : public QWidget
{
    Q_OBJECT

public:
    explicit RedbeamProjectNavigation(QWidget *parent = nullptr);

    void setProject(const QString &rootPath, const QString &projectName, const QString &storageModeName);
    void setDocuments(const QList<RedbeamDocumentRecord> &documents);
    void setCurrentDocument(const QString &path);
    void setIndexing(bool indexing, const QString &message = QString());
    void focusSearch();

Q_SIGNALS:
    void documentOpenRequested(const QUrl &url);
    void refreshRequested();

private Q_SLOTS:
    void applyFilter(const QString &text);
    void openIndex(const QModelIndex &index);
    void showContextMenu(const QPoint &position);
    void saveExpandedState();
    void restoreExpandedState();

private:
    QString pathForIndex(const QModelIndex &index) const;
    QString expansionSettingsKey() const;

    QString m_rootPath;
    QString m_lastOpenedPath;
    QElapsedTimer m_lastOpenElapsed;
    int m_documentCount = 0;
    bool m_filterActive = false;
    QLabel *m_projectNameLabel = nullptr;
    QLabel *m_projectPathLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_statusIcon = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_searchButton = nullptr;
    QToolButton *m_refreshButton = nullptr;
    QFileSystemModel *m_fileSystemModel = nullptr;
    QSortFilterProxyModel *m_proxyModel = nullptr;
    QTreeView *m_tree = nullptr;
};

#endif
