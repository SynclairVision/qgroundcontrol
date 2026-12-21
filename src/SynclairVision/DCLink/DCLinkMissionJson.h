#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>

namespace DCLinkMissionJson {
inline constexpr int SCHEMA_VERSION = 2;
inline constexpr int MAX_RULES = 16;
inline constexpr int MAX_RULE_ACTIONS = 4;
inline constexpr int MAX_BEHAVIORS = 32;
inline constexpr int MAX_DETECTION_CLASSES = 251;
inline constexpr int MAX_AREAS = 8;
inline constexpr int MAX_AREA_VERTICES = 32;
// Legacy command timeout default, not a limit on explicit completion deadlines.
inline constexpr int MAX_COMMAND_STEP_SECONDS = 20;
inline constexpr int MAX_TIMED_STEP_SECONDS = 2147483647;
inline constexpr QLatin1StringView TURN_TO_HEADING{"copter/rotate_heading"};
bool uniqueObjectKeys(const QByteArray& json);
bool parseObject(const QByteArray& json, QJsonObject& object, QString& error);
QString validateMission(const QJsonObject& mission);
bool validFinishAction(const QString& action);
bool validNavigationBackend(const QString& backend);
bool validAircraftProfile(const QString& profile);
QString unsupportedMission(const QJsonObject& mission);
QString validateRule(const QJsonObject& rule, const QJsonArray& waypoints, const QSet<QString>& areaIds);
QString validateActions(const QJsonArray& actions, bool arrival);
/// Detects legacy timing limits in a validated mission or reusable behavior.
bool requiresExtendedDurations(const QJsonObject& document);
bool validBehaviorName(const QString& name);
bool validDetectionModel(const QString& model);
bool validDetectionClassLabel(const QString& label);
QString validateArea(const QJsonObject& area);
QSet<QString> areaIds(const QJsonArray& areas);
bool validCommandId(const QString& id);
bool isObservationAction(const QString& type);
QJsonObject planeCommandCapabilities(const QJsonObject& capabilities, bool draft = false);
QVariantList compatibleCommands(const QJsonObject& capabilities);
QVariantMap compatibleCommandSettings(const QJsonObject& capabilities);
bool commandNeedsSettings(const QJsonObject& action);
bool validRuleNotification(const QJsonValue& value);
bool validActiveArea(const QJsonObject& area);
bool validAreaName(const QString& name);
}  // namespace DCLinkMissionJson
