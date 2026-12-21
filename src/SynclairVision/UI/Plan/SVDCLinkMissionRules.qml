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
    readonly property var _rules: typeof editor.mission.rules?.filter === "function"
        ? editor.mission.rules.filter(rule => rule && rule.trigger && typeof rule.actions?.map === "function") : []
    readonly property var _waypoints: editor.waypoints
    readonly property var _areas: editor.areas
    readonly property var _commands: editor.missionCommands
    readonly property var _commandSettings: editor.missionCommandSettings
    readonly property string _headingCommandId: "copter/rotate_heading"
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
        let detection = qsTr("Camera sees an object")
        if (rule.condition.class_label)
            detection = qsTr("Camera sees %1").arg(rule.condition.class_label)
        else if (rule.condition.class_id !== undefined)
            detection = qsTr("Camera sees class ID %1").arg(rule.condition.class_id)
        return location ? qsTr("%1 and %2").arg(detection).arg(location) : detection
    }

    function stepText(action) {
        if (!action)
            return qsTr("Unsupported step")
        if (action.type === "wait")
            return qsTr("Wait %1 s").arg(action.duration_s)
        if (action.type === "observe")
            return qsTr("Loiter here for %1 s").arg(action.duration_s)
        if (action.type === "mark_sighting")
            return qsTr("Mark sighting")
        if (action.type === "capture_image")
            return qsTr("Capture image")
        if (action.type === "command") {
            const command = _commands.find(candidate => candidate.id === action.command_id)
            if (action.command_id === _headingCommandId)
                return qsTr("Turn to %1°").arg(action.heading_deg ?? action.command_settings?.heading_deg ?? 0)
            return command ? qsTr("%1 · %2").arg(command.label).arg(command.id)
                : qsTr("Unavailable command · %1").arg(action.command_id)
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
        if (trigger.position?.type === "anywhere")
            return qsTr("Anywhere on leg %1 to %2").arg(index + 1).arg(index + 2)
        return qsTr("At %1% of leg %2 to %3").arg(trigger.position?.percent ?? "?").arg(index + 1).arg(index + 2)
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
                focus.percent = trigger.position?.percent ?? null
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

                    QGCLabel {
                        Layout.fillWidth: true
                        visible: root.editor.readOnly
                        text: JSON.stringify(card.modelData.actions, null, 2)
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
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
            readonly property var commands: root._commands.filter(command => arrival || !command.id.startsWith("plane/"))
            property int legTiming: savedRule?.trigger.type === "leg_progress"
                ? (savedRule.trigger.position.type === "percent" ? SVDCLinkMissionRules.LegTiming.Percentage
                    : SVDCLinkMissionRules.LegTiming.Anywhere) : SVDCLinkMissionRules.LegTiming.Start
            readonly property bool usePercentage: !arrival && legTiming === SVDCLinkMissionRules.LegTiming.Percentage
            property bool needsDetection: !!savedRule?.condition
            property var namedClass: savedRule?.condition?.model ? savedRule.condition : null
            property bool useClassId: savedRule?.condition?.class_id !== undefined && !savedRule.condition.model
            readonly property var detectionChoices: {
                const catalog = root.editor.detectionCatalog
                const choices = [{ kind: "any", label: qsTr("Any class") }]
                for (const item of catalog.classes || []) {
                    choices.push({ kind: "named", label: item.label, class_id: item.class_id,
                                   model: catalog.model, class_label: item.label })
                }
                if (namedClass && !choices.some(choice => isSelectedClass(choice))) {
                    choices.push({ kind: "named", label: qsTr("%1 · saved").arg(namedClass.class_label),
                                   class_id: namedClass.class_id, model: namedClass.model,
                                   class_label: namedClass.class_label })
                }
                choices.push({ kind: "id", label: qsTr("Enter class ID…") })
                return choices
            }
            property bool behaviorsExpanded: false
            property string behaviorId: ""
            property string copyBehaviorId: ""
            property string copyActions: ""
            property bool copyAtWaypoint: false
            property bool confirmRemoveBehavior: false
            readonly property var availableBehaviors: root.editor.behaviors
            readonly property int behaviorIndex: availableBehaviors.findIndex(item => item.behavior_id === behaviorId)
            readonly property var selectedBehavior: behaviorIndex < 0 ? null : availableBehaviors[behaviorIndex]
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
                steps.append({ actionType: "notify", message: "", seconds: "5", commandId: "", heading: "",
                               originalAction: "{}", settingEdits: "{}", timeoutText: "", legacyHeading: false })
            }

            function isSelectedClass(choice) {
                if (choice.kind === "named") {
                    return namedClass && choice.class_id === namedClass.class_id && choice.model === namedClass.model
                        && choice.class_label === namedClass.class_label
                }
                return !namedClass && (choice.kind === "id" ? useClassId : !useClassId)
            }

            function replaceSteps(actions) {
                steps.clear()
                for (const action of actions) {
                    steps.append({ actionType: action.type, message: action.text || "",
                                   seconds: String(action.duration_s ?? 5), commandId: action.command_id || "",
                                   heading: String(action.heading_deg ?? ""), originalAction: JSON.stringify(action),
                                   settingEdits: "{}", timeoutText: String(action.timeout_s ?? ""),
                                   legacyHeading: action.command_id === root._headingCommandId
                                       && (action.heading_deg !== undefined || action.command_settings === undefined) })
                }
            }

            function settingText(index, key) {
                const step = steps.get(index)
                const edits = JSON.parse(step.settingEdits)
                if (edits[key] !== undefined)
                    return edits[key]
                return String(JSON.parse(step.originalAction).command_settings?.[key] ?? "")
            }

            function editSetting(index, key, text) {
                const edits = JSON.parse(steps.get(index).settingEdits)
                edits[key] = text
                steps.setProperty(index, "settingEdits", JSON.stringify(edits))
            }

            function chooseAction(index, type, commandId) {
                const step = steps.get(index)
                if (type !== step.actionType || commandId !== step.commandId) {
                    steps.set(index, { originalAction: "{}", settingEdits: "{}", timeoutText: "", heading: "",
                                      legacyHeading: commandId === root._headingCommandId
                                          && !root._commandSettings[commandId] })
                }
                steps.set(index, { actionType: type, commandId: commandId })
            }

            function stepActions() {
                const actions = []
                for (let i = 0; i < steps.count; ++i) {
                    const step = steps.get(i)
                    const action = JSON.parse(step.originalAction)
                    action.type = step.actionType
                    if (step.actionType === "wait" || step.actionType === "observe") {
                        action.duration_s = Number(step.seconds)
                    } else if (step.actionType === "command") {
                        action.command_id = step.commandId
                        if (step.commandId === root._headingCommandId && step.legacyHeading && step.heading !== "")
                            action.heading_deg = Number(step.heading)
                        else
                            delete action.heading_deg
                        const edits = JSON.parse(step.settingEdits)
                        if (Object.keys(edits).length > 0
                                || (step.commandId === root._headingCommandId && !step.legacyHeading)) {
                            const settings = action.command_settings || {}
                            for (const key of Object.keys(edits)) {
                                if (edits[key] === "")
                                    delete settings[key]
                                else
                                    settings[key] = Number(edits[key])
                            }
                            action.command_settings = settings
                        }
                        if (step.timeoutText !== "")
                            action.timeout_s = Number(step.timeoutText)
                        else
                            delete action.timeout_s
                    } else if (step.actionType === "notify") {
                        action.text = step.message
                    }
                    actions.push(action)
                }
                return actions
            }

            function actionChoices(currentAction) {
                const options = [{ kind: "notify", label: qsTr("Show message"), commandId: "" }]
                if (arrival || currentAction === "wait")
                    options.push({ kind: "wait", label: qsTr("Wait at waypoint"), commandId: "" })
                const observations = [{ kind: "mark_sighting", label: qsTr("Mark sighting"), commandId: "" },
                    { kind: "capture_image", label: qsTr("Capture image"), commandId: "" },
                    { kind: "observe", label: qsTr("Loiter here"), commandId: "" }]
                const canAddObservations = !root.editor.fresh || root.editor.observationActionsAvailable
                for (const observation of observations) {
                    if (canAddObservations || observation.kind === currentAction)
                        options.push(observation)
                }
                if (commands.length > 0 || currentAction === "command")
                    options.push({ kind: "command", label: qsTr("Custom command"), commandId: "" })
                return options
            }

            ListModel { id: steps }

            Connections {
                target: root.editor

                function onBehaviorLoaded(id, actions) {
                    if (dialog.copyBehaviorId === id && dialog.entry === root.editor.currentEntry) {
                        dialog.copyBehaviorId = ""
                        if (dialog.behaviorId !== id || dialog.copyAtWaypoint !== dialog.arrival
                                || dialog.copyActions !== JSON.stringify(dialog.stepActions())) {
                            dialog.error = qsTr("The rule changed while loading. Copy the behavior again.")
                        } else {
                            dialog.replaceSteps(actions)
                        }
                    }
                }
            }

            Component.onCompleted: {
                if (savedRule) {
                    replaceSteps(savedRule.actions)
                } else {
                    appendStep()
                }
                if (needsDetection)
                    root.editor.loadDetectionCatalog()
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
                if (needsDetection && useClassId && !classIdField.acceptableInput) {
                    error = qsTr("Enter a camera class ID from 0 to 32767.")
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
                    if (namedClass) {
                        condition.class_id = namedClass.class_id
                        condition.model = namedClass.model
                        condition.class_label = namedClass.class_label
                    } else if (useClassId) {
                        condition.class_id = Number(classIdField.text)
                    }
                }
                error = root.editor.applyRule(savedRule ? savedRule.id : "", trigger, stepActions(), condition, areaId)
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
                    onActivated: index => {
                        dialog.needsDetection = index === 1
                        if (dialog.needsDetection)
                            root.editor.loadDetectionCatalog()
                    }
                }

                QGCComboBox {
                    Layout.fillWidth: true
                    visible: dialog.needsDetection
                    Accessible.name: qsTr("Camera class")
                    model: dialog.detectionChoices
                    textRole: "label"
                    plainText: true
                    currentIndex: dialog.detectionChoices.findIndex(choice => dialog.isSelectedClass(choice))
                    onActivated: index => {
                        const choice = dialog.detectionChoices[index]
                        dialog.namedClass = choice.kind === "named" ? choice : null
                        dialog.useClassId = choice.kind === "id"
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: dialog.needsDetection && dialog.useClassId

                    QGCLabel { text: qsTr("Camera class ID") }

                    QGCTextField {
                        id: classIdField

                        Layout.fillWidth: true
                        Accessible.name: qsTr("Camera class ID")
                        text: String(dialog.savedRule?.condition?.model ? "" : (dialog.savedRule?.condition?.class_id ?? ""))
                        validator: IntValidator { bottom: 0; top: 32767; locale: "C" }
                    }
                }

                QGCLabel {
                    Layout.fillWidth: true
                    visible: dialog.needsDetection && !!dialog.namedClass
                    text: dialog.namedClass ? qsTr("Camera model %1").arg(dialog.namedClass.model) : ""
                    textFormat: Text.PlainText
                    font.pointSize: ScreenTools.smallFontPointSize
                    wrapMode: Text.Wrap
                }

                QGCLabel {
                    Layout.fillWidth: true
                    visible: dialog.needsDetection && !dialog.namedClass && !dialog.useClassId && !root.editor.busy
                        && root.editor.detectionCatalogAvailable && dialog.detectionChoices.length === 2
                    text: qsTr("To choose a name, set camera class labels in Maintenance.")
                    font.pointSize: ScreenTools.smallFontPointSize
                    wrapMode: Text.Wrap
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
                        required property string heading
                        required property string originalAction
                        required property string settingEdits
                        required property string timeoutText
                        required property bool legacyHeading
                        readonly property var actionChoices: dialog.actionChoices(actionType)
                        readonly property int actionSelection: actionChoices.findIndex(choice =>
                            choice.kind === actionType)
                        readonly property var commandDescriptor: root._commandSettings[commandId] || null
                        readonly property int commandSelection: dialog.commands.findIndex(command =>
                            command.id === commandId)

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
                                    if (choice) {
                                        const commandId = choice.kind === "command"
                                            ? stepRow.commandId || dialog.commands[0]?.id || "" : ""
                                        dialog.chooseAction(stepRow.index, choice.kind, commandId)
                                    }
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

                        QGCComboBox {
                            Layout.fillWidth: true
                            visible: stepRow.actionType === "command"
                            Accessible.name: qsTr("Step %1 custom command").arg(stepRow.index + 1)
                            model: dialog.commands.map(command => ({
                                id: command.id, label: qsTr("%1 · %2").arg(command.label).arg(command.id)
                            }))
                            textRole: "label"
                            plainText: true
                            currentIndex: stepRow.commandSelection
                            alternateText: stepRow.commandSelection < 0
                                ? qsTr("Unavailable command · %1").arg(stepRow.commandId) : ""
                            onActivated: index => {
                                dialog.chooseAction(stepRow.index, "command", dialog.commands[index].id)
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
                            visible: stepRow.actionType === "wait" || stepRow.actionType === "observe"

                            QGCTextField {
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Step %1 duration in seconds").arg(stepRow.index + 1)
                                text: stepRow.seconds
                                validator: IntValidator { bottom: 1; top: 2147483647; locale: "C" }
                                onTextEdited: steps.setProperty(stepRow.index, "seconds", text)
                            }

                            QGCLabel { text: qsTr("whole seconds") }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            visible: stepRow.actionType === "command" && stepRow.commandId === root._headingCommandId
                                && stepRow.legacyHeading

                            QGCTextField {
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Step %1 heading in degrees").arg(stepRow.index + 1)
                                placeholderText: qsTr("0 (north)")
                                text: stepRow.heading
                                validator: IntValidator { bottom: 0; top: 359; locale: "C" }
                                onTextEdited: steps.setProperty(stepRow.index, "heading", text)
                            }

                            QGCLabel { text: qsTr("° from north") }
                        }

                        Repeater {
                            model: stepRow.actionType === "command" && stepRow.commandDescriptor
                                && !stepRow.legacyHeading ? Object.keys(stepRow.commandDescriptor.settings) : []

                            RowLayout {
                                id: settingRow

                                required property string modelData
                                readonly property var descriptor: stepRow.commandDescriptor?.settings[modelData] || {}

                                Layout.fillWidth: true

                                QGCLabel {
                                    text: stepRow.commandId === "plane/orbit_waypoint" ? qsTr("Orbit duration")
                                        : stepRow.commandId === "plane/change_altitude" ? qsTr("Altitude change")
                                        : settingRow.modelData
                                }

                                QGCTextField {
                                    Layout.fillWidth: true
                                    Accessible.name: qsTr("Step %1 setting %2")
                                        .arg(stepRow.index + 1).arg(settingRow.modelData)
                                    text: {
                                        stepRow.settingEdits
                                        return dialog.settingText(stepRow.index, settingRow.modelData)
                                    }
                                    placeholderText: settingRow.descriptor.default == null
                                        ? qsTr("Required") : qsTr("%1 (default)").arg(settingRow.descriptor.default)
                                    validator: DoubleValidator {
                                        bottom: settingRow.descriptor.min ?? -Infinity
                                        top: settingRow.descriptor.max ?? Infinity
                                        decimals: settingRow.descriptor.type === "integer" ? 0 : 1000
                                        locale: "C"
                                    }
                                    onTextEdited: dialog.editSetting(stepRow.index, settingRow.modelData, text)
                                }

                                QGCLabel { text: settingRow.descriptor.unit }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            visible: stepRow.actionType === "command" && !!stepRow.commandDescriptor

                            QGCLabel { text: qsTr("Completion timeout") }

                            QGCTextField {
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Step %1 completion timeout in seconds").arg(stepRow.index + 1)
                                text: stepRow.timeoutText
                                placeholderText: qsTr("%1 (default)")
                                    .arg(stepRow.commandDescriptor?.timeout_s.default ?? 20)
                                validator: IntValidator { bottom: 1; top: 2147483647; locale: "C" }
                                onTextEdited: steps.setProperty(stepRow.index, "timeoutText", text)
                            }

                            QGCLabel { text: qsTr("seconds") }
                        }

                        QGCLabel {
                            Layout.fillWidth: true
                            visible: stepRow.actionType === "command" && !stepRow.commandDescriptor
                            text: qsTr("Settings metadata unavailable. Saved fields are retained unchanged:\n%1")
                                .arg(stepRow.originalAction)
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                        }

                        QGCLabel {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: {
                                switch (stepRow.actionType) {
                                case "mark_sighting":
                                    return qsTr("Save the aircraft position as a sighting.")
                                case "capture_image":
                                    return qsTr("Save a still from the onboard DigiView feed.")
                                case "observe":
                                    return qsTr("Hold the aircraft in place for this duration.")
                                case "command":
                                    if (stepRow.commandSelection < 0)
                                        return qsTr("Choose a command for this mission aircraft and trigger.")
                                    if (stepRow.commandId === "plane/orbit_waypoint")
                                        return qsTr("Circle at the waypoint using the plane’s Guided orbit radius, then continue. "
                                                    + "The timeout allows extra time to establish the orbit.")
                                    if (stepRow.commandId === "plane/change_altitude")
                                        return qsTr("Climb with a positive change or descend with a negative change "
                                                    + "from this waypoint’s saved altitude, then continue.")
                                    let guidance = ""
                                    if (stepRow.commandId === "copter/move_forward")
                                        guidance = qsTr("A negative STEP_M moves backward.")
                                    else if (stepRow.commandId === "copter/move_up"
                                             || stepRow.commandId === "copter/move_down")
                                        guidance = qsTr("STEP_M is used as a magnitude (absolute value).")
                                    else if (stepRow.commandId === "copter/rotate_left")
                                        guidance = qsTr("STEP_DEG is a magnitude. The target uses shortest heading "
                                                       + "error, not a guaranteed left sweep or multiple revolutions.")
                                    return qsTr("%1 The route resumes on completion. "
                                                + "Timeout is a deadline, not run duration.")
                                        .arg(guidance).trim()
                                default:
                                    return ""
                                }
                            }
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

                QGCButton {
                    Layout.fillWidth: true
                    visible: root.editor.behaviorsAvailable
                    enabled: !root.editor.busy
                    text: dialog.behaviorsExpanded ? qsTr("Reusable behaviors ▾") : qsTr("Reusable behaviors ▸")
                    onClicked: {
                        dialog.behaviorsExpanded = !dialog.behaviorsExpanded
                        if (dialog.behaviorsExpanded)
                            root.editor.loadBehaviors()
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: dialog.behaviorsExpanded && root.editor.behaviorsAvailable

                    RowLayout {
                        Layout.fillWidth: true

                        QGCComboBox {
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Reusable behavior")
                            model: dialog.availableBehaviors
                            textRole: "name"
                            plainText: true
                            currentIndex: dialog.behaviorIndex
                            displayText: dialog.behaviorIndex < 0 ? qsTr("Choose a behavior…") : currentText
                            onActivated: index => {
                                dialog.confirmRemoveBehavior = false
                                dialog.behaviorId = dialog.availableBehaviors[index].behavior_id
                            }
                        }

                        QGCButton {
                            text: qsTr("Copy steps")
                            enabled: root.editor.canEdit && !!dialog.selectedBehavior
                                && (dialog.arrival || !dialog.selectedBehavior.waypoint_only)
                            onClicked: {
                                dialog.copyBehaviorId = dialog.behaviorId
                                dialog.copyActions = JSON.stringify(dialog.stepActions())
                                dialog.copyAtWaypoint = dialog.arrival
                                dialog.error = ""
                                root.editor.loadBehavior(dialog.behaviorId, dialog.arrival)
                            }
                        }

                        QGCButton {
                            text: qsTr("Remove")
                            enabled: root.editor.canEdit && !!dialog.selectedBehavior
                            onClicked: dialog.confirmRemoveBehavior = !dialog.confirmRemoveBehavior
                        }
                    }

                    QGCLabel {
                        Layout.fillWidth: true
                        visible: !!dialog.selectedBehavior
                        text: dialog.selectedBehavior?.waypoint_only && !dialog.arrival
                            ? qsTr("This behavior contains a wait and can only be used at a waypoint.")
                            : qsTr("Copy steps replaces the steps in this rule.")
                        font.pointSize: ScreenTools.smallFontPointSize
                        wrapMode: Text.Wrap
                    }

                    QGCButton {
                        Layout.fillWidth: true
                        visible: dialog.confirmRemoveBehavior && !!dialog.selectedBehavior
                        enabled: root.editor.canEdit
                        text: qsTr("Confirm removal from behavior library")
                        onClicked: {
                            dialog.confirmRemoveBehavior = false
                            root.editor.deleteBehavior(dialog.behaviorId)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        QGCTextField {
                            id: behaviorName

                            Layout.fillWidth: true
                            Accessible.name: qsTr("New behavior name")
                            placeholderText: qsTr("New behavior name")
                        }

                        QGCButton {
                            text: qsTr("Save steps")
                            enabled: root.editor.canEdit && steps.count > 0 && behaviorName.text.trim().length > 0
                            onClicked: root.editor.saveBehavior(behaviorName.text.trim(), dialog.stepActions())
                        }
                    }

                    QGCLabel {
                        Layout.fillWidth: true
                        visible: root.editor.ruleResourceMessage.length > 0
                        text: root.editor.ruleResourceMessage
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                    }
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
