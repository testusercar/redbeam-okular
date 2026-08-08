/*
    SPDX-FileCopyrightText: 2021 Jiří Wolker <woljiri@gmail.com>
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "welcomescreen.h"

#include "gui/recentitemsmodel.h"
#include "redbeamdesignsystem.h"
#include "redbeamicons.h"
#include "../redbeam/redbeamsettingsservice.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QAction>
#include <QAbstractButton>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QShowEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <functional>

namespace
{
constexpr int ProjectRowHeight = 52;

class LaunchSwitch final : public QAbstractButton
{
public:
    explicit LaunchSwitch(QWidget *parent = nullptr)
        : QAbstractButton(parent)
    {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(34, 18);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool dark = palette().color(QPalette::Window).lightness() < 128;
        const QColor track = isChecked() ? (dark ? QColor(QStringLiteral("#F2F2F2")) : QColor(QStringLiteral("#1F1F1F")))
                                         : (dark ? QColor(QStringLiteral("#3A3A3A")) : QColor(QStringLiteral("#D0D0CC")));
        painter.setPen(Qt::NoPen);
        painter.setBrush(track);
        painter.drawRoundedRect(rect(), 9, 9);
        painter.setBrush(isChecked() ? (dark ? QColor(QStringLiteral("#050505")) : QColor(Qt::white))
                                     : (dark ? QColor(QStringLiteral("#B8B8B8")) : QColor(Qt::white)));
        const int knobX = isChecked() ? width() - 16 : 3;
        painter.drawEllipse(QRect(knobX, 3, 12, 12));
        if (hasFocus()) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(dark ? QColor(QStringLiteral("#D8D8D8")) : QColor(QStringLiteral("#555552")), 1));
            painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 9, 9);
        }
    }
};

class LaunchProjectRow final : public QWidget
{
public:
    LaunchProjectRow(const QString &name,
                     const QString &path,
                     bool pinned,
                     std::function<void()> open,
                     std::function<void()> togglePin,
                     QWidget *parent)
        : QWidget(parent)
        , m_open(std::move(open))
    {
        setObjectName(QStringLiteral("redbeamLaunchProjectRow"));
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(name);
        setToolTip(QDir::toNativeSeparators(path));

        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(10, 6, 8, 6);
        layout->setSpacing(10);

        auto *iconHost = new QLabel(this);
        iconHost->setObjectName(QStringLiteral("redbeamLaunchProjectIcon"));
        iconHost->setFixedSize(32, 32);
        iconHost->setAlignment(Qt::AlignCenter);
        iconHost->setPixmap(RedbeamIcons::icon(QStringLiteral("folder"), RedbeamIcons::Role::Default).pixmap(16, 16));
        layout->addWidget(iconHost);

        auto *labels = new QVBoxLayout;
        labels->setContentsMargins(0, 0, 0, 0);
        labels->setSpacing(1);
        auto *title = new QLabel(name, this);
        title->setObjectName(QStringLiteral("redbeamLaunchProjectTitle"));
        auto *subtitle = new QLabel(QDir::toNativeSeparators(path), this);
        subtitle->setObjectName(QStringLiteral("redbeamLaunchProjectPath"));
        subtitle->setTextInteractionFlags(Qt::NoTextInteraction);
        labels->addWidget(title);
        labels->addWidget(subtitle);
        layout->addLayout(labels, 1);

        auto *trailing = RedbeamDesign::iconButton(pinned ? QStringLiteral("bookmark") : QStringLiteral("chevron-right"),
                                                   pinned ? i18n("Unpin project") : i18n("Open project"),
                                                   this);
        trailing->setObjectName(pinned ? QStringLiteral("redbeamLaunchUnpin") : QStringLiteral("redbeamLaunchOpenRecent"));
        trailing->setFixedSize(28, 28);
        layout->addWidget(trailing);
        if (pinned) {
            connect(trailing, &QToolButton::clicked, this, [togglePin = std::move(togglePin)] { togglePin(); });
        } else {
            connect(trailing, &QToolButton::clicked, this, [this] { m_open(); });
        }
    }

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) {
            m_open();
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) {
            m_open();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

private:
    std::function<void()> m_open;
};

QFrame *horizontalDivider(QWidget *parent)
{
    auto *divider = new QFrame(parent);
    divider->setObjectName(QStringLiteral("redbeamLaunchDivider"));
    divider->setFrameShape(QFrame::HLine);
    divider->setFixedHeight(1);
    return divider;
}
}

WelcomeScreen::WelcomeScreen(QWidget *parent)
    : QWidget(parent)
    , m_recentsModel(new RecentItemsModel)
{
    Q_ASSERT(parent);
    setObjectName(QStringLiteral("redbeamLaunchHub"));
    setMinimumSize(760, 560);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_titleBar = new QWidget(this);
    m_titleBar->setObjectName(QStringLiteral("redbeamLaunchTitleBar"));
    m_titleBar->setFixedHeight(48);
    m_titleBar->installEventFilter(this);
    auto *titleLayout = new QHBoxLayout(m_titleBar);
    titleLayout->setContentsMargins(14, 0, 10, 0);
    titleLayout->setSpacing(8);
    auto *logo = new QLabel(m_titleBar);
    logo->setObjectName(QStringLiteral("redbeamLaunchLogo"));
    logo->setFixedSize(20, 20);
    logo->setPixmap(RedbeamIcons::icon(QStringLiteral("scan-line"), QColor(QStringLiteral("#FF4D55"))).pixmap(20, 20));
    titleLayout->addWidget(logo);
    auto *brand = new QLabel(i18n("REDBEAM"), m_titleBar);
    brand->setObjectName(QStringLiteral("redbeamLaunchBrand"));
    titleLayout->addWidget(brand);
    titleLayout->addStretch();
    auto *minimize = RedbeamDesign::iconButton(QStringLiteral("minus"), i18n("Minimize"), m_titleBar);
    minimize->setObjectName(QStringLiteral("redbeamLaunchMinimize"));
    minimize->setFixedSize(36, 32);
    titleLayout->addWidget(minimize);
    auto *close = RedbeamDesign::iconButton(QStringLiteral("x"), i18n("Close"), m_titleBar);
    close->setObjectName(QStringLiteral("redbeamLaunchClose"));
    close->setFixedSize(36, 32);
    titleLayout->addWidget(close);
    root->addWidget(m_titleBar);
    root->addWidget(horizontalDivider(this));

    auto *center = new QHBoxLayout;
    center->setContentsMargins(28, 24, 28, 18);
    center->addStretch();
    m_content = new QWidget(this);
    m_content->setObjectName(QStringLiteral("redbeamLaunchContent"));
    m_content->setMaximumWidth(1040);
    auto *content = new QVBoxLayout(m_content);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(10);

    auto *welcome = new QLabel(i18n("Welcome back"), m_content);
    welcome->setObjectName(QStringLiteral("redbeamLaunchHeading"));
    welcome->setFixedHeight(36);
    content->addWidget(welcome);
    auto *intro = new QLabel(i18n("Continue a recent estimate or open another project folder."), m_content);
    intro->setObjectName(QStringLiteral("redbeamLaunchIntro"));
    intro->setFixedHeight(20);
    content->addWidget(intro);

    auto *searchRow = new QHBoxLayout;
    searchRow->setContentsMargins(0, 2, 0, 4);
    searchRow->setSpacing(8);
    m_search = new QLineEdit(m_content);
    m_search->setObjectName(QStringLiteral("redbeamLaunchSearch"));
    m_search->setPlaceholderText(i18n("Search recent projects…"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(38);
    m_search->addAction(RedbeamIcons::icon(QStringLiteral("search"), RedbeamIcons::Role::Muted), QLineEdit::LeadingPosition);
    searchRow->addWidget(m_search, 1);
    auto *open = RedbeamDesign::textButton(i18n("Open project"), m_content, true);
    open->setObjectName(QStringLiteral("redbeamLaunchOpenProject"));
    open->setIcon(RedbeamIcons::icon(QStringLiteral("folder-open"), RedbeamIcons::Role::OnAccent));
    open->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    open->setMinimumHeight(38);
    searchRow->addWidget(open);
    content->addLayout(searchRow);

    auto sectionHeader = [this, content](const QString &title, QLabel **countLabel) -> QLabel * {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 1, 0, 0);
        auto *label = new QLabel(title.toUpper(), m_content);
        label->setObjectName(QStringLiteral("redbeamLaunchSectionLabel"));
        label->setFixedHeight(20);
        row->addWidget(label);
        row->addStretch();
        *countLabel = new QLabel(m_content);
        (*countLabel)->setObjectName(QStringLiteral("redbeamLaunchSectionMeta"));
        (*countLabel)->setFixedHeight(20);
        row->addWidget(*countLabel);
        content->addLayout(row);
        return label;
    };

    m_pinnedTitle = sectionHeader(i18n("Pinned"), &m_pinnedCount);
    m_pinnedList = new QListWidget(m_content);
    m_pinnedList->setObjectName(QStringLiteral("redbeamLaunchPinnedList"));
    m_pinnedList->setFrameShape(QFrame::NoFrame);
    m_pinnedList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pinnedList->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_pinnedList->setSelectionMode(QAbstractItemView::NoSelection);
    m_pinnedList->setContextMenuPolicy(Qt::CustomContextMenu);
    content->addWidget(m_pinnedList);

    sectionHeader(i18n("Recent"), &m_recentCount);
    m_recentList = new QListWidget(m_content);
    m_recentList->setObjectName(QStringLiteral("redbeamLaunchRecentList"));
    m_recentList->setFrameShape(QFrame::NoFrame);
    m_recentList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_recentList->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_recentList->setSelectionMode(QAbstractItemView::NoSelection);
    m_recentList->setContextMenuPolicy(Qt::CustomContextMenu);
    content->addWidget(m_recentList);

    m_emptyLabel = new QLabel(i18n("No recent projects yet. Open a project folder to get started."), m_content);
    m_emptyLabel->setObjectName(QStringLiteral("redbeamLaunchEmpty"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setMinimumHeight(80);
    content->addWidget(m_emptyLabel);

    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(0, 2, 0, 0);
    m_viewAllButton = RedbeamDesign::textButton(i18n("View all projects"), m_content);
    m_viewAllButton->setObjectName(QStringLiteral("redbeamLaunchViewAll"));
    m_viewAllButton->setIcon(RedbeamIcons::icon(QStringLiteral("contents")));
    m_viewAllButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    footer->addWidget(m_viewAllButton);
    footer->addStretch();
    auto *startupSettings = RedbeamDesign::textButton(i18n("Startup settings"), m_content);
    startupSettings->setObjectName(QStringLiteral("redbeamLaunchSettings"));
    startupSettings->setIcon(RedbeamIcons::icon(QStringLiteral("settings")));
    startupSettings->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    footer->addWidget(startupSettings);
    content->addLayout(footer);
    content->addStretch(1);

    center->addWidget(m_content, 1);
    center->addStretch();
    root->addLayout(center, 1);

    auto *restoreFrame = new QFrame(this);
    restoreFrame->setObjectName(QStringLiteral("redbeamLaunchRestorePanel"));
    auto *restoreLayout = new QHBoxLayout(restoreFrame);
    restoreLayout->setContentsMargins(22, 10, 20, 10);
    restoreLayout->setSpacing(10);
    auto *restoreIcon = new QLabel(restoreFrame);
    restoreIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("refresh"), RedbeamIcons::Role::Default).pixmap(18, 18));
    restoreLayout->addWidget(restoreIcon);
    auto *restoreText = new QVBoxLayout;
    restoreText->setSpacing(1);
    auto *restoreTitle = new QLabel(i18n("Restore previous windows on launch"), restoreFrame);
    restoreTitle->setObjectName(QStringLiteral("redbeamLaunchRestoreTitle"));
    restoreText->addWidget(restoreTitle);
    auto *restoreHelp = new QLabel(i18n("When enabled, bypass this hub and reopen prior project and context windows."), restoreFrame);
    restoreHelp->setObjectName(QStringLiteral("redbeamLaunchRestoreHelp"));
    restoreText->addWidget(restoreHelp);
    restoreLayout->addLayout(restoreText, 1);
    m_restorePreviousWindows = new LaunchSwitch(restoreFrame);
    m_restorePreviousWindows->setObjectName(QStringLiteral("redbeamLaunchRestoreSwitch"));
    m_restorePreviousWindows->setAccessibleName(i18n("Restore previous windows on launch"));
    m_restorePreviousWindows->setChecked(RedbeamSettingsService::instance()->value(QStringLiteral("general.restoreProjectWindows")).toBool());
    restoreLayout->addWidget(m_restorePreviousWindows);
    root->addWidget(restoreFrame);

    connect(minimize, &QToolButton::clicked, this, [this] { window()->showMinimized(); });
    connect(close, &QToolButton::clicked, this, &WelcomeScreen::closeClicked);
    connect(open, &QToolButton::clicked, this, &WelcomeScreen::openClicked);
    connect(startupSettings, &QToolButton::clicked, this, &WelcomeScreen::settingsClicked);
    connect(m_search, &QLineEdit::textChanged, this, &WelcomeScreen::rebuildProjectLists);
    connect(m_viewAllButton, &QToolButton::clicked, this, [this] { setShowAll(!m_showAll); });
    auto connectProjectMenu = [this](QListWidget *list) {
        connect(list, &QListWidget::customContextMenuRequested, this, [this, list](const QPoint &position) {
            QListWidgetItem *item = list->itemAt(position);
            if (!item) return;
            const QUrl url = item->data(Qt::UserRole).toUrl();
            if (!url.isValid()) return;
            QMenu menu(this);
            QAction *pin = menu.addAction(RedbeamIcons::icon(QStringLiteral("bookmark")),
                                          isPinned(url) ? i18n("Unpin project") : i18n("Pin project"));
            QAction *forget = menu.addAction(RedbeamIcons::icon(QStringLiteral("trash")), i18n("Remove from recent projects"));
            connect(pin, &QAction::triggered, this, [this, url] { togglePinned(url); });
            connect(forget, &QAction::triggered, this, [this, url] { Q_EMIT forgetRecentItem(url); });
            menu.exec(list->viewport()->mapToGlobal(position));
        });
    };
    connectProjectMenu(m_pinnedList);
    connectProjectMenu(m_recentList);
    connect(m_restorePreviousWindows, &QAbstractButton::toggled, this, [](bool enabled) {
        RedbeamSettingsService::instance()->setValue(QStringLiteral("general.restoreProjectWindows"), enabled);
    });
    connect(RedbeamSettingsService::instance(), &RedbeamSettingsService::settingChanged, this, [this](const QString &id, const QVariant &value) {
        if (id == QLatin1String("general.restoreProjectWindows") && m_restorePreviousWindows->isChecked() != value.toBool()) {
            m_restorePreviousWindows->setChecked(value.toBool());
        }
    });
}

WelcomeScreen::~WelcomeScreen()
{
    delete m_recentsModel;
}

bool WelcomeScreen::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_titleBar && event->type() == QEvent::MouseButtonPress) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::LeftButton && window()->windowHandle()) {
            window()->windowHandle()->startSystemMove();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void WelcomeScreen::showEvent(QShowEvent *event)
{
    loadRecents();
    QWidget::showEvent(event);
    if (m_search) m_search->setFocus(Qt::ActiveWindowFocusReason);
}

QString WelcomeScreen::normalizedPath(const QUrl &url) const
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    return QDir::cleanPath(path);
}

bool WelcomeScreen::isPinned(const QUrl &url) const
{
    return m_pinnedPaths.contains(normalizedPath(url), Qt::CaseInsensitive);
}

void WelcomeScreen::togglePinned(const QUrl &url)
{
    const QString path = normalizedPath(url);
    const auto it = std::find_if(m_pinnedPaths.cbegin(), m_pinnedPaths.cend(), [&path](const QString &entry) {
        return entry.compare(path, Qt::CaseInsensitive) == 0;
    });
    if (it == m_pinnedPaths.cend()) m_pinnedPaths.append(path);
    else m_pinnedPaths.removeAt(std::distance(m_pinnedPaths.cbegin(), it));
    KConfigGroup group = KSharedConfig::openConfig()->group(QStringLiteral("REDBEAM Launch Hub"));
    group.writeEntry(QStringLiteral("PinnedProjects"), m_pinnedPaths);
    group.sync();
    rebuildProjectLists();
}

void WelcomeScreen::loadRecents()
{
    m_recentsModel->loadEntries(KSharedConfig::openConfig()->group(QStringLiteral("Recent Projects")));
    m_entries.clear();
    for (int row = 0; row < m_recentsModel->rowCount(); ++row) {
        if (const auto *item = m_recentsModel->getItem(row)) m_entries.append({item->name, item->url});
    }
    m_pinnedPaths = KSharedConfig::openConfig()->group(QStringLiteral("REDBEAM Launch Hub"))
                        .readEntry(QStringLiteral("PinnedProjects"), QStringList());
    rebuildProjectLists();
}

void WelcomeScreen::setMaxRecentItems(int maxItems)
{
    m_maxRecentItems = qBound(1, maxItems, 100);
    m_recentsModel->setMaxItems(m_maxRecentItems);
    rebuildProjectLists();
}

void WelcomeScreen::setShowAll(bool showAll)
{
    m_showAll = showAll;
    m_viewAllButton->setText(showAll ? i18n("Show fewer projects") : i18n("View all projects"));
    rebuildProjectLists();
}

void WelcomeScreen::populateList(QListWidget *list, const QList<RecentEntry> &entries, bool pinned)
{
    list->clear();
    for (const RecentEntry &entry : entries) {
        auto *item = new QListWidgetItem(list);
        item->setSizeHint(QSize(0, ProjectRowHeight));
        item->setData(Qt::UserRole, entry.second);
        auto *row = new LaunchProjectRow(entry.first.isEmpty() ? QFileInfo(normalizedPath(entry.second)).fileName() : entry.first,
                                         normalizedPath(entry.second),
                                         pinned,
                                         [this, url = entry.second] { Q_EMIT recentItemClicked(url); },
                                         [this, url = entry.second] { togglePinned(url); },
                                         list);
        list->setItemWidget(item, row);
    }
    const int visibleRows = pinned ? qMin(entries.size(), 3) : qMin(entries.size(), m_showAll ? 7 : 4);
    list->setFixedHeight(qMax(0, visibleRows * ProjectRowHeight));
}

void WelcomeScreen::rebuildProjectLists()
{
    const QString needle = m_search ? m_search->text().trimmed() : QString();
    QList<RecentEntry> pinned;
    QList<RecentEntry> recent;
    for (const RecentEntry &entry : std::as_const(m_entries)) {
        const QString path = normalizedPath(entry.second);
        if (!needle.isEmpty() && !entry.first.contains(needle, Qt::CaseInsensitive) && !path.contains(needle, Qt::CaseInsensitive)) continue;
        if (isPinned(entry.second)) pinned.append(entry);
        else recent.append(entry);
    }
    const int limit = m_showAll ? m_maxRecentItems : qMin(4, m_maxRecentItems);
    if (recent.size() > limit) recent = recent.mid(0, limit);

    populateList(m_pinnedList, pinned, true);
    populateList(m_recentList, recent, false);
    m_pinnedList->setVisible(!pinned.isEmpty());
    if (m_pinnedTitle) m_pinnedTitle->setVisible(!pinned.isEmpty());
    m_pinnedCount->setVisible(!pinned.isEmpty());
    m_pinnedCount->setText(i18np("%1 project", "%1 projects", pinned.size()));
    m_recentCount->setText(i18np("%1 project", "%1 projects", recent.size()));
    m_recentCount->setToolTip(i18n("Up to %1 recent projects are kept, newest first.", m_maxRecentItems));
    m_emptyLabel->setText(needle.isEmpty() ? i18n("No recent projects yet. Open a project folder to get started.")
                                           : i18n("No projects match your search."));
    m_emptyLabel->setVisible(pinned.isEmpty() && recent.isEmpty());
    m_viewAllButton->setVisible(m_entries.size() > 4);
}
