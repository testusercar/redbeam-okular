/*
    SPDX-FileCopyrightText: 2017 Tobias Deiminger <haxtibal@t-online.de>
    SPDX-FileCopyrightText: 2004-2005 Enrico Ros <eros.kde@email.it>
    SPDX-FileCopyrightText: 2004-2006 Albert Astals Cid <aacid@kde.org>

    Work sponsored by the LiMux project of the city of Munich:
    SPDX-FileCopyrightText: 2017 Klarälvdalens Datakonsult AB a KDAB Group company <info@kdab.com>

    With portions of code from kpdf/kpdf_pagewidget.cc by:
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2003 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2003 Dirk Mueller <mueller@kde.org>
    SPDX-FileCopyrightText: 2004 James Ots <kde@jamesots.com>
    SPDX-FileCopyrightText: 2011 Jiri Baum - NICTA <jiri@baum.com.au>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "pageviewmouseannotation.h"

#include <qevent.h>
#include <qpainter.h>
#include <qtooltip.h>

#include <QAction>
#include <QCursor>
#include <QDateTime>
#include <QIcon>
#include <QLineF>
#include <QMenu>
#include <QPainterPath>
#include <QRegularExpression>
#include <QUuid>

#include <limits>

#include <KLocalizedString>

#include "core/document.h"
#include "core/page.h"
#include "gui/guiutils.h"
#include "pageview.h"
#include "videowidget.h"

static const int handleSize = 10;
static const int handleSizeHalf = handleSize / 2;

static QString redbeamMouseScopeSlugFromUniqueName(const QString &uniqueName)
{
    const QRegularExpression scopeRe(QStringLiteral("-scope-(.+)-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QRegularExpressionMatch match = scopeRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1) : QString();
}

static QString redbeamMouseTerminalUuid(const QString &uniqueName)
{
    const QRegularExpression uuidRe(QStringLiteral("([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
    const QRegularExpressionMatch match = uuidRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static QString redbeamMouseDirectionShapeKey(const QString &uniqueName)
{
    const QRegularExpression shapeRe(QStringLiteral("^redbeam-pattern-direction-shape-([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})-scope-"));
    const QRegularExpressionMatch match = shapeRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static bool redbeamMouseDirectionIsExplicitPage(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction-page-scope-"));
}

static bool redbeamMouseDirectionIsScopeDefault(const QString &uniqueName)
{
    return uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction-default-scope-"));
}

static void redbeamMouseRememberSelectedArea(PageView *pageView, const AnnotationDescription &selection)
{
    if (!pageView) {
        return;
    }
    if (selection.isValid() && selection.annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-"))) {
        pageView->setProperty("redbeamSelectedAreaUniqueName", selection.annotation->uniqueName());
        pageView->setProperty("redbeamSelectedAreaPage", selection.pageNumber);
    } else {
        pageView->setProperty("redbeamSelectedAreaUniqueName", QString());
        pageView->setProperty("redbeamSelectedAreaPage", -1);
    }
}

static QPainterPath redbeamMousePolygonPath(const QList<Okular::NormalizedPoint> &points)
{
    QPainterPath path;
    if (points.isEmpty()) {
        return path;
    }
    path.moveTo(points.constFirst().x, points.constFirst().y);
    for (int i = 1; i < points.count(); ++i) {
        path.lineTo(points.at(i).x, points.at(i).y);
    }
    path.closeSubpath();
    return path;
}

static double redbeamMouseDistanceToSegment(const QPointF &p, const QPointF &a, const QPointF &b)
{
    const QPointF ab = b - a;
    const double len2 = QPointF::dotProduct(ab, ab);
    if (len2 <= 1e-12) {
        return QLineF(p, a).length();
    }
    double t = QPointF::dotProduct(p - a, ab) / len2;
    t = qBound(0.0, t, 1.0);
    return QLineF(p, a + ab * t).length();
}

static bool redbeamMousePointNearPolygonEdge(const QPointF &point, const QList<Okular::NormalizedPoint> &polygonPoints, double tolerance)
{
    if (polygonPoints.count() < 2) {
        return false;
    }
    for (int i = 0; i < polygonPoints.count(); ++i) {
        const Okular::NormalizedPoint &aNorm = polygonPoints.at(i);
        const Okular::NormalizedPoint &bNorm = polygonPoints.at((i + 1) % polygonPoints.count());
        if (redbeamMouseDistanceToSegment(point, QPointF(aNorm.x, aNorm.y), QPointF(bNorm.x, bNorm.y)) <= tolerance) {
            return true;
        }
    }
    return false;
}

static bool redbeamMouseDirectionTouchesShape(const Okular::LineAnnotation *direction, const QList<Okular::NormalizedPoint> &shapePoints)
{
    if (!direction || shapePoints.count() < 3 || direction->linePoints().count() < 2) {
        return false;
    }
    const QPainterPath shapePath = redbeamMousePolygonPath(shapePoints);
    const QList<Okular::NormalizedPoint> directionPoints = direction->linePoints();
    const QPointF p1(directionPoints.at(0).x, directionPoints.at(0).y);
    const QPointF p2(directionPoints.at(1).x, directionPoints.at(1).y);
    const QPointF mid((p1.x() + p2.x()) * 0.5, (p1.y() + p2.y()) * 0.5);
    constexpr double edgeTolerance = 0.0025;
    return shapePath.contains(mid) || shapePath.contains(p1) || shapePath.contains(p2) || redbeamMousePointNearPolygonEdge(mid, shapePoints, edgeTolerance)
        || (redbeamMousePointNearPolygonEdge(p1, shapePoints, edgeTolerance) && redbeamMousePointNearPolygonEdge(p2, shapePoints, edgeTolerance));
}

static bool redbeamMouseDirectionTouchesAnyScopeArea(const Okular::Page *page, const Okular::LineAnnotation *direction, const QString &scopeNeedle)
{
    if (!page || !direction || scopeNeedle.isEmpty()) {
        return false;
    }
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-")) || !annotation->uniqueName().contains(scopeNeedle)) {
            continue;
        }
        const auto *area = dynamic_cast<const Okular::LineAnnotation *>(annotation);
        if (area && redbeamMouseDirectionTouchesShape(direction, area->linePoints())) {
            return true;
        }
    }
    return false;
}

static void redbeamMouseRemoveExistingPatternDirections(Okular::Document *document,
                                                        int pageNumber,
                                                        const QString &scopeSlug,
                                                        const QString &shapeKey,
                                                        const QList<Okular::NormalizedPoint> &shapePoints,
                                                        bool shapeOnly)
{
    if (!document || pageNumber < 0 || scopeSlug.isEmpty()) {
        return;
    }
    const Okular::Page *page = document->page(pageNumber);
    if (!page) {
        return;
    }

    QList<Okular::Annotation *> toRemove;
    const QString scopeNeedle = QStringLiteral("-scope-") + scopeSlug + QLatin1Char('-');
    for (Okular::Annotation *annotation : page->annotations()) {
        if (!annotation || !annotation->uniqueName().startsWith(QStringLiteral("redbeam-pattern-direction")) || !annotation->uniqueName().contains(scopeNeedle)) {
            continue;
        }
        const QString uniqueName = annotation->uniqueName();
        if (shapeOnly) {
            const QString existingShapeKey = redbeamMouseDirectionShapeKey(uniqueName);
            if ((!shapeKey.isEmpty() && existingShapeKey == shapeKey) || (existingShapeKey.isEmpty() && !redbeamMouseDirectionIsExplicitPage(uniqueName)
                    && !redbeamMouseDirectionIsScopeDefault(uniqueName)
                    && redbeamMouseDirectionTouchesShape(dynamic_cast<Okular::LineAnnotation *>(annotation), shapePoints))) {
                toRemove.append(annotation);
            }
        } else {
            const QString existingShapeKey = redbeamMouseDirectionShapeKey(uniqueName);
            const auto *existingDirection = dynamic_cast<const Okular::LineAnnotation *>(annotation);
            const bool legacyPageDirection = existingShapeKey.isEmpty() && !redbeamMouseDirectionIsExplicitPage(uniqueName) && !redbeamMouseDirectionIsScopeDefault(uniqueName)
                && !redbeamMouseDirectionTouchesAnyScopeArea(page, existingDirection, scopeNeedle);
            if (redbeamMouseDirectionIsExplicitPage(uniqueName) || legacyPageDirection) {
                toRemove.append(annotation);
            }
        }
    }

    for (Okular::Annotation *annotation : std::as_const(toRemove)) {
        document->removePageAnnotation(pageNumber, annotation);
    }
}

bool AnnotationDescription::isValid() const
{
    return (annotation != nullptr);
}

bool AnnotationDescription::isContainedInPage(const Okular::Document *document, int pageNumber) const
{
    if (AnnotationDescription::pageNumber == pageNumber) {
        /* Don't access page via pageViewItem here. pageViewItem might have been deleted. */
        const Okular::Page *page = document->page(pageNumber);
        if (page != nullptr) {
            if (page->annotations().contains(annotation)) {
                return true;
            }
        }
    }
    return false;
}

void AnnotationDescription::invalidate()
{
    annotation = nullptr;
    pageViewItem = nullptr;
    pageNumber = -1;
}

AnnotationDescription::AnnotationDescription(PageViewItem *newPageViewItem, const QPoint eventPos)
{
    const Okular::AnnotationObjectRect *annObjRect = nullptr;
    if (newPageViewItem) {
        const QRect &uncroppedPage = newPageViewItem->uncroppedGeometry();
        /* find out normalized mouse coords inside current item (nX and nY will be in the range of 0..1). */
        const double nX = newPageViewItem->absToPageX(eventPos.x());
        const double nY = newPageViewItem->absToPageY(eventPos.y());
        annObjRect = static_cast<const Okular::AnnotationObjectRect *>(newPageViewItem->page()->objectRect(Okular::ObjectRect::OAnnotation, nX, nY, uncroppedPage.width(), uncroppedPage.height()));
    }

    if (annObjRect) {
        annotation = annObjRect->annotation();
        pageViewItem = newPageViewItem;
        pageNumber = pageViewItem->pageNumber();
    } else {
        invalidate();
    }
}

MouseAnnotation::MouseAnnotation(PageView *parent, Okular::Document *document)
    : QObject(parent)
    , m_document(document)
    , m_pageView(parent)
    , m_state(StateInactive)
    , m_handle(RH_None)
{
    m_resizeHandleList << RH_Left << RH_Right << RH_Top << RH_Bottom << RH_TopLeft << RH_TopRight << RH_BottomLeft << RH_BottomRight;
}

MouseAnnotation::~MouseAnnotation()
{
}

void MouseAnnotation::routeMousePressEvent(PageViewItem *pageViewItem, const QPoint eventPos)
{
    if (!m_multiSelection.isEmpty()) {
        for (const AnnotationDescription &ad : std::as_const(m_multiSelection)) {
            if (ad.isValid()) {
                updateViewport(ad);
            }
        }
        m_multiSelection.clear();
    }

    /* Is there a selected annotation? */
    if (m_focusedAnnotation.isValid()) {
        m_mousePosition = eventPos - pageViewItem->uncroppedGeometry().topLeft();
        m_vertexIndex = getVertexAt(m_mousePosition, m_focusedAnnotation);
        if (m_vertexIndex >= 0) {
            m_handle = RH_None;
            /* Returning here means the polygon vertex gripper gets control, unconditionally.
             * Even if it overlaps with another annotation. */
            return;
        }
        m_handle = getHandleAt(m_mousePosition, m_focusedAnnotation);
        if (m_handle != RH_None) {
            /* Returning here means, the selection-rectangle gets control, unconditionally.
             * Even if it overlaps with another annotation. */
            return;
        }
    }

    AnnotationDescription ad(pageViewItem, eventPos);
    redbeamMouseRememberSelectedArea(m_pageView, ad);
    /* qDebug() << "routeMousePressEvent: eventPos = " << eventPos; */
    if (ad.isValid()) {
        if (ad.annotation->subType() == Okular::Annotation::AMovie || ad.annotation->subType() == Okular::Annotation::AScreen || ad.annotation->subType() == Okular::Annotation::AFileAttachment ||
            ad.annotation->subType() == Okular::Annotation::ARichMedia) {
            /* qDebug() << "routeMousePressEvent: trigger action for AMovie/AScreen/AFileAttachment"; */
            processAction(ad);
        } else {
            /* qDebug() << "routeMousePressEvent: select for modification"; */
            m_mousePosition = eventPos - pageViewItem->uncroppedGeometry().topLeft();
            m_vertexIndex = getVertexAt(m_mousePosition, ad);
            m_handle = m_vertexIndex >= 0 ? RH_None : getHandleAt(m_mousePosition, ad);
            if (m_vertexIndex >= 0 || m_handle != RH_None) {
                setState(StateFocused, ad);
            }
        }
    } else {
        /* qDebug() << "routeMousePressEvent: no annotation under mouse, enter StateInactive"; */
        setState(StateInactive, ad);
    }
}

bool MouseAnnotation::routeRightClickEvent(PageViewItem *pageViewItem, const QPoint eventPos)
{
    if (!pageViewItem) {
        return false;
    }

    const QPoint itemPos = eventPos - pageViewItem->uncroppedGeometry().topLeft();
    AnnotationDescription target = m_focusedAnnotation;
    if (!target.isValid() || target.pageViewItem != pageViewItem || getEdgeAt(itemPos, target) < 0) {
        target = AnnotationDescription(pageViewItem, eventPos);
    }
    if (!isEditablePolygon(target)) {
        return false;
    }

    Okular::NormalizedPoint insertPoint;
    const int edgeIndex = getEdgeAt(itemPos, target, &insertPoint);
    if (edgeIndex < 0) {
        return false;
    }

    const QString scopeSlug = redbeamMouseScopeSlugFromUniqueName(target.annotation->uniqueName());
    const QString shapeKey = redbeamMouseTerminalUuid(target.annotation->uniqueName());
    const bool canUsePatternDirection = target.annotation->uniqueName().startsWith(QStringLiteral("redbeam-area-")) && !scopeSlug.isEmpty() && !shapeKey.isEmpty();
    if (canUsePatternDirection) {
        redbeamMouseRememberSelectedArea(m_pageView, target);
    }

    QMenu menu(m_pageView);
    QAction *addVertexAction = menu.addAction(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Vertex Here"));
    QAction *useShapeDirectionAction = nullptr;
    QAction *usePageDirectionAction = nullptr;
    if (canUsePatternDirection) {
        menu.addSeparator();
        useShapeDirectionAction = menu.addAction(QIcon::fromTheme(QStringLiteral("draw-arrow-forward")), i18n("Use Edge as Area Orientation"));
        usePageDirectionAction = menu.addAction(QIcon::fromTheme(QStringLiteral("draw-arrow-forward")), i18n("Use Edge as Page Orientation"));
    }
    QAction *chosenAction = menu.exec(QCursor::pos());
    if (!chosenAction) {
        return true;
    }

    if (chosenAction == addVertexAction) {
        insertPolygonVertex(edgeIndex, insertPoint, target);
        setState(StateFocused, target);
        m_vertexIndex = edgeIndex + 1;
        m_handle = RH_None;
        return true;
    }

    if ((useShapeDirectionAction && chosenAction == useShapeDirectionAction) || (usePageDirectionAction && chosenAction == usePageDirectionAction)) {
        const auto *sourceLine = dynamic_cast<const Okular::LineAnnotation *>(target.annotation);
        if (!sourceLine || !canUsePatternDirection) {
            return true;
        }
        const QList<Okular::NormalizedPoint> points = sourceLine->linePoints();
        if (points.count() < 3 || edgeIndex >= points.count()) {
            return true;
        }

        const bool shapeOnly = chosenAction == useShapeDirectionAction;
        redbeamMouseRemoveExistingPatternDirections(m_document, target.pageNumber, scopeSlug, shapeKey, points, shapeOnly);

        auto *direction = new Okular::LineAnnotation();
        direction->setLinePoints({points.at(edgeIndex), points.at((edgeIndex + 1) % points.count())});
        direction->setLineClosed(false);
        direction->setLineStartStyle(Okular::LineAnnotation::None);
        direction->setLineEndStyle(Okular::LineAnnotation::None);
        direction->setContents(shapeOnly ? i18n("Redbeam Orientation (Area)") : i18n("Redbeam Orientation (Page)"));
        direction->setUniqueName(shapeOnly ? QStringLiteral("redbeam-pattern-direction-shape-%1-scope-%2-%3").arg(shapeKey, scopeSlug, QUuid::createUuid().toString(QUuid::WithoutBraces))
                                           : QStringLiteral("redbeam-pattern-direction-page-scope-%1-%2").arg(scopeSlug, QUuid::createUuid().toString(QUuid::WithoutBraces)));
        direction->style().setColor(target.annotation->style().color().isValid() ? target.annotation->style().color() : QColor(QStringLiteral("#2d9cdb")));
        direction->style().setWidth(2.0);
        direction->style().setOpacity(0.95);
        direction->setCreationDate(QDateTime::currentDateTime());
        direction->setModificationDate(QDateTime::currentDateTime());
        updateLineAnnotationBounds(direction);
        m_document->addPageAnnotation(target.pageNumber, direction);
        m_pageView->displayMessage(shapeOnly ? i18n("Area orientation set.") : i18n("Page orientation set."),
                                   shapeOnly ? i18n("This edge now controls only the selected area.")
                                             : i18n("This edge now controls areas on this page without an area override."),
                                   PageViewMessage::Info,
                                   3200);
        setState(StateFocused, target);
        return true;
    }

    return true;
}

void MouseAnnotation::routeMouseReleaseEvent()
{
    if (isModified()) {
        /* qDebug() << "routeMouseReleaseEvent: finish command"; */
        finishCommand();
        setState(StateFocused, m_focusedAnnotation);
    }
    /*
    else
    {
        qDebug() << "routeMouseReleaseEvent: ignore";
    }
    */
}

void MouseAnnotation::routeMouseMoveEvent(PageViewItem *pageViewItem, const QPoint eventPos, bool leftButtonPressed)
{
    if (!pageViewItem) {
        /* qDebug() << "routeMouseMoveEvent: no pageViewItem provided, ignore"; */
        return;
    }

    if (leftButtonPressed) {
        if (isFocused()) {
            /* On first move event after annotation is selected, enter modification state */
            if (m_vertexIndex >= 0) {
                setState(StateVertexMoving, m_focusedAnnotation);
            } else if (m_handle == RH_Content) {
                /* qDebug() << "routeMouseMoveEvent: handle " << m_handle << ", enter StateMoving"; */
                setState(StateMoving, m_focusedAnnotation);
            } else if (m_handle != RH_None) {
                /* qDebug() << "routeMouseMoveEvent: handle " << m_handle << ", enter StateResizing"; */
                setState(StateResizing, m_focusedAnnotation);
            }
        }

        if (isModified()) {
            /* qDebug() << "routeMouseMoveEvent: perform command, delta " << eventPos - m_mousePosition; */
            updateViewport(m_focusedAnnotation);
            performCommand(eventPos);
            m_mousePosition = eventPos - pageViewItem->uncroppedGeometry().topLeft();
            updateViewport(m_focusedAnnotation);
        }
    } else {
        if (isFocused()) {
            /* qDebug() << "routeMouseMoveEvent: update cursor for focused annotation, new eventPos " << eventPos; */
            m_mousePosition = eventPos - pageViewItem->uncroppedGeometry().topLeft();
            m_vertexIndex = getVertexAt(m_mousePosition, m_focusedAnnotation);
            m_handle = m_vertexIndex >= 0 ? RH_None : getHandleAt(m_mousePosition, m_focusedAnnotation);
            m_pageView->updateCursor();
        }

        /* We get here quite frequently. */
        const AnnotationDescription ad(pageViewItem, eventPos);
        m_mousePosition = eventPos - pageViewItem->uncroppedGeometry().topLeft();
        if (ad.isValid()) {
            if (!(m_mouseOverAnnotation == ad)) {
                /* qDebug() << "routeMouseMoveEvent: Annotation under mouse (subtype " << ad.annotation->subType() << ", flags " << ad.annotation->flags() << ")"; */
                m_mouseOverAnnotation = ad;
                m_pageView->updateCursor();
            }
        } else {
            if (!(m_mouseOverAnnotation == ad)) {
                /* qDebug() << "routeMouseMoveEvent: Annotation disappeared under mouse."; */
                m_mouseOverAnnotation.invalidate();
                m_pageView->updateCursor();
            }
        }
    }
}

void MouseAnnotation::routeKeyPressEvent(const QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Escape:
        cancel();
        break;
    case Qt::Key_Delete:
        if (!m_multiSelection.isEmpty()) {
            const int pageNumber = m_multiSelection.constFirst().pageNumber;
            QList<Okular::Annotation *> annotations;
            for (const AnnotationDescription &ad : std::as_const(m_multiSelection)) {
                if (ad.isValid()) {
                    annotations.append(ad.annotation);
                }
            }
            cancel();
            if (!annotations.isEmpty()) {
                m_document->removePageAnnotations(pageNumber, annotations);
            }
        } else if (m_focusedAnnotation.isValid()) {
            AnnotationDescription adToBeDeleted = m_focusedAnnotation;
            cancel();
            m_document->removePageAnnotation(adToBeDeleted.pageNumber, adToBeDeleted.annotation);
        }
        break;
    }
}

void MouseAnnotation::routeTooltipEvent(const QHelpEvent *helpEvent)
{
    /* qDebug() << "MouseAnnotation::routeTooltipEvent, event " << helpEvent; */
    if (m_mouseOverAnnotation.isValid() && m_mouseOverAnnotation.annotation->subType() != Okular::Annotation::AWidget) {
        /* get boundingRect in uncropped page coordinates */
        QRect boundingRect = Okular::AnnotationUtils::annotationGeometry(m_mouseOverAnnotation.annotation, m_mouseOverAnnotation.pageViewItem->uncroppedWidth(), m_mouseOverAnnotation.pageViewItem->uncroppedHeight());

        /* uncropped page to content area */
        boundingRect.translate(m_mouseOverAnnotation.pageViewItem->uncroppedGeometry().topLeft());
        /* content area to viewport */
        boundingRect.translate(-m_pageView->contentAreaPosition());

        const QString tip = GuiUtils::prettyToolTip(m_mouseOverAnnotation.annotation);
        QToolTip::showText(helpEvent->globalPos(), tip, m_pageView->viewport(), boundingRect);
    }
}

void MouseAnnotation::routePaint(QPainter *painter, const QRect paintRect)
{
    /* QPainter draws relative to the origin of uncropped viewport. */
    static const QColor borderColor = QColor::fromHsvF(0, 0, 1.0);
    static const QColor fillColor = QColor::fromHsvF(0, 0, 0.75, 0.66);

    if (!isFocused() && m_multiSelection.isEmpty()) {
        return;
    }
    /*
     * Get annotation bounding rectangle in uncropped page coordinates.
     * Distinction between AnnotationUtils::annotationGeometry() and AnnotationObjectRect::boundingRect() is,
     * that boundingRect would enlarge the QRect to a minimum size of 14 x 14.
     * This is useful for getting focus an a very small annotation,
     * but for drawing and modification we want the real size.
     */
    if (!m_multiSelection.isEmpty()) {
        painter->save();
        painter->setPen(QPen(fillColor, 2, Qt::SolidLine, Qt::SquareCap, Qt::BevelJoin));
        for (const AnnotationDescription &selected : std::as_const(m_multiSelection)) {
            if (!selected.isValid()) {
                continue;
            }
            const QRect rect = Okular::AnnotationUtils::annotationGeometry(selected.annotation, selected.pageViewItem->uncroppedWidth(), selected.pageViewItem->uncroppedHeight());
            if (!paintRect.intersects(rect.translated(selected.pageViewItem->uncroppedGeometry().topLeft()).adjusted(-handleSizeHalf, -handleSizeHalf, handleSizeHalf, handleSizeHalf))) {
                continue;
            }
            painter->save();
            painter->translate(selected.pageViewItem->uncroppedGeometry().topLeft());
            painter->drawRect(rect);
            painter->restore();
        }
        painter->restore();
        return;
    }

    const QRect boundingRect = Okular::AnnotationUtils::annotationGeometry(m_focusedAnnotation.annotation, m_focusedAnnotation.pageViewItem->uncroppedWidth(), m_focusedAnnotation.pageViewItem->uncroppedHeight());

    if (!paintRect.intersects(boundingRect.translated(m_focusedAnnotation.pageViewItem->uncroppedGeometry().topLeft()).adjusted(-handleSizeHalf, -handleSizeHalf, handleSizeHalf, handleSizeHalf))) {
        /* Our selection rectangle is not in a region that needs to be (re-)drawn. */
        return;
    }

    painter->save();
    painter->translate(m_focusedAnnotation.pageViewItem->uncroppedGeometry().topLeft());
    painter->setPen(QPen(fillColor, 2, Qt::SolidLine, Qt::SquareCap, Qt::BevelJoin));
    painter->drawRect(boundingRect);
    if (m_focusedAnnotation.annotation->canBeResized()) {
        painter->setPen(borderColor);
        painter->setBrush(fillColor);
        for (const ResizeHandle &handle : std::as_const(m_resizeHandleList)) {
            QRect rect = getHandleRect(handle, m_focusedAnnotation);
            painter->drawRect(rect);
        }
    }
    if (isEditablePolygon(m_focusedAnnotation)) {
        painter->setPen(QPen(borderColor, 1.5));
        painter->setBrush(QColor::fromHsvF(0.55, 0.35, 1.0, 0.88));
        const auto *line = static_cast<const Okular::LineAnnotation *>(m_focusedAnnotation.annotation);
        const int vertexCount = line->linePoints().count();
        for (int index = 0; index < vertexCount; ++index) {
            const QRect rect = getVertexHandleRect(index, m_focusedAnnotation);
            painter->drawEllipse(rect);
        }
    }
    painter->restore();
}

Okular::Annotation *MouseAnnotation::annotation() const
{
    if (m_focusedAnnotation.isValid()) {
        return m_focusedAnnotation.annotation;
    }
    return nullptr;
}

bool MouseAnnotation::isActive() const
{
    return (m_state != StateInactive);
}

bool MouseAnnotation::isMouseOver() const
{
    return (m_mouseOverAnnotation.isValid() || m_handle != RH_None);
}

bool MouseAnnotation::isFocused() const
{
    return (m_state == StateFocused);
}

bool MouseAnnotation::isMoved() const
{
    return (m_state == StateMoving);
}

bool MouseAnnotation::isResized() const
{
    return (m_state == StateResizing);
}

bool MouseAnnotation::isModified() const
{
    return (m_state == StateMoving || m_state == StateResizing || m_state == StateVertexMoving);
}

Qt::CursorShape MouseAnnotation::cursor() const
{
    if (m_vertexIndex >= 0 && (isFocused() || m_state == StateVertexMoving)) {
        return Qt::SizeAllCursor;
    }

    if (m_handle != RH_None) {
        if (isMoved()) {
            return Qt::SizeAllCursor;
        } else if (isFocused() || isResized()) {
            switch (m_handle) {
            case RH_Top:
                return Qt::SizeVerCursor;
            case RH_TopRight:
                return Qt::SizeBDiagCursor;
            case RH_Right:
                return Qt::SizeHorCursor;
            case RH_BottomRight:
                return Qt::SizeFDiagCursor;
            case RH_Bottom:
                return Qt::SizeVerCursor;
            case RH_BottomLeft:
                return Qt::SizeBDiagCursor;
            case RH_Left:
                return Qt::SizeHorCursor;
            case RH_TopLeft:
                return Qt::SizeFDiagCursor;
            case RH_Content:
                return Qt::SizeAllCursor;
            default:
                return Qt::OpenHandCursor;
            }
        }
    } else if (m_mouseOverAnnotation.isValid()) {
        /* Mouse is over annotation, but the annotation is not yet selected. */
        if (m_mouseOverAnnotation.annotation->subType() == Okular::Annotation::AMovie) {
            return Qt::PointingHandCursor;
        } else if (m_mouseOverAnnotation.annotation->subType() == Okular::Annotation::ARichMedia) {
            return Qt::PointingHandCursor;
        } else if (m_mouseOverAnnotation.annotation->subType() == Okular::Annotation::AScreen) {
            if (GuiUtils::renditionMovieFromScreenAnnotation(static_cast<const Okular::ScreenAnnotation *>(m_mouseOverAnnotation.annotation)) != nullptr) {
                return Qt::PointingHandCursor;
            }
        } else if (m_mouseOverAnnotation.annotation->subType() == Okular::Annotation::AFileAttachment) {
            return Qt::PointingHandCursor;
        } else {
            return Qt::ArrowCursor;
        }
    }

    /* There's no none cursor, so we still have to return something. */
    return Qt::ArrowCursor;
}

void MouseAnnotation::notifyAnnotationChanged(int pageNumber)
{
    const AnnotationDescription emptyAd;

    if (m_focusedAnnotation.isValid() && !m_focusedAnnotation.isContainedInPage(m_document, pageNumber)) {
        setState(StateInactive, emptyAd);
    }

    if (!m_multiSelection.isEmpty()) {
        QList<AnnotationDescription> stillValid;
        for (const AnnotationDescription &ad : std::as_const(m_multiSelection)) {
            if (ad.isContainedInPage(m_document, ad.pageNumber)) {
                stillValid.append(ad);
            }
        }
        m_multiSelection = stillValid;
    }

    if (m_mouseOverAnnotation.isValid() && !m_mouseOverAnnotation.isContainedInPage(m_document, pageNumber)) {
        m_mouseOverAnnotation = emptyAd;
        m_pageView->updateCursor();
    }
}

void MouseAnnotation::updateAnnotationPointers()
{
    if (m_focusedAnnotation.annotation) {
        m_focusedAnnotation.annotation = m_document->page(m_focusedAnnotation.pageNumber)->annotation(m_focusedAnnotation.annotation->uniqueName());
    }

    for (AnnotationDescription &ad : m_multiSelection) {
        if (ad.annotation) {
            ad.annotation = m_document->page(ad.pageNumber)->annotation(ad.annotation->uniqueName());
            ad.pageViewItem = m_pageView->pageViewItemForPage(ad.pageNumber);
        }
    }

    if (m_mouseOverAnnotation.annotation) {
        m_mouseOverAnnotation.annotation = m_document->page(m_mouseOverAnnotation.pageNumber)->annotation(m_mouseOverAnnotation.annotation->uniqueName());
    }
}

void MouseAnnotation::selectPageAnnotations(int pageNumber)
{
    cancel();
    m_multiSelection.clear();
    const QList<Okular::Annotation *> annotations = m_document->page(pageNumber)->annotations();
    for (Okular::Annotation *annotation : annotations) {
        if (annotation && annotation->subType() != Okular::Annotation::AWidget) {
            AnnotationDescription ad;
            ad.annotation = annotation;
            ad.pageNumber = pageNumber;
            ad.pageViewItem = m_pageView->pageViewItemForPage(pageNumber);
            if (ad.isValid()) {
                m_multiSelection.append(ad);
                updateViewport(ad);
            }
        }
    }
    m_pageView->viewport()->update();
}

void MouseAnnotation::cancel()
{
    if (!m_multiSelection.isEmpty()) {
        for (const AnnotationDescription &ad : std::as_const(m_multiSelection)) {
            if (ad.isValid()) {
                updateViewport(ad);
            }
        }
        m_multiSelection.clear();
    }
    if (isActive()) {
        finishCommand();
        setState(StateInactive, m_focusedAnnotation);
    }
}

void MouseAnnotation::reset()
{
    cancel();
    m_focusedAnnotation.invalidate();
    m_mouseOverAnnotation.invalidate();
    m_multiSelection.clear();
}

/* Handle state changes for the focused annotation. */
void MouseAnnotation::setState(MouseAnnotationState state, const AnnotationDescription &ad)
{
    /* qDebug() << "setState: requested " << state; */
    if (m_focusedAnnotation.isValid()) {
        /* If there was a annotation before, request also repaint for the previous area. */
        updateViewport(m_focusedAnnotation);
    }

    if (!ad.isValid()) {
        /* qDebug() << "No annotation provided, forcing state inactive." << state; */
        state = StateInactive;
    } else if ((state == StateMoving && !ad.annotation->canBeMoved()) || (state == StateResizing && !ad.annotation->canBeResized()) || (state == StateVertexMoving && !isEditablePolygon(ad))) {
        /* qDebug() << "Annotation does not support requested state, forcing state selected." << state; */
        state = StateInactive;
    }

    switch (state) {
    case StateMoving:
        m_focusedAnnotation = ad;
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() | Okular::Annotation::BeingMoved);
        updateViewport(m_focusedAnnotation);
        break;
    case StateResizing:
        m_focusedAnnotation = ad;
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() | Okular::Annotation::BeingResized);
        updateViewport(m_focusedAnnotation);
        break;
    case StateVertexMoving:
        m_focusedAnnotation = ad;
        if (!m_vertexEditPrepared) {
            m_document->prepareToModifyAnnotationProperties(m_focusedAnnotation.annotation);
            m_vertexEditPrepared = true;
        }
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() | Okular::Annotation::BeingResized);
        updateViewport(m_focusedAnnotation);
        break;
    case StateFocused:
        m_focusedAnnotation = ad;
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() & ~(Okular::Annotation::BeingMoved | Okular::Annotation::BeingResized));
        updateViewport(m_focusedAnnotation);
        break;
    case StateInactive:
    default:
        if (m_focusedAnnotation.isValid()) {
            m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() & ~(Okular::Annotation::BeingMoved | Okular::Annotation::BeingResized));
        }
        m_focusedAnnotation.invalidate();
        m_handle = RH_None;
        m_vertexIndex = -1;
        m_vertexEditPrepared = false;
    }

    /* qDebug() << "setState: enter " << state; */
    m_state = state;
    m_pageView->updateCursor();
}

/* Get the rectangular boundary of the given annotation, enlarged for space needed by resize handles.
 * Returns a QRect in page view item coordinates. */
QRect MouseAnnotation::getFullBoundingRect(const AnnotationDescription &ad) const
{
    QRect boundingRect;
    if (ad.isValid()) {
        boundingRect = Okular::AnnotationUtils::annotationGeometry(ad.annotation, ad.pageViewItem->uncroppedWidth(), ad.pageViewItem->uncroppedHeight());
        boundingRect = boundingRect.adjusted(-handleSizeHalf, -handleSizeHalf, handleSizeHalf, handleSizeHalf);
    }
    return boundingRect;
}

/* Apply the command determined by m_state to the currently focused annotation. */
void MouseAnnotation::performCommand(const QPoint newPos)
{
    const QRect &pageViewItemRect = m_focusedAnnotation.pageViewItem->uncroppedGeometry();
    QPointF mouseDelta(newPos - pageViewItemRect.topLeft() - m_mousePosition);
    QPointF normalizedRotatedMouseDelta(rotateInRect(QPointF(mouseDelta.x() / pageViewItemRect.width(), mouseDelta.y() / pageViewItemRect.height()), m_focusedAnnotation.pageViewItem->page()->rotation()));

    if (m_state == StateVertexMoving) {
        const double x = qBound(0.0, double(newPos.x() - pageViewItemRect.left()) / qMax(1, pageViewItemRect.width()), 1.0);
        const double y = qBound(0.0, double(newPos.y() - pageViewItemRect.top()) / qMax(1, pageViewItemRect.height()), 1.0);
        setPolygonVertex(Okular::NormalizedPoint(x, y));
    } else if (isMoved()) {
        Okular::NormalizedPoint delta(normalizedRotatedMouseDelta.x(), normalizedRotatedMouseDelta.y());
        const Okular::NormalizedRect annotRect = m_focusedAnnotation.annotation->boundingRectangle();

        // if moving annot to the left && delta.x is big enough to move annot outside the page
        if (delta.x < 0 && (annotRect.left + delta.x) < 0) {
            delta.x = -annotRect.left; // update delta.x to move annot only to the left edge of the page
        }
        // similar checks for right, top and bottom
        if (delta.x > 0 && (annotRect.right + delta.x) > 1) {
            delta.x = 1 - annotRect.right;
        }
        if (delta.y < 0 && (annotRect.top + delta.y) < 0) {
            delta.y = -annotRect.top;
        }
        if (delta.y > 0 && (annotRect.bottom + delta.y) > 1) {
            delta.y = 1 - annotRect.bottom;
        }
        m_document->translatePageAnnotation(m_focusedAnnotation.pageNumber, m_focusedAnnotation.annotation, delta);

    } else if (isResized()) {
        QPointF delta1, delta2;
        handleToAdjust(normalizedRotatedMouseDelta, delta1, delta2, m_handle, m_focusedAnnotation.pageViewItem->page()->rotation());
        m_document->adjustPageAnnotation(m_focusedAnnotation.pageNumber, m_focusedAnnotation.annotation, Okular::NormalizedPoint(delta1.x(), delta1.y()), Okular::NormalizedPoint(delta2.x(), delta2.y()));
    }
}

/* Finalize a command in progress for the currently focused annotation. */
void MouseAnnotation::finishCommand()
{
    /*
     * Note:
     * Translate-/resizePageAnnotation causes PopplerAnnotationProxy::notifyModification,
     * where modify flag needs to be already cleared. So it is important to call
     * setFlags before translatePageAnnotation-/adjustPageAnnotation.
     */
    if (isMoved()) {
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() & ~Okular::Annotation::BeingMoved);
        m_document->translatePageAnnotation(m_focusedAnnotation.pageNumber, m_focusedAnnotation.annotation, Okular::NormalizedPoint(0.0, 0.0));
    } else if (isResized()) {
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() & ~Okular::Annotation::BeingResized);
        m_document->adjustPageAnnotation(m_focusedAnnotation.pageNumber, m_focusedAnnotation.annotation, Okular::NormalizedPoint(0.0, 0.0), Okular::NormalizedPoint(0.0, 0.0));
    } else if (m_state == StateVertexMoving) {
        m_focusedAnnotation.annotation->setFlags(m_focusedAnnotation.annotation->flags() & ~Okular::Annotation::BeingResized);
        m_focusedAnnotation.annotation->setModificationDate(QDateTime::currentDateTime());
        if (m_vertexEditPrepared) {
            m_document->modifyPageAnnotationProperties(m_focusedAnnotation.pageNumber, m_focusedAnnotation.annotation);
            m_vertexEditPrepared = false;
        }
    }
}

/* Tell viewport widget that the rectangular of the given annotation needs to be repainted. */
void MouseAnnotation::updateViewport(const AnnotationDescription &ad) const
{
    const QRect &changedPageViewItemRect = getFullBoundingRect(ad);
    if (changedPageViewItemRect.isValid()) {
        m_pageView->viewport()->update(changedPageViewItemRect.translated(ad.pageViewItem->uncroppedGeometry().topLeft()).translated(-m_pageView->contentAreaPosition()));
    }
}

bool MouseAnnotation::isEditablePolygon(const AnnotationDescription &ad) const
{
    if (!ad.isValid() || !ad.annotation || !m_document->canModifyPageAnnotation(ad.annotation)) {
        return false;
    }
    const auto *line = dynamic_cast<const Okular::LineAnnotation *>(ad.annotation);
    if (!line || !line->lineClosed() || line->linePoints().count() < 3) {
        return false;
    }
    const QString uniqueName = ad.annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-")) || uniqueName.startsWith(QStringLiteral("redbeam-markup-polygon"));
}

int MouseAnnotation::getVertexAt(const QPoint eventPos, const AnnotationDescription &ad) const
{
    if (!isEditablePolygon(ad)) {
        return -1;
    }
    const auto *line = static_cast<const Okular::LineAnnotation *>(ad.annotation);
    const int vertexCount = line->linePoints().count();
    for (int index = vertexCount - 1; index >= 0; --index) {
        if (getVertexHandleRect(index, ad).contains(eventPos)) {
            return index;
        }
    }
    return -1;
}

int MouseAnnotation::getEdgeAt(const QPoint eventPos, const AnnotationDescription &ad, Okular::NormalizedPoint *insertPoint) const
{
    if (!isEditablePolygon(ad)) {
        return -1;
    }

    const auto *line = static_cast<const Okular::LineAnnotation *>(ad.annotation);
    const QList<Okular::NormalizedPoint> points = line->linePoints();
    const double width = qMax(1, ad.pageViewItem->uncroppedWidth());
    const double height = qMax(1, ad.pageViewItem->uncroppedHeight());
    const QPointF click(eventPos);
    constexpr double edgeTolerance = 9.0;

    double bestDistance = std::numeric_limits<double>::max();
    int bestEdge = -1;
    Okular::NormalizedPoint bestPoint;
    for (int index = 0; index < points.count(); ++index) {
        const Okular::NormalizedPoint &aNorm = points.at(index);
        const Okular::NormalizedPoint &bNorm = points.at((index + 1) % points.count());
        const QPointF a(aNorm.x * width, aNorm.y * height);
        const QPointF b(bNorm.x * width, bNorm.y * height);
        const QPointF segment = b - a;
        const double segmentLengthSquared = QPointF::dotProduct(segment, segment);
        if (segmentLengthSquared <= 0.01) {
            continue;
        }
        double t = QPointF::dotProduct(click - a, segment) / segmentLengthSquared;
        t = qBound(0.0, t, 1.0);
        const QPointF projection = a + segment * t;
        const double distance = QLineF(click, projection).length();
        if (distance < bestDistance) {
            bestDistance = distance;
            bestEdge = index;
            bestPoint = Okular::NormalizedPoint(qBound(0.0, projection.x() / width, 1.0), qBound(0.0, projection.y() / height, 1.0));
        }
    }

    if (bestEdge < 0 || bestDistance > edgeTolerance) {
        return -1;
    }
    if (insertPoint) {
        *insertPoint = bestPoint;
    }
    return bestEdge;
}

QRect MouseAnnotation::getVertexHandleRect(int vertexIndex, const AnnotationDescription &ad) const
{
    const auto *line = dynamic_cast<const Okular::LineAnnotation *>(ad.annotation);
    if (!line) {
        return QRect();
    }
    const QList<Okular::NormalizedPoint> points = line->linePoints();
    if (vertexIndex < 0 || vertexIndex >= points.count()) {
        return QRect();
    }
    const Okular::NormalizedPoint point = points.at(vertexIndex);
    const int left = qRound(point.x * ad.pageViewItem->uncroppedWidth()) - handleSizeHalf;
    const int top = qRound(point.y * ad.pageViewItem->uncroppedHeight()) - handleSizeHalf;
    return QRect(left, top, handleSize, handleSize);
}

void MouseAnnotation::setPolygonVertex(const Okular::NormalizedPoint &point)
{
    auto *line = dynamic_cast<Okular::LineAnnotation *>(m_focusedAnnotation.annotation);
    if (!line || m_vertexIndex < 0) {
        return;
    }
    QList<Okular::NormalizedPoint> points = line->linePoints();
    if (m_vertexIndex >= points.count()) {
        return;
    }
    points[m_vertexIndex] = point;
    line->setLinePoints(points);
    updateLineAnnotationBounds(line);
}

void MouseAnnotation::insertPolygonVertex(int edgeIndex, const Okular::NormalizedPoint &point, const AnnotationDescription &ad)
{
    auto *line = dynamic_cast<Okular::LineAnnotation *>(ad.annotation);
    if (!line || edgeIndex < 0) {
        return;
    }
    QList<Okular::NormalizedPoint> points = line->linePoints();
    if (points.count() < 3 || edgeIndex >= points.count()) {
        return;
    }

    m_document->prepareToModifyAnnotationProperties(ad.annotation);
    points.insert(edgeIndex + 1, point);
    line->setLinePoints(points);
    updateLineAnnotationBounds(line);
    ad.annotation->setModificationDate(QDateTime::currentDateTime());
    m_document->modifyPageAnnotationProperties(ad.pageNumber, ad.annotation);
    updateViewport(ad);
}

void MouseAnnotation::updateLineAnnotationBounds(Okular::LineAnnotation *lineAnnotation)
{
    if (!lineAnnotation) {
        return;
    }
    const QList<Okular::NormalizedPoint> points = lineAnnotation->linePoints();
    if (points.isEmpty()) {
        return;
    }
    double left = 1.0;
    double top = 1.0;
    double right = 0.0;
    double bottom = 0.0;
    for (const Okular::NormalizedPoint &point : points) {
        left = qMin(left, point.x);
        top = qMin(top, point.y);
        right = qMax(right, point.x);
        bottom = qMax(bottom, point.y);
    }
    lineAnnotation->setBoundingRectangle(Okular::NormalizedRect(qBound(0.0, left, 1.0), qBound(0.0, top, 1.0), qBound(0.0, right, 1.0), qBound(0.0, bottom, 1.0)));
}

/* eventPos: Mouse position in uncropped page coordinates.
   ad: The annotation to get the handle for. */
MouseAnnotation::ResizeHandle MouseAnnotation::getHandleAt(const QPoint eventPos, const AnnotationDescription &ad) const
{
    ResizeHandle selected = RH_None;

    if (ad.annotation->canBeResized()) {
        for (const ResizeHandle &handle : m_resizeHandleList) {
            const QRect rect = getHandleRect(handle, ad);
            if (rect.contains(eventPos)) {
                selected |= handle;
            }
        }

        /*
         * Handles may overlap when selection is very small.
         * Then it can happen that cursor is over more than one handles,
         * and therefore maybe more than two flags are set.
         * Favor one handle in that case.
         */
        if ((selected & RH_BottomRight) == RH_BottomRight) {
            return RH_BottomRight;
        }
        if ((selected & RH_TopRight) == RH_TopRight) {
            return RH_TopRight;
        }
        if ((selected & RH_TopLeft) == RH_TopLeft) {
            return RH_TopLeft;
        }
        if ((selected & RH_BottomLeft) == RH_BottomLeft) {
            return RH_BottomLeft;
        }
    }

    if (selected == RH_None && ad.annotation->canBeMoved()) {
        const QRect boundingRect = Okular::AnnotationUtils::annotationGeometry(ad.annotation, ad.pageViewItem->uncroppedWidth(), ad.pageViewItem->uncroppedHeight());
        if (boundingRect.contains(eventPos)) {
            return RH_Content;
        }
    }

    return selected;
}

/* Get the rectangle for a specified resizie handle. */
QRect MouseAnnotation::getHandleRect(ResizeHandle handle, const AnnotationDescription &ad) const
{
    const QRect boundingRect = Okular::AnnotationUtils::annotationGeometry(ad.annotation, ad.pageViewItem->uncroppedWidth(), ad.pageViewItem->uncroppedHeight());
    int left, top;

    if (handle & RH_Top) {
        top = boundingRect.top() - handleSizeHalf;
    } else if (handle & RH_Bottom) {
        top = boundingRect.bottom() - handleSizeHalf;
    } else {
        top = boundingRect.top() + boundingRect.height() / 2 - handleSizeHalf;
    }

    if (handle & RH_Left) {
        left = boundingRect.left() - handleSizeHalf;
    } else if (handle & RH_Right) {
        left = boundingRect.right() - handleSizeHalf;
    } else {
        left = boundingRect.left() + boundingRect.width() / 2 - handleSizeHalf;
    }

    return QRect(left, top, handleSize, handleSize);
}

/* Convert a resize handle delta into two adjust delta coordinates. */
void MouseAnnotation::handleToAdjust(const QPointF dIn, QPointF &dOut1, QPointF &dOut2, MouseAnnotation::ResizeHandle handle, Okular::Rotation rotation)
{
    const MouseAnnotation::ResizeHandle rotatedHandle = MouseAnnotation::rotateHandle(handle, rotation);
    dOut1.rx() = (rotatedHandle & MouseAnnotation::RH_Left) ? dIn.x() : 0;
    dOut1.ry() = (rotatedHandle & MouseAnnotation::RH_Top) ? dIn.y() : 0;
    dOut2.rx() = (rotatedHandle & MouseAnnotation::RH_Right) ? dIn.x() : 0;
    dOut2.ry() = (rotatedHandle & MouseAnnotation::RH_Bottom) ? dIn.y() : 0;
}

QPointF MouseAnnotation::rotateInRect(const QPointF rotated, Okular::Rotation rotation)
{
    QPointF ret;

    switch (rotation) {
    case Okular::Rotation90:
        ret = QPointF(rotated.y(), -rotated.x());
        break;
    case Okular::Rotation180:
        ret = QPointF(-rotated.x(), -rotated.y());
        break;
    case Okular::Rotation270:
        ret = QPointF(-rotated.y(), rotated.x());
        break;
    case Okular::Rotation0: /* no modifications */
    default:                /* other cases */
        ret = rotated;
    }

    return ret;
}

MouseAnnotation::ResizeHandle MouseAnnotation::rotateHandle(MouseAnnotation::ResizeHandle handle, Okular::Rotation rotation)
{
    unsigned int rotatedHandle = 0;
    switch (rotation) {
    case Okular::Rotation90:
        /* bit rotation: #1 => #4, #2 => #1, #3 => #2, #4 => #3 */
        rotatedHandle = (handle << 3 | handle >> (4 - 3)) & RH_AllHandles;
        break;
    case Okular::Rotation180:
        /* bit rotation: #1 => #3, #2 => #4, #3 => #1, #4 => #2 */
        rotatedHandle = (handle << 2 | handle >> (4 - 2)) & RH_AllHandles;
        break;
    case Okular::Rotation270:
        /* bit rotation: #1 => #2, #2 => #3, #3 => #4, #4 => #1 */
        rotatedHandle = (handle << 1 | handle >> (4 - 1)) & RH_AllHandles;
        break;
    case Okular::Rotation0: /* no modifications */
    default:                /* other cases */
        rotatedHandle = handle;
        break;
    }
    return (MouseAnnotation::ResizeHandle)rotatedHandle;
}

/* Start according action for AMovie/ARichMedia/AScreen/AFileAttachment.
 * It was formerly (before mouse annotation refactoring) called on mouse release event.
 * Now it's called on mouse press. Should we keep the former behavior? */
void MouseAnnotation::processAction(const AnnotationDescription &ad)
{
    if (ad.isValid()) {
        Okular::Annotation *ann = ad.annotation;
        PageViewItem *pageItem = ad.pageViewItem;

        if (ann->subType() == Okular::Annotation::AMovie) {
            VideoWidget *vw = pageItem->videoWidgets().value(static_cast<Okular::MovieAnnotation *>(ann)->movie());
            vw->show();
            vw->play();
        } else if (ann->subType() == Okular::Annotation::ARichMedia) {
            VideoWidget *vw = pageItem->videoWidgets().value(static_cast<Okular::RichMediaAnnotation *>(ann)->movie());
            vw->show();
            vw->play();
        } else if (ann->subType() == Okular::Annotation::AScreen) {
            m_document->processAction(static_cast<Okular::ScreenAnnotation *>(ann)->action());
        } else if (ann->subType() == Okular::Annotation::AFileAttachment) {
            const Okular::FileAttachmentAnnotation *fileAttachAnnot = static_cast<Okular::FileAttachmentAnnotation *>(ann);
            GuiUtils::saveEmbeddedFile(fileAttachAnnot->embeddedFile(), m_pageView);
        }
    }
}
