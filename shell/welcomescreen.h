/*
    SPDX-FileCopyrightText: 2021 Jiří Wolker <woljiri@gmail.com>
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef WELCOMESCREEN_H
#define WELCOMESCREEN_H

#include <QPair>
#include <QUrl>
#include <QWidget>

class QAbstractButton;
class QLabel;
class QLineEdit;
class QListWidget;
class QShowEvent;
class QToolButton;
class RecentItemsModel;

class WelcomeScreen : public QWidget
{
    Q_OBJECT
public:
    explicit WelcomeScreen(QWidget *parent = nullptr);
    ~WelcomeScreen() override;

    void loadRecents();
    void setMaxRecentItems(int maxItems);

Q_SIGNALS:
    void openClicked();
    void closeClicked();
    void settingsClicked();
    void recentItemClicked(const QUrl &url);
    void forgetAllRecents();
    void forgetRecentItem(const QUrl &url);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private Q_SLOTS:
    void rebuildProjectLists();
    void setShowAll(bool showAll);

private:
    using RecentEntry = QPair<QString, QUrl>;

    void populateList(QListWidget *list, const QList<RecentEntry> &entries, bool pinned);
    void togglePinned(const QUrl &url);
    bool isPinned(const QUrl &url) const;
    QString normalizedPath(const QUrl &url) const;

    RecentItemsModel *m_recentsModel = nullptr;
    QWidget *m_titleBar = nullptr;
    QWidget *m_content = nullptr;
    QLineEdit *m_search = nullptr;
    QListWidget *m_pinnedList = nullptr;
    QListWidget *m_recentList = nullptr;
    QLabel *m_pinnedTitle = nullptr;
    QLabel *m_pinnedCount = nullptr;
    QLabel *m_recentCount = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QToolButton *m_viewAllButton = nullptr;
    QAbstractButton *m_restorePreviousWindows = nullptr;
    QList<RecentEntry> m_entries;
    QStringList m_pinnedPaths;
    int m_maxRecentItems = 12;
    bool m_showAll = false;
};

#endif // WELCOMESCREEN_H
