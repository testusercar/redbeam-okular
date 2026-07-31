/*
    SPDX-FileCopyrightText: 2006 Tobias Koenig <tokoe@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "annotationpopup.h"

#include <KLocalizedString>
#include <QApplication>
#include <QClipboard>
#include <QIcon>
#include <QMenu>

#include "annotationpropertiesdialog.h"
#include "redbeamscopepanel.h"

#include "core/annotations.h"
#include "core/bookmarkmanager.h"
#include "core/document.h"
#include "core/page.h"
#include "gui/guiutils.h"
#include "okmenutitle.h"

#include <KIO/JobUiDelegateFactory>
#include <KIO/OpenUrlJob>
#include <QActionGroup>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QVariant>

Q_DECLARE_METATYPE(AnnotationPopup::AnnotPagePair)

namespace
{
bool annotationHasFileAttachment(Okular::Annotation *annotation)
{
    return (annotation->subType() == Okular::Annotation::AFileAttachment || annotation->subType() == Okular::Annotation::ARichMedia);
}

Okular::EmbeddedFile *embeddedFileFromAnnotation(Okular::Annotation *annotation)
{
    if (annotation->subType() == Okular::Annotation::AFileAttachment) {
        const Okular::FileAttachmentAnnotation *fileAttachAnnot = static_cast<Okular::FileAttachmentAnnotation *>(annotation);
        return fileAttachAnnot->embeddedFile();
    } else if (annotation->subType() == Okular::Annotation::ARichMedia) {
        const Okular::RichMediaAnnotation *richMediaAnnot = static_cast<Okular::RichMediaAnnotation *>(annotation);
        return richMediaAnnot->embeddedFile();
    } else {
        return nullptr;
    }
}

QString redbeamPopupScopeSlug(QString value)
{
    value = value.trimmed().toLower();
    value.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    value.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return value.left(64);
}

bool redbeamPopupIsScopeAssignable(const Okular::Annotation *annotation)
{
    if (!annotation) {
        return false;
    }
    const QString uniqueName = annotation->uniqueName();
    return uniqueName.startsWith(QStringLiteral("redbeam-area-")) || uniqueName.startsWith(QStringLiteral("redbeam-cutout-")) || uniqueName.startsWith(QStringLiteral("redbeam-pattern-"))
        || uniqueName.startsWith(QStringLiteral("redbeam-markup-"));
}

RedbeamScopePanel *redbeamPopupScopePanel(QWidget *parent)
{
    if (!parent) {
        return nullptr;
    }
    QObject *object = parent->property("redbeamScopePanel").value<QObject *>();
    return qobject_cast<RedbeamScopePanel *>(object);
}

QString redbeamPopupScopeIdForAnnotation(const Okular::Annotation *annotation, const QList<RedbeamScopeDefinition> &scopes)
{
    if (!annotation) {
        return QString();
    }
    const QString uniqueName = annotation->uniqueName();
    for (const RedbeamScopeDefinition &scope : scopes) {
        const QString marker = QStringLiteral("-scope-") + redbeamPopupScopeSlug(scope.id) + QLatin1Char('-');
        if (!scope.id.isEmpty() && uniqueName.contains(marker)) {
            return scope.id;
        }
    }
    return QString();
}

QString redbeamPopupBaseUniqueName(const QString &uniqueName)
{
    const int scopeIndex = uniqueName.indexOf(QStringLiteral("-scope-"));
    if (scopeIndex > 0) {
        return uniqueName.left(scopeIndex);
    }

    const QStringList knownBases = {
        QStringLiteral("redbeam-markup-highlight"),
        QStringLiteral("redbeam-markup-callout"),
        QStringLiteral("redbeam-markup-polygon"),
        QStringLiteral("redbeam-pattern-direction"),
        QStringLiteral("redbeam-pattern-origin"),
        QStringLiteral("redbeam-cutout-rectangle"),
        QStringLiteral("redbeam-cutout-polygon"),
        QStringLiteral("redbeam-cutout-mcp"),
        QStringLiteral("redbeam-area-rectangle"),
        QStringLiteral("redbeam-area-polygon"),
        QStringLiteral("redbeam-area-mcp"),
    };
    for (const QString &base : knownBases) {
        if (uniqueName.startsWith(base)) {
            return base;
        }
    }
    return uniqueName;
}

QColor redbeamPopupShadeColor(const QColor &color, qreal factor)
{
    QColor result = color;
    if (!result.isValid()) {
        result = QColor(QStringLiteral("#2d9cdb"));
    }
    if (factor >= 1.0) {
        return result.lighter(qRound(factor * 100.0));
    }
    return result.darker(qRound((1.0 / qMax<qreal>(0.05, factor)) * 100.0));
}

QColor redbeamPopupScopeColor(const RedbeamScopeDefinition &scope)
{
    const QColor color(scope.parameters.value(QStringLiteral("scopeColor")).toString(QStringLiteral("#2d9cdb")));
    return color.isValid() ? color : QColor(QStringLiteral("#2d9cdb"));
}

void redbeamPopupApplyScopeStyle(Okular::Annotation *annotation, const RedbeamScopeDefinition &scope)
{
    if (!annotation) {
        return;
    }
    const QString uniqueName = annotation->uniqueName();
    const QColor base = redbeamPopupScopeColor(scope);
    QColor stroke = base;
    QColor fill = base;
    qreal opacity = 0.95;

    if (uniqueName.startsWith(QStringLiteral("redbeam-cutout-"))) {
        stroke = redbeamPopupShadeColor(base, 0.78);
        fill = stroke;
        opacity = 0.22;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-pattern-origin")) || uniqueName.startsWith(QStringLiteral("redbeam-pattern-direction"))) {
        stroke = redbeamPopupShadeColor(base, 0.82);
        fill = stroke;
        opacity = 0.92;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-polygon"))) {
        opacity = 0.22;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-highlight"))) {
        opacity = 0.35;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-markup-callout"))) {
        opacity = 0.18;
    } else if (uniqueName.startsWith(QStringLiteral("redbeam-area-"))) {
        opacity = 0.20;
    }

    annotation->style().setColor(stroke);
    annotation->style().setOpacity(opacity);
    if (auto *geom = dynamic_cast<Okular::GeomAnnotation *>(annotation)) {
        geom->setGeometricalInnerColor(fill);
    }
    if (auto *line = dynamic_cast<Okular::LineAnnotation *>(annotation)) {
        line->setLineInnerColor(fill);
    }
    if (uniqueName.startsWith(QStringLiteral("redbeam-markup-callout"))) {
        if (auto *text = dynamic_cast<Okular::TextAnnotation *>(annotation)) {
            text->setTextColor(base.lightnessF() < 0.35 ? QColor(Qt::white) : QColor(Qt::black));
        }
    }
}

}

AnnotationPopup::AnnotationPopup(Okular::Document *document, MenuMode mode, QWidget *parent)
    : mParent(parent)
    , mDocument(document)
    , mMenuMode(mode)
{
}

void AnnotationPopup::addAnnotation(Okular::Annotation *annotation, int pageNumber)
{
    AnnotPagePair pair(annotation, pageNumber);
    if (!mAnnotations.contains(pair)) {
        mAnnotations.append(pair);
    }
}

void AnnotationPopup::exec(const QPoint point)
{
    if (mAnnotations.isEmpty()) {
        return;
    }

    QMenu menu(mParent);

    addActionsToMenu(&menu);

    menu.exec(point.isNull() ? QCursor::pos() : point);
}

void AnnotationPopup::addActionsToMenu(QMenu *menu)
{
    QAction *action = nullptr;

    if (mMenuMode == SingleAnnotationMode) {
        const bool onlyOne = (mAnnotations.count() == 1);

        const AnnotPagePair &pair = mAnnotations.at(0);

        menu->addAction(new OKMenuTitle(menu, i18ncp("Menu title", "Annotation", "%1 Annotations", mAnnotations.count())));

        action = menu->addAction(QIcon::fromTheme(QStringLiteral("comment")), i18n("&Open Pop-up Note"));
        action->setEnabled(onlyOne);
        connect(action, &QAction::triggered, menu, [this, pair] { doOpenAnnotationWindow(pair); });

        Okular::DocumentViewport vp = calculateAnnotationViewport(pair);
        bool isBookmarked = mDocument->bookmarkManager()->isBookmarked(vp);

        if (isBookmarked) {
            action = menu->addAction(QIcon::fromTheme(QStringLiteral("bookmark-remove")), i18n("Remove Bookmark"));
            action->setEnabled(onlyOne);
            connect(action, &QAction::triggered, menu, [this, pair] { doRemoveAnnotationBookmark(pair); });
        } else {
            action = menu->addAction(QIcon::fromTheme(QStringLiteral("bookmark-new")), i18n("Add Bookmark"));
            action->setEnabled(onlyOne);
            connect(action, &QAction::triggered, menu, [this, pair] { doAddAnnotationBookmark(pair); });
        }

        if (!pair.annotation->contents().isEmpty()) {
            action = menu->addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy Text to Clipboard"));
            const bool copyAllowed = mDocument->isAllowed(Okular::AllowCopy);
            if (!copyAllowed) {
                action->setEnabled(false);
                action->setText(i18n("Copy forbidden by DRM"));
            }
            connect(action, &QAction::triggered, menu, [this, pair] { doCopyAnnotation(pair); });
        }

        addRedbeamScopeMenu(menu, pair);
        addRedbeamAreaTakeoffAction(menu, pair);

        action = menu->addAction(QIcon::fromTheme(QStringLiteral("list-remove")), i18n("&Delete"));
        action->setEnabled(mDocument->isAllowed(Okular::AllowNotes));
        connect(action, &QAction::triggered, menu, [this] {
            for (const AnnotPagePair &pair : std::as_const(mAnnotations)) {
                doRemovePageAnnotation(pair);
            }
        });

        for (const AnnotPagePair &annot : std::as_const(mAnnotations)) {
            if (!mDocument->canRemovePageAnnotation(annot.annotation)) {
                action->setEnabled(false);
            }
        }

        action = menu->addAction(QIcon::fromTheme(QStringLiteral("configure")), i18n("&Properties"));
        action->setEnabled(onlyOne);
        connect(action, &QAction::triggered, menu, [this, pair] { doOpenPropertiesDialog(pair); });

        if (onlyOne && annotationHasFileAttachment(pair.annotation)) {
            const Okular::EmbeddedFile *embeddedFile = embeddedFileFromAnnotation(pair.annotation);
            if (embeddedFile) {
                const QString openText = i18nc("%1 is the name of the file to open", "&Open '%1'…", embeddedFile->name());
                action = menu->addAction(QIcon::fromTheme(QStringLiteral("document-open")), openText);
                connect(action, &QAction::triggered, menu, [this, pair] { doOpenEmbeddedFile(pair); });

                const QString saveText = i18nc("%1 is the name of the file to save", "&Save '%1'…", embeddedFile->name());
                menu->addSeparator();
                action = menu->addAction(QIcon::fromTheme(QStringLiteral("document-save")), saveText);
                connect(action, &QAction::triggered, menu, [this, pair] { doSaveEmbeddedFile(pair); });
            }
        }
    } else {
        for (const AnnotPagePair &pair : std::as_const(mAnnotations)) {
            menu->addAction(new OKMenuTitle(menu, GuiUtils::captionForAnnotation(pair.annotation)));

            action = menu->addAction(QIcon::fromTheme(QStringLiteral("comment")), i18n("&Open Pop-up Note"));
            connect(action, &QAction::triggered, menu, [this, pair] { doOpenAnnotationWindow(pair); });

            Okular::DocumentViewport vp = calculateAnnotationViewport(pair);
            bool isBookmarked = mDocument->bookmarkManager()->isBookmarked(vp);

            if (isBookmarked) {
                action = menu->addAction(QIcon::fromTheme(QStringLiteral("bookmark-remove")), i18n("Remove Bookmark"));
                connect(action, &QAction::triggered, menu, [this, pair] { doRemoveAnnotationBookmark(pair); });
            } else {
                action = menu->addAction(QIcon::fromTheme(QStringLiteral("bookmark-new")), i18n("Add Bookmark"));
                connect(action, &QAction::triggered, menu, [this, pair] { doAddAnnotationBookmark(pair); });
            }

            if (!pair.annotation->contents().isEmpty()) {
                action = menu->addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy Text to Clipboard"));
                const bool copyAllowed = mDocument->isAllowed(Okular::AllowCopy);
                if (!copyAllowed) {
                    action->setEnabled(false);
                    action->setText(i18n("Copy forbidden by DRM"));
                }
                connect(action, &QAction::triggered, menu, [this, pair] { doCopyAnnotation(pair); });
            }

            addRedbeamScopeMenu(menu, pair);
            addRedbeamAreaTakeoffAction(menu, pair);

            action = menu->addAction(QIcon::fromTheme(QStringLiteral("list-remove")), i18n("&Delete"));
            action->setEnabled(mDocument->isAllowed(Okular::AllowNotes) && mDocument->canRemovePageAnnotation(pair.annotation));
            connect(action, &QAction::triggered, menu, [this, pair] { doRemovePageAnnotation(pair); });

            action = menu->addAction(QIcon::fromTheme(QStringLiteral("configure")), i18n("&Properties"));
            connect(action, &QAction::triggered, menu, [this, pair] { doOpenPropertiesDialog(pair); });

            if (annotationHasFileAttachment(pair.annotation)) {
                const Okular::EmbeddedFile *embeddedFile = embeddedFileFromAnnotation(pair.annotation);
                if (embeddedFile) {
                    const QString openText = i18nc("%1 is the name of the file to open", "&Open '%1'…", embeddedFile->name());
                    action = menu->addAction(QIcon::fromTheme(QStringLiteral("document-open")), openText);
                    connect(action, &QAction::triggered, menu, [this, pair] { doOpenEmbeddedFile(pair); });

                    const QString saveText = i18nc("%1 is the name of the file to save", "&Save '%1'…", embeddedFile->name());
                    menu->addSeparator();
                    action = menu->addAction(QIcon::fromTheme(QStringLiteral("document-save")), saveText);
                    connect(action, &QAction::triggered, menu, [this, pair] { doSaveEmbeddedFile(pair); });
                }
            }
        }
    }
}

void AnnotationPopup::doCopyAnnotation(AnnotPagePair pair)
{
    const QString text = pair.annotation->contents();
    if (!text.isEmpty()) {
        QClipboard *cb = QApplication::clipboard();
        cb->setText(text, QClipboard::Clipboard);
    }
}

void AnnotationPopup::doRemovePageAnnotation(AnnotPagePair pair)
{
    if (pair.pageNumber != -1) {
        mDocument->removePageAnnotation(pair.pageNumber, pair.annotation);
    }
}

void AnnotationPopup::doOpenAnnotationWindow(AnnotPagePair pair)
{
    Q_EMIT openAnnotationWindow(pair.annotation, pair.pageNumber);
}

void AnnotationPopup::doOpenPropertiesDialog(AnnotPagePair pair)
{
    if (pair.pageNumber != -1) {
        AnnotsPropertiesDialog propdialog(mParent, mDocument, pair.pageNumber, pair.annotation);
        propdialog.exec();
    }
}

void AnnotationPopup::doSaveEmbeddedFile(AnnotPagePair pair)
{
    Okular::EmbeddedFile *embeddedFile = embeddedFileFromAnnotation(pair.annotation);
    GuiUtils::saveEmbeddedFile(embeddedFile, mParent);
}

void AnnotationPopup::doOpenEmbeddedFile(AnnotPagePair pair)
{
    Okular::EmbeddedFile *embeddedFile = embeddedFileFromAnnotation(pair.annotation);
    if (!embeddedFile) {
        return;
    }
    // preserve the file extension so the OS knows which app to use
    const QString name = embeddedFile->name();
    const QString extension = QFileInfo(name).suffix();
    const QString templateName = QDir::tempPath() + QLatin1Char('/') + QFileInfo(name).baseName() + QStringLiteral(".XXXXXX.") + extension;
    QTemporaryFile tempFile(templateName);
    tempFile.setAutoRemove(false);

    if (tempFile.open()) {
        tempFile.write(embeddedFile->data());
        tempFile.setPermissions(QFile::ReadOwner);
        const QString fileName = tempFile.fileName();
        tempFile.close();
        auto *job = new KIO::OpenUrlJob(QUrl::fromLocalFile(fileName));
        job->setUiDelegate(KIO::createDefaultJobUiDelegate(KJobUiDelegate::AutoHandlingEnabled, mParent));
        job->start();
    }
}

void AnnotationPopup::addRedbeamScopeMenu(QMenu *menu, AnnotPagePair pair)
{
    if (!menu || !mDocument || !redbeamPopupIsScopeAssignable(pair.annotation)) {
        return;
    }

    const QString documentPath = mDocument->currentDocument().toDisplayString(QUrl::PreferLocalFile);
    RedbeamScopeStore store;
    store.setDocumentPath(documentPath);
    const QList<RedbeamScopeDefinition> scopes = store.scopes();
    if (scopes.isEmpty()) {
        return;
    }

    QMenu *scopeMenu = menu->addMenu(QIcon::fromTheme(QStringLiteral("view-list-details")), i18n("Redbeam Scope"));
    QActionGroup *group = new QActionGroup(scopeMenu);
    group->setExclusive(true);

    const QString currentScopeId = redbeamPopupScopeIdForAnnotation(pair.annotation, scopes);
    for (const RedbeamScopeDefinition &scope : scopes) {
        QAction *scopeAction = scopeMenu->addAction(QStringLiteral("%1 (%2)").arg(scope.label, scope.type));
        scopeAction->setCheckable(true);
        scopeAction->setChecked(scope.id == currentScopeId);
        group->addAction(scopeAction);
        connect(scopeAction, &QAction::triggered, scopeMenu, [this, pair, scope]() { doAssignRedbeamScope(pair, scope.id); });
    }
}

void AnnotationPopup::addRedbeamAreaTakeoffAction(QMenu *menu, AnnotPagePair pair)
{
    if (!menu || !pair.annotation || !RedbeamScopePanel::isAreaTakeoffConversionCandidate(pair.annotation)) {
        return;
    }

    QAction *action = menu->addAction(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add to Current Redbeam Scope as Area Takeoff"));
    RedbeamScopePanel *scopePanel = redbeamPopupScopePanel(mParent);
    if (!scopePanel) {
        const QString reason = i18n("No active Redbeam scope is available in this view.");
        action->setEnabled(false);
        action->setText(i18n("Add to Current Redbeam Scope as Area Takeoff (%1)", reason));
        action->setToolTip(reason);
        return;
    }

    const QString reason = scopePanel->areaTakeoffConversionUnavailableReason(pair.annotation);
    if (!reason.isEmpty()) {
        action->setEnabled(false);
        action->setText(i18n("Add to Current Redbeam Scope as Area Takeoff (%1)", reason));
        action->setToolTip(reason);
        return;
    }

    connect(action, &QAction::triggered, menu, [this, pair] { doAddAnnotationToCurrentRedbeamScopeAsAreaTakeoff(pair); });
}

void AnnotationPopup::doAssignRedbeamScope(AnnotPagePair pair, const QString &scopeId)
{
    if (!mDocument || pair.pageNumber < 0 || !redbeamPopupIsScopeAssignable(pair.annotation)) {
        return;
    }

    const QString documentPath = mDocument->currentDocument().toDisplayString(QUrl::PreferLocalFile);
    RedbeamScopeStore store;
    store.setDocumentPath(documentPath);
    const RedbeamScopeDefinition scope = store.scopeById(scopeId);
    if (scope.id.isEmpty()) {
        return;
    }

    const QString newUniqueName = QStringLiteral("%1-scope-%2-%3")
                                      .arg(redbeamPopupBaseUniqueName(pair.annotation->uniqueName()), redbeamPopupScopeSlug(scope.id), QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (newUniqueName == pair.annotation->uniqueName()) {
        return;
    }

    mDocument->prepareToModifyAnnotationProperties(pair.annotation);
    pair.annotation->setUniqueName(newUniqueName);
    redbeamPopupApplyScopeStyle(pair.annotation, scope);
    pair.annotation->setModificationDate(QDateTime::currentDateTime());
    mDocument->modifyPageAnnotationProperties(pair.pageNumber, pair.annotation);
}

void AnnotationPopup::doAddAnnotationToCurrentRedbeamScopeAsAreaTakeoff(AnnotPagePair pair)
{
    RedbeamScopePanel *scopePanel = redbeamPopupScopePanel(mParent);
    if (!scopePanel) {
        return;
    }
    QString failureReason;
    scopePanel->addAnnotationToActiveScopeAsAreaTakeoff(pair.annotation, pair.pageNumber, &failureReason);
}

// This code comes from Reviews::activated in side_reviews.cpp
Okular::DocumentViewport AnnotationPopup::calculateAnnotationViewport(AnnotPagePair pair) const
{
    Okular::DocumentViewport vp;

    const Okular::Page *page = mDocument->page(pair.pageNumber);
    if (!page || !pair.annotation) {
        return vp; // Return empty viewport on error
    }

    QRect rect = Okular::AnnotationUtils::annotationGeometry(pair.annotation, page->width(), page->height());
    Okular::NormalizedRect nr(rect, (int)page->width(), (int)page->height());

    vp.pageNumber = pair.pageNumber;
    vp.rePos.enabled = true;
    vp.rePos.pos = Okular::DocumentViewport::Center;
    vp.rePos.normalizedX = (nr.right + nr.left) / 2.0;
    vp.rePos.normalizedY = (nr.bottom + nr.top) / 2.0;

    return vp;
}

void AnnotationPopup::doAddAnnotationBookmark(AnnotPagePair pair)
{
    if (pair.pageNumber != -1) {
        Okular::DocumentViewport vp = calculateAnnotationViewport(pair);
        QString title = pair.annotation->contents();
        if (title.isEmpty()) {
            mDocument->bookmarkManager()->addBookmark(mDocument->currentDocument(), vp);
        } else {
            mDocument->bookmarkManager()->addBookmark(mDocument->currentDocument(), vp, title);
        }
    }
}

void AnnotationPopup::doRemoveAnnotationBookmark(AnnotPagePair pair)
{
    if (pair.pageNumber != -1) {
        Okular::DocumentViewport vp = calculateAnnotationViewport(pair);
        mDocument->bookmarkManager()->removeBookmark(vp);
    }
}
