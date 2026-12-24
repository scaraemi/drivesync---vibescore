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
import MuseScore.NotationScene

//! The lines and the shapes to choose from
StyledPopupView {
    id: root

    required property var tool

    signal shapeChosen(string shape)

    // "line:<shape>:<start head>:<end head>", see FreeBlocksTool::chooseShape
    readonly property var lines: [
        "line::0:0", "line::0:1", "line::1:1", "line::0:2", "line::2:2", "line::0:3", "line::3:3", "line::0:4", "line::4:4", "line::3:1",
        "line:elbow:0:0", "line:elbow:0:1", "line:elbow:1:1", "line:curve:0:0", "line:curve:0:1", "line:curve:1:1"
    ]

    contentWidth: 372
    contentHeight: Math.min(column.implicitHeight, 420)

    StyledFlickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight

        Column {
            id: column
            width: parent.width
            spacing: 6

            Repeater {
                model: [
                    { title: qsTrc("notation", "Lines and arrows"), shapes: root.lines },
                    { title: qsTrc("notation", "Basic shapes"), shapes: root.tool ? root.tool.shapes("basic") : [] },
                    { title: qsTrc("notation", "Block arrows"), shapes: root.tool ? root.tool.shapes("arrows") : [] },
                    { title: qsTrc("notation", "Stars and banners"), shapes: root.tool ? root.tool.shapes("stars") : [] },
                    { title: qsTrc("notation", "Callouts"), shapes: root.tool ? root.tool.shapes("callouts") : [] },
                    { title: qsTrc("notation", "Brackets and signs"), shapes: root.tool ? root.tool.shapes("signs") : [] }
                ]

                Column {
                    id: category
                    required property var modelData
                    width: column.width
                    spacing: 4

                    StyledTextLabel {
                        text: category.modelData.title
                        font: ui.theme.bodyBoldFont
                    }

                    Grid {
                        columns: 10
                        spacing: 2

                        Repeater {
                            model: category.modelData.shapes

                            FlatButton {
                                id: button
                                required property var modelData

                                width: 34
                                height: 34
                                transparent: true
                                accessible.name: modelData

                                onClicked: {
                                    root.shapeChosen(modelData)
                                    root.close()
                                }

                                PageObjectPreview {
                                    anchors.fill: parent
                                    anchors.margins: 5
                                    shape: button.modelData
                                    // The heads of the bent lines need more room
                                    pixelsPerMm: String(button.modelData).startsWith("line:elbow") || String(button.modelData).startsWith("line:curve") ? 2.5 : 4
                                    style: ({ color: ui.theme.fontPrimaryColor, lineWidth: 0.3 })
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
