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
pragma ComponentBehavior: Bound

import QtQuick

import Muse.Ui
import Muse.UiComponents
import MuseScore.NotationScene

//! The tools of "Arrange" (see FreeBlocksTool): what to put on the page, and the format of what is selected
Item {
    id: root

    required property var tool

    property NavigationSection navigationSection: null
    property int navigationOrder: 0

    // The values of FreeBlocksTool::InsertType
    readonly property int typeSelect: 0
    readonly property int typeStaff: 1
    readonly property int typeFreeStaff: 2
    readonly property int typeText: 3
    readonly property int typeShape: 4
    readonly property int typeLine: 5
    readonly property int typePen: 6

    readonly property bool hasBlock: Boolean(tool) && tool.hasBlock
    readonly property bool hasObject: Boolean(tool) && tool.hasObject
    readonly property int selectionCount: tool ? tool.selectionCount : 0
    readonly property var object: tool ? tool.object : ({})
    //! The style is of the selected objects, or of the one to draw
    readonly property bool hasStyle: hasObject || (Boolean(tool) && tool.insertType >= typeText)
    readonly property bool isText: hasStyle && object.type === typeText
    readonly property bool canBeFilled: hasStyle && (isText || object.type === typeShape)
    readonly property bool hasOutline: hasStyle && !isText
    readonly property bool hasLetters: hasStyle && (isText || (hasObject && object.type === typeShape && (object.hasText || tool.textEditing)))

    function set(key, value) {
        root.tool.setObjectProperty(key, value)
    }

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

    component ToolButton: FlatButton {
        orientation: Qt.Horizontal
        margins: 8
        minWidth: 24
        navigation.panel: navPanel
    }

    component ToolMenu: MenuButton {
        orientation: Qt.Horizontal
        margins: 8
        navigation.panel: navPanel
    }

    component CheckRow: CheckBox {
        width: 260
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
                    { type: 0, icon: IconCode.POSITION_ARROWS, title: qsTrc("notation", "Select and move"), label: "" },
                    { type: 1, icon: IconCode.SCORE, title: qsTrc("notation", "Draw a staff"), label: qsTrc("notation", "Staff") },
                    { type: 2, icon: IconCode.CLOCK, title: qsTrc("notation", "Staff without measures: the horizontal position is the time"), label: qsTrc("notation", "Free staff") },
                    { type: 3, icon: IconCode.TEXT_FRAME, title: qsTrc("notation", "Text"), label: qsTrc("notation", "Text") }
                ]

                ToolButton {
                    required property var modelData
                    required property int index

                    icon: modelData.icon
                    text: modelData.label
                    toolTipTitle: modelData.title
                    accentButton: Boolean(root.tool) && root.tool.insertType === modelData.type
                    navigation.column: index

                    onClicked: root.tool.insertType = modelData.type
                }
            }

            ToolButton {
                icon: IconCode.STAR
                text: qsTrc("notation", "Shapes")
                toolTipTitle: qsTrc("notation", "Shapes, lines and arrows")
                accentButton: Boolean(root.tool) && (root.tool.insertType === root.typeShape || root.tool.insertType === root.typeLine)
                navigation.column: 5

                onClicked: shapesPopup.toggleOpened()

                ArrangeShapesPopup {
                    id: shapesPopup
                    tool: root.tool
                    onShapeChosen: function(shape) {
                        root.tool.chooseShape(shape)
                    }
                }
            }

            ToolButton {
                icon: IconCode.BRUSH
                toolTipTitle: qsTrc("notation", "Freehand")
                accentButton: Boolean(root.tool) && root.tool.insertType === root.typePen
                navigation.column: 6

                onClicked: root.tool.insertType = root.typePen
            }

            ToolButton {
                icon: IconCode.IMAGE_MOUNTAINS
                toolTipTitle: qsTrc("notation", "Insert Image")
                navigation.column: 7

                onClicked: root.tool.insertImage()
            }

            ToolButton {
                icon: IconCode.PASTE
                toolTipTitle: qsTrc("notation", "Paste (Ctrl+V)")
                navigation.column: 8

                onClicked: root.tool.paste()
            }

            ToolMenu {
                id: pageButton

                icon: IconCode.PAGE
                text: root.tool ? qsTrc("notation", "Page %1 of %2").arg(root.tool.pageIndex + 1).arg(root.tool.pagesCount) : ""
                toolTipTitle: qsTrc("notation", "Pages")
                navigation.column: 9

                menuModel: {
                    if (!root.tool) {
                        return []
                    }
                    const index = root.tool.pageIndex
                    const count = root.tool.pagesCount
                    const templates = root.tool.templates
                    let pages = []
                    for (let i = 0; i < count; ++i) {
                        pages.push({ id: "go:" + i, title: qsTrc("notation", "Page %1").arg(i + 1), checkable: true, checked: i === index })
                    }
                    return [
                        { id: "add", title: qsTrc("notation", "New blank page"), icon: IconCode.PLUS },
                        { id: "duplicate", title: qsTrc("notation", "Duplicate this page"), icon: IconCode.COPY },
                        { id: "fromTemplate", title: qsTrc("notation", "New page from a template"), enabled: templates.length > 0,
                          subitems: templates.map(function(name) { return { id: "template:" + name, title: name } }) },
                        {},
                        { id: "goTo", title: qsTrc("notation", "Go to page"), subitems: pages },
                        { id: "earlier", title: qsTrc("notation", "Move this page earlier"), icon: IconCode.ARROW_UP, enabled: index > 0 },
                        { id: "later", title: qsTrc("notation", "Move this page later"), icon: IconCode.ARROW_DOWN, enabled: index < count - 1 },
                        { id: "remove", title: qsTrc("notation", "Delete this page"), icon: IconCode.DELETE_TANK, enabled: count > 1 },
                        {},
                        { id: "number", title: qsTrc("notation", "Page number in the margin"), checkable: true, checked: root.tool.automaticPageNumber },
                        { id: "ownNumber", title: qsTrc("notation", "Insert a page number to move") },
                        {},
                        { id: "save", title: qsTrc("notation", "Save this page as a template…") },
                        { id: "removeTemplate", title: qsTrc("notation", "Delete a template"), enabled: templates.length > 0,
                          subitems: templates.map(function(name) { return { id: "removeTemplate:" + name, title: name } }) }
                    ]
                }

                onHandleMenuItem: function(itemId) {
                    const at = itemId.indexOf(":")
                    const action = at < 0 ? itemId : itemId.substring(0, at)
                    const value = itemId.substring(at + 1)
                    switch (action) {
                    case "add": root.tool.addPage(); break
                    case "duplicate": root.tool.duplicatePage(); break
                    case "template": root.tool.addPageFromTemplate(value); break
                    case "go": root.tool.goToPage(Number(value)); break
                    case "earlier": root.tool.movePage(-1); break
                    case "later": root.tool.movePage(1); break
                    case "remove": root.tool.removePage(); break
                    case "number": root.tool.automaticPageNumber = !root.tool.automaticPageNumber; break
                    case "ownNumber": root.tool.insertPageNumber(); break
                    case "save": Qt.callLater(templatePopup.open); break
                    case "removeTemplate": root.tool.removeTemplate(value); break
                    }
                }

                StyledPopupView {
                    id: templatePopup

                    contentWidth: 260
                    contentHeight: templateColumn.implicitHeight

                    onOpened: {
                        templateName.clear()
                        Qt.callLater(templateName.ensureActiveFocus)
                    }

                    function save() {
                        root.tool.saveTemplate(templateName.name)
                        templatePopup.close()
                    }

                    Column {
                        id: templateColumn
                        width: parent.width
                        spacing: 8

                        StyledTextLabel {
                            text: qsTrc("notation", "Name of the template")
                        }

                        TextInputField {
                            id: templateName
                            property string name: ""
                            width: parent.width
                            currentText: ""
                            onTextChanged: function(newTextValue) { name = newTextValue }
                            onAccepted: templatePopup.save()
                        }

                        FlatButton {
                            width: parent.width
                            text: qsTrc("global", "Save")
                            accentButton: true
                            enabled: templateName.name.trim() !== ""
                            onClicked: templatePopup.save()
                        }
                    }
                }
            }

            ToolButton {
                text: qsTrc("notation", "Background")
                toolTipTitle: qsTrc("notation", "Background of the page")
                navigation.column: 10

                onClicked: backgroundPopup.toggleOpened()

                StyledPopupView {
                    id: backgroundPopup

                    readonly property var background: root.tool ? root.tool.background : ({})

                    contentWidth: backgroundColumn.implicitWidth
                    contentHeight: backgroundColumn.implicitHeight

                    function set(key, value) {
                        let values = {}
                        values[key] = value
                        root.tool.setBackgroundProperties(values)
                    }

                    Column {
                        id: backgroundColumn
                        spacing: 10

                        ArrangeColorPalette {
                            current: backgroundPopup.background.filled ? backgroundPopup.background.fill : "transparent"
                            onColorChosen: function(color) {
                                if (color === undefined) {
                                    root.tool.setBackgroundProperties({ fill: undefined, fillEnd: undefined })
                                } else {
                                    backgroundPopup.set("fill", color)
                                }
                            }
                        }

                        ArrangeColorButton {
                            title: qsTrc("notation", "Gradient")
                            enabled: backgroundPopup.background.filled === true
                            current: backgroundPopup.background.gradient ? backgroundPopup.background.fillEnd : "transparent"
                            onColorChosen: function(color) { backgroundPopup.set("fillEnd", color) }
                        }

                        Row {
                            spacing: 6

                            FlatButton {
                                text: qsTrc("notation", "Image…")
                                accentButton: backgroundPopup.background.image === true
                                onClicked: root.tool.chooseBackgroundImage()
                            }

                            FlatButton {
                                visible: backgroundPopup.background.image === true
                                text: qsTrc("notation", "No image")
                                onClicked: backgroundPopup.set("image", "")
                            }
                        }

                        CheckRow {
                            text: qsTrc("notation", "On every page")
                            enabled: backgroundPopup.background.filled === true || backgroundPopup.background.image === true
                            checked: backgroundPopup.background.everyPage === true
                            onClicked: backgroundPopup.set("everyPage", !checked)
                        }
                    }
                }
            }

            ToolButton {
                icon: IconCode.GRID
                text: qsTrc("notation", "Grid")
                toolTipTitle: qsTrc("notation", "Grid")
                accentButton: Boolean(root.tool) && (root.tool.gridVisible || root.tool.gridSnap || root.tool.musicGridVisible)
                navigation.column: 11

                onClicked: gridPopup.toggleOpened()

                StyledPopupView {
                    id: gridPopup

                    contentWidth: 270
                    contentHeight: gridColumn.implicitHeight

                    Column {
                        id: gridColumn
                        width: parent.width
                        spacing: 10

                        StyledTextLabel {
                            text: qsTrc("notation", "Grid of the page")
                            font: ui.theme.bodyBoldFont
                        }

                        CheckRow {
                            text: qsTrc("notation", "Show grid")
                            checked: Boolean(root.tool) && root.tool.gridVisible
                            onClicked: root.tool.gridVisible = !root.tool.gridVisible
                        }

                        CheckRow {
                            text: qsTrc("notation", "Snap to grid")
                            checked: Boolean(root.tool) && root.tool.gridSnap
                            onClicked: root.tool.gridSnap = !root.tool.gridSnap
                        }

                        Row {
                            spacing: 6

                            Repeater {
                                model: [1, 2, 5, 10, 20]

                                FlatButton {
                                    required property var modelData
                                    width: 30
                                    margins: 2
                                    text: String(modelData)
                                    accentButton: Boolean(root.tool) && root.tool.gridSize === modelData
                                    onClicked: root.tool.gridSize = modelData
                                }
                            }

                            IncrementalPropertyControl {
                                width: 86
                                currentValue: root.tool ? root.tool.gridSize : 5
                                measureUnitsSymbol: "mm"
                                minValue: 0.5
                                maxValue: 100
                                step: 0.5
                                onValueEdited: function(newValue) { root.tool.gridSize = newValue }
                            }
                        }

                        SeparatorLine {}

                        StyledTextLabel {
                            text: qsTrc("notation", "Grid of the music (barlines, beats, staff lines)")
                            font: ui.theme.bodyBoldFont
                            width: parent.width
                            wrapMode: Text.Wrap
                            horizontalAlignment: Text.AlignLeft
                        }

                        CheckRow {
                            text: qsTrc("notation", "Show the grid of the music")
                            checked: Boolean(root.tool) && root.tool.musicGridVisible
                            onClicked: root.tool.musicGridVisible = !root.tool.musicGridVisible
                        }

                        CheckRow {
                            text: qsTrc("notation", "Snap to the music")
                            checked: Boolean(root.tool) && root.tool.musicGridSnap
                            onClicked: root.tool.musicGridSnap = !root.tool.musicGridSnap
                        }

                        StyledTextLabel {
                            text: qsTrc("notation", "Hold Alt to place freely")
                            opacity: 0.7
                        }
                    }
                }
            }
        }

        // The selected things, or the style of the next one
        ToolRow {
            visible: root.selectionCount > 0 || root.hasStyle

            ToolMenu {
                visible: root.hasBlock
                icon: IconCode.SCORE
                text: qsTrc("notation", "Instruments")
                toolTipTitle: qsTrc("notation", "The instruments of this staff")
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

            ToolButton {
                visible: root.hasBlock
                icon: IconCode.CLOCK
                text: qsTrc("notation", "Without measures")
                toolTipTitle: qsTrc("notation", "Staff without measures: the horizontal position is the time")
                accentButton: root.hasBlock && root.tool.blockFreeTime
                navigation.row: 1
                navigation.column: 1

                onClicked: root.tool.blockFreeTime = !root.tool.blockFreeTime
            }

            ToolButton {
                visible: root.hasBlock
                icon: IconCode.PLUS
                text: qsTrc("notation", "Measures")
                toolTipTitle: qsTrc("notation", "Add measures at the end of this staff")
                navigation.row: 1
                navigation.column: 2

                onClicked: measuresPopup.toggleOpened()

                StyledPopupView {
                    id: measuresPopup

                    contentWidth: measuresRow.implicitWidth
                    contentHeight: measuresRow.implicitHeight

                    Row {
                        id: measuresRow
                        spacing: 6

                        IncrementalPropertyControl {
                            id: measuresCount
                            width: 70
                            currentValue: 4
                            decimals: 0
                            step: 1
                            minValue: 1
                            maxValue: 999
                            onValueEdited: function(newValue) { currentValue = newValue }
                        }

                        FlatButton {
                            text: qsTrc("notation", "Add measures")
                            accentButton: true
                            onClicked: {
                                measuresPopup.close()
                                root.tool.addMeasures(measuresCount.currentValue)
                            }
                        }
                    }
                }
            }

            ToolButton {
                id: metersButton

                visible: root.hasBlock && !root.tool.blockFreeTime
                text: qsTrc("notation", "Meters")
                toolTipTitle: qsTrc("notation", "A different time signature for each instrument, at the same tempo")
                accentButton: visible && root.tool.blockMeters.some(function(m) { return m.own })
                navigation.row: 1
                navigation.column: 3

                onClicked: metersPopup.toggleOpened()

                Connections {
                    target: root.tool

                    function onMetersRequested() {
                        metersPopup.open()
                    }
                }

                StyledPopupView {
                    id: metersPopup

                    contentWidth: metersColumn.width
                    contentHeight: metersColumn.implicitHeight

                    Column {
                        id: metersColumn
                        width: 380
                        spacing: 8

                        StyledTextLabel {
                            width: parent.width
                            horizontalAlignment: Text.AlignLeft
                            wrapMode: Text.WordWrap
                            maximumLineCount: 4
                            text: qsTrc("notation", "Each instrument has its own barlines. A quarter note lasts the same in all of them. From this staff on, up to the next change.")
                        }

                        Repeater {
                            // Only the ids: a change of the values must not make the rows again while the user edits them
                            model: metersPopup.isOpened && root.hasBlock ? root.tool.blockMeters.length : 0

                            Row {
                                id: meterRow

                                required property int index
                                readonly property var meter: (root.hasBlock ? root.tool.blockMeters[index] : null)
                                                             || { id: "", name: "", numerator: 4, denominator: 4, own: false }

                                spacing: 6

                                StyledTextLabel {
                                    width: 120
                                    height: 30
                                    horizontalAlignment: Text.AlignLeft
                                    text: meterRow.meter.name
                                }

                                IncrementalPropertyControl {
                                    width: 70
                                    currentValue: meterRow.meter.numerator
                                    decimals: 0
                                    step: 1
                                    minValue: 1
                                    maxValue: 63
                                    onValueEdited: function(newValue) {
                                        root.tool.setBlockMeter(meterRow.meter.id, newValue, meterRow.meter.denominator)
                                    }
                                }

                                StyledTextLabel {
                                    height: 30
                                    text: "/"
                                }

                                StyledDropdown {
                                    width: 70
                                    model: [1, 2, 4, 8, 16, 32].map(function(n) { return { text: String(n), value: n } })
                                    currentIndex: indexOfValue(meterRow.meter.denominator)
                                    onActivated: function(index, value) {
                                        root.tool.setBlockMeter(meterRow.meter.id, meterRow.meter.numerator, value)
                                    }
                                }

                                FlatButton {
                                    visible: meterRow.meter.own
                                    icon: IconCode.UNDO
                                    toolTipTitle: qsTrc("notation", "Like the score")
                                    onClicked: root.tool.resetBlockMeter(meterRow.meter.id)
                                }
                            }
                        }
                    }
                }
            }

            // Pictures
            ToolButton {
                visible: root.hasObject && root.selectionCount === 1 && root.object.image === true
                text: Boolean(root.tool) && root.tool.cropping ? qsTrc("notation", "Finish cropping") : qsTrc("notation", "Crop")
                toolTipTitle: qsTrc("notation", "Crop: drag the handles, or the image under them")
                accentButton: Boolean(root.tool) && root.tool.cropping
                navigation.row: 1
                navigation.column: 2

                onClicked: root.tool.cropping = !root.tool.cropping
            }

            ToolButton {
                visible: root.hasObject && root.object.image === true && root.object.cropped === true
                text: qsTrc("notation", "Remove the crop")
                navigation.row: 1
                navigation.column: 2

                onClicked: root.tool.removeCrop()
            }

            // Shapes, lines and pictures
            ToolButton {
                visible: root.hasStyle && root.object.type === root.typeShape
                text: qsTrc("notation", "Styles")
                toolTipTitle: qsTrc("notation", "Ready-made styles")
                navigation.row: 1
                navigation.column: 2

                onClicked: stylesPopup.toggleOpened()

                StyledPopupView {
                    id: stylesPopup

                    readonly property var baseColors: ["#000000", "#1E5BC6", "#0096BE", "#00897B", "#7CB342", "#FB8C00", "#E53935", "#D6008F", "#7B3FBF"]

                    function styleOf(row, base) {
                        const c = Qt.color(base)
                        const mix = function(to, k) { return Qt.rgba(c.r + (to - c.r) * k, c.g + (to - c.g) * k, c.b + (to - c.b) * k, 1) }
                        const none = Qt.rgba(0, 0, 0, 0)
                        switch (row) {
                        case 0: return { color: c, fill: none, fillEnd: none, lineWidth: 0.5, shadow: false, textColor: c }
                        case 1: return { color: c, fill: mix(1, 0.85), fillEnd: none, lineWidth: 0.35, shadow: false, textColor: mix(0, 0.45) }
                        case 2: return { color: none, fill: mix(1, 0.7), fillEnd: none, lineWidth: 0.35, shadow: false, textColor: mix(0, 0.45) }
                        case 3: return { color: none, fill: c, fillEnd: none, lineWidth: 0.35, shadow: false, textColor: Qt.rgba(1, 1, 1, 1) }
                        case 4: return { color: mix(0, 0.35), fill: mix(1, 0.45), fillEnd: c, lineWidth: 0.25, shadow: false, textColor: Qt.rgba(1, 1, 1, 1) }
                        default: return { color: none, fill: mix(1, 0.25), fillEnd: mix(0, 0.25), lineWidth: 0.25, shadow: true, textColor: Qt.rgba(1, 1, 1, 1) }
                        }
                    }

                    contentWidth: stylesGrid.implicitWidth
                    contentHeight: stylesGrid.implicitHeight

                    Rectangle {
                        anchors.fill: stylesGrid
                        color: "white"
                        radius: 3
                    }

                    Grid {
                        id: stylesGrid
                        columns: stylesPopup.baseColors.length
                        padding: 4
                        spacing: 4

                        Repeater {
                            model: stylesPopup.baseColors.length * 6

                            PageObjectPreview {
                                id: preview
                                required property int index

                                width: 40
                                height: 28
                                shape: root.object.shape ? root.object.shape : "rectangle"
                                style: stylesPopup.styleOf(Math.floor(index / stylesPopup.baseColors.length),
                                                           stylesPopup.baseColors[index % stylesPopup.baseColors.length])

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        root.tool.setObjectProperties(preview.style)
                                        stylesPopup.close()
                                    }
                                }
                            }
                        }
                    }
                }
            }

            ArrangeColorButton {
                visible: root.canBeFilled
                title: qsTrc("notation", "Fill")
                current: root.object.fill ?? "transparent"
                allowGradient: true
                gradientEnd: root.object.fillEnd ?? "transparent"
                gradientAngle: root.object.gradientAngle ?? 90
                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 3

                onColorChosen: function(color) { root.set("fill", color) }
                onGradientChosen: function(color) { root.set("fillEnd", color) }
                onAngleChosen: function(angle) { root.set("gradientAngle", angle) }
            }

            ArrangeColorButton {
                visible: root.hasOutline
                title: root.object.type === root.typeShape || root.object.image ? qsTrc("notation", "Outline") : qsTrc("notation", "Colour")
                current: root.object.color ?? "transparent"
                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 4

                onColorChosen: function(color) { root.set("color", color) }
            }

            ToolButton {
                visible: root.hasOutline
                text: qsTrc("notation", "%1 mm").arg(Number(root.object.lineWidth ?? 0).toLocaleString(Qt.locale(), "f", 2))
                toolTipTitle: qsTrc("notation", "Line width")
                navigation.row: 1
                navigation.column: 5

                onClicked: widthPopup.toggleOpened()

                StyledPopupView {
                    id: widthPopup

                    contentWidth: 250
                    contentHeight: widthColumn.implicitHeight

                    Column {
                        id: widthColumn
                        width: parent.width
                        spacing: 8

                        Grid {
                            columns: 2
                            columnSpacing: 6
                            rowSpacing: 2

                            Repeater {
                                model: [0.05, 0.1, 0.15, 0.2, 0.25, 0.3, 0.4, 0.5, 0.6, 0.8, 1, 1.25, 1.5, 2, 2.5, 3, 4, 5, 6, 8]

                                FlatButton {
                                    id: widthButton
                                    required property var modelData

                                    width: 122
                                    height: 24
                                    accentButton: Math.abs((root.object.lineWidth ?? 0) - modelData) < 0.001
                                    transparent: !accentButton
                                    accessible.name: String(modelData) + " mm"

                                    onClicked: root.set("lineWidth", modelData)

                                    StyledTextLabel {
                                        anchors.left: parent.left
                                        anchors.leftMargin: 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: Number(widthButton.modelData).toLocaleString(Qt.locale(), "f", 2)
                                    }

                                    Rectangle {
                                        anchors.right: parent.right
                                        anchors.rightMargin: 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 68
                                        height: Math.max(0.5, Math.min(20, widthButton.modelData * 3))
                                        antialiasing: true
                                        color: ui.theme.fontPrimaryColor
                                    }
                                }
                            }
                        }

                        Row {
                            spacing: 8

                            StyledTextLabel {
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTrc("notation", "Exact width")
                            }

                            IncrementalPropertyControl {
                                width: 110
                                currentValue: root.object.lineWidth ?? 0.4
                                measureUnitsSymbol: "mm"
                                decimals: 2
                                step: 0.05
                                minValue: 0.01
                                maxValue: 50
                                onValueEdited: function(newValue) { root.set("lineWidth", newValue) }
                            }
                        }

                        SeparatorLine {}

                        Row {
                            spacing: 4

                            Repeater {
                                model: 4

                                FlatButton {
                                    id: dashButton
                                    required property int index

                                    width: 58
                                    height: 26
                                    accentButton: root.object.dash === index
                                    accessible.name: [qsTrc("notation", "Solid"), qsTrc("notation", "Dashed"), qsTrc("notation", "Dotted"), qsTrc("notation", "Dash and dot")][index]

                                    onClicked: root.set("dash", index)

                                    PageObjectPreview {
                                        anchors.fill: parent
                                        anchors.margins: 4
                                        shape: "line:flat:0:0"
                                        style: ({ color: ui.theme.fontPrimaryColor, lineWidth: 0.5, dash: dashButton.index })
                                    }
                                }
                            }
                        }
                    }
                }
            }

            ToolButton {
                visible: root.hasObject && (root.object.type === root.typeShape || root.object.type === root.typeLine)
                text: qsTrc("notation", "Change shape")
                toolTipTitle: qsTrc("notation", "Change shape")
                navigation.row: 1
                navigation.column: 6

                onClicked: changePopup.toggleOpened()

                ArrangeShapesPopup {
                    id: changePopup
                    tool: root.tool
                    onShapeChosen: function(shape) { root.set("shape", shape) }
                }
            }

            // Text
            ToolMenu {
                visible: root.hasLetters
                text: qsTrc("notation", "Text style")
                icon: IconCode.SMALL_ARROW_DOWN
                toolTipTitle: qsTrc("notation", "Text style")
                navigation.row: 1
                navigation.column: 7

                readonly property var styles: ({
                    title: { size: 32, bold: true, italic: false, underline: false, strike: false },
                    subtitle: { size: 20, bold: false, italic: true, underline: false, strike: false },
                    heading: { size: 16, bold: true, italic: false, underline: false, strike: false },
                    body: { size: 12, bold: false, italic: false, underline: false, strike: false },
                    instruction: { size: 11, bold: false, italic: true, underline: false, strike: false },
                    tempo: { size: 13, bold: true, italic: false, underline: false, strike: false },
                    caption: { size: 8, bold: false, italic: false, underline: false, strike: false }
                })

                menuModel: [
                    { id: "title", title: qsTrc("notation", "Title") },
                    { id: "subtitle", title: qsTrc("notation", "Subtitle") },
                    { id: "heading", title: qsTrc("notation", "Heading") },
                    { id: "body", title: qsTrc("notation", "Body text") },
                    { id: "instruction", title: qsTrc("notation", "Instruction to the player") },
                    { id: "tempo", title: qsTrc("notation", "Tempo") },
                    { id: "caption", title: qsTrc("notation", "Caption") }
                ]

                onHandleMenuItem: function(itemId) {
                    root.tool.setObjectProperties(styles[itemId])
                }
            }

            StyledDropdown {
                visible: root.hasLetters
                width: 170

                textRole: "text"
                valueRole: "text"
                model: Qt.fontFamilies().map(function(family) { return { text: family } })
                currentIndex: root.hasLetters ? indexOfValue(root.object.font) : -1
                indeterminateText: root.object.font ?? "--"

                navigation.name: "Font"
                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 8

                onActivated: function(index, value) { root.set("font", value) }
            }

            IncrementalPropertyControl {
                visible: root.hasLetters
                width: 84
                currentValue: root.object.size ?? 12
                measureUnitsSymbol: "pt"
                decimals: 1
                step: 1
                minValue: 2
                maxValue: 400
                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 9
                onValueEdited: function(newValue) { root.set("size", newValue) }
            }

            Repeater {
                model: root.hasLetters ? [
                    { key: "bold", icon: IconCode.TEXT_BOLD, title: qsTrc("notation", "Bold") },
                    { key: "italic", icon: IconCode.TEXT_ITALIC, title: qsTrc("notation", "Italic") },
                    { key: "underline", icon: IconCode.TEXT_UNDERLINE, title: qsTrc("notation", "Underline") },
                    { key: "strike", icon: IconCode.TEXT_STRIKE, title: qsTrc("notation", "Strikethrough") }
                ] : []

                ToolButton {
                    required property var modelData
                    required property int index

                    icon: modelData.icon
                    toolTipTitle: modelData.title
                    accentButton: root.object[modelData.key] === true
                    navigation.row: 1
                    navigation.column: 10 + index

                    onClicked: root.set(modelData.key, !root.object[modelData.key])
                }
            }

            ArrangeColorButton {
                visible: root.hasLetters
                title: qsTrc("notation", "Text")
                allowNone: false
                current: root.object.textColor ?? "black"
                navigation.panel: navPanel
                navigation.row: 1
                navigation.column: 14

                onColorChosen: function(color) { root.set("textColor", color) }
            }

            ToolMenu {
                visible: root.hasLetters
                icon: [IconCode.TEXT_ALIGN_LEFT, IconCode.TEXT_ALIGN_CENTER, IconCode.TEXT_ALIGN_RIGHT][root.object.align ?? 0]
                toolTipTitle: qsTrc("notation", "Alignment of the text")
                navigation.row: 1
                navigation.column: 15

                menuModel: [
                    { key: "align", value: 0, icon: IconCode.TEXT_ALIGN_LEFT, title: qsTrc("notation", "Align left") },
                    { key: "align", value: 1, icon: IconCode.TEXT_ALIGN_CENTER, title: qsTrc("notation", "Center") },
                    { key: "align", value: 2, icon: IconCode.TEXT_ALIGN_RIGHT, title: qsTrc("notation", "Align right") },
                    {},
                    { key: "verticalAlign", value: 0, icon: IconCode.TEXT_ALIGN_TOP, title: qsTrc("notation", "Text at the top of the box") },
                    { key: "verticalAlign", value: 1, icon: IconCode.TEXT_ALIGN_MIDDLE, title: qsTrc("notation", "Text in the middle of the box") },
                    { key: "verticalAlign", value: 2, icon: IconCode.TEXT_ALIGN_BOTTOM, title: qsTrc("notation", "Text at the bottom of the box") }
                ].map(function(item) {
                    return item.key ? { id: item.key + ":" + item.value, title: item.title, icon: item.icon,
                                        checkable: true, checked: root.object[item.key] === item.value } : item
                })

                onHandleMenuItem: function(itemId) {
                    const parts = itemId.split(":")
                    root.set(parts[0], Number(parts[1]))
                }
            }

            // Everything
            ToolButton {
                visible: root.hasObject
                text: qsTrc("notation", "Effects")
                toolTipTitle: qsTrc("notation", "Transparency, shadow, rotation, position")
                navigation.row: 1
                navigation.column: 22

                onClicked: effectsPopup.toggleOpened()

                StyledPopupView {
                    id: effectsPopup

                    contentWidth: 270
                    contentHeight: effectsColumn.implicitHeight

                    Column {
                        id: effectsColumn
                        width: parent.width
                        spacing: 10

                        Row {
                            spacing: 8

                            StyledTextLabel {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 130
                                horizontalAlignment: Text.AlignLeft
                                text: qsTrc("notation", "Transparency")
                            }

                            IncrementalPropertyControl {
                                width: 100
                                currentValue: Math.round((1 - (root.object.opacity ?? 1)) * 100)
                                measureUnitsSymbol: "%"
                                decimals: 0
                                step: 5
                                minValue: 0
                                maxValue: 95
                                onValueEdited: function(newValue) { root.set("opacity", 1 - newValue / 100) }
                            }
                        }

                        Row {
                            visible: root.object.type !== root.typeLine
                            spacing: 8

                            StyledTextLabel {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 130
                                horizontalAlignment: Text.AlignLeft
                                text: qsTrc("notation", "Rotation")
                            }

                            IncrementalPropertyControl {
                                width: 100
                                currentValue: root.object.rotation ?? 0
                                measureUnitsSymbol: "°"
                                decimals: 1
                                step: 5
                                minValue: 0
                                maxValue: 359.9
                                wrap: true
                                onValueEdited: function(newValue) { root.set("rotation", newValue) }
                            }
                        }

                        CheckRow {
                            text: qsTrc("notation", "Shadow")
                            checked: root.object.shadow === true
                            onClicked: root.set("shadow", !root.object.shadow)
                        }

                        CheckRow {
                            text: qsTrc("notation", "Behind the music")
                            checked: root.object.behind === true
                            onClicked: root.set("behind", !root.object.behind)
                        }

                        CheckRow {
                            text: qsTrc("notation", "On every page")
                            checked: root.object.everyPage === true
                            onClicked: root.set("everyPage", !root.object.everyPage)
                        }
                    }
                }
            }

            ToolMenu {
                visible: root.selectionCount > 0
                icon: IconCode.ALIGN_LEFT
                text: qsTrc("notation", "Order")
                toolTipTitle: qsTrc("notation", "Align, distribute, order, group")
                navigation.row: 1
                navigation.column: 23

                menuModel: [
                    { id: "align:left", title: qsTrc("notation", "Align left"), icon: IconCode.ALIGN_LEFT },
                    { id: "align:center", title: qsTrc("notation", "Align to the center"), icon: IconCode.ALIGN_HORIZONTAL_CENTER },
                    { id: "align:right", title: qsTrc("notation", "Align right"), icon: IconCode.ALIGN_RIGHT },
                    { id: "align:top", title: qsTrc("notation", "Align to the top"), icon: IconCode.ALIGN_TOP },
                    { id: "align:middle", title: qsTrc("notation", "Align to the middle"), icon: IconCode.ALIGN_VERTICAL_CENTER },
                    { id: "align:bottom", title: qsTrc("notation", "Align to the bottom") },
                    {},
                    { id: "align:horizontally", title: qsTrc("notation", "Distribute horizontally"), enabled: root.selectionCount > 2 },
                    { id: "align:vertically", title: qsTrc("notation", "Distribute vertically"), enabled: root.selectionCount > 2 },
                    {},
                    { id: "order:front", title: qsTrc("notation", "Bring to front"), enabled: root.hasObject },
                    { id: "order:forward", title: qsTrc("notation", "Bring forward"), enabled: root.hasObject },
                    { id: "order:backward", title: qsTrc("notation", "Send backward"), enabled: root.hasObject },
                    { id: "order:back", title: qsTrc("notation", "Send to back"), enabled: root.hasObject },
                    {},
                    { id: "group", title: qsTrc("notation", "Group (Ctrl+G)"), enabled: Boolean(root.tool) && root.tool.canGroup },
                    { id: "ungroup", title: qsTrc("notation", "Ungroup (Ctrl+Shift+G)"), enabled: Boolean(root.tool) && root.tool.canUngroup }
                ]

                onHandleMenuItem: function(itemId) {
                    if (itemId === "group") {
                        root.tool.group()
                    } else if (itemId === "ungroup") {
                        root.tool.ungroup()
                    } else if (itemId.startsWith("align:")) {
                        root.tool.align(itemId.substring(6))
                    } else {
                        root.tool.changeOrder(itemId.substring(6))
                    }
                }
            }

            ToolButton {
                visible: root.selectionCount > 0
                icon: IconCode.COPY
                toolTipTitle: qsTrc("notation", "Copy (Ctrl+C)")
                navigation.row: 1
                navigation.column: 24

                onClicked: root.tool.copy()
            }

            ToolButton {
                visible: root.selectionCount > 0
                icon: IconCode.DELETE_TANK
                toolTipTitle: qsTrc("global", "Delete")
                navigation.row: 1
                navigation.column: 25

                onClicked: root.tool.removeSelection()
            }
        }
    }
}
