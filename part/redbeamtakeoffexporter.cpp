/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamtakeoffexporter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QTextStream>
#include <QUuid>

#include <KLocalizedString>

namespace RedbeamTakeoffExport
{
namespace
{
constexpr int PdfResolution = 96;
constexpr int PageMargin = 48;
constexpr int CellPaddingX = 6;
constexpr int CellPaddingY = 5;

QString tsvEscape(QString value)
{
    value.replace(QLatin1Char('\t'), QLatin1Char(' '));
    value.replace(QLatin1Char('\n'), QLatin1Char(' '));
    value.replace(QLatin1Char('\r'), QLatin1Char(' '));
    return value;
}

QString sidecarPathForPdf(const QString &pdfPath)
{
    QFileInfo info(pdfPath);
    const QString baseName = info.completeBaseName().isEmpty() ? QStringLiteral("redbeam-takeoff-export") : info.completeBaseName();
    return info.dir().filePath(baseName + QStringLiteral(".tsv"));
}

bool writeTsv(const Package &package, const QString &path, QString *errorMessage)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        if (errorMessage) {
            *errorMessage = file.errorString();
        }
        return false;
    }

    QTextStream stream(&file);
    stream << "Redbeam Takeoff Export\n";
    stream << "Source\t" << tsvEscape(package.sourceDocumentPath) << "\n";
    stream << "Generated\t" << tsvEscape(package.generatedAtText) << "\n\n";

    for (const ScopeTable &scope : package.scopes) {
        stream << tsvEscape(scope.title) << "\n";
        QStringList headers;
        headers.reserve(scope.columns.size());
        for (const TableColumn &column : scope.columns) {
            headers << tsvEscape(column.label);
        }
        stream << headers.join(QLatin1Char('\t')) << "\n";
        for (const TableRow &row : scope.rows) {
            QStringList cells;
            cells.reserve(row.cells.size());
            for (const QString &cell : row.cells) {
                cells << tsvEscape(cell);
            }
            stream << cells.join(QLatin1Char('\t')) << "\n";
        }
        if (!scope.notes.isEmpty()) {
            stream << "Notes\t" << tsvEscape(scope.notes.join(QStringLiteral(" | "))) << "\n";
        }
        stream << "\n";
    }

    if (!package.warnings.isEmpty()) {
        stream << "Warnings\n";
        for (const QString &warning : package.warnings) {
            stream << tsvEscape(warning) << "\n";
        }
    }

    if (stream.status() != QTextStream::Ok) {
        if (errorMessage) {
            *errorMessage = i18n("Could not write TSV sidecar.");
        }
        return false;
    }
    return true;
}

void drawWrappedText(QPainter *painter, const QRect &rect, const QString &text, int flags = Qt::AlignLeft | Qt::AlignVCenter)
{
    painter->drawText(rect.adjusted(CellPaddingX, CellPaddingY, -CellPaddingX, -CellPaddingY), flags | Qt::TextWordWrap, text);
}

class PdfTableWriter
{
public:
    explicit PdfTableWriter(QPdfWriter *writer)
        : m_writer(writer)
        , m_painter(writer)
    {
        m_painter.setRenderHint(QPainter::Antialiasing, true);
        m_pageRect = QRect(PageMargin, PageMargin, writer->width() - PageMargin * 2, writer->height() - PageMargin * 2);
        m_y = m_pageRect.top();
    }

    bool isActive() const { return m_painter.isActive(); }

    void titlePage(const Package &package)
    {
        QFont titleFont = m_painter.font();
        titleFont.setPointSize(18);
        titleFont.setBold(true);
        m_painter.setFont(titleFont);
        m_painter.drawText(QRect(m_pageRect.left(), m_y, m_pageRect.width(), 40), Qt::AlignLeft | Qt::AlignVCenter, i18n("Redbeam Takeoff Export"));
        m_y += 52;

        QFont bodyFont = m_painter.font();
        bodyFont.setPointSize(10);
        bodyFont.setBold(false);
        m_painter.setFont(bodyFont);
        drawLine(i18n("Source: %1", package.sourceDocumentPath));
        drawLine(i18n("Generated: %1", package.generatedAtText));
        drawLine(i18np("Scope: %1", "Scopes: %1", static_cast<int>(package.scopes.size())));
        drawLine(i18np("Relevant drawing page: %1", "Relevant drawing pages: %1", static_cast<int>(package.renderedPages.size())));
        m_y += 12;

        if (!package.warnings.isEmpty()) {
            QFont warningFont = bodyFont;
            warningFont.setBold(true);
            m_painter.setFont(warningFont);
            drawLine(i18n("Warnings / caveats"));
            m_painter.setFont(bodyFont);
            for (const QString &warning : package.warnings) {
                drawParagraph(QStringLiteral("• ") + warning);
            }
        }
    }

    void drawScope(const ScopeTable &scope)
    {
        ensureSpace(90);
        QFont headingFont = m_painter.font();
        headingFont.setPointSize(13);
        headingFont.setBold(true);
        m_painter.setFont(headingFont);
        m_painter.drawText(QRect(m_pageRect.left(), m_y, m_pageRect.width(), 30), Qt::AlignLeft | Qt::AlignVCenter, scope.title);
        m_y += 36;

        QFont tableFont = m_painter.font();
        tableFont.setPointSize(8);
        tableFont.setBold(false);
        m_painter.setFont(tableFont);
        drawTable(scope);

        if (!scope.notes.isEmpty()) {
            QFont noteFont = m_painter.font();
            noteFont.setPointSize(8);
            noteFont.setItalic(true);
            m_painter.setFont(noteFont);
            for (const QString &note : scope.notes) {
                drawParagraph(QStringLiteral("• ") + note);
            }
        }
        m_y += 12;
    }

    void drawRenderedPage(const RenderedPage &page)
    {
        if (page.image.isNull()) {
            return;
        }

        newPage();
        QFont headingFont = m_painter.font();
        headingFont.setPointSize(12);
        headingFont.setBold(true);
        m_painter.setFont(headingFont);
        const QString title = i18n("Relevant drawing page %1 (PDF page %2)", page.label, page.pageIndex + 1);
        m_painter.drawText(QRect(m_pageRect.left(), m_y, m_pageRect.width(), 24), Qt::AlignLeft | Qt::AlignVCenter, title);
        m_y += 26;

        if (!page.scopeTitles.isEmpty()) {
            QFont noteFont = m_painter.font();
            noteFont.setPointSize(8);
            noteFont.setBold(false);
            m_painter.setFont(noteFont);
            m_painter.drawText(QRect(m_pageRect.left(), m_y, m_pageRect.width(), 18), Qt::AlignLeft | Qt::AlignVCenter, i18n("Scopes: %1", page.scopeTitles.join(i18nc("list separator", ", "))));
            m_y += 22;
        }

        const QSize imageSize = page.image.size();
        if (imageSize.isEmpty()) {
            return;
        }
        const QRect available(m_pageRect.left(), m_y, m_pageRect.width(), m_pageRect.bottom() - m_y);
        QSize scaled = imageSize;
        scaled.scale(available.size(), Qt::KeepAspectRatio);
        const QRect target(available.left() + (available.width() - scaled.width()) / 2, available.top(), scaled.width(), scaled.height());
        m_painter.fillRect(target, Qt::white);
        m_painter.drawImage(target, page.image);
        m_painter.setPen(QColor(140, 140, 140));
        m_painter.drawRect(target);
        m_painter.setPen(Qt::black);
    }

private:
    void newPage()
    {
        m_writer->newPage();
        m_y = m_pageRect.top();
    }

    void ensureSpace(int height)
    {
        if (m_y + height > m_pageRect.bottom()) {
            newPage();
        }
    }

    void drawLine(const QString &text)
    {
        ensureSpace(20);
        m_painter.drawText(QRect(m_pageRect.left(), m_y, m_pageRect.width(), 20), Qt::AlignLeft | Qt::AlignVCenter, text);
        m_y += 20;
    }

    void drawParagraph(const QString &text)
    {
        const QFontMetrics metrics(m_painter.font());
        const QRect bounds = metrics.boundingRect(QRect(0, 0, m_pageRect.width(), 1000), Qt::TextWordWrap, text);
        const int height = qMax(20, bounds.height() + CellPaddingY * 2);
        ensureSpace(height);
        m_painter.drawText(QRect(m_pageRect.left(), m_y, m_pageRect.width(), height), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text);
        m_y += height;
    }

    QVector<int> columnWidths(const ScopeTable &scope) const
    {
        QVector<int> widths;
        const int columnCount = qMax(1, scope.columns.size());
        widths.resize(columnCount);
        const int pageColumnWidth = qMin(110, qMax(70, m_pageRect.width() / 7));
        widths[0] = pageColumnWidth;
        const int remaining = m_pageRect.width() - pageColumnWidth;
        const int otherWidth = columnCount > 1 ? remaining / (columnCount - 1) : remaining;
        for (int i = 1; i < columnCount; ++i) {
            widths[i] = otherWidth;
        }
        if (columnCount > 1) {
            widths[columnCount - 1] += remaining - otherWidth * (columnCount - 1);
        }
        return widths;
    }

    int rowHeight(const QStringList &cells, const QVector<int> &widths) const
    {
        const QFontMetrics metrics(m_painter.font());
        int height = 0;
        const int count = qMin(cells.size(), widths.size());
        for (int i = 0; i < count; ++i) {
            const QRect bounds = metrics.boundingRect(QRect(0, 0, qMax(20, widths.at(i) - CellPaddingX * 2), 1000), Qt::TextWordWrap, cells.at(i));
            height = qMax(height, bounds.height() + CellPaddingY * 2);
        }
        return qMax(24, height);
    }

    void drawTable(const ScopeTable &scope)
    {
        if (scope.columns.isEmpty()) {
            return;
        }
        const QVector<int> widths = columnWidths(scope);
        QStringList headers;
        for (const TableColumn &column : scope.columns) {
            headers << column.label;
        }

        const auto drawRow = [this, &widths](const QStringList &cells, bool header, bool total) {
            const int height = rowHeight(cells, widths);
            ensureSpace(height + 2);
            int x = m_pageRect.left();
            QFont font = m_painter.font();
            font.setBold(header || total);
            m_painter.setFont(font);
            for (int i = 0; i < widths.size(); ++i) {
                const QRect cellRect(x, m_y, widths.at(i), height);
                m_painter.fillRect(cellRect, header ? QColor(236, 239, 244) : (total ? QColor(245, 245, 245) : Qt::white));
                m_painter.setPen(QColor(140, 140, 140));
                m_painter.drawRect(cellRect);
                m_painter.setPen(Qt::black);
                drawWrappedText(&m_painter, cellRect, i < cells.size() ? cells.at(i) : QString(), i == 0 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
                x += widths.at(i);
            }
            m_y += height;
            font.setBold(false);
            m_painter.setFont(font);
        };

        drawRow(headers, true, false);
        for (const TableRow &row : scope.rows) {
            drawRow(row.cells, false, row.total);
        }
    }

    QPdfWriter *m_writer = nullptr;
    QPainter m_painter;
    QRect m_pageRect;
    int m_y = 0;
};

bool writePdf(const Package &package, const QString &pdfPath, QString *errorMessage)
{
    QPdfWriter writer(pdfPath);
    writer.setResolution(PdfResolution);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setTitle(i18n("Redbeam Takeoff Export"));
    writer.setCreator(QStringLiteral("Redbeam"));

    PdfTableWriter tableWriter(&writer);
    if (!tableWriter.isActive()) {
        if (errorMessage) {
            *errorMessage = i18n("Could not create PDF export file.");
        }
        return false;
    }

    tableWriter.titlePage(package);
    for (const ScopeTable &scope : package.scopes) {
        tableWriter.drawScope(scope);
    }
    for (const RenderedPage &page : package.renderedPages) {
        tableWriter.drawRenderedPage(page);
    }
    return true;
}

bool publishStagedPair(const QString &stagedPdf,
                       const QString &pdfPath,
                       const QString &stagedTsv,
                       const QString &tsvPath,
                       const QString &token,
                       QString *errorMessage)
{
    const QString pdfBackup = pdfPath + QStringLiteral(".redbeam-backup-") + token;
    const QString tsvBackup = tsvPath + QStringLiteral(".redbeam-backup-") + token;
    const bool hadPdf = QFileInfo::exists(pdfPath);
    const bool hadTsv = QFileInfo::exists(tsvPath);
    const auto fail = [errorMessage](const QString &message) {
        if (errorMessage) *errorMessage = message;
        return false;
    };
    if (hadPdf && !QFile::rename(pdfPath, pdfBackup)) {
        return fail(i18n("Could not stage the existing PDF for atomic replacement."));
    }
    if (hadTsv && !QFile::rename(tsvPath, tsvBackup)) {
        if (hadPdf) QFile::rename(pdfBackup, pdfPath);
        return fail(i18n("Could not stage the existing TSV for atomic replacement."));
    }
    if (!QFile::rename(stagedPdf, pdfPath)) {
        if (hadPdf) QFile::rename(pdfBackup, pdfPath);
        if (hadTsv) QFile::rename(tsvBackup, tsvPath);
        return fail(i18n("Could not atomically place the exported PDF."));
    }
    if (!QFile::rename(stagedTsv, tsvPath)) {
        QFile::remove(pdfPath);
        if (hadPdf) QFile::rename(pdfBackup, pdfPath);
        if (hadTsv) QFile::rename(tsvBackup, tsvPath);
        return fail(i18n("Could not atomically place the TSV sidecar; the previous output was restored."));
    }
    if (hadPdf) QFile::remove(pdfBackup);
    if (hadTsv) QFile::remove(tsvBackup);
    return true;
}

} // namespace

WriteResult writePackage(const Package &package, const QString &pdfPath)
{
    WriteResult result;
    result.pdfPath = pdfPath;
    result.tsvPath = sidecarPathForPdf(pdfPath);

    const QFileInfo destination(pdfPath);
    if (!destination.dir().exists()) {
        result.errorMessage = i18n("The selected export folder does not exist.");
        return result;
    }
    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString stagedPdf = destination.dir().filePath(QStringLiteral(".%1.redbeam-stage-%2.pdf").arg(destination.completeBaseName(), token));
    const QString stagedTsv = destination.dir().filePath(QStringLiteral(".%1.redbeam-stage-%2.tsv").arg(destination.completeBaseName(), token));

    QString error;
    if (!writePdf(package, stagedPdf, &error)) {
        QFile::remove(stagedPdf);
        result.errorMessage = error;
        return result;
    }
    if (!writeTsv(package, stagedTsv, &error)) {
        QFile::remove(stagedPdf);
        QFile::remove(stagedTsv);
        result.errorMessage = error;
        return result;
    }
    if (!publishStagedPair(stagedPdf, result.pdfPath, stagedTsv, result.tsvPath, token, &error)) {
        QFile::remove(stagedPdf);
        QFile::remove(stagedTsv);
        result.errorMessage = error;
        return result;
    }

    result.ok = true;
    return result;
}

} // namespace RedbeamTakeoffExport
