/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamprojectnavigation.h"
#include "redbeamicons.h"

#include <KLocalizedString>

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFont>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QModelIndex>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace
{
class ProjectFileFilter final : public QSortFilterProxyModel
{
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    void setTreeView(QTreeView *tree)
    {
        m_tree = tree;
    }

    void setCurrentPath(const QString &path)
    {
        m_currentPath = QDir::cleanPath(QDir::fromNativeSeparators(path));
        invalidate();
    }

    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override
    {
        if (role == Qt::DecorationRole && index.column() == 0) {
            const QModelIndex sourceIndex = mapToSource(index);
            auto *model = qobject_cast<QFileSystemModel *>(sourceModel());
            if (model) {
                const QFileInfo info(model->filePath(sourceIndex));
                if (info.isDir()) {
                    return RedbeamIcons::icon(m_tree && m_tree->isExpanded(index) ? QStringLiteral("folder-open") : QStringLiteral("folder"));
                }
                if (info.suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0) {
                    return RedbeamIcons::icon(QStringLiteral("document-preview"),
                                              model->filePath(sourceIndex).compare(m_currentPath, Qt::CaseInsensitive) == 0
                                                  ? RedbeamIcons::Role::Selected
                                                  : RedbeamIcons::Role::Default);
                }
                return RedbeamIcons::icon(QStringLiteral("document"));
            }
        }
        if (role == Qt::FontRole && index.column() == 0) {
            const QModelIndex sourceIndex = mapToSource(index);
            if (auto *model = qobject_cast<QFileSystemModel *>(sourceModel()); model
                && model->filePath(sourceIndex).compare(m_currentPath, Qt::CaseInsensitive) == 0) {
                QFont font = QSortFilterProxyModel::data(index, role).value<QFont>();
                font.setWeight(QFont::DemiBold);
                return font;
            }
        }
        if (role == Qt::ToolTipRole && index.column() == 0) {
            const QModelIndex sourceIndex = mapToSource(index);
            if (auto *model = qobject_cast<QFileSystemModel *>(sourceModel())) {
                return QDir::toNativeSeparators(model->filePath(sourceIndex));
            }
        }
        return QSortFilterProxyModel::data(index, role);
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override
    {
        const QModelIndex sourceIndex = sourceModel()->index(sourceRow, 0, sourceParent);
        QModelIndex candidate = sourceIndex;
        while (candidate.isValid()) {
            const QString name = sourceModel()->data(candidate, Qt::DisplayRole).toString();
            if (name.compare(QStringLiteral(".redbeam"), Qt::CaseInsensitive) == 0) {
                return false;
            }
            candidate = candidate.parent();
        }
        return QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent);
    }

private:
    QPointer<QTreeView> m_tree;
    QString m_currentPath;
};
}

RedbeamProjectNavigation::RedbeamProjectNavigation(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("redbeamProjectFiles"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 7, 6);
    layout->setSpacing(6);

    auto *header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(4);
    m_projectNameLabel = new QLabel(i18n("Project files").toUpper(), this);
    m_projectNameLabel->setObjectName(QStringLiteral("redbeamProjectFilesTitle"));
    // Section headers are uppercase micro-labels with +0.8px tracking;
    // stylesheets cannot express letter-spacing, so set it on the font.
    QFont projectFont = m_projectNameLabel->font();
    projectFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
    m_projectNameLabel->setFont(projectFont);
    header->addWidget(m_projectNameLabel);
    // Breadcrumb replaces the caps title while drilled into a folder.
    m_breadcrumbRow = new QWidget(this);
    m_breadcrumbRow->setObjectName(QStringLiteral("redbeamProjectBreadcrumb"));
    m_breadcrumbLayout = new QHBoxLayout(m_breadcrumbRow);
    m_breadcrumbLayout->setContentsMargins(0, 0, 0, 0);
    m_breadcrumbLayout->setSpacing(1);
    m_breadcrumbRow->hide();
    header->addWidget(m_breadcrumbRow, 1);
    header->addStretch();
    m_searchButton = new QToolButton(this);
    m_searchButton->setObjectName(QStringLiteral("redbeamProjectSearchButton"));
    m_searchButton->setIcon(RedbeamIcons::icon(QStringLiteral("search")));
    m_searchButton->setToolTip(i18n("Search project files"));
    m_searchButton->setAccessibleName(i18n("Search project files"));
    m_searchButton->setAutoRaise(true);
    m_searchButton->setProperty("redbeamButton", true);
    m_searchButton->setFixedSize(30, 30);
    header->addWidget(m_searchButton);
    layout->addLayout(header);

    m_projectPathLabel = new QLabel(this);
    m_projectPathLabel->hide();

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setObjectName(QStringLiteral("redbeamProjectSearch"));
    m_searchEdit->setPlaceholderText(i18n("Find a file or folder"));
    m_searchEdit->addAction(RedbeamIcons::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setAccessibleName(i18n("Filter project files"));
    m_searchEdit->hide();
    layout->addWidget(m_searchEdit);

    m_refreshButton = new QToolButton(this);
    m_refreshButton->hide();

    m_fileSystemModel = new QFileSystemModel(this);
    m_fileSystemModel->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    m_fileSystemModel->setReadOnly(true);
    m_fileSystemModel->setOption(QFileSystemModel::DontWatchForChanges, false);

    auto *proxy = new ProjectFileFilter(this);
    m_proxyModel = proxy;
    m_proxyModel->setSourceModel(m_fileSystemModel);
    m_proxyModel->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxyModel->setFilterKeyColumn(0);
    m_proxyModel->setRecursiveFilteringEnabled(true);
    // Every row still passes through ProjectFileFilter. Auto-accepting all
    // children of the project root bypasses the explicit .redbeam exclusion.
    m_proxyModel->setAutoAcceptChildRows(false);

    m_tree = new QTreeView(this);
    m_tree->setObjectName(QStringLiteral("redbeamProjectTree"));
    m_tree->setModel(m_proxyModel);
    proxy->setTreeView(m_tree);
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setAnimated(false);
    m_tree->setRootIsDecorated(true);
    m_tree->setIndentation(12);
    m_tree->setIconSize(QSize(15, 15));
    m_tree->setTextElideMode(Qt::ElideMiddle);
    m_tree->setAllColumnsShowFocus(false);
    m_tree->setAccessibleName(i18n("Project file system"));
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setAlternatingRowColors(false);
    m_tree->setSortingEnabled(true);
    // Folder activation is handled in one place below, avoiding Qt's native
    // double-click expansion and our activation handler toggling twice.
    m_tree->setExpandsOnDoubleClick(false);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    for (int column = 1; column < 4; ++column) {
        m_tree->hideColumn(column);
    }
    layout->addWidget(m_tree, 1);

    auto *statusRow = new QHBoxLayout;
    statusRow->setContentsMargins(0, 0, 0, 0);
    statusRow->setSpacing(5);
    m_statusIcon = new QLabel(this);
    m_statusIcon->setFixedSize(14, 14);
    statusRow->addWidget(m_statusIcon);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("redbeamProjectFileStatus"));
    m_statusLabel->setProperty("secondary", true);
    m_statusLabel->setWordWrap(false);
    statusRow->addWidget(m_statusLabel, 1);
    layout->addLayout(statusRow);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &RedbeamProjectNavigation::applyFilter);
    connect(m_searchButton, &QToolButton::clicked, this, &RedbeamProjectNavigation::focusSearch);
    connect(m_refreshButton, &QToolButton::clicked, this, &RedbeamProjectNavigation::refreshRequested);
    // Single click opens files AND toggles folders; double-click drills in.
    connect(m_tree, &QTreeView::clicked, this, &RedbeamProjectNavigation::openIndex);
    connect(m_tree, &QTreeView::doubleClicked, this, &RedbeamProjectNavigation::handleDoubleClick);
    // Keyboard activation (Enter) mirrors the single-click behavior.
    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex &index) {
        // On Windows "activated" also fires for double-clicks, which
        // handleDoubleClick already covers; only act on keyboard activation.
        if (QApplication::mouseButtons() == Qt::NoButton) openIndex(index);
    });
    connect(m_tree, &QTreeView::customContextMenuRequested, this, &RedbeamProjectNavigation::showContextMenu);
    connect(m_tree, &QTreeView::expanded, this, [this](const QModelIndex &index) {
        Q_EMIT m_proxyModel->dataChanged(index, index, {Qt::DecorationRole});
        if (!m_filterActive) saveExpandedState();
    });
    connect(m_tree, &QTreeView::collapsed, this, [this](const QModelIndex &index) {
        Q_EMIT m_proxyModel->dataChanged(index, index, {Qt::DecorationRole});
        if (!m_filterActive) saveExpandedState();
    });
    connect(m_fileSystemModel, &QFileSystemModel::directoryLoaded, this, [this](const QString &path) {
        if (!m_filterActive && !m_rootPath.isEmpty()
            && QDir::cleanPath(path).startsWith(m_rootPath, Qt::CaseInsensitive)) {
            QTimer::singleShot(0, this, &RedbeamProjectNavigation::restoreExpandedState);
        }
    });
}

void RedbeamProjectNavigation::setProject(const QString &rootPath, const QString &projectName, const QString &storageModeName)
{
    m_rootPath = QDir::cleanPath(QDir::fromNativeSeparators(rootPath));
    m_drillPath.clear();
    m_projectNameLabel->setText(i18n("Project files").toUpper());
    m_projectNameLabel->setToolTip(QStringLiteral("%1\n%2\n%3").arg(projectName, QDir::toNativeSeparators(m_rootPath), storageModeName));
    m_projectPathLabel->setText(QDir::toNativeSeparators(m_rootPath));
    m_projectPathLabel->setToolTip(i18n("Project storage: %1", storageModeName));

    m_fileSystemModel->setRootPath(m_rootPath);
    applyRootIndex();
    rebuildBreadcrumb();
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    QTimer::singleShot(0, this, &RedbeamProjectNavigation::restoreExpandedState);
    QTimer::singleShot(250, this, &RedbeamProjectNavigation::restoreExpandedState);
}

void RedbeamProjectNavigation::applyRootIndex()
{
    const QString rootPath = m_drillPath.isEmpty() ? m_rootPath : m_drillPath;
    const QModelIndex sourceRoot = m_fileSystemModel->index(rootPath);
    m_tree->setRootIndex(m_proxyModel->mapFromSource(sourceRoot));
}

void RedbeamProjectNavigation::drillInto(const QString &absolutePath)
{
    QString cleaned = QDir::cleanPath(QDir::fromNativeSeparators(absolutePath));
    if (m_rootPath.isEmpty()) {
        return;
    }
    // Only folders inside the project can become the root; the project root
    // itself clears the drill.
    if (cleaned.compare(m_rootPath, Qt::CaseInsensitive) == 0) {
        cleaned.clear();
    } else if (!cleaned.startsWith(m_rootPath + QLatin1Char('/'), Qt::CaseInsensitive) || !QFileInfo(cleaned).isDir()) {
        return;
    }
    if (m_drillPath == cleaned) {
        return;
    }
    m_drillPath = cleaned;
    m_lastDrillElapsed.restart();
    applyRootIndex();
    rebuildBreadcrumb();
    if (!m_filterActive) {
        restoreExpandedState();
    }
}

void RedbeamProjectNavigation::rebuildBreadcrumb()
{
    if (!m_breadcrumbRow || !m_breadcrumbLayout) {
        return;
    }
    while (QLayoutItem *item = m_breadcrumbLayout->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    const bool drilled = !m_drillPath.isEmpty();
    m_projectNameLabel->setVisible(!drilled);
    m_breadcrumbRow->setVisible(drilled);
    if (!drilled) {
        return;
    }

    // Root name › … › current folder; every segment navigates back up.
    QStringList segments;
    QStringList segmentPaths;
    segments.append(QFileInfo(m_rootPath).fileName());
    segmentPaths.append(m_rootPath);
    const QString relative = QDir(m_rootPath).relativeFilePath(m_drillPath);
    QString runningPath = m_rootPath;
    const QStringList parts = relative.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        runningPath += QLatin1Char('/') + part;
        segments.append(part);
        segmentPaths.append(runningPath);
    }
    // Long paths collapse their middle to an ellipsis segment.
    QList<int> visible;
    if (segments.size() <= 3) {
        for (int i = 0; i < segments.size(); ++i) visible.append(i);
    } else {
        visible << 0 << -1 << segments.size() - 2 << segments.size() - 1;
    }
    for (int position = 0; position < visible.size(); ++position) {
        const int segmentIndex = visible.at(position);
        if (position > 0) {
            auto *separator = new QLabel(QStringLiteral("›"), m_breadcrumbRow);
            separator->setProperty("secondary", true);
            m_breadcrumbLayout->addWidget(separator);
        }
        if (segmentIndex < 0) {
            auto *ellipsis = new QLabel(QStringLiteral("…"), m_breadcrumbRow);
            ellipsis->setProperty("secondary", true);
            ellipsis->setToolTip(QDir::toNativeSeparators(m_drillPath));
            m_breadcrumbLayout->addWidget(ellipsis);
            continue;
        }
        auto *segment = new QToolButton(m_breadcrumbRow);
        segment->setObjectName(QStringLiteral("redbeamProjectCrumb"));
        segment->setText(m_breadcrumbRow->fontMetrics().elidedText(segments.at(segmentIndex), Qt::ElideMiddle, 120));
        segment->setToolTip(QDir::toNativeSeparators(segmentPaths.at(segmentIndex)));
        segment->setAutoRaise(true);
        segment->setCursor(Qt::PointingHandCursor);
        const bool isCurrent = segmentIndex == segments.size() - 1;
        segment->setEnabled(!isCurrent);
        QFont crumbFont = segment->font();
        crumbFont.setPixelSize(11);
        if (isCurrent) crumbFont.setWeight(QFont::DemiBold);
        segment->setFont(crumbFont);
        segment->setStyleSheet(QStringLiteral(
            "QToolButton { border:0; border-radius:4px; padding:2px 4px; background:transparent; }"
            "QToolButton:hover { background:rgba(127,127,127,0.18); }"
            "QToolButton:disabled { color:palette(text); }"));
        const QString targetPath = segmentPaths.at(segmentIndex);
        connect(segment, &QToolButton::clicked, this, [this, targetPath] { drillInto(targetPath); });
        m_breadcrumbLayout->addWidget(segment);
    }
    m_breadcrumbLayout->addStretch(1);
}

void RedbeamProjectNavigation::focusSearch()
{
    m_searchEdit->show();
    m_searchEdit->setFocus(Qt::ShortcutFocusReason);
    m_searchEdit->selectAll();
}

void RedbeamProjectNavigation::setDocuments(const QList<RedbeamDocumentRecord> &documents)
{
    m_documentCount = documents.size();
    m_statusLabel->setText(i18np("%1 indexed document", "%1 indexed documents", m_documentCount));
    m_statusIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("check"), RedbeamIcons::Role::Muted).pixmap(14, 14));
}

void RedbeamProjectNavigation::setCurrentDocument(const QString &path)
{
    if (auto *proxy = static_cast<ProjectFileFilter *>(m_proxyModel)) {
        proxy->setCurrentPath(path);
    }
}

void RedbeamProjectNavigation::setIndexing(bool indexing, const QString &message)
{
    m_refreshButton->setEnabled(!indexing);
    if (!message.isEmpty()) {
        m_statusLabel->setText(message);
    } else if (indexing) {
        m_statusLabel->setText(i18n("Indexing project files…"));
    } else {
        m_statusLabel->setText(i18np("%1 indexed document", "%1 indexed documents", m_documentCount));
    }
    m_statusIcon->setPixmap(RedbeamIcons::icon(indexing ? QStringLiteral("refresh") : QStringLiteral("check"), RedbeamIcons::Role::Muted).pixmap(14, 14));
}

void RedbeamProjectNavigation::applyFilter(const QString &text)
{
    const QString escaped = QRegularExpression::escape(text.trimmed());
    const bool activatingFilter = !escaped.isEmpty() && !m_filterActive;
    if (activatingFilter) {
        saveExpandedState();
    }
    m_filterActive = !escaped.isEmpty();
    m_proxyModel->setFilterRegularExpression(QRegularExpression(escaped, QRegularExpression::CaseInsensitiveOption));
    if (m_filterActive) {
        m_tree->expandAll();
        if (m_proxyModel->rowCount(m_tree->rootIndex()) == 0) {
            m_statusLabel->setText(i18n("No files match \"%1\"", text.trimmed()));
        } else {
            m_statusLabel->setText(i18np("%1 indexed document", "%1 indexed documents", m_documentCount));
        }
    } else {
        m_tree->collapseAll();
        restoreExpandedState();
        m_statusLabel->setText(i18np("%1 indexed document", "%1 indexed documents", m_documentCount));
    }
}

void RedbeamProjectNavigation::openIndex(const QModelIndex &index)
{
    if (!index.isValid()) {
        return;
    }
    // A drill re-roots the tree mid double-click; the trailing release lands
    // on whatever moved under the cursor. Swallow it.
    if (m_lastDrillElapsed.isValid() && m_lastDrillElapsed.elapsed() < 400) {
        return;
    }
    const QModelIndex sourceIndex = m_proxyModel->mapToSource(index);
    if (m_fileSystemModel->isDir(sourceIndex)) {
        m_tree->setExpanded(index, !m_tree->isExpanded(index));
        return;
    }
    const QString path = m_fileSystemModel->filePath(sourceIndex);
    if (QFileInfo(path).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0 && QFileInfo::exists(path)) {
        // A double-click delivers several click signals; open once.
        if (path == m_lastOpenedPath && m_lastOpenElapsed.isValid() && m_lastOpenElapsed.elapsed() < 400) {
            return;
        }
        m_lastOpenedPath = path;
        m_lastOpenElapsed.restart();
        Q_EMIT documentOpenRequested(QUrl::fromLocalFile(path));
    }
}

void RedbeamProjectNavigation::handleDoubleClick(const QModelIndex &index)
{
    if (!index.isValid() || m_filterActive) {
        return;
    }
    const QModelIndex sourceIndex = m_proxyModel->mapToSource(index);
    const QString path = m_fileSystemModel->filePath(sourceIndex);
    if (m_fileSystemModel->isDir(sourceIndex)) {
        drillInto(path);
        return;
    }
    // Double-clicking a file opens it (openIndex already ran for the first
    // click) and drills into its parent folder.
    if (QFileInfo(path).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0 && QFileInfo::exists(path)) {
        if (!(m_lastOpenElapsed.isValid() && path == m_lastOpenedPath && m_lastOpenElapsed.elapsed() < 400)) {
            m_lastOpenedPath = path;
            m_lastOpenElapsed.restart();
            Q_EMIT documentOpenRequested(QUrl::fromLocalFile(path));
        }
        drillInto(QFileInfo(path).absolutePath());
    }
}

QString RedbeamProjectNavigation::pathForIndex(const QModelIndex &index) const
{
    if (!index.isValid() || !m_proxyModel || !m_fileSystemModel) {
        return {};
    }
    return m_fileSystemModel->filePath(m_proxyModel->mapToSource(index));
}

QString RedbeamProjectNavigation::expansionSettingsKey() const
{
    const QByteArray digest = QCryptographicHash::hash(m_rootPath.toUtf8(), QCryptographicHash::Sha1).toHex();
    return QStringLiteral("Redbeam/Navigation/%1/expanded").arg(QString::fromLatin1(digest));
}

void RedbeamProjectNavigation::saveExpandedState()
{
    if (m_rootPath.isEmpty() || m_filterActive) {
        return;
    }
    QStringList expandedPaths;
    const QModelIndex root = m_tree->rootIndex();
    const auto collect = [&](const auto &self, const QModelIndex &parent) -> void {
        for (int row = 0; row < m_proxyModel->rowCount(parent); ++row) {
            const QModelIndex index = m_proxyModel->index(row, 0, parent);
            if (!index.isValid() || !m_tree->isExpanded(index)) {
                continue;
            }
            const QString relative = QDir(m_rootPath).relativeFilePath(pathForIndex(index));
            if (!relative.isEmpty() && relative != QLatin1String(".")) {
                expandedPaths.append(relative);
            }
            self(self, index);
        }
    };
    collect(collect, root);
    if (!m_drillPath.isEmpty()) {
        // Only the drilled subtree is visible; keep stored expansions outside
        // it so leaving the drill restores the full picture.
        const QString drillRelative = QDir(m_rootPath).relativeFilePath(m_drillPath);
        const QStringList stored = QSettings().value(expansionSettingsKey()).toStringList();
        for (const QString &relative : stored) {
            const bool insideDrill = relative.compare(drillRelative, Qt::CaseInsensitive) == 0
                || relative.startsWith(drillRelative + QLatin1Char('/'), Qt::CaseInsensitive);
            if (!insideDrill && !expandedPaths.contains(relative)) {
                expandedPaths.append(relative);
            }
        }
        if (!expandedPaths.contains(drillRelative)) {
            expandedPaths.append(drillRelative);
        }
    }
    QSettings().setValue(expansionSettingsKey(), expandedPaths);
}

void RedbeamProjectNavigation::restoreExpandedState()
{
    if (m_rootPath.isEmpty() || m_filterActive) {
        return;
    }
    const QStringList expandedPaths = QSettings().value(expansionSettingsKey()).toStringList();
    for (const QString &relative : expandedPaths) {
        const QModelIndex sourceIndex = m_fileSystemModel->index(QDir(m_rootPath).filePath(relative));
        const QModelIndex index = m_proxyModel->mapFromSource(sourceIndex);
        if (index.isValid()) {
            m_tree->setExpanded(index, true);
        }
    }
}

void RedbeamProjectNavigation::showContextMenu(const QPoint &position)
{
    const QModelIndex index = m_tree->indexAt(position);
    if (!index.isValid()) {
        return;
    }
    m_tree->setCurrentIndex(index);
    const QString path = pathForIndex(index);
    const QFileInfo info(path);
    if (!info.exists()) {
        return;
    }

    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (info.isDir()) {
        QAction *toggle = menu->addAction(RedbeamIcons::icon(m_tree->isExpanded(index) ? QStringLiteral("folder-open") : QStringLiteral("folder")),
                                          m_tree->isExpanded(index) ? i18n("Collapse folder") : i18n("Expand folder"));
        connect(toggle, &QAction::triggered, this, [this, index] { m_tree->setExpanded(index, !m_tree->isExpanded(index)); });
        QAction *drill = menu->addAction(RedbeamIcons::icon(QStringLiteral("folder-open")), i18n("Focus on this folder"));
        connect(drill, &QAction::triggered, this, [this, path] { drillInto(path); });
    } else if (info.suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0) {
        QAction *open = menu->addAction(RedbeamIcons::icon(QStringLiteral("document-open")), i18n("Open document"));
        connect(open, &QAction::triggered, this, [this, index] { openIndex(index); });
    }
    if (!m_drillPath.isEmpty()) {
        QAction *backToRoot = menu->addAction(RedbeamIcons::icon(QStringLiteral("arrow-left")), i18n("Back to project root"));
        connect(backToRoot, &QAction::triggered, this, [this] { drillInto(m_rootPath); });
    }
    menu->addSeparator();
    QAction *copyRelative = menu->addAction(RedbeamIcons::icon(QStringLiteral("copy")), i18n("Copy project path"));
    connect(copyRelative, &QAction::triggered, this, [this, path] {
        QApplication::clipboard()->setText(QDir::toNativeSeparators(QDir(m_rootPath).relativeFilePath(path)));
    });
    QAction *copyFull = menu->addAction(RedbeamIcons::icon(QStringLiteral("copy")), i18n("Copy full path"));
    connect(copyFull, &QAction::triggered, this, [path] { QApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
    menu->addSeparator();
    QAction *refresh = menu->addAction(RedbeamIcons::icon(QStringLiteral("view-refresh")), i18n("Refresh project files"));
    connect(refresh, &QAction::triggered, this, &RedbeamProjectNavigation::refreshRequested);
    menu->popup(m_tree->viewport()->mapToGlobal(position));
}
