pragma ComponentBehavior: Bound

import QtLocation
import QtPositioning
import QtQuick

import QGroundControl
import QGroundControl.Controls
import QGroundControl.FlightMap
import QGroundControl.PlanView
import QGroundControl.SynclairVisionUI

Item {
    id: root

    readonly property var _editor: SVBackend.missionEditor
    property var _line: null
    property var _preview: null
    property var _previewLabel: null
    property var _previewLine: null
    property var _ruleLine: null
    property var _ruleMarker: null
    readonly property var _points: active && _editor.waypoints.every(point =>
        point && typeof point.latitude_deg === "number" && Number.isFinite(point.latitude_deg)
        && Math.abs(point.latitude_deg) <= 90 && typeof point.longitude_deg === "number"
        && Number.isFinite(point.longitude_deg) && Math.abs(point.longitude_deg) <= 180) ? _editor.waypoints : []
    property var _radius: null
    readonly property var _selected: _points[_editor.selectedWaypoint] || ({})
    readonly property var _areas: active && !_editor.readOnly ? _editor.areas.filter(area =>
        area.id !== editingAreaId && area.vertices.length >= 3) : []
    readonly property var _corners: active ? areaOutline : []
    readonly property var _additionalRoutePaths: {
        const paths = []
        if (active && !_editor.readOnly) {
            for (const section of _editor.mission.repeat_sections || []) {
                const first = _points.findIndex(point => point.id === section.first_waypoint_id)
                const last = _points.findIndex(point => point.id === section.last_waypoint_id)
                if (first < 0 || last <= first)
                    continue
                paths.push({ returning: false, points: coordinates(_points.slice(first, last + 1)) })
                paths.push({ returning: true, points: coordinates([_points[last], _points[first]]) })
            }
            if (_points.length > 1 && _editor.mission.settings?.finish_action === "waypoint_one_hold")
                paths.push({ returning: true, points: coordinates([_points[_points.length - 1], _points[0]]) })
        }
        return paths
    }
    readonly property var _rulePath: active ? coordinates(ruleFocus?.points || []) : []
    readonly property var _rulePoint: {
        if (_rulePath.length === 0 || ruleFocus.percent === null)
            return QtPositioning.coordinate()
        const first = _rulePath[0]
        if (_rulePath.length === 1)
            return first
        const last = _rulePath[1]
        const fraction = ruleFocus.percent / 100
        const longitudeDelta = (last.longitude - first.longitude + 540) % 360 - 180
        return QtPositioning.coordinate(first.latitude + (last.latitude - first.latitude) * fraction,
            (first.longitude + longitudeDelta * fraction + 540) % 360 - 180)
    }
    required property bool active
    required property bool drawingArea
    required property string editingAreaId
    required property var areaOutline
    required property bool areaNoFly
    required property string areaName
    required property var ruleFocus
    required property var mapControl

    signal pointSelected

    function coordinates(vertices) {
        return vertices.map(point => QtPositioning.coordinate(point.latitude_deg, point.longitude_deg))
    }

    Component.onCompleted: {
        _line = lineComponent.createObject(mapControl);
        _radius = radiusComponent.createObject(mapControl);
        _preview = polygonComponent.createObject(mapControl, {
            draft: true, path: Qt.binding(() => root.coordinates(root._corners)),
            noFly: Qt.binding(() => root.areaNoFly),
            visible: Qt.binding(() => root._corners.length >= 3)
        });
        _previewLabel = areaLabelComponent.createObject(mapControl, {
            vertices: Qt.binding(() => root._corners), name: Qt.binding(() => root.areaName),
            noFly: Qt.binding(() => root.areaNoFly)
        });
        _previewLine = previewLineComponent.createObject(mapControl);
        _ruleLine = ruleLineComponent.createObject(mapControl);
        _ruleMarker = ruleMarkerComponent.createObject(mapControl);
        mapControl.addMapItem(_line);
        mapControl.addMapItem(_radius);
        mapControl.addMapItem(_preview);
        mapControl.addMapItem(_previewLabel);
        mapControl.addMapItem(_previewLine);
        mapControl.addMapItem(_ruleLine);
        mapControl.addMapItem(_ruleMarker);
    }
    Component.onDestruction: {
        if (_line) {
            mapControl.removeMapItem(_line);
            _line.destroy();
        }
        if (_radius) {
            mapControl.removeMapItem(_radius);
            _radius.destroy();
        }
        if (_preview) {
            mapControl.removeMapItem(_preview);
            _preview.destroy();
        }
        if (_previewLabel) {
            mapControl.removeMapItem(_previewLabel);
            _previewLabel.destroy();
        }
        if (_previewLine) {
            mapControl.removeMapItem(_previewLine);
            _previewLine.destroy();
        }
        if (_ruleLine) {
            mapControl.removeMapItem(_ruleLine);
            _ruleLine.destroy();
        }
        if (_ruleMarker) {
            mapControl.removeMapItem(_ruleMarker);
            _ruleMarker.destroy();
        }
    }

    QGCPalette {
        id: palette
    }

    Component {
        id: lineComponent

        MapPolyline {
            line.color: palette.mapMissionTrajectory
            line.width: ScreenTools.defaultFontPixelWidth * 0.4
            path: root._points.map(point => QtPositioning.coordinate(point.latitude_deg, point.longitude_deg))
            z: QGroundControl.zOrderWaypointLines
        }
    }

    Component {
        id: radiusComponent

        MapCircle {
            border.color: palette.brandPrimary
            border.width: ScreenTools.defaultFontPixelWidth * 0.2
            center: QtPositioning.coordinate(root._selected.latitude_deg || 0, root._selected.longitude_deg || 0)
            color: Qt.rgba(palette.brandPrimary.r, palette.brandPrimary.g, palette.brandPrimary.b, 0.1)
            radius: root._selected.acceptance_radius_m || 0
            visible: root.active && root._editor.selectedWaypoint >= 0
            z: QGroundControl.zOrderWaypointLines
        }
    }

    Instantiator {
        model: root._additionalRoutePaths

        delegate: MapPolyline {
            required property var modelData

            line.color: modelData.returning ? palette.windowText : palette.buttonHighlight
            line.width: ScreenTools.defaultFontPixelWidth * (modelData.returning ? 0.22 : 0.65)
            path: modelData.points
            z: QGroundControl.zOrderWaypointLines + (modelData.returning ? 0.2 : 0.1)
        }

        onObjectAdded: (index, item) => root.mapControl.addMapItem(item)
        onObjectRemoved: (index, item) => root.mapControl.removeMapItem(item)
    }

    Component {
        id: polygonComponent

        MapPolygon {
            required property bool draft
            property bool highlighted: false
            property bool noFly: false
            readonly property color _outlineColor: noFly ? palette.warningText
                : highlighted ? palette.buttonHighlight : palette.brandPrimary

            border.color: _outlineColor
            border.width: ScreenTools.defaultFontPixelWidth * (draft || highlighted ? 0.35 : 0.2)
            color: Qt.rgba(_outlineColor.r, _outlineColor.g, _outlineColor.b, draft || highlighted ? 0.25 : 0.14)
            z: QGroundControl.zOrderWaypointLines - (highlighted ? 0.5 : 1)
        }
    }

    Component {
        id: areaLabelComponent

        MapQuickItem {
            id: areaLabel

            required property var vertices
            required property string name
            required property bool noFly

            coordinate: vertices.length > 0
                ? QtPositioning.coordinate(vertices[0].latitude_deg, vertices[0].longitude_deg)
                : QtPositioning.coordinate()
            visible: noFly && vertices.length >= 3
            anchorPoint.x: sourceItem.width / 2
            anchorPoint.y: sourceItem.height
            autoFadeIn: false
            z: QGroundControl.zOrderMapItems

            sourceItem: Rectangle {
                width: noFlyLabel.implicitWidth + ScreenTools.defaultFontPixelWidth * 2
                height: noFlyLabel.implicitHeight + ScreenTools.defaultFontPixelWidth
                color: palette.window
                border.color: palette.warningText
                radius: ScreenTools.defaultBorderRadius

                QGCLabel {
                    id: noFlyLabel

                    anchors.centerIn: parent
                    color: palette.warningText
                    font.pointSize: ScreenTools.smallFontPointSize
                    text: qsTr("No-fly · %1\nAll altitudes").arg(areaLabel.name)
                    textFormat: Text.PlainText
                }
            }
        }
    }

    Component {
        id: previewLineComponent

        MapPolyline {
            line.color: root.areaNoFly ? palette.warningText : palette.brandPrimary
            line.width: ScreenTools.defaultFontPixelWidth * 0.35
            path: root.coordinates(root._corners)
            visible: root._corners.length === 2
            z: QGroundControl.zOrderWaypointLines - 1
        }
    }

    Component {
        id: ruleLineComponent

        MapPolyline {
            line.color: palette.buttonHighlight
            line.width: ScreenTools.defaultFontPixelWidth * 0.65
            path: root._rulePath
            visible: root._rulePath.length === 2
            z: QGroundControl.zOrderWaypointLines + 1
        }
    }

    Component {
        id: ruleMarkerComponent

        MapQuickItem {
            anchorPoint.x: ring.width / 2
            anchorPoint.y: ring.height / 2
            autoFadeIn: false
            coordinate: root._rulePoint
            visible: coordinate.isValid
            z: QGroundControl.zOrderMapItems - 0.5

            sourceItem: Item {
                width: ring.width
                height: badge.visible ? ring.height + badge.height : ring.height

                Rectangle {
                    id: ring

                    width: ScreenTools.defaultFontPixelHeight * 2.25
                    height: width
                    radius: width / 2
                    color: "transparent"
                    border.color: palette.buttonHighlight
                    border.width: ScreenTools.defaultFontPixelWidth * 0.4
                }

                Rectangle {
                    id: badge

                    anchors.top: ring.bottom
                    anchors.horizontalCenter: ring.horizontalCenter
                    width: locationLabel.implicitWidth + ScreenTools.defaultFontPixelWidth * 2
                    height: locationLabel.implicitHeight + ScreenTools.defaultFontPixelWidth
                    color: palette.window
                    border.color: palette.buttonHighlight
                    radius: ScreenTools.defaultBorderRadius
                    visible: locationLabel.text.length > 0

                    QGCLabel {
                        id: locationLabel

                        anchors.centerIn: parent
                        font.pointSize: ScreenTools.smallFontPointSize
                        text: root.ruleFocus?.label || ""
                    }
                }
            }
        }
    }

    Repeater {
        model: root._areas

        delegate: Item {
            id: areaDelegate

            required property var modelData
            property var polygon: null
            property var label: null

            Component.onCompleted: {
                polygon = polygonComponent.createObject(root.mapControl, {
                    draft: false,
                    noFly: Qt.binding(() => areaDelegate.modelData.no_fly === true),
                    highlighted: Qt.binding(() => areaDelegate.modelData.id === root.ruleFocus?.areaId),
                    path: Qt.binding(() => root.coordinates(areaDelegate.modelData.vertices))
                })
                root.mapControl.addMapItem(polygon)
                label = areaLabelComponent.createObject(root.mapControl, {
                    vertices: Qt.binding(() => areaDelegate.modelData.vertices),
                    name: Qt.binding(() => areaDelegate.modelData.name),
                    noFly: Qt.binding(() => areaDelegate.modelData.no_fly === true)
                })
                root.mapControl.addMapItem(label)
            }
            Component.onDestruction: {
                if (polygon) {
                    root.mapControl.removeMapItem(polygon)
                    polygon.destroy()
                }
                if (label) {
                    root.mapControl.removeMapItem(label)
                    label.destroy()
                }
            }
        }
    }

    Repeater {
        model: root.drawingArea ? root._corners : []

        delegate: Item {
            id: cornerDelegate

            required property int index
            required property var modelData
            property var marker: null

            Component.onCompleted: {
                marker = cornerComponent.createObject(root.mapControl)
                root.mapControl.addMapItem(marker)
            }
            Component.onDestruction: {
                if (marker) {
                    root.mapControl.removeMapItem(marker)
                    marker.destroy()
                }
            }

            Component {
                id: cornerComponent

                MapQuickItem {
                    anchorPoint.x: sourceItem.width / 2
                    anchorPoint.y: sourceItem.height / 2
                    autoFadeIn: false
                    coordinate: QtPositioning.coordinate(cornerDelegate.modelData.latitude_deg,
                                                         cornerDelegate.modelData.longitude_deg)
                    z: QGroundControl.zOrderMapItems + 1

                    sourceItem: Rectangle {
                        color: palette.window
                        border.color: root.areaNoFly ? palette.warningText : palette.brandPrimary
                        border.width: ScreenTools.defaultFontPixelWidth * 0.2
                        width: ScreenTools.defaultFontPixelHeight * 1.25
                        height: width
                        radius: width / 2

                        QGCLabel {
                            anchors.centerIn: parent
                            font.pointSize: ScreenTools.smallFontPointSize
                            text: String(cornerDelegate.index + 1)
                        }
                    }
                }
            }
        }
    }

    Repeater {
        model: root._points

        delegate: Item {
            id: pointDelegate

            property var dragger: null
            required property int index
            property var marker: null
            required property var modelData

            Component.onCompleted: {
                marker = markerComponent.createObject(root.mapControl);
                root.mapControl.addMapItem(marker);
                dragger = dragComponent.createObject(root.mapControl);
            }
            Component.onDestruction: {
                if (dragger) {
                    dragger.destroy();
                }
                if (marker) {
                    root.mapControl.removeMapItem(marker);
                    marker.destroy();
                }
            }

            Component {
                id: markerComponent

                MapQuickItem {
                    anchorPoint.x: sourceItem.anchorPointX
                    anchorPoint.y: sourceItem.anchorPointY
                    autoFadeIn: false
                    coordinate: QtPositioning.coordinate(pointDelegate.modelData.latitude_deg,
                                                         pointDelegate.modelData.longitude_deg)
                    z: QGroundControl.zOrderMapItems

                    sourceItem: MissionItemIndexLabel {
                        checked: root._editor.selectedWaypoint === pointDelegate.index
                        color: checked ? palette.brandPrimary : palette.mapIndicator
                        enabled: !root.drawingArea
                        index: pointDelegate.index + 1
                        label: ""

                        onClicked: {
                            root.pointSelected();
                            root._editor.selectedWaypoint = pointDelegate.index;
                        }
                    }
                }
            }

            Component {
                id: dragComponent

                MissionItemIndicatorDrag {
                    itemCoordinate: pointDelegate.marker.coordinate
                    itemIndicator: pointDelegate.marker
                    mapControl: root.mapControl
                    visible: root.active && !root.drawingArea && root._editor.canEdit && root._editor.selectedWaypoint
                             === pointDelegate.index

                    onClicked: root.pointSelected()
                    onDragStop: root._editor.setWaypointCoordinate(pointDelegate.index, itemCoordinate.latitude,
                                                                   itemCoordinate.longitude)
                    onItemCoordinateChanged: {
                        if (pointDelegate.marker) {
                            pointDelegate.marker.coordinate = itemCoordinate;
                        }
                    }
                }
            }
        }
    }
}
