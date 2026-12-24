/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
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

//! A colour of the selected objects: shows it, and opens the palette. With the second colour of a gradient too
FlatButton {
    id: root

    property color current: "transparent"
    property string title: ""
    property bool allowNone: true

    property bool allowGradient: false
    property color gradientEnd: "transparent"
    property real gradientAngle: 90

    signal colorChosen(var color)
    signal gradientChosen(var color)
    signal angleChosen(real angle)

    toolTipTitle: title
    accessible.name: title
    margins: 8
    minWidth: 24

    contentItem: Row {
        spacing: 6

        StyledTextLabel {
            anchors.verticalCenter: parent.verticalCenter
            text: root.title
        }

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 20
            height: 16
            radius: 3
            border.width: 1
            border.color: ui.theme.fontPrimaryColor
            color: "white"

            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                visible: root.current.a > 0
                gradient: Gradient {
                    GradientStop { position: 0; color: root.current }
                    GradientStop { position: 1; color: root.gradientEnd.a > 0 ? root.gradientEnd : root.current }
                }
            }

            Rectangle { // none
                visible: root.current.a === 0
                anchors.centerIn: parent
                width: 20
                height: 2
                rotation: -35
                color: "#E53935"
            }
        }
    }

    onClicked: popup.toggleOpened()

    StyledPopupView {
        id: popup

        contentWidth: column.implicitWidth
        contentHeight: column.implicitHeight

        Column {
            id: column
            spacing: 10

            Row {
                visible: root.allowGradient
                spacing: 6

                FlatButton {
                    text: qsTrc("notation", "Colour")
                    accentButton: !palette.second
                    onClicked: palette.second = false
                }

                FlatButton {
                    text: qsTrc("notation", "Gradient")
                    enabled: root.current.a > 0
                    accentButton: palette.second
                    onClicked: palette.second = true
                }
            }

            ArrangeColorPalette {
                id: palette

                property bool second: false

                current: second ? root.gradientEnd : root.current
                allowNone: second || root.allowNone
                noneText: second ? qsTrc("notation", "No gradient") : qsTrc("notation", "No colour")

                onColorChosen: function(color) {
                    if (second) {
                        root.gradientChosen(color)
                    } else {
                        root.colorChosen(color)
                    }
                }
            }

            Row {
                visible: palette.second && root.gradientEnd.a > 0
                spacing: 6

                Repeater {
                    model: [
                        { angle: 90, text: "↓" }, { angle: 0, text: "→" }, { angle: 45, text: "↘" },
                        { angle: 135, text: "↙" }, { angle: 270, text: "↑" }, { angle: 180, text: "←" }
                    ]

                    FlatButton {
                        required property var modelData
                        width: 32
                        text: modelData.text
                        accentButton: root.gradientAngle === modelData.angle
                        onClicked: root.angleChosen(modelData.angle)
                    }
                }
            }
        }
    }
}
