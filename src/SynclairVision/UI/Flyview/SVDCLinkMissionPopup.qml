pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls
import QGroundControl.SynclairVisionUI

Popup {
    id: root

    readonly property real _margin: ScreenTools.defaultFontPixelHeight * 0.5
    readonly property var _editor: SVBackend.missionEditor
    readonly property MultiVehicleManager _vehicleManager: QGroundControl.multiVehicleManager
    readonly property Vehicle _activeVehicle: _vehicleManager.activeVehicle
    readonly property int _aircraftId: _editor.executionVehicleId
    readonly property Vehicle _aircraft: {
        const vehicles = _vehicleManager.vehicles
        if (_aircraftId > 0 && vehicles.count > 0)
            return _vehicleManager.getVehicleById(_aircraftId)
        return null
    }
    readonly property bool _aircraftMatches: !!_aircraft && _activeVehicle === _aircraft
        && _vehicleManager.activeVehicleAvailable
    readonly property bool _aircraftViaDCLink: _aircraftId > 0 && !_aircraft
    readonly property bool _canAddressAircraft: _aircraftMatches || _aircraftViaDCLink
    readonly property string _session: SVBackend.missions.serviceSession
    readonly property var _entries: visible ? _editor.launchEntries : []
    property var _selection: null
    property var _confirmation: null
    property bool _historyExpanded: false
    property bool _resumeOpen: false
    property int _resumeIndex: 0
    readonly property var _resumeModes: [
        { key: "next", label: qsTr("Next pending waypoint") },
        { key: "last", label: qsTr("Last reached waypoint") },
        { key: "closest", label: qsTr("Closest remaining waypoint") }
    ]
    readonly property var _resumePreview: _editor.resumePreview
    readonly property bool _showStartSelection: !_confirmation && !_resumeOpen && _editor.flightRunText.length === 0
    readonly property int _selectedIndex: {
        if (!_selection)
            return _entries.length === 1 ? 0 : -1
        if (_selection.session !== _session)
            return -1
        return _entries.findIndex(entry => entry.mission_id === _selection.mission_id
            && entry.revision === _selection.revision)
    }
    readonly property var _selectedMission: _selectedIndex >= 0 ? _entries[_selectedIndex] : null
    readonly property bool _confirmationMatches: !!_confirmation && !!_selectedMission && _canAddressAircraft
        && _confirmation.session === _session && _confirmation.vehicleId === _aircraftId
        && _confirmation.viaDCLink === _aircraftViaDCLink
        && _confirmation.missionId === _selectedMission.mission_id
        && _confirmation.revision === _selectedMission.revision

    readonly property string _startReason: {
        if (_editor.startReason.length > 0)
            return _editor.startReason
        if (_aircraftId <= 0)
            return qsTr("Waiting for DCLink to identify its aircraft.")
        if (_aircraft) {
            if (_activeVehicle !== _aircraft)
                return qsTr("Select aircraft %1 below to continue.").arg(_aircraftId)
            if (!_aircraftMatches || !_activeVehicle)
                return qsTr("Waiting for aircraft %1 to become active.").arg(_aircraftId)
            if (!_activeVehicle.armed || !_activeVehicle.flying)
                return qsTr("The aircraft must already be airborne.")
        }
        if (!_selectedMission)
            return qsTr("Choose a saved mission.")
        return _editor.missionDetectionReason(_selectedMission, _editor.activeDetectionModel)
    }

    parent: Overlay.overlay
    width: Math.max(0, Math.min(ScreenTools.defaultFontPixelHeight * 23, parent ? parent.width - _margin * 2 : 0))
    height: Math.max(0, Math.min(contents.implicitHeight + padding * 2, parent ? parent.height - _margin * 2 : 0))
    x: parent ? parent.width - width - _margin : 0
    y: parent ? (parent.height - height) / 2 : 0
    padding: _margin
    modal: false
    focus: true
    closePolicy: _resumeOpen ? Popup.CloseOnEscape : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)

    function refresh() {
        closeResume()
        _selection = null
        _confirmation = null
        _editor.refresh()
    }

    function closeResume() {
        _resumeOpen = false
        _editor.clearResumePreview()
    }

    function previewResume(index) {
        _resumeIndex = index
        if (_canAddressAircraft)
            _editor.loadResumePreview(_resumeModes[index].key)
    }

    function prepareStart() {
        if (_startReason.length > 0 || !_canAddressAircraft)
            return
        const route = _selectedMission
        if (!route)
            return
        _confirmation = {missionId: route.mission_id, revision: route.revision, name: route.name,
                         vehicleId: _aircraftId, session: _session, viaDCLink: _aircraftViaDCLink}
    }

    function confirmStart() {
        if (!_confirmationMatches || _startReason.length > 0)
            return
        const request = _confirmation
        _confirmation = null
        _editor.startMission(request.missionId, request.revision, request.vehicleId, request.session)
    }

    onOpened: refresh()
    onClosed: {
        closeResume()
        _selection = null
        _confirmation = null
        _historyExpanded = false
    }
    on_ActiveVehicleChanged: {
        _confirmation = null
        closeResume()
    }
    on_SessionChanged: {
        closeResume()
        _selection = null
        _confirmation = null
        _historyExpanded = false
    }
    on_ConfirmationMatchesChanged: {
        if (_confirmation && !_confirmationMatches)
            _confirmation = null
    }

    QGCPalette { id: palette }

    background: Rectangle {
        color: palette.window
        border.color: palette.windowShadeLight
        radius: ScreenTools.defaultBorderRadius
    }

    contentItem: ScrollView {
        id: scroll

        clip: true
        contentWidth: availableWidth
        contentHeight: contents.implicitHeight

        ColumnLayout {
            id: contents

            width: scroll.availableWidth
            spacing: root._margin

            RowLayout {
                Layout.fillWidth: true

                QGCLabel {
                    Layout.fillWidth: true
                    font.bold: true
                    text: qsTr("DCLink Mission")
                }

                SVDCLinkButton {
                    enabled: !root._editor.busy
                    text: qsTr("Refresh")
                    onClicked: root.refresh()
                }

                SVDCLinkButton {
                    text: qsTr("Close")
                    onClicked: root.close()
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                text: root._editor.source
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
            }

            QGCLabel {
                Layout.fillWidth: true
                text: root._editor.runText
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                visible: text.length > 0
            }

            QGCLabel {
                Layout.fillWidth: true
                text: root._editor.ruleNotification
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                visible: text.length > 0
            }

            SVDCLinkButton {
                Layout.fillWidth: true
                text: qsTr("Cancel run")
                visible: root._editor.canCancelRun
                onClicked: root._editor.cancelRun(root._editor.runId)
            }

            SVDCLinkButton {
                Layout.fillWidth: true
                visible: !root._resumeOpen && !root._confirmation && root._canAddressAircraft
                    && root._editor.canResumeRun
                text: qsTr("Continue mission…")
                onClicked: {
                    root._resumeOpen = true
                    root.previewResume(0)
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root._resumeOpen

                QGCComboBox {
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Rejoin choice")
                    enabled: root._canAddressAircraft && root._editor.canResumeRun
                    model: root._resumeModes
                    textRole: "label"
                    currentIndex: root._resumeIndex
                    onActivated: index => root.previewResume(index)
                }

                QGCLabel {
                    Layout.fillWidth: true
                    text: {
                        const preview = root._resumePreview
                        if (!preview.visit_number)
                            return root._editor.busy ? qsTr("Loading rejoin preview…") : ""
                        let label = qsTr("Direct to waypoint %1 · %2 m above Home")
                            .arg(preview.waypoint_number).arg(preview.altitude_m)
                        if (preview.pass_number)
                            label += qsTr(" · pass %1/%2").arg(preview.pass_number).arg(preview.passes)
                        if (preview.skipped_visits)
                            label += qsTr("\n%n waypoint visit(s) skipped", "", preview.skipped_visits)
                        return label
                    }
                    textFormat: Text.PlainText
                    visible: text.length > 0
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.fillWidth: true

                    SVDCLinkButton {
                        text: qsTr("Back")
                        onClicked: root.closeResume()
                    }

                    SVDCLinkButton {
                        text: qsTr("Preview again")
                        visible: !root._resumePreview.visit_number && root._editor.canResumeRun
                        onClicked: root.previewResume(root._resumeIndex)
                    }

                    SVDCLinkButton {
                        Layout.fillWidth: true
                        enabled: root._canAddressAircraft && !!root._resumePreview.visit_number
                        text: root._aircraftViaDCLink
                            ? qsTr("Continue aircraft %1 via DCLink").arg(root._aircraftId) : qsTr("Confirm Continue")
                        onClicked: {
                            root._editor.resumeMission()
                            root.closeResume()
                        }
                    }
                }
            }

            Repeater {
                model: root._editor.activeAreaLabels

                QGCLabel {
                    required property string modelData

                    Layout.fillWidth: true
                    text: modelData
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                color: palette.warningText
                text: root._editor.executionReviewRequired
                    ? (root._editor.busy ? root._editor.flightRunText : root._editor.reviewDescription)
                    : root._editor.error
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                visible: text.length > 0
            }

            SVDCLinkButton {
                Layout.fillWidth: true
                enabled: root._editor.canAcknowledgeReview
                text: qsTr("I checked the aircraft and run status")
                visible: root._editor.executionReviewRequired && !root._editor.busy
                onClicked: root._editor.acknowledgeReview()
            }

            QGCComboBox {
                Layout.fillWidth: true
                Accessible.name: qsTr("Saved mission")
                enabled: !root._editor.busy
                plainText: true
                model: root._entries
                textRole: "label"
                currentIndex: root._selectedIndex
                alternateText: root._selectedIndex < 0 ? qsTr("Choose a saved mission…") : ""
                visible: root._entries.length > 0 && root._showStartSelection

                onActivated: index => {
                    const route = root._entries[index]
                    if (!route)
                        return
                    root._selection = {mission_id: route.mission_id, revision: route.revision, session: root._session}
                    currentIndex = Qt.binding(() => root._selectedIndex)
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                text: {
                    if (root._editor.catalogReady && root._editor.executionSupported && root._entries.length === 0)
                        return qsTr("Save a waypoint route in Plan View.")
                    return root._startReason
                }
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                visible: text.length > 0 && !root._editor.executionReviewRequired
                    && (root._confirmation || root._showStartSelection)
            }

            SVDCLinkButton {
                Layout.fillWidth: true
                text: qsTr("Select aircraft %1").arg(root._aircraftId)
                visible: root._showStartSelection && !!root._aircraft && root._activeVehicle !== root._aircraft
                enabled: root._vehicleManager.activeVehicleAvailable || !root._activeVehicle
                onClicked: {
                    if (root._aircraft)
                        root._vehicleManager.activeVehicle = root._aircraft
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                text: qsTr("Aircraft %1 via DCLink. Live aircraft telemetry is unavailable in QGC.").arg(root._aircraftId)
                wrapMode: Text.WordWrap
                visible: root._aircraftViaDCLink && (root._showStartSelection || !!root._confirmation || root._resumeOpen)
            }

            QGCLabel {
                Layout.fillWidth: true
                text: root._confirmation
                    ? qsTr("Fly “%1” (revision %2) on aircraft %3?")
                        .arg(root._confirmation.name).arg(root._confirmation.revision).arg(root._confirmation.vehicleId)
                    : ""
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                visible: !!root._confirmation
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !root._resumeOpen
                    && (!!root._confirmation || (root._entries.length > 0 && root._editor.flightRunText.length === 0))

                SVDCLinkButton {
                    Layout.fillWidth: true
                    text: qsTr("Back")
                    visible: !!root._confirmation
                    onClicked: root._confirmation = null
                }

                SVDCLinkButton {
                    Layout.fillWidth: true
                    enabled: root._startReason.length === 0
                    text: root._confirmation ? qsTr("Confirm Start") : qsTr("Start mission…")
                    onClicked: root._confirmation ? root.confirmStart() : root.prepareStart()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root._editor.runHistoryAvailable && !root._confirmation && !root._resumeOpen

                RowLayout {
                    Layout.fillWidth: true

                    SVDCLinkButton {
                        Layout.fillWidth: true
                        text: root._historyExpanded ? qsTr("Run history ▾") : qsTr("Run history ▸")
                        onClicked: {
                            root._historyExpanded = !root._historyExpanded
                            if (root._historyExpanded)
                                root._editor.loadRunHistory()
                        }
                    }

                    SVDCLinkButton {
                        visible: root._historyExpanded
                        enabled: root._editor.canLoadRunHistory
                        text: qsTr("Update history")
                        onClicked: root._editor.loadRunHistory()
                    }
                }

                QGCLabel {
                    Layout.fillWidth: true
                    text: root._editor.runHistoryStatus
                    wrapMode: Text.WordWrap
                    visible: root._historyExpanded && text.length > 0
                }

                Repeater {
                    model: root._historyExpanded ? root._editor.runHistory : []

                    ColumnLayout {
                        id: entry

                        required property var modelData

                        Layout.fillWidth: true
                        Layout.topMargin: root._margin / 2

                        RowLayout {
                            Layout.fillWidth: true

                            QGCLabel {
                                Layout.fillWidth: true
                                text: entry.modelData.title
                                textFormat: Text.PlainText
                                font.bold: true
                            }

                            QGCLabel {
                                text: entry.modelData.time
                                textFormat: Text.PlainText
                            }
                        }

                        QGCLabel {
                            Layout.fillWidth: true
                            text: qsTr("%1 · %2").arg(entry.modelData.location).arg(entry.modelData.reason)
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
        }
    }
}
