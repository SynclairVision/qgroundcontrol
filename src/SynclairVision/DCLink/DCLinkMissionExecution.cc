#include "DCLinkMissionEditor.h"

#include <algorithm>
#include <cmath>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QStringList>
#include <QtCore/QUuid>

#include "DCLinkMissionClient.h"
#include "DCLinkMissionJson.h"

namespace {
constexpr int RUN_STATUS_MAX_AGE_MS = 3500;
constexpr int RUN_STATUS_PRIORITY_AGE_MS = 2500;
constexpr int MAX_HISTORY_EVENTS = 8;
constexpr double MAX_EXACT_JSON_INTEGER = 9007199254740991.0;
const QString START = QStringLiteral("missions.start");
const QString RESUME = QStringLiteral("missions.resume");
const QString RESUME_PREVIEW = QStringLiteral("missions.resume_preview");
const QString CANCEL = QStringLiteral("missions.cancel");
const QString RUN_STATUS = QStringLiteral("missions.run_status");
const QString RUN_HISTORY = QStringLiteral("missions.run_history");
const QStringList ACTIVE_STATES = {QStringLiteral("queued"), QStringLiteral("starting"),
                                   QStringLiteral("running"), QStringLiteral("stopping")};
const QStringList TERMINAL_STATES = {QStringLiteral("completed"), QStringLiteral("canceled"),
                                     QStringLiteral("rejected"), QStringLiteral("interrupted"),
                                     QStringLiteral("failed")};

bool validUuid(const QVariant& value);

QString explainReason(const QString& reason, const QVariantMap& data = {})
{
    using Editor = DCLinkMissionEditor;
    if (reason == QStringLiteral("no_fly_area_contains_point") ||
        reason == QStringLiteral("no_fly_area_intersects_leg") ||
        reason == QStringLiteral("no_fly_command_uncertifiable") ||
        reason == QStringLiteral("no_fly_rtl_uncertifiable")) {
        const QJsonObject details = QJsonObject::fromVariantMap(data);
        const QString name = details.value(QStringLiteral("area_name")).toString();
        QString area = DCLinkMissionJson::validAreaName(name) ? Editor::tr("no-fly area “%1”").arg(name)
                                                             : Editor::tr("a no-fly area");
        if (validUuid(data.value(QStringLiteral("area_id")))) {
            area += QStringLiteral(" (%1)").arg(data.value(QStringLiteral("area_id")).toString());
        }
        const auto pointLabel = [](const QJsonObject& point) {
            const QString type = point.value(QStringLiteral("type")).toString();
            if (type == QStringLiteral("current_position")) {
                return Editor::tr("the current aircraft position");
            }
            const int number = point.value(QStringLiteral("waypoint_number")).toInt(-1);
            QString label = number >= 1 && number <= 1000 ? Editor::tr("waypoint %1").arg(number)
                                                          : Editor::tr("a planned point");
            if (type == QStringLiteral("finish_waypoint_one")) {
                label = Editor::tr("the final return to waypoint 1");
            }
            if (validUuid(point.value(QStringLiteral("waypoint_id")).toVariant())) {
                label += QStringLiteral(" (%1)").arg(point.value(QStringLiteral("waypoint_id")).toString());
            }
            const int visit = point.value(QStringLiteral("visit_number")).toInt(-1);
            return visit >= 1 && visit <= 1000 ? Editor::tr("%1, visit %2").arg(label).arg(visit) : label;
        };
        if (reason == QStringLiteral("no_fly_area_contains_point")) {
            return Editor::tr("Cannot start or continue: %1 is inside %2. Update the planned route.")
                .arg(pointLabel(details.value(QStringLiteral("blocked_point")).toObject()), area);
        }
        if (reason == QStringLiteral("no_fly_area_intersects_leg")) {
            const QJsonObject leg = details.value(QStringLiteral("blocked_leg")).toObject();
            return Editor::tr("Cannot start or continue: the planned leg from %1 to %2 crosses %3.")
                .arg(pointLabel(leg.value(QStringLiteral("from")).toObject()),
                     pointLabel(leg.value(QStringLiteral("to")).toObject()), area);
        }
        if (reason == QStringLiteral("no_fly_rtl_uncertifiable")) {
            return Editor::tr("Autopilot RTL cannot be checked against %1. Choose a checkable finish action.")
                .arg(area);
        }
        const QString command = details.value(QStringLiteral("command_id")).toString();
        const int ruleNumber = details.value(QStringLiteral("rule_number")).toInt(-1);
        const int actionIndex = details.value(QStringLiteral("action_index")).toInt(-1);
        QString rule = ruleNumber >= 1 && ruleNumber <= DCLinkMissionJson::MAX_RULES
            ? Editor::tr("rule %1").arg(ruleNumber) : Editor::tr("a rule");
        if (validUuid(data.value(QStringLiteral("rule_id")))) {
            rule += QStringLiteral(" (%1)").arg(data.value(QStringLiteral("rule_id")).toString());
        }
        if (actionIndex >= 1 && actionIndex <= DCLinkMissionJson::MAX_RULE_ACTIONS) {
            rule = Editor::tr("%1, step %2").arg(rule).arg(actionIndex);
        }
        return Editor::tr("Command %1 in %2 cannot be checked against %3, including backward movement.")
            .arg(DCLinkMissionJson::validCommandId(command) ? command : Editor::tr("movement"), rule, area);
    }
    if (reason == QStringLiteral("vehicle_unavailable") || reason == QStringLiteral("vehicle_heartbeat_unavailable")) {
        return Editor::tr("Waiting for the aircraft heartbeat.");
    }
    if (reason == QStringLiteral("unsupported_vehicle")) {
        return Editor::tr("Select a PX4 multicopter or an ArduPilot fixed-wing aircraft.");
    }
    if (reason == QStringLiteral("px4_backend_required")) {
        return Editor::tr("Set the DCLink Control backend to Auto and restart DCLink to use PX4 missions.");
    }
    if (reason == QStringLiteral("ardupilot_backend_required")) {
        return Editor::tr("Set the DCLink Control backend to Auto and restart DCLink to use Plane missions.");
    }
    if (reason == QStringLiteral("mission_aircraft_mismatch")) {
        if (data.value(QStringLiteral("expected_profile")).toString() == QStringLiteral("ardupilot_plane")) {
            return Editor::tr("This mission is set to ArduPilot Plane. Select that aircraft or edit Mission aircraft.");
        }
        return Editor::tr("This mission is set to PX4 Copter. Select that aircraft or edit Mission aircraft.");
    }
    if (reason == QStringLiteral("mission_aircraft_changed")) {
        return Editor::tr("The aircraft type changed. Review the selected mission and aircraft.");
    }
    if (reason == QStringLiteral("mission_plane_navigation_unsupported")) {
        return Editor::tr("For ArduPilot Plane, set this mission’s navigation backend to MAVLink.");
    }
    if (reason == QStringLiteral("mission_plane_finish_unsupported")) {
        return Editor::tr("For ArduPilot Plane, choose Hold / Loiter after the last waypoint.");
    }
    if (reason == QStringLiteral("mission_plane_no_fly_unsupported")) {
        return Editor::tr("ArduPilot Plane cannot start this mission because it contains no-fly areas.");
    }
    if (reason == QStringLiteral("mission_plane_step_unsupported")) {
        return Editor::tr("This step is unavailable on ArduPilot Plane. Review rule %1, step %2.")
            .arg(data.value(QStringLiteral("rule_number")).toInt())
            .arg(data.value(QStringLiteral("action_index")).toInt());
    }
    if (reason == QStringLiteral("mission_command_aircraft_mismatch")) {
        return Editor::tr("The connected aircraft cannot run the custom command in rule %1, step %2.")
            .arg(data.value(QStringLiteral("rule_number")).toInt())
            .arg(data.value(QStringLiteral("action_index")).toInt());
    }
    if (reason == QStringLiteral("mission_command_altitude_out_of_bounds")) {
        if (data.contains(QStringLiteral("rule_number"))) {
            return Editor::tr("The altitude change in rule %1, step %2 exceeds the Plane mission limits.")
                .arg(data.value(QStringLiteral("rule_number")).toInt())
                .arg(data.value(QStringLiteral("action_index")).toInt());
        }
        return Editor::tr("The command altitude exceeds the Plane mission limits.");
    }
    if (reason == QStringLiteral("mission_plane_guided_failed")) {
        return Editor::tr("DCLink could not confirm Guided mode on the aircraft.");
    }
    if (reason == QStringLiteral("mission_plane_waypoint_failed")) {
        return Editor::tr("DCLink could not confirm that the aircraft accepted the waypoint.");
    }
    if (reason == QStringLiteral("vehicle_disarmed") || reason == QStringLiteral("vehicle_not_airborne")) {
        return Editor::tr("The aircraft must already be armed and airborne.");
    }
    if (reason == QStringLiteral("home_unavailable") || reason == QStringLiteral("home_changed")) {
        return Editor::tr("Aircraft HOME is unavailable or has changed.");
    }
    if (reason == QStringLiteral("global_position_unavailable")) {
        return Editor::tr("Aircraft global position is unavailable.");
    }
    if (reason == QStringLiteral("requires_loiter_or_guided") ||
        (reason == QStringLiteral("flight_mode_changed") &&
         data.value(QStringLiteral("aircraft_profile")).toString() == QStringLiteral("ardupilot_plane"))) {
        return Editor::tr("Put the aircraft in Loiter or Guided mode.");
    }
    if (reason == QStringLiteral("requires_hold_or_position") || reason == QStringLiteral("flight_mode_changed")) {
        return Editor::tr("Put the aircraft in Hold or Position mode.");
    }
    if (reason == QStringLiteral("command_busy") || reason == QStringLiteral("command_changed")) {
        return Editor::tr("Another DCLink command is active or changing.");
    }
    if (reason == QStringLiteral("runtime_safety_active") || reason == QStringLiteral("graceful_exit_pending")) {
        return Editor::tr("DCLink is handling a safety action or shutdown.");
    }
    if (reason == QStringLiteral("mission_in_progress")) {
        return Editor::tr("A mission is already in progress.");
    }
    if (reason == QStringLiteral("resume_unavailable")) {
        return Editor::tr("The stopped mission is no longer available to continue.");
    }
    if (reason == QStringLiteral("resume_last_unavailable")) {
        return Editor::tr("No waypoint has been reached in this part of the route.");
    }
    if (reason == QStringLiteral("resume_target_changed")) {
        return Editor::tr("The rejoin waypoint changed. Preview the route again.");
    }
    if (reason == QStringLiteral("revision_conflict")) {
        return Editor::tr("The saved mission was edited. Start the new revision from the mission picker.");
    }
    if (reason == QStringLiteral("vehicle_mismatch")) {
        return Editor::tr("Select the aircraft connected to this DCLink.");
    }
    if (reason == QStringLiteral("gcs_heartbeat_unavailable")) {
        return Editor::tr("DCLink is waiting for the ground station heartbeat.");
    }
    if (reason == QStringLiteral("detection_model_unavailable")) {
        return Editor::tr("DCLink could not verify the camera model required by this mission.");
    }
    if (reason == QStringLiteral("detection_model_mismatch")) {
        const QString expected = data.value(QStringLiteral("expected_model")).toString();
        const QString active = data.value(QStringLiteral("active_model")).toString();
        return !DCLinkMissionJson::validDetectionModel(expected) || !DCLinkMissionJson::validDetectionModel(active)
            ? Editor::tr("The active camera model does not match this mission.")
            : Editor::tr("This mission needs camera model %1. The camera is using %2.").arg(expected, active);
    }
    if (reason == QStringLiteral("detection_class_mismatch")) {
        return Editor::tr("A saved camera class has changed. Review the detection rule in Plan.");
    }
    if (reason == QStringLiteral("external_control_lost") || reason == QStringLiteral("external_control_unavailable")) {
        return Editor::tr("Aircraft external control is unavailable.");
    }
    if (reason == QStringLiteral("waypoint_altitude_out_of_bounds")) {
        const int number = data.value(QStringLiteral("waypoint_number")).toInt();
        return number > 0 ? Editor::tr("Waypoint %1 is outside the flight altitude limits.").arg(number)
                          : Editor::tr("A waypoint is outside the flight altitude limits.");
    }
    if (reason == QStringLiteral("operator_cancel")) {
        return Editor::tr("Cancel requested");
    }
    if (reason == QStringLiteral("route_complete") || reason == QStringLiteral("safe_handoff")) {
        return data.value(QStringLiteral("aircraft_profile")).toString() == QStringLiteral("ardupilot_plane")
            ? Editor::tr("Waiting for Loiter") : Editor::tr("Waiting for Hold");
    }
    if (reason == QStringLiteral("mission_rtl_confirmed")) {
        return Editor::tr("Autopilot Return confirmed");
    }
    if (reason == QStringLiteral("mission_rtl_unconfirmed")) {
        return Editor::tr("Autopilot Return was not confirmed.");
    }
    if (reason == QStringLiteral("runtime_unavailable") || reason == QStringLiteral("start_expired")) {
        return Editor::tr("DCLink did not admit the mission in time.");
    }
    if (reason == QStringLiteral("run_not_found") || reason == QStringLiteral("run_finished")) {
        return Editor::tr("This mission run is no longer active.");
    }
    if (reason == QStringLiteral("command_start_failed")) {
        return Editor::tr("DCLink could not start the mission command.");
    }
    if (reason == QStringLiteral("mission_command_timeout")) {
        return Editor::tr("The mission command timed out.");
    }
    if (reason == QStringLiteral("mission_command_heading_unavailable")) {
        return Editor::tr("Aircraft heading is unavailable for the mission command.");
    }
    if (reason == QStringLiteral("mission_command_position_out_of_bounds")) {
        return Editor::tr("Aircraft position is outside the limits for the mission command.");
    }
    if (reason == QStringLiteral("mission_observation_timeout")) {
        return Editor::tr("The aircraft did not settle for loiter in time.");
    }
    if (reason == QStringLiteral("mission_observation_position_out_of_bounds")) {
        return Editor::tr("Aircraft position is outside the limits for observation.");
    }
    if (reason == QStringLiteral("mission_sighting_failed")) {
        return Editor::tr("DCLink could not save the sighting.");
    }
    if (reason == QStringLiteral("mission_image_unavailable")) {
        return Editor::tr("The onboard DigiView video is unavailable for image capture.");
    }
    if (reason == QStringLiteral("mission_image_timeout")) {
        return Editor::tr("Image capture timed out.");
    }
    if (reason == QStringLiteral("mission_image_failed")) {
        return Editor::tr("DCLink could not save the image.");
    }
    if (reason == QStringLiteral("command_ended")) {
        return Editor::tr("DCLink released the mission");
    }
    return reason.isEmpty() ? Editor::tr("Mission execution is unavailable.") : reason;
}

bool validUuid(const QVariant& value)
{
    const QString text = value.toString();
    const QUuid id(text);
    return id.version() == QUuid::Random && id.variant() == QUuid::DCE && text == id.toString(QUuid::WithoutBraces);
}

bool integral(const QJsonValue& field, double minimum, double maximum)
{
    const double value = field.toDouble();
    return field.isDouble() && value >= minimum && value <= maximum && std::floor(value) == value;
}

QString historyTime(const QJsonValue& elapsed)
{
    const qint64 seconds = elapsed.toInteger();
    return QStringLiteral("+%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

bool validObservation(const QJsonObject& event)
{
    const QString type = event.value(QStringLiteral("type")).toString();
    const QJsonValue ruleId = event.value(QStringLiteral("rule_id"));
    const QJsonValue actionIndex = event.value(QStringLiteral("action_index"));
    const QJsonValue latitude = event.value(QStringLiteral("latitude_deg"));
    const QJsonValue longitude = event.value(QStringLiteral("longitude_deg"));
    const QJsonValue altitude = event.value(QStringLiteral("altitude_m"));
    const QJsonValue visit = event.value(QStringLiteral("visit_number"));
    if (!DCLinkMissionJson::isObservationAction(type) || !validUuid(ruleId.toVariant()) ||
        !integral(actionIndex, 1, DCLinkMissionJson::MAX_RULE_ACTIONS) ||
        !integral(event.value(QStringLiteral("elapsed_s")), 0, MAX_EXACT_JSON_INTEGER) ||
        !latitude.isDouble() || !longitude.isDouble() || !altitude.isDouble() ||
        !std::isfinite(latitude.toDouble()) || std::abs(latitude.toDouble()) > 90 ||
        !std::isfinite(longitude.toDouble()) || std::abs(longitude.toDouble()) > 180 ||
        !std::isfinite(altitude.toDouble()) || (!visit.isUndefined() && !integral(visit, 1, 1000))) {
        return false;
    }

    if (type == QStringLiteral("observe")) {
        return integral(event.value(QStringLiteral("duration_s")), 1, DCLinkMissionJson::MAX_TIMED_STEP_SECONDS);
    }
    QString prefix = QStringLiteral("%1-%2").arg(ruleId.toString()).arg(actionIndex.toInt());
    if (!visit.isUndefined()) {
        prefix += QStringLiteral("-v%1").arg(visit.toInt());
    }
    if (type == QStringLiteral("capture_image")) {
        return event.value(QStringLiteral("image_name")) == prefix + QStringLiteral(".jpg");
    }
    const QJsonValue sightingName = event.value(QStringLiteral("sighting_name"));
    return sightingName.isUndefined() || sightingName == prefix + QStringLiteral(".json");
}

QVariantMap observationEntry(const QJsonObject& event)
{
    using Editor = DCLinkMissionEditor;
    const QString type = event.value(QStringLiteral("type")).toString();
    const QJsonValue elapsed = event.value(QStringLiteral("elapsed_s"));
    const QString location = Editor::tr("Aircraft at %1, %2")
        .arg(event.value(QStringLiteral("latitude_deg")).toDouble(), 0, 'f', 6)
        .arg(event.value(QStringLiteral("longitude_deg")).toDouble(), 0, 'f', 6);
    QString title;
    QString reason;
    if (type == QStringLiteral("capture_image")) {
        title = Editor::tr("Image saved");
        reason = event.value(QStringLiteral("image_name")).toString();
    } else if (type == QStringLiteral("observe")) {
        title = Editor::tr("Loiter complete");
        reason = Editor::tr("%1 s held").arg(event.value(QStringLiteral("duration_s")).toInt());
    } else {
        title = Editor::tr("Sighting marked");
        reason = Editor::tr("%1 m relative to Home").arg(event.value(QStringLiteral("altitude_m")).toDouble(),
                                                        0, 'g', 6);
    }
    return {{QStringLiteral("title"), title}, {QStringLiteral("location"), location},
            {QStringLiteral("reason"), reason}, {QStringLiteral("time"), historyTime(elapsed)},
            {QStringLiteral("elapsed_s"), elapsed.toVariant()}};
}

QString historyReason(const QJsonObject& event, bool matched)
{
    using Editor = DCLinkMissionEditor;
    const QString reason = event.value(QStringLiteral("reason")).toString();
    const QString area = event.value(QStringLiteral("area_name")).toString();
    const QJsonValue classId = event.value(QStringLiteral("class_id"));
    const QString classLabel = event.value(QStringLiteral("class_label")).toString();
    QString subject;
    if (!classLabel.isEmpty()) {
        subject = classLabel;
    } else if (!classId.isUndefined()) {
        subject = Editor::tr("class %1").arg(classId.toInt());
    }
    if (matched) {
        const QString detection = subject.isEmpty() ? Editor::tr("Camera detection matched")
                                                     : Editor::tr("Camera detected %1").arg(subject);
        if (reason == QStringLiteral("no_conditions")) {
            return Editor::tr("No conditions");
        }
        if (reason == QStringLiteral("detection_matched")) {
            return detection;
        }
        if (reason == QStringLiteral("area_matched") && !area.isEmpty()) {
            return Editor::tr("Inside %1").arg(area);
        }
        if (reason == QStringLiteral("detection_and_area_matched") && !area.isEmpty()) {
            return Editor::tr("%1 · inside %2").arg(detection, area);
        }
    } else {
        if (reason == QStringLiteral("no_recent_area_gps")) {
            return Editor::tr("No recent GPS fix for %1").arg(area);
        }
        if (reason == QStringLiteral("outside_area") && !area.isEmpty()) {
            return Editor::tr("Outside %1").arg(area);
        }
        if (reason == QStringLiteral("no_detection")) {
            return subject.isEmpty() ? Editor::tr("No recent camera detection")
                                     : Editor::tr("No recent camera detection of %1").arg(subject);
        }
        if (reason == QStringLiteral("class_not_detected") && !subject.isEmpty()) {
            return Editor::tr("Camera saw other classes, but no %1").arg(subject);
        }
        if (reason == QStringLiteral("progress_not_reached")) {
            return Editor::tr("Leg ended before reaching this point");
        }
    }
    return {};
}

QVariantMap historyEntry(const QJsonObject& event, int waypointCount)
{
    using Editor = DCLinkMissionEditor;
    const QJsonValue waypoint = event.value(QStringLiteral("waypoint_number"));
    const QJsonValue rule = event.value(QStringLiteral("rule_number"));
    const QJsonValue elapsed = event.value(QStringLiteral("elapsed_s"));
    const QJsonValue percent = event.value(QStringLiteral("percent"));
    const QJsonValue classId = event.value(QStringLiteral("class_id"));
    const QJsonValue classLabel = event.value(QStringLiteral("class_label"));
    const QJsonValue area = event.value(QStringLiteral("area_name"));
    const QString trigger = event.value(QStringLiteral("trigger")).toString();
    const QString outcome = event.value(QStringLiteral("outcome")).toString();
    const bool arrival = trigger == QStringLiteral("waypoint_reached");
    const bool legStart = trigger == QStringLiteral("leg_started");
    const bool legProgress = trigger == QStringLiteral("leg_progress");
    const bool matched = outcome == QStringLiteral("matched");
    if ((!arrival && !legStart && !legProgress) || (!matched && outcome != QStringLiteral("skipped")) ||
        !integral(waypoint, 1, waypointCount - (arrival ? 0 : 1)) ||
        !integral(rule, 1, DCLinkMissionJson::MAX_RULES) || !integral(elapsed, 0, MAX_EXACT_JSON_INTEGER) ||
        (!percent.isUndefined() && (!legProgress || !integral(percent, 0, 100))) ||
        (!classId.isUndefined() && !integral(classId, 0, 32767)) ||
        (!classLabel.isUndefined() &&
         (classId.isUndefined() || !DCLinkMissionJson::validDetectionClassLabel(classLabel.toString()))) ||
        (!area.isUndefined() && !DCLinkMissionJson::validAreaName(area.toString()))) {
        return {};
    }
    const QString reason = historyReason(event, matched);
    if (reason.isEmpty()) {
        return {};
    }
    const int from = waypoint.toInt();
    QString location;
    if (arrival) {
        location = Editor::tr("Waypoint %1").arg(from);
    } else if (legStart) {
        location = Editor::tr("Start of leg %1 → %2").arg(from).arg(from + 1);
    } else if (percent.isUndefined()) {
        location = Editor::tr("Anywhere on leg %1 → %2").arg(from).arg(from + 1);
    } else {
        location = Editor::tr("%1% of leg %2 → %3").arg(percent.toInt()).arg(from).arg(from + 1);
    }
    return {{QStringLiteral("title"), (matched ? Editor::tr("Rule %1 matched") : Editor::tr("Rule %1 skipped"))
                 .arg(rule.toInt())},
            {QStringLiteral("location"), location}, {QStringLiteral("reason"), reason},
            {QStringLiteral("time"), historyTime(elapsed)}, {QStringLiteral("elapsed_s"), elapsed.toVariant()}};
}

bool launchable(const QVariantMap& record)
{
    const QJsonObject json = QJsonObject::fromVariantMap(record);
    return json.value(QStringLiteral("schema_version")) == QJsonValue(DCLinkMissionJson::SCHEMA_VERSION) &&
           integral(json.value(QStringLiteral("waypoint_count")), 1, 1000);
}

bool validRun(const QVariantMap& run)
{
    const QJsonObject json = QJsonObject::fromVariantMap(run);
    const QString state = json.value(QStringLiteral("state")).toString();
    const QJsonValue count = json.value(QStringLiteral("waypoint_count"));
    const QJsonValue reached = json.value(QStringLiteral("waypoints_reached"));
    const QJsonValue waypoint = json.value(QStringLiteral("waypoint_id"));
    const QJsonValue routeCount = json.value(QStringLiteral("route_waypoint_count"));
    const QJsonValue routeNumber = json.value(QStringLiteral("route_waypoint_number"));
    const QJsonValue repeatValue = json.value(QStringLiteral("repeat"));
    const QJsonValue resumable = json.value(QStringLiteral("resumable"));
    const QJsonValue resumeSource = json.value(QStringLiteral("resume_run_id"));
    if ((!resumable.isUndefined() && (!resumable.isBool() ||
         (resumable.toBool() && state != QStringLiteral("canceled") && state != QStringLiteral("interrupted")))) ||
         (!resumeSource.isUndefined() && !validUuid(resumeSource.toVariant()))) {
        return false;
    }
    if (routeCount.isUndefined() && (!routeNumber.isUndefined() || !repeatValue.isUndefined())) {
        return false;
    }
    if (!routeCount.isUndefined() && (!integral(routeCount, 2, count.toDouble() - 1) ||
        (reached == count ? !routeNumber.isUndefined() : !integral(routeNumber, 1, routeCount.toDouble())))) {
        return false;
    }
    if (!repeatValue.isUndefined()) {
        const QJsonObject repeat = repeatValue.toObject();
        const QJsonValue first = repeat.value(QStringLiteral("first_waypoint"));
        const QJsonValue last = repeat.value(QStringLiteral("last_waypoint"));
        const QJsonValue passes = repeat.value(QStringLiteral("passes"));
        if (!routeNumber.isDouble() || !integral(first, 1, routeNumber.toDouble()) ||
            !integral(last, first.toDouble() + 1, routeCount.toDouble()) || last.toDouble() < routeNumber.toDouble() ||
            !integral(passes, 2, 500) || !integral(repeat.value(QStringLiteral("pass")), 1, passes.toDouble())) {
            return false;
        }
    }
    return validUuid(run.value(QStringLiteral("run_id"))) && validUuid(run.value(QStringLiteral("start_request_id"))) &&
           validUuid(run.value(QStringLiteral("mission_id"))) &&
           integral(json.value(QStringLiteral("revision")), 1, 4294967295.0) &&
           json.value(QStringLiteral("name")).isString() &&
           integral(json.value(QStringLiteral("vehicle_system_id")), 1, 255) &&
           (ACTIVE_STATES.contains(state) || TERMINAL_STATES.contains(state)) &&
           integral(count, 1, 1000) && integral(reached, 0, count.toDouble()) &&
           (count == reached ? waypoint.isNull() : validUuid(waypoint.toVariant()));
}

bool matchesStart(const QVariantMap& run, const QVariantMap& pending)
{
    const QVariantMap payload = pending.value(QStringLiteral("payload")).toMap();
    return (pending.value(QStringLiteral("action")) != RESUME ||
            run.value(QStringLiteral("resume_run_id")) == payload.value(QStringLiteral("run_id"))) &&
           run.value(QStringLiteral("start_request_id")) == pending.value(QStringLiteral("request_id")) &&
           run.value(QStringLiteral("mission_id")) == payload.value(QStringLiteral("mission_id")) &&
           run.value(QStringLiteral("revision")).toUInt() == payload.value(QStringLiteral("revision")).toUInt() &&
           run.value(QStringLiteral("vehicle_system_id")).toInt() ==
               payload.value(QStringLiteral("vehicle_system_id")).toInt();
}
}  // namespace

bool DCLinkMissionEditor::executionSupported() const
{
    const QStringList operations = _client->capabilities().value(QStringLiteral("operations")).toStringList();
    return operations.contains(START) && operations.contains(RUN_STATUS);
}

bool DCLinkMissionEditor::catalogReady() const
{
    return fresh() && _reviewedCatalog && _catalogEndpoint == _endpoint();
}

QVariantList DCLinkMissionEditor::launchEntries() const
{
    QVariantList entries;
    if (!catalogReady()) {
        return entries;
    }
    QMap<QString, int> names;
    for (const QVariant& item : _catalog) {
        ++names[item.toMap().value(QStringLiteral("name")).toString()];
    }
    for (const QVariant& item : _catalog) {
        QVariantMap record = item.toMap();
        if (!launchable(record)) {
            continue;
        }
        QString label = record.value(QStringLiteral("name")).toString();
        if (names.value(label) > 1) {
            label = tr("%1 · %2").arg(label, record.value(QStringLiteral("mission_id")).toString().left(8));
        }
        const QString revision = record.value(QStringLiteral("revision")).toString();
        record.insert(QStringLiteral("label"), tr("%1 · r%2").arg(label, revision));
        entries.append(record);
    }
    return entries;
}

bool DCLinkMissionEditor::executionReviewRequired() const
{
    const QString action = _pendingMutation.value(QStringLiteral("action")).toString();
    return action == START || action == RESUME || action == CANCEL ||
           (_pendingMutation.isEmpty() && _runLostOnRestart());
}

bool DCLinkMissionEditor::_executionStatusFresh() const
{
    return _client->available() && _executionEndpoint == _endpoint() &&
           _executionServiceSession == _client->serviceSession() && _runReportAge.isValid() &&
           _runReportAge.elapsed() < RUN_STATUS_MAX_AGE_MS;
}

bool DCLinkMissionEditor::_runFresh() const
{
    return _executionStatusFresh() && _runEndpoint == _endpoint() &&
           _runServiceSession == _client->serviceSession();
}

bool DCLinkMissionEditor::_runLostOnRestart() const
{
    // A fresh report with a run would already have replaced this one in _receiveRunStatus.
    return _executionStatusFresh() && _runEndpoint == _executionEndpoint &&
           _runServiceSession != _executionServiceSession &&
           ACTIVE_STATES.contains(_run.value(QStringLiteral("state")).toString());
}

int DCLinkMissionEditor::executionVehicleId() const
{
    return _executionStatusFresh() ? _executionStatus.value(QStringLiteral("vehicle_system_id")).toInt() : 0;
}

QString DCLinkMissionEditor::activeDetectionModel() const
{
    const QString model = _executionStatus.value(QStringLiteral("detection_model")).toString();
    return _executionStatusFresh() && DCLinkMissionJson::validDetectionModel(model) ? model : QString();
}

QString DCLinkMissionEditor::missionDetectionReason(const QVariantMap& metadata, const QString& activeModel) const
{
    const QJsonValue models = QJsonObject::fromVariantMap(metadata).value(QStringLiteral("detection_models"));
    if (models.isUndefined() || (models.isArray() && models.toArray().isEmpty())) {
        return {};
    }
    const QJsonArray entries = models.toArray();
    if (!models.isArray() || entries.size() > DCLinkMissionJson::MAX_RULES ||
        std::ranges::any_of(entries, [](const QJsonValue& entry) {
            return !DCLinkMissionJson::validDetectionModel(entry.toString());
        })) {
        return tr("DCLink returned an invalid camera model requirement. Refresh the mission list.");
    }
    if (entries.size() > 1) {
        return tr("This mission requires several camera models. Use one model in the detection rules.");
    }
    if (activeModel.isEmpty()) {
        return explainReason(QStringLiteral("detection_model_unavailable"));
    }
    const QString expected = entries.first().toString();
    return expected == activeModel ? QString() : explainReason(QStringLiteral("detection_model_mismatch"), {
        {QStringLiteral("expected_model"), expected}, {QStringLiteral("active_model"), activeModel}});
}

QString DCLinkMissionEditor::startReason() const
{
    if (reviewRequired() || executionReviewRequired()) {
        return tr("Review the mission status first.");
    }
    if (!_storageError.isEmpty()) {
        return _storageError;
    }
    if (busy()) {
        return tr("Waiting for DCLink…");
    }
    if (!catalogReady()) {
        return tr("Refresh the DCLink mission list.");
    }
    if (!executionSupported()) {
        return tr("This DCLink does not support mission execution.");
    }
    if (!_executionStatusFresh()) {
        return tr("Waiting for mission status…");
    }
    if (ACTIVE_STATES.contains(_run.value(QStringLiteral("state")).toString()) && _runFresh()) {
        return tr("A mission is already in progress.");
    }
    if (!_executionStatus.value(QStringLiteral("ready")).toBool()) {
        return explainReason(_executionStatus.value(QStringLiteral("reason")).toString(), _executionStatus);
    }
    return {};
}

QString DCLinkMissionEditor::runId() const
{
    return _runFresh() ? _run.value(QStringLiteral("run_id")).toString() : QString();
}

QString DCLinkMissionEditor::runText() const
{
    if (_run.isEmpty() || _runEndpoint != _endpoint()) {
        return {};
    }
    if (!_runFresh()) {
        return tr("Mission status unknown · refresh DCLink");
    }
    const QString state = _run.value(QStringLiteral("state")).toString();
    const QString reason = _run.value(QStringLiteral("reason")).toString();
    const int reached = _run.value(QStringLiteral("waypoints_reached")).toInt();
    const int count = _run.value(QStringLiteral("waypoint_count")).toInt();
    QString details;
    if (state == QStringLiteral("queued") || state == QStringLiteral("starting")) {
        details = tr("Starting");
    } else if (state == QStringLiteral("running") && reason == QStringLiteral("mission_rtl_pending")) {
        details = tr("Waiting for autopilot Return");
    } else if (state == QStringLiteral("running") && reason == QStringLiteral("mission_returning_to_waypoint_one")) {
        details = tr("Returning to waypoint 1");
    } else if (state == QStringLiteral("running")) {
        const int routeNumber = _run.value(QStringLiteral("route_waypoint_number"), reached + 1).toInt();
        const int routeCount = _run.value(QStringLiteral("route_waypoint_count"), count).toInt();
        details = tr("Waypoint %1/%2").arg(routeNumber).arg(routeCount);
        const QVariantMap repeat = _run.value(QStringLiteral("repeat")).toMap();
        if (!repeat.isEmpty()) {
            details = tr("%1 · repeat %2–%3 · pass %4/%5")
                          .arg(details)
                          .arg(repeat.value(QStringLiteral("first_waypoint")).toInt())
                          .arg(repeat.value(QStringLiteral("last_waypoint")).toInt())
                          .arg(repeat.value(QStringLiteral("pass")).toInt())
                          .arg(repeat.value(QStringLiteral("passes")).toInt());
        }
        const QJsonObject event = QJsonObject::fromVariantMap(_run.value(QStringLiteral("rule_event")).toMap());
        const QJsonValue type = event.value(QStringLiteral("type"));
        const QJsonValue remaining = event.value(QStringLiteral("remaining_s"));
        if (validUuid(event.value(QStringLiteral("rule_id")).toVariant()) &&
            integral(event.value(QStringLiteral("action_index")), 1, DCLinkMissionJson::MAX_RULE_ACTIONS)) {
            if (type == QStringLiteral("wait") && integral(remaining, 0, DCLinkMissionJson::MAX_TIMED_STEP_SECONDS)) {
                details = tr("Waiting · %1 s · %2").arg(remaining.toInt()).arg(details);
            } else if (type == QStringLiteral("observe") &&
                       integral(remaining, 0, qint64(DCLinkMissionJson::MAX_TIMED_STEP_SECONDS) + 10)) {
                details = tr("Loitering · %1 s · %2").arg(remaining.toInteger()).arg(details);
            } else if (type == QStringLiteral("mark_sighting") && integral(remaining, 0, 3)) {
                details = tr("Marking sighting · %1").arg(details);
            } else if (type == QStringLiteral("capture_image") && integral(remaining, 0, 8)) {
                details = tr("Capturing image · %1").arg(details);
            } else if (type == QStringLiteral("command") &&
                       integral(remaining, 0, 2 * qint64(DCLinkMissionJson::MAX_TIMED_STEP_SECONDS))) {
                const QString id = event.value(QStringLiteral("command_id")).toString();
                if (DCLinkMissionJson::validCommandId(id)) {
                    QString label = tr("Mission command");
                    const QJsonObject capabilities = fresh() ? QJsonObject::fromVariantMap(_client->capabilities())
                                                             : QJsonObject{};
                    for (const QVariant& value : DCLinkMissionJson::compatibleCommands(capabilities)) {
                        const QVariantMap command = value.toMap();
                        if (command.value(QStringLiteral("id")).toString() == id) {
                            label = command.value(QStringLiteral("label")).toString();
                            break;
                        }
                    }
                    const QJsonObject settings = event.value(QStringLiteral("command_settings")).toObject();
                    const QJsonValue heading = event.value(QStringLiteral("heading_deg")).isUndefined()
                        ? settings.value(QStringLiteral("heading_deg")) : event.value(QStringLiteral("heading_deg"));
                    if (id == DCLinkMissionJson::TURN_TO_HEADING && integral(heading, 0, 359)) {
                        label = tr("Turning to %1°").arg(heading.toInt());
                    } else if (id == QStringLiteral("plane/orbit_waypoint")) {
                        label = tr("Orbiting waypoint");
                    } else if (id == QStringLiteral("plane/change_altitude")) {
                        label = tr("Changing altitude");
                    }
                    details = tr("%1 · %2 s · %3").arg(label).arg(remaining.toInteger()).arg(details);
                }
            }
        }
    } else if (state == QStringLiteral("completed")) {
        if (reason == QStringLiteral("mission_rtl_confirmed")) {
            details = tr("Completed · RTL handed off");
        } else {
            details = _run.value(QStringLiteral("aircraft_profile")).toString() == QStringLiteral("ardupilot_plane")
                ? tr("Completed · Loiter") : tr("Completed · Hold");
        }
    } else if (state == QStringLiteral("canceled")) {
        details = tr("Canceled");
    } else {
        details = explainReason(reason, _run);
        if (state != QStringLiteral("stopping")) {
            details = tr("Stopped · %1").arg(details);
        }
    }
    return tr("%1 · %2 · r%3").arg(details, _run.value(QStringLiteral("name")).toString(),
                                   _run.value(QStringLiteral("revision")).toString());
}

QString DCLinkMissionEditor::ruleNotification() const
{
    if (!_runFresh()) {
        return {};
    }
    const QJsonValue event = QJsonValue::fromVariant(_run.value(QStringLiteral("last_notification")));
    if (!DCLinkMissionJson::validRuleNotification(event)) {
        return {};
    }
    return tr("Mission message · %1").arg(event.toObject().value(QStringLiteral("text")).toString());
}

QString DCLinkMissionEditor::recentRuleNotification() const
{
    return _ruleNotificationAge.isValid() && _ruleNotificationAge.elapsed() < 8000 ? ruleNotification() : QString();
}

QStringList DCLinkMissionEditor::activeAreaLabels() const
{
    const QJsonValue field = QJsonValue::fromVariant(_run.value(QStringLiteral("active_areas")));
    if (!_runFresh() || _run.value(QStringLiteral("state")).toString() != QStringLiteral("running") ||
        !field.isArray() || field.toArray().size() > DCLinkMissionJson::MAX_AREAS) {
        return {};
    }
    QStringList labels;
    for (const auto& value : field.toArray()) {
        const QJsonObject area = value.toObject();
        if (!DCLinkMissionJson::validActiveArea(area)) {
            return {};
        }
        const QString name = area.value(QStringLiteral("name")).toString();
        const QString advisory = area.value(QStringLiteral("advisory")).toString();
        labels.append(advisory.isEmpty() ? tr("Inside %1").arg(name) : tr("%1 · %2").arg(name, advisory));
    }
    return labels;
}

QString DCLinkMissionEditor::flightRunText() const
{
    if (executionReviewRequired()) {
        if (_pendingMutation.isEmpty()) {
            return tr("Review mission status after DCLink restart");
        }
        return busy() ? tr("Sending mission request…") : tr("Mission command outcome unknown");
    }
    return ACTIVE_STATES.contains(_run.value(QStringLiteral("state")).toString()) ? runText() : QString();
}

bool DCLinkMissionEditor::canCancelRun() const
{
    const QString state = _run.value(QStringLiteral("state")).toString();
    return !busy() && !reviewRequired() && _storageError.isEmpty() && _runFresh() &&
           _client->capabilities().value(QStringLiteral("operations")).toStringList().contains(CANCEL) &&
           ACTIVE_STATES.contains(state) && state != QStringLiteral("stopping");
}

bool DCLinkMissionEditor::canResumeRun() const
{
    const QStringList operations = _client->capabilities().value(QStringLiteral("operations")).toStringList();
    return !busy() && !reviewRequired() && !executionReviewRequired() && _storageError.isEmpty() && _runFresh() &&
           _run.value(QStringLiteral("resumable")).toBool() && _executionStatus.value(QStringLiteral("ready")).toBool() &&
           executionVehicleId() == _run.value(QStringLiteral("vehicle_system_id")).toInt() &&
           operations.contains(RESUME) && operations.contains(RESUME_PREVIEW);
}

QVariantMap DCLinkMissionEditor::resumePreview() const
{
    return canResumeRun() && _resumePreview.value(QStringLiteral("run_id")).toString() == runId()
        ? _resumePreview : QVariantMap();
}

QVariantMap DCLinkMissionEditor::_resumePayload(const QString& mode) const
{
    return {{QStringLiteral("run_id"), runId()}, {QStringLiteral("mode"), mode},
            {QStringLiteral("mission_id"), _run.value(QStringLiteral("mission_id"))},
            {QStringLiteral("revision"), _run.value(QStringLiteral("revision"))},
            {QStringLiteral("vehicle_system_id"), executionVehicleId()}};
}

void DCLinkMissionEditor::loadResumePreview(const QString& mode)
{
    if (!canResumeRun() || (mode != QStringLiteral("next") && mode != QStringLiteral("last") &&
                            mode != QStringLiteral("closest"))) {
        return;
    }
    _resumePreview.clear();
    _resumeMode = mode;
    _error.clear();
    _send(RESUME_PREVIEW, _resumePayload(mode), QStringLiteral("resume_preview"));
    emit changed();
}

void DCLinkMissionEditor::clearResumePreview()
{
    _resumeMode.clear();
    _resumePreview.clear();
    emit changed();
}

void DCLinkMissionEditor::_receiveResumePreview(const QString& code, const QVariantMap& data)
{
    if (_resumeMode.isEmpty() || !canResumeRun()) {
        emit changed();
        return;
    }
    const QJsonObject preview = QJsonObject::fromVariantMap(data);
    const auto coordinate = [&](const QString& name, double limit) {
        const QJsonValue value = preview.value(name);
        return value.isDouble() && std::isfinite(value.toDouble()) && std::abs(value.toDouble()) <= limit;
    };
    const QJsonValue pass = preview.value(QStringLiteral("pass_number"));
    if (code == QStringLiteral("ok") && data.value(QStringLiteral("run_id")).toString() == runId() &&
        data.value(QStringLiteral("mode")).toString() == _resumeMode &&
        integral(preview.value(QStringLiteral("visit_number")), 1, 1000) &&
        integral(preview.value(QStringLiteral("waypoint_number")), 1, 1000) &&
        integral(preview.value(QStringLiteral("skipped_visits")), 0, 999) &&
        (pass.isUndefined() || (integral(preview.value(QStringLiteral("passes")), 2, 500) &&
                                integral(pass, 1, preview.value(QStringLiteral("passes")).toDouble()))) &&
        coordinate(QStringLiteral("latitude_deg"), 90) && coordinate(QStringLiteral("longitude_deg"), 180) &&
        coordinate(QStringLiteral("from_latitude_deg"), 90) && coordinate(QStringLiteral("from_longitude_deg"), 180) &&
        preview.value(QStringLiteral("altitude_m")).isDouble()) {
        _resumePreview = data;
        _resumePreview.insert(QStringLiteral("vehicle_system_id"), executionVehicleId());
    } else {
        _error = code == QStringLiteral("ok") ? tr("DCLink returned an invalid rejoin preview.")
                                             : explainReason(data.value(QStringLiteral("reason")).toString(), data);
    }
    emit changed();
}

void DCLinkMissionEditor::resumeMission()
{
    const QVariantMap preview = resumePreview();
    if (preview.isEmpty()) {
        return;
    }
    QVariantMap payload = _resumePayload(preview.value(QStringLiteral("mode")).toString());
    payload.insert(QStringLiteral("visit_number"), preview.value(QStringLiteral("visit_number")));
    clearResumePreview();
    _mutate(RESUME, payload);
}

bool DCLinkMissionEditor::runHistoryAvailable() const
{
    return _client->available() && !_run.isEmpty() && _runEndpoint == _endpoint() &&
           _runServiceSession == _client->serviceSession() &&
           _client->capabilities().value(QStringLiteral("operations")).toStringList().contains(RUN_HISTORY);
}

bool DCLinkMissionEditor::canLoadRunHistory() const
{
    return runHistoryAvailable() && !runId().isEmpty() && !busy() && _runHistoryRequest.isEmpty();
}

QString DCLinkMissionEditor::runHistoryStatus() const
{
    if (!_runHistoryRequest.isEmpty()) {
        return tr("Loading run history…");
    }
    if (runId().isEmpty()) {
        return tr("Refresh mission status to update the history.");
    }
    if (_runHistoryFailed) {
        return tr("Could not update the history. Try again.");
    }
    if (!_runHistoryLoaded) {
        return {};
    }
    if (_runHistory.isEmpty()) {
        return tr("No rule decisions yet.");
    }
    return _runHistoryOmitted ? tr("%n earlier rule decision(s) omitted.", nullptr, _runHistoryOmitted) : QString();
}

QVariantList DCLinkMissionEditor::runHistory() const
{
    return runHistoryAvailable() ? _runHistory : QVariantList{};
}

QVariantMap DCLinkMissionEditor::lastSighting() const
{
    if (!_runFresh()) {
        return {};
    }
    const QJsonObject event = QJsonObject::fromVariantMap(_run.value(QStringLiteral("last_sighting")).toMap());
    if (event.value(QStringLiteral("type")) != QStringLiteral("mark_sighting") || !validObservation(event)) {
        return {};
    }
    return {{QStringLiteral("latitude"), event.value(QStringLiteral("latitude_deg")).toDouble()},
            {QStringLiteral("longitude"), event.value(QStringLiteral("longitude_deg")).toDouble()},
            {QStringLiteral("vehicleSystemId"), _run.value(QStringLiteral("vehicle_system_id")).toInt()}};
}

void DCLinkMissionEditor::loadRunHistory()
{
    if (canLoadRunHistory()) {
        _runHistoryFor = runId();
        _runHistoryRequest = _client->request(RUN_HISTORY, {{QStringLiteral("run_id"), _runHistoryFor}});
        _runHistoryFailed = _runHistoryRequest.isEmpty();
        emit changed();
    }
}

void DCLinkMissionEditor::startMission(const QString& savedId, quint32 savedRevision, int vehicleId,
                                       const QString& session)
{
    const auto selected = std::ranges::find_if(_catalog, [&](const QVariant& item) {
        const QVariantMap record = item.toMap();
        return record.value(QStringLiteral("mission_id")).toString() == savedId &&
               record.value(QStringLiteral("revision")).toUInt() == savedRevision && launchable(record);
    });
    if (!startReason().isEmpty() || selected == _catalog.cend() || session != _client->serviceSession() ||
        vehicleId < 1 || vehicleId != executionVehicleId()) {
        _error = tr("The mission, connection or aircraft changed. Check readiness and confirm Start again.");
        emit changed();
        return;
    }
    const QString detectionReason = missionDetectionReason(selected->toMap(), activeDetectionModel());
    if (!detectionReason.isEmpty()) {
        _error = detectionReason;
        emit changed();
        return;
    }
    _mutate(START, {{QStringLiteral("mission_id"), savedId}, {QStringLiteral("revision"), savedRevision},
                    {QStringLiteral("vehicle_system_id"), vehicleId}});
}

void DCLinkMissionEditor::cancelRun(const QString& expectedRunId)
{
    if (canCancelRun() && runId() == expectedRunId) {
        _mutate(CANCEL, {{QStringLiteral("run_id"), expectedRunId}});
    }
}

void DCLinkMissionEditor::_pollRunStatus()
{
    if (!_runHistoryRequest.isEmpty() && _runReportAge.isValid() &&
        _runReportAge.elapsed() >= RUN_STATUS_PRIORITY_AGE_MS) {
        _client->cancelRequest();
    }
    if (_runReportAge.isValid() && _runReportAge.elapsed() >= RUN_STATUS_MAX_AGE_MS) {
        _runReportAge.invalidate();
        emit changed();
    }
    if (executionSupported() && _client->available() && !_client->busy() && _requestId.isEmpty()) {
        _runRequestAge.start();
        _runStatusRequest = _client->request(RUN_STATUS, {});
    }
}

void DCLinkMissionEditor::_receiveRunHistory(const QVariantMap& result)
{
    _runHistoryRequest.clear();
    if (!runHistoryAvailable() || _runHistoryFor != _run.value(QStringLiteral("run_id")).toString()) {
        emit changed();
        return;
    }
    const QJsonObject data = QJsonObject::fromVariantMap(result.value(QStringLiteral("data")).toMap());
    const QJsonValue eventsValue = data.value(QStringLiteral("events"));
    const QJsonArray events = eventsValue.toArray();
    const QJsonValue omitted = data.value(QStringLiteral("omitted"));
    const QJsonValue observationsValue = data.value(QStringLiteral("observations"));
    const QJsonArray observations = observationsValue.toArray();
    const int visitCount = _run.value(QStringLiteral("waypoint_count")).toInt();
    const bool repeats = _run.contains(QStringLiteral("route_waypoint_count"));
    const int waypointCount = _run.value(QStringLiteral("route_waypoint_count"), visitCount).toInt();
    const int decisionLimit = DCLinkMissionJson::MAX_RULES * (repeats ? visitCount : 1);
    bool valid = result.value(QStringLiteral("result")) == QStringLiteral("ok") &&
                 data.value(QStringLiteral("run_id")) == _runHistoryFor && eventsValue.isArray() &&
                 events.size() <= MAX_HISTORY_EVENTS &&
                 (observationsValue.isUndefined() ||
                  (observationsValue.isArray() && observations.size() <= MAX_HISTORY_EVENTS)) &&
                 integral(omitted, 0, decisionLimit - events.size());
    QVariantList history;
    QSet<int> ruleNumbers;
    double lastElapsed = -1;
    for (const QJsonValue& value : events) {
        if (!valid) {
            break;
        }
        const QJsonObject event = value.toObject();
        const QVariantMap entry = historyEntry(event, waypointCount);
        const int ruleNumber = event.value(QStringLiteral("rule_number")).toInt();
        const double elapsed = event.value(QStringLiteral("elapsed_s")).toDouble();
        valid = !entry.isEmpty() && (repeats || !ruleNumbers.contains(ruleNumber)) && elapsed >= lastElapsed;
        ruleNumbers.insert(ruleNumber);
        lastElapsed = elapsed;
        history.prepend(entry);
    }
    lastElapsed = -1;
    for (const QJsonValue& value : observations) {
        if (!valid) {
            break;
        }
        const QJsonObject event = value.toObject();
        const double elapsed = event.value(QStringLiteral("elapsed_s")).toDouble();
        valid = validObservation(event) && elapsed >= lastElapsed;
        if (valid) {
            history.prepend(observationEntry(event));
        }
        lastElapsed = elapsed;
    }
    if (valid) {
        std::stable_sort(history.begin(), history.end(), [](const QVariant& left, const QVariant& right) {
            const QString elapsed = QStringLiteral("elapsed_s");
            return left.toMap().value(elapsed).toDouble() > right.toMap().value(elapsed).toDouble();
        });
        _runHistory = history;
        _runHistoryOmitted = omitted.toInt();
        _runHistoryLoaded = true;
    }
    _runHistoryFailed = !valid;
    emit changed();
}

void DCLinkMissionEditor::_receiveRunStatus(const QVariantMap& data)
{
    const QVariantMap run = data.value(QStringLiteral("run")).toMap();
    const QVariantMap execution = data.value(QStringLiteral("execution")).toMap();
    const QJsonObject readiness = QJsonObject::fromVariantMap(execution);
    const QJsonObject report = QJsonObject::fromVariantMap(data);
    if (!_runRequestAge.isValid() || _runRequestAge.elapsed() >= RUN_STATUS_MAX_AGE_MS ||
        report.value(QStringLiteral("fresh")) != QJsonValue(true) ||
        !readiness.value(QStringLiteral("ready")).isBool() ||
        !integral(readiness.value(QStringLiteral("vehicle_system_id")), 0, 255) ||
        (!report.value(QStringLiteral("run")).isNull() && !validRun(run))) {
        _runReportAge.invalidate();
        emit changed();
        return;
    }
    _executionEndpoint = _endpoint();
    _executionServiceSession = _client->serviceSession();
    _executionStatus = execution;
    _runReportAge.restart();
    if (!run.isEmpty() || _runEndpoint != _executionEndpoint || _runServiceSession == _executionServiceSession ||
        !ACTIVE_STATES.contains(_run.value(QStringLiteral("state")).toString())) {
        _setRun(run);
    }

    const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
    const QString action = _pendingMutation.value(QStringLiteral("action")).toString();
    const bool matchingStart = (action == START || action == RESUME) && matchesStart(run, _pendingMutation);
    const bool matchingCancel = action == CANCEL &&
        run.value(QStringLiteral("run_id")) == payload.value(QStringLiteral("run_id")) &&
        run.value(QStringLiteral("reason")).toString() == QStringLiteral("operator_cancel");
    if ((matchingStart || matchingCancel) && !run.isEmpty() &&
        _pendingMutation.value(QStringLiteral("session")).toString() == _executionServiceSession &&
        _pendingMutation.value(QStringLiteral("endpoint")).toMap() == _executionEndpoint) {
        _client->acknowledgeOutcome();
        _pendingMutation.clear();
        _error.clear();
        _persist();
    }
    emit changed();
}

void DCLinkMissionEditor::_executionFinished(const QString& action, const QString& code, const QVariantMap& data)
{
    const QVariantMap run = data.value(QStringLiteral("run")).toMap();
    const QVariantMap payload = _pendingMutation.value(QStringLiteral("payload")).toMap();
    const bool matches = action == START || action == RESUME
        ? matchesStart(run, _pendingMutation)
        : run.value(QStringLiteral("run_id")) == payload.value(QStringLiteral("run_id"));
    if (code == QStringLiteral("ok") && matches && validRun(run)) {
        _setRun(run);
        _error.clear();
    } else if (_client->outcomeUnknown() || code == QStringLiteral("ok")) {
        _error = tr("Mission command outcome unknown. Check the aircraft and current run.");
        emit changed();
        return;
    } else if (action == START && (code == QStringLiteral("conflict") || code == QStringLiteral("not_found"))) {
        _invalidateCatalog();
        _error = tr("The saved mission changed or was deleted. Refresh and choose a saved revision before starting.");
    } else {
        _error = explainReason(data.value(QStringLiteral("reason")).toString(), data);
    }
    _pendingMutation.clear();
    _persist();
    _pollRunStatus();
    emit changed();
}

void DCLinkMissionEditor::_setRun(const QVariantMap& run)
{
    if (run.value(QStringLiteral("run_id")) != _run.value(QStringLiteral("run_id")) ||
        _runEndpoint != _endpoint() || _runServiceSession != _client->serviceSession()) {
        _runHistoryFor.clear();
        _runHistory.clear();
        _runHistoryOmitted = 0;
        _runHistoryLoaded = false;
        _runHistoryFailed = false;
    }
    const auto notification = run.value(QStringLiteral("last_notification"));
    if (notification.isNull()) {
        _ruleNotificationAge.invalidate();
    } else if (notification != _run.value(QStringLiteral("last_notification")) ||
               run.value(QStringLiteral("run_id")) != _run.value(QStringLiteral("run_id"))) {
        _ruleNotificationAge.start();
    }
    _run = run;
    _runEndpoint = _endpoint();
    _runServiceSession = _client->serviceSession();
}
