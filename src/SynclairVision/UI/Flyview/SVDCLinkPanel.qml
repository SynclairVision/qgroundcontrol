pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls
import QGroundControl.SynclairVisionUI

Item {
    id: root

    width: ScreenTools.defaultFontPixelHeight * 15
    height: Math.min(maximumHeight, implicitHeight)
    clip: true
    implicitHeight: (favoritesOnly ? 0 : fixedContent.implicitHeight + margin * 2)
        + (commandList.contentHeight > 0 ? commandList.contentHeight + (favoritesOnly ? 0 : margin) : 0)

    property real maximumHeight: parent ? parent.height : implicitHeight
    property var client: SVBackend.dclink
    property var favoriteCommands: []
    property bool favoritesOnly: false
    property bool expanded: false
    readonly property real minimumWidth: ScreenTools.defaultFontPixelWidth * 18
    readonly property int visibleFavoriteCount: _favorites.length
    readonly property real margin: ScreenTools.defaultFontPixelHeight * 0.25
    readonly property real minimumHeight: favoritesOnly
        ? (visibleFavoriteCount > 0 ? ScreenTools.defaultFontPixelHeight * 1.75 : 0)
        : fixedContent.implicitHeight + margin * 2
    readonly property var _actions: client ? client.actions : []
    readonly property var _favoriteIds: normalizedFavorites(favoriteCommands)
    readonly property var _favorites: _actions.filter(action => isFavorite(action.command))
    readonly property var _otherActions: _actions.filter(action => !isFavorite(action.command))

    signal favoriteCommandsChangedByUser(var commands)

    function normalizedFavorites(values: var): var {
        const commands = []
        // Qt Settings restores string lists as QML sequences rather than JavaScript arrays.
        if (!values || typeof values !== "object" || !Number.isInteger(values.length) || values.length < 0)
            return commands
        for (let index = 0; index < values.length; ++index) {
            const command = values[index]
            if (typeof command === "string" && command.length > 0 && commands.indexOf(command) === -1)
                commands.push(command)
        }
        return commands
    }

    function isFavorite(command: string): bool {
        return _favoriteIds.indexOf(command) !== -1
    }

    function toggleFavorite(command: string) {
        const commands = _favoriteIds.slice()
        const index = commands.indexOf(command)
        if (index < 0)
            commands.push(command)
        else
            commands.splice(index, 1)
        favoriteCommandsChangedByUser(commands)
    }

    onVisibleChanged: {
        if (!visible)
            expanded = false
    }

    SVBackground {
        anchors.fill: parent
        radius: ScreenTools.defaultBorderRadius
        transparentBackground: root.favoritesOnly
    }

    ColumnLayout {
        id: fixedContent

        x: root.margin
        y: root.margin
        width: Math.max(0, root.width - root.margin * 2)
        spacing: root.margin
        visible: !root.favoritesOnly

        SVDCLinkButton {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Accessible.name: qsTr("Show or hide other commands")
            checkable: true
            checked: root.expanded
            text: root.expanded ? qsTr("Commands ▾") : qsTr("Commands ▸")
            onClicked: root.expanded = !root.expanded
        }

    }

    Flickable {
        id: commandList

        x: root.favoritesOnly ? 0 : root.margin
        y: root.favoritesOnly ? 0 : fixedContent.y + fixedContent.height + root.margin
        width: Math.max(0, root.width - (root.favoritesOnly ? 0 : root.margin * 2))
        height: Math.max(0, root.height - y - (root.favoritesOnly ? 0 : root.margin))
        clip: true
        contentWidth: width
        contentHeight: listContent.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: listContent

            width: commandList.width
            spacing: root.margin

            Repeater {
                model: root._favorites

                delegate: CommandRow {
                    required property var modelData

                    Layout.fillWidth: true
                    action: modelData
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: root.client ? root.client.availabilityReason : ""
                visible: !root.favoritesOnly && !!root.client && root.client.connected && text.length > 0
                font.pointSize: ScreenTools.smallFontPointSize
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
            }

            QGCLabel {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: root.client ? root.client.feedback : ""
                visible: !root.favoritesOnly && text.length > 0
                font.pointSize: ScreenTools.smallFontPointSize
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
            }

            Repeater {
                model: !root.favoritesOnly && root.expanded ? root._otherActions : []

                delegate: CommandRow {
                    required property var modelData

                    Layout.fillWidth: true
                    action: modelData
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: root._otherActions.length > 0 ? qsTr("Star commands to keep them visible.")
                    : qsTr("No other commands available.")
                visible: !root.favoritesOnly && root.expanded
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.WordWrap
            }
        }
    }

    Popup {
        id: hookPopup

        property string command
        property string commandLabel
        property string formError
        readonly property var form: root.client && root.client.hookForm.command === command
            ? root.client.hookForm : ({})
        readonly property bool pending: root.client && root.client.hookPending
        readonly property bool listed: root._actions.some(action => action.hookForm && action.command === command)

        parent: Overlay.overlay
        padding: ScreenTools.defaultFontPixelHeight * 0.6
        width: Math.min(ScreenTools.defaultFontPixelHeight * 24, parent ? parent.width - padding * 2 : 0)
        height: Math.min(formContents.implicitHeight + padding * 2, parent ? parent.height - padding * 2 : 0)
        x: parent ? (parent.width - width) / 2 : 0
        y: parent ? (parent.height - height) / 2 : 0
        modal: true
        focus: true

        function submit() {
            formError = ""
            const argumentsByName = {}
            for (let index = 0; index < argumentRows.count; ++index) {
                const field = argumentRows.itemAt(index)
                if (!field.valid) {
                    formError = qsTr("Enter a valid value for %1.").arg(field.modelData.label)
                    return
                }
                argumentsByName[field.modelData.name] = field.value
            }
            root.client.runHookCommand(command, argumentsByName)
        }

        QGCPalette { id: hookPalette }

        background: Rectangle {
            color: hookPalette.window
            border.color: hookPalette.windowShadeLight
            radius: ScreenTools.defaultBorderRadius
        }

        contentItem: ScrollView {
            id: hookScroll

            clip: true
            contentWidth: availableWidth
            contentHeight: formContents.implicitHeight

            ColumnLayout {
                id: formContents

                width: hookScroll.availableWidth
                spacing: root.margin

                QGCLabel {
                    Layout.fillWidth: true
                    text: hookPopup.commandLabel
                    textFormat: Text.PlainText
                    font.bold: true
                }

                Repeater {
                    id: argumentRows

                    model: hookPopup.form.arguments || []

                    delegate: ColumnLayout {
                        id: fieldRow

                        required property var modelData
                        readonly property string type: modelData.type
                        readonly property var value: type === "boolean" ? toggle.checked
                            : type === "string" ? valueField.text : Number(valueField.text)
                        readonly property bool valid: type === "boolean"
                            || (valueField.text.trim().length > 0 && (type === "string"
                                || (type === "number" && Number.isFinite(value))
                                || (type === "integer" && Number.isInteger(value)
                                    && value >= -2147483648 && value <= 2147483647)))

                        Layout.fillWidth: true
                        enabled: !hookPopup.pending
                        spacing: root.margin

                        QGCLabel {
                            Layout.fillWidth: true
                            visible: fieldRow.type !== "boolean"
                            text: fieldRow.modelData.label
                            textFormat: Text.PlainText
                        }

                        QGCTextField {
                            id: valueField

                            Layout.fillWidth: true
                            visible: fieldRow.type !== "boolean"
                            Accessible.name: fieldRow.modelData.label
                        }

                        QGCCheckBox {
                            id: toggle

                            Layout.fillWidth: true
                            visible: fieldRow.type === "boolean"
                            text: fieldRow.modelData.label
                            contentItem: QGCLabel {
                                leftPadding: toggle.indicator.width + toggle.spacing
                                text: toggle.text
                                textFormat: Text.PlainText
                            }
                        }
                    }
                }

                QGCLabel {
                    Layout.fillWidth: true
                    text: hookPopup.formError || (root.client ? root.client.hookFeedback : "")
                    visible: text.length > 0
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }

                RowLayout {
                    Layout.fillWidth: true

                    SVDCLinkButton {
                        Layout.fillWidth: true
                        text: qsTr("Close")
                        onClicked: hookPopup.close()
                    }

                    SVDCLinkButton {
                        Layout.fillWidth: true
                        text: qsTr("Reload form")
                        visible: hookPopup.listed && hookPopup.form.available !== true && !hookPopup.pending
                        onClicked: {
                            if (root.client)
                                root.client.requestHookForm(hookPopup.command)
                        }
                    }

                    SVDCLinkButton {
                        Layout.fillWidth: true
                        text: qsTr("Run")
                        visible: hookPopup.form.available === true
                        enabled: !hookPopup.pending
                        onClicked: hookPopup.submit()
                    }
                }
            }
        }
    }

    component CommandRow: ColumnLayout {
        id: commandRow

        required property var action
        readonly property bool favorite: root.isFavorite(action.command)
        spacing: root.margin

        RowLayout {
            Layout.fillWidth: true
            spacing: root.margin

            SVDCLinkButton {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: commandRow.action.label
                enabled: commandRow.action.enabled === true
                description: commandRow.action.enabled && commandRow.action.holdSourceSelectable === true
                    ? qsTr("Use the Hold source configured in DCLink") : commandRow.action.reason
                onClicked: {
                    if (!root.client)
                        return
                    if (commandRow.action.hookForm === true) {
                        if (root.client.requestHookForm(commandRow.action.command)) {
                            hookPopup.command = commandRow.action.command
                            hookPopup.commandLabel = commandRow.action.label
                            hookPopup.formError = ""
                            hookPopup.open()
                        }
                    } else {
                        root.client.startAction(commandRow.action.command)
                    }
                }
            }

            SVDCLinkButton {
                id: holdSourceButton

                Layout.preferredWidth: height
                Accessible.name: qsTr("Choose Hold navigation source")
                text: "▾"
                description: qsTr("Choose a source for this Hold request")
                visible: commandRow.action.holdSourceSelectable === true
                enabled: commandRow.action.enabled === true
                onClicked: holdSourceMenu.open()

                QGCMenu {
                    id: holdSourceMenu

                    y: holdSourceButton.height

                    QGCMenuItem {
                        text: qsTr("Hold with autopilot")
                        onTriggered: { if (root.client) root.client.startHold(false) }
                    }

                    QGCMenuItem {
                        text: qsTr("Hold with MyggNav")
                        onTriggered: { if (root.client) root.client.startHold(true) }
                    }
                }
            }

            SVDCLinkButton {
                Layout.preferredWidth: height
                Accessible.name: commandRow.favorite ? qsTr("Remove %1 from favorites").arg(commandRow.action.label)
                    : qsTr("Favorite %1").arg(commandRow.action.label)
                checkable: true
                checked: commandRow.favorite
                text: commandRow.favorite ? "★" : "☆"
                description: commandRow.favorite ? qsTr("Remove favorite") : qsTr("Keep visible in video")
                visible: !root.favoritesOnly
                onClicked: root.toggleFavorite(commandRow.action.command)
            }
        }

        QGCLabel {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: commandRow.action.reason
            visible: !root.favoritesOnly && text.length > 0 && root.client && text !== root.client.availabilityReason
            font.pointSize: ScreenTools.smallFontPointSize
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
        }
    }
}
