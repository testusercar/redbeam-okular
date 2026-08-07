/* This file was part of the KDE libraries (copied partially from kmenu.cpp)

    SPDX-License-Identifier: LGPL-2.0-only
*/

#include "okmenutitle.h"

#include <QApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QToolButton>

OKMenuTitle::OKMenuTitle(QMenu *menu, const QString &text, const QIcon &icon)
    : QWidgetAction(menu)
{
    Q_UNUSED(icon)
    QAction *buttonAction = new QAction(menu);
    QFont font = buttonAction->font();
    font.setBold(true);
    buttonAction->setFont(font);
    buttonAction->setText(text);

    QToolButton *titleButton = new QToolButton(menu);
    titleButton->setObjectName(QStringLiteral("okularMenuSectionTitle"));
    titleButton->installEventFilter(this); // prevent clicks on the title of the menu
    titleButton->setDefaultAction(buttonAction);
    titleButton->setFocusPolicy(Qt::NoFocus);
    titleButton->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    titleButton->setAutoRaise(true);
    titleButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setDefaultWidget(titleButton);
    setEnabled(false);
}

bool OKMenuTitle::eventFilter(QObject *object, QEvent *event)
{
    Q_UNUSED(object);

    if (event->type() == QEvent::Paint) {
        return QWidgetAction::eventFilter(object, event);
    } else if (event->type() == QEvent::KeyRelease) {
        // If we're receiving the key release event is because we just gained
        // focus though a key event, use the same key to move it to the next action
        if (static_cast<QMenu *>(parent())->activeAction() == this) {
            QKeyEvent *ke = static_cast<QKeyEvent *>(event);
            QKeyEvent newKe(QEvent::KeyPress, ke->key(), ke->modifiers(), ke->text(), ke->isAutoRepeat(), ke->count());
            QApplication::sendEvent(parent(), &newKe);
        }

        // TODO What happens when there's multiple OKMenuTitle or only OKMenuTitle in a menu
    }

    event->accept();
    return true;
}
