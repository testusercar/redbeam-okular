/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamdiagnostics.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QSysInfo>
#include <QtGlobal>

namespace
{
QMutex s_logMutex;
QString s_logPath;
QtMessageHandler s_previousHandler = nullptr;

QString messageLevel(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg: return QStringLiteral("DEBUG");
    case QtInfoMsg: return QStringLiteral("INFO");
    case QtWarningMsg: return QStringLiteral("WARN");
    case QtCriticalMsg: return QStringLiteral("ERROR");
    case QtFatalMsg: return QStringLiteral("FATAL");
    }
    return QStringLiteral("UNKNOWN");
}

void appendLine(const QString &line)
{
    if (s_logPath.isEmpty()) return;
    QMutexLocker locker(&s_logMutex);
    QFile file(s_logPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        file.write(line.toUtf8());
        file.write("\n");
        file.flush();
    }
}

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    QString source;
    if (context.file && *context.file) {
        source = QStringLiteral(" %1:%2").arg(QString::fromUtf8(context.file)).arg(context.line);
    }
    appendLine(QStringLiteral("%1 [%2] [%3]%4 %5")
                   .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs),
                        messageLevel(type),
                        context.category ? QString::fromUtf8(context.category) : QStringLiteral("default"),
                        source,
                        message));
    if (s_previousHandler) s_previousHandler(type, context, message);
}

void rotateLogs(const QString &path)
{
    constexpr qint64 maximumBytes = 5 * 1024 * 1024;
    constexpr int retainedFiles = 5;
    if (QFileInfo(path).size() < maximumBytes) return;
    QFile::remove(path + QStringLiteral(".%1").arg(retainedFiles));
    for (int index = retainedFiles - 1; index >= 1; --index) {
        const QString source = index == 1 ? path : path + QStringLiteral(".%1").arg(index - 1);
        const QString destination = path + QStringLiteral(".%1").arg(index);
        if (QFileInfo::exists(source)) QFile::rename(source, destination);
    }
}
}

namespace RedbeamDiagnostics
{
QString logDirectoryPath()
{
    QString localDataRoot = qEnvironmentVariable("LOCALAPPDATA");
    if (localDataRoot.isEmpty()) {
        localDataRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    }
    return QDir(localDataRoot).filePath(QStringLiteral("REDBEAM/logs"));
}

QString logFilePath()
{
    return s_logPath.isEmpty() ? QDir(logDirectoryPath()).filePath(QStringLiteral("redbeam.log")) : s_logPath;
}

void initialize(const QStringList &arguments)
{
    const QString directory = logDirectoryPath();
    QDir().mkpath(directory);
    s_logPath = QDir(directory).filePath(QStringLiteral("redbeam.log"));
    rotateLogs(s_logPath);
    s_previousHandler = qInstallMessageHandler(messageHandler);
    writeEvent(QStringLiteral("startup"), QStringLiteral("REDBEAM process starting"));
    writeEvent(QStringLiteral("startup"), QStringLiteral("version=%1 qt=%2 pid=%3")
                                                .arg(QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion()))
                                                .arg(QCoreApplication::applicationPid()));
    writeEvent(QStringLiteral("startup"), QStringLiteral("os=%1 arch=%2 kernel=%3")
                                                .arg(QSysInfo::prettyProductName(),
                                                     QSysInfo::currentCpuArchitecture(),
                                                     QSysInfo::kernelVersion()));
    QStringList labeledArguments;
    labeledArguments.reserve(arguments.size());
    for (qsizetype index = 0; index < arguments.size(); ++index) {
        labeledArguments.append(QStringLiteral("[%1]=\"%2\"").arg(index).arg(arguments.at(index)));
    }
    writeEvent(QStringLiteral("startup"), QStringLiteral("argumentCount=%1 arguments=%2").arg(arguments.size()).arg(labeledArguments.join(QStringLiteral(" | "))));
    writeEvent(QStringLiteral("startup"), QStringLiteral("applicationDir=%1").arg(QCoreApplication::applicationDirPath()));
}

void writeEvent(const QString &category, const QString &message)
{
    appendLine(QStringLiteral("%1 [EVENT] [%2] %3")
                   .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), category, message));
}
}
