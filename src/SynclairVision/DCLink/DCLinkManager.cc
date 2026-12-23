#include "DCLinkManager.h"

#include <QtCore/QByteArrayView>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRandomGenerator>
#include <QtCore/QStringConverter>
#include <QtCore/QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numbers>

// clang-format off: load the full bus before DigiView's narrower dialect header.
#include "MAVLinkLib.h"
// clang-format on

#include "DigiviewConnection.h"
#include "DigiviewManager.h"
#include "QGCMAVLink.h"

namespace {

constexpr quint8 DCLINK_SYSTEM_ID = 252;
constexpr quint8 DCLINK_COMPONENT_ID = 67;
constexpr int STATUS_TIMEOUT_MS = 3000;
constexpr int VEHICLE_TIMEOUT_MS = 3500;
constexpr int HEADING_TIMEOUT_MS = 1500;
constexpr int MAX_CATALOG_ITEMS = 256;
constexpr quint32 MUTATION_ID_COUNT = 32768;
constexpr quint32 HOLD_SOURCE_SELECTABLE = 1u << 0;
constexpr quint32 HOLD_SOURCE_AUTOPILOT = 1u << 1;
constexpr quint32 HOLD_SOURCE_MYGGNAV = 1u << 2;
constexpr quint32 HOOK_FORM = 1u << 3;
constexpr int MAX_HOOK_REPLY_BYTES = 4096;
constexpr int MAX_HOOK_REPLY_PARTS = 29;

template<std::size_t N>
std::optional<QString> wireText(const char (&value)[N])
{
    const auto end = std::find(std::begin(value), std::end(value), '\0');
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder(QByteArrayView(value, end - std::begin(value)));
    return decoder.hasError() ? std::nullopt : std::optional<QString>(text);
}

template<std::size_t N>
QByteArray wireBytes(const char (&value)[N])
{
    const auto end = std::find(std::begin(value), std::end(value), '\0');
    return QByteArray(value, end - std::begin(value));
}

}  // namespace

DCLinkManager::DCLinkManager(DigiviewManager* digiview, QObject* parent)
    : QObject(parent),
      _digiview(digiview),
      _targetNextId(QRandomGenerator::global()->bounded(1u, 0x80000000u)),
      _nextReadId(static_cast<quint16>(QRandomGenerator::global()->bounded(MUTATION_ID_COUNT) * 2)),
      _nextMutationId(static_cast<quint16>(QRandomGenerator::global()->bounded(MUTATION_ID_COUNT) * 2 + 1))
{
    if (!_digiview || !_digiview->connection()) {
        return;
    }

    auto* connection = _digiview->connection();
    connect(connection, &DigiviewConnection::messageReceived, this, &DCLinkManager::_receiveMessage);
    connect(connection, &DigiviewConnection::connectedChanged, this, &DCLinkManager::_resetSession);
    connect(connection, &DigiviewConnection::hostChanged, this, &DCLinkManager::_resetSession);
    connect(connection, &DigiviewConnection::portChanged, this, &DCLinkManager::_resetSession);
    connect(connection, &DigiviewConnection::listenPortChanged, this, &DCLinkManager::_resetSession);
    connect(_digiview, &DigiviewManager::sessionRequestedChanged, this, &DCLinkManager::_resetSession);
    connect(_digiview, &DigiviewManager::senderIdentityChanged, this, &DCLinkManager::_resetSession);

    connect(&_timer, &QTimer::timeout, this, &DCLinkManager::_tick);
    _timer.start(250);
    _updateVehicle();
    _notifyChanges();
}

DCLinkManager::~DCLinkManager() = default;

void DCLinkManager::setSelectedVehicleId(int systemId)
{
    if (_selectedVehicleId != systemId) {
        _selectedVehicleId = systemId;
        _resetSession();
    }
}

bool DCLinkManager::_transportReady() const
{
    return _digiview && _digiview->sessionRequested() && _digiview->transportConnected()
        && _digiview->connection() && !_digiview->connection()->usingLegacyTcpControl();
}

quint16 DCLinkManager::_nextReadRequestId()
{
    // Reads use even IDs so their replies cannot match a cached or in-flight mutation.
    const auto id = _nextReadId;
    _nextReadId = static_cast<quint16>(_nextReadId + 2);
    return id;
}

std::optional<quint16> DCLinkManager::_nextMutationRequestId()
{
    // Odd mutation IDs are never reused, including after reconnects.
    if (_issuedMutationIds >= MUTATION_ID_COUNT) {
        _feedback = tr("The DCLink command limit was reached. Restart QGC to send more commands.");
        return std::nullopt;
    }
    ++_issuedMutationIds;
    const auto id = _nextMutationId;
    _nextMutationId = static_cast<quint16>(_nextMutationId + 2);
    return id;
}

bool DCLinkManager::_sendStatus(quint16 requestId)
{
    if (!_transportReady()) {
        return false;
    }
    mavlink_dclink_status_t payload{};
    payload.request_id = requestId;
    mavlink_message_t message{};
    mavlink_msg_dclink_status_encode(_digiview->senderSystemId(), _digiview->senderComponentId(), &message, &payload);
    return _digiview->connection()->sendMessage(message);
}

bool DCLinkManager::_sendCommand(quint16 requestId, quint8 action, int item, const QString& command, quint32 flags,
                                const QByteArray& arguments, quint32 hookBootId)
{
    if (!_transportReady()) {
        return false;
    }
    mavlink_dclink_command_t payload{};
    const auto name = command.toUtf8();
    if (name.size() > static_cast<qsizetype>(sizeof(payload.name)) ||
        arguments.size() > static_cast<qsizetype>(sizeof(payload.label) + sizeof(payload.section))) {
        return false;
    }
    payload.request_id = requestId;
    payload.action = action;
    payload.id = hookBootId ? static_cast<quint16>(hookBootId) : static_cast<quint16>(item);
    payload.total = static_cast<quint16>(hookBootId >> 16);
    payload.flags = flags;
    std::copy(name.cbegin(), name.cend(), std::begin(payload.name));
    const auto labelBytes = std::min(arguments.size(), static_cast<qsizetype>(sizeof(payload.label)));
    std::copy_n(arguments.cbegin(), labelBytes, std::begin(payload.label));
    std::copy(arguments.cbegin() + labelBytes, arguments.cend(), std::begin(payload.section));
    mavlink_message_t message{};
    mavlink_msg_dclink_command_encode(_digiview->senderSystemId(), _digiview->senderComponentId(), &message, &payload);
    return _digiview->connection()->sendMessage(message);
}

void DCLinkManager::_resetCatalog()
{
    _catalogNames.clear();
    _catalogLabels.clear();
    _holdSourceFlags = 0;
    _catalogBootId = 0;
    _hookCommands.clear();
    if (!_hookCommand.isEmpty()) {
        const auto text = _hookRequest && _hookRequest->run
            ? tr("Connection changed. The hook command outcome is unknown.")
            : tr("The catalog changed. Reopen this command when it is available.");
        _hookForm.clear();
        _finishHookRequest(text);
    }
    _catalogRequest.reset();
    _catalogReady = false;
    _catalogNextItem = 0;
    _catalogCount = 0;
    _catalogError.clear();
    _catalogRetry = QDeadlineTimer(0);
}

void DCLinkManager::_markOutcomeUnknown()
{
    if (_mutation) {
        _mutation.reset();
        _awaitingReconciliation = true;
        _feedback = tr("Command outcome unknown. Waiting for a fresh DCLink status; nothing will be resent.");
        // Only a query made after the uncertainty can reconcile the displayed current state.
        _statusRequest.reset();
    }
}

void DCLinkManager::_resetSession()
{
    _markOutcomeUnknown();
    _connected = false;
    _statusFlags = 0;
    _clearTarget();
    _lastStatus.invalidate();
    _lastHeading.invalidate();
    _lastPoll.invalidate();
    _statusRequest.reset();
    _resetCatalog();
    _observations.clear();
    _activeCommand.clear();
    _updateVehicle();
    _notifyChanges();
}

void DCLinkManager::_catalogFailed(const QString& reason)
{
    _resetCatalog();
    _catalogRetry = QDeadlineTimer(5000);
    _catalogError = reason;
}

void DCLinkManager::_updateVehicle()
{
    for (auto it = _observations.begin(); it != _observations.end();) {
        if (it->age.elapsed() > VEHICLE_TIMEOUT_MS) {
            it = _observations.erase(it);
        } else {
            ++it;
        }
    }

    _vehicleKind = VehicleKind::Unknown;
    if (_observations.isEmpty()) {
        _lastHeading.invalidate();
        _vehicleReason = tr("Waiting for aircraft telemetry on this connection.");
        return;
    }
    if (_observations.size() != 1) {
        _lastHeading.invalidate();
        _vehicleReason = tr("Multiple aircraft share this DCLink bus. Commands are unavailable.");
        return;
    }
    const auto it = _observations.constBegin();
    if (_selectedVehicleId != 0 && _selectedVehicleId != it.key()) {
        _lastHeading.invalidate();
        _vehicleReason = tr("The selected aircraft is not on this DCLink connection.");
        return;
    }
    const auto type = static_cast<MAV_TYPE>(it->type);
    if (type == MAV_TYPE_FIXED_WING) {
        _vehicleKind = VehicleKind::Plane;
    } else if (QGCMAVLink::isMultiRotor(type)) {
        _vehicleKind = VehicleKind::Copter;
    }
    _vehicleReason = _vehicleKind == VehicleKind::Unknown
        ? tr("DCLink commands are unavailable for this aircraft type.") : QString();
}

void DCLinkManager::_notifyChanges()
{
    const Properties current{
        .connected = connected(),
        .statusText = statusText(),
        .vehicleText = vehicleText(),
        .commandText = commandText(),
        .commandNameText = commandNameText(),
        .commandStateText = commandStateText(),
        .commandOutcomeUnknown = commandOutcomeUnknown(),
        .commandPending = commandPending(),
        .targetText = targetText(),
        .targetStateText = targetStateText(),
        .navigationText = navigationText(),
        .navigationHealthy = navigationHealthy(),
        .aircraftHeadingDeg = aircraftHeadingDeg(),
        .feedback = feedback(),
        .availabilityReason = availabilityReason(),
        .actions = actions(),
        .targetView = targetView(),
    };
    const auto previous = _notifiedProperties;
    _notifiedProperties = current;

    if (previous.connected != current.connected) {
        emit connectedChanged();
    }
    if (previous.statusText != current.statusText) {
        emit statusTextChanged();
    }
    if (previous.vehicleText != current.vehicleText) {
        emit vehicleTextChanged();
    }
    if (previous.commandText != current.commandText) {
        emit commandTextChanged();
    }
    if (previous.commandNameText != current.commandNameText) {
        emit commandNameTextChanged();
    }
    if (previous.commandStateText != current.commandStateText) {
        emit commandStateTextChanged();
    }
    if (previous.commandOutcomeUnknown != current.commandOutcomeUnknown) {
        emit commandOutcomeUnknownChanged();
    }
    if (previous.commandPending != current.commandPending) {
        emit commandPendingChanged();
    }
    if (previous.targetText != current.targetText) {
        emit targetTextChanged();
    }
    if (previous.targetStateText != current.targetStateText) {
        emit targetStateTextChanged();
    }
    if (previous.navigationText != current.navigationText) {
        emit navigationTextChanged();
    }
    if (previous.navigationHealthy != current.navigationHealthy) {
        emit navigationHealthyChanged();
    }
    if (previous.aircraftHeadingDeg != current.aircraftHeadingDeg &&
        !(std::isnan(previous.aircraftHeadingDeg) && std::isnan(current.aircraftHeadingDeg))) {
        emit aircraftHeadingDegChanged();
    }
    if (previous.feedback != current.feedback) {
        emit feedbackChanged();
    }
    if (previous.availabilityReason != current.availabilityReason) {
        emit availabilityReasonChanged();
    }
    if (previous.actions != current.actions) {
        emit actionsChanged();
    }
    if (previous.targetView != current.targetView) {
        emit targetViewChanged();
    }
}

void DCLinkManager::_tick()
{
    _updateVehicle();
    _pollTarget();
    if (!_transportReady()) {
        _notifyChanges();
        return;
    }
    if (_connected && _lastStatus.elapsed() > STATUS_TIMEOUT_MS) {
        _connected = false;
        _markOutcomeUnknown();
        _resetCatalog();
    }
    if (_mutation && _mutation->deadline.hasExpired()) {
        _markOutcomeUnknown();
    }
    if (_hookRequest && _hookRequest->deadline.hasExpired()) {
        _finishHookRequest(_hookRequest->run ? tr("No hook result arrived. Check the outcome before trying again.")
                                             : tr("The form could not be loaded. Try reloading it."));
    }
    if (_statusRequest && _statusRequest->deadline.hasExpired()) {
        _statusRequest.reset();
    }
    if (!_statusRequest && (!_lastPoll.isValid() || _lastPoll.elapsed() >= 1000)) {
        const auto id = _nextReadRequestId();
        _lastPoll.start();
        if (_sendStatus(id)) {
            _statusRequest = Request{.id = id};
        }
    }

    if (_catalogRequest && _catalogRequest->deadline.hasExpired()) {
        if (_catalogRequest->attempts >= 3 ||
            !_sendCommand(_catalogRequest->id, DCLINK_ACTION_GET, _catalogRequest->item, {}, HOOK_FORM)) {
            _catalogFailed(tr("DCLink command list could not be read."));
        } else {
            ++_catalogRequest->attempts;
            _catalogRequest->deadline = QDeadlineTimer(1500);
        }
    }
    if (_connected && !_catalogRequest && _catalogRetry.hasExpired()) {
        const auto id = _nextReadRequestId();
        const int item = _catalogReady ? 0 : _catalogNextItem;
        if (_sendCommand(id, DCLINK_ACTION_GET, item, {}, HOOK_FORM)) {
            _catalogRequest = Request{.id = id, .item = item};
        } else {
            _catalogFailed(tr("DCLink command list could not be requested."));
        }
    }
    _notifyChanges();
}

void DCLinkManager::_receiveMessage(const mavlink_message_t& message)
{
    if (!_transportReady()) {
        return;
    }
    if (message.msgid == MAVLINK_MSG_ID_HEARTBEAT && message.compid == MAV_COMP_ID_AUTOPILOT1) {
        mavlink_heartbeat_t heartbeat{};
        mavlink_msg_heartbeat_decode(&message, &heartbeat);
        if (heartbeat.autopilot != MAV_AUTOPILOT_INVALID && message.sysid != 0) {
            auto& observation = _observations[message.sysid];
            observation.type = heartbeat.type;
            observation.age.start();
            _updateVehicle();
            _notifyChanges();
        }
        return;
    }
    if (message.compid == MAV_COMP_ID_AUTOPILOT1 &&
        (message.msgid == MAVLINK_MSG_ID_ATTITUDE || message.msgid == MAVLINK_MSG_ID_GLOBAL_POSITION_INT)) {
        _receiveHeading(message);
        return;
    }
    if (message.sysid != DCLINK_SYSTEM_ID || message.compid != DCLINK_COMPONENT_ID) {
        return;
    }
    if (message.msgid == MAVLINK_MSG_ID_DCLINK_STATUS) {
        mavlink_dclink_status_t status{};
        mavlink_msg_dclink_status_decode(&message, &status);
        const auto active = wireText(status.active_command);
        if (!_statusRequest || status.request_id != _statusRequest->id || !active ||
            (status.flags & DCLINK_STATUS_FLAGS_ERROR) ||
            status.autopilot_connection > DCLINK_AUTOPILOT_CONNECTION_ERROR ||
            status.command_state > DCLINK_COMMAND_STATE_ERROR || status.target_status > DCLINK_TARGET_STATUS_LOST) {
            return;
        }
        _statusRequest.reset();
        _lastStatus.start();
        _connected = true;
        _statusFlags = status.flags;
        if (!(_statusFlags & DCLINK_STATUS_FLAGS_TARGET_VIEW)) {
            _clearTarget();
        }
        _autopilotConnection = status.autopilot_connection;
        _commandState = status.command_state;
        _targetStatus = status.target_status;
        _navigationType = status.navigation_type;
        _navigationStatus = status.navigation_status;
        _activeCommand = *active;
        if (_awaitingReconciliation) {
            _awaitingReconciliation = false;
            _feedback = tr("Current state refreshed. The previous command acknowledgement was not received.");
        }
        _notifyChanges();
        return;
    }
    if (message.msgid == MAVLINK_MSG_ID_DCLINK_TARGET_VIEW) {
        _receiveTarget(message);
        return;
    }
    if (message.msgid != MAVLINK_MSG_ID_DCLINK_COMMAND) {
        return;
    }
    mavlink_dclink_command_t response{};
    mavlink_msg_dclink_command_decode(&message, &response);
    if (_hookRequest && response.request_id == _hookRequest->id) {
        if (response.action == DCLINK_ACTION_ITEM && response.flags == HOOK_FORM &&
            response.result == DCLINK_RESULT_OK) {
            const auto part = wireBytes(response.name) + wireBytes(response.label) + wireBytes(response.section);
            _receiveHookReply(response.id, response.total, part);
        } else if (response.action == DCLINK_ACTION_ERROR) {
            _finishHookRequest(tr("DCLink rejected the hook request."));
        }
        return;
    }
    const auto name = wireText(response.name);
    if (!name) {
        return;
    }

    if (_mutation && response.request_id == _mutation->id &&
        (*name == _mutation->command || (name->isEmpty() && response.action == DCLINK_ACTION_ERROR)) &&
        (response.action == DCLINK_ACTION_ACK || response.action == DCLINK_ACTION_ERROR)) {
        if (response.action == DCLINK_ACTION_ACK && response.result == DCLINK_RESULT_OK) {
            _feedback = tr("%1 request accepted. Check the reported command state.")
                .arg(_commandLabel(_mutation->command));
        } else if (response.result == DCLINK_RESULT_BUSY) {
            _feedback = tr("DCLink is busy. Check the current command before trying again.");
        } else if (response.result == DCLINK_RESULT_NOT_FOUND) {
            _feedback = tr("This command is unavailable on DCLink.");
            _resetCatalog();
        } else if (_mutation->command == QStringLiteral("copter/hold") &&
                   wireText(response.label) == QStringLiteral("MyggNav position unavailable")) {
            _feedback = tr("MyggNav position is unavailable. Wait for fresh prediction data.");
        } else {
            _feedback = tr("DCLink rejected the command.");
        }
        _mutation.reset();
        _notifyChanges();
        return;
    }
    if (!_catalogRequest || response.request_id != _catalogRequest->id) {
        return;
    }
    const int requestedItem = _catalogRequest->item;
    if (response.result != DCLINK_RESULT_OK || response.total > MAX_CATALOG_ITEMS ||
        (requestedItem == 0 && response.action != DCLINK_ACTION_ACK) ||
        (requestedItem != 0 && (response.action != DCLINK_ACTION_ITEM || response.id != requestedItem ||
                                response.total != _catalogCount || name->isEmpty() || _catalogNames.contains(*name)))) {
        _catalogFailed(tr("DCLink command list changed or returned an invalid response."));
        _notifyChanges();
        return;
    }

    _catalogRequest.reset();
    if (requestedItem == 0) {
        if (_catalogReady && response.total == _catalogCount && response.flags == _catalogBootId) {
            _catalogRetry = QDeadlineTimer(4000);
            return;
        }
        if (_catalogReady) {
            _resetCatalog();
        }
        _catalogCount = response.total;
        _catalogBootId = response.flags;
    } else {
        const auto label = wireText(response.label);
        if (!label) {
            _catalogFailed(tr("DCLink returned an invalid command label."));
            _notifyChanges();
            return;
        }
        _catalogNames.insert(*name);
        _catalogLabels.insert(*name, *label);
        if (*name == QStringLiteral("copter/hold")) {
            _holdSourceFlags = response.flags;
        }
        if (response.flags & HOOK_FORM) {
            _hookCommands.insert(*name);
        }
    }
    _catalogNextItem = requestedItem + 1;
    _catalogReady = requestedItem == _catalogCount;
    if (_catalogReady) {
        _catalogError.clear();
        _catalogRetry = QDeadlineTimer(4000);
    }
    _notifyChanges();
}

QString DCLinkManager::_commandLabel(const QString& command) const
{
    if (command == QStringLiteral("cancel")) return tr("Cancel");
    if (command == QStringLiteral("copter/hold")) return tr("Hold");
    if (command == QStringLiteral("plane/loiter")) return tr("Hold (Loiter)");
    if (command == QStringLiteral("copter/mission")) return tr("Mission");
    if (command == QStringLiteral("copter/target_follow")) return tr("Follow Target");
    if (command == QStringLiteral("plane/target_intercept")) return tr("Intercept");
    if (command == QStringLiteral("copter/target_loiter") || command == QStringLiteral("plane/target_loiter")) {
        return tr("Target Loiter");
    }
    const auto label = _catalogLabels.value(command);
    return label.isEmpty() ? command : label;
}

bool DCLinkManager::connected() const
{
    return _connected && _lastStatus.isValid() && _lastStatus.elapsed() <= STATUS_TIMEOUT_MS;
}

QString DCLinkManager::statusText() const
{
    if (_digiview && _digiview->connection() && _digiview->connection()->usingLegacyTcpControl()) {
        return tr("DCLink requires MAVLink UDP.");
    }
    if (!_transportReady()) return tr("Connect the DigiView network profile.");
    return connected() ? tr("DCLink online") : tr("Waiting for DCLink");
}

QString DCLinkManager::vehicleText() const
{
    if (_vehicleKind == VehicleKind::Plane) return tr("Plane");
    if (_vehicleKind == VehicleKind::Copter) return tr("Copter");
    return _vehicleReason;
}

QString DCLinkManager::commandText() const
{
    if (!connected())
        return tr("Current command unavailable");
    if (_activeCommand.isEmpty() || _activeCommand == QStringLiteral("idle")
        || _activeCommand == QStringLiteral("none")) {
        return tr("Idle");
    }
    const auto label = _commandLabel(_activeCommand);
    if (_commandState == DCLINK_COMMAND_STATE_STOPPING)
        return tr("%1 · Stopping").arg(label);
    if (_commandState == DCLINK_COMMAND_STATE_ERROR)
        return tr("%1 · Error").arg(label);
    return _commandState == DCLINK_COMMAND_STATE_RUNNING ? tr("%1 · Running").arg(label) : label;
}

QString DCLinkManager::commandNameText() const
{
    if (!connected())
        return tr("Unavailable");
    if (_activeCommand.isEmpty() || _activeCommand == QStringLiteral("idle") ||
        _activeCommand == QStringLiteral("none")) {
        return tr("Idle");
    }
    return _commandLabel(_activeCommand);
}

QString DCLinkManager::commandStateText() const
{
    if (!connected())
        return {};
    if (_commandState == DCLINK_COMMAND_STATE_STOPPING)
        return tr("Stopping");
    if (_commandState == DCLINK_COMMAND_STATE_ERROR)
        return tr("Error");
    return {};
}

QString DCLinkManager::targetStateText() const
{
    if (!connected())
        return tr("Unavailable");
    if (_statusFlags & DCLINK_STATUS_FLAGS_TARGET_VIEW) {
        const auto target = targetView();
        if (!target.value(QStringLiteral("available")).toBool())
            return tr("Unavailable");
        if (target.value(QStringLiteral("present")).toBool()) {
            return target.value(QStringLiteral("driving")).toBool() ? tr("Guiding") : tr("Tracking");
        }
        return (_targetFlags & DCLINK_TARGET_VIEW_FLAGS_PRESENT) || _targetStatus == DCLINK_TARGET_STATUS_LOST
                   ? tr("Lost")
                   : tr("None");
    }
    switch (_targetStatus) {
        case DCLINK_TARGET_STATUS_SEEN:
            return tr("Detected");
        case DCLINK_TARGET_STATUS_STABLE:
            return tr("Tracking");
        case DCLINK_TARGET_STATUS_LOCKED:
            return tr("Locked");
        case DCLINK_TARGET_STATUS_LOST:
            return tr("Lost");
        default:
            return tr("None");
    }
}

bool DCLinkManager::navigationHealthy() const
{
    return connected() && (_navigationStatus == DCLINK_NAVIGATION_STATUS_READY ||
                           _navigationStatus == DCLINK_NAVIGATION_STATUS_ACTIVE);
}

void DCLinkManager::_receiveHeading(const mavlink_message_t& message)
{
    _updateVehicle();
    const auto aircraft = _aircraftContextId();
    if (!aircraft || *aircraft == 0 || message.sysid != *aircraft) {
        return;
    }
    double heading = std::numeric_limits<double>::quiet_NaN();
    if (message.msgid == MAVLINK_MSG_ID_ATTITUDE) {
        mavlink_attitude_t attitude{};
        mavlink_msg_attitude_decode(&message, &attitude);
        if (std::isfinite(attitude.yaw) && std::abs(attitude.yaw) <= std::numbers::pi + 0.001) {
            heading = attitude.yaw * 180.0 / std::numbers::pi;
        }
    } else {
        mavlink_global_position_int_t position{};
        mavlink_msg_global_position_int_decode(&message, &position);
        if (position.hdg < 36000)
            heading = position.hdg / 100.0;
    }
    if (!std::isfinite(heading))
        return;
    _aircraftHeadingDeg = std::fmod(heading + 360.0, 360.0);
    _headingVehicleId = message.sysid;
    _lastHeading.start();
}

double DCLinkManager::aircraftHeadingDeg() const
{
    const auto aircraft = _aircraftContextId();
    if (!_transportReady() || !connected() || !aircraft || *aircraft == 0 || _headingVehicleId != *aircraft ||
        !_lastHeading.isValid() || _lastHeading.elapsed() > HEADING_TIMEOUT_MS) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return _aircraftHeadingDeg;
}

QString DCLinkManager::targetText() const
{
    if (!connected())
        return tr("Target unavailable");
    switch (_targetStatus) {
        case DCLINK_TARGET_STATUS_SEEN:
            return tr("Target seen");
        case DCLINK_TARGET_STATUS_STABLE:
            return tr("Target stable");
        case DCLINK_TARGET_STATUS_LOCKED:
            return tr("Target locked");
        case DCLINK_TARGET_STATUS_LOST:
            return tr("Target lost");
        default:
            return tr("No target");
    }
}

QString DCLinkManager::navigationText() const
{
    if (!connected()) {
        return tr("Navigation unavailable");
    }

    QString source;
    switch (_navigationType) {
        case DCLINK_NAVIGATION_TYPE_NONE:
            source = tr("None");
            break;
        case DCLINK_NAVIGATION_TYPE_GPS:
            source = tr("GPS");
            break;
        case DCLINK_NAVIGATION_TYPE_MYGGNAV:
            source = tr("Myggnav");
            break;
        case DCLINK_NAVIGATION_TYPE_STELLAR:
            source = tr("Stellar");
            break;
        case DCLINK_NAVIGATION_TYPE_CUSTOM:
            source = tr("Custom");
            break;
        default:
            source = tr("Unknown");
            break;
    }

    QString health;
    switch (_navigationStatus) {
        case DCLINK_NAVIGATION_STATUS_READY:
            health = tr("Ready");
            break;
        case DCLINK_NAVIGATION_STATUS_ACTIVE:
            health = tr("Active");
            break;
        case DCLINK_NAVIGATION_STATUS_DEGRADED:
            health = tr("Degraded");
            break;
        case DCLINK_NAVIGATION_STATUS_LOST:
            health = tr("Lost");
            break;
        case DCLINK_NAVIGATION_STATUS_ERROR:
            health = tr("Error");
            break;
        default:
            health = tr("Unknown");
            break;
    }
    return tr("Navigation: %1 · %2").arg(source, health);
}

QString DCLinkManager::availabilityReason() const
{
    if (!_transportReady() || !_connected) return statusText();
    if (!_lastStatus.isValid() || _lastStatus.elapsed() > STATUS_TIMEOUT_MS) {
        return tr("Waiting for fresh DCLink status.");
    }
    if (!_vehicleReason.isEmpty()) return _vehicleReason;
    if (_issuedMutationIds >= MUTATION_ID_COUNT) {
        return tr("Restart QGC to send more DCLink commands.");
    }
    if (_awaitingReconciliation) return tr("Waiting for current command state.");
    if (_mutation) return tr("Waiting for command acknowledgement.");
    if (!_catalogReady) {
        return _catalogError.isEmpty() ? tr("Reading available DCLink commands.") : _catalogError;
    }
    return {};
}

QString DCLinkManager::_actionReason(const QString& command) const
{
    if (_hookCommands.contains(command)) {
        if (!connected()) return statusText();
        return _catalogReady ? QString() : tr("Reading available DCLink commands.");
    }
    const auto reason = availabilityReason();
    if (!reason.isEmpty()) return reason;
    if (!_catalogNames.contains(command)) {
        return tr("Unavailable on the connected DCLink.");
    }
    if (command.startsWith(QStringLiteral("copter/")) && _vehicleKind != VehicleKind::Copter)
        return tr("This command requires a copter.");
    if (command.startsWith(QStringLiteral("plane/")) && _vehicleKind != VehicleKind::Plane)
        return tr("This command requires a plane.");
    if (command != QStringLiteral("cancel")) {
        if (_autopilotConnection != DCLINK_AUTOPILOT_CONNECTION_CONNECTED) {
            return tr("DCLink is not connected to the autopilot.");
        }
        if (_commandState == DCLINK_COMMAND_STATE_STOPPING)
            return tr("DCLink is stopping the current command.");
    }
    return {};
}

QVariantList DCLinkManager::actions() const
{
    QVariantList result;
    QStringList commands = _catalogNames.values();
    commands.sort();
    for (const auto& command : commands) {
        const auto reason = _actionReason(command);
        const bool selectableHold = command == QStringLiteral("copter/hold") &&
            _catalogReady && (_holdSourceFlags & HOLD_SOURCE_SELECTABLE);
        result.append(QVariantMap{{QStringLiteral("command"), command},
                                  {QStringLiteral("label"), _commandLabel(command)},
                                  {QStringLiteral("enabled"), reason.isEmpty()},
                                  {QStringLiteral("reason"), reason},
                                  {QStringLiteral("hookForm"), _hookCommands.contains(command)},
                                  {QStringLiteral("holdSourceSelectable"), selectableHold}});
    }
    return result;
}

bool DCLinkManager::startAction(const QString& command)
{
    if (_hookCommands.contains(command)) {
        return false;
    }
    return _startAction(command, 0);
}

bool DCLinkManager::requestHookForm(const QString& command)
{
    if (_hookRequest) {
        return _hookCommand == command;
    }
    _hookCommand = command;
    _hookForm.clear();
    const auto id = _nextReadRequestId();
    if (!connected() || !_catalogReady || !_hookCommands.contains(command) ||
        !_sendCommand(id, DCLINK_ACTION_GET, 0, command, HOOK_FORM, {}, _catalogBootId)) {
        _finishHookRequest(tr("This hook command is unavailable."));
        return false;
    }
    _hookRequest = HookRequest{.id = id, .run = false, .deadline = QDeadlineTimer(4000), .parts = {}};
    _hookFeedback = tr("Loading the command form…");
    emit hookCommandChanged();
    return true;
}

void DCLinkManager::runHookCommand(const QString& command, const QVariantMap& arguments)
{
    if (_hookRequest || _hookCommand != command || !connected() || !_catalogReady ||
        !_hookCommands.contains(command) || !_hookForm.value(QStringLiteral("available")).toBool()) {
        return;
    }
    const auto encoded = QJsonDocument(QJsonObject::fromVariantMap(arguments)).toJson(QJsonDocument::Compact);
    if (encoded.size() > 80) {
        _finishHookRequest(tr("Use shorter values. The command accepts up to 80 bytes of JSON arguments."));
        return;
    }
    const auto id = _nextMutationRequestId();
    if (!id || !_sendCommand(*id, DCLINK_ACTION_START, 0, command, HOOK_FORM, encoded, _catalogBootId)) {
        _finishHookRequest(tr("The hook request could not be sent."));
        return;
    }
    _hookRequest = HookRequest{.id = *id, .run = true, .deadline = QDeadlineTimer(65000), .parts = {}};
    _hookFeedback = tr("Waiting for the hook result…");
    emit hookCommandChanged();
}

void DCLinkManager::_receiveHookReply(int item, int total, const QByteArray& part)
{
    auto& request = *_hookRequest;
    if (total < 1 || total > MAX_HOOK_REPLY_PARTS || item < 1 || item > total || part.isEmpty() ||
        (request.total != 0 && request.total != total) ||
        (request.parts.contains(item) && request.parts.value(item) != part)) {
        _finishHookRequest(tr("DCLink returned an invalid hook reply."));
        return;
    }
    request.total = total;
    request.parts.insert(item, part);
    if (request.parts.size() != total) {
        return;
    }
    QByteArray data;
    for (int index = 1; index <= total; ++index) {
        data.append(request.parts.value(index));
    }
    const auto reply = data.size() <= MAX_HOOK_REPLY_BYTES ? QJsonDocument::fromJson(data).object() : QJsonObject();
    auto result = reply.value(QStringLiteral("result"));
    const auto ok = reply.value(QStringLiteral("ok"));
    if (!ok.isBool() || (ok.toBool() && !result.isObject())) {
        _finishHookRequest(tr("DCLink returned an invalid hook reply."));
    } else if (!ok.toBool()) {
        _finishHookRequest(reply.value(QStringLiteral("error")).toString(tr("The hook request failed.")));
    } else if (request.run) {
        _finishHookRequest(QString::fromUtf8(QJsonDocument(result.toObject()).toJson().trimmed()));
    } else {
        const auto form = result.toObject();
        if (form.value(QStringLiteral("command")).toString() != _hookCommand ||
            !form.value(QStringLiteral("arguments")).isArray() || !form.value(QStringLiteral("available")).isBool()) {
            _finishHookRequest(tr("DCLink returned an invalid command form."));
            return;
        }
        _hookForm = form.toVariantMap();
        _finishHookRequest(form.value(QStringLiteral("available")).toBool() ? QString()
            : tr("The hook is starting or unavailable. Reload the form to check again."));
    }
}

void DCLinkManager::_finishHookRequest(const QString& feedback)
{
    _hookRequest.reset();
    _hookFeedback = feedback;
    emit hookCommandChanged();
}

bool DCLinkManager::startHold(bool useMyggNav)
{
    if (!_catalogReady || !(_holdSourceFlags & HOLD_SOURCE_SELECTABLE)) {
        _feedback = tr("Hold source selection is unavailable.");
        _notifyChanges();
        return false;
    }
    return _startAction(QStringLiteral("copter/hold"), useMyggNav ? HOLD_SOURCE_MYGGNAV : HOLD_SOURCE_AUTOPILOT);
}

bool DCLinkManager::_startAction(const QString& command, quint32 flags)
{
    _updateVehicle();
    const auto reason = _actionReason(command);
    if (!reason.isEmpty()) {
        _feedback = reason;
        _notifyChanges();
        return false;
    }
    const auto id = _nextMutationRequestId();
    if (!id) {
        _notifyChanges();
        return false;
    }
    // Mutations are sent exactly once. Only read requests are eligible for retries.
    if (!_sendCommand(*id, DCLINK_ACTION_START, 0, command, flags)) {
        _feedback = tr("The command could not be sent.");
        _notifyChanges();
        return false;
    }
    _mutation = Request{.id = *id, .command = command};
    _feedback = tr("Sending %1…").arg(_commandLabel(command));
    _notifyChanges();
    return true;
}

void DCLinkManager::_clearTarget()
{
    _targetContextId = -1;
    _lastTarget.invalidate();
    _targetQueryAge.invalidate();
    _targetRequestId = 0;
    _targetFlags = 0;
    _targetRemainingMs = 0;
    _targetData.clear();
}

std::optional<int> DCLinkManager::_aircraftContextId() const
{
    // A camera-only connection can supply read-only direction, but cannot establish aircraft authority.
    if (_observations.isEmpty()) {
        return _selectedVehicleId == 0 ? std::optional<int>(0) : std::nullopt;
    }
    if (_observations.size() != 1)
        return std::nullopt;
    const auto aircraft = _observations.constBegin();
    if (aircraft->age.elapsed() > VEHICLE_TIMEOUT_MS ||
        (_selectedVehicleId != 0 && _selectedVehicleId != aircraft.key())) {
        return std::nullopt;
    }
    return aircraft.key();
}

void DCLinkManager::_pollTarget()
{
    const auto aircraft = _aircraftContextId();
    if (!_transportReady() || !connected() || !aircraft || !(_statusFlags & DCLINK_STATUS_FLAGS_TARGET_VIEW)) {
        _clearTarget();
        return;
    }
    if (_targetContextId != *aircraft) {
        _clearTarget();
    }
    if (_targetRequestId != 0) {
        if (_targetQueryAge.elapsed() < 1000) {
            return;
        }
        _clearTarget();
    }
    // A separate 32-bit read identity avoids exhausting the command identity pool.
    if (_targetNextId > std::numeric_limits<quint32>::max()) {
        _clearTarget();
        return;
    }
    mavlink_dclink_target_view_t payload{};
    payload.request_id = static_cast<quint32>(_targetNextId++);
    mavlink_message_t message{};
    mavlink_msg_dclink_target_view_encode(_digiview->senderSystemId(), _digiview->senderComponentId(), &message,
                                          &payload);
    if (_digiview->connection()->sendMessage(message)) {
        _targetContextId = *aircraft;
        _targetRequestId = payload.request_id;
        _targetQueryAge.start();
    }
}

void DCLinkManager::_receiveTarget(const mavlink_message_t& message)
{
    mavlink_dclink_target_view_t target{};
    mavlink_msg_dclink_target_view_decode(&message, &target);
    if (_targetRequestId == 0 || target.request_id != _targetRequestId) {
        return;
    }
    _updateVehicle();
    const auto aircraft = _aircraftContextId();
    const bool identityMatches = aircraft && _targetContextId == *aircraft &&
                                 (*aircraft == 0 ? (target.vehicle_component_id == MAV_COMP_ID_AUTOPILOT1 ||
                                                    (target.vehicle_system_id == 0 && target.vehicle_component_id == 0))
                                                 : (target.vehicle_system_id == *aircraft &&
                                                    target.vehicle_component_id == MAV_COMP_ID_AUTOPILOT1));
    const auto id = wireText(target.target_id);
    const auto source = wireText(target.target_source);
    const auto valid = [&target](quint32 flag, double value, double minimum, double maximum) {
        return !(target.flags & flag) || (std::isfinite(value) && value >= minimum && value <= maximum);
    };
    if (!connected() || !(_statusFlags & DCLINK_STATUS_FLAGS_TARGET_VIEW) || !identityMatches ||
        target.schema_version != 1 || target.boot_id == 0 || !id || !source ||
        target.control_owner > DCLINK_CONTROL_OWNER_DCLINK || target.valid_for_ms > 3000 ||
        (target.flags & ~quint32(511)) ||
        ((target.flags & ~quint32(DCLINK_TARGET_VIEW_FLAGS_PRESENT)) &&
         !(target.flags & DCLINK_TARGET_VIEW_FLAGS_PRESENT)) ||
        ((target.flags & DCLINK_TARGET_VIEW_FLAGS_BEHIND) && !(target.flags & DCLINK_TARGET_VIEW_FLAGS_AZIMUTH)) ||
        ((target.flags & DCLINK_TARGET_VIEW_FLAGS_DRIVING) && target.control_owner != DCLINK_CONTROL_OWNER_DCLINK) ||
        ((target.flags & DCLINK_TARGET_VIEW_FLAGS_RANGE) &&
         target.range_source != DCLINK_RANGE_SOURCE_RUNTIME_ESTIMATE) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_AZIMUTH, target.azimuth_deg, -180, 180) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_ELEVATION, target.elevation_deg, -90, 90) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_RANGE, target.horizontal_range_m, 0, 1e9) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_GLOBAL_POSITION, target.latitude_deg, -90, 90) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_GLOBAL_POSITION, target.longitude_deg, -180, 180) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_RELATIVE_POSITION, target.relative_north_m, -1e9, 1e9) ||
        !valid(DCLINK_TARGET_VIEW_FLAGS_RELATIVE_POSITION, target.relative_east_m, -1e9, 1e9) ||
        (_targetBootId == target.boot_id && target.sequence <= _targetSequence)) {
        _clearTarget();
        _notifyChanges();
        return;
    }
    const auto roundTripMs = _targetQueryAge.elapsed();
    if (roundTripMs >= 1000) {
        _clearTarget();
        _notifyChanges();
        return;
    }
    _targetRequestId = 0;
    _targetQueryAge.invalidate();
    _targetBootId = target.boot_id;
    _targetSequence = target.sequence;
    _targetVehicleId = target.vehicle_system_id;
    _targetFlags = target.flags;
    _targetRemainingMs = std::max(0, target.valid_for_ms - static_cast<int>(roundTripMs));
    _targetData = {{QStringLiteral("targetId"), *id},
                   {QStringLiteral("source"), *source},
                   {QStringLiteral("vehicleSystemId"), target.vehicle_system_id},
                   {QStringLiteral("vehicleComponentId"), target.vehicle_component_id},
                   {QStringLiteral("controlOwner"), target.control_owner},
                   {QStringLiteral("rangeSource"), target.range_source},
                   {QStringLiteral("ageMs"), static_cast<qint64>(target.age_ms) + roundTripMs},
                   {QStringLiteral("sourceAgeMs"), static_cast<qint64>(target.source_age_ms) + roundTripMs},
                   {QStringLiteral("azimuthDeg"), target.azimuth_deg},
                   {QStringLiteral("elevationDeg"), target.elevation_deg},
                   {QStringLiteral("horizontalRangeM"), target.horizontal_range_m},
                   {QStringLiteral("latitudeDeg"), target.latitude_deg},
                   {QStringLiteral("longitudeDeg"), target.longitude_deg},
                   {QStringLiteral("relativeNorthM"), target.relative_north_m},
                   {QStringLiteral("relativeEastM"), target.relative_east_m}};
    _lastTarget.start();
    _notifyChanges();
}

QVariantMap DCLinkManager::targetView() const
{
    const auto aircraft = _aircraftContextId();
    const bool bound = aircraft && *aircraft > 0;
    const bool available = _transportReady() && connected() && aircraft && _targetContextId == *aircraft &&
                           (!bound || _targetVehicleId == *aircraft) && _lastTarget.isValid() &&
                           _lastTarget.elapsed() < 1000;
    const auto elapsed = available ? _lastTarget.elapsed() : 0;
    quint32 flags = available && elapsed < _targetRemainingMs ? _targetFlags : 0;
    if (!bound) {
        flags &= ~quint32(DCLINK_TARGET_VIEW_FLAGS_DRIVING | DCLINK_TARGET_VIEW_FLAGS_RELATIVE_POSITION);
    }
    QVariantMap view{
        {QStringLiteral("supported"), connected() && bool(_statusFlags & DCLINK_STATUS_FLAGS_TARGET_VIEW)},
        {QStringLiteral("available"), available},
        {QStringLiteral("vehicleBound"), available && bound},
        {QStringLiteral("present"), bool(flags & DCLINK_TARGET_VIEW_FLAGS_PRESENT)},
        {QStringLiteral("behind"), bool(flags & DCLINK_TARGET_VIEW_FLAGS_BEHIND)},
        {QStringLiteral("driving"), bool(flags & DCLINK_TARGET_VIEW_FLAGS_DRIVING)},
        {QStringLiteral("controlOwner"),
         available && bound ? _targetData.value(QStringLiteral("controlOwner")) : QVariant(0)},
        {QStringLiteral("vehicleSystemId"), available && bound ? QVariant(_targetVehicleId) : QVariant()},
        {QStringLiteral("vehicleComponentId"),
         available && bound ? _targetData.value(QStringLiteral("vehicleComponentId")) : QVariant()},
        {QStringLiteral("targetId"), flags ? _targetData.value(QStringLiteral("targetId")) : QVariant()},
        {QStringLiteral("source"), flags ? _targetData.value(QStringLiteral("source")) : QVariant()},
        {QStringLiteral("rangeSource"),
         flags & DCLINK_TARGET_VIEW_FLAGS_RANGE ? _targetData.value(QStringLiteral("rangeSource")) : QVariant(0)}};
    for (const auto& field : {std::pair{"azimuthDeg", DCLINK_TARGET_VIEW_FLAGS_AZIMUTH},
                              {"elevationDeg", DCLINK_TARGET_VIEW_FLAGS_ELEVATION},
                              {"horizontalRangeM", DCLINK_TARGET_VIEW_FLAGS_RANGE},
                              {"latitudeDeg", DCLINK_TARGET_VIEW_FLAGS_GLOBAL_POSITION},
                              {"longitudeDeg", DCLINK_TARGET_VIEW_FLAGS_GLOBAL_POSITION},
                              {"relativeNorthM", DCLINK_TARGET_VIEW_FLAGS_RELATIVE_POSITION},
                              {"relativeEastM", DCLINK_TARGET_VIEW_FLAGS_RELATIVE_POSITION}}) {
        const auto key = QString::fromLatin1(field.first);
        view.insert(key, flags & field.second ? _targetData.value(key) : QVariant());
    }
    view.insert(QStringLiteral("ageMs"),
                flags ? QVariant(_targetData.value(QStringLiteral("ageMs")).toLongLong() + elapsed) : QVariant());
    view.insert(QStringLiteral("sourceAgeMs"),
                flags & DCLINK_TARGET_VIEW_FLAGS_SOURCE_AGE
                    ? QVariant(_targetData.value(QStringLiteral("sourceAgeMs")).toLongLong() + elapsed)
                    : QVariant());
    return view;
}
