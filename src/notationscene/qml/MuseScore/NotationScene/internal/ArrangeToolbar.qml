/*
 * SPDX-License-Identifier: GPL-3.0-only
 * VibeScore - MuseScore Studio for mobile devices
 *
 * Copyright (C) 2026 VibeScore contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
import QtQuick

import Muse.Ui
import Muse.UiComponents

//! The tools of "Arrange" (see FreeBlocksTool): what to put on the page, and the format of what is selected
Item {
    id: root

    required property var tool

    property NavigationSection navigationSection: null
    property int navigationOrder: 0

    // The values of FreeBlocksTool::InsertType
    readonly property int typeStaff: 0
    readonly property int typeFreeStaff: 1
    readonly property int typeText: 2
    readonly property int typeRectangle: 3
    readonly property int typeEllipse: 4
    readonly property int typePen: 7

    readonly property bool hasBlock: Boolean(tool) && tool.hasBlock
    readonly property bool hasObject: Boolean(tool) && tool.hasObject
    readonly property var object: tool ? tool.object : ({})
    //! The style is of the selected object, or of the one to draw
    readonly property bool hasStyle: hasObject || (Boolean(tool) && tool.insertType >= typeText)
    readonly property bool isText: hasStyle && object.type === typeText
    readonly property bool canBeFilled: hasStyle && (isText || object.type === typeRectangle || object.type === typeEllipse)

    readonly property var colors: ["#000000", "#808080", "#D6008F", "#D32F2F", "#F57C00", "#388E3C", "#0096BE", "#303F9F"]

    implicitHeight: column.implicitHeight

    NavigationPanel {
        id: navPanel
        name: "ArrangeToolbar"
        section: root.navigationSection
        order: root.navigationOrder
        direction: NavigationPanel.Both
        accessible.name: qsTrc("notation", "Arrange")
        enabled: root.visible
    }

    component ToolRow: Rectangle {
        default property alias content: flow.data

        //! On one line (the implicit width of a Flow follows its width)
        readonly property real contentWidth: {
            let result = 0
            for (let i = 0; i < flow.children.length; ++i) {
                const child = flow.children[i]
                if (child.visible && child.width > 0) {
                    result += child.width + flow.spacing
                }
            }
            return result - flow.spacing
        }

        anchors.right: parent.right
        width: Math.min(contentWidth + 12, root.width)
        height: flow.implicitHeight + 12

        color: ui.theme.backgroundPrimaryColor
        border.color: ui.theme.strokeColor
        border.width: 1
        radius: 6

        // Not to the score below
        MouseArea {
            anchors.fill: parent
        }

        Flow {
            id: flow

            anchors.fill: parent
            anchors.margins: 6
            spacing: 4
        }
    }

    component ColorButton: Rectangle {
        id: colorButton

        property bool selected: false
        signal clicked()

        width: 28
        height: 28
        radius: 14
        border.width: selected ? 3 : 1
        border.color: selected ? ui.theme.accentColor : ui.theme.strokeColor

        MouseArea {
            anchors.fill: parent
            onClicked: colorButton.clicked()
        }
    }

    Column {
        id: column

        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 6

        // What to put on the page
        ToolRow {
            Repeater {
                model: [
                    { type: 0, icon: IconCode.POSITION_ARROWS, title: qsTrc("notation", "Select, move, or draw a staff on blank paper"), label: "" },
                    { type: 1, icon: IconCode.CLOCK, title: qsTrc("notation", "Staff without measures: the horizontal position is the time"), label: qsTrc("notation", "Free staff") },
                    { type: 2, icon: IconCode.TEXT_FRAME, title: qsTrc("notation", "Text"), label: "" },
                    { type: 3, icon: IconCode.NONE, title: qsTrc("notation", "Rectangle"), label: "" },
                    { type: 4, icon: IconCode.CIRCLE, title: qsTrc("notation", "Ellipse"), label: "" },
                    { type: 5, icon: IconCode.LINE_NORMAL, title: qsTrc("notation", "Line"), label: "" },
                    { type: 6, icon: IconCode.LINE_ARROW_RIGHT, title: qsTrc("notation", "Arrow"), label: "" },
                    { type: 7, icon: IconCode.BRUSH, title: qsTrc("notation", "Freehand"), label: "" }
                ]

                FlatButton {
                    required property var modelData
                    required property int index

                    width: modelData.icon === IconCode.NONE ? 30 : implicitWidth
                    icon: modelData.icon
                    text: modelData.label
                    orientation: Qt.Horizontal
                    toolTipTitle: modelData.title
                    accentButton: Boolean(root.tool) && root.tool.insertType === modelData.type

                    navigation.panel: navPanel
                    navigation.column: index

                    onClicked: root.tool.insertType = modelData.type

                    // There is no icon for it
                    Rectangle {
                        anchors.centerIn: parent
                        width: 15
                        height: 11
                        visible: modelData.type === root.typeRectangle
                        color: "transparent"
                        border.color: ui.theme.fontPrimaryColor
                        border.width: 1
                    }
                }
            }

            FlatButton {
                icon: IconCode.PLUS
                text: qsTrc("notation", "Page")
                orientation: Qt.Horizontal
                toolTipTitle: qsTrc("notation", "Add a blank page after this one")

                navigation.panel: navPanel
                navigation.column: 10

                onClicked: root.tool.addPage()
            }

            FlatButton {
                enabled: Boolean(root.tool) && root.tool.pagesCount > 1 // always there: not under a double click on "add"
                icon: IconCode.MINUS
                text: qsTrc("notation", "Page")
                orientation: Qt.Horizontal
                toolTipTitle: qsTrc("notation", "Remove this page and everything on it")

                navigation.panel: navPanel
                navigation.column: 11

                onClicked: root.tool.removePage()
            }
        }

        // The selected staff, or the format of a text or shape
        ToolRow {
            visible: root.hasBlock || root.hasStyle

            MenuButton {
                visible: root.hasBlock
                icon: IconCode.SCORE
                orientation: Qt.Horizontal
                text: qsTrc("notation", "Instruments")
                toolTipTitle: qsTrc("notation", "The instruments of this staff")

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 0

                menuModel: {
                    let items = (root.tool ? root.tool.blockParts : []).map(function(part) {
                        return { id: "part:" + part.id, title: part.name, checkable: true, checked: part.shown }
                    })
                    items.push({})
                    items.push({ id: "add", title: qsTrc("notation", "Add or change instruments…") })
                    return items
                }

                onHandleMenuItem: function(itemId) {
                    if (itemId === "add") {
                        Qt.callLater(function() { root.tool.selectInstruments() })
                        return
                    }
                    const id = itemId.substring(5)
                    const part = root.tool.blockParts.find(function(p) { return p.id === id })
                    root.tool.setBlockPartShown(id, !part.shown)
                }
            }

            FlatButton {
                visible: root.hasBlock
                icon: IconCode.CLOCK
                text: qsTrc("notation", "Without measures")
                orientation: Qt.Horizontal
                toolTipTitle: qsTrc("notation", "Staff without measures: the horizontal position is the time")
                accentButton: root.hasBlock && root.tool.blockFreeTime

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 1

                onClicked: root.tool.blockFreeTime = !root.tool.blockFreeTime
            }

            Repeater {
                model: root.hasStyle ? root.colors : []

                ColorButton {
                    required property var modelData

                    color: modelData
                    selected: Qt.colorEqual(root.object.color, modelData)
                    onClicked: root.tool.setObjectProperty("color", modelData)
                }
            }

            MenuButton {
                visible: root.hasStyle && !root.isText
                icon: IconCode.SMALL_ARROW_DOWN
                orientation: Qt.Horizontal
                text: root.object.lineWidth <= 0.25 ? qsTrc("notation", "Thin")
                      : root.object.lineWidth >= 0.8 ? qsTrc("notation", "Thick") : qsTrc("notation", "Medium")
                toolTipTitle: qsTrc("notation", "Line width")

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 10

                menuModel: [
                    { id: "0.2", title: qsTrc("notation", "Thin") },
                    { id: "0.4", title: qsTrc("notation", "Medium") },
                    { id: "1", title: qsTrc("notation", "Thick") }
                ]

                onHandleMenuItem: function(itemId) {
                    root.tool.setObjectProperty("lineWidth", Number(itemId))
                }
            }

            MenuButton {
                visible: root.canBeFilled
                icon: IconCode.SMALL_ARROW_DOWN
                orientation: Qt.Horizontal
                text: qsTrc("notation", "Fill")
                toolTipTitle: qsTrc("notation", "Fill")
                accentButton: root.object.filled === true

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 11

                menuModel: [
                    { id: "none", title: qsTrc("notation", "No fill"), checkable: true, checked: root.object.filled !== true },
                    { id: "white", title: qsTrc("notation", "White") },
                    { id: "light", title: qsTrc("notation", "Its colour, light") },
                    { id: "full", title: qsTrc("notation", "Its colour") }
                ]

                onHandleMenuItem: function(itemId) {
                    const c = root.object.color
                    root.tool.setObjectProperty("fill", itemId === "none" ? undefined
                                                        : itemId === "white" ? Qt.rgba(1, 1, 1, 1)
                                                        : Qt.rgba(c.r, c.g, c.b, itemId === "light" ? 0.2 : 1))
                }
            }

            MenuButton {
                visible: root.isText
                icon: IconCode.SMALL_ARROW_DOWN
                orientation: Qt.Horizontal
                text: qsTrc("notation", "%1 pt").arg(root.object.fontSize)
                toolTipTitle: qsTrc("notation", "Font size")

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 12

                menuModel: [8, 10, 12, 14, 18, 24, 32, 48, 72].map(function(size) {
                    return { id: String(size), title: String(size), checkable: true, checked: root.object.fontSize === size }
                })

                onHandleMenuItem: function(itemId) {
                    root.tool.setObjectProperty("fontSize", Number(itemId))
                }
            }

            FlatButton {
                visible: root.isText
                icon: IconCode.TEXT_BOLD
                toolTipTitle: qsTrc("notation", "Bold")
                accentButton: root.object.bold === true

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 13

                onClicked: root.tool.setObjectProperty("bold", !root.object.bold)
            }

            FlatButton {
                visible: root.isText
                icon: IconCode.TEXT_ITALIC
                toolTipTitle: qsTrc("notation", "Italic")
                accentButton: root.object.italic === true

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 14

                onClicked: root.tool.setObjectProperty("italic", !root.object.italic)
            }

            FlatButton {
                visible: root.hasObject
                text: qsTrc("notation", "Behind the music")
                accentButton: root.object.behind === true

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 15

                onClicked: root.tool.setObjectProperty("behind", !root.object.behind)
            }

            FlatButton {
                visible: root.hasBlock || root.hasObject
                icon: IconCode.COPY
                toolTipTitle: qsTrc("notation", "Duplicate (Ctrl+D)")

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 16

                onClicked: root.tool.duplicateSelection()
            }

            FlatButton {
                visible: root.hasBlock || root.hasObject
                icon: IconCode.DELETE_TANK
                toolTipTitle: qsTrc("global", "Delete")

                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 17

                onClicked: root.tool.removeSelection()
            }
        }

        // The text of a text
        ToolRow {
            visible: root.hasObject && root.isText

            TextInputArea {
                id: textArea

                width: Math.min(420, root.width - 12)
                height: 90

                hint: qsTrc("notation", "Text on the page")
                currentText: root.hasObject && root.isText ? root.object.text : ""

                navigation.panel: navPanel
                navigation.row: 2
                navigation.column: 0

                onTextChanged: function(newTextValue) {
                    if (root.hasObject && root.isText) {
                        root.tool.setObjectProperty("text", newTextValue)
                    }
                }
            }
        }
    }

    //! After the click on the page is over: the notation view takes the focus back on the press and release
    Timer {
        id: focusTextTimer
        interval: 250
        onTriggered: {
            if (root.hasObject && root.isText) {
                textArea.ensureActiveFocus()
                textArea.showSoftwareKeyboard()
            }
        }
    }

    Connections {
        target: root.tool

        function onTextEditRequested() {
            focusTextTimer.restart()
        }
    }
}
