pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls

ColumnLayout {
    id: root

    enum LegTiming {
        Start,
        Anywhere,
        Percentage
    }

    required property var editor
    required property bool editingArea
    property bool expanded: false
    readonly property var mapFocus: focusForRule(_rules.find(rule => rule.id === _mapRuleId))
    readonly property var _rules: editor.readOnly ? [] : (editor.mission.rules || [])
    readonly property var _waypoints: editor.waypoints
    readonly property var _areas: editor.areas
    readonly property var _commands: editor.missionCommands
    readonly property string _entry: editor.currentEntry
    readonly property bool _brokenReference: _rules.some(rule => triggerIndex(rule.trigger) < 0)
    readonly property bool _missingArea: _rules.some(rule => rule.area_id && !areaForRule(rule))
    property string _mapRuleId: ""

    signal mapFocusRequested

    function areaForRule(rule) {
        return rule?.area_id ? _areas.find(area => area.id === rule.area_id) : undefined
    }

    function conditionText(rule) {
        const area = areaForRule(rule)
        const location = area ? qsTr("Inside %1").arg(area.name) : (rule.area_id ? qsTr("Area removed") : "")
        if (!rule.condition)
            return location || qsTr("No conditions")
        const detection = rule.condition.class_id !== undefined
            ? qsTr("Camera sees class ID %1").arg(rule.condition.class_id) : qsTr("Camera sees an object")
        return location ? qsTr("%1 and %2").arg(detection).arg(location) : detection
    }

    function stepText(action) {
        if (action.type === "wait")
            return qsTr("Wait %1 s").arg(action.duration_s)
        if (action.type === "command") {
            const command = _commands.find(candidate => candidate.id === action.command_id)
            return command?.label || qsTr("Unavailable command · %1").arg(action.command_id)
        }
        return action.text ? qsTr("Show “%1”").arg(action.text) : qsTr("Show message")
    }

    function triggerIndex(trigger) {
        if (!trigger)
            return -1
        const leg = trigger.type !== "waypoint_reached"
        return _waypoints.findIndex((point, index) => leg
            ? point.id === trigger.from_waypoint_id && index + 1 < _waypoints.length
                && _waypoints[index + 1].id === trigger.to_waypoint_id
            : point.id === trigger.waypoint_id)
    }

    function triggerText(trigger) {
        const index = triggerIndex(trigger)
        if (index < 0)
            return qsTr("Choose a waypoint or leg again")
        if (trigger.type === "waypoint_reached")
            return qsTr("On reaching waypoint %1").arg(index + 1)
        if (trigger.type === "leg_started")
            return qsTr("Leaving waypoint %1 for %2").arg(index + 1).arg(index + 2)
        if (trigger.position.type === "anywhere")
            return qsTr("Anywhere on leg %1 to %2").arg(index + 1).arg(index + 2)
        return qsTr("At %1% of leg %2 to %3").arg(trigger.position.percent).arg(index + 1).arg(index + 2)
    }

    function openRule(rule) {
        editFactory.open({ title: rule ? qsTr("Edit rule") : qsTr("Add rule"),
                           entry: editor.currentEntry, savedRule: rule })
    }

    function focusForRule(rule) {
        const index = triggerIndex(rule?.trigger)
        const area = areaForRule(rule)
        const focus = { points: [], areaId: area?.id || "", vertices: area?.vertices || [], percent: null, label: "" }
        if (index >= 0) {
            const trigger = rule.trigger
            const arrival = trigger.type === "waypoint_reached"
            focus.points = _waypoints.slice(index, index + (arrival ? 1 : 2))
            if (trigger.type === "leg_progress") {
                focus.percent = trigger.position.percent ?? null
                focus.label = focus.percent === null ? "" : qsTr("%1%").arg(focus.percent)
            } else {
                focus.percent = 0
                focus.label = arrival ? "" : qsTr("Leg start")
            }
        }
        return focus
    }

    function clearMapFocus() {
        _mapRuleId = ""
    }

    on_EntryChanged: clearMapFocus()
    onEditingAreaChanged: if (editingArea) clearMapFocus()
    onExpandedChanged: if (!expanded) clearMapFocus()
    onVisibleChanged: if (!visible) clearMapFocus()

    QGCPalette { id: palette }

    QGCButton {
        Layout.fillWidth: true
        text: (root.expanded ? qsTr("Rules (%1) ▾") : qsTr("Rules (%1) ▸")).arg(root._rules.length)
        onClicked: root.expanded = !root.expanded
    }

    QGCLabel {
        Layout.fillWidth: true
        visible: root._brokenReference
        text: qsTr("A route edit changed a waypoint or leg used by a rule. Update the affected rule before saving.")
        wrapMode: Text.Wrap
    }

    QGCLabel {
        Layout.fillWidth: true
        visible: root._missingArea
        text: qsTr("Choose a new area for the affected rule or remove its area restriction before saving.")
        wrapMode: Text.Wrap
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: root.expanded

        QGCLabel {
            Layout.fillWidth: true
            visible: root._rules.length === 0
            text: root._waypoints.length === 0 ? qsTr("Add a waypoint to create a rule.")
                : qsTr("Add steps that run at a waypoint or along a leg.")
            wrapMode: Text.WordWrap
        }

        Repeater {
            model: root._rules

            Rectangle {
                id: card

                required property int index
                required property var modelData
                readonly property bool mapSelected: root._mapRuleId === modelData.id
                readonly property real padding: ScreenTools.defaultFontPixelWidth
                readonly property bool hasLocation: root.triggerIndex(modelData.trigger) >= 0
                    || !!root.areaForRule(modelData)

                Layout.fillWidth: true
                implicitHeight: cardContent.implicitHeight + padding * 2
                color: palette.windowShade
                border.color: mapSelected ? palette.buttonHighlight : palette.windowShadeLight
                radius: ScreenTools.defaultBorderRadius

                ColumnLayout {
                    id: cardContent

                    anchors.fill: parent
                    anchors.margins: card.padding

                    QGCLabel {
                        Layout.fillWidth: true
                        font.bold: true
                        text: qsTr("Rule %1").arg(card.index + 1)
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2

                        QGCLabel {
                            Layout.alignment: Qt.AlignTop
                            font.bold: true
                            text: qsTr("When")
                        }

                        QGCLabel {
                            Layout.fillWidth: true
                            color: root.triggerIndex(card.modelData.trigger) < 0 ? palette.warningText : palette.text
                            text: root.triggerText(card.modelData.trigger)
                            wrapMode: Text.Wrap
                        }

                        QGCLabel {
                            Layout.alignment: Qt.AlignTop
                            font.bold: true
                            text: qsTr("Only if")
                        }

                        QGCLabel {
                            Layout.fillWidth: true
                            text: root.conditionText(card.modelData)
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                        }

                        QGCLabel {
                            Layout.alignment: Qt.AlignTop
                            font.bold: true
                            text: qsTr("Do")
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0

                            Repeater {
                                model: card.modelData.actions

                                QGCLabel {
                                    required property int index
                                    required property var modelData

                                    Layout.fillWidth: true
                                    text: card.modelData.actions.length > 1
                                        ? qsTr("%1. %2").arg(index + 1).arg(root.stepText(modelData))
                                        : root.stepText(modelData)
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        QGCButton {
                            Layout.fillWidth: true
                            enabled: card.hasLocation && !root.editingArea
                            checked: card.mapSelected
                            pointSize: ScreenTools.smallFontPointSize
                            text: card.mapSelected ? qsTr("Clear highlight") : qsTr("Show on map")
                            onClicked: {
                                if (card.mapSelected) {
                                    root.clearMapFocus()
                                } else {
                                    root._mapRuleId = card.modelData.id
                                    root.mapFocusRequested()
                                }
                            }
                        }

                        QGCButton {
                            visible: root.editor.canEdit && !root.editingArea
                            pointSize: ScreenTools.smallFontPointSize
                            text: qsTr("Edit")
                            onClicked: root.openRule(card.modelData)
                        }

                        QGCButton {
                            visible: root.editor.canEdit && !root.editingArea
                            pointSize: ScreenTools.smallFontPointSize
                            text: qsTr("More")
                            Accessible.name: qsTr("More actions for rule %1").arg(card.index + 1)
                            onClicked: ruleMenu.popup()

                            QGCMenu {
                                id: ruleMenu

                                QGCMenuItem {
                                    text: qsTr("Move up")
                                    enabled: card.index > 0
                                    onTriggered: root.editor.moveRule(card.index, card.index - 1)
                                }

                                QGCMenuItem {
                                    text: qsTr("Move down")
                                    enabled: card.index + 1 < root._rules.length
                                    onTriggered: root.editor.moveRule(card.index, card.index + 1)
                                }

                                QGCMenuItem {
                                    text: qsTr("Remove rule")
                                    onTriggered: root.editor.removeRule(card.index)
                                }
                            }
                        }
                    }
                }
            }
        }

        QGCButton {
            Layout.fillWidth: true
            visible: root.editor.canEdit
            enabled: root._waypoints.length > 0 && root._rules.length < 16 && !root.editingArea
            text: qsTr("Add rule")
            onClicked: root.openRule(null)
        }
    }

    QGCPopupDialogFactory {
        id: editFactory
        dialogComponent: editComponent
    }

    Component {
        id: editComponent

        QGCPopupDialog {
            id: dialog

            required property string entry
            required property var savedRule
            property bool arrival: !savedRule || savedRule.trigger.type === "waypoint_reached"
            property int legTiming: savedRule?.trigger.type === "leg_progress"
                ? (savedRule.trigger.position.type === "percent" ? SVDCLinkMissionRules.LegTiming.Percentage
                    : SVDCLinkMissionRules.LegTiming.Anywhere) : SVDCLinkMissionRules.LegTiming.Start
            readonly property bool usePercentage: !arrival && legTiming === SVDCLinkMissionRules.LegTiming.Percentage
            property bool needsDetection: !!savedRule?.condition
            property string areaId: savedRule?.area_id || ""
            readonly property var areaChoices: [{ id: "", name: qsTr("No area restriction") }]
                .concat(Array.from(root._areas))
            readonly property int areaSelection: areaChoices.findIndex(area => area.id === areaId)
            property string first: savedRule
                ? (arrival ? savedRule.trigger.waypoint_id || "" : savedRule.trigger.from_waypoint_id || "")
                : (root._waypoints[root.editor.selectedWaypoint]?.id || root._waypoints[0]?.id || "")
            property string last: savedRule && !arrival ? savedRule.trigger.to_waypoint_id || "" : ""
            property string error: ""
            readonly property var choices: root._waypoints.filter((point, index) =>
                arrival || index + 1 < root._waypoints.length).map((point, index) => {
                    return { first: point.id, last: arrival ? "" : root._waypoints[index + 1].id,
                             label: arrival ? qsTr("Waypoint %1").arg(index + 1)
                                            : qsTr("Waypoint %1 to %2").arg(index + 1).arg(index + 2) }
                })
            readonly property int selection: choices.findIndex(choice => choice.first === first && choice.last === last)

            buttons: Dialog.Apply | Dialog.Cancel
            acceptButtonEnabled: root.editor.canEdit && entry === root.editor.currentEntry
                && selection >= 0 && areaSelection >= 0 && steps.count > 0

            function appendStep() {
                steps.append({ actionType: "notify", message: "", seconds: "5", commandId: "" })
            }

            function actionChoices(allowWait) {
                const options = [{ kind: "notify", label: qsTr("Show message"), commandId: "" }]
                if (allowWait)
                    options.push({ kind: "wait", label: qsTr("Wait at waypoint"), commandId: "" })
                for (const command of root._commands)
                    options.push({ kind: "command", label: command.label, commandId: command.id })
                return options
            }

            ListModel { id: steps }

            Component.onCompleted: {
                if (!savedRule) {
                    appendStep()
                    return
                }
                for (const action of savedRule.actions) {
                    steps.append({ actionType: action.type, message: action.text || "",
                                   seconds: String(action.duration_s || 5), commandId: action.command_id || "" })
                }
            }

            onAccepted: {
                if (!acceptButtonEnabled) {
                    preventClose = true
                    return
                }
                if (usePercentage && !percentageField.acceptableInput) {
                    error = qsTr("Enter a whole percentage from 0 to 100.")
                    preventClose = true
                    return
                }
                if (needsDetection && classIdField.text.length > 0 && !classIdField.acceptableInput) {
                    error = qsTr("Enter a camera class ID from 0 to 32767 or leave it blank for any class.")
                    preventClose = true
                    return
                }
                const trigger = arrival ? { type: "waypoint_reached", waypoint_id: first }
                    : { type: "leg_started", from_waypoint_id: first, to_waypoint_id: last }
                if (!arrival && legTiming !== SVDCLinkMissionRules.LegTiming.Start) {
                    trigger.type = "leg_progress"
                    trigger.position = usePercentage
                        ? { type: "percent", percent: Number(percentageField.text) } : { type: "anywhere" }
                }
                const condition = {}
                if (needsDetection) {
                    condition.type = "detection_present"
                    if (classIdField.text.length > 0)
                        condition.class_id = Number(classIdField.text)
                }
                const actions = []
                for (let i = 0; i < steps.count; ++i) {
                    const step = steps.get(i)
                    if (step.actionType === "wait") {
                        actions.push({ type: "wait", duration_s: Number(step.seconds) })
                    } else if (step.actionType === "command") {
                        actions.push({ type: "command", command_id: step.commandId })
                    } else {
                        actions.push({ type: "notify", text: step.message })
                    }
                }
                error = root.editor.applyRule(savedRule ? savedRule.id : "", trigger, actions, condition, areaId)
                preventClose = error.length > 0
            }

            ColumnLayout {
                width: Math.min(ScreenTools.defaultFontPixelWidth * 50, dialog.maxContentAvailableWidth)

                QGCLabel {
                    font.bold: true
                    text: qsTr("When")
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Trigger")
                    model: [qsTr("Reach waypoint"), qsTr("On a leg")]
                    currentIndex: dialog.arrival ? 0 : 1
                    onActivated: index => {
                        const previous = dialog.first
                        dialog.arrival = index === 0
                        const choice = dialog.choices.find(item => item.first === previous) || dialog.choices[0]
                        dialog.first = choice?.first || ""
                        dialog.last = choice?.last || ""
                    }
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Waypoint or leg")
                    model: dialog.choices
                    textRole: "label"
                    currentIndex: dialog.selection
                    displayText: dialog.selection < 0
                        ? (dialog.choices.length === 0 ? qsTr("Add a second waypoint") : qsTr("Choose waypoint or leg…"))
                        : currentText

                    onActivated: index => {
                        const choice = dialog.choices[index]
                        dialog.first = choice.first
                        dialog.last = choice.last
                    }
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    visible: !dialog.arrival
                    Accessible.name: qsTr("When on the leg")
                    model: [qsTr("Start of leg"), qsTr("Anywhere on the leg"), qsTr("At a percentage")]
                    currentIndex: dialog.legTiming
                    onActivated: index => dialog.legTiming = index
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: dialog.usePercentage

                    QGCTextField {
                        id: percentageField

                        Layout.fillWidth: true
                        Accessible.name: qsTr("Leg progress percentage")
                        text: String(dialog.savedRule?.trigger.position?.percent ?? 50)
                        validator: IntValidator { bottom: 0; top: 100; locale: "C" }
                    }

                    QGCLabel { text: qsTr("% of the leg") }
                }

                QGCLabel {
                    font.bold: true
                    text: qsTr("Only if")
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Condition")
                    model: [qsTr("Always"), qsTr("Camera sees an object")]
                    currentIndex: dialog.needsDetection ? 1 : 0
                    onActivated: index => dialog.needsDetection = index === 1
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: dialog.needsDetection

                    QGCLabel { text: qsTr("Camera class ID (optional)") }

                    QGCTextField {
                        id: classIdField

                        Layout.fillWidth: true
                        Accessible.name: qsTr("Camera class ID (optional)")
                        placeholderText: qsTr("Any class")
                        text: String(dialog.savedRule?.condition?.class_id ?? "")
                        validator: IntValidator { bottom: 0; top: 32767; locale: "C" }
                    }
                }

                QGCLabel {
                    text: qsTr("Area")
                    visible: dialog.areaChoices.length > 1 || dialog.areaId.length > 0
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    visible: dialog.areaChoices.length > 1 || dialog.areaId.length > 0
                    Accessible.name: qsTr("Area restriction")
                    model: dialog.areaChoices
                    textRole: "name"
                    plainText: true
                    currentIndex: dialog.areaSelection
                    displayText: dialog.areaSelection < 0 ? qsTr("Choose an area again") : currentText
                    onActivated: index => dialog.areaId = dialog.areaChoices[index].id
                }

                QGCLabel {
                    Layout.fillWidth: true
                    text: qsTr("Do these steps in order")
                    font.bold: true
                }

                Repeater {
                    model: steps

                    ColumnLayout {
                        id: stepRow

                        required property int index
                        required property string actionType
                        required property string message
                        required property string seconds
                        required property string commandId
                        readonly property var actionChoices: dialog.actionChoices(
                            dialog.arrival || actionType === "wait")
                        readonly property int actionSelection: actionChoices.findIndex(choice =>
                            choice.kind === actionType && choice.commandId === commandId)

                        Layout.fillWidth: true

                        RowLayout {
                            Layout.fillWidth: true

                            QGCLabel { text: String(stepRow.index + 1) }

                            QGCComboBox {
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Step %1 action").arg(stepRow.index + 1)
                                model: stepRow.actionChoices
                                textRole: "label"
                                plainText: true
                                currentIndex: stepRow.actionSelection
                                alternateText: stepRow.actionSelection < 0
                                    ? qsTr("Unavailable command · %1").arg(stepRow.commandId) : ""
                                onActivated: index => {
                                    const choice = stepRow.actionChoices[index]
                                    if (choice)
                                        steps.set(stepRow.index, { actionType: choice.kind,
                                                                   commandId: choice.commandId })
                                }
                            }

                            QGCButton {
                                text: "↑"
                                Accessible.name: qsTr("Move step up")
                                enabled: stepRow.index > 0
                                onClicked: steps.move(stepRow.index, stepRow.index - 1, 1)
                            }

                            QGCButton {
                                text: "↓"
                                Accessible.name: qsTr("Move step down")
                                enabled: stepRow.index + 1 < steps.count
                                onClicked: steps.move(stepRow.index, stepRow.index + 1, 1)
                            }

                            QGCButton {
                                text: qsTr("Remove")
                                onClicked: steps.remove(stepRow.index)
                            }
                        }

                        QGCTextField {
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Step %1 message").arg(stepRow.index + 1)
                            visible: stepRow.actionType === "notify"
                            placeholderText: qsTr("Message to show in Fly View")
                            text: stepRow.message
                            onTextEdited: steps.setProperty(stepRow.index, "message", text)
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            visible: stepRow.actionType === "wait"

                            QGCTextField {
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Wait seconds")
                                text: stepRow.seconds
                                validator: IntValidator { bottom: 1; top: 60; locale: "C" }
                                onTextEdited: steps.setProperty(stepRow.index, "seconds", text)
                            }

                            QGCLabel { text: qsTr("seconds (1–60)") }
                        }

                        QGCLabel {
                            Layout.fillWidth: true
                            visible: stepRow.actionType === "command"
                            text: stepRow.actionSelection < 0
                                ? qsTr("Choose another step or refresh a compatible DCLink.")
                                : qsTr("The route resumes when the command completes.")
                            font.pointSize: ScreenTools.smallFontPointSize
                            wrapMode: Text.Wrap
                        }
                    }
                }

                QGCButton {
                    Layout.fillWidth: true
                    enabled: steps.count < 4
                    text: qsTr("Add step")
                    onClicked: dialog.appendStep()
                }

                QGCLabel {
                    Layout.fillWidth: true
                    text: {
                        if (dialog.error.length > 0)
                            return dialog.error
                        if (!dialog.arrival && dialog.legTiming === SVDCLinkMissionRules.LegTiming.Anywhere)
                            return dialog.needsDetection || dialog.areaId.length > 0
                                ? qsTr("Runs once on the first match on this leg.")
                                : qsTr("With no condition, this runs at the start of the leg.")
                        if (dialog.needsDetection || dialog.areaId.length > 0)
                            return qsTr("DCLink checks the conditions once at the selected point.")
                        if (dialog.usePercentage)
                            return qsTr("Runs once when the aircraft reaches or crosses this point.")
                        return qsTr("The route continues when the steps finish.")
                    }
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
