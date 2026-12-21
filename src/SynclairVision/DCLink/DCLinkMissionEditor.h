#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QMap>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>
#include <QtQmlIntegration/QtQmlIntegration>

class QJsonObject;
class DCLinkMissionClient;
class DigiviewManager;

/// Local route drafts and revision-aware library editing, independent of aircraft plans.
class DCLinkMissionEditor final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by SVBackend")

    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString currentEntry READ currentEntry NOTIFY changed)
    Q_PROPERTY(QVariantMap mission READ mission NOTIFY changed)
    Q_PROPERTY(QString aircraftProfile READ aircraftProfile WRITE setAircraftProfile NOTIFY changed)
    Q_PROPERTY(QString navigationBackend READ navigationBackend WRITE setNavigationBackend NOTIFY changed)
    Q_PROPERTY(bool navigationBackendAvailable READ navigationBackendAvailable NOTIFY changed)
    Q_PROPERTY(QVariantList waypoints READ waypoints NOTIFY changed)
    Q_PROPERTY(QVariantList areas READ areas NOTIFY changed)
    Q_PROPERTY(QVariantList missionCommands READ missionCommands NOTIFY changed)
    Q_PROPERTY(QVariantMap missionCommandSettings READ missionCommandSettings NOTIFY changed)
    Q_PROPERTY(bool observationActionsAvailable READ observationActionsAvailable NOTIFY changed)
    Q_PROPERTY(bool detectionCatalogAvailable READ detectionCatalogAvailable NOTIFY changed)
    Q_PROPERTY(QVariantMap detectionCatalog READ detectionCatalog NOTIFY changed)
    Q_PROPERTY(bool behaviorsAvailable READ behaviorsAvailable NOTIFY changed)
    Q_PROPERTY(QVariantList behaviors READ behaviors NOTIFY changed)
    Q_PROPERTY(QString ruleResourceMessage READ ruleResourceMessage NOTIFY changed)
    Q_PROPERTY(QString activeDetectionModel READ activeDetectionModel NOTIFY changed)
    Q_PROPERTY(QString missionId READ missionId NOTIFY changed)
    Q_PROPERTY(quint32 revision READ revision NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(bool hasDraft READ hasDraft NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY changed)
    Q_PROPERTY(bool canSave READ canSave NOTIFY changed)
    Q_PROPERTY(bool canDelete READ canDelete NOTIFY changed)
    Q_PROPERTY(QString missionNameForDeletion READ missionNameForDeletion NOTIFY changed)
    Q_PROPERTY(bool fresh READ fresh NOTIFY changed)
    Q_PROPERTY(bool destinationMatches READ destinationMatches NOTIFY changed)
    Q_PROPERTY(bool conflict READ conflict NOTIFY changed)
    Q_PROPERTY(bool reviewRequired READ reviewRequired NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY changed)
    Q_PROPERTY(bool canAcknowledgeReview READ canAcknowledgeReview NOTIFY changed)
    Q_PROPERTY(QString reviewDescription READ reviewDescription NOTIFY changed)
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(QString draftSource READ draftSource NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString saveReason READ saveReason NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool executionSupported READ executionSupported NOTIFY changed)
    Q_PROPERTY(bool catalogReady READ catalogReady NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList launchEntries READ launchEntries NOTIFY catalogChanged)
    Q_PROPERTY(bool executionReviewRequired READ executionReviewRequired NOTIFY changed)
    Q_PROPERTY(int executionVehicleId READ executionVehicleId NOTIFY changed)
    Q_PROPERTY(QString startReason READ startReason NOTIFY changed)
    Q_PROPERTY(QString runId READ runId NOTIFY changed)
    Q_PROPERTY(QString runText READ runText NOTIFY changed)
    Q_PROPERTY(QString flightRunText READ flightRunText NOTIFY changed)
    Q_PROPERTY(QString ruleNotification READ ruleNotification NOTIFY changed)
    Q_PROPERTY(QString recentRuleNotification READ recentRuleNotification NOTIFY changed)
    Q_PROPERTY(QStringList activeAreaLabels READ activeAreaLabels NOTIFY changed)
    Q_PROPERTY(bool canCancelRun READ canCancelRun NOTIFY changed)
    Q_PROPERTY(bool canResumeRun READ canResumeRun NOTIFY changed)
    Q_PROPERTY(QVariantMap resumePreview READ resumePreview NOTIFY changed)
    Q_PROPERTY(bool runHistoryAvailable READ runHistoryAvailable NOTIFY changed)
    Q_PROPERTY(bool canLoadRunHistory READ canLoadRunHistory NOTIFY changed)
    Q_PROPERTY(QString runHistoryStatus READ runHistoryStatus NOTIFY changed)
    Q_PROPERTY(QVariantList runHistory READ runHistory NOTIFY changed)
    Q_PROPERTY(QVariantMap lastSighting READ lastSighting NOTIFY changed)
    Q_PROPERTY(int selectedWaypoint READ selectedWaypoint WRITE setSelectedWaypoint NOTIFY changed)

public:
    DCLinkMissionEditor(DCLinkMissionClient* client, DigiviewManager* digiview, QObject* parent = nullptr);

    QVariantList entries() const;
    QString currentEntry() const;
    QVariantMap mission() const;
    QString navigationBackend() const;
    QString aircraftProfile() const;
    bool navigationBackendAvailable() const;
    QVariantList waypoints() const;
    QVariantList areas() const;
    QVariantList missionCommands() const;
    QVariantMap missionCommandSettings() const;
    bool observationActionsAvailable() const;
    bool detectionCatalogAvailable() const;
    QVariantMap detectionCatalog() const;
    bool behaviorsAvailable() const;
    QVariantList behaviors() const;
    QString ruleResourceMessage() const { return _ruleResourceMessage; }
    QString activeDetectionModel() const;
    QString missionId() const;
    quint32 revision() const;
    bool dirty() const;

    bool hasDraft() const { return _drafts.contains(_draftId); }

    bool readOnly() const;
    bool busy() const;
    bool canEdit() const;
    bool canSave() const;
    bool canDelete() const;
    QString missionNameForDeletion() const;
    bool fresh() const;
    bool destinationMatches() const;

    bool conflict() const;

    bool reviewRequired() const { return !_pendingMutation.isEmpty(); }

    bool canRetry() const;
    bool canAcknowledgeReview() const;
    QString reviewDescription() const;
    QString source() const;
    QString draftSource() const;
    QString status() const;
    QString saveReason() const;

    QString error() const { return _error; }

    bool executionSupported() const;
    bool catalogReady() const;
    QVariantList launchEntries() const;
    bool executionReviewRequired() const;
    int executionVehicleId() const;
    QString startReason() const;
    QString runId() const;
    QString runText() const;
    QString flightRunText() const;
    QString ruleNotification() const;
    QString recentRuleNotification() const;
    QStringList activeAreaLabels() const;
    bool canCancelRun() const;
    bool canResumeRun() const;
    QVariantMap resumePreview() const;
    bool runHistoryAvailable() const;
    bool canLoadRunHistory() const;
    QString runHistoryStatus() const;
    QVariantList runHistory() const;
    QVariantMap lastSighting() const;

    int selectedWaypoint() const { return _selectedWaypoint; }

    void setSelectedWaypoint(int index);
    void setNavigationBackend(const QString& backend);
    void setAircraftProfile(const QString& profile);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void selectEntry(const QString& key);
    Q_INVOKABLE void newDraft();
    Q_INVOKABLE void duplicateDraft();
    Q_INVOKABLE void setName(const QString& name);
    Q_INVOKABLE void setAreaGpsMaxAge(int seconds);
    Q_INVOKABLE void setFinishAction(const QString& action);
    Q_INVOKABLE void addWaypoint(double latitude, double longitude);
    Q_INVOKABLE void updateWaypoint(int index, const QString& field, double value);
    Q_INVOKABLE void setWaypointCoordinate(int index, double latitude, double longitude);
    Q_INVOKABLE void moveWaypoint(int from, int to);
    Q_INVOKABLE void removeWaypoint(int index);
    Q_INVOKABLE void setRepeatSection(int index, const QString& first, const QString& last, int passes);
    Q_INVOKABLE void removeRepeatSection(int index);
    Q_INVOKABLE QString applyArea(const QString& id, const QString& name, const QVariantList& vertices,
                                  const QString& advisory, bool noFly = false);
    Q_INVOKABLE void removeArea(const QString& id);
    Q_INVOKABLE QString applyRule(const QString& id, const QVariantMap& trigger, const QVariantList& actions,
                                  const QVariantMap& condition, const QString& areaId);
    Q_INVOKABLE void removeRule(int index);
    Q_INVOKABLE void moveRule(int from, int to);
    Q_INVOKABLE void loadDetectionCatalog();
    Q_INVOKABLE void loadBehaviors();
    Q_INVOKABLE void loadBehavior(const QString& id, bool arrival);
    Q_INVOKABLE void saveBehavior(const QString& name, const QVariantList& actions);
    Q_INVOKABLE void deleteBehavior(const QString& id);
    Q_INVOKABLE QString missionDetectionReason(const QVariantMap& metadata, const QString& activeModel) const;
    Q_INVOKABLE void save();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void deleteMission(const QString& entry, quint32 savedRevision);
    Q_INVOKABLE void startMission(const QString& savedId, quint32 savedRevision, int vehicleId,
                                  const QString& session);
    Q_INVOKABLE void cancelRun(const QString& expectedRunId);
    Q_INVOKABLE void loadResumePreview(const QString& mode);
    Q_INVOKABLE void clearResumePreview();
    Q_INVOKABLE void resumeMission();
    Q_INVOKABLE void loadRunHistory();
    Q_INVOKABLE void retryChange();
    Q_INVOKABLE void acknowledgeReview();
    Q_INVOKABLE QVariantMap previewPlan(const QString& path, double defaultRadius);
    Q_INVOKABLE void acceptPlanImport();

signals:
    void changed();
    void catalogChanged();
    void routeLoaded();
    void behaviorLoaded(const QString& id, const QVariantList& actions);

private:
    QVariantMap _endpoint() const;
    QVariantMap _draft() const;
    QString _featureSaveReason(const QJsonObject& content) const;
    void _setMissionSetting(const QString& name, const QVariant& value);
    void _setDraft(const QVariantMap& draft);
    void _editMission(const QVariantMap& mission);
    void _createDraft(const QVariantMap& mission);
    bool _makeDraftRoom();
    bool _catalogContainsMission(const QString& id) const;
    void _clearMissingCopies(const QSet<QString>& savedIds);
    void _removeMissionCopies(const QString& id, const QVariantMap& endpoint);
    void _resetSelection();
    bool _persist();
    void _restore();
    bool _send(const QString& action, const QVariantMap& payload, const QString& purpose,
               const QString& requestId = {});
    void _mutate(const QString& action, const QVariantMap& payload);
    void _finished(const QString& id, const QString& action, const QVariantMap& result);
    void _listPage(const QString& cursor = {});
    void _invalidateCatalog();
    void _loadRecord(const QVariantMap& record);
    void _applyMutation(const QVariantMap& data);
    bool _supportsOperation(const QString& action) const;
    static bool _isBehaviorMutation(const QString& action);
    void _clearRuleResources();
    void _finishRuleResource(const QString& action, const QString& code, const QVariantMap& data,
                             const QString& requested);
    void _finishBehaviorMutation(const QString& action, const QString& code, const QVariantMap& data);
    bool _executionStatusFresh() const;
    bool _runFresh() const;
    bool _runLostOnRestart() const;
    void _pollRunStatus();
    void _receiveRunStatus(const QVariantMap& data);
    void _receiveRunHistory(const QVariantMap& result);
    void _executionFinished(const QString& action, const QString& code, const QVariantMap& data);
    void _receiveResumePreview(const QString& code, const QVariantMap& data);
    QVariantMap _resumePayload(const QString& mode) const;
    void _setRun(const QVariantMap& run);

    DCLinkMissionClient* const _client;
    DigiviewManager* const _digiview;
    const QString _processId;
    QString _draftId;
    QMap<QString, QVariantMap> _drafts;
    QVariantList _catalog;
    QVariantList _catalogPages;
    QStringList _listCursors;
    QVariantMap _catalogEndpoint;
    QVariantMap _pendingMutation;
    QVariantMap _importPreview;
    QString _verifiedSession;
    QVariantMap _verifiedEndpoint;
    QString _requestId;
    QString _requestedRecordId;
    QString _purpose;
    QString _error;
    QString _storageError;
    bool _conflict = false;
    bool _reviewedCatalog = false;
    bool _reviewedBehaviorCatalog = false;
    bool _allowBehaviorWait = false;
    QVariantMap _detectionCatalog;
    QVariantList _behaviors;
    QString _ruleResourceMessage;
    int _listRetries = 0;
    int _selectedWaypoint = -1;
    QTimer _runPoll;
    QElapsedTimer _runReportAge;
    QElapsedTimer _runRequestAge;
    QElapsedTimer _ruleNotificationAge;
    QString _runStatusRequest;
    QString _runHistoryRequest;
    QString _runHistoryFor;
    QVariantList _runHistory;
    int _runHistoryOmitted = 0;
    bool _runHistoryLoaded = false;
    bool _runHistoryFailed = false;
    QVariantMap _executionStatus;
    QVariantMap _runEndpoint;
    QString _runServiceSession;
    QVariantMap _run;
    QVariantMap _resumePreview;
    QString _resumeMode;
    QVariantMap _executionEndpoint;
    QString _executionServiceSession;
};
