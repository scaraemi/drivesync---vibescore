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

pragma ComponentBehavior: Bound

import QtQuick

import Muse.Ui
import Muse.UiComponents

//! Ready colours, no colour, or any other
Column {
    id: root

    property color current: "transparent"
    property bool allowNone: true
    property string noneText: qsTrc("notation", "No colour")

    //! color: undefined for none
    signal colorChosen(var color)

    readonly property var baseColors: ["#000000", "#E53935", "#FB8C00", "#FDD835", "#7CB342", "#00897B", "#0096BE", "#1E5BC6", "#7B3FBF", "#D6008F"]

    function shade(base, row) {
        if (Qt.colorEqual(base, "#000000")) {
            const g = [0, 0.25, 0.5, 0.75, 0.9, 1][row]
            return Qt.rgba(g, g, g, 1)
        }
        const c = Qt.color(base)
        const mix = function(to, k) { return Qt.rgba(c.r + (to - c.r) * k, c.g + (to - c.g) * k, c.b + (to - c.b) * k, 1) }
        return [c, mix(0, 0.45), mix(0, 0.22), mix(1, 0.35), mix(1, 0.62), mix(1, 0.85)][row]
    }

    spacing: 8

    ColorPickerModel {
        id: pickerModel
        onColorSelected: function(color) {
            root.colorChosen(color)
        }
    }

    Grid {
        columns: root.baseColors.length
        spacing: 3

        Repeater {
            model: root.baseColors.length * 6

            Rectangle {
                id: swatch
                required property int index
                readonly property color value: root.shade(root.baseColors[index % root.baseColors.length], Math.floor(index / root.baseColors.length))

                width: 24
                height: 24
                radius: 3
                color: value
                border.width: Qt.colorEqual(root.current, value) ? 3 : 1
                border.color: Qt.colorEqual(root.current, value) ? ui.theme.accentColor : ui.theme.strokeColor

                MouseArea {
                    anchors.fill: parent
                    onClicked: root.colorChosen(swatch.value)
                }
            }
        }
    }

    Row {
        spacing: 6

        FlatButton {
            visible: root.allowNone
            text: root.noneText
            accentButton: root.current.a === 0
            onClicked: root.colorChosen(undefined)
        }

        FlatButton {
            text: qsTrc("notation", "More colours…")
            onClicked: pickerModel.selectColor(root.current.a > 0 ? root.current : "#000000", true)
        }
    }
}
