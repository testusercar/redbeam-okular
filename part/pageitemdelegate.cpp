/*
    SPDX-FileCopyrightText: 2006 Pino Toscano <pino@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "pageitemdelegate.h"

// qt/kde includes
#include <QAbstractItemView>
#include <QApplication>
#include <QCryptographicHash>
#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QModelIndex>
#include <QPainter>
#include <QRegularExpression>
#include <QSettings>
#include <QSet>
#include <QStringList>
#include <QStyleOptionViewItem>
#include <QTextDocument>
#include <QToolTip>
#include <QUrl>
#include <QVariant>
#include <QWidget>
#include <utility>

// local includes
#include "core/annotations.h"
#include "core/document.h"
#include "core/page.h"
#include "gui/tocmodel.h"
#include "settings.h"

#define PAGEITEMDELEGATE_INTERNALMARGIN 3

struct RedbeamScopeMarker {
    QString slug;
    QString label;
    QColor color;
    int overflowCount = 0;
};

static constexpr int RedbeamContentsMaxVisibleMarkers = 5;

struct RedbeamScopeConfig {
    QString documentPath;
    QSet<QString> scopeIds;
    QHash<QString, QString> labels;
    QHash<QString, QColor> colors;
};

class PageItemDelegate::Private
{
public:
    explicit Private(Okular::Document *document)
        : document(document)
    {
    }

    QModelIndex index;
    Okular::Document *document = nullptr;
    mutable RedbeamScopeConfig scopeConfig;
    mutable QHash<int, QVector<RedbeamScopeMarker>> markerCache;
};

static bool redbeamContentsSingleLineMode(const QObject *delegate)
{
    const QObject *owner = delegate ? delegate->parent() : nullptr;
    return owner && owner->property("redbeamSingleLineContents").toBool();
}

static QString redbeamDelegateScopeSlug(const QString &value)
{
    QString slug = value.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    slug.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return slug.left(64);
}

static QString redbeamDelegateDocumentFingerprint(const QString &documentPath)
{
    if (documentPath.isEmpty()) {
        return QStringLiteral("no-document");
    }
    return QString::fromLatin1(QCryptographicHash::hash(documentPath.toUtf8(), QCryptographicHash::Sha1).toHex());
}

static QString redbeamDelegateScopeSlugFromUniqueName(const QString &uniqueName)
{
    if (!uniqueName.startsWith(QStringLiteral("redbeam-")) || uniqueName.startsWith(QStringLiteral("redbeam-payload-")) || uniqueName.startsWith(QStringLiteral("redbeam-layout-preview-"))
        || uniqueName.startsWith(QStringLiteral("redbeam-calibration"))) {
        return QString();
    }

    static const QRegularExpression scopedUuidRe(QStringLiteral("-scope-(.+)-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QRegularExpressionMatch match = scopedUuidRe.match(uniqueName);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

static QVector<RedbeamScopeMarker> redbeamVisibleScopeMarkers(QVector<RedbeamScopeMarker> markers)
{
    if (markers.size() <= RedbeamContentsMaxVisibleMarkers) {
        return markers;
    }

    const int visibleScopeCount = RedbeamContentsMaxVisibleMarkers - 1;
    const int overflowCount = markers.size() - visibleScopeCount;
    QStringList overflowLabels;
    for (int i = visibleScopeCount; i < markers.size(); ++i) {
        overflowLabels.append(markers.at(i).label);
    }

    markers.resize(visibleScopeCount);
    QString overflowLabel = QStringLiteral("+%1 more scope%2").arg(overflowCount).arg(overflowCount == 1 ? QString() : QStringLiteral("s"));
    if (!overflowLabels.isEmpty()) {
        overflowLabel += QLatin1Char('\n') + overflowLabels.join(QStringLiteral("\n"));
    }
    markers.append({QString(), overflowLabel, QColor(QStringLiteral("#6b7280")), overflowCount});
    return markers;
}

static RedbeamScopeConfig redbeamScopeConfigForDocument(Okular::Document *document)
{
    RedbeamScopeConfig config;
    if (!document) {
        return config;
    }

    config.documentPath = document->currentDocument().toDisplayString(QUrl::PreferLocalFile);
    QSettings settings;
    const QByteArray raw = settings.value(QStringLiteral("Redbeam/ScopeSidebar/%1/scopes").arg(redbeamDelegateDocumentFingerprint(config.documentPath))).toByteArray();
    const QJsonArray scopes = QJsonDocument::fromJson(raw).array();
    for (const QJsonValue &value : scopes) {
        const QJsonObject object = value.toObject();
        const QString slug = redbeamDelegateScopeSlug(object.value(QStringLiteral("id")).toString());
        if (slug.isEmpty()) {
            continue;
        }

        config.scopeIds.insert(slug);

        const QString label = object.value(QStringLiteral("label")).toString();
        if (!label.isEmpty()) {
            config.labels.insert(slug, label);
        }

        const QString colorValue = object.value(QStringLiteral("parameters")).toObject().value(QStringLiteral("scopeColor")).toString();
        QColor color(colorValue.isEmpty() ? QStringLiteral("#2d9cdb") : colorValue);
        if (!color.isValid()) {
            color = QColor(QStringLiteral("#2d9cdb"));
        }
        config.colors.insert(slug, color);
    }
    return config;
}

template<typename DelegatePrivate>
static const RedbeamScopeConfig &redbeamEnsureScopeConfig(DelegatePrivate *d)
{
    static const RedbeamScopeConfig emptyConfig;
    if (!d || !d->document) {
        return emptyConfig;
    }

    const QString documentPath = d->document->currentDocument().toDisplayString(QUrl::PreferLocalFile);
    if (d->scopeConfig.documentPath != documentPath) {
        d->scopeConfig = redbeamScopeConfigForDocument(d->document);
        d->markerCache.clear();
    }
    return d->scopeConfig;
}

template<typename DelegatePrivate>
static QVector<RedbeamScopeMarker> redbeamScopeMarkersForPage(DelegatePrivate *d, const QModelIndex &index)
{
    QVector<RedbeamScopeMarker> markers;
    if (!d || !d->document || !index.isValid()) {
        return markers;
    }

    bool ok = false;
    const int pageIndex = index.data(TOCModel::PageRole).toString().toInt(&ok) - 1;
    if (!ok || pageIndex < 0 || pageIndex >= static_cast<int>(d->document->pages())) {
        return markers;
    }

    const auto cacheIt = d->markerCache.constFind(pageIndex);
    if (cacheIt != d->markerCache.cend()) {
        return cacheIt.value();
    }

    const Okular::Page *page = d->document->page(pageIndex);
    if (!page) {
        return markers;
    }

    const auto &scopeConfig = redbeamEnsureScopeConfig(d);
    QSet<QString> seenScopes;
    for (const Okular::Annotation *annotation : page->annotations()) {
        if (!annotation) {
            continue;
        }

        const QString scope = redbeamDelegateScopeSlugFromUniqueName(annotation->uniqueName());
        if (scope.isEmpty() || seenScopes.contains(scope)) {
            continue;
        }
        seenScopes.insert(scope);

        QColor color = scopeConfig.colors.value(scope);
        if (!scopeConfig.scopeIds.contains(scope)) {
            color = annotation->style().color();
        }
        if (!color.isValid()) {
            color = QColor(QStringLiteral("#2d9cdb"));
        }

        markers.append({scope, scopeConfig.labels.value(scope, scope), color});
    }

    markers = redbeamVisibleScopeMarkers(markers);
    d->markerCache.insert(pageIndex, markers);
    return markers;
}

static constexpr int RedbeamContentsDotDiameter = 8;
static constexpr int RedbeamContentsDotGap = 3;

static QVector<QRectF> redbeamScopeDotRects(const QRect &rect, Qt::LayoutDirection direction, int count)
{
    QVector<QRectF> rects;
    if (count <= 0) {
        return rects;
    }
    const int dotStep = RedbeamContentsDotDiameter + RedbeamContentsDotGap;
    const int totalWidth = RedbeamContentsDotDiameter + (count - 1) * dotStep;
    int x = direction == Qt::RightToLeft ? rect.left() + 3 + totalWidth - RedbeamContentsDotDiameter : rect.right() - totalWidth - 3;
    const int y = rect.top() + (rect.height() - RedbeamContentsDotDiameter) / 2;
    for (int i = 0; i < count; ++i) {
        rects.append(QRectF(x, y, RedbeamContentsDotDiameter, RedbeamContentsDotDiameter));
        x += direction == Qt::RightToLeft ? -dotStep : dotStep;
    }
    return rects;
}

PageItemDelegate::PageItemDelegate(QObject *parent, Okular::Document *document)
    : QItemDelegate(parent)
    , d(new Private(document))
{
}

PageItemDelegate::~PageItemDelegate()
{
    delete d;
}

void PageItemDelegate::clearScopeMarkerCache(int page)
{
    d->scopeConfig = redbeamScopeConfigForDocument(d->document);
    if (page < 0) {
        d->markerCache.clear();
        return;
    }
    d->markerCache.remove(page);
}

void PageItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    d->index = index;
    QItemDelegate::paint(painter, option, index);
}

QSize PageItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QSize size = QItemDelegate::sizeHint(option, index);
    if (redbeamContentsSingleLineMode(this)) {
        const int height = QFontMetrics(option.font).height() + 6;
        size.setHeight(qMax(qMax(height, RedbeamContentsDotDiameter + 4), QApplication::style()->pixelMetric(QStyle::PM_SmallIconSize) + 4));
    }
    return size;
}

bool PageItemDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &option, const QModelIndex &index)
{
    if (event && event->type() == QEvent::ToolTip && redbeamContentsSingleLineMode(this)) {
        const QVector<RedbeamScopeMarker> markers = redbeamScopeMarkersForPage(d, index);
        const QVector<QRectF> dotRects = redbeamScopeDotRects(option.rect, option.direction, markers.size());
        for (int i = qMin(markers.size(), dotRects.size()) - 1; i >= 0; --i) {
            if (dotRects.at(i).contains(event->pos())) {
                QToolTip::showText(event->globalPos(), markers.at(i).label, view);
                return true;
            }
        }
        QToolTip::hideText();
    }
    return QItemDelegate::helpEvent(event, view, option, index);
}

void PageItemDelegate::drawDisplay(QPainter *painter, const QStyleOptionViewItem &option, const QRect &rect, const QString &text) const
{
    if (redbeamContentsSingleLineMode(this)) {
        QVector<RedbeamScopeMarker> markers = redbeamScopeMarkersForPage(d, d->index);
        // Contents already provides the authoritative entry title. Some PDFs
        // put the full sheet title in the page-label field, which previously
        // rendered as a dim duplicate beside every entry. Reserve the trailing
        // metadata column for the compact numeric PDF page instead.
        const QString page = d->index.data(TOCModel::PageRole).toString();
        const QFontMetrics metrics(option.font);
        const int pageWidth = metrics.horizontalAdvance(page) + 8;
        const int markerWidth = markers.isEmpty() ? 0 : RedbeamContentsDotDiameter + (markers.size() - 1) * (RedbeamContentsDotDiameter + RedbeamContentsDotGap) + 8;
        QRect textRect = rect.adjusted(0, 0, -(pageWidth + markerWidth), 0);
        const QString elided = metrics.elidedText(text.simplified(), Qt::ElideRight, qMax(0, textRect.width()));

        painter->save();
        painter->setClipRect(rect);
        painter->setPen(option.palette.color((option.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text));
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, elided);

        QRect markerRect = rect.adjusted(0, 0, -pageWidth, 0);
        const QVector<QRectF> dotRects = redbeamScopeDotRects(markerRect, option.direction, markers.size());
        const QColor outlineColor = option.palette.color((option.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Base);
        const QFont normalFont = painter->font();
        for (int i = 0; i < markers.size() && i < dotRects.size(); ++i) {
            const RedbeamScopeMarker &marker = markers.at(i);
            QColor fill = marker.color;
            fill.setAlpha(230);
            painter->setPen(outlineColor);
            painter->setBrush(fill);
            painter->drawEllipse(dotRects.at(i));

            if (marker.overflowCount > 0) {
                QFont overflowFont = painter->font();
                overflowFont.setBold(true);
                if (overflowFont.pointSize() > 0) {
                    overflowFont.setPointSize(qMax(6, overflowFont.pointSize() - 3));
                }
                painter->setFont(overflowFont);
                painter->setPen(fill.lightnessF() < 0.45 ? QColor(Qt::white) : QColor(Qt::black));
                painter->drawText(dotRects.at(i).toRect(), Qt::AlignCenter, QStringLiteral("+%1").arg(marker.overflowCount));
                painter->setFont(normalFont);
            }
        }
        painter->setPen(option.palette.color((option.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::PlaceholderText));
        painter->drawText(QRect(rect.right() - pageWidth, rect.top(), pageWidth, rect.height()), Qt::AlignRight | Qt::AlignVCenter, page);
        painter->restore();
        return;
    }
    QVariant pageVariant = d->index.data(TOCModel::PageRole);
    QVariant labelVariant = d->index.data(TOCModel::PageLabelRole);
    if ((labelVariant.metaType().id() != QMetaType::QString && !pageVariant.canConvert(QMetaType {QMetaType::QString})) || !Okular::Settings::tocPageColumn()) {
        QItemDelegate::drawDisplay(painter, option, rect, text);
        return;
    }
    QString label = labelVariant.toString();
    QString page = label.isEmpty() ? pageVariant.toString() : label;
    QTextDocument document;
    document.setPlainText(page);
    document.setDefaultFont(option.font);
    int margindelta = QApplication::style()->pixelMetric(QStyle::PM_FocusFrameHMargin) + 1;
    int pageRectWidth = (int)document.size().width();
    QRect newRect(rect);
    QRect pageRect(rect);
    pageRect.setWidth(pageRectWidth + 2 * margindelta);
    newRect.setWidth(newRect.width() - pageRectWidth - PAGEITEMDELEGATE_INTERNALMARGIN);
    if (option.direction == Qt::RightToLeft) {
        newRect.translate(pageRectWidth + PAGEITEMDELEGATE_INTERNALMARGIN, 0);
    } else {
        pageRect.translate(newRect.width() + PAGEITEMDELEGATE_INTERNALMARGIN - 2 * margindelta, 0);
    }
    QItemDelegate::drawDisplay(painter, option, newRect, text);
    QStyleOptionViewItem newoption(option);
    newoption.displayAlignment = (option.displayAlignment & ~Qt::AlignHorizontal_Mask) | Qt::AlignRight;
    QItemDelegate::drawDisplay(painter, newoption, pageRect, page);
}

#include "moc_pageitemdelegate.cpp"
