pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtPositioning

import QGroundControl
import QGroundControl.Controls
import QGroundControl.SynclairVisionUI

Rectangle {
    id: root

    readonly property real _margin: ScreenTools.defaultFontPixelHeight * 0.6
    readonly property bool _numericValid: latitudeField.valid && longitudeField.valid && altitudeField.valid
                                          && radiusField.valid
    readonly property var _point: editor.selectedWaypoint >= 0 ? editor.waypoints[editor.selectedWaypoint] || ({}) : (
                                                                     {})
    property bool addingWaypoints: false
    property bool _settingsExpanded: false
    readonly property var _aircraftProfiles: [
        { value: "auto", label: qsTr("Auto") },
        { value: "px4_copter", label: qsTr("PX4 Copter") },
        { value: "ardupilot_plane", label: qsTr("ArduPilot Plane") }
    ]
    readonly property var _finishActions: [
        { value: "hold", label: qsTr("Hold / Loiter") },
        { value: "rtl", label: qsTr("Autopilot Return (RTL)") },
        { value: "waypoint_one_hold", label: qsTr("Go to waypoint 1, then Hold") }
    ]
    readonly property var _navigationBackends: [
        { value: "mavlink", label: qsTr("MAVLink") },
        { value: "myggnav", label: qsTr("MyGGNav") }
    ]
    readonly property bool drawingArea: missionAreas.drawing
    readonly property string editingAreaId: missionAreas.editingId
    readonly property var areaOutline: missionAreas.outline
    readonly property bool areaNoFly: missionAreas.noFly
    readonly property string areaName: missionAreas.areaName
    readonly property var ruleMapFocus: missionRules.mapFocus
    readonly property var editor: SVBackend.missionEditor
    required property var editorMap

    function confirm(title, message, action) {
        const dialog = confirmFactory.open({
                                               title: title,
                                               message: message
                                           });
        if (dialog) {
            dialog.accepted.connect(action);
        }
    }

    function entryIndex() {
        const entries = editor.entries;
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].key === editor.currentEntry) {
                return i;
            }
        }
        return -1;
    }

    function fitRoute() {
        const points = Array.from(editor.waypoints)
        if (!editor.readOnly) {
            for (const area of editor.areas) {
                for (const vertex of area.vertices)
                    points.push(vertex)
            }
        }
        fitPoints(points)
    }

    function fitRule() {
        fitPoints(ruleMapFocus.points.concat(Array.from(ruleMapFocus.vertices)))
    }

    function clearRuleFocus() {
        missionRules.clearMapFocus()
    }

    function fitPoints(points) {
        if (!visible || !editorMap.mapReady || points.length === 0
            || !points.every(point => point && Number.isFinite(point.latitude_deg)
            && Math.abs(point.latitude_deg) <= 90 && Number.isFinite(point.longitude_deg)
            && Math.abs(point.longitude_deg) <= 180)) {
            return
        }
        const originLon = points[0].longitude_deg
        let minLat = points[0].latitude_deg
        let maxLat = minLat
        let minLon = originLon
        let maxLon = originLon
        for (const point of points) {
            const lon = originLon + ((point.longitude_deg - originLon + 540) % 360 - 180)
            minLat = Math.min(minLat, point.latitude_deg)
            maxLat = Math.max(maxLat, point.latitude_deg)
            minLon = Math.min(minLon, lon)
            maxLon = Math.max(maxLon, lon)
        }
        const latMargin = Math.max((maxLat - minLat) * 0.1, 0.0005)
        const lonMargin = Math.max((maxLon - minLon) * 0.1, 0.0005)
        const coversWorld = maxLon - minLon + 2 * lonMargin >= 360
        const topLeft = QtPositioning.coordinate(Math.min(90, maxLat + latMargin),
            coversWorld ? -180 : ((minLon - lonMargin + 540) % 360 - 180))
        const bottomRight = QtPositioning.coordinate(Math.max(-90, minLat - latMargin),
            coversWorld ? 180 : ((maxLon + lonMargin + 540) % 360 - 180))
        const bounds = QtPositioning.rectangle(topLeft, bottomRight)
        const viewport = editorMap.centerViewport
        if (viewport.width <= 0 || viewport.height <= 0)
            return
        editorMap.setVisibleRegion(bounds)
        const insetScale = Math.min(viewport.width / editorMap.width, viewport.height / editorMap.height)
        editorMap.zoomLevel += Math.log2(Math.min(1, insetScale))
        editorMap.alignCoordinateToPoint(bounds.center,
            Qt.point(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2))
    }

    function guardChange(action) {
        if (editor.busy) {
            return;
        }
        if (missionAreas.editing) {
            confirm(qsTr("Leave area editing?"), qsTr("Finish the area to keep its current outline and settings."),
                function() {
                    missionAreas.cancel()
                    guardChange(action)
                })
            return
        }
        addingWaypoints = false;
        action()
    }

    function addAreaCorner(latitude, longitude) {
        missionAreas.addCorner(latitude, longitude)
    }

    color: palette.window
    radius: ScreenTools.defaultBorderRadius

    onAddingWaypointsChanged: if (addingWaypoints) clearRuleFocus()

    onVisibleChanged: {
        addingWaypoints = false;
        if (!visible && missionAreas) {
            missionAreas.cancel()
        }
        if (visible && !editor.fresh && !editor.busy) {
            editor.refresh();
        }
        if (visible) {
            Qt.callLater(fitRoute)
        }
    }

    QGCPalette {
        id: palette

        colorGroupEnabled: true
    }

    QGCFlickable {
        anchors.bottom: footer.top
        anchors.left: parent.left
        anchors.margins: root._margin
        anchors.right: parent.right
        anchors.top: parent.top
        clip: true
        contentHeight: body.height
        flickableDirection: Flickable.VerticalFlick

        ColumnLayout {
            id: body

            spacing: root._margin
            width: parent.width

            RowLayout {
                Layout.fillWidth: true

                QGCLabel {
                    Layout.fillWidth: true
                    font.pointSize: ScreenTools.largeFontPointSize
                    text: qsTr("DCLink missions")
                }

                QGCButton {
                    enabled: !root.editor.busy
                    text: qsTr("Refresh")

                    onClicked: root.editor.refresh()
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                font.pointSize: ScreenTools.smallFontPointSize
                text: root.editor.source
            }

            QGCLabel {
                Layout.fillWidth: true
                font.pointSize: ScreenTools.smallFontPointSize
                text: qsTr("Offline · edits are kept on this device. Connect DigiView and refresh to save.")
                visible: !root.editor.fresh
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true

                QGCComboBox {
                    id: missionPicker

                    Layout.fillWidth: true
                    currentIndex: root.entryIndex()
                    alternateText: currentIndex < 0 ? qsTr("Choose a mission…") : ""
                    enabled: !root.editor.busy
                    model: root.editor.entries
                    plainText: true
                    textRole: "label"

                    onActivated: index => {
                        const key = model[index].key;
                        root.guardChange(function () {
                            root.editor.selectEntry(key);
                        });
                        currentIndex = Qt.binding(function () {
                            return root.entryIndex();
                        });
                    }
                }

                QGCButton {
                    enabled: !root.editor.busy && !root.editor.reviewRequired
                    text: qsTr("New")

                    onClicked: root.guardChange(function () {
                        root.editor.newDraft();
                    })
                }

                QGCButton {
                    enabled: !root.editor.busy && !missionAreas.editing
                    text: qsTr("More")

                    onClicked: missionMenu.popup()

                    QGCMenu {
                        id: missionMenu

                        QGCMenuItem {
                            enabled: root.editor.hasDraft && !root.editor.readOnly && !root.editor.reviewRequired
                            text: qsTr("Make a copy")

                            onTriggered: root.editor.duplicateDraft()
                        }

                        QGCMenuItem {
                            enabled: root.editor.fresh && root.editor.destinationMatches
                                     && root.editor.missionId.length > 0
                            text: qsTr("Reload saved version")

                            onTriggered: {
                                if (root.editor.dirty) {
                                    root.confirm(qsTr("Reload mission"), qsTr("Discard your edits and reload?"),
                                        function() { root.editor.reload() })
                                } else {
                                    root.editor.reload()
                                }
                            }
                        }

                        QGCMenuItem {
                            enabled: !root.editor.reviewRequired
                            text: qsTr("Import QGC plan…")

                            onTriggered: planFileDialog.openForLoad()
                        }
                    }
                }
            }

            QGCTextField {
                Layout.fillWidth: true
                enabled: root.editor.canEdit
                maximumLength: 160
                placeholderText: qsTr("Mission name")
                text: root.editor.mission.name || ""
                visible: root.editor.hasDraft

                onTextEdited: root.editor.setName(text)
            }

            QGCLabel {
                Layout.fillWidth: true
                font.pointSize: ScreenTools.smallFontPointSize
                text: root.editor.status
                wrapMode: Text.WordWrap
            }

            QGCLabel {
                Layout.fillWidth: true
                font.pointSize: ScreenTools.smallFontPointSize
                text: root.editor.draftSource
                visible: root.editor.hasDraft && !root.editor.destinationMatches
                wrapMode: Text.WordWrap
            }

            QGCLabel {
                Layout.fillWidth: true
                color: palette.warningText
                text: root.editor.error
                textFormat: Text.PlainText
                visible: text.length > 0
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                visible: root.editor.conflict

                QGCButton {
                    enabled: root.editor.fresh && root.editor.destinationMatches && !root.editor.busy
                    text: qsTr("Reload")

                    onClicked: root.confirm(qsTr("Reload mission"), qsTr(
                                                "Discard local changes and load the latest revision?"), function () {
                                                    root.editor.reload();
                                                })
                }

                QGCButton {
                    enabled: !root.editor.busy && !root.editor.reviewRequired && !root.editor.readOnly
                    text: qsTr("Make a copy")

                    onClicked: root.editor.duplicateDraft()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.editor.reviewRequired && !root.editor.executionReviewRequired

                QGCLabel {
                    Layout.fillWidth: true
                    color: palette.warningText
                    text: root.editor.reviewDescription
                    wrapMode: Text.WordWrap
                }

                QGCButton {
                    text: qsTr("Retry original change")
                    visible: root.editor.canRetry

                    onClicked: root.editor.retryChange()
                }

                QGCButton {
                    Layout.fillWidth: true
                    enabled: root.editor.canAcknowledgeReview
                    text: qsTr("I have reviewed the library…")

                    onClicked: root.confirm(qsTr("Review unconfirmed change"),
                        qsTr("Confirm you checked the shared library for the result of the previous change."),
                        function() { root.editor.acknowledgeReview() })
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                visible: root.editor.executionReviewRequired
                text: qsTr("Review the mission request in Fly View.")
                wrapMode: Text.WordWrap
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.editor.hasDraft && !root.editor.readOnly

                QGCButton {
                    Layout.fillWidth: true
                    text: root._settingsExpanded ? qsTr("Mission settings ▾") : qsTr("Mission settings ▸")
                    onClicked: root._settingsExpanded = !root._settingsExpanded
                }

                QGCLabel {
                    visible: root._settingsExpanded
                    text: qsTr("Mission aircraft")
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    enabled: root.editor.canEdit
                    Accessible.name: qsTr("Mission aircraft")
                    model: root._aircraftProfiles
                    textRole: "label"
                    currentIndex: root._aircraftProfiles.findIndex(entry => entry.value === root.editor.aircraftProfile)
                    onActivated: index => {
                        root.editor.aircraftProfile = root._aircraftProfiles[index].value
                        currentIndex = Qt.binding(() => root._aircraftProfiles.findIndex(
                            entry => entry.value === root.editor.aircraftProfile))
                    }
                }

                QGCLabel {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    font.pointSize: ScreenTools.smallFontPointSize
                    text: root.editor.aircraftProfile === "ardupilot_plane"
                        ? qsTr("Use MAVLink and a Loiter finish. Plane custom commands run on waypoint arrival.")
                        : qsTr("Auto uses the connected aircraft. Choose a type to restrict this saved mission.")
                    wrapMode: Text.WordWrap
                }

                QGCLabel {
                    visible: root._settingsExpanded
                    text: qsTr("Navigation backend")
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    enabled: root.editor.canEdit && root.editor.navigationBackendAvailable
                    Accessible.name: qsTr("Navigation backend")
                    model: root._navigationBackends
                    textRole: "label"
                    currentIndex: root._navigationBackends.findIndex(backend =>
                        backend.value === root.editor.navigationBackend)
                    onActivated: index => root.editor.navigationBackend = root._navigationBackends[index].value
                }

                QGCLabel {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    font.pointSize: ScreenTools.smallFontPointSize
                    text: root.editor.navigationBackendAvailable
                        ? qsTr("Saved with this mission. Waypoints, rules and steps are unchanged.")
                        : root.editor.fresh ? qsTr("Update DCLink to select the mission navigation backend.")
                                            : qsTr("Connect DigiView and refresh to select the navigation backend.")
                    wrapMode: Text.WordWrap
                }

                QGCLabel {
                    visible: root._settingsExpanded
                    text: qsTr("After the last waypoint")
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    enabled: root.editor.canEdit
                    Accessible.name: qsTr("After the last waypoint")
                    model: root._finishActions
                    textRole: "label"
                    currentIndex: root._finishActions.findIndex(action =>
                        action.value === (root.editor.mission.settings?.finish_action ?? "hold"))
                    onActivated: index => root.editor.setFinishAction(root._finishActions[index].value)
                }

                QGCLabel {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded && root.editor.mission.settings?.finish_action === "rtl"
                    font.pointSize: ScreenTools.smallFontPointSize
                    text: qsTr("Uses the autopilot’s return and landing settings.")
                    wrapMode: Text.WordWrap
                }

                SVDCLinkMissionField {
                    id: areaGpsAge

                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    enabled: root.editor.canEdit
                    label: qsTr("Maximum GPS age for area rules (seconds)")
                    value: root.editor.mission.settings?.area_gps_max_age_s ?? 0
                    minimum: 0
                    maximum: 2147483647
                    decimals: 0
                    onEdited: value => root.editor.setAreaGpsMaxAge(value)
                }

                QGCLabel {
                    Layout.fillWidth: true
                    visible: root._settingsExpanded
                    font.pointSize: ScreenTools.smallFontPointSize
                    text: qsTr("0 disables the additional GPS check.")
                    wrapMode: Text.WordWrap
                }
            }

            SVDCLinkMissionRepeats {
                id: missionRepeats

                Layout.fillWidth: true
                visible: root.editor.hasDraft && !root.editor.readOnly
                editor: root.editor
            }

            SVDCLinkMissionAreas {
                id: missionAreas

                Layout.fillWidth: true
                visible: root.editor.hasDraft && !root.editor.readOnly
                editor: root.editor

                onEditingChanged: {
                    if (editing)
                        root.addingWaypoints = false
                }
            }

            SVDCLinkMissionRules {
                id: missionRules

                Layout.fillWidth: true
                visible: root.editor.hasDraft
                editor: root.editor
                editingArea: missionAreas.editing

                onMapFocusRequested: {
                    root.addingWaypoints = false
                    root.fitRule()
                }
            }

            RowLayout {
                Layout.fillWidth: true

                QGCLabel {
                    Layout.fillWidth: true
                    text: qsTr("Route · %1 waypoints").arg(root.editor.waypoints.length)
                }

                QGCButton {
                    enabled: root.editor.waypoints.length > 0 || root.editor.areas.length > 0
                    text: qsTr("Fit map")

                    onClicked: root.fitRoute()
                }
            }

            QGCButton {
                Layout.fillWidth: true
                checkable: true
                checked: root.addingWaypoints
                enabled: root.editor.canEdit && root.editor.waypoints.length < 1000 && root._numericValid
                    && !missionAreas.editing
                text: root.addingWaypoints ? qsTr("Done adding") : qsTr("Add waypoints on map")

                onClicked: root.addingWaypoints = !root.addingWaypoints
            }

            QGCLabel {
                Layout.fillWidth: true
                font.pointSize: ScreenTools.smallFontPointSize
                text: root.addingWaypoints
                    ? qsTr("Click the map to add points. Select a point to move or edit it.")
                    : qsTr("Add points to draw a route.")
                visible: root.editor.hasDraft && (root.addingWaypoints || root.editor.waypoints.length === 0)
                wrapMode: Text.WordWrap
            }

            ListView {
                id: routeList

                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, ScreenTools.defaultFontPixelHeight * 10)
                clip: true
                currentIndex: root.editor.selectedWaypoint
                model: root.editor.waypoints
                spacing: ScreenTools.defaultFontPixelHeight * 0.15

                delegate: QGCButton {
                    required property int index
                    required property var modelData

                    checked: index === root.editor.selectedWaypoint
                    text: qsTr("%1   %2 m · radius %3 m").arg(index + 1)
                        .arg(Number(modelData.altitude_m).toFixed(1))
                        .arg(Number(modelData.acceptance_radius_m).toFixed(1))
                    width: routeList.width

                    onClicked: {
                        root.addingWaypoints = false;
                        root.editor.selectedWaypoint = index;
                    }
                }

                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
            }

            ColumnLayout {
                Layout.fillWidth: true
                enabled: root.editor.canEdit
                visible: root.editor.selectedWaypoint >= 0

                QGCLabel {
                    text: qsTr("Waypoint %1").arg(root.editor.selectedWaypoint + 1)
                }

                SVDCLinkMissionField {
                    id: latitudeField

                    Layout.fillWidth: true
                    decimals: 8
                    label: qsTr("Latitude (°)")
                    maximum: 90
                    minimum: -90
                    value: root._point.latitude_deg || 0

                    onEdited: value => root.editor.updateWaypoint(root.editor.selectedWaypoint, "latitude_deg", value)
                }

                SVDCLinkMissionField {
                    id: longitudeField

                    Layout.fillWidth: true
                    decimals: 8
                    label: qsTr("Longitude (°)")
                    maximum: 180
                    minimum: -180
                    value: root._point.longitude_deg || 0

                    onEdited: value => root.editor.updateWaypoint(root.editor.selectedWaypoint, "longitude_deg", value)
                }

                SVDCLinkMissionField {
                    id: altitudeField

                    Layout.fillWidth: true
                    label: qsTr("Altitude above HOME (m)")
                    value: root._point.altitude_m || 0

                    onEdited: value => root.editor.updateWaypoint(root.editor.selectedWaypoint, "altitude_m", value)
                }

                SVDCLinkMissionField {
                    id: radiusField

                    Layout.fillWidth: true
                    label: qsTr("Acceptance radius (m)")
                    minimum: Number.MIN_VALUE
                    value: root._point.acceptance_radius_m || 30

                    onEdited: value => root.editor.updateWaypoint(root.editor.selectedWaypoint, "acceptance_radius_m",
                                                                  value)
                }

                RowLayout {
                    Layout.fillWidth: true

                    QGCButton {
                        enabled: root.editor.selectedWaypoint > 0
                        text: qsTr("Up")

                        onClicked: root.editor.moveWaypoint(root.editor.selectedWaypoint, root.editor.selectedWaypoint
                                                            - 1)
                    }

                    QGCButton {
                        enabled: root.editor.selectedWaypoint + 1 < root.editor.waypoints.length
                        text: qsTr("Down")

                        onClicked: root.editor.moveWaypoint(root.editor.selectedWaypoint, root.editor.selectedWaypoint
                                                            + 1)
                    }

                    QGCButton {
                        text: qsTr("Remove")

                        onClicked: root.editor.removeWaypoint(root.editor.selectedWaypoint)
                    }
                }
            }
        }
    }

    ColumnLayout {
        id: footer

        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: root._margin
        anchors.right: parent.right
        spacing: root._margin * 0.5

        QGCLabel {
            Layout.fillWidth: true
            font.pointSize: ScreenTools.smallFontPointSize
            text: root.editor.saveReason
            visible: !root.editor.canSave && (root.editor.dirty || root.editor.busy)
            wrapMode: Text.WordWrap
        }

        QGCLabel {
            Layout.fillWidth: true
            font.pointSize: ScreenTools.smallFontPointSize
            text: qsTr("Finish or cancel the area edit before saving.")
            visible: missionAreas.editing
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.editor.hasDraft

            QGCButton {
                readonly property bool _shared: root.editor.missionId.length > 0

                enabled: !missionAreas.editing && !missionRepeats.editing && root.editor.canDelete
                text: _shared ? qsTr("Delete…") : qsTr("Discard…")

                onClicked: {
                    const name = root.editor.missionNameForDeletion
                    const entry = root.editor.currentEntry
                    const revision = root.editor.revision
                    const shared = _shared
                    let message = shared ? qsTr("Delete “%1” from the shared mission library?").arg(name)
                                         : qsTr("Discard “%1” and its unsaved edits?").arg(name)
                    if (shared && root.editor.dirty)
                        message += "\n" + qsTr("This also discards your unsaved edits.")
                    root.confirm(shared ? qsTr("Delete mission") : qsTr("Discard mission"), message,
                        function() { root.editor.deleteMission(entry, revision) })
                }
            }

            QGCButton {
                Layout.fillWidth: true
                enabled: root.editor.canSave && root._numericValid && (!root._settingsExpanded || areaGpsAge.valid)
                         && !missionAreas.editing && !missionRepeats.editing
                primary: true
                text: root.editor.busy ? qsTr("Working…") : qsTr("Save")

                onClicked: {
                    root.addingWaypoints = false
                    root.editor.save()
                }
            }
        }
    }

    QGCFileDialog {
        id: planFileDialog

        folder: QGroundControl.settingsManager.appSettings.missionSavePath
        nameFilters: [qsTr("QGC plans (*.plan)")]
        title: qsTr("Import QGC plan as DCLink route")

        onAcceptedForLoad: file => {
            close();
            importFactory.open({
                                   filePath: file
                               });
        }
    }

    QGCPopupDialogFactory {
        id: confirmFactory

        dialogComponent: confirmComponent
    }

    Component {
        id: confirmComponent

        QGCPopupDialog {
            id: confirmDialog

            property string message

            buttons: Dialog.Ok | Dialog.Cancel

            QGCLabel {
                text: confirmDialog.message
                textFormat: Text.PlainText
                width: Math.min(ScreenTools.defaultFontPixelWidth * 55, confirmDialog.maxContentAvailableWidth)
                wrapMode: Text.WordWrap
            }
        }
    }

    QGCPopupDialogFactory {
        id: importFactory

        dialogComponent: importComponent
    }

    Component {
        id: importComponent

        QGCPopupDialog {
            id: importDialog

            required property string filePath
            property var preview: root.editor.previewPlan(filePath, 30)

            acceptButtonEnabled: preview.errors.length === 0 && importRadius.valid
            buttons: Dialog.Ok | Dialog.Cancel
            title: qsTr("Import waypoint route")

            onAccepted: root.guardChange(function () {
                root.editor.acceptPlanImport();
            })

            ColumnLayout {
                width: Math.min(ScreenTools.defaultFontPixelWidth * 60, importDialog.maxContentAvailableWidth)

                QGCLabel {
                    Layout.fillWidth: true
                    text: importDialog.preview.errors.length > 0 ? importDialog.preview.errors.join("\n")
                        : qsTr("Import “%1” as a local DCLink route with %2 waypoints?")
                          .arg(importDialog.preview.name).arg(importDialog.preview.waypoint_count)
                    wrapMode: Text.WordWrap
                }

                QGCLabel {
                    Layout.fillWidth: true
                    text: qsTr("Only HOME-relative waypoints are converted. Aircraft type, firmware, planned HOME "
                               + "and cruise/hover settings are not applied. Nothing is uploaded or started.")
                    wrapMode: Text.WordWrap
                }

                SVDCLinkMissionField {
                    id: importRadius

                    Layout.fillWidth: true
                    label: qsTr("Replace aircraft-default acceptance radius with (m)")
                    minimum: Number.MIN_VALUE
                    value: 30
                    visible: !!importDialog.preview.needs_radius

                    onEdited: value => {
                        importRadius.value = value;
                        importDialog.preview = root.editor.previewPlan(importDialog.filePath, value);
                    }
                }
            }
        }
    }

    Connections {
        target: root.editorMap

        function onMapReadyChanged() {
            root.fitRoute()
        }
    }

    Connections {
        function onChanged() {
            if (!root.editor.canEdit) {
                root.addingWaypoints = false;
            }
        }

        function onRouteLoaded() {
            root.addingWaypoints = false;
            missionAreas.cancel()
            root.fitRoute();
        }

        target: root.editor
    }
}
