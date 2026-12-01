pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls

ColumnLayout {
    id: root

    required property var editor
    readonly property bool editing: _editingIndex >= 0
    readonly property var _points: editor.waypoints
    readonly property var _sections: editor.mission.repeat_sections || []
    readonly property var _choices: _points.map((point, index) => ({
        id: point.id, label: qsTr("Waypoint %1").arg(index + 1)
    }))
    readonly property int _firstAvailable: {
        const ranges = _sections.map(section => [
            pointIndex(section.first_waypoint_id), pointIndex(section.last_waypoint_id)
        ])
        return _points.findIndex((point, index) => index + 1 < _points.length
            && !ranges.some(range => range[0] >= 0 && range[0] <= range[1]
                && index <= range[1] && index + 1 >= range[0]))
    }
    property bool _expanded: false
    property int _editingIndex: -1
    property string _entry: editor.currentEntry
    property string _firstId: ""
    property string _lastId: ""
    readonly property int _first: pointIndex(_firstId)
    readonly property int _last: pointIndex(_lastId)
    property int _passes: 2

    on_EntryChanged: _editingIndex = -1

    function pointIndex(id) {
        return _points.findIndex(point => point.id === id)
    }

    function sectionText(section) {
        const first = pointIndex(section.first_waypoint_id)
        const last = pointIndex(section.last_waypoint_id)
        return first >= 0 && last > first
            ? qsTr("Waypoints %1–%2 · %3 passes").arg(first + 1).arg(last + 1).arg(section.passes)
            : qsTr("Choose waypoints again")
    }

    function edit(index) {
        const section = _sections[index]
        const first = section
            ? Math.max(0, Math.min(_points.length - 2, pointIndex(section.first_waypoint_id)))
            : _firstAvailable
        if (first < 0)
            return
        const last = Math.max(first + 1, pointIndex(section?.last_waypoint_id))
        _firstId = _points[first].id
        _lastId = _points[last].id
        _passes = section?.passes ?? 2
        _editingIndex = index
    }

    QGCButton {
        Layout.fillWidth: true
        enabled: !root.editing
        text: (root._expanded ? qsTr("Repeat sections (%1) ▾") : qsTr("Repeat sections (%1) ▸"))
            .arg(root._sections.length)
        onClicked: root._expanded = !root._expanded
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: root._expanded

        Repeater {
            model: root._sections

            RowLayout {
                id: sectionRow

                required property int index
                required property var modelData

                Layout.fillWidth: true

                QGCLabel {
                    Layout.fillWidth: true
                    text: root.sectionText(sectionRow.modelData)
                    wrapMode: Text.WordWrap
                }

                QGCButton {
                    text: qsTr("Edit")
                    enabled: root.editor.canEdit && root._points.length >= 2 && !root.editing
                    onClicked: root.edit(sectionRow.index)
                }

                QGCButton {
                    text: qsTr("Remove")
                    enabled: root.editor.canEdit && !root.editing
                    onClicked: root.editor.removeRepeatSection(sectionRow.index)
                }
            }
        }

        QGCButton {
            Layout.fillWidth: true
            visible: !root.editing
            enabled: root.editor.canEdit && root._firstAvailable >= 0 && root._sections.length < 500
            text: qsTr("Add repeat section")
            onClicked: root.edit(root._sections.length)
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: root.editing

            QGCLabel { text: qsTr("First waypoint") }

            QGCComboBox {
                Layout.fillWidth: true
                model: root._choices.slice(0, -1)
                textRole: "label"
                currentIndex: root._first
                onActivated: index => {
                    root._firstId = root._points[index].id
                    if (root._last <= index)
                        root._lastId = root._points[index + 1].id
                }
            }

            QGCLabel { text: qsTr("Last waypoint") }

            QGCComboBox {
                Layout.fillWidth: true
                enabled: root._first >= 0
                model: root._first < 0 ? [] : root._choices.slice(root._first + 1)
                textRole: "label"
                currentIndex: root._last - root._first - 1
                onActivated: index => root._lastId = root._points[root._first + index + 1].id
            }

            SVDCLinkMissionField {
                id: passes

                Layout.fillWidth: true
                label: qsTr("Total passes (including the first)")
                minimum: 2
                maximum: 500
                decimals: 0
                value: root._passes
                onEdited: value => root._passes = value
            }

            RowLayout {
                QGCButton {
                    text: qsTr("Apply")
                    enabled: root.editor.canEdit && passes.valid && root._first >= 0
                        && root._last > root._first && root._last < root._points.length
                    onClicked: {
                        root.editor.setRepeatSection(root._editingIndex, root._firstId, root._lastId, root._passes)
                        root._editingIndex = -1
                    }
                }

                QGCButton {
                    text: qsTr("Cancel")
                    onClicked: root._editingIndex = -1
                }
            }
        }
    }
}
