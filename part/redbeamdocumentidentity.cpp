// SPDX-FileCopyrightText: 2026 Redbeam contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "redbeamdocumentidentity.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QtGlobal>

namespace
{

constexpr qint64 FingerprintSampleSize = 64 * 1024;

QString normalizedDocumentPath(const QString &documentPath)
{
    if (documentPath.isEmpty()) {
        return QString();
    }
    return QFileInfo(documentPath).absoluteFilePath().replace(QLatin1Char('\\'), QLatin1Char('/')).toLower();
}

}

QString Redbeam::documentPathFingerprint(const QString &documentPath)
{
    const QString normalizedPath = normalizedDocumentPath(documentPath);
    if (normalizedPath.isEmpty()) {
        return QString();
    }
    return QString::fromLatin1(QCryptographicHash::hash(normalizedPath.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString Redbeam::documentContentFingerprint(const QString &documentPath)
{
    QFile file(documentPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    const qint64 size = file.size();
    hash.addData(QByteArray::number(size));
    hash.addData(QByteArrayLiteral(":"));
    hash.addData(file.read(FingerprintSampleSize));
    if (size > FingerprintSampleSize) {
        const qint64 trailingOffset = qMax<qint64>(FingerprintSampleSize, size - FingerprintSampleSize);
        if (file.seek(trailingOffset)) {
            hash.addData(file.read(FingerprintSampleSize));
        }
    }
    return QString::fromLatin1(hash.result().toHex());
}

QStringList Redbeam::documentPersistenceFingerprints(const QString &documentPath)
{
    QStringList fingerprints;
    const QString pathFingerprint = documentPathFingerprint(documentPath);
    if (!pathFingerprint.isEmpty()) {
        fingerprints.append(QStringLiteral("path-") + pathFingerprint);
    }
    const QString contentFingerprint = documentContentFingerprint(documentPath);
    if (!contentFingerprint.isEmpty()) {
        fingerprints.append(QStringLiteral("content-") + contentFingerprint);
    }
    return fingerprints;
}
