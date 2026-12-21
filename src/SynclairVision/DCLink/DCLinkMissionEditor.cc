#include "DCLinkMissionEditor.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QUuid>

#include <algorithm>
#include <cmath>

#include "DCLinkMissionClient.h"
#include "DCLinkMissionJson.h"
#include "DigiviewManager.h"

namespace {
QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool validId(const QString& id)
{
    const QUuid uuid(id);
    return uuid.version() == QUuid::Random && uuid.variant() == QUuid::DCE && uuid.toString(QUuid::WithoutBraces) == id;
}

bool validMetadata(const QVariantMap& metadata)
{
    const QJsonValue revision = QJsonObject::fromVariantMap(metadata).value(QStringLiteral("revision"));
    const double number = revision.toDouble();
    return validId(metadata.value(QStringLiteral("mission_id")).toString()) && revision.isDouble() &&
           std::isfinite(number) && number >= 1 && number <= 4294967295.0 && std::floor(number) == number;
}

QString draftsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
           QStringLiteral("/dclink-mission-drafts.json");
}

QString endpointText(const QVariantMap& endpoint)
{
    if (endpoint.isEmpty()) {
        return DCLinkMissionEditor::tr("Local draft · no destination");
    }
    return QStringLiteral("%1:%2 · %3/%4")
        .arg(endpoint.value(QStringLiteral("host")).toString())
        .arg(endpoint.value(QStringLiteral("port")).toInt())
        .arg(endpoint.value(QStringLiteral("peer_system_id")).toInt())
        .arg(endpoint.value(QStringLiteral("peer_component_id")).toInt());
}

QVariantMap emptyMission(const QString& name)
{
    return {{QStringLiteral("schema_version"), DCLinkMissionJson::SCHEMA_VERSION},
            {QStringLiteral("name"), name},
            {QStringLiteral("altitude_reference"), QStringLiteral("relative_home")},
            {QStringLiteral("waypoints"), QVariantList{}},
            {QStringLiteral("rules"), QVariantList{}},
            {QStringLiteral("areas"), QVariantList{}}};
}

bool hasLocalEdits(const QVariantMap& draft)
{
    return draft.value(QStringLiteral("mission_id")).toString().isEmpty() ||
           draft.value(QStringLiteral("mission")) != draft.value(QStringLiteral("base"));
}
}  // namespace

DCLinkMissionEditor::DCLinkMissionEditor(DCLinkMissionClient* client, DigiviewManager* digiview, QObject* parent)
    : QObject(parent), _client(client), _digiview(digiview), _processId(newId())
{
    _restore();
    connect(_client, &DCLinkMissionClient::finished, this, &DCLinkMissionEditor::_finished);
    connect(_client, &DCLinkMissionClient::stateChanged, this, [this]() {
        if (!_client->available() || _verifiedEndpoint != _endpoint() ||
            _verifiedSession != _client->serviceSession()) {
            _verifiedSession.clear();
            _invalidateCatalog();
            _clearRuleResources();
        }
        emit changed();
    });
    connect(&_runPoll, &QTimer::timeout, this, &DCLinkMissionEditor::_pollRunStatus);
    _runPoll.start(1000);
}

QVariantMap DCLinkMissionEditor::_endpoint() const
{
    return {{QStringLiteral("host"), _digiview->host()},
            {QStringLiteral("port"), _digiview->port()},
            {QStringLiteral("listen_port"), _digiview->listenPort()},
            {QStringLiteral("peer_system_id"), _client->peerSystemId()},
            {QStringLiteral("peer_component_id"), _client->peerComponentId()}};
}

QVariantMap DCLinkMissionEditor::_draft() const
{
    return _drafts.value(_draftId);
}

QVariantMap DCLinkMissionEditor::mission() const
{
    return _draft().value(QStringLiteral("mission")).toMap();
}

QString DCLinkMissionEditor::aircraftProfile() const
{
    const QVariantMap settings = mission().value(QStringLiteral("settings")).toMap();
    return settings.value(QStringLiteral("aircraft_profile"), QStringLiteral("auto")).toString();
}

QString DCLinkMissionEditor::navigationBackend() const
{
    const QVariantMap settings = mission().value(QStringLiteral("settings")).toMap();
    return settings.value(QStringLiteral("navigation_backend"), QStringLiteral("mavlink")).toString();
}

bool DCLinkMissionEditor::navigationBackendAvailable() const
{
    return fresh() && _client->capabilities().value(QStringLiteral("features")).toStringList()
                          .contains(QStringLiteral("mission_navigation_backend"));
}

QVariantList DCLinkMissionEditor::waypoints() const
{
    return mission().value(QStringLiteral("waypoints")).toList();
}

QVariantList DCLinkMissionEditor::areas() const
{
    return mission().value(QStringLiteral("areas")).toList();
}

QVariantList DCLinkMissionEditor::missionCommands() const
{
    const QJsonObject capabilities = fresh() ? QJsonObject::fromVariantMap(_client->capabilities()) : QJsonObject{};
    const QString profile = aircraftProfile();
    QVariantList commands;
    if (profile != QStringLiteral("ardupilot_plane")) {
        commands = DCLinkMissionJson::compatibleCommands(capabilities);
    }
    if (profile != QStringLiteral("px4_copter")) {
        const QJsonObject plane = DCLinkMissionJson::planeCommandCapabilities(
            capabilities, profile == QStringLiteral("ardupilot_plane"));
        const QVariantMap settings = DCLinkMissionJson::compatibleCommandSettings(plane);
        for (const QVariant& command : DCLinkMissionJson::compatibleCommands(plane)) {
            if (settings.contains(command.toMap().value(QStringLiteral("id")).toString())) {
                commands.append(command);
            }
        }
    }
    return commands;
}

QVariantMap DCLinkMissionEditor::missionCommandSettings() const
{
    const QJsonObject capabilities = fresh() ? QJsonObject::fromVariantMap(_client->capabilities()) : QJsonObject{};
    QVariantMap settings = DCLinkMissionJson::compatibleCommandSettings(capabilities);
    const QJsonObject plane = DCLinkMissionJson::planeCommandCapabilities(
        capabilities, aircraftProfile() == QStringLiteral("ardupilot_plane"));
    const QVariantMap planeSettings = DCLinkMissionJson::compatibleCommandSettings(plane);
    for (auto it = planeSettings.cbegin(); it != planeSettings.cend(); ++it) {
        settings.insert(it.key(), it.value());
    }
    return settings;
}

QString DCLinkMissionEditor::missionId() const
{
    return _draft().value(QStringLiteral("mission_id")).toString();
}

quint32 DCLinkMissionEditor::revision() const
{
    return _draft().value(QStringLiteral("revision")).toUInt();
}

QString DCLinkMissionEditor::currentEntry() const
{
    return QStringLiteral("d:") + _draftId;
}

bool DCLinkMissionEditor::dirty() const
{
    return hasDraft() && hasLocalEdits(_draft());
}

bool DCLinkMissionEditor::readOnly() const
{
    return _draft().value(QStringLiteral("read_only")).toBool();
}

bool DCLinkMissionEditor::busy() const
{
    return !_requestId.isEmpty() || (_client->busy() && !_client->readingRunDetails());
}

bool DCLinkMissionEditor::canEdit() const
{
    return !readOnly() && !busy() && !reviewRequired() && !mission().isEmpty();
}

bool DCLinkMissionEditor::fresh() const
{
    return _client->available() && !_verifiedSession.isEmpty() && _verifiedSession == _client->serviceSession() &&
           _verifiedEndpoint == _endpoint();
}

QString DCLinkMissionEditor::source() const
{
    return endpointText(_endpoint());
}

bool DCLinkMissionEditor::destinationMatches() const
{
    const QVariantMap bound = _draft().value(QStringLiteral("endpoint")).toMap();
    return bound.isEmpty() || bound == _endpoint();
}

QString DCLinkMissionEditor::draftSource() const
{
    return endpointText(_draft().value(QStringLiteral("endpoint")).toMap());
}

bool DCLinkMissionEditor::canSave() const
{
    return saveReason().isEmpty();
}

bool DCLinkMissionEditor::canDelete() const
{
    return hasDraft() && !busy() && !reviewRequired() && _storageError.isEmpty() &&
           (missionId().isEmpty() || (fresh() && _draft().value(QStringLiteral("endpoint")).toMap() == _endpoint() &&
                                      _supportsOperation(QStringLiteral("missions.delete"))));
}

QString DCLinkMissionEditor::missionNameForDeletion() const
{
    const QVariantMap document = missionId().isEmpty() ? mission() : _draft().value(QStringLiteral("base")).toMap();
    return document.value(QStringLiteral("name")).toString();
}

bool DCLinkMissionEditor::observationActionsAvailable() const
{
    return fresh() && _client->capabilities().value(QStringLiteral("features")).toStringList()
                          .contains(QStringLiteral("mission_observation_actions"));
}

QString DCLinkMissionEditor::_featureSaveReason(const QJsonObject& content) const
{
    const QJsonObject mission = content.value(QStringLiteral("mission")).toObject();
    const QJsonObject& document = mission.isEmpty() ? content : mission;
    const QStringList features = _client->capabilities().value(QStringLiteral("features")).toStringList();
    if (document.contains(QStringLiteral("settings")) &&
        !features.contains(QStringLiteral("mission_settings"))) {
        return tr("Update DCLink to save mission settings.");
    }
    if (document.value(QStringLiteral("settings")).toObject().contains(QStringLiteral("finish_action")) &&
        !features.contains(QStringLiteral("mission_finish_actions"))) {
        return tr("Update DCLink to save mission finish actions.");
    }
    if (document.value(QStringLiteral("settings")).toObject().contains(QStringLiteral("navigation_backend")) &&
        !features.contains(QStringLiteral("mission_navigation_backend"))) {
        return tr("Update DCLink to save the mission navigation backend.");
    }
    if (document.value(QStringLiteral("settings")).toObject().contains(QStringLiteral("aircraft_profile")) &&
        !features.contains(QStringLiteral("mission_aircraft_profile"))) {
        return tr("Update DCLink to save the mission aircraft setting.");
    }
    if (document.contains(QStringLiteral("repeat_sections")) &&
        !features.contains(QStringLiteral("mission_repeat_sections"))) {
        return tr("Update DCLink to save repeat sections.");
    }
    if (!features.contains(QStringLiteral("mission_extended_durations")) &&
        DCLinkMissionJson::requiresExtendedDurations(document)) {
        return tr("Update DCLink to save durations over 60 seconds or a repeat-weighted total over 300 seconds.");
    }
    const QJsonArray missionAreas = document.value(QStringLiteral("areas")).toArray();
    if (!features.contains(QStringLiteral("mission_no_fly_areas")) &&
        std::ranges::any_of(missionAreas, [](const QJsonValue& value) {
            return value.toObject().contains(QStringLiteral("no_fly"));
        })) {
        return tr("Update DCLink to save no-fly area settings.");
    }

    QJsonArray actions = document.value(QStringLiteral("actions")).toArray();
    for (const QJsonValue& rule : document.value(QStringLiteral("rules")).toArray()) {
        for (const QJsonValue& action : rule.toObject().value(QStringLiteral("actions")).toArray()) {
            actions.append(action);
        }
    }

    QSet<QString> compatibleIds;
    const QJsonObject capabilities = fresh() ? QJsonObject::fromVariantMap(_client->capabilities()) : QJsonObject{};
    const QJsonObject plane = DCLinkMissionJson::planeCommandCapabilities(capabilities);
    for (const QVariant& command : DCLinkMissionJson::compatibleCommands(capabilities) +
                                   DCLinkMissionJson::compatibleCommands(plane)) {
        compatibleIds.insert(command.toMap().value(QStringLiteral("id")).toString());
    }
    const bool observationSupported = observationActionsAvailable();
    const QVariantMap commandSettings = DCLinkMissionJson::compatibleCommandSettings(capabilities);
    const QVariantMap planeSettings = DCLinkMissionJson::compatibleCommandSettings(plane);
    const QString profile = document.value(QStringLiteral("settings")).toObject()
                                .value(QStringLiteral("aircraft_profile")).toString(QStringLiteral("auto"));
    QString commandProfile;
    for (const QJsonValue& action : actions) {
        const QJsonObject step = action.toObject();
        const QString type = step.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("command")) {
            const QString id = step.value(QStringLiteral("command_id")).toString();
            const bool isPlane = id.startsWith(QStringLiteral("plane/"));
            if (document.contains(QStringLiteral("rules"))) {
                const QString required = isPlane ? QStringLiteral("ardupilot_plane") : QStringLiteral("px4_copter");
                if ((profile != QStringLiteral("auto") && profile != required) ||
                    (!commandProfile.isEmpty() && commandProfile != required)) {
                    return tr("Use custom commands for one aircraft type that matches the mission aircraft.");
                }
                commandProfile = required;
            }
            if (!compatibleIds.contains(id)) {
                return tr("A rule command is unavailable on this DCLink. Edit the step or connect a compatible DCLink.");
            }
            if (DCLinkMissionJson::commandNeedsSettings(step) &&
                !(isPlane ? planeSettings : commandSettings).contains(id)) {
                return tr("Update DCLink to save this custom command, its settings, or its completion timeout.");
            }
        }
        if (DCLinkMissionJson::isObservationAction(type) && !observationSupported) {
            return tr("Update DCLink to save observation actions.");
        }
    }
    return {};
}

bool DCLinkMissionEditor::conflict() const
{
    if (_conflict) {
        return true;
    }
    if (missionId().isEmpty() || !_reviewedCatalog || !fresh() ||
        _draft().value(QStringLiteral("endpoint")).toMap() != _catalogEndpoint) {
        return false;
    }
    for (const QVariant& entry : _catalog) {
        const QVariantMap record = entry.toMap();
        if (record.value(QStringLiteral("mission_id")).toString() == missionId()) {
            return record.value(QStringLiteral("revision")).toUInt() > revision();
        }
    }
    return true;
}

QString DCLinkMissionEditor::saveReason() const
{
    if (!_storageError.isEmpty()) {
        return _storageError;
    }
    if (busy()) {
        return tr("Waiting for DCLink…");
    }
    if (reviewRequired()) {
        if (executionReviewRequired()) {
            return tr("Review the mission request in Fly View.");
        }
        return tr(
            "The previous change may have been saved. Refresh and review the library before making another change.");
    }
    if (readOnly()) {
        return tr("Unsupported mission features. This document is read only.");
    }
    if (!dirty()) {
        return tr("No unsaved changes.");
    }
    const QJsonObject content = QJsonObject::fromVariantMap(mission());
    const QString validation = DCLinkMissionJson::validateMission(content);
    if (!validation.isEmpty()) {
        return validation;
    }
    if (!fresh()) {
        return tr("Connect DigiView, then refresh the mission library.");
    }
    const auto rules = content.value(QStringLiteral("rules")).toArray();
    const auto features = _client->capabilities().value(QStringLiteral("features")).toStringList();
    if (!rules.isEmpty() && !features.contains(QStringLiteral("waypoint_rules"))) {
        return tr("This DCLink does not support waypoint rules.");
    }
    if (!content.value(QStringLiteral("areas")).toArray().isEmpty() &&
        !features.contains(QStringLiteral("mission_behavior_areas"))) {
        return tr("Update DCLink to save behavior areas.");
    }
    if (!features.contains(QStringLiteral("mission_detection_rules"))) {
        for (const QJsonValue& value : rules) {
            const QJsonObject rule = value.toObject();
            if (rule.contains(QStringLiteral("condition")) ||
                rule.value(QStringLiteral("trigger")).toObject().value(QStringLiteral("type")) ==
                    QStringLiteral("leg_progress")) {
                return tr("Update DCLink to save detection conditions or rules that run along a leg.");
            }
        }
    }
    if (!detectionCatalogAvailable()) {
        for (const QJsonValue& value : rules) {
            if (value.toObject().value(QStringLiteral("condition")).toObject().contains(QStringLiteral("model"))) {
                return tr("Update DCLink to save named camera classes.");
            }
        }
    }
    if (!destinationMatches()) {
        return tr("This draft belongs to another DCLink. Return to it, or make a copy for this destination.");
    }
    const QString featureReason = _featureSaveReason(content);
    if (!featureReason.isEmpty()) {
        return featureReason;
    }
    if (conflict()) {
        return tr("The saved mission changed. Reload it or make a copy to preserve your edits.");
    }
    const QString action =
        missionId().isEmpty() ? QStringLiteral("missions.create") : QStringLiteral("missions.update");
    if (!_client->capabilities().value(QStringLiteral("operations")).toStringList().contains(action)) {
        return tr("This DCLink does not support saving this mission.");
    }
    return {};
}

QString DCLinkMissionEditor::status() const
{
    if (!hasDraft()) {
        return tr("Choose a saved mission or select New.");
    }
    if (reviewRequired() && _pendingMutation.value(QStringLiteral("draft_id")).toString() == _draftId) {
        return tr("Change outcome unknown · review required");
    }
    if (readOnly()) {
        return tr("Read only");
    }
    if (conflict()) {
        return tr("Revision conflict · local changes kept");
    }
    if (missionId().isEmpty()) {
        return tr("Unsaved mission");
    }
    if (dirty()) {
        return tr("Unsaved changes");
    }
    return fresh() && destinationMatches() ? tr("Saved to shared library") : tr("Last saved copy");
}

QVariantList DCLinkMissionEditor::entries() const
{
    QVariantList result;
    QSet<QString> localMissions;
    QMap<QString, int> names;
    for (const QVariantMap& draft : _drafts) {
        ++names[draft.value(QStringLiteral("mission")).toMap().value(QStringLiteral("name")).toString()];
        const QString id = draft.value(QStringLiteral("mission_id")).toString();
        if (draft.value(QStringLiteral("endpoint")).toMap() == _endpoint() && !id.isEmpty()) {
            localMissions.insert(id);
        }
    }
    if (_catalogEndpoint == _endpoint()) {
        for (const QVariant& entry : _catalog) {
            const QVariantMap record = entry.toMap();
            if (!localMissions.contains(record.value(QStringLiteral("mission_id")).toString())) {
                ++names[record.value(QStringLiteral("name")).toString()];
            }
        }
    }
    for (auto it = _drafts.cbegin(); it != _drafts.cend(); ++it) {
        const QVariantMap draft = it.value();
        const QVariantMap content = draft.value(QStringLiteral("mission")).toMap();
        const QString id = draft.value(QStringLiteral("mission_id")).toString();
        QString label = content.value(QStringLiteral("name")).toString();
        if (names.value(label) > 1) {
            label += QStringLiteral(" · %1").arg((id.isEmpty() ? it.key() : id).left(8));
        }
        if (hasLocalEdits(draft)) {
            label += tr(" · unsaved");
        }
        const QVariantMap endpoint = draft.value(QStringLiteral("endpoint")).toMap();
        if (!endpoint.isEmpty() && endpoint != _endpoint()) {
            label += tr(" · other DCLink");
        }
        result.append(
            QVariantMap{{QStringLiteral("key"), QStringLiteral("d:") + it.key()}, {QStringLiteral("label"), label}});
    }
    if (_catalogEndpoint == _endpoint()) {
        for (const QVariant& entry : _catalog) {
            const QVariantMap record = entry.toMap();
            const QString id = record.value(QStringLiteral("mission_id")).toString();
            if (localMissions.contains(id)) {
                continue;
            }
            QString label = record.value(QStringLiteral("name")).toString();
            if (names.value(label) > 1) {
                label += QStringLiteral(" · %1").arg(id.left(8));
            }
            result.append(
                QVariantMap{{QStringLiteral("key"), QStringLiteral("s:") + id}, {QStringLiteral("label"), label}});
        }
    }
    return result;
}

void DCLinkMissionEditor::_setDraft(const QVariantMap& draft)
{
    _drafts.insert(_draftId, draft);
    _persist();
    emit changed();
}

void DCLinkMissionEditor::_editMission(const QVariantMap& content)
{
    QVariantMap draft = _draft();
    draft.insert(QStringLiteral("mission"), content);
    _setDraft(draft);
}

void DCLinkMissionEditor::_createDraft(const QVariantMap& content)
{
    if (!_makeDraftRoom()) {
        _error = tr("Save or discard an unsaved mission before creating another.");
        emit changed();
        return;
    }
    _draftId = newId();
    _selectedWaypoint = -1;
    _conflict = false;
    _error = _storageError;
    _setDraft({{QStringLiteral("mission"), content},
               {QStringLiteral("base"), QVariantMap{}},
               {QStringLiteral("mission_id"), QString()},
               {QStringLiteral("revision"), 0},
               {QStringLiteral("endpoint"), QVariantMap{}},
               {QStringLiteral("read_only"), false}});
}

bool DCLinkMissionEditor::_makeDraftRoom()
{
    if (_drafts.size() < 50) {
        return true;
    }
    for (auto it = _drafts.begin(); it != _drafts.end(); ++it) {
        if (it.key() != _draftId && !hasLocalEdits(it.value())) {
            _drafts.erase(it);
            return true;
        }
    }
    return false;
}

bool DCLinkMissionEditor::_catalogContainsMission(const QString& id) const
{
    return std::ranges::any_of(_catalog, [&](const QVariant& item) {
        return item.toMap().value(QStringLiteral("mission_id")).toString() == id;
    });
}

void DCLinkMissionEditor::newDraft()
{
    if (!busy() && !reviewRequired()) {
        _createDraft(emptyMission(tr("New mission")));
    }
}

void DCLinkMissionEditor::duplicateDraft()
{
    if (busy() || reviewRequired() || readOnly() || !hasDraft()) {
        return;
    }
    QVariantMap copy = mission();
    const auto name = tr("%1 copy").arg(copy.value(QStringLiteral("name")).toString()).toStdU32String();
    copy.insert(QStringLiteral("name"), QString::fromStdU32String(name.substr(0, 80)));
    _createDraft(copy);
}

void DCLinkMissionEditor::selectEntry(const QString& key)
{
    if (busy() || key == currentEntry()) {
        return;
    }
    if (key.startsWith(QStringLiteral("d:")) && _drafts.contains(key.mid(2))) {
        _draftId = key.mid(2);
        _conflict = false;
        _error = _storageError;
        _selectedWaypoint = -1;
        _persist();
        emit changed();
        emit routeLoaded();
        if (!dirty() && !reviewRequired() && conflict()) {
            reload();
        }
    } else if (key.startsWith(QStringLiteral("s:")) && fresh()) {
        _send(QStringLiteral("missions.get"), {{QStringLiteral("mission_id"), key.mid(2)}}, QStringLiteral("load"));
    }
}

void DCLinkMissionEditor::setName(const QString& name)
{
    if (canEdit()) {
        QVariantMap content = mission();
        content.insert(QStringLiteral("name"), name);
        _editMission(content);
    }
}

void DCLinkMissionEditor::setAreaGpsMaxAge(int seconds)
{
    if (seconds >= 0) {
        _setMissionSetting(QStringLiteral("area_gps_max_age_s"), seconds > 0 ? QVariant(seconds) : QVariant());
    }
}

void DCLinkMissionEditor::setFinishAction(const QString& action)
{
    if (DCLinkMissionJson::validFinishAction(action)) {
        _setMissionSetting(QStringLiteral("finish_action"),
                           action == QStringLiteral("hold") ? QVariant() : QVariant(action));
    }
}

void DCLinkMissionEditor::setAircraftProfile(const QString& profile)
{
    if (DCLinkMissionJson::validAircraftProfile(profile)) {
        _setMissionSetting(QStringLiteral("aircraft_profile"),
                           profile == QStringLiteral("auto") ? QVariant() : QVariant(profile));
    }
}

void DCLinkMissionEditor::setNavigationBackend(const QString& backend)
{
    if (navigationBackendAvailable() && DCLinkMissionJson::validNavigationBackend(backend)) {
        _setMissionSetting(QStringLiteral("navigation_backend"),
                           backend == QStringLiteral("mavlink") ? QVariant() : QVariant(backend));
    }
}

void DCLinkMissionEditor::_setMissionSetting(const QString& name, const QVariant& value)
{
    if (!canEdit()) {
        return;
    }
    const QVariantMap before = mission();
    QVariantMap content = before;
    QVariantMap settings = content.value(QStringLiteral("settings")).toMap();
    if (value.isValid()) {
        settings.insert(name, value);
    } else {
        settings.remove(name);
    }
    if (settings.isEmpty()) {
        content.remove(QStringLiteral("settings"));
    } else {
        content.insert(QStringLiteral("settings"), settings);
    }
    if (content != before) {
        _editMission(content);
    }
}

void DCLinkMissionEditor::setSelectedWaypoint(int index)
{
    _selectedWaypoint = index >= 0 && index < waypoints().size() ? index : -1;
    emit changed();
}

void DCLinkMissionEditor::setRepeatSection(int index, const QString& first, const QString& last, int passes)
{
    if (!canEdit() || !validId(first) || !validId(last) || first == last || passes < 2 || passes > 500) {
        return;
    }
    QVariantMap content = mission();
    QVariantList repeats = content.value(QStringLiteral("repeat_sections")).toList();
    if (index < 0 || index > repeats.size()) {
        return;
    }
    const QVariantMap section{{QStringLiteral("first_waypoint_id"), first},
                              {QStringLiteral("last_waypoint_id"), last},
                              {QStringLiteral("passes"), passes}};
    if (index == repeats.size()) {
        repeats.append(section);
    } else {
        repeats[index] = section;
    }
    content.insert(QStringLiteral("repeat_sections"), repeats);
    _editMission(content);
}

void DCLinkMissionEditor::removeRepeatSection(int index)
{
    if (!canEdit()) {
        return;
    }
    QVariantMap content = mission();
    QVariantList repeats = content.value(QStringLiteral("repeat_sections")).toList();
    if (index < 0 || index >= repeats.size()) {
        return;
    }
    repeats.removeAt(index);
    if (repeats.isEmpty()) {
        content.remove(QStringLiteral("repeat_sections"));
    } else {
        content.insert(QStringLiteral("repeat_sections"), repeats);
    }
    _editMission(content);
}

void DCLinkMissionEditor::addWaypoint(double latitude, double longitude)
{
    if (!canEdit() || !std::isfinite(latitude) || !std::isfinite(longitude) || std::abs(latitude) > 90 ||
        std::abs(longitude) > 180 || waypoints().size() >= 1000) {
        return;
    }
    QVariantList points = waypoints();
    const double altitude =
        points.isEmpty() ? 30.0 : points.last().toMap().value(QStringLiteral("altitude_m")).toDouble();
    points.append(QVariantMap{{QStringLiteral("id"), newId()},
                              {QStringLiteral("latitude_deg"), latitude},
                              {QStringLiteral("longitude_deg"), longitude},
                              {QStringLiteral("altitude_m"), altitude},
                              {QStringLiteral("acceptance_radius_m"), 30.0}});
    _selectedWaypoint = points.size() - 1;
    QVariantMap content = mission();
    content.insert(QStringLiteral("waypoints"), points);
    _editMission(content);
}

void DCLinkMissionEditor::updateWaypoint(int index, const QString& field, double value)
{
    if (!canEdit() || !std::isfinite(value) || index < 0 || index >= waypoints().size() ||
        !QStringList{QStringLiteral("latitude_deg"), QStringLiteral("longitude_deg"), QStringLiteral("altitude_m"),
                     QStringLiteral("acceptance_radius_m")}
             .contains(field) ||
        (field == QStringLiteral("latitude_deg") && std::abs(value) > 90) ||
        (field == QStringLiteral("longitude_deg") && std::abs(value) > 180) ||
        (field == QStringLiteral("acceptance_radius_m") && value <= 0)) {
        return;
    }
    QVariantList points = waypoints();
    QVariantMap point = points[index].toMap();
    point.insert(field, value);
    points[index] = point;
    QVariantMap content = mission();
    content.insert(QStringLiteral("waypoints"), points);
    _editMission(content);
}

void DCLinkMissionEditor::moveWaypoint(int from, int to)
{
    QVariantList points = waypoints();
    if (!canEdit() || from < 0 || to < 0 || from >= points.size() || to >= points.size()) {
        return;
    }
    points.move(from, to);
    _selectedWaypoint = to;
    QVariantMap content = mission();
    content.insert(QStringLiteral("waypoints"), points);
    _editMission(content);
}

void DCLinkMissionEditor::setWaypointCoordinate(int index, double latitude, double longitude)
{
    if (!canEdit() || index < 0 || index >= waypoints().size() || !std::isfinite(latitude) ||
        !std::isfinite(longitude) || std::abs(latitude) > 90 || std::abs(longitude) > 180) {
        return;
    }
    QVariantList points = waypoints();
    QVariantMap point = points[index].toMap();
    point.insert(QStringLiteral("latitude_deg"), latitude);
    point.insert(QStringLiteral("longitude_deg"), longitude);
    points[index] = point;
    QVariantMap content = mission();
    content.insert(QStringLiteral("waypoints"), points);
    _editMission(content);
}

void DCLinkMissionEditor::removeWaypoint(int index)
{
    QVariantList points = waypoints();
    if (!canEdit() || index < 0 || index >= points.size()) {
        return;
    }
    points.removeAt(index);
    _selectedWaypoint = std::min(index, int(points.size()) - 1);
    QVariantMap content = mission();
    content.insert(QStringLiteral("waypoints"), points);
    _editMission(content);
}

bool DCLinkMissionEditor::_send(const QString& action, const QVariantMap& payload, const QString& purpose,
                                const QString& requestId)
{
    if (busy()) {
        return false;
    }
    _requestId = requestId.isEmpty() ? newId() : requestId;
    _requestedRecordId = payload.value(QStringLiteral("mission_id"), payload.value(QStringLiteral("behavior_id")))
                             .toString();
    _purpose = purpose;
    _error.clear();
    const QString sent = _client->request(action, payload, _requestId);
    if (sent.isEmpty()) {
        _requestId.clear();
        _purpose.clear();
        _error = _client->error();
    }
    emit changed();
    return !sent.isEmpty();
}

void DCLinkMissionEditor::refresh()
{
    if (!busy()) {
        _verifiedSession.clear();
        _invalidateCatalog();
        _clearRuleResources();
        _listRetries = 0;
        _send(QStringLiteral("missions.capabilities"), {}, QStringLiteral("discover"));
    }
}

void DCLinkMissionEditor::_invalidateCatalog()
{
    if (_reviewedCatalog) {
        _reviewedCatalog = false;
        emit catalogChanged();
    }
}

void DCLinkMissionEditor::_listPage(const QString& cursor)
{
    QVariantMap payload{{QStringLiteral("limit"), 50}};
    if (!cursor.isEmpty()) {
        payload.insert(QStringLiteral("cursor"), cursor);
    }
    _send(QStringLiteral("missions.list"), payload, QStringLiteral("list"));
}

void DCLinkMissionEditor::_mutate(const QString& action, const QVariantMap& payload)
{
    const QString featureReason = _featureSaveReason(QJsonObject::fromVariantMap(payload));
    if (!featureReason.isEmpty()) {
        _error = featureReason;
        emit changed();
        return;
    }
    const QString id = newId();
    _pendingMutation = {
        {QStringLiteral("action"), action},        {QStringLiteral("payload"), payload},
        {QStringLiteral("request_id"), id},        {QStringLiteral("draft_id"), _draftId},
        {QStringLiteral("endpoint"), _endpoint()}, {QStringLiteral("session"), _client->serviceSession()},
        {QStringLiteral("process"), _processId}};
    const bool behavior = _isBehaviorMutation(action);
    QString purpose = QStringLiteral("mutation");
    if (executionReviewRequired()) {
        purpose = QStringLiteral("execution");
        _pendingMutation.remove(QStringLiteral("draft_id"));
    } else if (behavior) {
        purpose = QStringLiteral("behavior_mutation");
        _pendingMutation.remove(QStringLiteral("draft_id"));
        _reviewedBehaviorCatalog = false;
    } else {
        _invalidateCatalog();
    }
    if (!_persist()) {
        _pendingMutation.clear();
        emit changed();
        return;
    }
    if (!_send(action, payload, purpose, id)) {
        _pendingMutation.clear();
        _persist();
    }
}

QString DCLinkMissionEditor::applyArea(const QString& id, const QString& name, const QVariantList& vertices,
                                      const QString& advisory, bool noFly)
{
    if (!canEdit()) {
        return tr("This mission cannot be edited right now.");
    }
    QVariantList updated = areas();
    const auto entry = std::ranges::find_if(updated, [&id](const QVariant& area) {
        return area.toMap().value(QStringLiteral("id")).toString() == id;
    });
    if (!id.isEmpty() && entry == updated.end()) {
        return tr("This area has changed. Open it again to edit.");
    }
    if (id.isEmpty() && updated.size() >= DCLinkMissionJson::MAX_AREAS) {
        return tr("A mission can contain at most %1 areas.").arg(DCLinkMissionJson::MAX_AREAS);
    }
    QVariantMap area{{QStringLiteral("id"), id.isEmpty() ? newId() : id},
                     {QStringLiteral("name"), name},
                     {QStringLiteral("vertices"), vertices}};
    if (!advisory.isEmpty()) {
        area.insert(QStringLiteral("advisory"), advisory);
    }
    if (noFly || (entry != updated.end() && entry->toMap().contains(QStringLiteral("no_fly")))) {
        area.insert(QStringLiteral("no_fly"), noFly);
    }
    const QString error = DCLinkMissionJson::validateArea(QJsonObject::fromVariantMap(area));
    if (!error.isEmpty()) {
        return error;
    }
    if (id.isEmpty()) {
        updated.append(area);
    } else {
        *entry = area;
    }
    QVariantMap content = mission();
    content.insert(QStringLiteral("areas"), updated);
    _editMission(content);
    return {};
}

void DCLinkMissionEditor::removeArea(const QString& id)
{
    if (!canEdit() || id.isEmpty()) {
        return;
    }
    QVariantList updated = areas();
    const auto entry = std::ranges::find_if(updated, [&id](const QVariant& area) {
        return area.toMap().value(QStringLiteral("id")).toString() == id;
    });
    if (entry != updated.end()) {
        updated.erase(entry);
        QVariantMap content = mission();
        content.insert(QStringLiteral("areas"), updated);
        _editMission(content);
    }
}

QString DCLinkMissionEditor::applyRule(const QString& id, const QVariantMap& trigger, const QVariantList& actions,
                                      const QVariantMap& condition, const QString& areaId)
{
    if (!canEdit()) {
        return tr("This mission cannot be edited right now.");
    }
    QVariantMap content = mission();
    QVariantList rules = content.value(QStringLiteral("rules")).toList();
    qsizetype index = rules.size();
    if (id.isEmpty()) {
        if (rules.size() >= DCLinkMissionJson::MAX_RULES) {
            return tr("A mission can contain at most %1 rules.").arg(DCLinkMissionJson::MAX_RULES);
        }
    } else {
        for (qsizetype i = 0; i < rules.size(); ++i) {
            if (rules.at(i).toMap().value(QStringLiteral("id")).toString() == id) {
                index = i;
                break;
            }
        }
        if (index == rules.size()) {
            return tr("This rule has changed. Open it again to edit.");
        }
    }
    QVariantMap rule{{QStringLiteral("id"), id.isEmpty() ? newId() : id},
                     {QStringLiteral("trigger"), trigger},
                     {QStringLiteral("actions"), actions}};
    if (!condition.isEmpty()) {
        rule.insert(QStringLiteral("condition"), condition);
    }
    if (!areaId.isEmpty()) {
        rule.insert(QStringLiteral("area_id"), areaId);
    }
    const QString error = DCLinkMissionJson::validateRule(
        QJsonObject::fromVariantMap(rule), QJsonArray::fromVariantList(waypoints()),
        DCLinkMissionJson::areaIds(QJsonArray::fromVariantList(areas())));
    if (!error.isEmpty()) {
        return error;
    }
    if (id.isEmpty()) {
        rules.append(rule);
    } else {
        rules[index] = rule;
    }
    content.insert(QStringLiteral("rules"), rules);
    _editMission(content);
    return {};
}

void DCLinkMissionEditor::removeRule(int index)
{
    QVariantMap content = mission();
    QVariantList rules = content.value(QStringLiteral("rules")).toList();
    if (!canEdit() || index < 0 || index >= rules.size()) {
        return;
    }
    rules.removeAt(index);
    content.insert(QStringLiteral("rules"), rules);
    _editMission(content);
}

void DCLinkMissionEditor::moveRule(int from, int to)
{
    QVariantMap content = mission();
    QVariantList rules = content.value(QStringLiteral("rules")).toList();
    if (!canEdit() || from < 0 || to < 0 || from >= rules.size() || to >= rules.size() || from == to) {
        return;
    }
    rules.move(from, to);
    content.insert(QStringLiteral("rules"), rules);
    _editMission(content);
}

void DCLinkMissionEditor::save()
{
    if (!canSave()) {
        _error = saveReason();
        emit changed();
        return;
    }
    if (missionId().isEmpty()) {
        QVariantMap draft = _draft();
        draft.insert(QStringLiteral("endpoint"), _endpoint());
        _setDraft(draft);
        _mutate(QStringLiteral("missions.create"), {{QStringLiteral("mission"), mission()}});
    } else {
        // Refresh the restored draft's base before uploading; the service checks again at commit.
        _send(QStringLiteral("missions.get"), {{QStringLiteral("mission_id"), missionId()}},
              QStringLiteral("check_save"));
    }
}

void DCLinkMissionEditor::reload()
{
    if (!busy() && fresh() && !missionId().isEmpty() &&
        _draft().value(QStringLiteral("endpoint")).toMap() == _endpoint()) {
        _send(QStringLiteral("missions.get"), {{QStringLiteral("mission_id"), missionId()}}, QStringLiteral("reload"));
    }
}

void DCLinkMissionEditor::deleteMission(const QString& entry, quint32 savedRevision)
{
    if (!canDelete() || entry != currentEntry() || savedRevision != revision()) {
        return;
    }
    const QString id = missionId();
    if (id.isEmpty()) {
        _drafts.remove(_draftId);
        _resetSelection();
        _persist();
        emit changed();
        return;
    }
    _mutate(QStringLiteral("missions.delete"),
            {{QStringLiteral("mission_id"), id}, {QStringLiteral("expected_revision"), savedRevision}});
}

bool DCLinkMissionEditor::canRetry() const
{
    const auto payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
    return !busy() && fresh() && reviewRequired() && !executionReviewRequired() &&
           _pendingMutation.value(QStringLiteral("process")).toString() == _processId &&
           _pendingMutation.value(QStringLiteral("session")).toString() == _client->serviceSession() &&
           _pendingMutation.value(QStringLiteral("endpoint")).toMap() == _endpoint() &&
           _featureSaveReason(QJsonObject::fromVariantMap(payload)).isEmpty();
}

void DCLinkMissionEditor::retryChange()
{
    if (canRetry()) {
        const QString action = _pendingMutation.value(QStringLiteral("action")).toString();
        const QString purpose = _isBehaviorMutation(action) ? QStringLiteral("behavior_mutation")
                                                           : QStringLiteral("mutation");
        _send(action, _pendingMutation.value(QStringLiteral("payload")).toMap(), purpose,
              _pendingMutation.value(QStringLiteral("request_id")).toString());
    }
}

void DCLinkMissionEditor::acknowledgeReview()
{
    if (canAcknowledgeReview()) {
        if (executionReviewRequired() && _runLostOnRestart()) {
            _setRun({});
        }
        if (reviewRequired()) {
            if (_pendingMutation.value(QStringLiteral("action")).toString() == QStringLiteral("missions.delete")) {
                const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
                const QString id = payload.value(QStringLiteral("mission_id")).toString();
                if (!_catalogContainsMission(id)) {
                    _removeMissionCopies(id, _endpoint());
                }
            }
            _client->acknowledgeOutcome();
            _pendingMutation.clear();
            _persist();
        }
        emit changed();
    }
}

bool DCLinkMissionEditor::canAcknowledgeReview() const
{
    if (busy() || !fresh()) {
        return false;
    }
    if (!reviewRequired()) {
        return _runLostOnRestart();
    }
    const bool behavior = _isBehaviorMutation(_pendingMutation.value(QStringLiteral("action")).toString());
    const bool reviewed = behavior ? _reviewedBehaviorCatalog : _reviewedCatalog;
    return (executionReviewRequired() ? _executionStatusFresh() : reviewed) &&
           _pendingMutation.value(QStringLiteral("endpoint")).toMap() == _endpoint();
}

QString DCLinkMissionEditor::reviewDescription() const
{
    if (!reviewRequired()) {
        return _runLostOnRestart()
            ? tr("DCLink restarted and reports no active mission. Check the aircraft before continuing.")
            : QString();
    }
    if (executionReviewRequired()) {
        return tr("Mission command outcome unknown at %1. Check the aircraft and current run before continuing.")
            .arg(endpointText(_pendingMutation.value(QStringLiteral("endpoint")).toMap()));
    }
    if (_isBehaviorMutation(_pendingMutation.value(QStringLiteral("action")).toString())) {
        if (!_reviewedBehaviorCatalog) {
            return tr("Unconfirmed behavior change. Refresh the library to check whether it was saved.");
        }
        const QString action = _pendingMutation.value(QStringLiteral("action")).toString();
        const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
        const bool creating = action == QStringLiteral("missions.create_behavior");
        const bool exists = std::ranges::any_of(_behaviors, [&](const QVariant& item) {
            const QVariantMap behavior = item.toMap();
            return creating
                ? behavior.value(QStringLiteral("name")).toString().compare(
                      payload.value(QStringLiteral("name")).toString(), Qt::CaseInsensitive) == 0
                : behavior.value(QStringLiteral("behavior_id")) == payload.value(QStringLiteral("behavior_id"));
        });
        return exists ? tr("The behavior is in the refreshed library. Review the previous change before continuing.")
                      : tr("The behavior is absent from the refreshed library. Review the change before continuing.");
    }
    return tr("Unconfirmed change at %1. Refresh that library and inspect its saved missions before continuing.")
        .arg(endpointText(_pendingMutation.value(QStringLiteral("endpoint")).toMap()));
}

void DCLinkMissionEditor::_loadRecord(const QVariantMap& record)
{
    if (!validMetadata(record) || !QJsonObject::fromVariantMap(record).value(QStringLiteral("mission")).isObject()) {
        _error = tr("DCLink returned an invalid mission record. The current draft is preserved.");
        return;
    }
    const QVariantMap content = record.value(QStringLiteral("mission")).toMap();
    const QString validation = DCLinkMissionJson::validateMission(QJsonObject::fromVariantMap(content));
    const QString id = record.value(QStringLiteral("mission_id")).toString();
    QString target;
    for (auto it = _drafts.cbegin(); it != _drafts.cend(); ++it) {
        if (it.value().value(QStringLiteral("mission_id")).toString() == id &&
            it.value().value(QStringLiteral("endpoint")).toMap() == _endpoint()) {
            target = it.key();
            break;
        }
    }
    if (target.isEmpty() && !_makeDraftRoom()) {
        _error = tr("Save or discard an unsaved mission before opening another.");
        return;
    }
    _draftId = target.isEmpty() ? newId() : target;
    _conflict = false;
    _selectedWaypoint = -1;
    _setDraft({{QStringLiteral("mission"), content},
               {QStringLiteral("base"), content},
               {QStringLiteral("mission_id"), id},
               {QStringLiteral("revision"), record.value(QStringLiteral("revision"))},
               {QStringLiteral("endpoint"), _endpoint()},
               {QStringLiteral("read_only"), !validation.isEmpty()}});
    _error = validation;
    emit routeLoaded();
}

void DCLinkMissionEditor::_resetSelection()
{
    _draftId.clear();
    _selectedWaypoint = -1;
    _conflict = false;
    _error = _storageError;
}

void DCLinkMissionEditor::_removeMissionCopies(const QString& id, const QVariantMap& endpoint)
{
    if (_catalogEndpoint == endpoint && _catalog.removeIf([&](const QVariant& item) {
            return item.toMap().value(QStringLiteral("mission_id")).toString() == id;
        }) > 0) {
        emit catalogChanged();
    }
    for (auto it = _drafts.begin(); it != _drafts.end();) {
        if (it.value().value(QStringLiteral("mission_id")).toString() != id ||
            it.value().value(QStringLiteral("endpoint")).toMap() != endpoint) {
            ++it;
            continue;
        }
        if (it.key() == _draftId) {
            _resetSelection();
        }
        it = _drafts.erase(it);
    }
}

void DCLinkMissionEditor::_clearMissingCopies(const QSet<QString>& savedIds)
{
    bool removed = false;
    for (auto it = _drafts.begin(); it != _drafts.end();) {
        if (it.value().value(QStringLiteral("endpoint")).toMap() != _catalogEndpoint ||
            hasLocalEdits(it.value()) || savedIds.contains(it.value().value(QStringLiteral("mission_id")).toString())) {
            ++it;
            continue;
        }
        if (it.key() == _draftId) {
            _resetSelection();
        }
        it = _drafts.erase(it);
        removed = true;
    }
    if (removed) {
        _persist();
    }
}

void DCLinkMissionEditor::_applyMutation(const QVariantMap& data)
{
    const QString action = _pendingMutation.value(QStringLiteral("action")).toString();
    const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
    const bool creating = action == QStringLiteral("missions.create");
    const quint64 expected = creating ? 1
                                      : payload.value(QStringLiteral("expected_revision")).toULongLong() +
                                            (action == QStringLiteral("missions.update") ? 1 : 0);
    if (!validMetadata(data) || data.value(QStringLiteral("revision")).toULongLong() != expected ||
        (!creating && data.value(QStringLiteral("mission_id")) != payload.value(QStringLiteral("mission_id")))) {
        _error = tr("The save confirmation is invalid. Local work is retained; refresh and review the library.");
        return;
    }
    const QString draftId = _pendingMutation.value(QStringLiteral("draft_id")).toString();
    if (action == QStringLiteral("missions.delete")) {
        _removeMissionCopies(data.value(QStringLiteral("mission_id")).toString(),
                             _pendingMutation.value(QStringLiteral("endpoint")).toMap());
    } else if (_drafts.contains(draftId)) {
        QVariantMap draft = _drafts.value(draftId);
        const QVariantMap content =
            _pendingMutation.value(QStringLiteral("payload")).toMap().value(QStringLiteral("mission")).toMap();
        draft.insert(QStringLiteral("mission"), content);
        draft.insert(QStringLiteral("base"), content);
        draft.insert(QStringLiteral("mission_id"), data.value(QStringLiteral("mission_id")));
        draft.insert(QStringLiteral("revision"), data.value(QStringLiteral("revision")));
        draft.insert(QStringLiteral("endpoint"), _pendingMutation.value(QStringLiteral("endpoint")));
        _drafts.insert(draftId, draft);
    }
    _pendingMutation.clear();
    _conflict = false;
    _persist();
}

void DCLinkMissionEditor::_finished(const QString& id, const QString& action, const QVariantMap& result)
{
    if (id == _runHistoryRequest) {
        _receiveRunHistory(result);
        return;
    }
    if (id == _runStatusRequest) {
        _runStatusRequest.clear();
        if (result.value(QStringLiteral("result")).toString() == QStringLiteral("ok")) {
            _receiveRunStatus(result.value(QStringLiteral("data")).toMap());
        }
        return;
    }
    if (id != _requestId) {
        return;
    }
    const QString purpose = _purpose;
    const QString requestedRecord = _requestedRecordId;
    _purpose.clear();
    _requestId.clear();
    const QString code = result.value(QStringLiteral("result")).toString();
    const QVariantMap data = result.value(QStringLiteral("data")).toMap();
    if (purpose == QStringLiteral("execution")) {
        _executionFinished(action, code, data);
        return;
    }
    if (purpose == QStringLiteral("resume_preview")) {
        _receiveResumePreview(code, data);
        return;
    }
    if (purpose == QStringLiteral("rule_resource")) {
        _finishRuleResource(action, code, data, requestedRecord);
        return;
    }
    if (purpose == QStringLiteral("behavior_mutation")) {
        _finishBehaviorMutation(action, code, data);
        return;
    }
    const bool missingDelete = purpose == QStringLiteral("mutation") && action == QStringLiteral("missions.delete") &&
                               code == QStringLiteral("not_found");
    if (code != QStringLiteral("ok") && !missingDelete) {
        if (purpose == QStringLiteral("list") && code == QStringLiteral("conflict") && _listRetries++ == 0) {
            _catalogPages.clear();
            _listCursors.clear();
            _listPage();
            return;
        }
        if (purpose == QStringLiteral("mutation") && !_client->outcomeUnknown()) {
            _pendingMutation.clear();
            _persist();
        }
        _conflict = (purpose == QStringLiteral("check_save") || purpose == QStringLiteral("mutation")) &&
                    (code == QStringLiteral("conflict") || code == QStringLiteral("not_found"));
        _error = _conflict ? tr("The saved mission changed or was deleted. Your local draft is preserved.")
                           : tr("DCLink: %1 — %2").arg(code, data.value(QStringLiteral("reason")).toString());
        for (const QVariant& detail : data.value(QStringLiteral("errors")).toList()) {
            const QVariantMap issue = detail.toMap();
            _error += QStringLiteral("\n%1: %2")
                          .arg(issue.value(QStringLiteral("path")).toString(),
                               issue.value(QStringLiteral("message")).toString());
        }
        emit changed();
        return;
    }
    if ((purpose == QStringLiteral("load") || purpose == QStringLiteral("reload") ||
         purpose == QStringLiteral("check_save")) &&
        (!validMetadata(data) || data.value(QStringLiteral("mission_id")).toString() != requestedRecord ||
         !QJsonObject::fromVariantMap(data).value(QStringLiteral("mission")).isObject())) {
        _error = tr("The returned mission does not match this request. The current draft is preserved.");
        emit changed();
        return;
    }
    _error.clear();
    if (purpose == QStringLiteral("discover")) {
        _verifiedSession = _client->serviceSession();
        _verifiedEndpoint = _endpoint();
        _catalogPages.clear();
        _listCursors.clear();
        _listPage();
    } else if (purpose == QStringLiteral("list")) {
        const QJsonObject page = QJsonObject::fromVariantMap(data);
        const QJsonValue next = page.value(QStringLiteral("next_cursor"));
        bool valid =
            page.value(QStringLiteral("items")).isArray() &&
            page.value(QStringLiteral("items")).toArray().size() <= 50 &&
            (next.isNull() || (next.isString() && !next.toString().isEmpty() && next.toString().size() <= 128));
        QSet<QString> ids;
        for (const QVariant& entry : _catalogPages + data.value(QStringLiteral("items")).toList()) {
            const QVariantMap metadata = entry.toMap();
            const QString missionId = metadata.value(QStringLiteral("mission_id")).toString();
            valid = valid && validMetadata(metadata) && !ids.contains(missionId) &&
                    QJsonObject::fromVariantMap(metadata).value(QStringLiteral("name")).isString();
            ids.insert(missionId);
        }
        if (!valid) {
            _error = tr("DCLink returned an invalid library page. The previous catalog and drafts are preserved.");
            emit changed();
            return;
        }
        _catalogPages.append(data.value(QStringLiteral("items")).toList());
        const QString cursor = data.value(QStringLiteral("next_cursor")).toString();
        if (_catalogPages.size() > 10000 || (!cursor.isEmpty() && _listCursors.contains(cursor))) {
            _error = tr("The library listing is too large or returned a repeated page. Refresh again.");
        } else if (!cursor.isEmpty()) {
            _listCursors.append(cursor);
            _listPage(cursor);
        } else {
            _catalog = _catalogPages;
            _catalogEndpoint = _endpoint();
            _reviewedCatalog = true;
            _clearMissingCopies(ids);
            emit catalogChanged();
            if (_isBehaviorMutation(_pendingMutation.value(QStringLiteral("action")).toString())) {
                loadBehaviors();
            } else if (hasDraft() && !dirty() && !reviewRequired() && conflict()) {
                reload();
            }
        }
    } else if (purpose == QStringLiteral("load") || purpose == QStringLiteral("reload")) {
        _loadRecord(data);
    } else if (purpose == QStringLiteral("check_save")) {
        if (data.value(QStringLiteral("revision")).toUInt() != revision() ||
            data.value(QStringLiteral("mission")).toMap() != _draft().value(QStringLiteral("base")).toMap()) {
            _conflict = true;
            _error = tr("A newer saved revision is available. Reload it or make a copy of your changes.");
        } else {
            _mutate(QStringLiteral("missions.update"), {{QStringLiteral("mission_id"), missionId()},
                                                        {QStringLiteral("expected_revision"), revision()},
                                                        {QStringLiteral("mission"), mission()}});
        }
    } else if (purpose == QStringLiteral("mutation")) {
        if (missingDelete) {
            const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
            _removeMissionCopies(payload.value(QStringLiteral("mission_id")).toString(),
                                 _pendingMutation.value(QStringLiteral("endpoint")).toMap());
            _pendingMutation.clear();
            _conflict = false;
            _persist();
        } else {
            _applyMutation(data);
        }
        if (reviewRequired()) {
            emit changed();
            return;
        }
        _catalogPages.clear();
        _listCursors.clear();
        _listRetries = 0;
        _listPage();
    }
    emit changed();
}

bool DCLinkMissionEditor::_persist()
{
    if (!_storageError.isEmpty()) {
        return false;
    }
    QJsonObject drafts;
    for (auto it = _drafts.cbegin(); it != _drafts.cend(); ++it) {
        drafts.insert(it.key(), QJsonObject::fromVariantMap(it.value()));
    }
    const QByteArray bytes =
        QJsonDocument(QJsonObject{{QStringLiteral("version"), 1},
                                  {QStringLiteral("active"), _draftId},
                                  {QStringLiteral("drafts"), drafts},
                                  {QStringLiteral("pending_change"), QJsonObject::fromVariantMap(_pendingMutation)}})
            .toJson(QJsonDocument::Compact);
    QDir().mkpath(QFileInfo(draftsPath()).absolutePath());
    QSaveFile file(draftsPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        _storageError =
            tr("Could not retain local mission drafts. Remote changes are disabled: %1").arg(file.errorString());
        _error = _storageError;
        return false;
    }
    return true;
}

void DCLinkMissionEditor::_restore()
{
    QFile file(draftsPath());
    if (!file.exists()) {
        return;
    }
    QJsonObject root;
    QString error;
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024 * 1024 ||
        !DCLinkMissionJson::parseObject(file.readAll(), root, error) ||
        root.value(QStringLiteral("version")).toDouble() != 1 || !root.value(QStringLiteral("drafts")).isObject() ||
        !root.value(QStringLiteral("pending_change")).isObject() ||
        root.value(QStringLiteral("drafts")).toObject().size() > 50) {
        _storageError = tr("Local mission drafts could not be read. The original draft file has been preserved.");
        _error = _storageError;
        return;
    }
    const QJsonObject drafts = root.value(QStringLiteral("drafts")).toObject();
    for (auto it = drafts.begin(); it != drafts.end(); ++it) {
        const QJsonObject stored = it.value().toObject();
        const QVariantMap metadata = stored.toVariantMap();
        const QString missionId = stored.value(QStringLiteral("mission_id")).toString();
        if (!validId(it.key()) || !it.value().isObject() || !stored.value(QStringLiteral("mission")).isObject() ||
            !stored.value(QStringLiteral("base")).isObject() || !stored.value(QStringLiteral("endpoint")).isObject() ||
            !stored.value(QStringLiteral("read_only")).isBool() || (!missionId.isEmpty() && !validMetadata(metadata))) {
            _storageError = tr("Local draft data is invalid. The original draft file has been preserved.");
            _error = _storageError;
            _drafts.clear();
            return;
        }
        QVariantMap draft = it.value().toObject().toVariantMap();
        if (!DCLinkMissionJson::unsupportedMission(
                 QJsonObject::fromVariantMap(draft.value(QStringLiteral("mission")).toMap()))
                 .isEmpty()) {
            draft.insert(QStringLiteral("read_only"), true);
        }
        _drafts.insert(it.key(), draft);
    }
    _draftId = root.value(QStringLiteral("active")).toString();
    if (!_drafts.contains(_draftId) && !_drafts.isEmpty()) {
        _draftId = _drafts.firstKey();
    }
    _pendingMutation = root.value(QStringLiteral("pending_change")).toObject().toVariantMap();
    if (!_pendingMutation.isEmpty()) {
        _error = executionReviewRequired()
            ? tr("QGC closed with an unconfirmed mission command. Check the aircraft and refresh the mission status.")
            : tr("QGC closed with an unconfirmed change. Refresh and review the saved library before continuing.");
    }
}
