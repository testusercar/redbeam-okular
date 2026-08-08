/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMVIEWERINTERFACE_H
#define REDBEAMVIEWERINTERFACE_H

#include <QtPlugin>
#include <QJsonObject>
#include <QString>
#include <QVariant>

class RedbeamProjectSession;
class QWidget;

enum class RedbeamWindowRole {
    Project,
    Context,
};

enum class RedbeamWorkspaceMode {
    Classic,
    Project,
    Context,
};

/**
 * Narrow integration seam between the REDBEAM shell and an Okular Part.
 *
 * The generic Okular ViewerInterface intentionally remains unchanged. Project
 * state is owned by the shell and shared with every viewer through this
 * REDBEAM-specific interface.
 */
class RedbeamViewerInterface
{
public:
    virtual ~RedbeamViewerInterface() = default;

    virtual void attachRedbeamProject(RedbeamProjectSession *session,
                                      const QString &documentId,
                                      const QString &windowId,
                                      RedbeamWindowRole role) = 0;
    virtual void detachRedbeamProject() = 0;
    virtual QString redbeamDocumentId() const = 0;
    virtual QString redbeamWindowId() const = 0;
    virtual RedbeamWindowRole redbeamWindowRole() const = 0;
    virtual QWidget *redbeamScopeWorkspaceWidget() const = 0;
    virtual void setRedbeamWorkspaceMode(RedbeamWorkspaceMode mode) = 0;
    virtual void setRedbeamActiveScope(const QString &scopeId) = 0;
    virtual QString createRedbeamScope(const QString &label, const QString &scopeType) = 0;
    virtual bool openRedbeamScopeEditor(const QString &scopeId) = 0;
    virtual void activateRedbeamTool(const QString &scopeId, const QString &toolId) = 0;
    virtual QJsonObject redbeamScopeCalculationStatus(const QString &scopeId) const = 0;
    virtual double redbeamCalibratedFeetPerPdfPoint(int pageIndex) const = 0;
    virtual double redbeamZoomPercent() const = 0;
    virtual void applyRedbeamApplicationSetting(const QString &settingId, const QVariant &value) = 0;
};

Q_DECLARE_INTERFACE(RedbeamViewerInterface, "com.maxxit.redbeam.ViewerInterface/1.0")

#endif
