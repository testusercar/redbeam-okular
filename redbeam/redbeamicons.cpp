/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamicons.h"

#include <QApplication>
#include <QByteArray>
#include <QColor>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QList>
#include <QPalette>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>
#include <QtMath>

#include <utility>

namespace
{
QString assetNameForAction(const QString &rawName)
{
    static const QHash<QString, QString> aliases = {
        {QStringLiteral("folder-documents"), QStringLiteral("folder")},
        {QStringLiteral("document"), QStringLiteral("file")},
        {QStringLiteral("document-open"), QStringLiteral("file-open")},
        {QStringLiteral("document-preview"), QStringLiteral("file-pdf")},
        {QStringLiteral("view-refresh"), QStringLiteral("refresh")},
        {QStringLiteral("arrow-up-double"), QStringLiteral("chevron-double-up")},
        {QStringLiteral("arrow-down-double"), QStringLiteral("chevron-double-down")},
        {QStringLiteral("go-previous"), QStringLiteral("arrow-left")},
        {QStringLiteral("window-new"), QStringLiteral("new-window")},
        {QStringLiteral("draw-polygon"), QStringLiteral("polygon")},
        {QStringLiteral("draw-rectangle"), QStringLiteral("rectangle-selection")},
        {QStringLiteral("origin"), QStringLiteral("crosshair")},
        {QStringLiteral("target"), QStringLiteral("crosshair")},
        {QStringLiteral("draw-arrow"), QStringLiteral("direction")},
        {QStringLiteral("draw-freehand"), QStringLiteral("pencil")},
        {QStringLiteral("document-edit"), QStringLiteral("pencil")},
        {QStringLiteral("draw-highlight"), QStringLiteral("highlighter")},
        {QStringLiteral("callout"), QStringLiteral("comment")},
        {QStringLiteral("bookmarks"), QStringLiteral("bookmark")},
        {QStringLiteral("view-preview"), QStringLiteral("thumbnail")},
        {QStringLiteral("format-justify-left"), QStringLiteral("contents")},
        {QStringLiteral("format-justify-right"), QStringLiteral("contents")},
        {QStringLiteral("format-list-unordered"), QStringLiteral("layers")},
        {QStringLiteral("insert-link"), QStringLiteral("link")},
        {QStringLiteral("edit-unlink"), QStringLiteral("unlink")},
        {QStringLiteral("edit-clear"), QStringLiteral("trash")},
        {QStringLiteral("settings-configure"), QStringLiteral("settings")},
        {QStringLiteral("preferences-desktop-theme"), QStringLiteral("theme")},
        {QStringLiteral("document-send"), QStringLiteral("send")},
        {QStringLiteral("process-stop"), QStringLiteral("stop")},
        {QStringLiteral("view-visible"), QStringLiteral("visible")},
        {QStringLiteral("edit-delete"), QStringLiteral("trash")},
        {QStringLiteral("edit-copy"), QStringLiteral("copy")},
        {QStringLiteral("dialog-ok-apply"), QStringLiteral("check")},
        {QStringLiteral("document-new"), QStringLiteral("file-add")},
        {QStringLiteral("edit-find"), QStringLiteral("search")},
        {QStringLiteral("document-export"), QStringLiteral("export")},
        {QStringLiteral("configure"), QStringLiteral("sliders-horizontal")},
        {QStringLiteral("quantity"), QStringLiteral("calculator")},
    };

    const QString name = rawName.toLower();
    const auto alias = aliases.constFind(name);
    return alias == aliases.cend() ? name : alias.value();
}

QByteArray svgForAsset(const QString &assetName)
{
    static QHash<QString, QByteArray> cache;
    const auto cached = cache.constFind(assetName);
    if (cached != cache.cend()) {
        return cached.value();
    }

    QFile source(QStringLiteral(":/redbeam/icons/lucide-line/%1.svg").arg(assetName));
    if (!source.open(QIODevice::ReadOnly)) {
        return {};
    }
    QByteArray svg = source.readAll();
    // Streamline's free Lucide export uses a 1-unit stroke, which becomes
    // indistinct at the 16-20 px sizes used throughout the shell. Keep the
    // original rounded geometry while normalizing it to a crisp UI weight.
    svg.replace("stroke-width=\"1\"", "stroke-width=\"1.75\"");
    cache.insert(assetName, svg);
    return svg;
}

QColor roleColor(RedbeamIcons::Role role, QIcon::Mode mode)
{
    const bool dark = !qApp || qApp->palette().color(QPalette::Window).lightness() < 128;
    switch (role) {
    case RedbeamIcons::Role::Muted:
        return QColor(dark ? QStringLiteral("#8F8F8F") : QStringLiteral("#6A6A66"));
    case RedbeamIcons::Role::Selected:
        return QColor(dark ? QStringLiteral("#F2F2F2") : QStringLiteral("#1F1F1F"));
    case RedbeamIcons::Role::Disabled:
        return QColor(dark ? QStringLiteral("#666666") : QStringLiteral("#9A9A96"));
    case RedbeamIcons::Role::OnAccent:
        return QColor(QStringLiteral("#050505"));
    case RedbeamIcons::Role::ScopeAccent:
    case RedbeamIcons::Role::Default:
    default:
        if (mode == QIcon::Disabled) {
            return QColor(dark ? QStringLiteral("#666666") : QStringLiteral("#9A9A96"));
        }
        return QColor(dark ? QStringLiteral("#A8A8A8") : QStringLiteral("#60605E"));
    }
}

QPixmap glyphPixmap(const QString &rawName, int logicalSize, const QColor &color)
{
    const QString assetName = assetNameForAction(rawName);
    const QByteArray svg = svgForAsset(assetName);

    constexpr qreal devicePixelRatio = 2.0;
    const int pixelSize = qRound(logicalSize * devicePixelRatio);
    QPixmap pixmap(pixelSize, pixelSize);
    pixmap.setDevicePixelRatio(devicePixelRatio);
    pixmap.fill(Qt::transparent);

    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) {
        return {};
    }

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // QPainter uses device-independent coordinates after the pixmap DPR is set.
    // Rendering into the physical pixel size therefore scales the SVG to 2x and
    // clips its right and bottom halves. Keep the destination in logical units.
    // Preserve a one-pixel optical gutter. Rounded line caps otherwise touch
    // the pixmap edge after high-DPI downsampling and appear clipped or fuzzy.
    const qreal inset = logicalSize <= 18 ? 1.0 : 1.25;
    const QRectF logicalBounds(inset, inset, logicalSize - (2.0 * inset), logicalSize - (2.0 * inset));
    renderer.render(&painter, logicalBounds);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(QRectF(0, 0, logicalSize, logicalSize), color);
    return pixmap;
}

class RedbeamIconEngine final : public QIconEngine
{
public:
    explicit RedbeamIconEngine(QString name, RedbeamIcons::Role role = RedbeamIcons::Role::Default, QColor color = {})
        : m_name(std::move(name))
        , m_role(role)
        , m_color(std::move(color))
    {
    }

    QIconEngine *clone() const override
    {
        return new RedbeamIconEngine(m_name, m_role, m_color);
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State) override
    {
        QColor color = m_color;
        if (!color.isValid()) {
            const RedbeamIcons::Role effectiveRole = m_role == RedbeamIcons::Role::Default
                && (mode == QIcon::Selected || mode == QIcon::Active)
                ? RedbeamIcons::Role::Selected
                : m_role;
            color = roleColor(effectiveRole, mode);
        } else if (mode == QIcon::Disabled) {
            color = roleColor(RedbeamIcons::Role::Disabled, mode);
        }
        return glyphPixmap(m_name, qMax(1, qMin(size.width(), size.height())), color);
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        painter->drawPixmap(rect, pixmap(rect.size(), mode, state));
    }

private:
    QString m_name;
    RedbeamIcons::Role m_role = RedbeamIcons::Role::Default;
    QColor m_color;
};
}

namespace RedbeamIcons
{
QIcon icon(const QString &name)
{
    return icon(name, Role::Default);
}

QIcon icon(const QString &name, Role role)
{
    if (!hasAsset(name)) {
        qWarning() << "REDBEAM Lucide icon mapping is missing:" << name;
        return {};
    }
    return QIcon(new RedbeamIconEngine(name, role));
}

QIcon icon(const QString &name, const QColor &color)
{
    if (!hasAsset(name)) {
        qWarning() << "REDBEAM Lucide icon mapping is missing:" << name;
        return {};
    }
    return QIcon(new RedbeamIconEngine(name, Role::ScopeAccent, color));
}

bool hasAsset(const QString &name)
{
    return !svgForAsset(assetNameForAction(name)).isEmpty();
}
}
