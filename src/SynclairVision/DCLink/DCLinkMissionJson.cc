#include "DCLinkMissionJson.h"

#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointF>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QStringDecoder>
#include <QtCore/QUuid>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

namespace DCLinkMissionJson {
namespace {
const QString orbitWaypoint = QStringLiteral("plane/orbit_waypoint");
const QString changeAltitude = QStringLiteral("plane/change_altitude");

bool hasKeys(const QJsonObject& object, std::initializer_list<QString> keys)
{
    if (object.size() != static_cast<qsizetype>(keys.size())) {
        return false;
    }
    for (const auto& key : keys) {
        if (!object.contains(key)) {
            return false;
        }
    }
    return true;
}

bool validId(const QString& id)
{
    const QUuid uuid(id);
    return uuid.version() == QUuid::Random && uuid.variant() == QUuid::DCE &&
           uuid.toString(QUuid::WithoutBraces) == id;
}

bool validInteger(const QJsonValue& field, int minimum, int maximum)
{
    const double value = field.toDouble();
    return field.isDouble() && value >= minimum && value <= maximum && std::floor(value) == value;
}

bool validText(const QString& message, int limit)
{
    if (message.isEmpty() || !message.isValidUtf16() || message.toUcs4().size() > limit ||
        message != message.trimmed() || message.front() == QChar(0xfeff) || message.back() == QChar(0xfeff)) {
        return false;
    }
    for (const QChar character : message) {
        if (character.category() == QChar::Other_Control) {
            return false;
        }
    }
    return true;
}

QString commandSettingKey(const QString& id)
{
    if (id == QStringLiteral("copter/move_forward") || id == QStringLiteral("copter/move_up") ||
        id == QStringLiteral("copter/move_down") || id == changeAltitude) {
        return QStringLiteral("STEP_M");
    }
    if (id == orbitWaypoint) {
        return QStringLiteral("DURATION_S");
    }
    if (id == QStringLiteral("copter/rotate_left")) {
        return QStringLiteral("STEP_DEG");
    }
    return id == TURN_TO_HEADING ? QStringLiteral("heading_deg") : QString();
}

bool supportedCommand(const QString& id)
{
    return id == QStringLiteral("copter/rotate_north") || !commandSettingKey(id).isEmpty();
}

bool validCommandAction(const QJsonObject& action)
{
    const QString id = action.value(QStringLiteral("command_id")).toString();
    if (!supportedCommand(id)) {
        return false;
    }
    QJsonObject base = action;
    const QJsonValue settings = base.take(QStringLiteral("command_settings"));
    const QJsonValue timeout = base.take(QStringLiteral("timeout_s"));
    const QJsonValue heading = base.take(QStringLiteral("heading_deg"));
    if (!hasKeys(base, {QStringLiteral("type"), QStringLiteral("command_id")}) ||
        (!timeout.isUndefined() && !validInteger(timeout, 1, MAX_TIMED_STEP_SECONDS)) ||
        (!heading.isUndefined() && (id != TURN_TO_HEADING || !validInteger(heading, 0, 359)))) {
        return false;
    }
    if (settings.isUndefined()) {
        return true;
    }
    if (!settings.isObject()) {
        return false;
    }
    const QJsonObject values = settings.toObject();
    const QString key = commandSettingKey(id);
    if (key.isEmpty()) {
        return values.isEmpty();
    }
    if (values.isEmpty()) {
        return id != TURN_TO_HEADING || !heading.isUndefined();
    }
    const QJsonValue value = values.value(key);
    return hasKeys(values, {key}) && value.isDouble() && std::isfinite(value.toDouble()) &&
           (id != orbitWaypoint || validInteger(value, 1, MAX_TIMED_STEP_SECONDS)) &&
           (id != TURN_TO_HEADING || (heading.isUndefined() && validInteger(value, 0, 359)));
}

bool supportsAction(const QJsonObject& action)
{
    const QString type = action.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("command")) {
        return validCommandAction(action);
    }
    return (type == QStringLiteral("notify") && hasKeys(action, {QStringLiteral("type"), QStringLiteral("text")})) ||
           ((type == QStringLiteral("wait") || type == QStringLiteral("observe")) &&
            hasKeys(action, {QStringLiteral("type"), QStringLiteral("duration_s")})) ||
           (isObservationAction(type) && type != QStringLiteral("observe") &&
            hasKeys(action, {QStringLiteral("type")}));
}

bool supportsRule(const QJsonObject& rule)
{
    const QString conditionKey = QStringLiteral("condition");
    const auto required = {QStringLiteral("id"), QStringLiteral("trigger"), QStringLiteral("actions")};
    QJsonObject base = rule;
    const QJsonValue conditionValue = base.take(conditionKey);
    base.remove(QStringLiteral("area_id"));
    if (!hasKeys(base, required) || !rule.value(QStringLiteral("actions")).isArray()) {
        return false;
    }
    if (!conditionValue.isUndefined()) {
        const QJsonObject condition = conditionValue.toObject();
        if (condition.value(QStringLiteral("type")) != QStringLiteral("detection_present") ||
            (!hasKeys(condition, {QStringLiteral("type")}) &&
             !hasKeys(condition, {QStringLiteral("type"), QStringLiteral("class_id")}) &&
             !hasKeys(condition, {QStringLiteral("type"), QStringLiteral("class_id"),
                                 QStringLiteral("model"), QStringLiteral("class_label")}))) {
            return false;
        }
    }
    const QJsonObject trigger = rule.value(QStringLiteral("trigger")).toObject();
    const QString event = trigger.value(QStringLiteral("type")).toString();
    if (event == QStringLiteral("waypoint_reached")) {
        if (!hasKeys(trigger, {QStringLiteral("type"), QStringLiteral("waypoint_id")})) {
            return false;
        }
    } else if (event == QStringLiteral("leg_started")) {
        if (!hasKeys(trigger, {QStringLiteral("type"), QStringLiteral("from_waypoint_id"),
                               QStringLiteral("to_waypoint_id")})) {
            return false;
        }
    } else if (event == QStringLiteral("leg_progress")) {
        if (!hasKeys(trigger, {QStringLiteral("type"), QStringLiteral("from_waypoint_id"),
                               QStringLiteral("to_waypoint_id"), QStringLiteral("position")})) {
            return false;
        }
        const QJsonObject position = trigger.value(QStringLiteral("position")).toObject();
        const QJsonValue type = position.value(QStringLiteral("type"));
        if (type == QStringLiteral("anywhere")) {
            if (!hasKeys(position, {QStringLiteral("type")})) {
                return false;
            }
        } else if (type != QStringLiteral("percent") ||
                   !hasKeys(position, {QStringLiteral("type"), QStringLiteral("percent")})) {
            return false;
        }
    } else {
        return false;
    }
    for (const auto& value : rule.value(QStringLiteral("actions")).toArray()) {
        if (!supportsAction(value.toObject())) {
            return false;
        }
    }
    return true;
}

bool supportsArea(const QJsonObject& area)
{
    QJsonObject base = area;
    base.remove(QStringLiteral("advisory"));
    const QJsonValue noFly = base.take(QStringLiteral("no_fly"));
    return hasKeys(base, {QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("vertices")}) &&
           (noFly.isUndefined() || noFly.isBool()) &&
           area.value(QStringLiteral("vertices")).isArray();
}

double cross(const QPointF& a, const QPointF& b)
{
    return a.x() * b.y() - a.y() * b.x();
}

bool withinSegmentBounds(const QPointF& p, const QPointF& a, const QPointF& b)
{
    return std::min(a.x(), b.x()) <= p.x() && p.x() <= std::max(a.x(), b.x()) &&
           std::min(a.y(), b.y()) <= p.y() && p.y() <= std::max(a.y(), b.y());
}

bool edgesIntersect(const QPointF& a, const QPointF& b, const QPointF& c, const QPointF& d)
{
    const double abc = cross(b - a, c - a);
    const double abd = cross(b - a, d - a);
    const double cda = cross(d - c, a - c);
    const double cdb = cross(d - c, b - c);
    const bool crossesFirst = (abc < 0 && abd > 0) || (abc > 0 && abd < 0);
    const bool crossesSecond = (cda < 0 && cdb > 0) || (cda > 0 && cdb < 0);
    return (crossesFirst && crossesSecond) ||
           (abc == 0 && withinSegmentBounds(c, a, b)) || (abd == 0 && withinSegmentBounds(d, a, b)) ||
           (cda == 0 && withinSegmentBounds(a, c, d)) || (cdb == 0 && withinSegmentBounds(b, c, d));
}
}  // namespace

bool uniqueObjectKeys(const QByteArray& json)
{
    // QJsonDocument validates grammar but retains only the last duplicate key.
    struct Scope
    {
        bool object;
        bool keyExpected;
        QSet<QString> keys;
    };

    QList<Scope> scopes;
    for (qsizetype index = 0; index < json.size(); ++index) {
        const char token = json[index];
        if (token == '{' || token == '[') {
            scopes.append({token == '{', token == '{', {}});
        } else if (token == '}' || token == ']') {
            if (scopes.isEmpty()) {
                return false;
            }
            scopes.removeLast();
        } else if (token == ',' && !scopes.isEmpty()) {
            scopes.last().keyExpected = scopes.last().object;
        } else if (token == '"') {
            const qsizetype start = index;
            while (++index < json.size()) {
                if (json[index] == '\\') {
                    ++index;
                } else if (json[index] == '"') {
                    break;
                }
            }
            if (!scopes.isEmpty() && scopes.last().keyExpected) {
                const QByteArray literal = '[' + json.mid(start, index - start + 1) + ']';
                const QJsonDocument keyDocument = QJsonDocument::fromJson(literal);
                if (!keyDocument.isArray() || keyDocument.array().size() != 1) {
                    return false;
                }
                const QString key = keyDocument.array().first().toString();
                if (scopes.last().keys.contains(key)) {
                    return false;
                }
                scopes.last().keys.insert(key);
                scopes.last().keyExpected = false;
            }
        }
    }
    return scopes.isEmpty();
}

bool parseObject(const QByteArray& json, QJsonObject& object, QString& error)
{
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder(json);
    Q_UNUSED(decoded);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (decoder.hasError() || !document.isObject() || !uniqueObjectKeys(json)) {
        error = QObject::tr("The file must contain a UTF-8 JSON object without duplicate keys.");
        return false;
    }
    object = document.object();
    return true;
}

bool validFinishAction(const QString& action)
{
    return action == QStringLiteral("hold") || action == QStringLiteral("rtl") ||
           action == QStringLiteral("waypoint_one_hold");
}

bool validNavigationBackend(const QString& backend)
{
    return backend == QStringLiteral("mavlink") || backend == QStringLiteral("myggnav");
}

bool validAircraftProfile(const QString& profile)
{
    return profile == QStringLiteral("auto") || profile == QStringLiteral("px4_copter") ||
           profile == QStringLiteral("ardupilot_plane");
}

QString unsupportedMission(const QJsonObject& mission)
{
    const QSet<QString> required{
        QStringLiteral("schema_version"), QStringLiteral("name"),  QStringLiteral("altitude_reference"),
        QStringLiteral("waypoints"),      QStringLiteral("rules"), QStringLiteral("areas")};
    const QStringList keys = mission.keys();
    QSet<QString> fields(keys.begin(), keys.end());
    fields.remove(QStringLiteral("settings"));
    fields.remove(QStringLiteral("repeat_sections"));
    if (fields != required ||
        !mission.value(QStringLiteral("schema_version")).isDouble() ||
        mission.value(QStringLiteral("schema_version")).toDouble() != SCHEMA_VERSION ||
        mission.value(QStringLiteral("altitude_reference")).toString() != QStringLiteral("relative_home") ||
        !mission.value(QStringLiteral("rules")).isArray() || !mission.value(QStringLiteral("areas")).isArray()) {
        return QObject::tr("This mission contains an unsupported version, altitude reference, or feature. Read only.");
    }
    if (mission.contains(QStringLiteral("settings"))) {
        const QJsonObject settings = mission.value(QStringLiteral("settings")).toObject();
        const QJsonValue gpsAge = settings.value(QStringLiteral("area_gps_max_age_s"));
        const QJsonValue finish = settings.value(QStringLiteral("finish_action"));
        const QJsonValue navigation = settings.value(QStringLiteral("navigation_backend"));
        const QJsonValue aircraft = settings.value(QStringLiteral("aircraft_profile"));
        const int known = static_cast<int>(!gpsAge.isUndefined()) + static_cast<int>(!finish.isUndefined()) +
                          static_cast<int>(!navigation.isUndefined()) + static_cast<int>(!aircraft.isUndefined());
        if (known == 0 || known != settings.size() ||
            (!gpsAge.isUndefined() && !validInteger(gpsAge, 0, std::numeric_limits<int>::max())) ||
            (!finish.isUndefined() && !validFinishAction(finish.toString())) ||
            (!aircraft.isUndefined() && !validAircraftProfile(aircraft.toString())) ||
            (!navigation.isUndefined() &&
             (!navigation.isString() || !validNavigationBackend(navigation.toString())))) {
            return QObject::tr("This mission contains unsupported settings. Read only.");
        }
    }
    if (mission.contains(QStringLiteral("repeat_sections")) &&
        !mission.value(QStringLiteral("repeat_sections")).isArray()) {
        return QObject::tr("This mission contains unsupported repeat sections. Read only.");
    }
    for (const auto& rule : mission.value(QStringLiteral("rules")).toArray()) {
        if (!supportsRule(rule.toObject())) {
            return QObject::tr("This mission contains an unsupported rule. Read only.");
        }
    }
    for (const auto& area : mission.value(QStringLiteral("areas")).toArray()) {
        if (!supportsArea(area.toObject())) {
            return QObject::tr("This mission contains an unsupported area. Read only.");
        }
    }
    return {};
}

QString validateRule(const QJsonObject& rule, const QJsonArray& waypoints, const QSet<QString>& areaIds)
{
    if (!supportsRule(rule) || !validId(rule.value(QStringLiteral("id")).toString())) {
        return QObject::tr("Choose a supported trigger and steps for this rule.");
    }
    const QJsonObject trigger = rule.value(QStringLiteral("trigger")).toObject();
    const bool arrival = trigger.value(QStringLiteral("type")) == QStringLiteral("waypoint_reached");
    const QString first = trigger.value(arrival ? QStringLiteral("waypoint_id")
                                                : QStringLiteral("from_waypoint_id")).toString();
    const QString last = trigger.value(QStringLiteral("to_waypoint_id")).toString();
    bool found = false;
    const bool validReference = validId(first) && (arrival || validId(last));
    for (qsizetype i = 0; validReference && i < waypoints.size(); ++i) {
        if (waypoints.at(i).toObject().value(QStringLiteral("id")).toString() == first) {
            found = arrival || (i + 1 < waypoints.size() &&
                                waypoints.at(i + 1).toObject().value(QStringLiteral("id")).toString() == last);
            break;
        }
    }
    if (!found) {
        return arrival ? QObject::tr("Choose a waypoint on this route.")
                       : QObject::tr("Choose two consecutive waypoints in route order.");
    }
    const QJsonValue areaId = rule.value(QStringLiteral("area_id"));
    if (!areaId.isUndefined() && (!validId(areaId.toString()) || !areaIds.contains(areaId.toString()))) {
        return QObject::tr("Choose an area in this mission or allow the rule anywhere.");
    }
    const QJsonObject position = trigger.value(QStringLiteral("position")).toObject();
    if (position.value(QStringLiteral("type")) == QStringLiteral("percent") &&
        !validInteger(position.value(QStringLiteral("percent")), 0, 100)) {
        return QObject::tr("Enter a whole percentage from 0 to 100.");
    }
    const QJsonObject condition = rule.value(QStringLiteral("condition")).toObject();
    const QJsonValue classId = condition.value(QStringLiteral("class_id"));
    if (!classId.isUndefined() && !validInteger(classId, 0, 32767)) {
        return QObject::tr("Enter a camera class ID from 0 to 32767 or leave it blank for any class.");
    }
    if (condition.contains(QStringLiteral("model")) &&
        (!validDetectionModel(condition.value(QStringLiteral("model")).toString()) ||
         !validDetectionClassLabel(condition.value(QStringLiteral("class_label")).toString()))) {
        return QObject::tr("Choose a valid camera model and class name.");
    }
    return validateActions(rule.value(QStringLiteral("actions")).toArray(), arrival);
}

QString validateActions(const QJsonArray& actions, bool arrival)
{
    if (actions.isEmpty() || actions.size() > MAX_RULE_ACTIONS) {
        return QObject::tr("Add 1–%1 steps to this rule.").arg(MAX_RULE_ACTIONS);
    }
    for (const auto& value : actions) {
        const QJsonObject action = value.toObject();
        if (!supportsAction(action)) {
            return QObject::tr("Choose a supported step.");
        }
        const QJsonValue type = action.value(QStringLiteral("type"));
        if (!arrival && type == QStringLiteral("command") &&
            action.value(QStringLiteral("command_id")).toString().startsWith(QStringLiteral("plane/"))) {
            return QObject::tr("Plane commands are available only at waypoint arrival.");
        }
        if (type == QStringLiteral("notify")) {
            if (!validText(action.value(QStringLiteral("text")).toString(), 100)) {
                return QObject::tr(
                    "Use 1–100 characters in each message, without surrounding spaces or line breaks.");
            }
        } else if (type == QStringLiteral("wait") || type == QStringLiteral("observe")) {
            if (type == QStringLiteral("wait") && !arrival) {
                return QObject::tr("Wait steps can only be used at waypoint arrivals.");
            }
            if (!validInteger(action.value(QStringLiteral("duration_s")), 1, MAX_TIMED_STEP_SECONDS)) {
                return QObject::tr("Enter a duration of 1–%1 whole seconds.").arg(MAX_TIMED_STEP_SECONDS);
            }
        }
    }
    return {};
}

bool requiresExtendedDurations(const QJsonObject& document)
{
    const QJsonArray waypoints = document.value(QStringLiteral("waypoints")).toArray();
    QHash<QString, qsizetype> waypointIndices;
    for (qsizetype i = 0; i < waypoints.size(); ++i) {
        waypointIndices.insert(waypoints.at(i).toObject().value(QStringLiteral("id")).toString(), i);
    }
    qint64 totalSeconds = 0;
    const auto exceedsLegacyTiming = [&totalSeconds](const QJsonArray& actions, qint64 passes) {
        for (const auto& value : actions) {
            const QJsonObject action = value.toObject();
            const QString type = action.value(QStringLiteral("type")).toString();
            if (type != QStringLiteral("wait") && type != QStringLiteral("observe")) {
                continue;
            }
            const qint64 seconds = action.value(QStringLiteral("duration_s")).toInt();
            totalSeconds += passes * seconds;
            if (seconds > 60 || totalSeconds > 300) {
                return true;
            }
        }
        return false;
    };
    if (exceedsLegacyTiming(document.value(QStringLiteral("actions")).toArray(), 1)) {
        return true;
    }
    const QJsonArray repeats = document.value(QStringLiteral("repeat_sections")).toArray();
    for (const auto& value : document.value(QStringLiteral("rules")).toArray()) {
        const QJsonObject rule = value.toObject();
        const QJsonObject trigger = rule.value(QStringLiteral("trigger")).toObject();
        const bool arrival = trigger.value(QStringLiteral("type")) == QStringLiteral("waypoint_reached");
        const QString anchor = trigger.value(arrival ? QStringLiteral("waypoint_id")
                                                    : QStringLiteral("from_waypoint_id")).toString();
        const qsizetype anchorIndex = waypointIndices.value(anchor, -1);
        qint64 passes = 1;
        for (const auto& repeatValue : repeats) {
            const QJsonObject repeat = repeatValue.toObject();
            const qsizetype first = waypointIndices.value(
                repeat.value(QStringLiteral("first_waypoint_id")).toString(), -1);
            const qsizetype last = waypointIndices.value(
                repeat.value(QStringLiteral("last_waypoint_id")).toString(), -1);
            if (first <= anchorIndex && (arrival ? anchorIndex <= last : anchorIndex < last)) {
                passes = repeat.value(QStringLiteral("passes")).toInt();
                break;
            }
        }
        if (exceedsLegacyTiming(rule.value(QStringLiteral("actions")).toArray(), passes)) {
            return true;
        }
    }
    return false;
}

bool validBehaviorName(const QString& name)
{
    return validText(name, 48);
}

bool validDetectionModel(const QString& model)
{
    return validText(model, 15) && model.toUtf8().size() <= 15;
}

bool validDetectionClassLabel(const QString& label)
{
    return validText(label, 128);
}

QString validateArea(const QJsonObject& area)
{
    if (!supportsArea(area) || !validId(area.value(QStringLiteral("id")).toString())) {
        return QObject::tr("This area has unsupported fields or an invalid identity.");
    }
    if (!validText(area.value(QStringLiteral("name")).toString(), 80)) {
        return QObject::tr("Use an area name with 1–80 characters and no surrounding whitespace.");
    }
    const QJsonValue advisory = area.value(QStringLiteral("advisory"));
    if (!advisory.isUndefined() && !validText(advisory.toString(), 100)) {
        return QObject::tr("Use an advisory with 1–100 characters and no surrounding whitespace or line breaks.");
    }
    const QJsonArray vertices = area.value(QStringLiteral("vertices")).toArray();
    if (vertices.size() < 3 || vertices.size() > MAX_AREA_VERTICES) {
        return QObject::tr("Draw between 3 and %1 corners.").arg(MAX_AREA_VERTICES);
    }
    QList<QPointF> points;
    double minLon = 180.0;
    double maxLon = -180.0;
    for (const QJsonValue& vertex : vertices) {
        const QJsonObject point = vertex.toObject();
        const double latitude = point.value(QStringLiteral("latitude_deg")).toDouble(NAN);
        const double longitude = point.value(QStringLiteral("longitude_deg")).toDouble(NAN);
        if (!hasKeys(point, {QStringLiteral("latitude_deg"), QStringLiteral("longitude_deg")}) ||
            !std::isfinite(latitude) || !std::isfinite(longitude) || std::abs(latitude) >= 90 ||
            std::abs(longitude) > 180) {
            return QObject::tr("Choose valid area corners away from the poles.");
        }
        if (std::ranges::any_of(points, [latitude, longitude](const QPointF& p) {
                return p.x() == longitude && p.y() == latitude;
            })) {
            return QObject::tr("Each area corner needs a different position.");
        }
        points.append({longitude, latitude});
        minLon = std::min(minLon, longitude);
        maxLon = std::max(maxLon, longitude);
    }
    if (maxLon - minLon >= 180.0) {
        return QObject::tr("Draw an area that spans less than 180° longitude on one side of the date line.");
    }
    double areaTwice = 0.0;
    const qsizetype size = points.size();
    for (qsizetype i = 0; i < size; ++i) {
        const qsizetype next = (i + 1) % size;
        const QPointF a = points[i];
        const QPointF b = points[next];
        const QPointF edgeIn = a - b;
        const QPointF edgeOut = points[(next + 1) % size] - b;
        if (cross(edgeIn, edgeOut) == 0 && QPointF::dotProduct(edgeIn, edgeOut) > 0) {
            return QObject::tr("Draw the corners in order around the area so its edges do not overlap.");
        }
        for (qsizetype j = i + 2; j < size; ++j) {
            const qsizetype after = (j + 1) % size;
            if (after != i && edgesIntersect(a, b, points[j], points[after])) {
                return QObject::tr("Draw the corners in order around the area so its edges do not cross.");
            }
        }
        areaTwice += cross(a - points.front(), b - points.front());
    }
    return areaTwice == 0.0 ? QObject::tr("Draw an area with room inside its outline.") : QString();
}

QSet<QString> areaIds(const QJsonArray& areas)
{
    QSet<QString> ids;
    for (const auto& area : areas) {
        ids.insert(area.toObject().value(QStringLiteral("id")).toString());
    }
    return ids;
}

bool validCommandId(const QString& id)
{
    static const QRegularExpression pattern(QStringLiteral(R"(\A[a-z][a-z0-9_]*(/[a-z][a-z0-9_]*)*\z)"));
    return id.size() <= 64 && pattern.match(id).hasMatch();
}

bool isObservationAction(const QString& type)
{
    return type == QStringLiteral("mark_sighting") || type == QStringLiteral("capture_image") ||
           type == QStringLiteral("observe");
}

QJsonObject planeCommandCapabilities(const QJsonObject& capabilities, bool draft)
{
    const QJsonArray features = capabilities.value(QStringLiteral("features")).toArray();
    const bool advertised = features.contains(QJsonValue(QStringLiteral("mission_command_steps"))) &&
                            features.contains(QJsonValue(QStringLiteral("mission_command_settings")));
    QJsonObject catalog = advertised ? capabilities.value(QStringLiteral("mission_plane_commands")).toObject()
                                     : QJsonObject{};
    if (catalog.isEmpty() && draft) {
        const auto descriptor = [](const QString& type, int fallback, QJsonValue minimum, QJsonValue maximum,
                                   const QString& unit) -> QJsonObject {
            return {{QStringLiteral("type"), type}, {QStringLiteral("default"), fallback},
                    {QStringLiteral("min"), minimum}, {QStringLiteral("max"), maximum},
                    {QStringLiteral("unit"), unit}, {QStringLiteral("required"), false}};
        };
        const QJsonObject timeout = descriptor(QStringLiteral("integer"), MAX_COMMAND_STEP_SECONDS, 1,
                                               MAX_TIMED_STEP_SECONDS, QStringLiteral("s"));
        catalog.insert(orbitWaypoint, QJsonObject{
            {QStringLiteral("label"), QObject::tr("Orbit waypoint")}, {QStringLiteral("timeout_s"), timeout},
            {QStringLiteral("settings"), QJsonObject{{QStringLiteral("DURATION_S"),
                descriptor(QStringLiteral("integer"), 15, 1, MAX_TIMED_STEP_SECONDS, QStringLiteral("s"))}}},
        });
        catalog.insert(changeAltitude, QJsonObject{
            {QStringLiteral("label"), QObject::tr("Change altitude")}, {QStringLiteral("timeout_s"), timeout},
            {QStringLiteral("settings"), QJsonObject{{QStringLiteral("STEP_M"),
                descriptor(QStringLiteral("number"), 10, QJsonValue::Null, QJsonValue::Null, QStringLiteral("m"))}}},
        });
    }
    QJsonArray commands;
    QJsonObject settings;
    for (const QString& id : {orbitWaypoint, changeAltitude}) {
        QJsonObject entry = catalog.value(id).toObject();
        if (!hasKeys(entry, {QStringLiteral("label"), QStringLiteral("settings"), QStringLiteral("timeout_s")})) {
            continue;
        }
        const QJsonValue label = entry.take(QStringLiteral("label"));
        commands.append(QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("label"), label}});
        settings.insert(id, entry);
    }
    return {{QStringLiteral("features"), QJsonArray{QStringLiteral("mission_command_steps"),
                                                   QStringLiteral("mission_command_settings")}},
            {QStringLiteral("mission_commands"), commands}, {QStringLiteral("mission_command_settings"), settings}};
}

QVariantList compatibleCommands(const QJsonObject& capabilities)
{
    const QJsonArray entries = capabilities.value(QStringLiteral("mission_commands")).toArray();
    const QJsonArray features = capabilities.value(QStringLiteral("features")).toArray();
    if (!features.contains(QJsonValue(QStringLiteral("mission_command_steps")))) {
        return {};
    }
    QVariantList choices;
    QSet<QString> ids;
    for (const QJsonValue& entry : entries) {
        const QJsonObject command = entry.toObject();
        const QString id = command.value(QStringLiteral("id")).toString();
        const QString label = command.value(QStringLiteral("label")).toString();
        if (!supportedCommand(id) || ids.contains(id) || !validText(label, 80)) {
            return {};
        }
        ids.insert(id);
        choices.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("label"), label}});
    }
    return choices;
}

QVariantMap compatibleCommandSettings(const QJsonObject& capabilities)
{
    const QJsonArray features = capabilities.value(QStringLiteral("features")).toArray();
    const QJsonValue metadata = capabilities.value(QStringLiteral("mission_command_settings"));
    if (!features.contains(QJsonValue(QStringLiteral("mission_command_settings"))) || !metadata.isObject()) {
        return {};
    }
    const QJsonObject entries = metadata.toObject();
    const auto validDescriptor = [](const QJsonObject& descriptor, const QString& type, const QString& unit) {
        if (!hasKeys(descriptor, {QStringLiteral("type"), QStringLiteral("default"), QStringLiteral("min"),
                                  QStringLiteral("max"), QStringLiteral("unit"), QStringLiteral("required")}) ||
            descriptor.value(QStringLiteral("type")) != type ||
            descriptor.value(QStringLiteral("unit")) != unit ||
            !descriptor.value(QStringLiteral("required")).isBool()) {
            return false;
        }
        const auto numericFields = {QStringLiteral("default"), QStringLiteral("min"), QStringLiteral("max")};
        if (!std::ranges::all_of(numericFields, [&descriptor](const QString& field) {
                const QJsonValue value = descriptor.value(field);
                return value.isNull() || (value.isDouble() && std::isfinite(value.toDouble()));
            })) {
            return false;
        }
        const QJsonValue minimum = descriptor.value(QStringLiteral("min"));
        const QJsonValue maximum = descriptor.value(QStringLiteral("max"));
        const QJsonValue fallback = descriptor.value(QStringLiteral("default"));
        return (minimum.isNull() || maximum.isNull() || minimum.toDouble() <= maximum.toDouble()) &&
               (fallback.isNull() || ((minimum.isNull() || fallback.toDouble() >= minimum.toDouble()) &&
                                      (maximum.isNull() || fallback.toDouble() <= maximum.toDouble())));
    };
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const QString id = it.key();
        const QJsonObject entry = it.value().toObject();
        const QJsonObject settings = entry.value(QStringLiteral("settings")).toObject();
        const QJsonObject timeout = entry.value(QStringLiteral("timeout_s")).toObject();
        if (!supportedCommand(id) || !hasKeys(entry, {QStringLiteral("settings"), QStringLiteral("timeout_s")}) ||
            !entry.value(QStringLiteral("settings")).isObject() ||
            !validDescriptor(timeout, QStringLiteral("integer"), QStringLiteral("s")) ||
            timeout.value(QStringLiteral("default")) != QJsonValue(MAX_COMMAND_STEP_SECONDS) ||
            timeout.value(QStringLiteral("min")) != QJsonValue(1) ||
            timeout.value(QStringLiteral("max")) != QJsonValue(MAX_TIMED_STEP_SECONDS) ||
            timeout.value(QStringLiteral("required")) != QJsonValue(false)) {
            return {};
        }
        const QString key = commandSettingKey(id);
        if (key.isEmpty()) {
            if (!settings.isEmpty()) {
                return {};
            }
            continue;
        }
        const QJsonObject descriptor = settings.value(key).toObject();
        const bool heading = id == TURN_TO_HEADING;
        const bool orbit = id == orbitWaypoint;
        const QString unit = orbit ? QStringLiteral("s")
            : key == QStringLiteral("STEP_M") ? QStringLiteral("m") : QStringLiteral("deg");
        const QJsonValue fallback = heading ? QJsonValue(QJsonValue::Null)
            : QJsonValue(orbit ? 15 : id == changeAltitude ? 10 : id == QStringLiteral("copter/move_forward") ? 5
                         : id == QStringLiteral("copter/rotate_left") ? 20 : 1);
        const QJsonValue minimum = orbit ? QJsonValue(1) : heading ? QJsonValue(0) : QJsonValue(QJsonValue::Null);
        const QJsonValue maximum = orbit ? QJsonValue(MAX_TIMED_STEP_SECONDS)
            : heading ? QJsonValue(359) : QJsonValue(QJsonValue::Null);
        if (!hasKeys(settings, {key}) ||
            !validDescriptor(descriptor, orbit ? QStringLiteral("integer") : QStringLiteral("number"), unit) ||
            descriptor.value(QStringLiteral("default")) != fallback ||
            descriptor.value(QStringLiteral("required")) != QJsonValue(heading) ||
            descriptor.value(QStringLiteral("min")) != minimum || descriptor.value(QStringLiteral("max")) != maximum) {
            return {};
        }
    }
    return entries.toVariantMap();
}

bool commandNeedsSettings(const QJsonObject& action)
{
    const QString id = action.value(QStringLiteral("command_id")).toString();
    return action.contains(QStringLiteral("command_settings")) || action.contains(QStringLiteral("timeout_s")) ||
           (id != QStringLiteral("copter/rotate_north") && id != TURN_TO_HEADING);
}

bool validRuleNotification(const QJsonValue& value)
{
    const QJsonObject event = value.toObject();
    return event.value(QStringLiteral("type")) == QStringLiteral("notify") &&
           validId(event.value(QStringLiteral("rule_id")).toString()) &&
           validInteger(event.value(QStringLiteral("action_index")), 1, MAX_RULE_ACTIONS) &&
           validText(event.value(QStringLiteral("text")).toString(), 100);
}

bool validActiveArea(const QJsonObject& area)
{
    const QJsonValue advisory = area.value(QStringLiteral("advisory"));
    return validId(area.value(QStringLiteral("area_id")).toString()) &&
           validAreaName(area.value(QStringLiteral("name")).toString()) &&
           (advisory.isUndefined() || validText(advisory.toString(), 100));
}

bool validAreaName(const QString& name)
{
    return validText(name, 80);
}

QString validateMission(const QJsonObject& mission)
{
    const QString unsupported = unsupportedMission(mission);
    if (!unsupported.isEmpty()) {
        return unsupported;
    }
    const QString name = mission.value(QStringLiteral("name")).toString();
    if (name.isEmpty() || name != name.trimmed() || name.toUcs4().size() > 80 || name.front() == QChar(0xfeff) ||
        name.back() == QChar(0xfeff)) {
        return QObject::tr("Use a mission name with 1–80 characters and no surrounding whitespace.");
    }
    if (!name.isValidUtf16()) {
        return QObject::tr("Mission names must contain valid Unicode characters.");
    }
    for (const QChar character : name) {
        if (character.category() == QChar::Other_Control) {
            return QObject::tr("Mission names cannot contain control characters.");
        }
    }
    const QJsonValue route = mission.value(QStringLiteral("waypoints"));
    if (!route.isArray() || route.toArray().size() > 1000) {
        return QObject::tr("A route can contain at most 1000 waypoints.");
    }
    const QSet<QString> waypointKeys{QStringLiteral("id"), QStringLiteral("latitude_deg"),
                                     QStringLiteral("longitude_deg"), QStringLiteral("altitude_m"),
                                     QStringLiteral("acceptance_radius_m")};
    QHash<QString, int> waypointIndices;
    int index = 0;
    for (const QJsonValue point : route.toArray()) {
        ++index;
        const QJsonObject waypoint = point.toObject();
        const QStringList fields = waypoint.keys();
        const QString id = waypoint.value(QStringLiteral("id")).toString();
        const QUuid uuid(id);
        if (!point.isObject() || QSet<QString>(fields.begin(), fields.end()) != waypointKeys ||
            uuid.version() != QUuid::Random || uuid.variant() != QUuid::DCE ||
            uuid.toString(QUuid::WithoutBraces) != id || waypointIndices.contains(id)) {
            return QObject::tr("Waypoint %1 has unsupported fields or an invalid or repeated identity.").arg(index);
        }
        waypointIndices.insert(id, index - 1);
        for (const QString& field : {QStringLiteral("latitude_deg"), QStringLiteral("longitude_deg"),
                                     QStringLiteral("altitude_m"), QStringLiteral("acceptance_radius_m")}) {
            const QJsonValue value = waypoint.value(field);
            if (!value.isDouble() || !std::isfinite(value.toDouble())) {
                return QObject::tr("Waypoint %1 requires finite numeric values.").arg(index);
            }
        }
        if (std::abs(waypoint.value(QStringLiteral("latitude_deg")).toDouble()) > 90 ||
            std::abs(waypoint.value(QStringLiteral("longitude_deg")).toDouble()) > 180 ||
            waypoint.value(QStringLiteral("acceptance_radius_m")).toDouble() <= 0) {
            return QObject::tr("Waypoint %1 requires valid coordinates and a positive acceptance radius.").arg(index);
        }
    }
    const QJsonArray repeats = mission.value(QStringLiteral("repeat_sections")).toArray();
    if (repeats.size() > 500) {
        return QObject::tr("A mission can contain at most 500 repeat sections.");
    }
    QList<int> waypointPasses(index, 1);
    int totalVisits = index;
    for (const auto& value : repeats) {
        const QJsonObject repeat = value.toObject();
        const QString firstKey = QStringLiteral("first_waypoint_id");
        const QString lastKey = QStringLiteral("last_waypoint_id");
        const QString passesKey = QStringLiteral("passes");
        if (!hasKeys(repeat, {firstKey, lastKey, passesKey}) || !validInteger(repeat.value(passesKey), 2, 500)) {
            return QObject::tr("Choose two waypoints and enter 2–500 passes for each repeat section.");
        }
        const int first = waypointIndices.value(repeat.value(firstKey).toString(), -1);
        const int last = waypointIndices.value(repeat.value(lastKey).toString(), -1);
        if (first < 0 || first >= last) {
            return QObject::tr("Choose two waypoints in route order for each repeat section.");
        }
        const int passes = repeat.value(passesKey).toInt();
        for (int i = first; i <= last; ++i) {
            if (waypointPasses[i] != 1) {
                return QObject::tr("Repeat sections cannot overlap or share an endpoint.");
            }
            waypointPasses[i] = passes;
        }
        totalVisits += (last - first + 1) * (passes - 1);
        if (totalVisits > 1000) {
            return QObject::tr("A route can have at most 1000 waypoint visits including repeats.");
        }
    }
    const QJsonArray areas = mission.value(QStringLiteral("areas")).toArray();
    if (areas.size() > MAX_AREAS) {
        return QObject::tr("A mission can contain at most %1 areas.").arg(MAX_AREAS);
    }
    QSet<QString> checkedAreaIds;
    for (qsizetype i = 0; i < areas.size(); ++i) {
        const QJsonObject area = areas.at(i).toObject();
        const QString error = validateArea(area);
        if (!error.isEmpty()) {
            return QObject::tr("Area %1. %2").arg(i + 1).arg(error);
        }
        const QString id = area.value(QStringLiteral("id")).toString();
        if (checkedAreaIds.contains(id)) {
            return QObject::tr("Area %1 has a repeated identity.").arg(i + 1);
        }
        checkedAreaIds.insert(id);
    }
    const QJsonArray rules = mission.value(QStringLiteral("rules")).toArray();
    if (rules.size() > MAX_RULES) {
        return QObject::tr("A mission can contain at most %1 rules.").arg(MAX_RULES);
    }
    QSet<QString> ruleIds;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const QJsonObject rule = rules.at(i).toObject();
        const QString ruleError = validateRule(rule, route.toArray(), checkedAreaIds);
        if (!ruleError.isEmpty()) {
            return QObject::tr("Rule %1. %2").arg(i + 1).arg(ruleError);
        }
        const QString id = rule.value(QStringLiteral("id")).toString();
        if (ruleIds.contains(id)) {
            return QObject::tr("Rule %1 has a repeated identity.").arg(i + 1);
        }
        ruleIds.insert(id);
    }
    if (QJsonDocument(mission).toJson(QJsonDocument::Compact).size() > 262144) {
        return QObject::tr("The mission exceeds the DCLink document size limit.");
    }
    return {};
}
}  // namespace DCLinkMissionJson
