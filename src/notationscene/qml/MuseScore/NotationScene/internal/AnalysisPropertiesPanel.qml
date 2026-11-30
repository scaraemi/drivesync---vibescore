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
import QtQuick.Layouts

import Muse.Ui
import Muse.UiComponents
import MuseScore.NotationScene

//! The style of the selected drawing (as a presentation program's format panel): colours, fill, transparency,
//! line, rotation, order; for text: the text, its size, font, bold/italic/underline, alignment.
Rectangle {
    id: root

    required property AnalysisToolbarModel analysisModel
    property NavigationPanel navPanel: null

    readonly property var sel: analysisModel.selection
    readonly property bool hasSel: sel !== undefined && sel.shape !== undefined
    readonly property bool isText: hasSel && sel.isText === true
    readonly property bool isSpline: hasSel && sel.isSpline === true

    // Every row fits this width: labels above their controls, buttons sharing the width
    readonly property real contentWidth: width - 20

    implicitWidth: 320
    implicitHeight: Math.min(column.implicitHeight + 20, maxHeight)
    property real maxHeight: 600

    color: ui.theme.backgroundPrimaryColor
    border.color: ui.theme.strokeColor
    border.width: 1
    radius: 6

    function set(key, value) {
        analysisModel.setSelectionProperty(key, value)
    }

    function share(count) {
        return (root.contentWidth - 6 * (count - 1)) / count
    }

    Flickable {
        id: flick

        anchors.fill: parent
        anchors.margins: 10
        contentWidth: width
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: column

            width: root.contentWidth
            spacing: 8
            visible: root.hasSel

            StyledTextLabel {
                width: root.contentWidth
                text: qsTrc("notation", "Format")
                font: ui.theme.largeBodyBoldFont
                horizontalAlignment: Text.AlignLeft
            }

            // ---- Points: the curve's own tools
            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                visible: root.isSpline || (root.hasSel && root.sel.canEditPoints === true)
                text: qsTrc("notation", "Points")
            }

            FlatButton {
                width: root.contentWidth
                visible: root.hasSel && root.sel.canEditPoints === true
                text: qsTrc("notation", "Edit points (deform)")
                toolTipTitle: qsTrc("notation", "Every corner becomes a point you can drag")
                onClicked: root.set("editPoints", true)
            }

            Row {
                visible: root.isSpline
                spacing: 6

                FlatButton {
                    width: root.share(2)
                    icon: IconCode.PLUS
                    text: qsTrc("notation", "Add points")
                    orientation: Qt.Horizontal
                    accentButton: root.analysisModel.pointMode === 1
                    toolTipTitle: qsTrc("notation", "Tap on the line to put a point there, beyond an end to go on; drag it at once")
                    onClicked: root.analysisModel.setPointMode(root.analysisModel.pointMode === 1 ? 0 : 1)
                }
                FlatButton {
                    width: root.share(2)
                    icon: IconCode.MINUS
                    text: qsTrc("notation", "Remove points")
                    orientation: Qt.Horizontal
                    accentButton: root.analysisModel.pointMode === 2
                    toolTipTitle: qsTrc("notation", "Tap a point to remove it")
                    onClicked: root.analysisModel.setPointMode(root.analysisModel.pointMode === 2 ? 0 : 2)
                }
            }

            Row {
                visible: root.isSpline
                spacing: 6

                FlatButton {
                    width: root.share(3)
                    text: qsTrc("notation", "Smooth")
                    accentButton: root.isSpline && !root.sel.sharp
                    onClicked: root.set("sharp", false)
                }
                FlatButton {
                    width: root.share(3)
                    text: qsTrc("notation", "Corners")
                    accentButton: root.isSpline && root.sel.sharp === true
                    onClicked: root.set("sharp", true)
                }
                FlatButton {
                    width: root.share(3)
                    text: root.isSpline && root.sel.splineClosed ? qsTrc("notation", "Open") : qsTrc("notation", "Close")
                    onClicked: root.set("splineClosed", !(root.isSpline && root.sel.splineClosed))
                }
            }

            StyledTextLabel {
                width: root.contentWidth
                visible: root.isSpline
                text: root.analysisModel.pointMode === 1 ? qsTrc("notation", "Tap where the new point goes. Esc or the button again: done.")
                      : root.analysisModel.pointMode === 2 ? qsTrc("notation", "Tap the points to remove. Esc or the button again: done.")
                      : qsTrc("notation", "Drag a point to move it. Double tap on the line: a new point; on a point: remove it.")
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignLeft
                opacity: 0.75
            }

            // ---- Text
            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                visible: root.isText
                text: qsTrc("notation", "Text")
            }

            TextInputArea {
                width: root.contentWidth
                height: 64
                visible: root.hasSel && root.sel.isPlainText === true
                currentText: root.hasSel ? root.sel.text : ""
                hint: qsTrc("notation", "Text")

                onTextEditingFinished: function(newTextValue) {
                    root.set("text", newTextValue)
                }
            }

            Flow {
                width: root.contentWidth
                visible: root.isText
                spacing: 4

                FlatToggleButton {
                    icon: IconCode.TEXT_BOLD
                    toolTipTitle: qsTrc("notation", "Bold")
                    checked: root.isText && root.sel.bold
                    onToggled: root.set("bold", !checked)
                }
                FlatToggleButton {
                    icon: IconCode.TEXT_ITALIC
                    toolTipTitle: qsTrc("notation", "Italic")
                    checked: root.isText && root.sel.italic
                    onToggled: root.set("italic", !checked)
                }
                FlatToggleButton {
                    icon: IconCode.TEXT_UNDERLINE
                    toolTipTitle: qsTrc("notation", "Underline")
                    checked: root.isText && root.sel.underline
                    onToggled: root.set("underline", !checked)
                }
                Item { width: 8; height: 1 }
                Repeater {
                    model: [
                        { value: "left", icon: IconCode.TEXT_ALIGN_LEFT, title: qsTrc("notation", "Align left") },
                        { value: "center", icon: IconCode.TEXT_ALIGN_CENTER, title: qsTrc("notation", "Align centre") },
                        { value: "right", icon: IconCode.TEXT_ALIGN_RIGHT, title: qsTrc("notation", "Align right") }
                    ]
                    FlatToggleButton {
                        required property var modelData
                        icon: modelData.icon
                        toolTipTitle: modelData.title
                        checked: root.isText && root.sel.align === modelData.value
                        onToggled: root.set("align", modelData.value)
                    }
                }
            }

            Row {
                visible: root.isText
                spacing: 6

                IncrementalPropertyControl {
                    width: 110
                    currentValue: root.isText ? root.sel.textSize : 2
                    step: 0.25
                    decimals: 2
                    minValue: 0.5
                    maxValue: 20
                    measureUnitsSymbol: qsTrc("notation", "sp")
                    onValueEdited: function(newValue) { root.set("textSize", newValue) }
                }

                StyledDropdown {
                    width: root.contentWidth - 116
                    model: root.analysisModel.fontFamilies.map(function(f) {
                        return { text: f === "" ? qsTrc("notation", "Default font") : f, value: f }
                    })
                    currentIndex: root.isText ? Math.max(0, indexOfValue(root.sel.font)) : 0
                    onActivated: function(index, value) { root.set("font", value) }
                }
            }

            // ---- Colours
            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                text: root.isText ? qsTrc("notation", "Colour") : qsTrc("notation", "Line colour")
            }
            Flow {
                width: root.contentWidth
                spacing: 6
                Repeater {
                    model: root.analysisModel.colors
                    Rectangle {
                        required property var modelData
                        width: 28; height: 28; radius: 14
                        color: modelData
                        border.width: root.hasSel && Qt.colorEqual(root.sel.color, modelData) ? 3 : 1
                        border.color: root.hasSel && Qt.colorEqual(root.sel.color, modelData) ? ui.theme.accentColor : ui.theme.strokeColor
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.set("color", String(parent.modelData))
                        }
                    }
                }
            }

            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                visible: root.hasSel && root.sel.closed
                text: qsTrc("notation", "Fill")
            }
            Flow {
                width: root.contentWidth
                visible: root.hasSel && root.sel.closed
                spacing: 6

                FlatButton {
                    height: 28
                    text: qsTrc("notation", "None")
                    accentButton: root.hasSel && root.sel.fill === ""
                    onClicked: root.set("fill", "")
                }
                Repeater {
                    model: root.analysisModel.colors
                    Rectangle {
                        required property var modelData
                        width: 28; height: 28; radius: 4
                        color: modelData
                        border.width: root.hasSel && root.sel.fill !== "" && Qt.colorEqual(root.sel.fill, modelData) ? 3 : 1
                        border.color: root.hasSel && root.sel.fill !== "" && Qt.colorEqual(root.sel.fill, modelData)
                                      ? ui.theme.accentColor : ui.theme.strokeColor
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.set("fill", String(parent.modelData))
                        }
                    }
                }
            }

            // ---- Transparency
            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                text: qsTrc("notation", "Opacity") + ": " + (root.hasSel ? Math.round(root.sel.opacity * 100) : 100) + "%"
            }
            StyledSlider {
                width: root.contentWidth
                from: 10
                to: 100
                stepSize: 5
                value: root.hasSel ? Math.round(root.sel.opacity * 100) : 100
                onMoved: root.set("opacity", value / 100)
            }

            // ---- Line
            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                visible: !root.isText
                text: qsTrc("notation", "Line")
            }
            IncrementalPropertyControl {
                width: 130
                visible: !root.isText
                currentValue: root.hasSel ? root.sel.width : 0.25
                step: 0.05
                decimals: 2
                minValue: 0.05
                maxValue: 2
                measureUnitsSymbol: qsTrc("notation", "sp")
                onValueEdited: function(newValue) { root.set("width", newValue) }
            }
            Row {
                visible: !root.isText
                spacing: 6
                Repeater {
                    model: [
                        { value: "solid", title: qsTrc("notation", "Solid") },
                        { value: "dashed", title: qsTrc("notation", "Dashed") },
                        { value: "dotted", title: qsTrc("notation", "Dotted") }
                    ]
                    FlatButton {
                        required property var modelData
                        width: root.share(3)
                        text: modelData.title
                        accentButton: root.hasSel && root.sel.dash === modelData.value
                        onClicked: root.set("dash", modelData.value)
                    }
                }
            }

            // ---- Rotation and order
            StyledTextLabel {
                width: root.contentWidth
                horizontalAlignment: Text.AlignLeft
                font: ui.theme.bodyBoldFont
                text: qsTrc("notation", "Rotation")
            }
            IncrementalPropertyControl {
                width: 130
                currentValue: root.hasSel ? root.sel.rotation : 0
                step: 15
                decimals: 0
                minValue: -360
                maxValue: 360
                wrap: false
                measureUnitsSymbol: "°"
                onValueEdited: function(newValue) { root.set("rotation", newValue) }
            }

            Row {
                spacing: 6
                FlatButton {
                    width: root.share(2)
                    text: qsTrc("notation", "Bring to front")
                    onClicked: root.analysisModel.arrangeSelection(true)
                }
                FlatButton {
                    width: root.share(2)
                    text: qsTrc("notation", "Send to back")
                    onClicked: root.analysisModel.arrangeSelection(false)
                }
            }
        }
    }
}
