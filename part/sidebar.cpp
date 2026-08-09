/*
    SPDX-FileCopyrightText: 2007 Pino Toscano <pino@kde.org>
    SPDX-FileCopyrightText: 2009 Eike Hein <hein@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "sidebar.h"

#include <qaction.h>
#include <qapplication.h>
#include <qcursor.h>
#include <qevent.h>
#include <qfont.h>
#include <qfontmetrics.h>
#include <qlabel.h>
#include <qlayout.h>
#include <qlist.h>
#include <qmimedata.h>
#include <qpainter.h>
#include <qproxystyle.h>
#include <qscrollbar.h>
#include <qsplitter.h>
#include <qtabbar.h>
#include <qtabwidget.h>
#include <qstyleoption.h>

#include <KLocalizedString>
#include <kcolorscheme.h>
#include <kiconloader.h>
#include <kurlmimedata.h>
#include <qmenu.h>

#include "settings.h"

namespace
{
// The application stylesheet routes QTabBar painting through QStyleSheetStyle,
// which ignores any widget-level QStyle proxy, rotates West tab labels -90
// degrees, and start-aligns them (the bottom of the tab once rotated).
// Painting the rail directly keeps the icons upright and centered regardless
// of the active style configuration.
class NavigationRailTabBar final : public QTabBar
{
public:
    explicit NavigationRailTabBar(QWidget *parent = nullptr)
        : QTabBar(parent)
    {
        setAttribute(Qt::WA_Hover, true);
        setMouseTracking(true);
    }

protected:
    QSize tabSizeHint(int index) const override
    {
        Q_UNUSED(index)
        return QSize(44, 44);
    }

    QSize minimumTabSizeHint(int index) const override
    {
        return tabSizeHint(index);
    }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter painter(this);
        const bool dark = palette().color(QPalette::Window).lightness() < 128;
        painter.fillRect(rect(), dark ? QColor(QStringLiteral("#101114")) : QColor(QStringLiteral("#FBFBFC")));
        painter.fillRect(QRect(width() - 1, 0, 1, height()), dark ? QColor(QStringLiteral("#24272D")) : QColor(QStringLiteral("#E4E6EA")));
        const int hovered = underMouse() ? tabAt(mapFromGlobal(QCursor::pos())) : -1;
        for (int index = 0; index < count(); ++index) {
            const QRect tab = tabRect(index);
            if (index == currentIndex()) {
                painter.fillRect(tab, dark ? QColor(QStringLiteral("#292D34")) : QColor(QStringLiteral("#E1E3E8")));
            } else if (index == hovered) {
                painter.fillRect(tab, dark ? QColor(QStringLiteral("#22252B")) : QColor(QStringLiteral("#E9EAEE")));
            }
            QRect iconRect(0, 0, 18, 18);
            iconRect.moveCenter(tab.center());
            tabIcon(index).paint(&painter, iconRect, Qt::AlignCenter, isTabEnabled(index) ? QIcon::Normal : QIcon::Disabled);
        }
    }

    bool event(QEvent *e) override
    {
        const bool handled = QTabBar::event(e);
        switch (e->type()) {
        case QEvent::HoverEnter:
        case QEvent::HoverMove:
        case QEvent::HoverLeave:
            update();
            break;
        default:
            break;
        }
        return handled;
    }
};

class NavigationRailTabWidget final : public QTabWidget
{
public:
    explicit NavigationRailTabWidget(QWidget *parent = nullptr)
        : QTabWidget(parent)
    {
        setTabBar(new NavigationRailTabBar(this));
    }
};
}

/* Private storage. */
class Sidebar::Private
{
public:
    Private() = default;

    QSplitter *splitter = nullptr;
    QTabWidget *viewChooserTabs = nullptr;
    QWidget *sideContainer = nullptr;
    QVBoxLayout *vlay = nullptr;
    QWidget *sideWidget = nullptr;
    QWidget *bottomWidget = nullptr;
    bool splitterSizesSet = false;
};

Sidebar::Sidebar(QWidget *parent)
    : QWidget(parent)
    , d(new Private)
{
    QHBoxLayout *mainlay = new QHBoxLayout(this);
    mainlay->setContentsMargins(0, 0, 0, 0);
    mainlay->setSpacing(0);

    setAutoFillBackground(true);
    setAcceptDrops(true);

    d->splitter = new QSplitter(this);
    mainlay->addWidget(d->splitter);
    d->splitter->setOpaqueResize(true);
    d->splitter->setChildrenCollapsible(false);

    // d->sideContainer holds all the actual content
    d->sideContainer = new QWidget(d->splitter);
    d->sideContainer->setMinimumWidth(44);
    d->sideContainer->setMaximumWidth(600);
    d->vlay = new QVBoxLayout(d->sideContainer);
    d->vlay->setContentsMargins(0, 0, 0, 0);
    d->vlay->setSpacing(0);

    d->viewChooserTabs = new NavigationRailTabWidget(d->sideContainer);
    d->viewChooserTabs->setObjectName(QStringLiteral("redbeamNavigationTabs"));
    d->viewChooserTabs->setDocumentMode(true);
    d->viewChooserTabs->setTabPosition(QTabWidget::West);
    d->viewChooserTabs->setIconSize(QSize(18, 18));
    d->viewChooserTabs->tabBar()->setObjectName(QStringLiteral("redbeamNavigationRail"));
    d->viewChooserTabs->tabBar()->setExpanding(false);
    d->viewChooserTabs->tabBar()->setUsesScrollButtons(false);
    d->viewChooserTabs->tabBar()->setFocusPolicy(Qt::TabFocus);
    d->viewChooserTabs->tabBar()->setAccessibleName(i18n("Document navigation views"));
    d->vlay->addWidget(d->viewChooserTabs);

    connect(d->splitter, &QSplitter::splitterMoved, this, &Sidebar::splitterMoved);
}

Sidebar::~Sidebar()
{
    delete d;
}

int Sidebar::addItem(QWidget *widget, const QIcon &icon, const QString &text)
{
    if (!widget) {
        return -1;
    }

    widget->setParent(d->viewChooserTabs);
    d->viewChooserTabs->addTab(widget, icon, text);
    const int thisTabIndex = d->viewChooserTabs->count() - 1;
    // The navigation switcher is a stable vertical rail. Labels stay available
    // as tooltips and accessible names while the contextual panel owns the
    // remaining width.
    d->viewChooserTabs->setTabText(thisTabIndex, QString());
    d->viewChooserTabs->setIconSize(QSize(17, 17));
    d->viewChooserTabs->setTabToolTip(thisTabIndex, text);
    return thisTabIndex;
}

void Sidebar::setMainWidget(QWidget *widget)
{
    delete d->sideWidget;
    d->sideWidget = widget;
    if (d->sideWidget) {
        // setting the splitter as parent for the widget automatically plugs it
        // into the splitter, neat!
        d->sideWidget->setParent(d->splitter);
        setFocusProxy(widget);

        if (!d->splitterSizesSet) {
            QList<int> splitterSizes = Okular::Settings::splitterSizes();
            if (splitterSizes.isEmpty()) {
                // the first time use 1/10 for the panel and 9/10 for the pageView
                splitterSizes.push_back(50);
                splitterSizes.push_back(500);
            }
            d->splitter->setSizes(splitterSizes);
            d->splitterSizesSet = true;
        }
    }
}

void Sidebar::setBottomWidget(QWidget *widget)
{
    delete d->bottomWidget;
    d->bottomWidget = widget;
    if (d->bottomWidget) {
        d->bottomWidget->setParent(this);
        d->vlay->addWidget(d->bottomWidget);
    }
}

void Sidebar::setCurrentItem(QWidget *widget)
{
    d->viewChooserTabs->setCurrentWidget(widget);
}

QWidget *Sidebar::currentItem() const
{
    if (d->viewChooserTabs->currentIndex() == -1) {
        return nullptr;
    }

    return d->viewChooserTabs->currentWidget();
}

void Sidebar::setSidebarVisibility(bool visible)
{
    d->sideContainer->setHidden(!visible);
}

bool Sidebar::isSidebarVisible() const
{
    return !d->sideContainer->isHidden();
}

void Sidebar::moveSplitter(int sideWidgetSize)
{
    QList<int> splitterSizeList = d->splitter->sizes();
    const int total = splitterSizeList.at(0) + splitterSizeList.at(1);
    splitterSizeList.replace(0, total - sideWidgetSize);
    splitterSizeList.replace(1, sideWidgetSize);
    d->splitter->setSizes(splitterSizeList);
}

QWidget *Sidebar::getSideContainer() const
{
    return d->sideContainer;
}

void Sidebar::splitterMoved(int /*pos*/, int index)
{
    // if the side panel has been resized, save splitter sizes
    if (index == 1) {
        saveSplitterSize();
    }
}

void Sidebar::saveSplitterSize() const
{
    Okular::Settings::setSplitterSizes(d->splitter->sizes());
    Okular::Settings::self()->save();
}

void Sidebar::dragEnterEvent(QDragEnterEvent *event)
{
    event->setAccepted(event->mimeData()->hasUrls());
}

void Sidebar::dropEvent(QDropEvent *event)
{
    const QList<QUrl> list = KUrlMimeData::urlsFromMimeData(event->mimeData());
    Q_EMIT urlsDropped(list);
}
