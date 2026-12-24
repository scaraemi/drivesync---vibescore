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
import MuseScore.NotationScene

//! The text of an object, written where it is on the page (see FreeBlocksTool)
Item {
    id: root

    required property var tool

    property var geometry: ({})

    function updateGeometry() {
        const g = root.tool.textGeometry()
        if (g.width !== undefined) {
            root.geometry = g
        }
    }

    function ensureFocus() {
        edit.forceActiveFocus()
    }

    width: geometry.width ?? 0
    height: geometry.height ?? 0
    x: (geometry.x ?? 0) - width / 2
    y: (geometry.y ?? 0) - height / 2
    scale: geometry.scale ?? 1
    rotation: geometry.rotation ?? 0

    Component.onCompleted: {
        updateGeometry()
        root.tool.attachTextDocument(edit.textDocument)
        edit.cursorPosition = edit.length
        // After the click that started it: the notation view takes the focus on the release
        focusTimer.start()
    }

    Timer {
        id: focusTimer
        interval: 60
        onTriggered: {
            root.ensureFocus()
            Qt.inputMethod.show()
        }
    }

    Connections {
        target: root.tool

        function onTextFocusRequested() {
            root.updateGeometry()
            root.ensureFocus()
        }
    }

    // The rest of the box
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.IBeamCursor
        onPressed: {
            edit.cursorPosition = edit.length
            root.ensureFocus()
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -3
        color: "transparent"
        border.width: 1
        border.color: ui.theme.accentColor
    }

    TextEdit {
        id: edit

        width: root.width
        y: (root.height - height) * 0.5 * (root.geometry.verticalAlign ?? 0)

        textFormat: TextEdit.RichText
        wrapMode: TextEdit.Wrap
        selectByMouse: true
        persistentSelection: true
        selectionColor: Qt.rgba(0.3, 0.6, 1, 0.4)
        selectedTextColor: "black"
        color: "black"
        font.family: "Edwin"

        onSelectionStartChanged: Qt.callLater(edit.tellSelection)
        onSelectionEndChanged: Qt.callLater(edit.tellSelection)
        onCursorPositionChanged: Qt.callLater(edit.tellSelection)

        function tellSelection() {
            if (root.tool && root.tool.textEditing) {
                root.tool.setTextSelection(edit.selectionStart, edit.selectionEnd)
            }
        }

        // All the keys are for the text, not for the score
        Keys.onShortcutOverride: function(event) {
            event.accepted = true
        }

        Keys.onPressed: function(event) {
            const ctrl = event.modifiers & Qt.ControlModifier
            if (event.key === Qt.Key_Escape) {
                event.accepted = true
                Qt.callLater(root.tool.finishTextEditing)
            } else if (ctrl && event.key === Qt.Key_B) {
                root.tool.setObjectProperty("bold", !root.tool.object.bold)
                event.accepted = true
            } else if (ctrl && event.key === Qt.Key_I) {
                root.tool.setObjectProperty("italic", !root.tool.object.italic)
                event.accepted = true
            } else if (ctrl && event.key === Qt.Key_U) {
                root.tool.setObjectProperty("underline", !root.tool.object.underline)
                event.accepted = true
            }
        }
    }
}
