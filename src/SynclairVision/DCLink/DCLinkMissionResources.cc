#include "DCLinkMissionEditor.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QSet>
#include <QtCore/QUuid>

#include "DCLinkMissionClient.h"
#include "DCLinkMissionJson.h"

namespace {
const QString DETECTION_CATALOG = QStringLiteral("missions.detection_catalog");
const QString LIST_BEHAVIORS = QStringLiteral("missions.list_behaviors");
const QString GET_BEHAVIOR = QStringLiteral("missions.get_behavior");
const QString CREATE_BEHAVIOR = QStringLiteral("missions.create_behavior");
const QString DELETE_BEHAVIOR = QStringLiteral("missions.delete_behavior");

bool validBehaviorId(const QString& text)
{
    const QUuid id(text);
    return id.version() == QUuid::Random && id.variant() == QUuid::DCE &&
           id.toString(QUuid::WithoutBraces) == text;
}

bool validBehaviorRecord(const QJsonObject& record)
{
    return validBehaviorId(record.value(QStringLiteral("behavior_id")).toString()) &&
           DCLinkMissionJson::validBehaviorName(record.value(QStringLiteral("name")).toString());
}

bool validDetectionCatalog(const QJsonObject& catalog)
{
    const QJsonValue model = catalog.value(QStringLiteral("model"));
    const QJsonValue classes = catalog.value(QStringLiteral("classes"));
    const QJsonArray entries = classes.toArray();
    if (!classes.isArray() || entries.size() > DCLinkMissionJson::MAX_DETECTION_CLASSES ||
        (model.isNull() ? !entries.isEmpty() : !DCLinkMissionJson::validDetectionModel(model.toString()))) {
        return false;
    }
    QSet<int> ids;
    for (const QJsonValue& value : entries) {
        const QJsonObject entry = value.toObject();
        const int id = entry.value(QStringLiteral("class_id")).toInt(-1);
        if (id < 0 || id > 32767 || ids.contains(id) ||
            !DCLinkMissionJson::validDetectionClassLabel(entry.value(QStringLiteral("label")).toString())) {
            return false;
        }
        ids.insert(id);
    }
    return true;
}

bool validBehaviorList(const QJsonValue& items)
{
    const QJsonArray entries = items.toArray();
    if (!items.isArray() || entries.size() > DCLinkMissionJson::MAX_BEHAVIORS) {
        return false;
    }
    QSet<QString> ids;
    for (const QJsonValue& value : entries) {
        const QJsonObject item = value.toObject();
        const QString id = item.value(QStringLiteral("behavior_id")).toString();
        if (!validBehaviorRecord(item) || !item.value(QStringLiteral("waypoint_only")).isBool() || ids.contains(id)) {
            return false;
        }
        ids.insert(id);
    }
    return true;
}
}  // namespace

bool DCLinkMissionEditor::_supportsOperation(const QString& action) const
{
    return fresh() && _client->capabilities().value(QStringLiteral("operations")).toStringList().contains(action);
}

bool DCLinkMissionEditor::_isBehaviorMutation(const QString& action)
{
    return action == CREATE_BEHAVIOR || action == DELETE_BEHAVIOR;
}

bool DCLinkMissionEditor::detectionCatalogAvailable() const
{
    return _supportsOperation(DETECTION_CATALOG);
}

QVariantMap DCLinkMissionEditor::detectionCatalog() const
{
    return detectionCatalogAvailable() ? _detectionCatalog : QVariantMap{};
}

bool DCLinkMissionEditor::behaviorsAvailable() const
{
    return _supportsOperation(LIST_BEHAVIORS) && _supportsOperation(GET_BEHAVIOR) &&
           _supportsOperation(CREATE_BEHAVIOR) && _supportsOperation(DELETE_BEHAVIOR);
}

QVariantList DCLinkMissionEditor::behaviors() const
{
    return behaviorsAvailable() ? _behaviors : QVariantList{};
}

void DCLinkMissionEditor::_clearRuleResources()
{
    _detectionCatalog.clear();
    _behaviors.clear();
    _ruleResourceMessage.clear();
    _reviewedBehaviorCatalog = false;
}

void DCLinkMissionEditor::loadDetectionCatalog()
{
    if (!busy() && detectionCatalogAvailable()) {
        _detectionCatalog.clear();
        _send(DETECTION_CATALOG, {}, QStringLiteral("rule_resource"));
    }
}

void DCLinkMissionEditor::loadBehaviors()
{
    if (!busy() && behaviorsAvailable()) {
        _ruleResourceMessage.clear();
        _send(LIST_BEHAVIORS, {}, QStringLiteral("rule_resource"));
    }
}

void DCLinkMissionEditor::loadBehavior(const QString& id, bool arrival)
{
    if (canEdit() && behaviorsAvailable() && validBehaviorId(id)) {
        _allowBehaviorWait = arrival;
        _ruleResourceMessage.clear();
        _send(GET_BEHAVIOR, {{QStringLiteral("behavior_id"), id}}, QStringLiteral("rule_resource"));
    }
}

void DCLinkMissionEditor::saveBehavior(const QString& name, const QVariantList& actions)
{
    if (!canEdit() || !behaviorsAvailable() || !_storageError.isEmpty()) {
        return;
    }
    const QJsonArray steps = QJsonArray::fromVariantList(actions);
    QString error = DCLinkMissionJson::validateActions(steps, true);
    if (error.isEmpty()) {
        error = _featureSaveReason(QJsonObject{{QStringLiteral("actions"), steps}});
    }
    if (!DCLinkMissionJson::validBehaviorName(name) || !error.isEmpty()) {
        _ruleResourceMessage = error.isEmpty() ? tr("Use a behavior name of 1–48 characters.") : error;
        emit changed();
        return;
    }
    _ruleResourceMessage.clear();
    _mutate(CREATE_BEHAVIOR, {{QStringLiteral("name"), name}, {QStringLiteral("actions"), actions}});
}

void DCLinkMissionEditor::deleteBehavior(const QString& id)
{
    if (canEdit() && behaviorsAvailable() && _storageError.isEmpty() && validBehaviorId(id)) {
        _ruleResourceMessage.clear();
        _mutate(DELETE_BEHAVIOR, {{QStringLiteral("behavior_id"), id}});
    }
}

void DCLinkMissionEditor::_finishRuleResource(const QString& action, const QString& code, const QVariantMap& data,
                                              const QString& requested)
{
    const QJsonObject response = QJsonObject::fromVariantMap(data);
    const bool ok = code == QStringLiteral("ok");
    if (action == DETECTION_CATALOG) {
        if (ok && validDetectionCatalog(response)) {
            _detectionCatalog = data;
        }
    } else if (action == LIST_BEHAVIORS) {
        const QJsonValue items = response.value(QStringLiteral("items"));
        _reviewedBehaviorCatalog = ok && validBehaviorList(items);
        if (_reviewedBehaviorCatalog) {
            _behaviors = items.toArray().toVariantList();
        } else {
            _behaviors.clear();
            _ruleResourceMessage = tr("Could not load reusable behaviors.");
        }
    } else if (action == GET_BEHAVIOR) {
        const QJsonValue steps = response.value(QStringLiteral("actions"));
        if (ok && validBehaviorRecord(response) && response.value(QStringLiteral("behavior_id")) == requested &&
            steps.isArray()) {
            _ruleResourceMessage = DCLinkMissionJson::validateActions(steps.toArray(), _allowBehaviorWait);
            if (_ruleResourceMessage.isEmpty()) {
                emit behaviorLoaded(requested, steps.toArray().toVariantList());
            }
        } else {
            _ruleResourceMessage = tr("This behavior is unavailable. Refresh the list and try again.");
        }
    }
    emit changed();
}

void DCLinkMissionEditor::_finishBehaviorMutation(const QString& action, const QString& code, const QVariantMap& data)
{
    const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
    const QJsonObject record = QJsonObject::fromVariantMap(data);
    const QString id = record.value(QStringLiteral("behavior_id")).toString();
    const bool create = action == CREATE_BEHAVIOR;
    const bool confirmed = validBehaviorId(id) && (create
        ? validBehaviorRecord(record) && data.value(QStringLiteral("name")) == payload.value(QStringLiteral("name")) &&
              record.value(QStringLiteral("actions")) == QJsonArray::fromVariantList(
                  payload.value(QStringLiteral("actions")).toList())
        : id == payload.value(QStringLiteral("behavior_id")).toString());
    if (_client->outcomeUnknown() || (code == QStringLiteral("ok") && !confirmed)) {
        _ruleResourceMessage = tr("The behavior change is unconfirmed. Refresh the library before trying again.");
        emit changed();
        return;
    }
    _pendingMutation.clear();
    _persist();
    if (code == QStringLiteral("ok")) {
        loadBehaviors();
        _ruleResourceMessage = create ? tr("Behavior saved.") : tr("Behavior removed.");
    } else {
        const QString reason = data.value(QStringLiteral("reason")).toString();
        if (reason == QStringLiteral("duplicate_behavior_name")) {
            _ruleResourceMessage = tr("A behavior with this name already exists.");
        } else if (reason == QStringLiteral("behavior_library_full")) {
            _ruleResourceMessage = tr("The behavior library is full. Remove a behavior before adding another.");
        } else if (reason == QStringLiteral("behavior_not_found")) {
            loadBehaviors();
            _ruleResourceMessage = tr("The behavior is no longer in the library.");
        } else {
            _ruleResourceMessage = tr("DCLink could not save this behavior change. Refresh the list and try again.");
        }
    }
    emit changed();
}
