// SPDX-FileCopyrightText: 2026 Redbeam contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QString>
#include <QStringList>

namespace Redbeam
{

// The path fingerprint preserves compatibility with the first Redbeam
// persistence format. The content fingerprint is stable when a document is
// moved or renamed and is used as a recovery key for local backups.
QString documentPathFingerprint(const QString &documentPath);
QString documentContentFingerprint(const QString &documentPath);
QStringList documentPersistenceFingerprints(const QString &documentPath);

}
