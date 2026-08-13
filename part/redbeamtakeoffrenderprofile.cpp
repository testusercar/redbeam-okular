/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamtakeoffrenderprofile.h"

#include <QElapsedTimer>

#include "../core/document.h"
#include "../core/generator.h"
#include "../core/page.h"
#include "../core/textpage.h"
#include "../gui/pagepainter.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSaveFile>

#include <cmath>

namespace
{
const QString ProtectedSharePointRoot = QStringLiteral("C:/Users/aaron/Maxxit Group/MAXXiT Systems Team Site - Ramp");

QString canonical(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).replace(QLatin1Char('\\'), QLatin1Char('/'));
}

bool saveImageAtomically(const QImage &image, const QString &path, QString *errorMessage)
{
    const QString temporary = path + QStringLiteral(".rendering");
    QFile::remove(temporary);
    if (!image.save(temporary, "PNG")) {
        if (errorMessage) *errorMessage = QStringLiteral("Could not save model render %1").arg(temporary);
        return false;
    }
    QFile::remove(path);
    if (!QFile::rename(temporary, path)) {
        QFile::remove(temporary);
        if (errorMessage) *errorMessage = QStringLiteral("Could not publish model render %1").arg(path);
        return false;
    }
    return true;
}

QJsonObject rectObject(const Okular::NormalizedRect &rect)
{
    return {{QStringLiteral("left"), rect.left},
            {QStringLiteral("top"), rect.top},
            {QStringLiteral("right"), rect.right},
            {QStringLiteral("bottom"), rect.bottom}};
}
}

RedbeamTakeoffRenderService::RedbeamTakeoffRenderService(Okular::Document *document, QObject *parent)
    : QObject(parent)
    , m_document(document)
{
    if (m_document) m_document->addObserver(this);
}

RedbeamTakeoffRenderService::~RedbeamTakeoffRenderService()
{
    if (m_document) m_document->removeObserver(this);
}

bool RedbeamTakeoffRenderService::isProtectedSharePointPath(const QString &path)
{
    const QString candidate = canonical(path);
    const QString protectedRoot = canonical(ProtectedSharePointRoot);
    return candidate.compare(protectedRoot, Qt::CaseInsensitive) == 0
        || candidate.startsWith(protectedRoot + QLatin1Char('/'), Qt::CaseInsensitive);
}

QString RedbeamTakeoffRenderService::cacheKey(const QString &documentSha256, int zeroBasedPageIndex, const RedbeamTakeoffRenderProfile &profile)
{
    QJsonObject input{{QStringLiteral("documentSha256"), documentSha256.toUpper()},
                      {QStringLiteral("pageIndex"), zeroBasedPageIndex},
                      // pdfium-1: pages render out of process from true PDF
                      // points; caches keyed by the old in-process renderer
                      // (device-unit dimensions) are intentionally orphaned.
                      {QStringLiteral("renderer"), QStringLiteral("pdfium-1")},
                      {QStringLiteral("profile"), profile.toJson()}};
    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(input).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
}

QImage RedbeamTakeoffRenderService::renderFullPage(const Okular::Page *page, int pageIndex, int width, int height, QString *errorMessage)
{
    if (!m_document || !page || width <= 0 || height <= 0) return {};
    m_document->requestPixmaps(
        {new Okular::PixmapRequest(this, pageIndex, width, height, 1.0, 0, Okular::PixmapRequest::ModelInput)},
        Okular::Document::NoOption);
    if (!page->hasPixmap(this, width, height)) {
        if (errorMessage) *errorMessage = QStringLiteral("The model page pixmap was not generated synchronously.");
        return {};
    }
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    PagePainter::paintPageOnPainter(&painter, page, this, 0, width, height, QRect(0, 0, width, height));
    painter.end();
    return image.convertToFormat(QImage::Format_RGB888);
}

QImage RedbeamTakeoffRenderService::renderTile(const Okular::Page *page,
                                               int pageIndex,
                                               int pageWidth,
                                               int pageHeight,
                                               const QRect &tilePixels,
                                               QString *errorMessage)
{
    if (!m_document || !page || tilePixels.isEmpty()) return {};
    const Okular::NormalizedRect normalized(double(tilePixels.left()) / pageWidth,
                                            double(tilePixels.top()) / pageHeight,
                                            double(tilePixels.right() + 1) / pageWidth,
                                            double(tilePixels.bottom() + 1) / pageHeight);
    auto *request = new Okular::PixmapRequest(this, pageIndex, pageWidth, pageHeight, 1.0, 0, Okular::PixmapRequest::ModelInput);
    request->setTile(true);
    request->setNormalizedRect(normalized);
    m_document->requestPixmaps({request}, Okular::Document::NoOption);
    if (!page->hasPixmap(this, pageWidth, pageHeight, normalized)) {
        if (errorMessage) *errorMessage = QStringLiteral("The model boundary tile was not generated synchronously.");
        return {};
    }
    QImage image(tilePixels.width(), tilePixels.height(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    PagePainter::paintCroppedPageOnPainter(&painter,
                                           page,
                                           this,
                                           0,
                                           pageWidth,
                                           pageHeight,
                                           QRect(0, 0, image.width(), image.height()),
                                           normalized,
                                           nullptr);
    painter.end();
    return image.convertToFormat(QImage::Format_RGB888);
}

QJsonObject RedbeamTakeoffRenderService::pageMetadata(const Okular::Page *page,
                                                      int pageIndex,
                                                      int semanticWidth,
                                                      int semanticHeight,
                                                      int boundaryWidth,
                                                      int boundaryHeight,
                                                      const RedbeamTakeoffRenderProfile &profile) const
{
    QJsonArray words;
    QString text;
    bool nativeText = false;
    if (page && page->hasTextPage()) {
        nativeText = true;
        text = page->text();
        const Okular::TextEntity::List values = page->words(nullptr, Okular::TextPage::AnyPixelTextAreaInclusionBehaviour);
        for (const Okular::TextEntity &word : values) {
            words.append(QJsonObject{{QStringLiteral("text"), word.text()}, {QStringLiteral("bounds"), rectObject(word.area())}});
        }
    }
    return {{QStringLiteral("schemaVersion"), 2},
            {QStringLiteral("pageNumber"), pageIndex + 1},
            {QStringLiteral("pageWidthPdfPoints"), page ? page->width() : 0.0},
            {QStringLiteral("pageHeightPdfPoints"), page ? page->height() : 0.0},
            {QStringLiteral("rotation"), page ? page->rotation() * 90 : 0},
            {QStringLiteral("semanticWidth"), semanticWidth},
            {QStringLiteral("semanticHeight"), semanticHeight},
            {QStringLiteral("boundaryWidth"), boundaryWidth},
            {QStringLiteral("boundaryHeight"), boundaryHeight},
            {QStringLiteral("nativeTextAvailable"), nativeText},
            {QStringLiteral("text"), text},
            {QStringLiteral("words"), words},
            {QStringLiteral("vectorPrimitivesAvailable"), false},
            {QStringLiteral("vectorPrimitives"), QJsonArray()},
            {QStringLiteral("coordinateConvention"), QStringLiteral("normalized top-left display space; PDF points round-trip through page dimensions and rotation")},
            {QStringLiteral("renderProfile"), profile.toJson()}};
}

bool RedbeamTakeoffRenderService::renderPage(int zeroBasedPageIndex,
                                             const QString &documentSha256,
                                             const QString &cacheRoot,
                                             const RedbeamTakeoffRenderProfile &profile,
                                             RedbeamTakeoffRenderArtifact *artifact,
                                             QString *errorMessage,
                                             int timeBudgetMs,
                                             bool *completed)
{
    if (errorMessage) errorMessage->clear();
    if (completed) *completed = true;
    QElapsedTimer sliceTimer;
    sliceTimer.start();
    if (!artifact || !m_document || documentSha256.trimmed().isEmpty()) {
        if (errorMessage) *errorMessage = QStringLiteral("A document, document hash, and output artifact are required.");
        return false;
    }
    if (isProtectedSharePointPath(cacheRoot)) {
        if (errorMessage) *errorMessage = QStringLiteral("Model render caches may never be created in SharePoint.");
        return false;
    }
    const Okular::Page *page = m_document->page(zeroBasedPageIndex);
    if (!page) {
        if (errorMessage) *errorMessage = QStringLiteral("The requested page does not exist.");
        return false;
    }
    if (!page->hasTextPage()) m_document->requestTextPage(static_cast<uint>(zeroBasedPageIndex));
    const int semanticWidth = std::max(1, qRound(page->width() * profile.semanticDpi / 72.0));
    const int semanticHeight = std::max(1, qRound(page->height() * profile.semanticDpi / 72.0));
    const int boundaryWidth = std::max(1, qRound(page->width() * profile.boundaryDpi / 72.0));
    const int boundaryHeight = std::max(1, qRound(page->height() * profile.boundaryDpi / 72.0));
    const QString key = cacheKey(documentSha256, zeroBasedPageIndex, profile);
    const QString pageDirectory = canonical(cacheRoot) + QStringLiteral("/%1/page-%2").arg(key, QString::number(zeroBasedPageIndex + 1).rightJustified(4, QLatin1Char('0')));
    const QString tileDirectory = pageDirectory + QStringLiteral("/tiles");
    if (!QDir().mkpath(tileDirectory)) {
        if (errorMessage) *errorMessage = QStringLiteral("Could not create local model render cache directory.");
        return false;
    }

    const QString semanticPath = pageDirectory + QStringLiteral("/semantic.png");
    const QString metadataPath = pageDirectory + QStringLiteral("/metadata.json");
    if (!QFileInfo::exists(semanticPath)) {
        const QImage semantic = renderFullPage(page, zeroBasedPageIndex, semanticWidth, semanticHeight, errorMessage);
        if (semantic.isNull() || !saveImageAtomically(semantic, semanticPath, errorMessage)) return false;
    }

    QStringList tilePaths;
    const int stride = std::max(1, profile.tileSizePixels - profile.tileOverlapPixels);
    for (int top = 0, row = 0; top < boundaryHeight; top += stride, ++row) {
        const int tileHeight = std::min(profile.tileSizePixels, boundaryHeight - top);
        for (int left = 0, column = 0; left < boundaryWidth; left += stride, ++column) {
            const int tileWidth = std::min(profile.tileSizePixels, boundaryWidth - left);
            const QString tilePath = tileDirectory + QStringLiteral("/tile-%1-%2.png").arg(row, 4, 10, QLatin1Char('0')).arg(column, 4, 10, QLatin1Char('0'));
            if (!QFileInfo::exists(tilePath)) {
                // A whole E-size page is minutes of tiles; rendering it in one
                // synchronous call starved the UI, the automation bridge, and
                // its own cancellation (Round 3 defect #05). Honor the caller's
                // slice budget and let it re-enter: the exists() check above
                // makes the walk resumable.
                if (timeBudgetMs >= 0 && sliceTimer.elapsed() >= timeBudgetMs) {
                    if (completed) *completed = false;
                    return true;
                }
                const QImage tile = renderTile(page, zeroBasedPageIndex, boundaryWidth, boundaryHeight, QRect(left, top, tileWidth, tileHeight), errorMessage);
                if (tile.isNull() || !saveImageAtomically(tile, tilePath, errorMessage)) return false;
            }
            tilePaths.append(tilePath);
        }
    }

    const QJsonObject metadata = pageMetadata(page, zeroBasedPageIndex, semanticWidth, semanticHeight, boundaryWidth, boundaryHeight, profile);
    QSaveFile metadataFile(metadataPath);
    if (!metadataFile.open(QIODevice::WriteOnly | QIODevice::Text)
        || metadataFile.write(QJsonDocument(metadata).toJson(QJsonDocument::Indented)) < 0 || !metadataFile.commit()) {
        if (errorMessage) *errorMessage = QStringLiteral("Could not write model render metadata.");
        return false;
    }

    artifact->pageNumber = zeroBasedPageIndex + 1;
    artifact->cacheKey = key;
    artifact->semanticImagePath = semanticPath;
    artifact->metadataPath = metadataPath;
    artifact->boundaryTilePaths = tilePaths;
    artifact->semanticWidth = semanticWidth;
    artifact->semanticHeight = semanticHeight;
    artifact->boundaryWidth = boundaryWidth;
    artifact->boundaryHeight = boundaryHeight;
    artifact->coordinateTransform = {{QStringLiteral("pdfPointsToSemanticPixels"), QJsonArray{double(semanticWidth) / page->width(), double(semanticHeight) / page->height()}},
                                     {QStringLiteral("pdfPointsToBoundaryPixels"), QJsonArray{double(boundaryWidth) / page->width(), double(boundaryHeight) / page->height()}},
                                     {QStringLiteral("rotation"), page->rotation() * 90}};
    return true;
}
