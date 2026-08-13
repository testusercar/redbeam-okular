/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAM_SCOPE_PANEL_H
#define REDBEAM_SCOPE_PANEL_H

#include "okularpart_export.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QPointer>
#include <QStringList>
#include <QWidget>

class QTableWidget;
class QStackedWidget;
class PageView;
class PageViewAnnotator;
class QLineEdit;
class QComboBox;
class QLabel;
class QSlider;
class QToolButton;
class RedbeamProjectSession;

namespace Okular
{
class Annotation;
class Document;
}
class QPainterPath;

struct RedbeamScopeDefinition {
    QString id;
    QString label;
    QString type;
    QJsonObject parameters;
};

/// Material area of a boolean-composed path in PDF points squared, with
/// openings removed by nesting-depth classification. Shared with the
/// automation bridge's cross-document quantity aggregation.
double redbeamScopePathAreaPdfPointsSquared(const QPainterPath &path);

class OKULARPART_EXPORT RedbeamScopeStore : public QObject
{
    Q_OBJECT

public:
    explicit RedbeamScopeStore(QObject *parent = nullptr);

    QList<RedbeamScopeDefinition> scopes() const;
    QString documentPath() const;
    RedbeamProjectSession *projectSession() const;
    void attachProjectSession(RedbeamProjectSession *session);
    void setDocumentPath(const QString &documentPath);
    RedbeamScopeDefinition addScope(const QString &label, const QString &type);
    bool updateScope(const RedbeamScopeDefinition &scope);
    bool removeScope(const QString &scopeId);
    RedbeamScopeDefinition scopeById(const QString &scopeId) const;
    void setScopes(const QList<RedbeamScopeDefinition> &scopes);
    void importLegacySettingsScopesAfterEmbedded();
    static QJsonObject defaultParametersForType(const QString &type);

Q_SIGNALS:
    void scopesChanged();

private:
    void load();
    void save() const;
    QString settingsKey() const;
    QList<RedbeamScopeDefinition> loadLegacyScopes() const;
    void loadProjectScopes();
    static QString projectScopeType(const QString &type);

    QString m_documentPath;
    QList<RedbeamScopeDefinition> m_scopes;
    QPointer<RedbeamProjectSession> m_projectSession;
    bool m_loadingProject = false;
};

class OKULARPART_EXPORT RedbeamScopePanel : public QWidget
{
    Q_OBJECT

public:
    explicit RedbeamScopePanel(RedbeamScopeStore *store, Okular::Document *document, PageView *pageView, PageViewAnnotator *annotator, QWidget *parent = nullptr, bool detachedView = false);

    void beginDocumentContextHydration(const QString &documentPath, const QString &reason);
    void setDocumentPath(const QString &documentPath);
    QString activeScopeId() const;
    QJsonObject scopeCalculationStatus(const QString &scopeId) const;
    // Specification fields this scope's product type needs before it can calculate. Dimensional
    // defaults are deliberately blank -- guessing a panel size would produce confident, wrong
    // quantities -- so callers that create scopes should surface these immediately.
    QStringList missingRequiredSpecifications(const QString &scopeId) const;
    QString autosaveSuppressionReason() const;
    static bool isAreaTakeoffConversionCandidate(const Okular::Annotation *annotation);
    QString areaTakeoffConversionUnavailableReason(const Okular::Annotation *annotation) const;
    bool addAnnotationToActiveScopeAsAreaTakeoff(const Okular::Annotation *annotation, int pageNumber, QString *failureReason = nullptr);
    static bool isManagedAnnotationForPersistence(const Okular::Annotation *annotation);
    bool removeManagedAnnotation(int pageNumber, const QString &uniqueName);
    bool removeManagedAnnotations(const QList<QPair<int, QString>> &targets, int *removedCount = nullptr);
    bool prepareManagedAnnotationsForNativeSave();
    void restoreManagedAnnotationsFromPayload();
    bool isDocumentContextHydrated(const QString &documentPath, QString *reason = nullptr) const;
    bool hasCompletedDocumentContextRestore(const QString &documentPath, int generation) const;
    QString documentContextHydrationPath() const;
    int documentContextHydrationGeneration() const;
    int documentContextRestoreCompletedGeneration() const;
    void setPageCalibrationFeetPerPdfPoint(int pageNumber, double value, const QString &reason);
    void syncPageCalibrationFromRuntime(int pageNumber, const QString &reason);
    void setWorkspacePresentation(bool enabled);

Q_SIGNALS:
    void activeScopeChanged(const QString &scopeId);
    void documentContextHydrated(const QString &documentPath, int generation);

public Q_SLOTS:
    void setActiveScopeId(const QString &scopeId);
    void activateWorkspaceTool(const QString &scopeId, const QString &toolId);
    void refreshScopeViews();
    void exportTakeoffPackage();

public:
    /// Headless takeoff export (remediation plan WS7.1): runs the same
    /// completeness gate as the interactive export, then writes the report
    /// PDF and TSV to the given path without any dialog. Returns false with
    /// errorMessage on gate failure or write failure. Registering an artifact
    /// record and any user-facing Save As remain the caller's concern.
    bool generateTakeoffExport(const QString &pdfPath, QString *tsvPath = nullptr, QString *errorMessage = nullptr);

private Q_SLOTS:
    void addScope();
    void duplicateScope();
    void deleteScope();
    void popOut();
    void scopeLabelEdited();
    void scopeParameterEdited();
    void chooseScopeColor();
    void toggleMarkupSection(bool checked);
    void activateAreaTool();
    void activateCutoutTool();
    void activatePatternOriginTool();
    void activatePatternDirectionTool();
    void activateMarkupPolygonTool();
    void activateTextHighlightTool();
    void activateTextCalloutTool();
    void runLayout();
    void bakeLayout();

private:
    struct ScopeWidgets {
        QString id;
        QWidget *page = nullptr;
        QLineEdit *labelEdit = nullptr;
        QSlider *yieldSlider = nullptr;
        QLabel *patternStatusLabel = nullptr;
        QToolButton *layoutButton = nullptr;
        QToolButton *bakeButton = nullptr;
        QTableWidget *quantityTable = nullptr;
        QToolButton *markupToggle = nullptr;
        QWidget *markupSection = nullptr;
        QTableWidget *markupTable = nullptr;
    };

    QWidget *buildScopePage(const RedbeamScopeDefinition &scope);
    QWidget *buildEmptyScopePage() const;
    void rebuildToolBox();
    QString currentToolBoxScopeId() const;
    void refreshScopeWidgetSummaries();
    void updateActiveScopeHeader(const RedbeamScopeDefinition &scope);
    void updateNoActiveScopeHeader();
    void refreshQuantityTable(const RedbeamScopeDefinition &scope, QTableWidget *table);
    QString quantityClipboardText(const RedbeamScopeDefinition &scope) const;
    void refreshMarkupTable(const RedbeamScopeDefinition &scope, QTableWidget *table);
    RedbeamScopeDefinition scopeFromWidgets(const QString &scopeId) const;
    void activateScopeTool(const QString &scopeId, int tool);
    bool scopeHasPatternOrigin(const QString &scopeId) const;
    bool scopeHasPatternDirection(const QString &scopeId) const;
    QString patternStatusText(const QString &scopeId) const;
    void persistManagedAnnotations();
    void restoreManagedAnnotations();
    QString managedAnnotationsSettingsKey() const;
    void captureEmbeddedPayloadForDocumentContext(const QString &documentPath, int generation);
    bool payloadPersistenceBlocked(QString *reason) const;
    bool isDocumentCalibrationModelHydrated() const;
    void setDocumentCalibrationModel(const QJsonObject &pageCalibrations, const QString &source);
    QString documentCalibrationModelDiagnostic() const;
    bool runLayoutForScope(const QString &scopeId, bool activatePreview);
    void rerunActiveLayoutPreviews();
    void updateAreaChildBindingsAndCascadeDeletes(bool allowWhileSuspended = false);

    QPointer<RedbeamScopeStore> m_store;
    QPointer<Okular::Document> m_document;
    QPointer<PageView> m_pageView;
    QPointer<PageViewAnnotator> m_annotator;
    QLabel *m_activeScopeTitleLabel = nullptr;
    QLabel *m_activeScopeMetaLabel = nullptr;
    QLabel *m_activeScopeSwatch = nullptr;
    QStackedWidget *m_scopeStack = nullptr;
    QWidget *m_headerWidget = nullptr;
    QToolButton *m_popOutButton = nullptr;
    QList<ScopeWidgets> m_scopeWidgets;
    bool m_detachedView = false;
    bool m_workspacePresentation = false;
    bool m_refreshScheduled = false;
    bool m_skipNextToolBoxRebuild = false;
    bool m_initializingDocumentContext = false;
    bool m_restoringManagedAnnotations = false;
    bool m_runningLayoutPreviewRefresh = false;
    bool m_syncingEmbeddedPayload = false;
    bool m_refreshingScaleSensitiveAnnotations = false;
    bool m_suspendingManagedAnnotationRefresh = false;
    bool m_cascadingAreaChildren = false;
    bool m_documentContextHydrated = false;
    bool m_hasCapturedEmbeddedPayload = false;
    int m_documentContextHydrationGeneration = 0;
    int m_documentContextRestoreStartedGeneration = 0;
    int m_documentContextRestoreCompletedGeneration = 0;
    int m_capturedEmbeddedPayloadGeneration = 0;
    QString m_documentContextHydrationPath;
    QString m_documentContextRestoreCompletedPath;
    QJsonObject m_capturedEmbeddedPayload;
    QJsonObject m_capturedEmbeddedPageCalibrations;
    bool m_documentCalibrationModelHydrated = false;
    int m_documentCalibrationModelGeneration = 0;
    QString m_documentCalibrationModelPath;
    QJsonObject m_documentCalibrationPayload;
    QString m_activeScopeId;
    QString m_preferredScopeId;
    QHash<QString, QStringList> m_areaChildAnnotationNames;
    QHash<QString, QString> m_layoutFailureMessages;
    mutable QString m_lastPersistDiagnostic;
    mutable int m_lastKnownManagedAnnotationCount = 0;
    QWidget *m_detachedWindow = nullptr;
};

#endif
