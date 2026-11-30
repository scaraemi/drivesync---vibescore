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

    implicitWidth: 300
    implicitHeight: Math.min(flick.contentHeight + 16, 520)

    color: ui.theme.backgroundPrimaryColor
    border.color: ui.theme.strokeColor
    border.width: 1
    radius: 6

    function set(key, value) {
        analysisModel.setSelectionProperty(key, value)
    }

    Flickable {
        id: flick

        anchors.fill: parent
        anchors.margins: 8
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: column

            width: flick.width
            spacing: 8
            visible: root.hasSel

            StyledTextLabel {
                text: qsTrc("notation", "Format")
                font: ui.theme.bodyBoldFont
                horizontalAlignment: Text.AlignLeft
            }

            // Text
            TextInputArea {
                Layout.fillWidth: true
                Layout.preferredHeight: 64
                visible: root.hasSel && root.sel.isPlainText
                currentText: root.hasSel ? root.sel.text : ""
                hint: qsTrc("notation", "Text")

                onTextEditingFinished: function(newTextValue) {
                    root.set("text", newTextValue)
                }
            }

            RowLayout {
                visible: root.hasSel && root.sel.isText
                spacing: 4

                FlatToggleButton {
                    icon: IconCode.TEXT_BOLD
                    toolTipTitle: qsTrc("notation", "Bold")
                    checked: root.hasSel && root.sel.bold
                    onToggled: root.set("bold", !checked)
                }
                FlatToggleButton {
                    icon: IconCode.TEXT_ITALIC
                    toolTipTitle: qsTrc("notation", "Italic")
                    checked: root.hasSel && root.sel.italic
                    onToggled: root.set("italic", !checked)
                }
                FlatToggleButton {
                    icon: IconCode.TEXT_UNDERLINE
                    toolTipTitle: qsTrc("notation", "Underline")
                    checked: root.hasSel && root.sel.underline
                    onToggled: root.set("underline", !checked)
                }

                Item { Layout.preferredWidth: 8 }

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
                        checked: root.hasSel && root.sel.align === modelData.value
                        onToggled: root.set("align", modelData.value)
                    }
                }
            }

            RowLayout {
                visible: root.hasSel && root.sel.isText
                spacing: 8

                IncrementalPropertyControl {
                    Layout.preferredWidth: 96
                    currentValue: root.hasSel ? root.sel.textSize : 2
                    step: 0.25
                    decimals: 2
                    minValue: 0.5
                    maxValue: 20
                    measureUnitsSymbol: qsTrc("notation", "sp")
                    onValueEdited: function(newValue) { root.set("textSize", newValue) }
                }

                StyledDropdown {
                    Layout.fillWidth: true
                    model: root.analysisModel.fontFamilies.map(function(f) {
                        return { text: f === "" ? qsTrc("notation", "Default font") : f, value: f }
                    })
                    currentIndex: root.hasSel ? Math.max(0, indexOfValue(root.sel.font)) : 0
                    onActivated: function(index, value) { root.set("font", value) }
                }
            }

            // Line colour
            StyledTextLabel {
                text: root.hasSel && root.sel.isText ? qsTrc("notation", "Colour") : qsTrc("notation", "Line colour")
                horizontalAlignment: Text.AlignLeft
            }
            Flow {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: root.analysisModel.colors
                    Rectangle {
                        required property var modelData
                        width: 24; height: 24; radius: 12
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

            // Fill (closed shapes)
            StyledTextLabel {
                visible: root.hasSel && root.sel.closed
                text: qsTrc("notation", "Fill")
                horizontalAlignment: Text.AlignLeft
            }
            Flow {
                Layout.fillWidth: true
                visible: root.hasSel && root.sel.closed
                spacing: 4

                FlatButton {
                    height: 24
                    text: qsTrc("notation", "None")
                    accentButton: root.hasSel && root.sel.fill === ""
                    onClicked: root.set("fill", "")
                }
                Repeater {
                    model: root.analysisModel.colors
                    Rectangle {
                        required property var modelData
                        width: 24; height: 24; radius: 4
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

            // Transparency
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                StyledTextLabel {
                    text: qsTrc("notation", "Opacity")
                }
                StyledSlider {
                    Layout.fillWidth: true
                    from: 10
                    to: 100
                    stepSize: 5
                    value: root.hasSel ? Math.round(root.sel.opacity * 100) : 100
                    onMoved: root.set("opacity", value / 100)
                }
                StyledTextLabel {
                    text: (root.hasSel ? Math.round(root.sel.opacity * 100) : 100) + "%"
                }
            }

            // Line
            RowLayout {
                Layout.fillWidth: true
                visible: root.hasSel && !root.sel.isText
                spacing: 8

                IncrementalPropertyControl {
                    Layout.preferredWidth: 96
                    currentValue: root.hasSel ? root.sel.width : 0.25
                    step: 0.05
                    decimals: 2
                    minValue: 0.05
                    maxValue: 2
                    measureUnitsSymbol: qsTrc("notation", "sp")
                    onValueEdited: function(newValue) { root.set("width", newValue) }
                }

                Repeater {
                    model: [
                        { value: "solid", title: qsTrc("notation", "Solid") },
                        { value: "dashed", title: qsTrc("notation", "Dashed") },
                        { value: "dotted", title: qsTrc("notation", "Dotted") }
                    ]
                    FlatButton {
                        required property var modelData
                        text: modelData.title
                        accentButton: root.hasSel && root.sel.dash === modelData.value
                        onClicked: root.set("dash", modelData.value)
                    }
                }
            }

            // Edit points: the shape becomes points to drag (deform it); double tap adds or removes a point
            FlatButton {
                Layout.fillWidth: true
                visible: root.hasSel && root.sel.canEditPoints === true
                text: qsTrc("notation", "Edit points (deform)")
                toolTipTitle: qsTrc("notation", "Every corner becomes a point you can drag")
                onClicked: root.set("editPoints", true)
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                visible: root.hasSel && root.sel.isSpline === true

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    FlatButton {
                        Layout.fillWidth: true
                        text: qsTrc("notation", "Smooth")
                        accentButton: root.hasSel && !root.sel.sharp
                        onClicked: root.set("sharp", false)
                    }
                    FlatButton {
                        Layout.fillWidth: true
                        text: qsTrc("notation", "Corners")
                        accentButton: root.hasSel && root.sel.sharp === true
                        onClicked: root.set("sharp", true)
                    }
                    FlatButton {
                        Layout.fillWidth: true
                        text: root.hasSel && root.sel.splineClosed ? qsTrc("notation", "Open") : qsTrc("notation", "Close")
                        onClicked: root.set("splineClosed", !(root.hasSel && root.sel.splineClosed))
                    }
                }

                StyledTextLabel {
                    Layout.fillWidth: true
                    text: qsTrc("notation", "Drag a point to move it. Double tap on the line: a new point; on a point: remove it.")
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignLeft
                    opacity: 0.75
                }
            }

            // Rotation and order
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                StyledTextLabel {
                    text: qsTrc("notation", "Rotation")
                }
                IncrementalPropertyControl {
                    Layout.preferredWidth: 96
                    currentValue: root.hasSel ? root.sel.rotation : 0
                    step: 15
                    decimals: 0
                    minValue: -360
                    maxValue: 360
                    wrap: false
                    measureUnitsSymbol: "°"
                    onValueEdited: function(newValue) { root.set("rotation", newValue) }
                }
                Item { Layout.fillWidth: true }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                FlatButton {
                    Layout.fillWidth: true
                    text: qsTrc("notation", "Bring to front")
                    onClicked: root.analysisModel.arrangeSelection(true)
                }
                FlatButton {
                    Layout.fillWidth: true
                    text: qsTrc("notation", "Send to back")
                    onClicked: root.analysisModel.arrangeSelection(false)
                }
            }
        }
    }
}
