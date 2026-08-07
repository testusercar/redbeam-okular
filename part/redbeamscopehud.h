/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAM_SCOPE_HUD_H
#define REDBEAM_SCOPE_HUD_H

#include "redbeamscopepanel.h"

#include <QPointer>
#include <QSize>
#include <QWidget>

class QFrame;
class QHBoxLayout;
class QToolButton;
class PageView;
class PageViewAnnotator;

class RedbeamScopeHud : public QWidget
{
    Q_OBJECT

public:
    explicit RedbeamScopeHud(RedbeamScopeStore *store, PageView *pageView, PageViewAnnotator *annotator, QWidget *parent = nullptr);

    void setScopePanel(RedbeamScopePanel *panel);
    void setWorkspaceHidden(bool hidden);

public Q_SLOTS:
    void refresh();
    void setCurrentScopeId(const QString &scopeId);

Q_SIGNALS:
    void currentScopeChanged(const QString &scopeId);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class OrientationTarget { Automatic, SelectedArea, Page, Scope };

    void rebuild();
    void updatePosition();
    void clearLayout();
    void finalizeLayoutSize();
    QWidget *desiredOverlayParent() const;
    void ensureOverlayParent();
    void setActiveScope(const QString &scopeId, bool expanded);
    void addScope();
    void launchTool(int tool, OrientationTarget orientationTarget = OrientationTarget::Automatic);
    void configureOrientationButton(QToolButton *button);
    QWidget *createRibbonComposition(const QList<RedbeamScopeDefinition> &scopes);
    QToolButton *createScopePill(const RedbeamScopeDefinition &scope, bool active);
    QFrame *createActionBar(const QString &scopeId);
    QToolButton *createActionButton(const QString &text, const QString &iconName, const QString &fallbackIconName, int tool, const QString &toolTip, bool showText);
    QToolButton *createAddButton(bool emptyState);

    QPointer<RedbeamScopeStore> m_store;
    QPointer<PageView> m_pageView;
    QPointer<PageViewAnnotator> m_annotator;
    QPointer<RedbeamScopePanel> m_scopePanel;
    QPointer<QWidget> m_overlayParent;
    QFrame *m_shell = nullptr;
    QHBoxLayout *m_shellLayout = nullptr;
    QString m_activeScopeId;
    QSize m_contentSize;
    bool m_expanded = false;
    bool m_rebuilding = false;
    bool m_workspaceHidden = false;
};

#endif
