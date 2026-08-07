/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamscopehud.h"

#include "pageview.h"
#include "pageviewannotator.h"

#include "core/page.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QDateTime>
#include <QFile>
#include <QFontMetrics>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QRegularExpression>
#include <QSize>
#include <QSizePolicy>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVector>

#include <numeric>

#include <KLocalizedString>

namespace
{
constexpr int HudAreaTool = 1;
constexpr int HudCutoutTool = 2;
constexpr int HudPatternOriginTool = 3;
constexpr int HudPatternDirectionTool = 4;
constexpr int HudMarkupPolygonTool = 5;
constexpr int HudTextHighlightTool = 6;
constexpr int HudTextCalloutTool = 7;

void redbeamHudLog(const QString &message)
{
    static QFile logFile(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/redbeam-scope.log"));
    if (!logFile.isOpen()) {
        (void)logFile.open(QIODevice::Append | QIODevice::Text);
    }
    if (logFile.isOpen()) {
        logFile.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QStringLiteral(" hud ") + message + QLatin1Char('\n')).toUtf8());
        logFile.flush();
    }
}

QString redbeamHudWidgetName(QWidget *widget)
{
    if (!widget) {
        return QStringLiteral("null");
    }
    QString name = widget->objectName();
    if (name.isEmpty()) {
        name = QString::fromLatin1(widget->metaObject()->className());
    }
    return QStringLiteral("%1@%2").arg(name, QString::number(reinterpret_cast<quintptr>(widget), 16));
}

QColor redbeamHudScopeColor(const RedbeamScopeDefinition &scope)
{
    const QColor color(scope.parameters.value(QStringLiteral("scopeColor")).toString(QStringLiteral("#2d9cdb")));
    return color.isValid() ? color : QColor(QStringLiteral("#2d9cdb"));
}

QString redbeamHudScopeSlug(const QString &scopeId)
{
    QString slug = scopeId.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return slug.left(64);
}

bool redbeamHudHasSelectedArea(PageView *pageView, const QString &scopeId)
{
    if (!pageView) {
        return false;
    }
    const QString selectedAreaName = pageView->property("redbeamSelectedAreaUniqueName").toString();
    const int selectedAreaPage = pageView->property("redbeamSelectedAreaPage").toInt();
    const QString scopeSlug = redbeamHudScopeSlug(scopeId);
    if (scopeSlug.isEmpty() || !selectedAreaName.startsWith(QStringLiteral("redbeam-area-"))
        || !selectedAreaName.contains(QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-')) || !pageView->document()) {
        return false;
    }
    const Okular::Page *page = pageView->document()->page(selectedAreaPage);
    return page && page->annotation(selectedAreaName);
}

QString redbeamHudTextColor(const QColor &background)
{
    return background.lightnessF() < 0.52 ? QStringLiteral("#ffffff") : QStringLiteral("#111827");
}

QString redbeamHudCssColor(const QColor &color)
{
    return color.isValid() ? color.name(QColor::HexRgb) : QStringLiteral("#2d9cdb");
}

void redbeamHudApplyShadow(QWidget *widget, int alpha = 85, double blur = 22.0, double yOffset = 5.0)
{
    if (!widget) {
        return;
    }
    auto *shadow = new QGraphicsDropShadowEffect(widget);
    shadow->setBlurRadius(blur);
    shadow->setOffset(0.0, yOffset);
    shadow->setColor(QColor(0, 0, 0, alpha));
    widget->setGraphicsEffect(shadow);
}

int redbeamHudScopePillWidth(const QString &label, const QFontMetrics &metrics)
{
    return qBound(76, metrics.horizontalAdvance(label) + 38, 168);
}

constexpr int HudShadowBleed = 12;
constexpr int HudVisualBottomMargin = 2;
constexpr int HudToolbarHeight = 58;
constexpr int HudScopePillHeight = 50;
constexpr int HudToolGlyphWidth = 50;
constexpr int HudToolGlyphHeight = 48;
constexpr int HudToolTileWidth = 54;
constexpr int HudToolTileHeight = 50;

int redbeamHudActionButtonWidth(const QString &text, const QFontMetrics &metrics, bool showText)
{
    Q_UNUSED(text)
    Q_UNUSED(metrics)
    return showText ? HudToolTileWidth : 44;
}
} // namespace

RedbeamScopeHud::RedbeamScopeHud(RedbeamScopeStore *store, PageView *pageView, PageViewAnnotator *annotator, QWidget *parent)
    : QWidget(parent)
    , m_store(store)
    , m_pageView(pageView)
    , m_annotator(annotator)
{
    redbeamHudLog(QStringLiteral("hud-created initialParent=%1 pageView=%2 viewport=%3 store=%4")
                      .arg(redbeamHudWidgetName(parent), redbeamHudWidgetName(m_pageView), redbeamHudWidgetName(m_pageView ? m_pageView->viewport() : nullptr), m_store ? QStringLiteral("true") : QStringLiteral("false")));
    setObjectName(QStringLiteral("redbeamScopeHud"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);

    // Do not apply a root opacity graphics effect here: on the mixed QWidget/
    // shadow-heavy HUD it can suppress styled backgrounds/text while icons remain
    // visible on some builds. Keep transitions paint-safe until a compositor-safe
    // animation path is introduced.
    auto *rootLayout = new QHBoxLayout(this);
    rootLayout->setContentsMargins(HudShadowBleed, HudShadowBleed, HudShadowBleed, HudShadowBleed);
    rootLayout->setSpacing(0);

    m_shell = new QFrame(this);
    m_shell->setObjectName(QStringLiteral("redbeamScopeHudShell"));
    m_shell->setStyleSheet(QStringLiteral("QFrame#redbeamScopeHudShell { background: transparent; border: 0; }"));

    m_shellLayout = new QHBoxLayout(m_shell);
    m_shellLayout->setContentsMargins(0, 0, 0, 0);
    m_shellLayout->setSpacing(0);
    m_shellLayout->setAlignment(Qt::AlignBottom);
    rootLayout->addWidget(m_shell);

    ensureOverlayParent();

    if (m_store) {
        connect(m_store, &RedbeamScopeStore::scopesChanged, this, &RedbeamScopeHud::refresh);
    }

    refresh();
    const auto showWhenReady = [this]() {
        if (m_workspaceHidden) {
            hide();
            return;
        }
        ensureOverlayParent();
        refresh();
        show();
        raise();
        redbeamHudLog(QStringLiteral("hud-deferred-show visible=%1 parent=%2 geometry=%3,%4,%5,%6")
                          .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"), redbeamHudWidgetName(parentWidget()))
                          .arg(geometry().x())
                          .arg(geometry().y())
                          .arg(geometry().width())
                          .arg(geometry().height()));
    };
    QTimer::singleShot(0, this, showWhenReady);
    QTimer::singleShot(100, this, showWhenReady);
    QTimer::singleShot(500, this, showWhenReady);
    QTimer::singleShot(1500, this, showWhenReady);
}

void RedbeamScopeHud::setWorkspaceHidden(bool hidden)
{
    if (m_workspaceHidden == hidden) {
        if (hidden) hide();
        return;
    }
    m_workspaceHidden = hidden;
    if (hidden) {
        hide();
    } else {
        refresh();
    }
}

void RedbeamScopeHud::setScopePanel(RedbeamScopePanel *panel)
{
    if (m_scopePanel == panel) {
        return;
    }
    if (m_scopePanel) {
        disconnect(m_scopePanel, nullptr, this, nullptr);
    }
    m_scopePanel = panel;
    if (m_scopePanel) {
        connect(m_scopePanel, &RedbeamScopePanel::activeScopeChanged, this, &RedbeamScopeHud::setCurrentScopeId);
        if (!m_scopePanel->activeScopeId().isEmpty()) {
            setCurrentScopeId(m_scopePanel->activeScopeId());
        }
    }
}

void RedbeamScopeHud::refresh()
{
    if (m_workspaceHidden) {
        hide();
        return;
    }
    const int scopeCount = m_store ? m_store->scopes().size() : -1;
    redbeamHudLog(QStringLiteral("hud-refresh scopes=%1 active=%2 expanded=%3 parent=%4")
                      .arg(scopeCount)
                      .arg(m_activeScopeId.isEmpty() ? QStringLiteral("none") : m_activeScopeId, m_expanded ? QStringLiteral("true") : QStringLiteral("false"), redbeamHudWidgetName(parentWidget())));
    ensureOverlayParent();
    rebuild();
    updatePosition();
    show();
    raise();
    redbeamHudLog(QStringLiteral("hud-show visible=%1 hidden=%2 geometry=%3,%4,%5,%6 parent=%7")
                      .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"), isHidden() ? QStringLiteral("true") : QStringLiteral("false"))
                      .arg(geometry().x())
                      .arg(geometry().y())
                      .arg(geometry().width())
                      .arg(geometry().height())
                      .arg(redbeamHudWidgetName(parentWidget())));
}

void RedbeamScopeHud::setCurrentScopeId(const QString &scopeId)
{
    if (scopeId.isEmpty() || scopeId == m_activeScopeId) {
        return;
    }
    setActiveScope(scopeId, false);
}

bool RedbeamScopeHud::eventFilter(QObject *watched, QEvent *event)
{
    if (m_workspaceHidden) {
        return QWidget::eventFilter(watched, event);
    }
    if (event && event->type() == QEvent::Resize) {
        QTimer::singleShot(0, this, &RedbeamScopeHud::refresh);
    } else if (event && event->type() == QEvent::Show) {
        QTimer::singleShot(0, this, &RedbeamScopeHud::updatePosition);
    }
    return QWidget::eventFilter(watched, event);
}

void RedbeamScopeHud::rebuild()
{
    if (!m_shellLayout || m_rebuilding) {
        return;
    }
    m_rebuilding = true;
    clearLayout();

    const QList<RedbeamScopeDefinition> scopes = m_store ? m_store->scopes() : QList<RedbeamScopeDefinition>();
    redbeamHudLog(QStringLiteral("hud-rebuild scopes=%1 shell=%2")
                      .arg(scopes.size())
                      .arg(redbeamHudWidgetName(m_shell)));
    if (scopes.isEmpty()) {
        m_activeScopeId.clear();
        m_expanded = false;
        m_shellLayout->addWidget(createAddButton(true), 0, Qt::AlignBottom);
        finalizeLayoutSize();
        m_rebuilding = false;
        return;
    }

    bool activeStillExists = false;
    for (const RedbeamScopeDefinition &scope : scopes) {
        if (scope.id == m_activeScopeId) {
            activeStillExists = true;
            break;
        }
    }
    if (!activeStillExists) {
        m_activeScopeId = scopes.first().id;
        m_expanded = false;
    }

    m_shellLayout->addWidget(createRibbonComposition(scopes), 0, Qt::AlignBottom);
    finalizeLayoutSize();
    m_rebuilding = false;
}

void RedbeamScopeHud::updatePosition()
{
    if (m_workspaceHidden) {
        hide();
        return;
    }
    ensureOverlayParent();
    QWidget *container = parentWidget();
    QWidget *viewport = m_pageView ? m_pageView->viewport() : nullptr;
    if (!viewport) {
        viewport = m_pageView ? static_cast<QWidget *>(m_pageView) : container;
    }
    if (!container || !viewport) {
        redbeamHudLog(QStringLiteral("hud-geometry skipped container=%1 viewport=%2").arg(redbeamHudWidgetName(container), redbeamHudWidgetName(viewport)));
        return;
    }

    adjustSize();
    const QRect viewportRect = viewport == container ? container->rect() : QRect(viewport->mapTo(container, QPoint(0, 0)), viewport->size());
    if (viewportRect.width() <= 0 || viewportRect.height() <= 0) {
        redbeamHudLog(QStringLiteral("hud-geometry skipped emptyViewport parent=%1 viewport=%2 rect=%3,%4,%5,%6")
                          .arg(redbeamHudWidgetName(container), redbeamHudWidgetName(viewport))
                          .arg(viewportRect.x())
                          .arg(viewportRect.y())
                          .arg(viewportRect.width())
                          .arg(viewportRect.height()));
        return;
    }

    const QSize hint = sizeHint().expandedTo(minimumSize()).expandedTo(m_contentSize);
    const int maxWidth = qMax(260, viewportRect.width() - 32);
    const int width = qMin(qMax(hint.width(), m_contentSize.width()), maxWidth);
    const int height = qMax(44, qMax(hint.height(), m_contentSize.height()));
    const int x = viewportRect.left() + qMax(8, (viewportRect.width() - width) / 2);
    const int y = viewportRect.top() + qMax(0, viewportRect.height() - height - HudVisualBottomMargin);
    const QRect targetGeometry(x, y, width, height);
    if (geometry() != targetGeometry) {
        setGeometry(targetGeometry);
    }
    setVisible(true);
    raise();
    redbeamHudLog(QStringLiteral("hud-geometry x=%1 y=%2 w=%3 h=%4 viewport=%5,%6,%7,%8 hint=%9,%10 min=%11,%12 computed=%13,%14 visible=%15 parent=%16 viewportWidget=%17")
                      .arg(targetGeometry.x())
                      .arg(targetGeometry.y())
                      .arg(targetGeometry.width())
                      .arg(targetGeometry.height())
                      .arg(viewportRect.x())
                      .arg(viewportRect.y())
                      .arg(viewportRect.width())
                      .arg(viewportRect.height())
                      .arg(hint.width())
                      .arg(hint.height())
                      .arg(minimumSize().width())
                      .arg(minimumSize().height())
                      .arg(m_contentSize.width())
                      .arg(m_contentSize.height())
                      .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"), redbeamHudWidgetName(container), redbeamHudWidgetName(viewport)));
}

QWidget *RedbeamScopeHud::desiredOverlayParent() const
{
    if (m_pageView && m_pageView->parentWidget()) {
        return m_pageView->parentWidget();
    }
    if (m_pageView) {
        return m_pageView;
    }
    return parentWidget();
}

void RedbeamScopeHud::ensureOverlayParent()
{
    QWidget *container = desiredOverlayParent();
    if (!container) {
        redbeamHudLog(QStringLiteral("hud-parent missing desired parent"));
        return;
    }

    if (parentWidget() != container) {
        redbeamHudLog(QStringLiteral("hud-parent-change old=%1 new=%2 pageView=%3 viewport=%4")
                          .arg(redbeamHudWidgetName(parentWidget()), redbeamHudWidgetName(container), redbeamHudWidgetName(m_pageView), redbeamHudWidgetName(m_pageView ? m_pageView->viewport() : nullptr)));
        setParent(container);
        m_overlayParent = container;
        if (!m_workspaceHidden) {
            show();
        }
    } else {
        m_overlayParent = container;
    }

    container->installEventFilter(this);
    if (m_pageView) {
        m_pageView->installEventFilter(this);
        if (m_pageView->viewport()) {
            m_pageView->viewport()->installEventFilter(this);
        }
    }
}

void RedbeamScopeHud::clearLayout()
{
    while (QLayoutItem *item = m_shellLayout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->deleteLater();
        }
        delete item;
    }
    m_contentSize = QSize();
    if (m_shell) {
        m_shell->setMinimumSize(QSize(0, 0));
        m_shell->setMaximumSize(QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX));
    }
    setMinimumSize(QSize(0, 0));
    setMaximumSize(QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX));
}

void RedbeamScopeHud::finalizeLayoutSize()
{
    if (!m_shell || !m_shellLayout || !layout()) {
        return;
    }

    m_shellLayout->invalidate();
    m_shellLayout->activate();

    const QMargins shellMargins = m_shellLayout->contentsMargins();
    int shellWidth = shellMargins.left() + shellMargins.right();
    int shellHeight = shellMargins.top() + shellMargins.bottom();
    int visibleItems = 0;
    for (int i = 0; i < m_shellLayout->count(); ++i) {
        QLayoutItem *item = m_shellLayout->itemAt(i);
        QWidget *widget = item ? item->widget() : nullptr;
        if (!widget) {
            continue;
        }
        widget->adjustSize();
        const QSize widgetSize = widget->sizeHint().expandedTo(widget->minimumSizeHint()).expandedTo(widget->minimumSize()).expandedTo(widget->size());
        shellWidth += widgetSize.width();
        shellHeight = qMax(shellHeight, shellMargins.top() + shellMargins.bottom() + widgetSize.height());
        ++visibleItems;
    }
    if (visibleItems > 1) {
        shellWidth += m_shellLayout->spacing() * (visibleItems - 1);
    }

    const QMargins rootMargins = layout()->contentsMargins();
    const int computedWidth = rootMargins.left() + rootMargins.right() + qMax(1, shellWidth);
    const int computedHeight = rootMargins.top() + rootMargins.bottom() + qMax(1, shellHeight);
    m_shell->setFixedSize(qMax(1, shellWidth), qMax(1, shellHeight));
    m_contentSize = QSize(computedWidth, computedHeight);
    setMinimumSize(m_contentSize);
    resize(m_contentSize);

    redbeamHudLog(QStringLiteral("hud-size computed=%1,%2 shell=%3,%4 items=%5 rootMargins=%6,%7,%8,%9 shellMargins=%10,%11,%12,%13 hint=%14,%15 min=%16,%17")
                      .arg(m_contentSize.width())
                      .arg(m_contentSize.height())
                      .arg(shellWidth)
                      .arg(shellHeight)
                      .arg(visibleItems)
                      .arg(rootMargins.left())
                      .arg(rootMargins.top())
                      .arg(rootMargins.right())
                      .arg(rootMargins.bottom())
                      .arg(shellMargins.left())
                      .arg(shellMargins.top())
                      .arg(shellMargins.right())
                      .arg(shellMargins.bottom())
                      .arg(sizeHint().width())
                      .arg(sizeHint().height())
                      .arg(minimumSize().width())
                      .arg(minimumSize().height()));
}

void RedbeamScopeHud::setActiveScope(const QString &scopeId, bool expanded)
{
    if (!m_store || m_store->scopeById(scopeId).id.isEmpty()) {
        return;
    }
    const bool changed = m_activeScopeId != scopeId;
    m_activeScopeId = scopeId;
    m_expanded = expanded;
    if (m_scopePanel) {
        m_scopePanel->setActiveScopeId(scopeId);
    }
    rebuild();
    updatePosition();
    if (changed) {
        Q_EMIT currentScopeChanged(scopeId);
    }
}

void RedbeamScopeHud::addScope()
{
    if (!m_store) {
        return;
    }

    bool ok = false;
    const QString defaultLabel = i18n("Scope %1", m_store->scopes().size() + 1);
    const QString label = QInputDialog::getText(this, i18n("Add Scope"), i18n("Scope label:"), QLineEdit::Normal, defaultLabel, &ok).trimmed();
    if (!ok || label.isEmpty()) {
        return;
    }

    const RedbeamScopeDefinition scope = m_store->addScope(label, QStringLiteral("Baffle"));
    setActiveScope(scope.id, true);
}

void RedbeamScopeHud::launchTool(int tool, OrientationTarget orientationTarget)
{
    if (!m_store || m_activeScopeId.isEmpty()) {
        return;
    }

    const RedbeamScopeDefinition scope = m_store->scopeById(m_activeScopeId);
    if (scope.id.isEmpty()) {
        return;
    }

    PageViewAnnotator *annotator = m_annotator;
    if (!annotator && m_pageView) {
        annotator = m_pageView->annotator();
        if (annotator) {
            m_annotator = annotator;
        }
    }
    if (!annotator) {
        if (m_pageView) {
            m_pageView->displayMessage(i18n("Redbeam tool activation failed."), i18n("No page annotator is available."), PageViewMessage::Warning, 4500);
        }
        return;
    }

    annotator->setRedbeamScopeContext(scope.id, scope.label, scope.type, redbeamHudScopeColor(scope));

    PageViewAnnotator::RedbeamScopeTool annotatorTool = PageViewAnnotator::RedbeamScopeTool::AreaShape;
    QString detail = i18n("Move onto the page and start drawing.");
    switch (tool) {
    case HudCutoutTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::CutoutShape;
        break;
    case HudPatternOriginTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::PatternOrigin;
        detail = i18n("Click to place the pattern origin marker for this scope.");
        break;
    case HudPatternDirectionTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::PatternDirection;
        {
            const bool hasSelectedArea = redbeamHudHasSelectedArea(m_pageView, scope.id);
            if (orientationTarget == OrientationTarget::SelectedArea && !hasSelectedArea) {
                if (m_pageView) {
                    m_pageView->displayMessage(i18n("Select an area first."),
                                               i18n("Choose an area in this scope, then select Area Orientation. Use Page Orientation when the alignment should apply across this page."),
                                               PageViewMessage::Warning,
                                               5200);
                }
                return;
            }
            const bool targetArea = orientationTarget == OrientationTarget::SelectedArea || (orientationTarget == OrientationTarget::Automatic && hasSelectedArea);
            const bool targetScope = orientationTarget == OrientationTarget::Scope;
            annotator->setRedbeamOrientationTarget(targetArea ? PageViewAnnotator::RedbeamOrientationTarget::SelectedArea
                                                              : targetScope ? PageViewAnnotator::RedbeamOrientationTarget::Scope
                                                                            : PageViewAnnotator::RedbeamOrientationTarget::Page);
            detail = targetArea ? i18n("Area Orientation: draw along the selected area's pattern axis. Hold Shift for horizontal or vertical.")
                                : targetScope ? i18n("Scope Default Orientation: draw the fallback pattern axis for every marked page. Hold Shift for horizontal or vertical.")
                                              : i18n("Page Orientation: draw the default pattern axis for this page. Hold Shift for horizontal or vertical.");
        }
        break;
    case HudMarkupPolygonTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::MarkupPolygon;
        detail = i18n("Draw a polygon markup for this scope. It will not affect quantities.");
        break;
    case HudTextHighlightTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::TextHighlight;
        detail = i18n("Drag across text to highlight it with this scope's color.");
        break;
    case HudTextCalloutTool:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::TextCallout;
        detail = i18n("Drag a text callout box for this scope. It will not affect quantities.");
        break;
    case HudAreaTool:
    default:
        annotatorTool = PageViewAnnotator::RedbeamScopeTool::AreaShape;
        break;
    }

    annotator->selectRedbeamScopeTool(annotatorTool);
    const bool activated = annotator->active();
    if (m_pageView) {
        m_pageView->setFocus();
        m_pageView->updateCursor();
        if (!activated) {
            m_pageView->displayMessage(i18n("Redbeam tool activation failed."), i18n("The scope button requested a drawing tool, but the annotator did not become active."), PageViewMessage::Warning, 6000);
        } else {
            m_pageView->displayMessage(i18n("Redbeam tool active."), detail, PageViewMessage::Info, 2500);
        }
    }
}

QWidget *RedbeamScopeHud::createRibbonComposition(const QList<RedbeamScopeDefinition> &scopes)
{
    auto *composition = new QWidget(m_shell);
    composition->setObjectName(QStringLiteral("redbeamScopeHudRibbonComposition"));
    composition->setAttribute(Qt::WA_TranslucentBackground);
    composition->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    const int activeIndex = qMax(0, [this, &scopes]() {
        for (int i = 0; i < scopes.size(); ++i) {
            if (scopes.at(i).id == m_activeScopeId) {
                return i;
            }
        }
        return 0;
    }());

    QFontMetrics metrics(font());
    QVector<int> pillWidths;
    pillWidths.reserve(scopes.size());
    for (const RedbeamScopeDefinition &scope : scopes) {
        const QString label = scope.label.isEmpty() ? i18n("Scope") : scope.label;
        pillWidths.append(qBound(94, metrics.horizontalAdvance(label) + 46, 120));
    }

    struct ToolSpec {
        QString text;
        QString iconName;
        QString fallbackIconName;
        int tool = 0;
        QString tip;
    };
    const QList<ToolSpec> tools = {
        {i18n("Area"), QStringLiteral("draw-polygon"), QStringLiteral("draw-polyline"), HudAreaTool, i18n("Draw a scope area.")},
        {i18n("Cutout"), QStringLiteral("draw-eraser-delete-objects"), QStringLiteral("draw-eraser"), HudCutoutTool, i18n("Draw a scope cutout.")},
        {i18n("Origin"), QStringLiteral("crosshairs"), QStringLiteral("snap-nodes-intersection"), HudPatternOriginTool, i18n("Place the pattern origin.")},
        {i18n("Orientation"), QStringLiteral("draw-arrow-forward"), QStringLiteral("arrow-right"), HudPatternDirectionTool, i18n("Set Area, Page, or Scope Default Orientation. Select an area first to target it; use the menu to choose explicitly.")},
        {i18n("Markup"), QStringLiteral("draw-polygon"), QStringLiteral("draw-polyline"), HudMarkupPolygonTool, i18n("Draw non-quantity markup.")},
        {i18n("Highlight"), QStringLiteral("draw-highlight"), QStringLiteral("format-fill-color"), HudTextHighlightTool, i18n("Highlight text with the scope color.")},
        {i18n("Callout"), QStringLiteral("draw-text"), QStringLiteral("tool-text"), HudTextCalloutTool, i18n("Place a text callout.")},
    };

    QWidget *viewport = m_pageView ? m_pageView->viewport() : nullptr;
    const int viewportWidth = viewport ? viewport->width() : 1200;
    const int maxCompositionWidth = qMax(420, viewportWidth - 36);
    const int left = HudShadowBleed + 8;
    const int top = HudShadowBleed;
    const int pillTop = top + (HudToolbarHeight - HudScopePillHeight) / 2;
    const int toolbarTop = top;
    const int gap = 10;
    const int toolbarGap = 10;
    const int toolGap = 3;
    const int plusSize = 46;
    const int activeWidth = pillWidths.value(activeIndex, 104);
    const int toolsWidth = tools.size() * HudToolGlyphWidth + qMax(0, tools.size() - 1) * toolGap;
    const int toolbarPaddingX = 12;
    const int toolbarWidth = toolbarPaddingX + activeWidth + toolbarGap + toolsWidth + toolbarPaddingX;

    int cursorX = left;
    QVector<QRect> pillRects(scopes.size());
    for (int i = 0; i < activeIndex; ++i) {
        pillRects[i] = QRect(cursorX, pillTop, pillWidths.value(i, 104), HudScopePillHeight);
        cursorX += pillRects[i].width() + gap;
    }

    const int toolbarX = cursorX;
    const int activePillX = toolbarX + toolbarPaddingX;
    pillRects[activeIndex] = QRect(activePillX, pillTop, activeWidth, HudScopePillHeight);
    cursorX = toolbarX + toolbarWidth + gap;

    for (int i = activeIndex + 1; i < scopes.size(); ++i) {
        pillRects[i] = QRect(cursorX, pillTop, pillWidths.value(i, 104), HudScopePillHeight);
        cursorX += pillRects[i].width() + gap;
    }

    const int plusX = cursorX + 2;
    int compositionWidth = qMin(maxCompositionWidth, plusX + plusSize + HudShadowBleed + 8);
    const int compositionHeight = HudShadowBleed + HudToolbarHeight + HudShadowBleed;

    auto *toolbar = new QFrame(composition);
    toolbar->setObjectName(QStringLiteral("redbeamScopeHudActiveToolbar"));
    toolbar->setGeometry(toolbarX, toolbarTop, toolbarWidth, HudToolbarHeight);
    toolbar->setStyleSheet(QStringLiteral("QFrame#redbeamScopeHudActiveToolbar { background: #242424; border: 1px solid rgba(255,255,255,32); border-radius: 29px; }"));
    redbeamHudApplyShadow(toolbar, 70, 18.0, 4.0);
    toolbar->lower();

    const auto addRibbonTool = [this, composition](const QString &text, const QString &iconName, const QString &fallbackIconName, int tool, const QString &toolTip, const QRect &rect) {
        auto *button = new QToolButton(composition);
        button->setText(text);
        button->setIcon(QIcon::fromTheme(iconName, QIcon::fromTheme(fallbackIconName)));
        button->setIconSize(QSize(19, 19));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setToolTip(toolTip);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        button->setGeometry(rect);
        button->setStyleSheet(QStringLiteral("QToolButton { color: #f8fafc; background: transparent; border: 0; border-radius: 10px; padding: 2px 1px 1px 1px; font-size: 9px; font-weight: 800; } QToolButton:hover { background: rgba(255,255,255,36); }"));
        connect(button, &QToolButton::clicked, this, [this, tool]() { launchTool(tool); });
        if (tool == HudPatternDirectionTool) {
            configureOrientationButton(button);
        }
        button->raise();
    };

    int toolX = activePillX + activeWidth + toolbarGap;
    const int toolY = toolbarTop + (HudToolbarHeight - HudToolGlyphHeight) / 2;
    for (const ToolSpec &tool : tools) {
        addRibbonTool(tool.text, tool.iconName, tool.fallbackIconName, tool.tool, tool.tip, QRect(toolX, toolY, HudToolGlyphWidth, HudToolGlyphHeight));
        toolX += HudToolGlyphWidth + toolGap;
    }

    for (int i = 0; i < scopes.size(); ++i) {
        QToolButton *pill = createScopePill(scopes.at(i), i == activeIndex);
        pill->setParent(composition);
        pill->setGeometry(pillRects.value(i));
        pill->raise();
    }

    QToolButton *plus = createAddButton(false);
    plus->setParent(composition);
    plus->setGeometry(plusX, top + (HudToolbarHeight - plusSize) / 2, plusSize, plusSize);
    plus->raise();

    composition->setFixedSize(compositionWidth, compositionHeight);
    redbeamHudLog(QStringLiteral("hud-ribbon-composition scopes=%1 activeIndex=%2 size=%3,%4 toolbar=%5,%6,%7,%8 tools=%9 plus=%10")
                      .arg(scopes.size())
                      .arg(activeIndex)
                      .arg(compositionWidth)
                      .arg(compositionHeight)
                      .arg(toolbar->geometry().x())
                      .arg(toolbar->geometry().y())
                      .arg(toolbar->geometry().width())
                      .arg(toolbar->geometry().height())
                      .arg(tools.size())
                      .arg(plusX));
    return composition;
}

QToolButton *RedbeamScopeHud::createScopePill(const RedbeamScopeDefinition &scope, bool active)
{
    auto *button = new QToolButton(m_shell);
    const QString label = scope.label.isEmpty() ? i18n("Scope") : scope.label;
    const int pillWidth = qBound(94, button->fontMetrics().horizontalAdvance(label) + 46, 120);
    button->setText(button->fontMetrics().elidedText(label, Qt::ElideRight, pillWidth - 24));
    button->setToolTip(i18n("%1 — %2", label, scope.type));
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedSize(pillWidth, HudScopePillHeight);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    const QColor scopeColor = redbeamHudScopeColor(scope);
    const QString color = redbeamHudCssColor(scopeColor);
    const QString textColor = redbeamHudTextColor(scopeColor);
    button->setStyleSheet(QStringLiteral("QToolButton { background: %1; color: %2; border: 2px solid rgba(0,0,0,165); border-radius: 25px; padding: 0 12px; font-size: 17px; font-weight: 900; letter-spacing: 0.2px; } QToolButton:hover { border-color: #000000; }")
                              .arg(color, textColor));
    redbeamHudApplyShadow(button, active ? 95 : 75, active ? 20.0 : 16.0, active ? 5.0 : 3.0);

    connect(button, &QToolButton::clicked, this, [this, scope]() {
        setActiveScope(scope.id, true);
    });
    return button;
}

QFrame *RedbeamScopeHud::createActionBar(const QString &scopeId)
{
    Q_UNUSED(scopeId)
    auto *bar = new QFrame(m_shell);
    bar->setObjectName(QStringLiteral("redbeamScopeHudActionBar"));
    bar->setStyleSheet(QStringLiteral("QFrame#redbeamScopeHudActionBar { background: #111827; border: 2px solid rgba(255,255,255,34); border-radius: 22px; }"));
    auto *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->setSpacing(5);

    struct ToolSpec {
        QString text;
        QString iconName;
        QString fallbackIconName;
        int tool = 0;
        QString tip;
    };
    const QList<ToolSpec> tools = {
        {i18n("Area"), QStringLiteral("draw-polygon"), QStringLiteral("draw-polyline"), HudAreaTool, i18n("Draw a scope area.")},
        {i18n("Cutout"), QStringLiteral("draw-eraser-delete-objects"), QStringLiteral("draw-eraser"), HudCutoutTool, i18n("Draw a scope cutout.")},
        {i18n("Origin"), QStringLiteral("crosshairs"), QStringLiteral("snap-nodes-intersection"), HudPatternOriginTool, i18n("Place the pattern origin.")},
        {i18n("Orientation"), QStringLiteral("draw-arrow-forward"), QStringLiteral("arrow-right"), HudPatternDirectionTool, i18n("Set Area, Page, or Scope Default Orientation. Select an area first to target it; use the menu to choose explicitly.")},
        {i18n("Markup"), QStringLiteral("draw-polygon"), QStringLiteral("draw-polyline"), HudMarkupPolygonTool, i18n("Draw non-quantity markup.")},
        {i18n("Highlight"), QStringLiteral("draw-highlight"), QStringLiteral("format-fill-color"), HudTextHighlightTool, i18n("Highlight text with the scope color.")},
        {i18n("Callout"), QStringLiteral("draw-text"), QStringLiteral("tool-text"), HudTextCalloutTool, i18n("Place a text callout.")},
    };

    for (int i = 0; i < tools.size(); ++i) {
        const ToolSpec &tool = tools.at(i);
        layout->addWidget(createActionButton(tool.text, tool.iconName, tool.fallbackIconName, tool.tool, tool.tip, true));
    }
    layout->invalidate();
    layout->activate();
    bar->setFixedSize(qMax(40, layout->sizeHint().width()), HudToolTileHeight + 14);
    bar->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    redbeamHudApplyShadow(bar, 95, 24.0, 6.0);
    return bar;
}

QToolButton *RedbeamScopeHud::createActionButton(const QString &text, const QString &iconName, const QString &fallbackIconName, int tool, const QString &toolTip, bool showText)
{
    auto *button = new QToolButton(m_shell);
    const QString label = button->fontMetrics().elidedText(text, Qt::ElideRight, HudToolTileWidth - 10);
    button->setText(showText ? label : QString());
    button->setIcon(QIcon::fromTheme(iconName, QIcon::fromTheme(fallbackIconName)));
    button->setIconSize(QSize(24, 24));
    button->setToolButtonStyle(showText ? Qt::ToolButtonTextUnderIcon : Qt::ToolButtonIconOnly);
    button->setToolTip(toolTip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedSize(redbeamHudActionButtonWidth(text, button->fontMetrics(), showText), showText ? HudToolTileHeight : 44);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->setStyleSheet(QStringLiteral("QToolButton { color: #ffffff; background: rgba(255,255,255,30); border: 1px solid rgba(255,255,255,48); border-radius: 14px; padding: 5px 4px 4px 4px; font-size: 10px; font-weight: 750; } QToolButton:hover { background: rgba(255,255,255,68); border-color: rgba(255,255,255,92); }"));
    connect(button, &QToolButton::clicked, this, [this, tool]() {
        launchTool(tool);
    });
    if (tool == HudPatternDirectionTool) {
        configureOrientationButton(button);
    }
    return button;
}

void RedbeamScopeHud::configureOrientationButton(QToolButton *button)
{
    if (!button) {
        return;
    }

    auto *menu = new QMenu(button);
    QAction *areaAction = menu->addAction(QIcon::fromTheme(QStringLiteral("draw-arrow-forward")), i18n("Area Orientation"));
    areaAction->setToolTip(i18n("Apply the orientation only to the selected area."));
    QAction *pageAction = menu->addAction(QIcon::fromTheme(QStringLiteral("draw-arrow-forward")), i18n("Page Orientation"));
    pageAction->setToolTip(i18n("Set the default orientation for areas on this page."));
    QAction *scopeAction = menu->addAction(QIcon::fromTheme(QStringLiteral("draw-arrow-forward")), i18n("Scope Default Orientation"));
    scopeAction->setToolTip(i18n("Set the fallback orientation for every marked page in this scope."));

    connect(menu, &QMenu::aboutToShow, this, [this, areaAction]() {
        const bool hasSelectedArea = redbeamHudHasSelectedArea(m_pageView, m_activeScopeId);
        areaAction->setEnabled(hasSelectedArea);
        areaAction->setText(hasSelectedArea ? i18n("Area Orientation (Selected Area)") : i18n("Area Orientation (Select an Area First)"));
    });
    connect(areaAction, &QAction::triggered, this, [this]() {
        launchTool(HudPatternDirectionTool, OrientationTarget::SelectedArea);
    });
    connect(pageAction, &QAction::triggered, this, [this]() {
        launchTool(HudPatternDirectionTool, OrientationTarget::Page);
    });
    connect(scopeAction, &QAction::triggered, this, [this]() {
        launchTool(HudPatternDirectionTool, OrientationTarget::Scope);
    });

    button->setMenu(menu);
    button->setPopupMode(QToolButton::MenuButtonPopup);
}

QToolButton *RedbeamScopeHud::createAddButton(bool emptyState)
{
    auto *button = new QToolButton(m_shell);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::NoFocus);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    if (emptyState) {
        button->setText(i18n("Add scope"));
        button->setFixedSize(132, 42);
        button->setStyleSheet(QStringLiteral("QToolButton { background: #374151; color: white; border: 1px solid rgba(255,255,255,50); border-radius: 21px; padding: 0 22px; font-weight: 800; } QToolButton:hover { background: #111827; }"));
        redbeamHudApplyShadow(button, 90, 24.0, 6.0);
    } else {
        button->setText(QStringLiteral("+"));
        button->setToolTip(i18n("Add scope"));
        button->setFixedSize(46, 46);
        button->setStyleSheet(QStringLiteral("QToolButton { background: #242424; color: white; border: 2px solid rgba(255,255,255,50); border-radius: 23px; font-size: 23px; font-weight: 900; padding-bottom: 3px; } QToolButton:hover { background: #374151; }"));
        redbeamHudApplyShadow(button, 72, 16.0, 3.0);
    }
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(button, &QToolButton::clicked, this, &RedbeamScopeHud::addScope);
    return button;
}
