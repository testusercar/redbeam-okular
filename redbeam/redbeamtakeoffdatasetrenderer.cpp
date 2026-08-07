/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>

#include <memory>

#include <poppler-qt6.h>

namespace
{
int fail(const QString &message)
{
    QFile stream;
    stream.open(stderr, QIODevice::WriteOnly | QIODevice::Text);
    stream.write(message.toUtf8() + '\n');
    return 1;
}
}

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("REDBEAM clean model-input renderer using the packaged Poppler backend"));
    parser.addHelpOption();
    const QCommandLineOption capabilities(QStringList{QStringLiteral("capabilities")}, QStringLiteral("Print renderer capabilities."));
    const QCommandLineOption pdf(QStringList{QStringLiteral("pdf")}, QStringLiteral("Local copied PDF path."), QStringLiteral("path"));
    const QCommandLineOption page(QStringList{QStringLiteral("page")}, QStringLiteral("One-based page number."), QStringLiteral("number"));
    const QCommandLineOption dpi(QStringList{QStringLiteral("dpi")}, QStringLiteral("Render DPI."), QStringLiteral("dpi"), QStringLiteral("300"));
    const QCommandLineOption output(QStringList{QStringLiteral("output")}, QStringLiteral("Output PNG path."), QStringLiteral("path"));
    const QCommandLineOption metadata(QStringList{QStringLiteral("metadata")}, QStringLiteral("Output metadata JSON path."), QStringLiteral("path"));
    parser.addOptions({capabilities, pdf, page, dpi, output, metadata});
    parser.process(application);

    if (parser.isSet(capabilities)) {
        const QJsonObject value{{QStringLiteral("schemaVersion"), 2},
                                {QStringLiteral("renderer"), QStringLiteral("Poppler::Qt6")},
                                {QStringLiteral("hideAnnotations"), true},
                                {QStringLiteral("networkAccess"), false},
                                {QStringLiteral("coordinateConvention"), QStringLiteral("top-left rendered display space")}};
        QFile stream;
        stream.open(stdout, QIODevice::WriteOnly | QIODevice::Text);
        stream.write(QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n');
        return 0;
    }

    bool pageOk = false;
    bool dpiOk = false;
    const int oneBasedPage = parser.value(page).toInt(&pageOk);
    const double renderDpi = parser.value(dpi).toDouble(&dpiOk);
    if (parser.value(pdf).isEmpty() || parser.value(output).isEmpty() || !pageOk || oneBasedPage < 1 || !dpiOk || renderDpi <= 0) {
        return fail(QStringLiteral("--pdf, --page, --dpi, and --output are required"));
    }

    std::unique_ptr<Poppler::Document> document(Poppler::Document::load(parser.value(pdf)));
    if (!document || document->isLocked()) return fail(QStringLiteral("Could not open the local copied PDF"));
    if (oneBasedPage > document->numPages()) return fail(QStringLiteral("The requested page does not exist"));
    document->setRenderHint(Poppler::Document::Antialiasing, true);
    document->setRenderHint(Poppler::Document::TextAntialiasing, true);
    document->setRenderHint(Poppler::Document::HideAnnotations, true);
    std::unique_ptr<Poppler::Page> pdfPage(document->page(oneBasedPage - 1));
    if (!pdfPage) return fail(QStringLiteral("Could not load the requested PDF page"));
    const QImage image = pdfPage->renderToImage(renderDpi, renderDpi);
    if (image.isNull()) return fail(QStringLiteral("Poppler returned an empty page render"));

    const QString outputPath = QFileInfo(parser.value(output)).absoluteFilePath();
    const QString temporaryPath = outputPath + QStringLiteral(".rendering");
    QFile::remove(temporaryPath);
    if (!image.save(temporaryPath, "PNG")) return fail(QStringLiteral("Could not save the temporary page render"));
    QFile::remove(outputPath);
    if (!QFile::rename(temporaryPath, outputPath)) return fail(QStringLiteral("Could not publish the page render"));

    if (!parser.value(metadata).isEmpty()) {
        const QSizeF points = pdfPage->pageSizeF();
        const QJsonObject value{{QStringLiteral("schemaVersion"), 2},
                                {QStringLiteral("pageNumber"), oneBasedPage},
                                {QStringLiteral("pageWidthPdfPoints"), points.width()},
                                {QStringLiteral("pageHeightPdfPoints"), points.height()},
                                {QStringLiteral("imageWidth"), image.width()},
                                {QStringLiteral("imageHeight"), image.height()},
                                {QStringLiteral("dpi"), renderDpi},
                                {QStringLiteral("hideAnnotations"), true},
                                {QStringLiteral("renderer"), QStringLiteral("Poppler::Qt6")}};
        const QString metadataPath = QFileInfo(parser.value(metadata)).absoluteFilePath();
        const QString temporaryMetadata = metadataPath + QStringLiteral(".writing");
        QFile file(temporaryMetadata);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)
            || file.write(QJsonDocument(value).toJson(QJsonDocument::Indented)) < 0) {
            return fail(QStringLiteral("Could not write render metadata"));
        }
        file.close();
        QFile::remove(metadataPath);
        if (!QFile::rename(temporaryMetadata, metadataPath)) return fail(QStringLiteral("Could not publish render metadata"));
    }
    return 0;
}
